/* SPDX-FileCopyrightText: 2011-2022 Blender Foundation
 *
 * SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include "util/defines.h"
#include "util/transform.h"

#ifndef __KERNEL_GPU__
#  include <climits>
#  include <functional>
#endif

CCL_NAMESPACE_BEGIN

/* Color to use when images are not found. */
#define IMAGE_MISSING_RGBA make_float4(1, 0, 1, 1)
#define IMAGE_MISSING_RGB make_float3(1, 0, 1)

#define KERNEL_IMAGE_NONE INT_MAX

/* Interpolation types for images. */
enum InterpolationType {
  INTERPOLATION_NONE = 255,
  INTERPOLATION_LINEAR = 0,
  INTERPOLATION_CLOSEST = 1,
  INTERPOLATION_CUBIC = 2,
  INTERPOLATION_SMART = 3,

  INTERPOLATION_NUM_TYPES,
};

/* Image data types supported by the kernel. */
enum ImageDataType {
  IMAGE_DATA_TYPE_FLOAT4 = 0,
  IMAGE_DATA_TYPE_BYTE4 = 1,
  IMAGE_DATA_TYPE_HALF4 = 2,
  IMAGE_DATA_TYPE_FLOAT = 3,
  IMAGE_DATA_TYPE_BYTE = 4,
  IMAGE_DATA_TYPE_HALF = 5,
  IMAGE_DATA_TYPE_USHORT4 = 6,
  IMAGE_DATA_TYPE_USHORT = 7,
  IMAGE_DATA_TYPE_NANOVDB_FLOAT = 8,
  IMAGE_DATA_TYPE_NANOVDB_FLOAT3 = 9,
  IMAGE_DATA_TYPE_NANOVDB_FLOAT4 = 10,
  IMAGE_DATA_TYPE_NANOVDB_FPN = 11,
  IMAGE_DATA_TYPE_NANOVDB_FP16 = 12,
  IMAGE_DATA_TYPE_NANOVDB_EMPTY = 13,

  IMAGE_DATA_NUM_TYPES
};

ccl_device_inline bool is_nanovdb_type(int type)
{
  return (type >= IMAGE_DATA_TYPE_NANOVDB_FLOAT && type <= IMAGE_DATA_TYPE_NANOVDB_EMPTY);
}

ccl_device_inline int image_data_type_channels(const ImageDataType type)
{
  switch (type) {
    case IMAGE_DATA_TYPE_FLOAT4:
    case IMAGE_DATA_TYPE_BYTE4:
    case IMAGE_DATA_TYPE_HALF4:
    case IMAGE_DATA_TYPE_USHORT4:
    case IMAGE_DATA_TYPE_NANOVDB_FLOAT4:
      return 4;
    case IMAGE_DATA_TYPE_NANOVDB_FLOAT3:
      return 3;
    case IMAGE_DATA_TYPE_FLOAT:
    case IMAGE_DATA_TYPE_BYTE:
    case IMAGE_DATA_TYPE_HALF:
    case IMAGE_DATA_TYPE_USHORT:
    case IMAGE_DATA_TYPE_NANOVDB_FLOAT:
    case IMAGE_DATA_TYPE_NANOVDB_FPN:
    case IMAGE_DATA_TYPE_NANOVDB_FP16:
      return 1;
    case IMAGE_DATA_TYPE_NANOVDB_EMPTY:
      return 0;
    case IMAGE_DATA_NUM_TYPES:
      break;
  }
  return 4;
}

ccl_device_forceinline int image_dimension_at_mip_level(int size, int miplevel)
{
  /* Shift to divide by power 2^miplevel. For the case where the other dimension
   * is large, clamp so this dimension stays at 1 while the other keeps halving. */
  return max(1, size >> miplevel);
}

/* Alpha types
 * How to treat alpha in images. */
enum ImageAlphaType {
  IMAGE_ALPHA_UNASSOCIATED = 0,
  IMAGE_ALPHA_ASSOCIATED = 1,
  IMAGE_ALPHA_CHANNEL_PACKED = 2,
  IMAGE_ALPHA_IGNORE = 3,
  IMAGE_ALPHA_AUTO = 4,

  IMAGE_ALPHA_NUM_TYPES,
};

/* Image format types */
enum ImageFormatType {
  IMAGE_FORMAT_PLAIN,
  IMAGE_FORMAT_EQUIANGULAR,
};

/* Extension types for images.
 *
 * Defines how the image is extrapolated past its original bounds. */
enum ExtensionType {
  /* Cause the image to repeat horizontally and vertically. */
  EXTENSION_REPEAT = 0,
  /* Extend by repeating edge pixels of the image. */
  EXTENSION_EXTEND = 1,
  /* Clip to image size and set exterior pixels as transparent. */
  EXTENSION_CLIP = 2,
  /* Repeatedly flip the image horizontally and vertically. */
  EXTENSION_MIRROR = 3,

  EXTENSION_NUM_TYPES,
};

/* Kernel data structure describing device image objects. */
struct KernelImageInfo {
  /* Pointer, offset or image/texture object depending on device. */
  uint64_t data = 0;
  /* Data Type */
  uint8_t data_type = IMAGE_DATA_NUM_TYPES;
  /* Interpolation and extension type, `extension_s` is for the horizontal axis
   * and `extension_t` for the vertical axis. */
  uint8_t interpolation = INTERPOLATION_NONE;
  uint8_t extension_s = EXTENSION_REPEAT;
  uint8_t extension_t = EXTENSION_REPEAT;
  /* Dimensions. */
  uint width = 0;
  uint height = 0;
  float inv_width = 0.0f;
  float inv_height = 0.0f;
};

/* KernelImageTexture index for UDIM tile. */
struct KernelImageUDIM {
  int tile;
  int image_texture_id;
};

/* Tile descriptor load status. Values lower than these mean the tile has been
 * successfully loaded, and the value encodes where the tile is stored.
 * - LOAD_NONE: Tile is not in memory.
 * - LOAD_FAILED: Tile loading failed, will not try again.
 * - LOAD_IN_PROGRESS: A host thread is loading this tile.
 */
#define KERNEL_TILE_LOAD_NONE 0xFFFFFFFFU
#define KERNEL_TILE_LOAD_FAILED (KERNEL_TILE_LOAD_NONE - 1)
#define KERNEL_TILE_LOAD_IN_PROGRESS (KERNEL_TILE_LOAD_NONE - 2)

/* Tile access state, written by the kernel and read back by the host.
 * - NONE: Tile has not been accessed since the last clear.
 * - REQUESTED: Kernel hit a cache miss on this tile, it needs to be loaded.
 * - USED: Tile was accessed since the last clear.
 *
 * Almost all tiles will progress from REQUESTED to USED, but with dependent
 * texture lookups it is possible a requested tile does not actually get used
 * because the request was based on a tile that was not yet loaded and used
 * the average color instead.
 *
 * This is a bitflag so we can OR these states from multiple devices.
 */
#define KERNEL_TILE_ACCESS_NONE 0
#define KERNEL_TILE_ACCESS_REQUESTED (1 << 0)
#define KERNEL_TILE_ACCESS_USED (1 << 1)

/* Kernel data structure for image textures.
 *
 * This describes a logical image texture for the shading system, that may be stored
 * in one or more device image objects described by KernelImageInfo. This is to
 * support on demand loading of tiles. */
struct KernelImageTexture {
  /* Index into image object map. */
  uint image_info_id = KERNEL_IMAGE_NONE;
  /* Tile descriptor offset and count in image_texture_tile_descriptors. */
  uint tile_descriptor_offset = KERNEL_TILE_LOAD_NONE;
  int tile_size_shift = 0;
  int tile_levels = 0;
  int tile_num = 0;
  /* Image dimensions */
  int width = 0;
  int height = 0;
  /* Interpolation and extension type, `extension_s` is for the horizontal axis
   * and `extension_t` for the vertical axis. */
  uint8_t interpolation = INTERPOLATION_NONE;
  uint8_t extension_s = EXTENSION_REPEAT;
  uint8_t extension_t = EXTENSION_REPEAT;
  /* Transform for 3D textures. */
  uint8_t use_transform_3d = false;
  /* Number of channels, also available when only some tiles are loaded. */
  uint8_t channels = 0;
  Transform transform_3d = transform_zero();
  /* Fallback or fixed color. */
  float4 average_color = zero_float4();
};

#define KERNEL_IMAGE_TEX_PADDING 2

using KernelTileDescriptor = uint;

ccl_device_inline KernelTileDescriptor kernel_tile_descriptor_encode(const uint image_info_id,
                                                                     const uint offset)
{
  return image_info_id | (offset << 24);
}

ccl_device_inline uint kernel_tile_descriptor_image_info_id(const KernelTileDescriptor tile)
{
  return tile & 0xffffff;
}

ccl_device_inline uint kernel_tile_descriptor_offset(const KernelTileDescriptor tile)
{
  return tile >> 24;
}

ccl_device_inline bool kernel_tile_descriptor_loaded(const KernelTileDescriptor tile)
{
  return tile < KERNEL_TILE_LOAD_IN_PROGRESS;
}

#ifndef __KERNEL_GPU__
class DeviceQueue;
using KernelImageLoadRequestedCPU =
    std::function<void(size_t, int, int, int, KernelTileDescriptor &tile_descriptor)>;
using KernelImageLoadRequestedGPU = std::function<void(DeviceQueue &)>;
#endif

CCL_NAMESPACE_END
