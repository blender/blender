/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_common_hash.bsl.hh"
#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"
#include "gpu_shader_math_base.bsl.hh"
#include "gpu_shader_math_safe.bsl.hh"

namespace compositor::glare_sun_beams {

struct Resources {
  [[compilation_constant]] const bool use_jitter;
  [[push_constant]] const float2 source;
  [[push_constant]] const int max_steps;
  [[push_constant, condition(use_jitter)]] const float jitter_factor;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

/* Returns an index for a position along the path between the texel and the source.
 *
 * When jitter is enabled, the position index is computed using the Global Shift
 * sampling technique: a hash-based global shift is applied to the indices which is then
 * factored to cover the range [0, steps].
 * Without jitter, the integer index `i` is returned
 * directly.
 */
float get_sample_position([[resource_table]] const Resources &srt,
                          const int i,
                          const float random_offset)
{
  if (srt.use_jitter) [[static_branch]] {
    return safe_divide(i + random_offset, 1.0f - srt.jitter_factor);
  }
  return i;
}

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  float2 input_size = float2(texture_size(srt.input_tx));

  /* The number of steps is the distance in pixels from the source to the current texel. With at
   * least a single step and at most the user specified maximum ray length, which is proportional
   * to the diagonal pixel count. */
  float unbounded_steps = max(1.0f, distance(float2(texel), srt.source * input_size));
  int steps = min(srt.max_steps, int(unbounded_steps));

  /* We integrate from the current pixel to the source pixel, so compute the start coordinates and
   * step vector in the direction to source. Notice that the step vector is still computed from the
   * unbounded steps, such that the total integration length becomes limited by the bounded steps,
   * and thus by the maximum ray length. */
  float2 coordinates = (float2(texel) + float2(0.5f)) / input_size;
  float2 vector_to_source = srt.source - coordinates;
  float2 step_vector = vector_to_source / unbounded_steps;

  float accumulated_weight = 0.0f;
  float4 accumulated_color = float4(0.0f);

  int number_of_steps = steps;
  if (srt.use_jitter) [[static_branch]] {
    number_of_steps = int((1.0f - srt.jitter_factor) * steps);
  }
  float random_offset = hash_uint2_to_float(uint(texel.x), uint(texel.y));

  for (int i = 0; i <= number_of_steps; i++) {
    float position_index = get_sample_position(srt, i, random_offset);
    float2 position = coordinates + position_index * step_vector;

    /* We are already past the image boundaries, and any future steps are also past the image
     * boundaries, so break. */
    if (any(lessThan(position, float2(0.0f))) || any(greaterThan(position, float2(1.0f)))) {
      break;
    }

    float4 sample_color = texture(srt.input_tx, position);

    /* Attenuate the contributions of pixels that are further away from the source using a
     * quadratic falloff. */
    float weight = square(1.0f - position_index / float(steps));

    accumulated_weight += weight;
    accumulated_color += sample_color * weight;
  }

  if (accumulated_weight != 0.0f) {
    accumulated_color /= accumulated_weight;
  }
  else {
    accumulated_color = texture(srt.input_tx, coordinates);
  }
  imageStore(srt.output_img, texel, accumulated_color);
}

}  // namespace compositor::glare_sun_beams

PipelineCompute compositor_glare_sun_beams(compositor::glare_sun_beams::compute_main,
                                           compositor::glare_sun_beams::Resources{
                                               .use_jitter = false,
                                           });
PipelineCompute compositor_glare_sun_beams_jitter(compositor::glare_sun_beams::compute_main,
                                                  compositor::glare_sun_beams::Resources{
                                                      .use_jitter = true,
                                                  });
