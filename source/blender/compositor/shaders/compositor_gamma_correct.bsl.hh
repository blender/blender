/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::gamma_correct {

enum OperatorType : uchar {
  OPERATOR_TYPE_CORRECT,
  OPERATOR_TYPE_UNCORRECT,
};

struct Resources {
  [[compilation_constant]] const OperatorType operator_type;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  float4 color = texture_load(srt.input_tx, texel);
  float alpha = color.a > 0.0f ? color.a : 1.0f;
  const float3 straight_color = max(color.rgb / alpha, float3(0.0f));
  float3 corrected_color = straight_color;
  if (srt.operator_type == OPERATOR_TYPE_CORRECT) [[static_branch]] {
    corrected_color = straight_color * straight_color;
  }
  else if (srt.operator_type == OPERATOR_TYPE_UNCORRECT) [[static_branch]] {
    corrected_color = sqrt(straight_color);
  }
  const float3 premultiplied_color = corrected_color * alpha;
  imageStore(srt.output_img, texel, float4(premultiplied_color, color.a));
}

}  // namespace compositor::gamma_correct

PipelineCompute compositor_gamma_correct(
    compositor::gamma_correct::compute_main,
    compositor::gamma_correct::Resources{
        .operator_type = compositor::gamma_correct::OPERATOR_TYPE_CORRECT,
    });
PipelineCompute compositor_gamma_uncorrect(
    compositor::gamma_correct::compute_main,
    compositor::gamma_correct::Resources{
        .operator_type = compositor::gamma_correct::OPERATOR_TYPE_UNCORRECT,
    });
