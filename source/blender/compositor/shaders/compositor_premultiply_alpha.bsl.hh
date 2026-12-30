/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::premultiply_alpha {

struct Resources {
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  float4 input_color = texture_load(srt.input_tx, texel);
  imageStore(srt.output_img, texel, input_color * float4(float3(input_color.a), 1.0f));
}

}  // namespace compositor::premultiply_alpha

PipelineCompute compositor_premultiply_alpha(compositor::premultiply_alpha::compute_main);
