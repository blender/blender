/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::symmetric_blur {

struct Resources {
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D weights_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float4 accumulated_color = float4(0.0f);

  /* First, compute the contribution of the center pixel. */
  float4 center_color = texture_load(srt.input_tx, texel);
  accumulated_color += center_color * texture_load(srt.weights_tx, int2(0)).x;

  int2 weights_size = texture_size(srt.weights_tx);

  /* Then, compute the contributions of the pixels along the x axis of the filter, noting that the
   * weights texture only stores the weights for the positive half, but since the filter is
   * symmetric, the same weight is used for the negative half and we add both of their
   * contributions. */
  for (int x = 1; x < weights_size.x; x++) {
    float weight = texture_load(srt.weights_tx, int2(x, 0)).x;
    accumulated_color += texture_load(srt.input_tx, texel + int2(x, 0)) * weight;
    accumulated_color += texture_load(srt.input_tx, texel + int2(-x, 0)) * weight;
  }

  /* Then, compute the contributions of the pixels along the y axis of the filter, noting that the
   * weights texture only stores the weights for the positive half, but since the filter is
   * symmetric, the same weight is used for the negative half and we add both of their
   * contributions. */
  for (int y = 1; y < weights_size.y; y++) {
    float weight = texture_load(srt.weights_tx, int2(0, y)).x;
    accumulated_color += texture_load(srt.input_tx, texel + int2(0, y)) * weight;
    accumulated_color += texture_load(srt.input_tx, texel + int2(0, -y)) * weight;
  }

  /* Finally, compute the contributions of the pixels in the four quadrants of the filter, noting
   * that the weights texture only stores the weights for the upper right quadrant, but since the
   * filter is symmetric, the same weight is used for the rest of the quadrants and we add all four
   * of their contributions. */
  for (int y = 1; y < weights_size.y; y++) {
    for (int x = 1; x < weights_size.x; x++) {
      float weight = texture_load(srt.weights_tx, int2(x, y)).x;
      accumulated_color += texture_load(srt.input_tx, texel + int2(x, y)) * weight;
      accumulated_color += texture_load(srt.input_tx, texel + int2(-x, y)) * weight;
      accumulated_color += texture_load(srt.input_tx, texel + int2(x, -y)) * weight;
      accumulated_color += texture_load(srt.input_tx, texel + int2(-x, -y)) * weight;
    }
  }

  imageStore(srt.output_img, texel, accumulated_color);
}

}  // namespace compositor::symmetric_blur

PipelineCompute compositor_symmetric_blur(compositor::symmetric_blur::compute_main);
