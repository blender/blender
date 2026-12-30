/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::lens_distortion_horizontal {

struct Resources {
  [[push_constant]] const float dispersion;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  /* Get the normalized coordinates of the pixel centers. */
  float2 normalized_texel = (float2(texel) + float2(0.5f)) / float2(texture_size(srt.input_tx));

  /* Sample the red and blue channels shifted by the dispersion amount. */
  const float4 red = texture(srt.input_tx, normalized_texel + float2(srt.dispersion, 0.0f));
  const float4 green = texture_load(srt.input_tx, texel);
  const float4 blue = texture(srt.input_tx, normalized_texel - float2(srt.dispersion, 0.0f));
  const float alpha = (red.a + green.a + blue.a) / 3.0f;

  imageStore(srt.output_img, texel, float4(red.r, green.g, blue.b, alpha));
}

}  // namespace compositor::lens_distortion_horizontal

PipelineCompute compositor_lens_distortion_horizontal(
    compositor::lens_distortion_horizontal::compute_main);
