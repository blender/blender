/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::split {

struct Resources {
  [[push_constant]] const float2 position;
  [[push_constant]] const float2 normal;
  [[sampler(0)]] const sampler2D first_image_tx;
  [[sampler(1)]] const sampler2D second_image_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  const float2 direction_to_line_point = srt.position - float2(texel);
  const float projection = dot(srt.normal, direction_to_line_point);

  bool is_below_line = projection <= 0;
  float4 color = is_below_line ? texture_load(srt.first_image_tx, texel) :
                                 texture_load(srt.second_image_tx, texel);
  imageStore(srt.output_img, texel, color);
}

}  // namespace compositor::split

PipelineCompute compositor_split(compositor::split::compute_main);
