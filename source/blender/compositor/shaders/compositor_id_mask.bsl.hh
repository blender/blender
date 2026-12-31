/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::id_mask {

struct Resources {
  [[push_constant]] const int index;
  [[sampler(0)]] const sampler2D input_mask_tx;
  [[image(0, write, SFLOAT_16)]] image2D output_mask_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float input_mask_value = texture_load(srt.input_mask_tx, texel).x;
  float mask = int(round(input_mask_value)) == srt.index ? 1.0f : 0.0f;

  imageStore(srt.output_mask_img, texel, float4(mask));
}

}  // namespace compositor::id_mask

PipelineCompute compositor_id_mask(compositor::id_mask::compute_main);
