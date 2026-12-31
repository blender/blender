/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::filter_edge {

struct Resources {
  [[push_constant]] const float4x4 convolution_kernel;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D factor_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  /* Compute the dot product between the 3x3 window around the pixel and the edge detection kernel
   * in the X direction and Y direction. The Y direction kernel is computed by transposing the
   * given X direction kernel. */
  float3 color_x = float3(0);
  float3 color_y = float3(0);
  for (int j = 0; j < 3; j++) {
    for (int i = 0; i < 3; i++) {
      float3 color = texture_load(srt.input_tx, texel + int2(i - 1, j - 1)).rgb;
      color_x += color * srt.convolution_kernel[j][i];
      color_y += color * srt.convolution_kernel[i][j];
    }
  }

  /* Compute the channel-wise magnitude of the 2D vector composed from the X and Y edge detection
   * filter results. */
  float3 magnitude = sqrt(color_x * color_x + color_y * color_y);

  /* Mix the channel-wise magnitude with the original color at the center of the kernel using the
   * input factor. */
  float4 color = texture_load(srt.input_tx, texel);
  magnitude = mix(color.rgb, magnitude, texture_load(srt.factor_tx, texel).x);

  /* Store the channel-wise magnitude with the original alpha of the input. */
  imageStore(srt.output_img, texel, float4(magnitude, color.a));
}

}  // namespace compositor::filter_edge

PipelineCompute compositor_filter_edge(compositor::filter_edge::compute_main);
