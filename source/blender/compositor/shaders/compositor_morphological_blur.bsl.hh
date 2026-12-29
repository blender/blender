/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::morphological_blur {

enum OperatorType : uchar {
  OPERATOR_TYPE_DILATE,
  OPERATOR_TYPE_ERODE,
};

struct Resources {
  [[compilation_constant]] const OperatorType operator_type;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, read_write, SFLOAT_16)]] image2D blurred_input_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float input_value = texture_load(srt.input_tx, texel).x;
  float blurred_value = imageLoad(srt.blurred_input_img, texel).x;

  if (srt.operator_type == OPERATOR_TYPE_DILATE) [[static_branch]] {
    imageStore(srt.blurred_input_img, texel, float4(max(input_value, blurred_value)));
  }
  else if (srt.operator_type == OPERATOR_TYPE_ERODE) [[static_branch]] {
    imageStore(srt.blurred_input_img, texel, float4(min(input_value, blurred_value)));
  }
}

}  // namespace compositor::morphological_blur

PipelineCompute compositor_morphological_blur_dilate(
    compositor::morphological_blur::compute_main,
    compositor::morphological_blur::Resources{
        .operator_type = compositor::morphological_blur::OPERATOR_TYPE_DILATE,
    });
PipelineCompute compositor_morphological_blur_erode(
    compositor::morphological_blur::compute_main,
    compositor::morphological_blur::Resources{
        .operator_type = compositor::morphological_blur::OPERATOR_TYPE_ERODE,
    });
