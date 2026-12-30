/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_bicubic_sampler.bsl.hh"
#include "gpu_shader_compat.hh"
#include "gpu_shader_math_matrix_transform.bsl.hh"

namespace compositor::realize_on_domain {

enum DataType : uchar {
  DATA_TYPE_FLOAT = 0,
  DATA_TYPE_FLOAT2 = 1,
  DATA_TYPE_FLOAT4 = 2,
  DATA_TYPE_FLOAT4x4 = 3,
  DATA_TYPE_INT = 4,
  DATA_TYPE_INT2 = 5,
  DATA_TYPE_INT4 = 6,
  DATA_TYPE_CHAR = 7,
};

enum SamplingMethod : uchar {
  SAMPLING_METHOD_STANDARD = 0,
  SAMPLING_METHOD_BICUBIC = 1,
  SAMPLING_METHOD_ANISOTROPIC = 2,
};

struct Resources {
  [[compilation_constant]] const DataType data_type;
  [[compilation_constant]] const SamplingMethod sampling_method;
  [[push_constant]] const float4x4 transformation;
  [[sampler(0), condition(data_type == DATA_TYPE_FLOAT)]] const sampler2D input_float_tx;
  [[sampler(0), condition(data_type == DATA_TYPE_FLOAT2)]] const sampler2D input_float2_tx;
  [[sampler(0), condition(data_type == DATA_TYPE_FLOAT4)]] const sampler2D input_float4_tx;
  [[sampler(0),
    condition(data_type == DATA_TYPE_FLOAT4x4)]] const sampler2DArray input_float4x4_tx;
  [[sampler(0), condition(data_type == DATA_TYPE_INT)]] const isampler2D input_int_tx;
  [[sampler(0), condition(data_type == DATA_TYPE_INT2)]] const isampler2D input_int2_tx;
  [[sampler(0), condition(data_type == DATA_TYPE_INT4)]] const isampler2D input_int4_tx;
  [[sampler(0), condition(data_type == DATA_TYPE_CHAR)]] const isampler2D input_char_tx;
  [[image(0, write, SFLOAT_16), condition(data_type == DATA_TYPE_FLOAT)]] image2D output_float_img;
  [[image(0, write, SFLOAT_16_16),
    condition(data_type == DATA_TYPE_FLOAT2)]] image2D output_float2_img;
  [[image(0, write, SFLOAT_16_16_16_16),
    condition(data_type == DATA_TYPE_FLOAT4)]] image2D output_float4_img;
  [[image(0, write, SFLOAT_16_16_16_16),
    condition(data_type == DATA_TYPE_FLOAT4x4)]] image2DArray output_float4x4_img;
  [[image(0, write, SINT_16), condition(data_type == DATA_TYPE_INT)]] iimage2D output_int_img;
  [[image(0, write, SINT_16_16), condition(data_type == DATA_TYPE_INT2)]] iimage2D output_int2_img;
  [[image(0, write, SINT_16_16_16_16),
    condition(data_type == DATA_TYPE_INT4)]] iimage2D output_int4_img;
  [[image(0, write, SINT_8), condition(data_type == DATA_TYPE_CHAR)]] iimage2D output_char_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  const float2 coordinates = transform_point(to_float3x3(srt.transformation), float2(texel));
  if (srt.data_type == DATA_TYPE_FLOAT) [[static_branch]] {
    if (srt.sampling_method == SAMPLING_METHOD_STANDARD) [[static_branch]] {
      imageStore(srt.output_float_img, texel, texture(srt.input_float_tx, coordinates));
    }
    else if (srt.sampling_method == SAMPLING_METHOD_BICUBIC) [[static_branch]] {
      imageStore(srt.output_float_img, texel, texture_bicubic(srt.input_float_tx, coordinates));
    }
    else if (srt.sampling_method == SAMPLING_METHOD_ANISOTROPIC) [[static_branch]] {
      imageStore(srt.output_float_img,
                 texel,
                 textureGrad(srt.input_float_tx,
                             coordinates,
                             srt.transformation[0].xy,
                             srt.transformation[1].xy));
    }
  }
  else if (srt.data_type == DATA_TYPE_FLOAT2) [[static_branch]] {
    if (srt.sampling_method == SAMPLING_METHOD_STANDARD) [[static_branch]] {
      imageStore(srt.output_float2_img, texel, texture(srt.input_float2_tx, coordinates));
    }
    else if (srt.sampling_method == SAMPLING_METHOD_BICUBIC) [[static_branch]] {
      imageStore(srt.output_float2_img, texel, texture_bicubic(srt.input_float2_tx, coordinates));
    }
    else if (srt.sampling_method == SAMPLING_METHOD_ANISOTROPIC) [[static_branch]] {
      imageStore(srt.output_float2_img,
                 texel,
                 textureGrad(srt.input_float2_tx,
                             coordinates,
                             srt.transformation[0].xy,
                             srt.transformation[1].xy));
    }
  }
  else if (srt.data_type == DATA_TYPE_FLOAT4) [[static_branch]] {
    if (srt.sampling_method == SAMPLING_METHOD_STANDARD) [[static_branch]] {
      imageStore(srt.output_float4_img, texel, texture(srt.input_float4_tx, coordinates));
    }
    else if (srt.sampling_method == SAMPLING_METHOD_BICUBIC) [[static_branch]] {
      imageStore(srt.output_float4_img, texel, texture_bicubic(srt.input_float4_tx, coordinates));
    }
    else if (srt.sampling_method == SAMPLING_METHOD_ANISOTROPIC) [[static_branch]] {
      imageStore(srt.output_float4_img,
                 texel,
                 textureGrad(srt.input_float4_tx,
                             coordinates,
                             srt.transformation[0].xy,
                             srt.transformation[1].xy));
    }
  }
  else if (srt.data_type == DATA_TYPE_FLOAT4x4) [[static_branch]] {
    /* Each column of the matrix is stored in one layer of the texture. */
    if (srt.sampling_method == SAMPLING_METHOD_STANDARD) [[static_branch]] {
      for (int i = 0; i < 4; i++) [[unroll]] {
        imageStore(srt.output_float4x4_img,
                   int3(texel, i),
                   texture(srt.input_float4x4_tx, float3(coordinates, float(i))));
      }
    }
    else if (srt.sampling_method == SAMPLING_METHOD_BICUBIC) [[static_branch]] {
      for (int i = 0; i < 4; i++) [[unroll]] {
        imageStore(srt.output_float4x4_img,
                   int3(texel, i),
                   texture_bicubic(srt.input_float4x4_tx, float3(coordinates, float(i))));
      }
    }
    else if (srt.sampling_method == SAMPLING_METHOD_ANISOTROPIC) [[static_branch]] {
      for (int i = 0; i < 4; i++) [[unroll]] {
        imageStore(srt.output_float4x4_img,
                   int3(texel, i),
                   textureGrad(srt.input_float4x4_tx,
                               float3(coordinates, float(i)),
                               srt.transformation[0].xy,
                               srt.transformation[1].xy));
      }
    }
  }
  else if (srt.data_type == DATA_TYPE_INT) [[static_branch]] {
    imageStore(srt.output_int_img, texel, texture(srt.input_int_tx, coordinates));
  }
  else if (srt.data_type == DATA_TYPE_INT2) [[static_branch]] {
    imageStore(srt.output_int2_img, texel, texture(srt.input_int2_tx, coordinates));
  }
  else if (srt.data_type == DATA_TYPE_INT4) [[static_branch]] {
    imageStore(srt.output_int4_img, texel, texture(srt.input_int4_tx, coordinates));
  }
  else if (srt.data_type == DATA_TYPE_CHAR) [[static_branch]] {
    imageStore(srt.output_char_img, texel, texture(srt.input_char_tx, coordinates));
  }
}

}  // namespace compositor::realize_on_domain

PipelineCompute compositor_realize_on_domain_float(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_FLOAT,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_STANDARD,
    });
PipelineCompute compositor_realize_on_domain_float2(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_FLOAT2,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_STANDARD,
    });
PipelineCompute compositor_realize_on_domain_float4(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_FLOAT4,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_STANDARD,
    });
PipelineCompute compositor_realize_on_domain_float4x4(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_FLOAT4x4,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_STANDARD,
    });
PipelineCompute compositor_realize_on_domain_float_bicubic(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_FLOAT,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_BICUBIC,
    });
PipelineCompute compositor_realize_on_domain_float2_bicubic(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_FLOAT2,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_BICUBIC,
    });
PipelineCompute compositor_realize_on_domain_float4_bicubic(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_FLOAT4,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_BICUBIC,
    });
PipelineCompute compositor_realize_on_domain_float4x4_bicubic(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_FLOAT4x4,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_BICUBIC,
    });
PipelineCompute compositor_realize_on_domain_float_anisotropic(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_FLOAT,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_ANISOTROPIC,
    });
PipelineCompute compositor_realize_on_domain_float2_anisotropic(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_FLOAT2,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_ANISOTROPIC,
    });
PipelineCompute compositor_realize_on_domain_float4_anisotropic(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_FLOAT4,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_ANISOTROPIC,
    });
PipelineCompute compositor_realize_on_domain_float4x4_anisotropic(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_FLOAT4x4,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_ANISOTROPIC,
    });
PipelineCompute compositor_realize_on_domain_int(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_INT,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_STANDARD,
    });
PipelineCompute compositor_realize_on_domain_int2(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_INT2,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_STANDARD,
    });
PipelineCompute compositor_realize_on_domain_int4(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_INT4,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_STANDARD,
    });
PipelineCompute compositor_realize_on_domain_char(
    compositor::realize_on_domain::compute_main,
    compositor::realize_on_domain::Resources{
        .data_type = compositor::realize_on_domain::DATA_TYPE_CHAR,
        .sampling_method = compositor::realize_on_domain::SAMPLING_METHOD_STANDARD,
    });
