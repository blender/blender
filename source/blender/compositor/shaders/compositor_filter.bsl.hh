/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::filter {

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

  /* Compute the dot product between the 3x3 window around the pixel and the filter kernel. */
  float4 color = float4(0.0f);
  for (int j = 0; j < 3; j++) {
    for (int i = 0; i < 3; i++) {
      color += texture_load(srt.input_tx, texel + int2(i - 1, j - 1)) *
               srt.convolution_kernel[j][i];
    }
  }

  /* Mix with the original color at the center of the kernel using the input factor. */
  color = mix(texture_load(srt.input_tx, texel), color, texture_load(srt.factor_tx, texel).x);

  /* Store the color making sure it is not negative. */
  imageStore(srt.output_img, texel, max(color, 0.0f));
}

}  // namespace compositor::filter

PipelineCompute compositor_filter(compositor::filter::compute_main);
