/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::pad {

enum DataType : uchar {
  DATA_TYPE_FLOAT = 0,
  DATA_TYPE_FLOAT2 = 1,
  DATA_TYPE_FLOAT4 = 2,
};

enum ExtensionType : uchar {
  EXTENSION_TYPE_ZERO = 0,
  EXTENSION_TYPE_EXTEND = 1,
};

struct Resources {
  [[compilation_constant]] const DataType data_type;
  [[compilation_constant]] const ExtensionType extension_type;
  [[push_constant]] const int2 size;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16), condition(data_type == DATA_TYPE_FLOAT)]] image2D output_float_img;
  [[image(0, write, SFLOAT_16_16),
    condition(data_type == DATA_TYPE_FLOAT2)]] image2D output_float2_img;
  [[image(0, write, SFLOAT_16_16_16_16),
    condition(data_type == DATA_TYPE_FLOAT4)]] image2D output_float4_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  float4 input_pixel = float4(0.0f);
  if (srt.extension_type == EXTENSION_TYPE_ZERO) [[static_branch]] {
    input_pixel = texture_load(srt.input_tx, texel - srt.size, float4(0.0f));
  }
  else if (srt.extension_type == EXTENSION_TYPE_EXTEND) [[static_branch]] {
    input_pixel = texture_load(srt.input_tx, texel - srt.size);
  }

  if (srt.data_type == DATA_TYPE_FLOAT) [[static_branch]] {
    imageStore(srt.output_float_img, texel, input_pixel);
  }
  else if (srt.data_type == DATA_TYPE_FLOAT2) [[static_branch]] {
    imageStore(srt.output_float2_img, texel, input_pixel);
  }
  else if (srt.data_type == DATA_TYPE_FLOAT4) [[static_branch]] {
    imageStore(srt.output_float4_img, texel, input_pixel);
  }
}

}  // namespace compositor::pad

PipelineCompute compositor_pad_zero_float(
    compositor::pad::compute_main,
    compositor::pad::Resources{
        .data_type = compositor::pad::DATA_TYPE_FLOAT,
        .extension_type = compositor::pad::EXTENSION_TYPE_ZERO,
    });
PipelineCompute compositor_pad_zero_float4(
    compositor::pad::compute_main,
    compositor::pad::Resources{
        .data_type = compositor::pad::DATA_TYPE_FLOAT4,
        .extension_type = compositor::pad::EXTENSION_TYPE_ZERO,
    });
PipelineCompute compositor_pad_extend_float(
    compositor::pad::compute_main,
    compositor::pad::Resources{
        .data_type = compositor::pad::DATA_TYPE_FLOAT,
        .extension_type = compositor::pad::EXTENSION_TYPE_EXTEND,
    });
PipelineCompute compositor_pad_extend_float2(
    compositor::pad::compute_main,
    compositor::pad::Resources{
        .data_type = compositor::pad::DATA_TYPE_FLOAT2,
        .extension_type = compositor::pad::EXTENSION_TYPE_EXTEND,
    });
