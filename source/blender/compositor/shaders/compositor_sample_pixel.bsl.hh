/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_bicubic_sampler.bsl.hh"
#include "gpu_shader_compat.hh"

namespace compositor::sample_pixel {

enum SamplingMethod : uchar {
  SAMPLING_METHOD_STANDARD = 0,
  SAMPLING_METHOD_BICUBIC = 1,
};

struct Resources {
  [[compilation_constant]] const SamplingMethod sampling_method;
  [[push_constant]] const float2 coordinates;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  if (srt.sampling_method == SAMPLING_METHOD_STANDARD) [[static_branch]] {
    imageStore(srt.output_img, texel, texture(srt.input_tx, srt.coordinates));
  }
  else if (srt.sampling_method == SAMPLING_METHOD_BICUBIC) [[static_branch]] {
    imageStore(srt.output_img, texel, texture_bicubic(srt.input_tx, srt.coordinates));
  }
}

}  // namespace compositor::sample_pixel

PipelineCompute compositor_sample_pixel(
    compositor::sample_pixel::compute_main,
    compositor::sample_pixel::Resources{
        .sampling_method = compositor::sample_pixel::SAMPLING_METHOD_STANDARD,
    });
PipelineCompute compositor_sample_pixel_bicubic(
    compositor::sample_pixel::compute_main,
    compositor::sample_pixel::Resources{
        .sampling_method = compositor::sample_pixel::SAMPLING_METHOD_BICUBIC,
    });
