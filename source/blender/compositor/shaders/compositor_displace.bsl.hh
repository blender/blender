/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_bicubic_sampler.bsl.hh"
#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::displace {

enum SamplingMethod : uchar {
  SAMPLING_METHOD_STANDARD = 0,
  SAMPLING_METHOD_BICUBIC = 1,
};

struct Resources {
  [[compilation_constant]] const SamplingMethod sampling_method;
  [[push_constant]] const float2 pixel_size;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D displacement_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  int2 input_size = texture_size(srt.input_tx);

  /* Add 0.5 to evaluate the input sampler at the center of the pixel and divide by the image size
   * to get the coordinates into the sampler's expected [0, 1] range. */
  float2 coordinates = (float2(texel) + float2(0.5f)) / float2(input_size);

  /* Note that the input displacement is in pixel space, so divide by the input size to transform
   * it into the normalized sampler space. */
  float2 displacement = (texture_load(srt.displacement_tx, texel).xy * srt.pixel_size) /
                        float2(input_size);
  float2 displaced_coordinates = coordinates - displacement;

  float4 sampled_color = float4(0.0f);
  if (srt.sampling_method == SAMPLING_METHOD_STANDARD) [[static_branch]] {
    sampled_color = texture(srt.input_tx, displaced_coordinates);
  }
  else if (srt.sampling_method == SAMPLING_METHOD_BICUBIC) [[static_branch]] {
    sampled_color = texture_bicubic(srt.input_tx, displaced_coordinates);
  }

  imageStore(srt.output_img, texel, sampled_color);
}

}  // namespace compositor::displace

PipelineCompute compositor_displace(
    compositor::displace::compute_main,
    compositor::displace::Resources{
        .sampling_method = compositor::displace::SAMPLING_METHOD_STANDARD,
    });
PipelineCompute compositor_displace_bicubic(
    compositor::displace::compute_main,
    compositor::displace::Resources{
        .sampling_method = compositor::displace::SAMPLING_METHOD_BICUBIC,
    });
