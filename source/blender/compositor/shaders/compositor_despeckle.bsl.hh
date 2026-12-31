/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"
#include "gpu_shader_math_vector_compare.bsl.hh"

namespace compositor::despeckle {

struct Resources {
  [[push_constant]] const float color_threshold;
  [[push_constant]] const float neighbor_threshold;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D factor_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  /* A 3x3 weights kernel whose weights are the inverse of the distance to the center of the
   * kernel. So the center weight is zero, the corners weights are (1 / sqrt(2)), and the rest
   * of the weights are 1. The total sum of weights is 4 plus quadruple the corner weight. */
  float corner_weight = 1.0f / sqrt(2.0f);
  float sum_of_weights = 4.0f + corner_weight * 4.0f;
  float3x3 weights = float3x3(float3(corner_weight, 1.0f, corner_weight),
                              float3(1.0f, 0.0f, 1.0f),
                              float3(corner_weight, 1.0f, corner_weight));

  float4 center_color = texture_load(srt.input_tx, texel);

  /* Go over the pixels in the 3x3 window around the center pixel and compute the total sum of
   * their colors multiplied by their weights. Additionally, for pixels whose colors are not close
   * enough to the color of the center pixel, accumulate their color as well as their weights. */
  float4 sum_of_colors = float4(0);
  float accumulated_weight = 0.0f;
  float4 accumulated_color = float4(0);
  for (int j = 0; j < 3; j++) {
    for (int i = 0; i < 3; i++) {
      float weight = weights[j][i];
      float4 color = texture_load(srt.input_tx, texel + int2(i - 1, j - 1)) * weight;
      sum_of_colors += color;
      if (!is_equal(center_color.rgb, color.rgb, srt.color_threshold)) {
        accumulated_color += color;
        accumulated_weight += weight;
      }
    }
  }

  /* If the accumulated weight is zero, that means all pixels in the 3x3 window are similar and no
   * need to despeckle anything, so write the original center color and return. */
  if (accumulated_weight == 0.0f) {
    imageStore(srt.output_img, texel, center_color);
    return;
  }

  /* If the ratio between the accumulated weights and the total sum of weights is not larger than
   * the user specified neighbor threshold, then the number of pixels in the neighborhood that are
   * not close enough to the center pixel is low, and no need to despeckle anything, so write the
   * original center color and return. */
  if (accumulated_weight / sum_of_weights < srt.neighbor_threshold) {
    imageStore(srt.output_img, texel, center_color);
    return;
  }

  /* If the weighted average color of the neighborhood is close enough to the center pixel, then no
   * need to despeckle anything, so write the original center color and return. */
  if (is_equal(center_color.rgb, (sum_of_colors / sum_of_weights).rgb, srt.color_threshold)) {
    imageStore(srt.output_img, texel, center_color);
    return;
  }

  /* We need to despeckle, so write the mean accumulated color. */
  float factor = texture_load(srt.factor_tx, texel).x;
  float4 mean_color = accumulated_color / accumulated_weight;
  imageStore(srt.output_img, texel, mix(center_color, mean_color, factor));
}

}  // namespace compositor::despeckle

PipelineCompute compositor_despeckle(compositor::despeckle::compute_main);
