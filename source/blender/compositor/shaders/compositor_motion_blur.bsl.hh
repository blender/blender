/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* This is identical to the EEVEE implementation in eevee_motion_blur_gather_comp.glsl with the
 * necessary adjustments to make it work for the compositor:
 *
 *   - depth_compare() uses an inverted sign since the depth texture stores linear depth.
 *   - The next velocities are inverted since the velocity textures stores the previous and next
 *     velocities in the same direction.
 *   - The samples count is a variable uniform and not fixed to 8 samples.
 *   - The depth scale is constant and set to 100.
 *   - The motion scale is defined by the shutter_speed. */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_motion_blur_lib.bsl.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::motion_blur {

struct Resources {
  [[push_constant]] const int samples_count;
  [[push_constant]] const float shutter_speed;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D depth_tx;
  [[sampler(2)]] const sampler2D velocity_tx;
  [[sampler(3)]] const sampler2D max_velocity_tx;
  [[storage(0, read)]] const uint (&tile_indirection_buf)[];
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

static constexpr float g_depth_scale = 100.0f;

/* Interleaved gradient noise by Jorge Jimenez
 * http://www.iryoku.com/next-generation-post-processing-in-call-of-duty-advanced-warfare. */
float interleaved_gradient_noise(int2 p)
{
  return fract(52.9829189f * fract(0.06711056f * p.x + 0.00583715f * p.y));
}

float2 spread_compare(float center_motion_length, float sample_motion_length, float offset_length)
{
  return clamp(
      float2(center_motion_length, sample_motion_length) - offset_length + 1.0f, 0.0f, 1.0f);
}

float2 depth_compare(float center_depth, float sample_depth)
{
  float2 depth_scale = float2(g_depth_scale, -g_depth_scale);
  return clamp(0.5f + depth_scale * (sample_depth - center_depth), 0.0f, 1.0f);
}

/* Kill contribution if not going the same direction. */
float dir_compare(float2 offset, float2 sample_motion, float sample_motion_length)
{
  if (sample_motion_length < 0.5f) {
    return 1.0f;
  }
  return (dot(offset, sample_motion) > 0.0f) ? 1.0f : 0.0f;
}

/* Return background (x) and foreground (y) weights. */
float2 sample_weights(float center_depth,
                      float sample_depth,
                      float center_motion_length,
                      float sample_motion_length,
                      float offset_length)
{
  /* Classify foreground/background. */
  float2 depth_weight = depth_compare(center_depth, sample_depth);
  /* Weight if sample is overlapping or under the center pixel. */
  float2 spread_weight = spread_compare(center_motion_length, sample_motion_length, offset_length);
  return depth_weight * spread_weight;
}

struct Accumulator {
  float4 fg;
  float4 bg;
  /** x: Background, y: Foreground, z: dir. */
  float3 weight;
};

void gather_sample([[resource_table]] Resources &srt,
                   float2 screen_uv,
                   float center_depth,
                   float center_motion_len,
                   float2 offset,
                   float offset_len,
                   const bool next,
                   Accumulator &accum)
{
  float2 sample_uv = screen_uv - offset / float2(texture_size(srt.input_tx));
  float4 sample_vectors = texture(srt.velocity_tx, sample_uv) *
                          float4(float2(srt.shutter_speed), float2(-srt.shutter_speed));
  float2 sample_motion = (next) ? sample_vectors.zw : sample_vectors.xy;
  float sample_motion_len = length(sample_motion);
  float sample_depth = texture(srt.depth_tx, sample_uv).r;
  float4 sample_color = texture(srt.input_tx, sample_uv);

  float3 weights;
  weights.xy = sample_weights(
      center_depth, sample_depth, center_motion_len, sample_motion_len, offset_len);
  weights.z = dir_compare(offset, sample_motion, sample_motion_len);
  weights.xy *= weights.z;

  accum.fg += sample_color * weights.y;
  accum.bg += sample_color * weights.x;
  accum.weight += weights;
}

void gather_blur([[resource_table]] Resources &srt,
                 float2 screen_uv,
                 float2 center_motion,
                 float center_depth,
                 float2 max_motion,
                 float ofs,
                 const bool next,
                 Accumulator &accum)
{
  float center_motion_len = length(center_motion);
  float max_motion_len = length(max_motion);

  /* Tile boundaries randomization can fetch a tile where there is less motion than this pixel.
   * Fix this by overriding the max_motion. */
  if (max_motion_len < center_motion_len) {
    max_motion_len = center_motion_len;
    max_motion = center_motion;
  }

  if (max_motion_len < 0.5f) {
    return;
  }

  int i;
  float t, inc = 1.0f / float(srt.samples_count);
  for (i = 0, t = ofs * inc; i < srt.samples_count; i++, t += inc) {
    gather_sample(srt,
                  screen_uv,
                  center_depth,
                  center_motion_len,
                  max_motion * t,
                  max_motion_len * t,
                  next,
                  accum);
  }

  if (center_motion_len < 0.5f) {
    return;
  }

  for (i = 0, t = ofs * inc; i < srt.samples_count; i++, t += inc) {
    /* Also sample in center motion direction.
     * Allow recovering motion where there is conflicting
     * motion between foreground and background. */
    gather_sample(srt,
                  screen_uv,
                  center_depth,
                  center_motion_len,
                  center_motion * t,
                  center_motion_len * t,
                  next,
                  accum);
  }
}

int2 motion_blur_tile_indirection_load([[resource_table]] const Resources &srt,
                                       MotionStep step,
                                       uint2 tile)
{
  uint index = motion_blur_tile_indirection_index(step, tile);
  return motion_blur_tile_indirection_pack_payload(srt.tile_indirection_buf[index]);
}

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  float2 uv = (float2(texel) + 0.5f) / float2(texture_size(srt.input_tx));

  /* Data of the center pixel of the gather (target). */
  float center_depth = texture_load(srt.depth_tx, texel).x;
  float4 center_motion = texture(srt.velocity_tx, uv) *
                         float4(float2(srt.shutter_speed), float2(-srt.shutter_speed));
  float4 center_color = textureLod(srt.input_tx, uv, 0.0f);

  /* Randomize tile boundary to avoid ugly discontinuities. Randomize 1/4th of the tile.
   * Note this randomize only in one direction but in practice it's enough. */
  float rand = interleaved_gradient_noise(texel);
  int2 tile = (texel + int2(rand * 2.0f - 1.0f * float(MOTION_BLUR_TILE_SIZE) * 0.25f)) /
              MOTION_BLUR_TILE_SIZE;

  float4 max_motion;
  /* Load dilation result from the indirection table. */
  int2 tile_prev = motion_blur_tile_indirection_load(srt, MOTION_PREV, uint2(tile));
  max_motion.xy = texture_load(srt.max_velocity_tx, tile_prev).xy;
  int2 tile_next = motion_blur_tile_indirection_load(srt, MOTION_NEXT, uint2(tile));
  max_motion.zw = texture_load(srt.max_velocity_tx, tile_next).zw;

  max_motion *= float4(float2(srt.shutter_speed), float2(-srt.shutter_speed));

  Accumulator accum;
  accum.weight = float3(0.0f, 0.0f, 1.0f);
  accum.bg = float4(0.0f);
  accum.fg = float4(0.0f);
  /* First linear gather. time = [T - delta, T] */
  gather_blur(srt, uv, center_motion.xy, center_depth, max_motion.xy, rand, false, accum);
  /* Second linear gather. time = [T, T + delta] */
  gather_blur(srt, uv, center_motion.zw, center_depth, max_motion.zw, rand, true, accum);

#if 1 /* Own addition. Not present in reference implementation. */
  /* Avoid division by 0.0. */
  float w = 1.0f / (50.0f * float(srt.samples_count) * 4.0f);
  accum.bg += center_color * w;
  accum.weight.x += w;
  /* NOTE: In Jimenez's presentation, they used center sample.
   * We use background color as it contains more information for foreground
   * elements that have not enough weights.
   * Yield better blur in complex motion. */
  center_color = accum.bg / accum.weight.x;
#endif
  /* Merge background. */
  accum.fg += accum.bg;
  accum.weight.y += accum.weight.x;
  /* Balance accumulation for failed samples.
   * We replace the missing foreground by the background. */
  float blend_fac = clamp(1.0f - accum.weight.y / accum.weight.z, 0.0f, 1.0f);
  float4 out_color = (accum.fg / accum.weight.z) + center_color * blend_fac;

  imageStore(srt.output_img, texel, out_color);
}

}  // namespace compositor::motion_blur

PipelineCompute compositor_motion_blur(compositor::motion_blur::compute_main);
