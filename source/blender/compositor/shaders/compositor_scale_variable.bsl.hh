/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_bicubic_sampler.bsl.hh"
#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::scale_variable {

enum SamplingMethod : uchar {
  SAMPLING_METHOD_STANDARD = 0,
  SAMPLING_METHOD_BICUBIC = 1,
};

struct Resources {
  [[compilation_constant]] const SamplingMethod sampling_method;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D x_scale_tx;
  [[sampler(2)]] const sampler2D y_scale_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  int2 input_size = texture_size(srt.input_tx);

  float2 coordinates = (float2(texel) + float2(0.5f)) / float2(input_size);
  float2 center = float2(0.5f);

  float2 scale = float2(texture_load(srt.x_scale_tx, texel).x,
                        texture_load(srt.y_scale_tx, texel).x);
  float2 scaled_coordinates = center + (coordinates - center) / max(scale, 0.0001f);

  if (srt.sampling_method == SAMPLING_METHOD_STANDARD) [[static_branch]] {
    imageStore(srt.output_img, texel, texture(srt.input_tx, scaled_coordinates));
  }
  else if (srt.sampling_method == SAMPLING_METHOD_BICUBIC) [[static_branch]] {
    imageStore(srt.output_img, texel, texture_bicubic(srt.input_tx, scaled_coordinates));
  }
}

}  // namespace compositor::scale_variable

PipelineCompute compositor_scale_variable(
    compositor::scale_variable::compute_main,
    compositor::scale_variable::Resources{
        .sampling_method = compositor::scale_variable::SAMPLING_METHOD_STANDARD,
    });
PipelineCompute compositor_scale_variable_bicubic(
    compositor::scale_variable::compute_main,
    compositor::scale_variable::Resources{
        .sampling_method = compositor::scale_variable::SAMPLING_METHOD_BICUBIC,
    });
