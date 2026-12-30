/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::normalize {

struct Resources {
  [[push_constant]] const float minimum;
  [[push_constant]] const float scale;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  float value = texture_load(srt.input_tx, texel).x;
  float normalized_value = (value - srt.minimum) * srt.scale;
  float clamped_value = clamp(normalized_value, 0.0f, 1.0f);
  imageStore(srt.output_img, texel, float4(clamped_value));
}

}  // namespace compositor::normalize

PipelineCompute compositor_normalize(compositor::normalize::compute_main);
