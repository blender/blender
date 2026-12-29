/* SPDX-FileCopyrightText: 2011-2025 Blender Foundation
 *
 * SPDX-License-Identifier: Apache-2.0 */

#include "scene/image_cache.h"

#include "device/device.h"
#include "device/queue.h"

#include "scene/devicescene.h"
#include "scene/image_loader.h"
#include "scene/stats.h"

#include "util/debug.h"
#include "util/image.h"
#include "util/image_impl.h"
#include "util/image_metadata.h"
#include "util/log.h"
#include "util/simd.h"
#include "util/tbb.h"
#include "util/types_image.h"

#include <OpenImageIO/thread.h>
#include <atomic>

#include <algorithm>

CCL_NAMESPACE_BEGIN

/* ImageCacheStats. */

void ImageCacheStats::reset()
{
  thread_scoped_lock lock(mutex_);
  evicted_mask.clear();
  current_loaded = 0;
  current_tiled_bytes = 0;
  total_loaded = 0;
  total_evicted = 0;
  total_reloaded = 0;
  peak_loaded = 0;
  peak_tiled_bytes = 0;
}

void ImageCacheStats::resize(const size_t size)
{
  thread_scoped_lock lock(mutex_);
  if (size > evicted_mask.size()) {
    evicted_mask.resize(size, 0);
  }
}

void ImageCacheStats::clear_range(const size_t begin, const size_t end)
{
  thread_scoped_lock lock(mutex_);
  const size_t clipped_end = std::min(end, evicted_mask.size());
  for (size_t i = begin; i < clipped_end; i++) {
    evicted_mask[i] = 0;
  }
}

void ImageCacheStats::load_tile(const size_t bit_index)
{
  thread_scoped_lock lock(mutex_);
  total_loaded++;
  current_loaded++;
  peak_loaded = std::max(peak_loaded, current_loaded);

  if (bit_index < evicted_mask.size() && evicted_mask[bit_index] != 0) {
    evicted_mask[bit_index] = 0;
    total_reloaded++;
  }
}

void ImageCacheStats::evict_tile(const size_t bit_index)
{
  thread_scoped_lock lock(mutex_);
  evicted_mask[bit_index] = 1;
  total_evicted++;
  current_loaded--;
}

void ImageCacheStats::add_tiled_bytes(const size_t bytes)
{
  thread_scoped_lock lock(mutex_);
  current_tiled_bytes += bytes;
  peak_tiled_bytes = std::max(peak_tiled_bytes, current_tiled_bytes);
}

void ImageCacheStats::remove_tiled_bytes(const size_t bytes)
{
  thread_scoped_lock lock(mutex_);
  current_tiled_bytes -= bytes;
}

/* ImageCache::DeviceImage */

ImageCache::DeviceImageKey ImageCache::DeviceImage::key() const
{
  return {.type = ImageDataType(info.data_type),
          .interpolation = InterpolationType(info.interpolation),
          .tile_size = int(info.height)};
}

/* ImageCache */

ImageCache::ImageCache() = default;

ImageCache::~ImageCache()
{
  assert(images.empty());
}

void ImageCache::device_free(DeviceScene &dscene)
{
  images.clear();
  images_first_free.clear();
  dscene.image_texture_tile_descriptors.free();
  dscene.image_texture_tile_access_state.free();

  /* Reset eviction statistics. */
  stats.reset();
}

uint ImageCache::find_free_slot()
{
  /* Reuse existing free slot. */
  uint image_info_id;
  for (image_info_id = 0; image_info_id < images.size(); image_info_id++) {
    if (!images[image_info_id]) {
      break;
    }
  }

  /* Resize if nothing is freed. */
  if (image_info_id == images.size()) {
    images.resize(images.size() + 1);
  }

  return image_info_id;
}

/* Full image management. */

device_image &ImageCache::alloc_full(Device &device,
                                     ImageDataType type,
                                     InterpolationType interpolation,
                                     ExtensionType extension_s,
                                     ExtensionType extension_t,
                                     const int64_t width,
                                     const int64_t height,
                                     uint &image_info_id)
{
  thread_scoped_lock device_lock(device_mutex);

  image_info_id = find_free_slot();

  unique_ptr<DeviceImage> img = make_unique<DeviceImage>(
      &device, "full_image", image_info_id, type, interpolation, extension_s, extension_t);

  img->occupancy = ~uint64_t(0);
  img->alloc(width, height);

  device_image &mem = *img;
  images.replace(image_info_id, std::move(img));
  deferred_updates.insert(&mem);

  return mem;
}

void ImageCache::free_full(const uint image_info_id)
{
  thread_scoped_lock device_lock(device_mutex);
  deferred_updates.erase(images[image_info_id]);
  images.steal(image_info_id);
}

void ImageCache::free_image(DeviceScene &dscene, const KernelImageTexture &tex)
{
  if (tex.tile_descriptor_offset != KERNEL_TILE_LOAD_NONE) {
    free_tiled_image(dscene, tex);
  }
  else if (tex.image_info_id != KERNEL_IMAGE_NONE) {
    free_full(tex.image_info_id);
  }
}

void ImageCache::free_tiled_image(DeviceScene &dscene, const KernelImageTexture &tex)
{
  /* Hold the mutex across the whole loop as tile_descriptors may get resized elsewhere. */
  thread_scoped_lock device_lock(device_mutex);

  /* TODO: Shrink tile_descriptors by compacting. */
  KernelTileDescriptor *descriptors = dscene.image_texture_tile_descriptors.data() +
                                      tex.tile_descriptor_offset + tex.tile_levels;

  for (int i = 0; i < tex.tile_num; i++) {
    if (kernel_tile_descriptor_loaded(descriptors[i])) {
      free_tile(descriptors[i]);
    }
    descriptors[i] = KERNEL_TILE_LOAD_NONE;
  }

  dscene.image_texture_tile_descriptors.tag_modified();

  /* Clear eviction statistics bits for this image's tile descriptor range. */
  const size_t begin = size_t(tex.tile_descriptor_offset) + size_t(tex.tile_levels);
  stats.clear_range(begin, begin + size_t(tex.tile_num));
}
template<TypeDesc::BASETYPE FileFormat, typename StorageType>
device_image *ImageCache::load_full(Device &device,
                                    ImageLoader &loader,
                                    const ImageMetaData &metadata,
                                    const InterpolationType interpolation,
                                    const ExtensionType extension_s,
                                    const ExtensionType extension_t,
                                    const float texture_resolution,
                                    uint &image_info_id)
{
  /* Ignore empty images. */
  if (!(metadata.channels > 0)) {
    return nullptr;
  }

  /* Get metadata. */
  const int width = metadata.width;
  const int height = metadata.height;

  /* Read pixels. */
  vector<StorageType> pixels_storage;
  StorageType *pixels;
  const int64_t max_size = max(width, height);
  if (max_size == 0) {
    /* Don't bother with empty images. */
    return nullptr;
  }

  /* Compute scale factor rounded down to nearest power of 2. */
  float scale_factor = 1.0f;
  if (texture_resolution < 1.0f) {
    scale_factor = powf(2.0f, floorf(log2f(texture_resolution)));
  }

  /* Allocate memory as needed, may be smaller to resize down. */
  device_image *mem;
  if (scale_factor > 0.0f && scale_factor < 1.0f) {
    pixels_storage.resize(int64_t(width) * height * 4);
    pixels = &pixels_storage[0];
    mem = nullptr;
  }
  else {
    mem = &alloc_full(device,
                      metadata.type,
                      interpolation,
                      extension_s,
                      extension_t,
                      width,
                      height,
                      image_info_id);
    pixels = mem->data<StorageType>();
  }

  if (pixels == nullptr || !loader.load_pixels(metadata, pixels)) {
    /* Out of memory or failed to load image. */
    if (mem) {
      free_full(image_info_id);
      image_info_id = KERNEL_IMAGE_NONE;
    }
    return nullptr;
  }

  /* Scale image down if needed. */
  if (!pixels_storage.empty()) {
    LOG_DEBUG << "Scaling image " << loader.name() << " by a factor of " << scale_factor << ".";
    vector<StorageType> scaled_pixels;
    int64_t scaled_width;
    int64_t scaled_height;

    util_image_resize_pixels(pixels_storage,
                             width,
                             height,
                             metadata.is_rgba() ? 4 : 1,
                             scale_factor,
                             &scaled_pixels,
                             &scaled_width,
                             &scaled_height);

    mem = &alloc_full(device,
                      metadata.type,
                      interpolation,
                      extension_s,
                      extension_t,
                      scaled_width,
                      scaled_height,
                      image_info_id);
    StorageType *texture_pixels = mem->data<StorageType>();
    std::copy_n(scaled_pixels.data(), scaled_pixels.size(), texture_pixels);
  }

  return mem;
}

device_image *ImageCache::load_image_full(Device &device,
                                          ImageLoader &loader,
                                          const ImageMetaData &metadata,
                                          const float texture_resolution,
                                          KernelImageTexture &tex)
{
  const ImageDataType type = metadata.type;
  const InterpolationType interpolation = InterpolationType(tex.interpolation);
  const ExtensionType extension_s = ExtensionType(tex.extension_s);
  const ExtensionType extension_t = ExtensionType(tex.extension_t);
  device_image *mem = nullptr;
  uint image_info_id = KERNEL_IMAGE_NONE;

  /* Create new texture. */
  switch (type) {
    case IMAGE_DATA_TYPE_FLOAT4:
      mem = load_full<TypeDesc::FLOAT, float>(device,
                                              loader,
                                              metadata,
                                              interpolation,
                                              extension_s,
                                              extension_t,
                                              texture_resolution,
                                              image_info_id);
      break;
    case IMAGE_DATA_TYPE_FLOAT:
      mem = load_full<TypeDesc::FLOAT, float>(device,
                                              loader,
                                              metadata,
                                              interpolation,
                                              extension_s,
                                              extension_t,
                                              texture_resolution,
                                              image_info_id);
      break;
    case IMAGE_DATA_TYPE_BYTE4:
      mem = load_full<TypeDesc::UINT8, uchar>(device,
                                              loader,
                                              metadata,
                                              interpolation,
                                              extension_s,
                                              extension_t,
                                              texture_resolution,
                                              image_info_id);
      break;
    case IMAGE_DATA_TYPE_BYTE:
      mem = load_full<TypeDesc::UINT8, uchar>(device,
                                              loader,
                                              metadata,
                                              interpolation,
                                              extension_s,
                                              extension_t,
                                              texture_resolution,
                                              image_info_id);
      break;
    case IMAGE_DATA_TYPE_HALF4:
      mem = load_full<TypeDesc::HALF, half>(device,
                                            loader,
                                            metadata,
                                            interpolation,
                                            extension_s,
                                            extension_t,
                                            texture_resolution,
                                            image_info_id);
      break;
    case IMAGE_DATA_TYPE_HALF:
      mem = load_full<TypeDesc::HALF, half>(device,
                                            loader,
                                            metadata,
                                            interpolation,
                                            extension_s,
                                            extension_t,
                                            texture_resolution,
                                            image_info_id);
      break;
    case IMAGE_DATA_TYPE_USHORT:
      mem = load_full<TypeDesc::USHORT, uint16_t>(device,
                                                  loader,
                                                  metadata,
                                                  interpolation,
                                                  extension_s,
                                                  extension_t,
                                                  texture_resolution,
                                                  image_info_id);
      break;
    case IMAGE_DATA_TYPE_USHORT4:
      mem = load_full<TypeDesc::USHORT, uint16_t>(device,
                                                  loader,
                                                  metadata,
                                                  interpolation,
                                                  extension_s,
                                                  extension_t,
                                                  texture_resolution,
                                                  image_info_id);
      break;
    case IMAGE_DATA_TYPE_NANOVDB_FLOAT:
    case IMAGE_DATA_TYPE_NANOVDB_FLOAT3:
    case IMAGE_DATA_TYPE_NANOVDB_FLOAT4:
    case IMAGE_DATA_TYPE_NANOVDB_FPN:
    case IMAGE_DATA_TYPE_NANOVDB_FP16:
    case IMAGE_DATA_TYPE_NANOVDB_EMPTY: {
#ifdef WITH_NANOVDB
      mem = &alloc_full(device,
                        type,
                        interpolation,
                        extension_s,
                        extension_t,
                        metadata.nanovdb_byte_size,
                        0,
                        image_info_id);

      uint8_t *pixels = mem->data<uint8_t>();
      if (pixels) {
        loader.load_pixels(metadata, pixels);
      }
#endif
      break;
    }
    case IMAGE_DATA_NUM_TYPES:
      break;
  }

  tex.image_info_id = image_info_id;

  return mem;
}

/* Tile image pool management. */

device_image &ImageCache::alloc_tile(Device &device,
                                     ImageDataType type,
                                     InterpolationType interpolation,
                                     const int tile_size_padded,
                                     KernelTileDescriptor &r_tile_descriptor)
{
  thread_scoped_lock device_lock(device_mutex);

  DeviceImage *img = nullptr;
  int tile_offset = -1;

  /* Find image with free space by iterating pooled images. */
  const DeviceImageKey key = {
      .type = type, .interpolation = interpolation, .tile_size = tile_size_padded};

  size_t first_free = 0;
  auto it = images_first_free.find(key);
  if (it != images_first_free.end()) {
    first_free = it->second;
  }

  for (size_t i = first_free; i < images.size(); i++) {
    DeviceImage *img_candidate = images[i];
    if (img_candidate && img_candidate->occupancy != ~uint64_t(0) && img_candidate->key() == key) {
      img = img_candidate;

      /* Find unoccupied space in image. */
      tile_offset = bitscan(~img->occupancy);
      break;
    }
  }

  const bool alloc_image = img == nullptr;
  if (alloc_image) {
    /* Allocate new image. */
    const uint image_info_id = find_free_slot();

    /* Extension doesn't matter as we do it through padding. */
    unique_ptr<DeviceImage> new_img = make_unique<DeviceImage>(&device,
                                                               "tile_image",
                                                               image_info_id,
                                                               type,
                                                               interpolation,
                                                               EXTENSION_EXTEND,
                                                               EXTENSION_EXTEND);
    img = new_img.get();
    images.replace(image_info_id, std::move(new_img));

    img->alloc(tile_size_padded * TILE_IMAGE_MAX_TILES, tile_size_padded);
    tile_offset = 0;

    stats.add_tiled_bytes(img->memory_size());

    auto it_first_free = images_first_free.find(key);
    if (it_first_free == images_first_free.end()) {
      images_first_free[key] = size_t(image_info_id);
    }
    else {
      it_first_free->second = std::min(size_t(image_info_id), it_first_free->second);
    }
  }

  if (alloc_image) {
    /* Allocate the new image on all devices immediately:
     * - If one of the devices is CPU or Metal using unified memory, the tile
     *   descriptor will be updated and rendering kernels can start using the new
     *   image immediately.
     * - Allocation may perform host memory fallback, and other GPU device
     *   threads should not perform copies to an old host pointer. */
    img->copy_to_device();
    deferred_updates.erase(img);
  }

  /* Note: deferred update insertion is delayed until after the tile pixels
   * have been copied, so another device will not finalize its update before
   * pixels are in device memory. */

  /* Mark tile as occupied and compute descriptor. */
  img->occupancy |= (uint64_t(1) << tile_offset);

  /* Maintain images_first_free index for this key. */
  if (img->occupancy == ~uint64_t(0)) {
    size_t new_first_free = img->image_info_id + 1;
    while (new_first_free < images.size()) {
      DeviceImage *next = images[new_first_free];
      if (next && next->occupancy != ~uint64_t(0) && next->key() == key) {
        break;
      }
      new_first_free++;
    }
    images_first_free[key] = new_first_free;
  }

  r_tile_descriptor = kernel_tile_descriptor_encode(img->image_info_id, tile_offset);

  return *img;
}

void ImageCache::free_tile(const KernelTileDescriptor tile, const bool free_empty_image)
{
  const uint image_info_id = kernel_tile_descriptor_image_info_id(tile);
  const uint tile_offset = kernel_tile_descriptor_offset(tile);

  /* Look up pooled image by image_info_id. */
  DeviceImage *img = images[image_info_id];
  assert(img && img->image_info_id == image_info_id);

  img->occupancy &= ~(uint64_t(1) << tile_offset);

  /* Reconstruct key to update first_free map. */
  const DeviceImageKey key = img->key();

  auto it_first_free = images_first_free.find(key);
  if (it_first_free == images_first_free.end()) {
    images_first_free[key] = size_t(image_info_id);
  }
  else {
    it_first_free->second = std::min(size_t(image_info_id), it_first_free->second);
  }

  if (img->occupancy == 0 && free_empty_image) {
    /* All tiles free, remove the device image entirely. */
    stats.remove_tiled_bytes(img->memory_size());
    deferred_updates.erase(images[image_info_id]);
    images.replace(image_info_id, nullptr);

    if (image_info_id == images_first_free[key]) {
      /* Search for next free one. */
      size_t new_first_free = image_info_id + 1;
      while (new_first_free < images.size()) {
        DeviceImage *next = images[new_first_free];
        if (next && next->occupancy != ~uint64_t(0) && next->key() == key) {
          break;
        }
        new_first_free++;
      }
      images_first_free[key] = new_first_free;
    }
  }
}

/* Tile descriptor management. */

void ImageCache::load_image_tiled(const ImageMetaData &metadata, KernelImageTexture &tex)
{
  assert(is_power_of_two(metadata.tile_size));

  tex.image_info_id = KERNEL_IMAGE_NONE;
  tex.tile_size_shift = __bsr(metadata.tile_size);

  const int tile_size = metadata.tile_size;
  const InterpolationType interpolation = InterpolationType(tex.interpolation);
  const int max_miplevels = interpolation != INTERPOLATION_CLOSEST ? 1 : INT_MAX;

  int num_levels = 0;
  int num_tiles = 0;

  for (int miplevel = 0; max_miplevels; miplevel++) {
    const int mip_width = image_dimension_at_mip_level(tex.width, miplevel);
    const int mip_height = image_dimension_at_mip_level(tex.height, miplevel);

    num_levels++;
    num_tiles += divide_up(mip_width, tile_size) * divide_up(mip_height, tile_size);

    if (mip_width <= tile_size && mip_height <= tile_size) {
      break;
    }
  }

  /* The descriptor range is assigned later in #load_image_tiled_descriptors,
   * to avoid lock contention. */
  tex.tile_descriptor_offset = KERNEL_TILE_LOAD_NONE;
  tex.tile_levels = num_levels;
  tex.tile_num = num_tiles;
}

void ImageCache::load_image_tiled_descriptors(DeviceScene &dscene,
                                              std::span<KernelImageTexture> image_textures)
{
  /* Find which image textures need tile descriptors filled. */
  size_t num_descriptors = 0;
  for (const KernelImageTexture &tex : image_textures) {
    if (tex.tile_num > 0 && tex.tile_descriptor_offset == KERNEL_TILE_LOAD_NONE) {
      num_descriptors += tex.tile_levels + tex.tile_num;
    }
  }

  if (num_descriptors == 0) {
    return;
  }

  /* Resize device vector. */
  const thread_scoped_lock device_lock(device_mutex);

  device_vector<KernelTileDescriptor> &tile_descriptors = dscene.image_texture_tile_descriptors;
  device_vector<uint8_t> &tile_access = dscene.image_texture_tile_access_state;

  size_t offset = tile_descriptors.size();
  tile_descriptors.resize(offset + num_descriptors);

  /* Initialize with a single memset, with assumption about KERNEL_TILE_LOAD_NONE value.
   * This is the bulk of memory that needs to be set. */
  static_assert(KERNEL_TILE_LOAD_NONE == ~KernelTileDescriptor(0),
                "KERNEL_TILE_LOAD_NONE must be all 0xFF bytes for memset initialization");
  memset(tile_descriptors.data() + offset, 0xFF, num_descriptors * sizeof(KernelTileDescriptor));

  const size_t tile_access_old_size = tile_access.size();
  if (tile_descriptors.size() > tile_access_old_size) {
    tile_access.resize(tile_descriptors.size());
    memset(tile_access.data() + tile_access_old_size,
           KERNEL_TILE_ACCESS_NONE,
           tile_descriptors.size() - tile_access_old_size);
  }

  stats.resize(tile_descriptors.size());

  /* Fill mip level information in tile descriptors. */
  for (KernelImageTexture &tex : image_textures) {
    if (!(tex.tile_num > 0 && tex.tile_descriptor_offset == KERNEL_TILE_LOAD_NONE)) {
      continue;
    }

    tex.tile_descriptor_offset = offset;

    KernelTileDescriptor *descr_data = tile_descriptors.data() + offset;
    const int tile_size = 1 << tex.tile_size_shift;
    int num_tiles = 0;

    for (int miplevel = 0; miplevel < tex.tile_levels; miplevel++) {
      descr_data[miplevel] = tex.tile_levels + num_tiles;

      const int mip_width = image_dimension_at_mip_level(tex.width, miplevel);
      const int mip_height = image_dimension_at_mip_level(tex.height, miplevel);
      num_tiles += divide_up(mip_width, tile_size) * divide_up(mip_height, tile_size);
    }

    assert(num_tiles == tex.tile_num);

    offset += tex.tile_levels + tex.tile_num;
  }
}

/* Tile request processing. */

void ImageCache::load_tile(Device &device,
                           DeviceScene &dscene,
                           ImageLoader &loader,
                           const ImageMetaData &metadata,
                           const InterpolationType interpolation,
                           const ExtensionType extension_s,
                           const ExtensionType extension_t,
                           const int miplevel,
                           const int x,
                           const int y,
                           const size_t bit_index,
                           KernelTileDescriptor &r_tile_descriptor)
{
  const int width = image_dimension_at_mip_level(metadata.width, miplevel);
  const int height = image_dimension_at_mip_level(metadata.height, miplevel);
  const int tile_size = metadata.tile_size;
  const size_t w = min(size_t(width - x), size_t(tile_size));
  const size_t h = min(size_t(height - y), size_t(tile_size));
  const size_t tile_size_padded = tile_size + KERNEL_IMAGE_TEX_PADDING * 2;

  KernelTileDescriptor tile_descriptor;

  device_image &mem = alloc_tile(
      device, metadata.type, interpolation, tile_size_padded, tile_descriptor);

  const size_t pixel_bytes = mem.data_elements * datatype_size(mem.data_type);
  const size_t x_stride = pixel_bytes;
  const size_t y_stride = mem.data_width * pixel_bytes;
  const size_t x_offset = kernel_tile_descriptor_offset(tile_descriptor) * tile_size_padded *
                          pixel_bytes;

  uint8_t *pixels = mem.data<uint8_t>() + x_offset;

  /* Isolate so we don't switch to a render task that waits for the same tile,
   * in case (OIIO) loading does any parallel work. */
  bool ok = false;
  isolate_task([&]() {
    ok = loader.load_pixels_tile(metadata,
                                 miplevel,
                                 x,
                                 y,
                                 w,
                                 h,
                                 x_stride,
                                 y_stride,
                                 KERNEL_IMAGE_TEX_PADDING,
                                 extension_s,
                                 extension_t,
                                 pixels);
  });

  dscene.image_texture_tile_descriptors.tag_modified();

  if (ok) {
    LOG_TRACE << "Load image tile: " << loader.name() << ", mip level " << miplevel << " (" << x
              << " " << y << ")";
  }
  else {
    LOG_WARNING << "Failed to load image tile: " << loader.name() << ", mip level " << miplevel
                << " (" << x << " " << y << ")";
  }

  /* Mark image for deferred GPU update, after pixels have been loaded to all devices.
   * Insert GPU update and update tile descriptor under the same device lock.
   *
   * This is copied by the next GPU tile loading round, also for CPU cache misses.
   * Copying a pooled tile image on every CPU cache miss is not needed. */
  const thread_scoped_lock device_lock(device_mutex);

  /* Another thread should never loaded the same tile concurrently, but
   * guard against it just in cast. */
  if (kernel_tile_descriptor_loaded(r_tile_descriptor)) {
    assert(!"Image cache tile loaded by another thread");
    free_tile(tile_descriptor, false);
    return;
  }

  if (!ok) {
    /* Release the slot for another tile on failed to load. */
    free_tile(tile_descriptor, false);
    r_tile_descriptor = KERNEL_TILE_LOAD_FAILED;
    return;
  }

  stats.load_tile(bit_index);

  if (!device.has_unified_image_memory_all()) {
    deferred_updates.insert(&mem);
  }

  /* Atomic store so render threads reading the descriptor without a lock
   * see the pixels written above. */
  std::atomic_ref(r_tile_descriptor).store(tile_descriptor);
}

/* Find the mip level that contains the tile index. */
static int image_tile_find_miplevel(const KernelTileDescriptor *levels,
                                    const int tile_levels,
                                    const size_t tile_idx,
                                    size_t &r_level_start)
{
  int miplevel = 0;
  size_t level_start = 0;
  for (int m = 0; m < tile_levels; m++) {
    const size_t level_offset = levels[m] - tile_levels;
    if (tile_idx < level_offset) {
      break;
    }
    level_start = level_offset;
    miplevel = m;
  }
  r_level_start = level_start;
  return miplevel;
}

/* Atomically claim a tile for loading by this thread. Fails if the tile is loaded,
 * failed or being loaded by another thread. */
static bool image_tile_claim_load(KernelTileDescriptor &r_tile_descriptor)
{
  KernelTileDescriptor expected = KERNEL_TILE_LOAD_NONE;
  return std::atomic_ref(r_tile_descriptor)
      .compare_exchange_strong(expected, KERNEL_TILE_LOAD_IN_PROGRESS);
}

void ImageCache::load_requested_tiles(Device &device,
                                      DeviceScene &dscene,
                                      const KernelImageTexture &tex,
                                      ImageLoader &loader,
                                      const ImageMetaData &metadata,
                                      const int miplevel_offset,
                                      const uint8_t *access_state)
{
  const int tile_size = metadata.tile_size;
  const InterpolationType interpolation = InterpolationType(tex.interpolation);
  const ExtensionType extension_s = ExtensionType(tex.extension_s);
  const ExtensionType extension_t = ExtensionType(tex.extension_t);
  const size_t base_offset = tex.tile_descriptor_offset + tex.tile_levels;

  KernelTileDescriptor *descriptors = dscene.image_texture_tile_descriptors.data() + base_offset;
  const KernelTileDescriptor *levels = dscene.image_texture_tile_descriptors.data() +
                                       tex.tile_descriptor_offset;

  /* Scan access state for this image's tiles. */
  for (size_t tile_idx = 0; tile_idx < tex.tile_num; tile_idx++) {
    if (!(access_state[base_offset + tile_idx] & KERNEL_TILE_ACCESS_REQUESTED)) {
      continue;
    }

    /* Skip if already loaded, failed or being loaded by another thread. */
    if (!image_tile_claim_load(descriptors[tile_idx])) {
      continue;
    }

    /* Find miplevel for this tile index, and compute tile pixel coordinates. */
    size_t level_start;
    const int miplevel = image_tile_find_miplevel(levels, tex.tile_levels, tile_idx, level_start);
    const size_t idx_in_level = tile_idx - level_start;
    const int mip_width = image_dimension_at_mip_level(tex.width, miplevel);
    const size_t tiles_x = divide_up(mip_width, tile_size);
    const size_t tile_y = idx_in_level / tiles_x;
    const size_t tile_x = idx_in_level % tiles_x;
    const size_t x = tile_x * tile_size;
    const size_t y = tile_y * tile_size;

    load_tile(device,
              dscene,
              loader,
              metadata,
              interpolation,
              extension_s,
              extension_t,
              miplevel + miplevel_offset,
              x,
              y,
              base_offset + tile_idx,
              descriptors[tile_idx]);
  }
}

void ImageCache::load_requested_tile(Device &device,
                                     DeviceScene &dscene,
                                     const KernelImageTexture &tex,
                                     KernelTileDescriptor &r_tile_descriptor,
                                     int miplevel,
                                     int x,
                                     int y,
                                     ImageLoader &loader,
                                     const ImageMetaData &metadata,
                                     const int miplevel_offset)
{
  /* This is called by the CPU kernel to immediately load a tile. */

  /* Wait while another thread loads the tile, or load it if we can claim it. */
  OIIO::atomic_backoff backoff;
  while (true) {
    const KernelTileDescriptor tile_descriptor = std::atomic_ref(r_tile_descriptor).load();
    if (kernel_tile_descriptor_loaded(tile_descriptor) ||
        tile_descriptor == KERNEL_TILE_LOAD_FAILED)
    {
      return;
    }
    if (tile_descriptor == KERNEL_TILE_LOAD_NONE && image_tile_claim_load(r_tile_descriptor)) {
      break;
    }
    backoff();
  }

  const InterpolationType interpolation = InterpolationType(tex.interpolation);
  const ExtensionType extension_s = ExtensionType(tex.extension_s);
  const ExtensionType extension_t = ExtensionType(tex.extension_t);
  const size_t bit_index = &r_tile_descriptor - dscene.image_texture_tile_descriptors.data();

  load_tile(device,
            dscene,
            loader,
            metadata,
            interpolation,
            extension_s,
            extension_t,
            miplevel + miplevel_offset,
            x,
            y,
            bit_index,
            r_tile_descriptor);
}

/* Statistics. */

void ImageCache::collect_statistics(DeviceScene &dscene,
                                    const KernelImageTexture &tex,
                                    const ImageMetaData &metadata,
                                    ImageTileStats &tile_stats)
{
  if (tex.tile_descriptor_offset == KERNEL_TILE_LOAD_NONE) {
    return;
  }

  const KernelTileDescriptor *tile_descriptors = dscene.image_texture_tile_descriptors.data() +
                                                 tex.tile_descriptor_offset + tex.tile_levels;
  const KernelTileDescriptor *levels = dscene.image_texture_tile_descriptors.data() +
                                       tex.tile_descriptor_offset;
  const uint8_t *evicted_mask = stats.evicted_mask.data() + tex.tile_descriptor_offset +
                                tex.tile_levels;

  /* Compute per-mip-level statistics. */
  const int tile_size = metadata.tile_size;
  const size_t pixel_bytes = metadata.pixel_memory_size();
  const size_t tile_bytes = tile_size * tile_size * pixel_bytes;

  for (int miplevel = 0; miplevel < tex.tile_levels; miplevel++) {
    const int width = image_dimension_at_mip_level(tex.width, miplevel);
    const int height = image_dimension_at_mip_level(tex.height, miplevel);
    const int tiles_x = divide_up(width, tile_size);
    const int tiles_y = divide_up(height, tile_size);
    const int tiles_total = tiles_x * tiles_y;

    /* Count used tiles for this mip level. Evicted tiles were used in a
     * previous render tile but are no longer loaded in memory now. */
    const size_t level_start = levels[miplevel] - tex.tile_levels;
    int tiles_loaded = 0;
    int tiles_used = 0;
    for (int i = 0; i < tiles_total; i++) {
      if (kernel_tile_descriptor_loaded(tile_descriptors[level_start + i])) {
        tiles_loaded++;
        tiles_used++;
      }
      else if (evicted_mask[level_start + i]) {
        tiles_used++;
      }
    }

    ImageMipLevelStats mip_stats;
    mip_stats.width = width;
    mip_stats.height = height;
    mip_stats.tiles_total = tiles_total;
    mip_stats.tiles_used = tiles_used;
    tile_stats.mip_levels.push_back(mip_stats);

    tile_stats.size += tiles_used * tile_bytes;
    tile_stats.loaded_size += tiles_loaded * tile_bytes;
  }
}

void ImageCache::evict_unused(const Device &device,
                              DeviceScene &dscene,
                              std::span<KernelImageTexture> image_textures,
                              const uint8_t *access_state)
{
  device_vector<KernelTileDescriptor> &tile_descriptors = dscene.image_texture_tile_descriptors;
  if (tile_descriptors.size() == 0) {
    return;
  }

  const bool cpu_only = (device.info.type == DEVICE_CPU);
  const size_t preserve_budget = size_t(DebugFlags().texture_cache.preserve_unused) * 1024 * 1024;

  /* Hold the mutex for the entire eviction pass. */
  thread_scoped_lock device_lock(device_mutex);

  /* Collect unused tiles. */
  struct UnusedTile {
    size_t global_idx;
    size_t tile_bytes;
  };

  vector<UnusedTile> unused_tiles;
  size_t num_used = 0;
  size_t num_evicted = 0;
  size_t num_preserved = 0;
  size_t preserved_bytes = 0;

  /* Free a single unused tile, updating descriptor and statistics. */
  const auto evict_tile = [&](const size_t global_idx) {
    KernelTileDescriptor &descriptor = tile_descriptors[global_idx];
    free_tile(descriptor);
    descriptor = KERNEL_TILE_LOAD_NONE;
    num_evicted++;
    stats.evict_tile(global_idx);
  };

  for (size_t img_idx = 0; img_idx < image_textures.size(); img_idx++) {
    const KernelImageTexture &tex = image_textures[img_idx];
    if (tex.tile_descriptor_offset == KERNEL_TILE_LOAD_NONE) {
      continue;
    }

    const size_t base_offset = tex.tile_descriptor_offset + tex.tile_levels;
    for (int i = 0; i < tex.tile_num; i++) {
      const size_t global_idx = base_offset + i;
      KernelTileDescriptor &descriptor = tile_descriptors[global_idx];
      if (!kernel_tile_descriptor_loaded(descriptor)) {
        continue;
      }
      if (access_state[global_idx] & KERNEL_TILE_ACCESS_USED) {
        num_used++;
        continue;
      }

      /* Look up the DeviceImage to determine host-mapped status and tile size. */
      const uint image_info_id = kernel_tile_descriptor_image_info_id(descriptor);
      DeviceImage *img = images[image_info_id];
      bool is_host_mapped = false;
      size_t tile_bytes = 0;
      if (img) {
        is_host_mapped = !cpu_only && (img->shared_pointer != nullptr);
        const size_t pixel_bytes = img->data_elements * datatype_size(img->data_type);
        const size_t tile_size_padded = img->data_height;
        tile_bytes = tile_size_padded * tile_size_padded * pixel_bytes;
      }

      if (is_host_mapped) {
        /* Host-mapped tiles are slower to sample, always evict. */
        evict_tile(global_idx);
      }
      else {
        unused_tiles.push_back({global_idx, tile_bytes});
        preserved_bytes += tile_bytes;
      }
    }
  }

  /* Evict device-resident tiles until preserved bytes fits within the budget.
   * Note this means tiles loaded earlier will be preserved, as tiles loaded later are
   * less likely to be needed often. */
  for (const UnusedTile &tile : unused_tiles) {
    if (preserved_bytes <= preserve_budget) {
      /* Within budget, preserve remaining device-resident tiles. */
      num_preserved++;
    }
    else {
      /* Over budget, evict to bring preserved bytes down. */
      evict_tile(tile.global_idx);
      preserved_bytes -= tile.tile_bytes;
    }
  }

  if (num_evicted > 0) {
    dscene.image_texture_tile_descriptors.tag_modified();
    LOG_DEBUG << "Texture cache tile eviction: " << num_evicted << " evicted, " << num_used
              << " used, " << num_preserved << " preserved (" << preserved_bytes / (1024 * 1024)
              << " MB).";
  }
}

size_t ImageCache::memory_size(DeviceScene &dscene) const
{
  return dscene.image_texture_tile_access_state.memory_size() +
         dscene.image_texture_tile_descriptors.memory_size();
}

/* Copy to device. */

void ImageCache::copy_to_device(DeviceScene &dscene)
{
  /* Copy all device memory managed by the image cache to all devices, for updates
   * outside of rendering. */
  thread_scoped_lock device_lock(device_mutex);
  copy_images_to_device_no_lock();

  dscene.image_texture_tile_descriptors.copy_to_device_if_modified();
  dscene.image_texture_tile_access_state.copy_to_device_if_modified();

  dscene.image_texture_tile_descriptors.clear_modified();
  dscene.image_texture_tile_access_state.clear_modified();
}

void ImageCache::copy_to_device(DeviceScene &dscene, DeviceQueue &queue)
{
  /* Copy data for a single GPU device during rendering. Note this may run
   * concurrently for multiple GPU devices, or CPU and GPU devices.
   *
   * We run copy_device_images which will allocate image memory on all devices,
   * which is safe to do while kernels are executing because we only allocate
   * without freeing, and load_image_info() is delayed. */
  {
    thread_scoped_lock device_lock(device_mutex);
    copy_images_to_device_no_lock();

    /* Copy updated tile descriptors for this GPU device only.
     * Note the tile access buffer is not zeroed here as we want to keep the USED
     * state until cache eviction. Some tiles may remain as REQUESTED but that's
     * fine, they will be skipped in load_requested_tiles if already loaded. */
    queue.copy_to_device(dscene.image_texture_tile_descriptors);
  }

  /* Update image info only for this GPU device. */
  queue.load_image_info();
}

void ImageCache::copy_images_to_device_no_lock()
{
  for (device_image *mem : deferred_updates) {
    mem->copy_to_device();
  }
  deferred_updates.clear();
}

CCL_NAMESPACE_END
