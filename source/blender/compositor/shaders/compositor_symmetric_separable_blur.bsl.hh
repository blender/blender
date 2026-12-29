/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::symmetric_separable_blur {

enum DataType : uchar {
  DATA_TYPE_FLOAT = 0,
  DATA_TYPE_FLOAT4 = 1,
};

struct Resources {
  [[compilation_constant]] const DataType data_type;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D weights_tx;
  [[image(0, write, SFLOAT_16_16_16_16),
    condition(data_type == DATA_TYPE_FLOAT4)]] image2D output_float4_img;
  [[image(0, write, SFLOAT_16), condition(data_type == DATA_TYPE_FLOAT)]] image2D output_float_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float4 accumulated_color = float4(0.0f);

  /* First, compute the contribution of the center pixel. */
  float4 center_color = texture_load(srt.input_tx, texel);
  accumulated_color += center_color * texture_load(srt.weights_tx, int2(0)).x;

  /* Then, compute the contributions of the pixel to the right and left, noting that the
   * weights texture only stores the weights for the positive half, but since the filter is
   * symmetric, the same weight is used for the negative half and we add both of their
   * contributions. */
  for (int i = 1; i < texture_size(srt.weights_tx).x; i++) {
    float weight = texture_load(srt.weights_tx, int2(i, 0)).x;
    accumulated_color += texture_load(srt.input_tx, texel + int2(i, 0)) * weight;
    accumulated_color += texture_load(srt.input_tx, texel + int2(-i, 0)) * weight;
  }

  /* Write the color using the transposed texel. See the execute_separable_blur_horizontal_pass
   * method for more information on the rational behind this. */
  if (srt.data_type == DATA_TYPE_FLOAT4) [[static_branch]] {
    imageStore(srt.output_float4_img, texel.yx, accumulated_color);
  }
  else if (srt.data_type == DATA_TYPE_FLOAT) [[static_branch]] {
    imageStore(srt.output_float_img, texel.yx, accumulated_color);
  }
}

}  // namespace compositor::symmetric_separable_blur

PipelineCompute compositor_symmetric_separable_blur_float(
    compositor::symmetric_separable_blur::compute_main,
    compositor::symmetric_separable_blur::Resources{
        .data_type = compositor::symmetric_separable_blur::DATA_TYPE_FLOAT,
    });

PipelineCompute compositor_symmetric_separable_blur_float4(
    compositor::symmetric_separable_blur::compute_main,
    compositor::symmetric_separable_blur::Resources{
        .data_type = compositor::symmetric_separable_blur::DATA_TYPE_FLOAT4,
    });
