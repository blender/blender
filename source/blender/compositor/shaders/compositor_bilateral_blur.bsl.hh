/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::bilateral_blur {

struct Resources {
  [[push_constant]] const int radius;
  [[push_constant]] const float threshold;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D determinator_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float4 center_determinator = texture_load(srt.determinator_tx, texel);

  /* Go over the pixels in the blur window of the specified radius around the center pixel, and for
   * pixels whose determinator is close enough to the determinator of the center pixel, accumulate
   * their color as well as their weights. */
  float accumulated_weight = 0.0f;
  float4 accumulated_color = float4(0.0f);
  for (int y = -srt.radius; y <= srt.radius; y++) {
    for (int x = -srt.radius; x <= srt.radius; x++) {
      float4 determinator = texture_load(srt.determinator_tx, texel + int2(x, y));
      float difference = dot(abs(center_determinator - determinator).rgb, float3(1.0f)) / 3.0f;

      if (difference < srt.threshold) {
        accumulated_weight += 1.0f;
        accumulated_color += texture_load(srt.input_tx, texel + int2(x, y));
      }
    }
  }

  /* Write the accumulated color divided by the accumulated weight if any pixel in the window was
   * accumulated, otherwise, write a fallback black color. */
  float4 fallback = float4(float3(0.0f), 1.0f);
  float4 color = (accumulated_weight != 0.0f) ? (accumulated_color / accumulated_weight) :
                                                fallback;
  imageStore(srt.output_img, texel, color);
}

}  // namespace compositor::bilateral_blur

PipelineCompute compositor_bilateral_blur(compositor::bilateral_blur::compute_main);
