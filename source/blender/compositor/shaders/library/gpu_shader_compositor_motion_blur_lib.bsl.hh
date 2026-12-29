/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"

/* Identical copy to eevee_motion_blur_lib.glsl, but with the needed macros defined inline. */

static constexpr int MOTION_BLUR_TILE_SIZE = 32;
static constexpr int MOTION_BLUR_MAX_TILE = 512; /* 16384 / MOTION_BLUR_TILE_SIZE */
#define MotionPayload uint

enum MotionStep : uchar {
  MOTION_PREV = 0u,
  MOTION_NEXT = 1u,
};

/* Store velocity magnitude in the MSB to be able to use it with atomicMax operations. */
MotionPayload motion_blur_tile_indirection_pack_payload(float2 motion, uint2 payload)
{
  /* NOTE: Clamp to 16383 pixel velocity. After that, it is tile position that determine the tile
   * to dilate over. */
  uint velocity = min(uint(ceil(length(motion))), 0x3FFFu);
  /* Designed for 512x512 tiles max. */
  return (velocity << 18u) | ((payload.x & 0x1FFu) << 9u) | (payload.y & 0x1FFu);
}

/* Return thread index. */
int2 motion_blur_tile_indirection_pack_payload(uint data)
{
  return int2((data >> 9u) & 0x1FFu, data & 0x1FFu);
}

uint motion_blur_tile_indirection_index(MotionStep motion_step, uint2 tile)
{
  uint index = tile.x;
  index += tile.y * MOTION_BLUR_MAX_TILE;
  index += uint(motion_step) * MOTION_BLUR_MAX_TILE * MOTION_BLUR_MAX_TILE;
  return index;
}
