/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::morphological_step {

enum OperatorType : uchar {
  OPERATOR_TYPE_DILATE,
  OPERATOR_TYPE_ERODE,
};

struct Resources {
  [[compilation_constant]] const OperatorType operator_type;
  [[push_constant]] const int radius;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  /* Find the minimum/maximum value in the window of the given radius around the pixel. This is
   * essentially a morphological operator with a square structuring element. */
  float limit = -FLT_MAX;
  if (srt.operator_type == OPERATOR_TYPE_DILATE) [[static_branch]] {
    limit = -FLT_MAX;
  }
  else if (srt.operator_type == OPERATOR_TYPE_ERODE) [[static_branch]] {
    limit = FLT_MAX;
  }
  float value = limit;
  for (int i = -srt.radius; i <= srt.radius; i++) {
    const float input_value = texture_load(srt.input_tx, texel + int2(i, 0), float4(limit)).x;
    if (srt.operator_type == OPERATOR_TYPE_DILATE) [[static_branch]] {
      value = max(value, input_value);
    }
    else if (srt.operator_type == OPERATOR_TYPE_ERODE) [[static_branch]] {
      value = min(value, input_value);
    }
  }

  /* Write the value using the transposed texel. See the execute_step_horizontal_pass method for
   * more information on the rational behind this. */
  imageStore(srt.output_img, texel.yx, float4(value));
}

}  // namespace compositor::morphological_step

PipelineCompute compositor_morphological_step_dilate(
    compositor::morphological_step::compute_main,
    compositor::morphological_step::Resources{
        .operator_type = compositor::morphological_step::OPERATOR_TYPE_DILATE,
    });
PipelineCompute compositor_morphological_step_erode(
    compositor::morphological_step::compute_main,
    compositor::morphological_step::Resources{
        .operator_type = compositor::morphological_step::OPERATOR_TYPE_ERODE,
    });
