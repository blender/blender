/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"

namespace compositor::glare_kernel_downsample {

enum DataType : uchar {
  DATA_TYPE_FLOAT = 0,
  DATA_TYPE_FLOAT4 = 1,
};

struct Resources {
  [[compilation_constant]] const DataType data_type;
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
  int2 output_size = int2(0);
  if (srt.data_type == DATA_TYPE_FLOAT) [[static_branch]] {
    output_size = imageSize(srt.output_float_img);
  }
  else if (srt.data_type == DATA_TYPE_FLOAT4) [[static_branch]] {
    output_size = imageSize(srt.output_float4_img);
  }
  const float2 normalized_coordinates = (float2(texel) + float2(0.5f)) / float2(output_size);
  const float4 input_sample = texture(srt.input_tx, normalized_coordinates);
  if (srt.data_type == DATA_TYPE_FLOAT) [[static_branch]] {
    imageStore(srt.output_float_img, texel, input_sample);
  }
  else if (srt.data_type == DATA_TYPE_FLOAT4) [[static_branch]] {
    imageStore(srt.output_float4_img, texel, input_sample);
  }
}

}  // namespace compositor::glare_kernel_downsample

PipelineCompute compositor_glare_kernel_downsample_float(
    compositor::glare_kernel_downsample::compute_main,
    compositor::glare_kernel_downsample::Resources{
        .data_type = compositor::glare_kernel_downsample::DATA_TYPE_FLOAT,
    });
PipelineCompute compositor_glare_kernel_downsample_float4(
    compositor::glare_kernel_downsample::compute_main,
    compositor::glare_kernel_downsample::Resources{
        .data_type = compositor::glare_kernel_downsample::DATA_TYPE_FLOAT4,
    });
