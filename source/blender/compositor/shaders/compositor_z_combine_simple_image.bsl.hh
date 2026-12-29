/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::z_combine_simple_image {

struct Resources {
  [[push_constant]] const bool use_alpha;
  [[sampler(0)]] const sampler2D first_tx;
  [[sampler(1)]] const sampler2D first_z_tx;
  [[sampler(2)]] const sampler2D second_tx;
  [[sampler(3)]] const sampler2D second_z_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D combined_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float4 first_color = texture_load(srt.first_tx, texel);
  float4 second_color = texture_load(srt.second_tx, texel);
  float first_z_value = texture_load(srt.first_z_tx, texel).x;
  float second_z_value = texture_load(srt.second_z_tx, texel).x;

  /* Choose the closer pixel as the foreground, that is, the pixel with the lower z value. If Use
   * Alpha is disabled, return the foreground, otherwise, mix between the foreground and background
   * using the alpha of the foreground. */
  float4 foreground_color = first_z_value < second_z_value ? first_color : second_color;
  float4 background_color = first_z_value < second_z_value ? second_color : first_color;
  float mix_factor = srt.use_alpha ? foreground_color.a : 1.0f;
  float4 combined_color = mix(background_color, foreground_color, mix_factor);

  /* Use the more opaque alpha from the two images. */
  combined_color.a = srt.use_alpha ? max(second_color.a, first_color.a) : combined_color.a;

  imageStore(srt.combined_img, texel, combined_color);
}

}  // namespace compositor::z_combine_simple_image

PipelineCompute compositor_z_combine_simple_image(
    compositor::z_combine_simple_image::compute_main);
