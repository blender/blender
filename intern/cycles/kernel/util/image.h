/* SPDX-FileCopyrightText: 2011-2022 Blender Foundation
 *
 * SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include "kernel/util/image_2d.h"

#include "util/defines.h"
#include "util/half.h"
#include "util/types_image.h"

CCL_NAMESPACE_BEGIN

#ifndef __KERNEL_GPU__
/* Make template functions private so symbols don't conflict between kernels with different
 * instruction sets. */
namespace {
#endif

#define SET_CUBIC_SPLINE_WEIGHTS(u, t) \
  { \
    u[0] = (((-1.0f / 6.0f) * t + 0.5f) * t - 0.5f) * t + (1.0f / 6.0f); \
    u[1] = ((0.5f * t - 1.0f) * t) * t + (2.0f / 3.0f); \
    u[2] = ((-0.5f * t + 0.5f) * t + 0.5f) * t + (1.0f / 6.0f); \
    u[3] = (1.0f / 6.0f) * t * t * t; \
  } \
  (void)0

template<typename TexT, typename OutT = float4> struct ImageInterpolator {

  static ccl_always_inline OutT zero()
  {
    if constexpr (std::is_same_v<OutT, float4>) {
      return zero_float4();
    }
    else {
      return 0.0f;
    }
  }

  static ccl_always_inline float4 read(const float4 r)
  {
    return r;
  }

  static ccl_always_inline float4 read(const uchar4 r)
  {
    const float f = 1.0f / 255.0f;
    return make_float4(r.x * f, r.y * f, r.z * f, r.w * f);
  }

  static ccl_always_inline float read(const uchar r)
  {
    return r * (1.0f / 255.0f);
  }

  static ccl_always_inline float read(const float r)
  {
    return r;
  }

  static ccl_always_inline float4 read(half4 r)
  {
    return half4_to_float4_image(r);
  }

  static ccl_always_inline float read(half r)
  {
    return half_to_float_image(r);
  }

  static ccl_always_inline float read(const uint16_t r)
  {
    return r * (1.0f / 65535.0f);
  }

  static ccl_always_inline float4 read(ushort4 r)
  {
    const float f = 1.0f / 65535.0f;
    return make_float4(r.x * f, r.y * f, r.z * f, r.w * f);
  }

  /* Read 2D Texture Data
   * Does not check if data request is in bounds. */
  static ccl_always_inline OutT
  read(const ccl_global TexT *data, const int x, int y, const int width, const int /*height*/)
  {
    return read(data[int64_t(y) * width + x]);
  }

  /* Read 2D Texture Data Clip
   * Returns transparent black if data request is out of bounds. */
  static ccl_always_inline OutT
  read_clip(const ccl_global TexT *data, const int x, int y, const int width, const int height)
  {
    if (x < 0 || x >= width || y < 0 || y >= height) {
      return zero();
    }
    return read(data[int64_t(y) * width + x]);
  }

  static ccl_always_inline float frac(const float x, ccl_private int *ix)
  {
    int i = float_to_int(x) - ((x < 0.0f) ? 1 : 0);
    *ix = i;
    return x - (float)i;
  }

  static ccl_always_inline int wrap_periodic(int x, const int width)
  {
    x %= width;
    if (x < 0) {
      x += width;
    }
    return x;
  }

  static ccl_always_inline int wrap_clamp(const int x, const int width)
  {
    return clamp(x, 0, width - 1);
  }

  static ccl_always_inline int wrap_mirror(const int x, const int width)
  {
    const int m = abs(x + (x < 0)) % (2 * width);
    if (m >= width) {
      return 2 * width - m - 1;
    }
    return m;
  }

  /* Wrap a single sample index, returns false if the sample is in the clip region. */
  static ccl_always_inline bool wrap_closest(const uint extension, int &x, const int width)
  {
    switch (extension) {
      case EXTENSION_REPEAT:
        x = wrap_periodic(x, width);
        return true;
      case EXTENSION_CLIP:
        return (x >= 0 && x < width);
      case EXTENSION_EXTEND:
        x = wrap_clamp(x, width);
        return true;
      case EXTENSION_MIRROR:
        x = wrap_mirror(x, width);
        return true;
      default:
        kernel_assert(0);
        return false;
    }
  }

  /* Clip indices are not wrapped, out of bounds reads are handled by read_clip. */
  static ccl_always_inline bool wrap_linear(const uint extension, int &x, int &nx, const int width)
  {
    switch (extension) {
      case EXTENSION_REPEAT:
        x = wrap_periodic(x, width);
        nx = wrap_periodic(x + 1, width);
        return true;
      case EXTENSION_CLIP:
        /* No linear samples are inside the clip region. */
        nx = x + 1;
        return !(x < -1 || x >= width);
      case EXTENSION_EXTEND:
        nx = wrap_clamp(x + 1, width);
        x = wrap_clamp(x, width);
        return true;
      case EXTENSION_MIRROR:
        nx = wrap_mirror(x + 1, width);
        x = wrap_mirror(x, width);
        return true;
      default:
        kernel_assert(0);
        return false;
    }
  }

  static ccl_always_inline bool wrap_cubic(
      const uint extension, int &x, int &px, int &nx, int &nnx, const int width)
  {
    switch (extension) {
      case EXTENSION_REPEAT:
        x = wrap_periodic(x, width);
        px = wrap_periodic(x - 1, width);
        nx = wrap_periodic(x + 1, width);
        nnx = wrap_periodic(x + 2, width);
        return true;
      case EXTENSION_CLIP:
        /* No cubic samples are inside the clip region. */
        px = x - 1;
        nx = x + 1;
        nnx = x + 2;
        return !(x < -2 || x > width);
      case EXTENSION_EXTEND:
        px = wrap_clamp(x - 1, width);
        nx = wrap_clamp(x + 1, width);
        nnx = wrap_clamp(x + 2, width);
        x = wrap_clamp(x, width);
        return true;
      case EXTENSION_MIRROR:
        px = wrap_mirror(x - 1, width);
        nx = wrap_mirror(x + 1, width);
        nnx = wrap_mirror(x + 2, width);
        x = wrap_mirror(x, width);
        return true;
      default:
        kernel_assert(0);
        return false;
    }
  }

  /* ********  2D interpolation ******** */

  static ccl_always_inline OutT interp_closest(const ccl_global KernelImageInfo &info,
                                               const float x,
                                               float y)
  {
    const int width = info.width;
    const int height = info.height;
    int ix, iy;
    frac(x, &ix);
    frac(y, &iy);

    if (!wrap_closest(info.extension_s, ix, width) || !wrap_closest(info.extension_t, iy, height))
    {
      return zero();
    }

    const ccl_global TexT *data = (const ccl_global TexT *)info.data;
    return read(data, ix, iy, width, height);
  }

  static ccl_always_inline OutT interp_linear(const ccl_global KernelImageInfo &info,
                                              const float x,
                                              float y)
  {
    const int width = info.width;
    const int height = info.height;

    /* A -0.5 offset is used to center the linear samples around the sample point. */
    int ix, iy;
    int nix, niy;
    const float tx = frac(x - 0.5f, &ix);
    const float ty = frac(y - 0.5f, &iy);
    const ccl_global TexT *data = (const ccl_global TexT *)info.data;

    if (!wrap_linear(info.extension_s, ix, nix, width) ||
        !wrap_linear(info.extension_t, iy, niy, height))
    {
      return zero();
    }

    if (info.extension_s == EXTENSION_CLIP || info.extension_t == EXTENSION_CLIP) {
      return (1.0f - ty) * (1.0f - tx) * read_clip(data, ix, iy, width, height) +
             (1.0f - ty) * tx * read_clip(data, nix, iy, width, height) +
             ty * (1.0f - tx) * read_clip(data, ix, niy, width, height) +
             ty * tx * read_clip(data, nix, niy, width, height);
    }

    return (1.0f - ty) * (1.0f - tx) * read(data, ix, iy, width, height) +
           (1.0f - ty) * tx * read(data, nix, iy, width, height) +
           ty * (1.0f - tx) * read(data, ix, niy, width, height) +
           ty * tx * read(data, nix, niy, width, height);
  }

  static ccl_always_inline OutT interp_cubic(const ccl_global KernelImageInfo &info,
                                             const float x,
                                             float y)
  {
    const int width = info.width;
    const int height = info.height;

    /* A -0.5 offset is used to center the cubic samples around the sample point. */
    int ix, iy;
    const float tx = frac(x - 0.5f, &ix);
    const float ty = frac(y - 0.5f, &iy);

    int pix, piy;
    int nix, niy;
    int nnix, nniy;

    if (!wrap_cubic(info.extension_s, ix, pix, nix, nnix, width) ||
        !wrap_cubic(info.extension_t, iy, piy, niy, nniy, height))
    {
      return zero();
    }

    const ccl_global TexT *data = (const ccl_global TexT *)info.data;
    const int xc[4] = {pix, ix, nix, nnix};
    const int yc[4] = {piy, iy, niy, nniy};
    float u[4], v[4];

    /* Some helper macros to keep code size reasonable.
     * Lets the compiler inline all the matrix multiplications.
     */
#define DATA(x, y) (read_clip(data, xc[x], yc[y], width, height))
#define TERM(col) \
  (v[col] * \
   (u[0] * DATA(0, col) + u[1] * DATA(1, col) + u[2] * DATA(2, col) + u[3] * DATA(3, col)))

    SET_CUBIC_SPLINE_WEIGHTS(u, tx);
    SET_CUBIC_SPLINE_WEIGHTS(v, ty);

    /* Actual interpolation. */
    return TERM(0) + TERM(1) + TERM(2) + TERM(3);
#undef TERM
#undef DATA
  }

  static ccl_always_inline OutT interp(const ccl_global KernelImageInfo &info,
                                       const float x,
                                       float y)
  {
    switch (info.interpolation) {
      case INTERPOLATION_CLOSEST:
        return interp_closest(info, x, y);
      case INTERPOLATION_LINEAR:
        return interp_linear(info, x, y);
      default:
        return interp_cubic(info, x, y);
    }
  }
};

#undef SET_CUBIC_SPLINE_WEIGHTS

ccl_device float4 kernel_image_interp(KernelGlobals kg,
                                      ccl_private ShaderData *sd,
                                      const int image_texture_id,
                                      dual2 uv,
                                      const float4 missing_rgba)
{
  if (image_texture_id == KERNEL_IMAGE_NONE) {
    return missing_rgba;
  }
  const ccl_global KernelImageTexture &tex = kernel_data_fetch(image_textures, image_texture_id);
  const ccl_global KernelImageInfo *info;

  float2 xy = zero_float2();

  if (tex.tile_descriptor_offset != UINT_MAX) {
    /* Wrapping. */
    if (!kernel_image_tile_wrap(
            ExtensionType(tex.extension_s), ExtensionType(tex.extension_t), uv.val))
    {
      return zero_float4();
    }

    /* Tile mapping */
    const KernelTileDescriptor tile_descriptor = kernel_image_tile_map(
        kg, sd, tex, image_texture_id, uv, xy);

    if (!kernel_tile_descriptor_loaded(tile_descriptor)) {
      return (tile_descriptor == KERNEL_TILE_LOAD_FAILED) ? missing_rgba : tex.average_color;
    }

    info = &kernel_data_fetch(image_info, kernel_tile_descriptor_image_info_id(tile_descriptor));
  }
  else {
    /* Full image sampling. */
    if (tex.image_info_id == KERNEL_IMAGE_NONE) {
      return missing_rgba;
    }

    /* Convert to pixel space. */
    info = &kernel_data_fetch(image_info, tex.image_info_id);
    xy = make_float2(uv.val.x * info->width, uv.val.y * info->height);
  }

  if (UNLIKELY(!info->data)) {
    return zero_float4();
  }

  switch (info->data_type) {
    case IMAGE_DATA_TYPE_HALF: {
      const float f = ImageInterpolator<half, float>::interp(*info, xy.x, xy.y);
      return make_float4(f, f, f, 1.0f);
    }
    case IMAGE_DATA_TYPE_BYTE: {
      const float f = ImageInterpolator<uchar, float>::interp(*info, xy.x, xy.y);
      return make_float4(f, f, f, 1.0f);
    }
    case IMAGE_DATA_TYPE_USHORT: {
      const float f = ImageInterpolator<uint16_t, float>::interp(*info, xy.x, xy.y);
      return make_float4(f, f, f, 1.0f);
    }
    case IMAGE_DATA_TYPE_FLOAT: {
      const float f = ImageInterpolator<float, float>::interp(*info, xy.x, xy.y);
      return make_float4(f, f, f, 1.0f);
    }
    case IMAGE_DATA_TYPE_HALF4:
      return ImageInterpolator<half4>::interp(*info, xy.x, xy.y);
    case IMAGE_DATA_TYPE_BYTE4:
      return ImageInterpolator<uchar4>::interp(*info, xy.x, xy.y);
    case IMAGE_DATA_TYPE_USHORT4:
      return ImageInterpolator<ushort4>::interp(*info, xy.x, xy.y);
    case IMAGE_DATA_TYPE_FLOAT4:
      return ImageInterpolator<float4>::interp(*info, xy.x, xy.y);
    default:
      kernel_assert(0);
      return missing_rgba;
  }
}

ccl_device_forceinline float4 kernel_image_interp_with_udim(KernelGlobals kg,
                                                            ccl_private ShaderData *sd,
                                                            const int udim_id,
                                                            dual2 uv,
                                                            const float4 missing_rgba)
{
  const int image_texture_id = kernel_image_udim_map(kg, udim_id, uv.val);
  if (image_texture_id == KERNEL_IMAGE_NONE) {
    return missing_rgba;
  }

  return kernel_image_interp(kg, sd, image_texture_id, uv, missing_rgba);
}

#ifndef __KERNEL_GPU__
} /* Namespace. */
#endif

CCL_NAMESPACE_END
