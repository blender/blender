/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#include <fmt/format.h>

#include "vk_backend.hh"
#include "vk_texture_pool.hh"

#include "BKE_global.hh"

#include "CLG_log.h"

namespace blender {

static CLG_LogRef LOG = {"gpu.vulkan"};

namespace detail {
/* Wrap non-hardcoded arguments of VkImageCreateInfo as tuple of lvalues.
 * Keep in sync with `VKTexturePool::acquire_texture_impl()`. */
constexpr auto tie(const VkImageCreateInfo &info)
{
  return std::tie(info.format,
                  info.imageType,
                  info.flags,
                  info.usage,
                  info.extent.width,
                  info.extent.height,
                  info.extent.depth,
                  info.arrayLayers,
                  info.mipLevels);
}
}  // namespace detail

/* DefaultHash implementation over non-hardcoded arguments of VkImageCreateInfo.
 * Keep in sync with `VKTexturePool::acquire_texture()`. */
template<> struct DefaultHash<VkImageCreateInfo> {
  constexpr uint64_t operator()(const VkImageCreateInfo &value) const
  {
    const auto &[_1, _2, _3, _4, _5, _6, _7, _8, _9] = detail::tie(value);
    return get_default_hash(_1, _2, _3, _4, get_default_hash(_5, _6, _7, _8, _9));
  }
};

namespace gpu {

uint64_t VKMemorySegment::hash() const
{
  return get_default_hash(offset, size);
}

uint64_t VKImageInfo::hash() const
{
  return get_default_hash(create_info, allocation, segment);
}

bool VKImageInfo::operator==(const VKImageInfo &o) const
{
  return std::tuple_cat(detail::tie(create_info), std::tie(allocation, segment)) ==
         std::tuple_cat(detail::tie(o.create_info), std::tie(o.allocation, o.segment));
}

static VKResourceWithHandle<VkImage> create_and_bind_vk_image(const VKImageInfo &info,
                                                              const std::string &name_str)
{
  VKDevice &device = VKBackend::get().device;

  /* Create VkImage handle from provided VkImageCreateInfo */
  VkImage image;
  VkResult create_result = device.functions.vkCreateImage(
      device.vk_handle(), &info.create_info, nullptr, &image);
  UNUSED_VARS_NDEBUG(create_result);
  BLI_assert(create_result == VK_SUCCESS);

  /* Bind VkImage handle to provided VmaAllocation. */
  VkResult bind_result = vmaBindImageMemory2(
      device.mem_allocator_get(), info.allocation, info.segment.offset, image, nullptr);
  UNUSED_VARS_NDEBUG(bind_result);
  BLI_assert(bind_result == VK_SUCCESS);

  /* Register VkImage handle as resource for synchronization. */
  bool use_subresource_tracking = info.create_info.arrayLayers > 1 ||
                                  info.create_info.mipLevels > 1;
  /* `VK_NULL_HANDLE` on purpose: the `AllocationHandle` owns the allocation; passing it here
   * would double-free it in `vmaDestroyImage`. */
  ResourceHandle resource_handle = device.resources.add_aliased_image(
      image, use_subresource_tracking, VK_NULL_HANDLE, name_str.c_str());

  return {.resource_handle = resource_handle, .vk_handle = image};
}

/* Query memory requirements from VkImageCreateInfo. If VK_KHR_MAINTENANCE4 is supported,
 * we avoid instantiating a VkImage handle. Otherwise, the image handle is destroyed as a
 * matching handle is provided by VKImageCache. */
inline VkMemoryRequirements get_image_memory_requirements(const VkImageCreateInfo &image_info)
{
  VKDevice &device = VKBackend::get().device;
  VkMemoryRequirements2 reqs_out = {.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2};

  if (device.extensions_get().maintenance4) {
    VkDeviceImageMemoryRequirements reqs_info = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_IMAGE_MEMORY_REQUIREMENTS,
        .pNext = nullptr,
        .pCreateInfo = &image_info,
        .planeAspect = VK_IMAGE_ASPECT_NONE,
    };
    device.functions.vkGetDeviceImageMemoryRequirementsKHR(
        device.vk_handle(), &reqs_info, &reqs_out);
  }
  else {
    VkImage image = VK_NULL_HANDLE;
    VkResult result = device.functions.vkCreateImage(
        device.vk_handle(), &image_info, nullptr, &image);
    UNUSED_VARS_NDEBUG(result);
    BLI_assert(result == VK_SUCCESS);

    VkImageMemoryRequirementsInfo2 reqs_info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2,
        .pNext = nullptr,
        .image = image,
    };
    device.functions.vkGetImageMemoryRequirements2(device.vk_handle(), &reqs_info, &reqs_out);
    device.functions.vkDestroyImage(device.vk_handle(), image, nullptr);
  }

  return reqs_out.memoryRequirements;
}

VKResourceWithHandle<VkImage> VKImageCache::get_or_create(const VKImageInfo &info)
{
  /* If a bound VkImage handle exists in the map, reset its counter and return it. */
  VKImageHandle *image_handle = cache_.lookup_ptr(info);
  if (image_handle) {
    image_handle->unused_cycles_count = 0;
    return image_handle->resource;
  }

  /* Generate debug label name, if one is needed in the rendergraph. */
  std::string name_str;
  if (G.debug & G_DEBUG_GPU) {
    name_str = fmt::format("VkImageFromPool_{}", cache_.size());
  }

  /* Otherwise, create VkImage handle and insert into cache. */
  VKResourceWithHandle<VkImage> resource = create_and_bind_vk_image(info, name_str);
  cache_.add_new(info, {.resource = resource});

  return resource;
}

Vector<VKImageView> VKImageCache::take_image_views(const VKImageInfo &info)
{
  VKImageHandle &image_handle = cache_.lookup(info);
  return std::move(image_handle.image_views);
}

void VKImageCache::store_image_views(const VKImageInfo &info, Vector<VKImageView> image_views)
{
  VKImageHandle &image_handle = cache_.lookup(info);
  image_handle.image_views = std::move(image_views);
}

void VKImageCache::reset_unused_cycles_count(const VKImageInfo &info)
{
  VKImageHandle *image_handle = cache_.lookup_ptr(info);
  BLI_assert_msg(image_handle,
                 "Uninitialized VkImage passed to VKImageCache::reset_unused_cycles_count()");
  image_handle->unused_cycles_count = 0;
}

void VKImageCache::reset(bool force_reset)
{
  /* Iterate cache; add keys of images hitting `unused_cycles_count` to `unused_images`.  */
  Vector<VKImageInfo> unused_keys;
  for (decltype(cache_)::MutableItem item : cache_.items()) {
    if (force_reset == true || item.value.unused_cycles_count >= max_unused_cycles_) {
      unused_keys.append(item.key);
    }
    else {
      item.value.unused_cycles_count++;
    }
  }

  /* Remove unused images from cache and release the pool's reference to them. */
  for (const VKImageInfo &key : unused_keys) {
    VKImageHandle handle = cache_.pop(key);
    VKDevice &device = VKBackend::get().device;
    device.resources.deref_resource(handle.resource.resource_handle);
  }
}

void VKImageCache::discard_all_of(VmaAllocation allocation)
{
  /* Gather images bound to the provided allocation. */
  Vector<VKImageInfo> unused_keys;
  for (const VKImageInfo &key : cache_.keys()) {
    if (key.allocation == allocation) {
      unused_keys.append(key);
    }
  }

  /* Remove unused images from cache and release the pool's reference to them. */
  for (const VKImageInfo &key : unused_keys) {
    VKImageHandle handle = cache_.pop(key);
    VKDevice &device = VKBackend::get().device;
    device.resources.deref_resource(handle.resource.resource_handle);
  }
}

std::optional<VKMemorySegment> VKTexturePool::AllocationHandle::acquire(
    VkMemoryRequirements requirements)
{
  /* `memoryType` uses 0 as special value to indicate no memory type restrictions.
   * If there are restrictions, we check as a mask against `memoryTypeBits`. */
  uint32_t memory_type_bit = 1u << allocation_info.memoryType;
  if (allocation_info.memoryType != 0 && !bool(requirements.memoryTypeBits & memory_type_bit)) {
    return {};
  }

  /* Find the first compatible segment. If a segment is found, we keep the iterator
   * to modify the existing segment in the list, as it may be shrunk or split. */
  auto found_segment = std::ranges::find_if(segments, [&](const VKMemorySegment &segment) {
    VkDeviceSize aligned_offset = ceil_to_multiple_ul(segment.offset, requirements.alignment);
    VkDeviceSize remaining_size = segment.size - (aligned_offset - segment.offset);
    return
        /* Check: the aligned offset does not lie past the segment's end. */
        aligned_offset < segment.offset + segment.size &&
        /* Check: the segment's remaining size is large enough. */
        remaining_size >= requirements.size;
  });
  if (found_segment == segments.end()) {
    return {};
  }

  /* The return segment is split from the found segment, starting at the aligned offset. This
   * implies there are now segments before/after it. */
  VkDeviceSize aligned_offset = ceil_to_multiple_ul(found_segment->offset, requirements.alignment);
  VKMemorySegment segment = {.offset = aligned_offset, .size = requirements.size};
  VKMemorySegment segment_prev = {.offset = found_segment->offset,
                                  .size = segment.offset - found_segment->offset};
  VKMemorySegment segment_next = {.offset = segment.offset + segment.size,
                                  .size = found_segment->size - segment.size - segment_prev.size};

  /* Depending on the segments before/after, we shrink/split/remove the stored segment. */
  if (segment_prev.size > 0 && segment_next.size > 0) {
    *found_segment = segment_next;
    segments.insert(found_segment, segment_prev);
  }
  else if (segment_prev.size > 0) {
    *found_segment = segment_prev;
  }
  else if (segment_next.size > 0) {
    *found_segment = segment_next;
  }
  else {
    segments.erase(found_segment);
  }

  /* Remove allocation offset from the segment. `vmaBindImageMemory()` expects
   * an offset that is local to the allocation.*/
  segment.offset -= allocation_info.offset;

  return segment;
}

void VKTexturePool::AllocationHandle::release(VKMemorySegment segment)
{
  /* Re-add allocation offset to the segment, undoing removal in `AllocationHandle::acquire`. */
  segment.offset += allocation_info.offset;

  /* Find the segments directly before/after the released segment, if they exist. */
  auto segment_next = std::ranges::find_if(
      segments, [segment](VKMemorySegment next) { return segment.offset < next.offset; });
  auto segment_prev = segment_next;
  if (segment_prev != segments.begin()) {
    --segment_prev;
  }

  /* Extend the previous/next segment, if they connect to the released segment. */
  bool extend_prev = segment_prev != segments.end() &&
                     segment.offset == (segment_prev->offset + segment_prev->size);
  bool extend_next = segment_next != segments.end() &&
                     segment_next->offset == (segment.offset + segment.size);
  if (extend_prev) {
    segment_prev->size += segment.size;
  }
  if (extend_next) {
    segment_next->offset = segment.offset;
    segment_next->size += segment.size;
  }

  /* If both segments are extended, we join them. If neither was extended, we
   * insert the released segment in between, as it doesn't connect to either. */
  if (extend_prev && extend_next) {
    segment_prev->size += segment_next->size - segment.size;
    segments.erase(segment_next);
  }
  else if (!(extend_prev || extend_next)) {
    segments.insert(segment_next, segment);
  }
}

void VKTexturePool::AllocationHandle::alloc(VkMemoryRequirements requirements)
{
  VKDevice &device = VKBackend::get().device;

  VmaAllocationCreateInfo create_info = {
      .flags = VMA_ALLOCATION_CREATE_CAN_ALIAS_BIT,
      .preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
      .memoryTypeBits = requirements.memoryTypeBits,
      .priority = 1.0f,
  };

  if (G.debug & G_DEBUG_GPU) {
    create_info.flags |= VMA_ALLOCATION_CREATE_USER_DATA_COPY_STRING_BIT;
    create_info.pUserData = (void *)__func__;
  }

  VkResult result = vmaAllocateMemory(
      device.mem_allocator_get(), &requirements, &create_info, &allocation, &allocation_info);
  UNUSED_VARS_NDEBUG(result);
  BLI_assert(result == VK_SUCCESS);

  /* Start with a single segment, sized to the full range of the allocation. */
  segments = {{.offset = allocation_info.offset, .size = allocation_info.size}};
}

void VKTexturePool::AllocationHandle::free()
{
  VKDiscardPool &discard_pool = VKDiscardPool::discard_pool_get();
  discard_pool.discard_allocation(allocation);
  segments = {};
}

VKTexturePool::VKTexturePool()
{
  /* VKImageCache causes sporadic crashes on many RDNA2 Mesa configs (dGPU, iGPU; #154768,
   * #155202). As Mesa has fast VkImage handle creation, it is simply not instantiated there.
   *
   * The Adreno Vulkan driver misrenders EEVEE viewport animation playback when VkImage handles
   * are re-issued from the cache. Synchronization and core validation stay silent.
   */
  if (!GPU_type_matches(GPU_DEVICE_ATI, GPU_OS_UNIX, GPU_DRIVER_OPENSOURCE) &&
      !GPU_type_matches(GPU_DEVICE_QUALCOMM, GPU_OS_ANY, GPU_DRIVER_ANY))
  {
    image_cache_ = VKImageCache();
  }
}

VKTexturePool::~VKTexturePool()
{
  if (image_cache_) {
    image_cache_->reset(true);
    image_cache_ = {};
  }
  for (TextureHandle handle : acquired_) {
    delete handle.texture;
  }
  for (AllocationHandle handle : allocations_) {
    handle.free();
  }
}

Texture *VKTexturePool::acquire_texture_impl(int3 extent,
                                             int mip_len,
                                             GPUTextureType type,
                                             TextureFormat format,
                                             eGPUTextureUsage usage,
                                             const char *name)
{
  /* Determine actual mipmap depth. */
  int mip_len_max = 1 + floorf(log2f(std::max({extent.x, extent.y, extent.z})));
  mip_len = min_ii(mip_len, mip_len_max);

  /* Initialize VKTexture return object. */
  VKTexture *texture = new VKTexture(name);
  texture->w_ = extent.x;
  texture->h_ = extent.y;
  texture->d_ = extent.z;
  texture->format_ = format;
  texture->format_flag_ = to_format_flag(format);
  texture->type_ = type;
  texture->gpu_image_usage_flags_ = usage;
  texture->mipmaps_ = mip_len;
  texture->mip_min_ = 0;
  texture->mip_max_ = mip_len - 1;
  /* R16G16F16 formats are typically not supported (<1%). */
  texture->device_format_ = format;
  if (texture->device_format_ == TextureFormat::SFLOAT_16_16_16) {
    texture->device_format_ = TextureFormat::SFLOAT_16_16_16_16;
  }
  if (texture->device_format_ == TextureFormat::SFLOAT_32_32_32) {
    texture->device_format_ = TextureFormat::SFLOAT_32_32_32_32;
  }
  /* Mirrors behavior in gpu::Texture::init_2d(...). */
  if ((texture->format_flag_ & (GPU_FORMAT_DEPTH_STENCIL | GPU_FORMAT_INTEGER)) == 0) {
    texture->sampler_state.filtering = GPU_SAMPLER_FILTERING_LINEAR;
  }

  /* Fill VkImageCreateInfo to obtain VkMemoryRequirements. */
  VkImageCreateInfo create_info = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .pNext = nullptr,
      .flags = to_vk_image_create(type, to_format_flag(format), usage) | VK_IMAGE_CREATE_ALIAS_BIT,
      .imageType = to_vk_image_type(type),
      .format = to_vk_format(format),
      .extent = texture->vk_extent_3d(0),
      .mipLevels = uint32_t(max_ii(texture->mip_count(), 1)),
      .arrayLayers = uint32_t(texture->layer_count()),
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = to_vk_image_usage(usage, to_format_flag(format), false),
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
  };
  VkMemoryRequirements requirements = get_image_memory_requirements(create_info);

  /* Info object describing the VkImage and its backing allocation. */
  VKImageInfo image_info = {.create_info = create_info};

  /* Find a compatible segment of allocated memory. */
  for (AllocationHandle allocation_handle : allocations_) {
    std::optional<VKMemorySegment> segment_opt = allocation_handle.acquire(requirements);
    if (segment_opt) {
      image_info.allocation = allocation_handle.allocation;
      image_info.segment = segment_opt.value();
      allocation_handle.unused_cycles_count = 0;
      allocations_.add_overwrite(allocation_handle);
      break;
    }
  }

  /* If no compatible region was found, allocate new memory. */
  if (image_info.allocation == VK_NULL_HANDLE) {
    VkMemoryRequirements allocation_requirements = requirements;
    allocation_requirements.size = std::max(allocation_size, requirements.size);

    AllocationHandle handle;
    handle.alloc(allocation_requirements);

    std::optional<VKMemorySegment> segment_opt = handle.acquire(requirements);
    if (segment_opt) {
      image_info.allocation = handle.allocation;
      image_info.segment = segment_opt.value();
      allocations_.add(handle);
    }
    else {
      BLI_assert_unreachable();
    }
  }

  /* Generate debug label name, attempt to associate it with texture object. */
  std::string name_str;
  if (G.debug & G_DEBUG_GPU) {
    name_str = name ? name : fmt::format("TexFromPool_{}", acquired_.size());
  }

  /* Get or create a VkImage handle and assign it to the texture. */
  if (image_cache_) {
    texture->resource_ = image_cache_->get_or_create(image_info);
    /* Reuse views of the cached image, as they are only destroyed together with the image. */
    texture->image_views_ = image_cache_->take_image_views(image_info);
  }
  else {
    texture->resource_ = create_and_bind_vk_image(image_info, name_str);
  }
  texture->vk_image_usage_ = create_info.usage;
  debug::object_label(texture->resource_.vk_handle, name_str);

  if (G.debug & G_DEBUG_GPU) {
    /* Accumulate usage data for debug log. */
    current_usage_data_.acquired_segment_size += image_info.segment.size;
    current_usage_data_.acquired_segment_size_max = std::max(
        current_usage_data_.acquired_segment_size_max, current_usage_data_.acquired_segment_size);
  }

  /* Track acquired texture and its backing image. */
  acquired_.add(TextureHandle{.texture = texture, .image_info = image_info});

  return wrap(texture);
}

void VKTexturePool::release_texture(Texture *texture)
{
  BLI_assert_msg(acquired_.contains({unwrap(texture)}),
                 "Unacquired texture passed to VKTexturePool::offset_users_count()");

  TextureHandle texture_handle = acquired_.lookup_key({unwrap(texture)});
  VKImageInfo image_info = texture_handle.image_info;
  AllocationHandle allocation_handle = allocations_.lookup_key({image_info.allocation});

  /* Avoiding WRITE_AFTER_WRITE/READ_AFTER_WRITE hazards (#161990) when reusing the same cached
   * VkImage. Reset the tracked layout to undefined so the next alias to use this memory
   * transitions from VK_IMAGE_LAYOUT_UNDEFINED, as required for memory aliasing.
   * Textures can be released without an active context, when freeing windows. */
  VKContext *context = VKContext::get();
  if (context != nullptr) {
    render_graph::VKSynchronizationNode::CreateInfo synchronization = {
        .vk_image = texture_handle.texture->vk_image_handle(),
        .vk_image_layout = VK_IMAGE_LAYOUT_GENERAL,
        .vk_image_aspect = to_vk_image_aspect_flag_bits(
            texture_handle.texture->device_format_get()),
        .vk_access_flags = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
        .reset_layout_to_undefined = true,
    };
    context->render_graph().add_node(synchronization);
  }

  if (G.debug & G_DEBUG_GPU) {
    current_usage_data_.acquired_segment_size -= image_info.segment.size;
  }

  /* Release acquired segment back to allocation. */
  allocation_handle.release(image_info.segment);
  allocations_.add_overwrite(allocation_handle);

  /* Release the pool's reference to the VkImage (the cache owns it when in use). */
  if (image_cache_) {
    image_cache_->store_image_views(image_info, std::move(texture_handle.texture->image_views_));
  }
  else {
    VKDevice &device = VKBackend::get().device;
    device.resources.deref_resource(texture_handle.texture->resource_.resource_handle);
  }

  /* Delete texture and remove it from the acquired set.
   * VKTexture destructor is skipped as VKTexture::allocation_ is VK_NULL_HANDLE. */
  acquired_.remove(texture_handle);
  delete texture_handle.texture;
}

void VKTexturePool::offset_users_count(Texture *texture, int offset)
{
  BLI_assert_msg(acquired_.contains({unwrap(texture)}),
                 "Unacquired texture passed to VKTexturePool::offset_users_count()");
  TextureHandle texture_handle = acquired_.lookup_key({unwrap(texture)});
  texture_handle.users_count += offset;
  acquired_.add_overwrite(texture_handle);
}

void VKTexturePool::reset(bool force_free)
{
  /* Iterate acquired textures. */
  for (const TextureHandle &tex : acquired_) {
    /* Reset the texture's backing image's unused cycles counter in VKImageCache. */
    if (image_cache_) {
      image_cache_->reset_unused_cycles_count(tex.image_info);
    }

    /* Ensure the internal user counter equals 0; otherwise this indicates
     * a missing `::retain()` or `::release()`. */
    BLI_assert_msg(tex.users_count == 0,
                   "Missing texture release/retain. Likely TextureFromPool::release(), "
                   "TextureFromPool::retain() or TexturePool::release_texture().");
  }

  /* Iterate allocations; gather handles hitting `unused_cycles_count`. */
  Vector<AllocationHandle> unused_allocations;
  for (AllocationHandle handle : allocations_) {
    if (handle.is_unused() && (handle.unused_cycles_count >= max_unused_cycles_ || force_free)) {
      unused_allocations.append(handle);
    }
    else {
      handle.unused_cycles_count++;
      allocations_.add_overwrite(handle);
    }
  }

  /* Remove unused allocations. */
  for (AllocationHandle handle : unused_allocations) {
    if (image_cache_) {
      image_cache_->discard_all_of(handle.allocation);
    }
    handle.free();
    allocations_.remove(handle);
  }

  /* Remove unused images from cache. */
  if (image_cache_) {
    image_cache_->reset();
  }

  /* Log debug usage data if it differs from the last `::reset()`. */
  if (G.debug & G_DEBUG_GPU) {
    /* Log debug usage data if it differs from the last `::reset()`. */
    current_usage_data_.allocation_count = allocations_.size();
    current_usage_data_.image_cache_size = image_cache_ ? image_cache_->size() : 0;

    if (!(previous_usage_data_ == current_usage_data_)) {
      log_usage_data();
    }

    /* Reset usage data; don't forget to add up persistent textures to current usage. */
    previous_usage_data_ = current_usage_data_;
    current_usage_data_ = {};
    for (const TextureHandle &tex : acquired_) {
      current_usage_data_.acquired_segment_size += tex.image_info.segment.size;
    }
  }
}

void VKTexturePool::log_usage_data()
{
  VkDeviceSize total_allocation_size = 0;
  for (const AllocationHandle &handle : allocations_) {
    total_allocation_size += handle.allocation_info.size;
  }
  float ratio = float(current_usage_data_.acquired_segment_size_max) /
                float(total_allocation_size);

  std::string log_message = fmt::format("VKTexturePool uses {}/{} mb ({:.1f}%% of {} allocations)",
                                        current_usage_data_.acquired_segment_size_max >> 20,
                                        total_allocation_size >> 20,
                                        ratio * 100.0f,
                                        current_usage_data_.allocation_count);
  if (image_cache_) {
    log_message += fmt::format(" ({} cached VkImages)", current_usage_data_.image_cache_size);
  }

  CLOG_TRACE(&LOG, "%s", log_message.c_str());
}

}  // namespace gpu
}  // namespace blender
