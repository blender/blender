/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 */

#pragma once

#include "GPU_shader_shared_utils.hh"

enum gpMaterialFlag : uint32_t {
  GP_FLAG_NONE = 0u,
  GP_STROKE_ALIGNMENT_STROKE = 1u,
  GP_STROKE_ALIGNMENT_OBJECT = 2u,
  GP_STROKE_ALIGNMENT_FIXED = 3u,
  GP_STROKE_ALIGNMENT = 0x3u,
  GP_STROKE_OVERLAP = (1u << 2u),
  GP_STROKE_TEXTURE_USE = (1u << 3u),
  GP_STROKE_TEXTURE_STENCIL = (1u << 4u),
  GP_STROKE_TEXTURE_PREMUL = (1u << 5u),
  GP_STROKE_DOTS = (1u << 6u),
  GP_STROKE_HOLDOUT = (1u << 7u),
  GP_FILL_HOLDOUT = (1u << 8u),
  GP_FILL_TEXTURE_USE = (1u << 10u),
  GP_FILL_TEXTURE_PREMUL = (1u << 11u),
  GP_FILL_TEXTURE_CLIP = (1u << 12u),
  GP_FILL_GRADIENT_USE = (1u << 13u),
  GP_FILL_GRADIENT_RADIAL = (1u << 14u),
  GP_FILL = (1u << 15u),
  GP_FILL_FLAGS = (GP_FILL_TEXTURE_USE | GP_FILL_TEXTURE_PREMUL | GP_FILL_TEXTURE_CLIP |
                   GP_FILL_GRADIENT_USE | GP_FILL_GRADIENT_RADIAL | GP_FILL_HOLDOUT | GP_FILL),
  GP_DOTS_PLACEMENT_MODE = ((1u << 16u) | (1u << 17u)),
  GP_DOTS_PLACEMENT_MODE_COUNT = 0u,
  GP_DOTS_PLACEMENT_MODE_DENSITY = (1u << 16u),
  GP_DOTS_PLACEMENT_MODE_RADIUS = (1u << 17u),
  GP_DOTS_USE_RANDOMIZATION = (1u << 18u),
};

#ifndef GPU_SHADER
ENUM_OPERATORS(gpMaterialFlag)
#endif

enum gpLightType : uint32_t {
  GP_LIGHT_TYPE_POINT = 0u,
  GP_LIGHT_TYPE_SPOT = 1u,
  GP_LIGHT_TYPE_SUN = 2u,
  GP_LIGHT_TYPE_AMBIENT = 3u,
};

#ifndef GPU_SHADER
ENUM_OPERATORS(gpLightType)
#endif

static constexpr int GP_IS_STROKE_VERTEX_BIT = (1 << 30);
static constexpr int GP_VERTEX_ID_SHIFT = 2;
static constexpr uint GP_CORNER_TYPE_ROUND_BITS = 0u;
static constexpr uint GP_CORNER_TYPE_BEVEL_BITS = 63u;
static constexpr uint GP_CORNER_TYPE_MITER_NUMBER = 62u;
/* Maximum representable noise scale, used to normalize for 16-bit packing. */
static constexpr float GP_RANDOM_NOISE_SCALE_MAX = 16.0f;
/* Scale applied to the normalized hashed seed to offset the noise pattern. */
static constexpr float GP_RANDOM_SEED_OFFSET_SCALE = 65536.0f;

struct gpMaterial {
  float4 stroke_color;
  float4 fill_color;
  float4 fill_mix_color;
  float4 fill_uv_rot_scale;
  /**
   * .x: size and strength factors (2x16-bit unorm).
   * .y: rotation, hue, saturation and value factors (4x8-bit unorm).
   * .z: normalized noise scale and hashed seed (2x16-bit unorm).
   * .w: unused.
   */
  uint4 random_packed;
  float2 fill_uv_offset;
  float2 alignment_rot;
  float stroke_texture_mix;
  float stroke_u_scale;
  float fill_texture_mix;
  gpMaterialFlag flag;
};

struct gpLight {
  packed_float3 light_color; /* Not using color because of macro in overlay_extra_wire_base.  */
  gpLightType type;
  packed_float3 right;
  float spot_size;
  packed_float3 up;
  float spot_blend;
  packed_float3 forward;
  float _pad0;
  packed_float3 position;
  float _pad1;
};

#ifndef GPU_SHADER
#  undef gpMaterialFlag
#endif
