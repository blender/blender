/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_common_color_utils.bsl.hh"
#include "gpu_shader_compat.hh"

namespace compositor::glare_write_glare_output {

struct Resources {
  [[push_constant]] const float saturation;
  [[push_constant]] const float3 tint;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float2 normalized_coordinates = (float2(texel) + float2(0.5f)) /
                                  float2(imageSize(srt.output_img));
  float4 glare_color = texture(srt.input_tx, normalized_coordinates);

  /* Adjust saturation of glare. */
  float4 glare_hsva;
  rgb_to_hsv(glare_color, glare_hsva);
  glare_hsva.y = clamp(glare_hsva.y * srt.saturation, 0.0f, 1.0f);
  float4 glare_rgba;
  hsv_to_rgb(glare_hsva, glare_rgba);

  float3 adjusted_glare_value = glare_rgba.rgb * srt.tint;
  imageStore(srt.output_img, texel, float4(adjusted_glare_value, 1.0f));
}

}  // namespace compositor::glare_write_glare_output

PipelineCompute compositor_glare_write_glare_output(
    compositor::glare_write_glare_output::compute_main);
