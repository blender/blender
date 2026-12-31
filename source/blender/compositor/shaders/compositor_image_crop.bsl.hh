/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::image_crop {

enum DataType : uchar {
  DATA_TYPE_FLOAT = 0,
  DATA_TYPE_FLOAT4 = 1,
};

struct Resources {
  [[compilation_constant]] const DataType data_type;
  [[push_constant]] const int2 lower_bound;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16), condition(data_type == DATA_TYPE_FLOAT)]] image2D output_float_img;
  [[image(0, write, SFLOAT_16_16_16_16),
    condition(data_type == DATA_TYPE_FLOAT4)]] image2D output_float4_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  const float4 input_pixel = texture_load(srt.input_tx, texel + srt.lower_bound);
  if (srt.data_type == DATA_TYPE_FLOAT) [[static_branch]] {
    imageStore(srt.output_float_img, texel, input_pixel);
  }
  else if (srt.data_type == DATA_TYPE_FLOAT4) [[static_branch]] {
    imageStore(srt.output_float4_img, texel, input_pixel);
  }
}

}  // namespace compositor::image_crop

PipelineCompute compositor_image_crop_float(
    compositor::image_crop::compute_main,
    compositor::image_crop::Resources{
        .data_type = compositor::image_crop::DATA_TYPE_FLOAT,
    });

PipelineCompute compositor_image_crop_float4(
    compositor::image_crop::compute_main,
    compositor::image_crop::Resources{
        .data_type = compositor::image_crop::DATA_TYPE_FLOAT4,
    });
