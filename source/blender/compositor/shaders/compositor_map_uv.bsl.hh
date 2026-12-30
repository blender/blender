/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_bicubic_sampler.bsl.hh"
#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::map_uv {

enum SamplingMethod : uchar {
  SAMPLING_METHOD_STANDARD = 0,
  SAMPLING_METHOD_BICUBIC = 1,
};

struct Resources {
  [[compilation_constant]] const SamplingMethod sampling_method;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D uv_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float2 uv_coordinates = texture_load(srt.uv_tx, texel).xy;

  float4 sampled_color = float4(0.0f);
  if (srt.sampling_method == SAMPLING_METHOD_STANDARD) [[static_branch]] {
    sampled_color = texture(srt.input_tx, uv_coordinates);
  }
  else if (srt.sampling_method == SAMPLING_METHOD_BICUBIC) [[static_branch]] {
    sampled_color = texture_bicubic(srt.input_tx, uv_coordinates);
  }

  /* The UV texture is assumed to contain an alpha channel as its third channel, since the UV
   * coordinates might be defined in only a subset area of the UV texture as mentioned. In that
   * case, the alpha is typically opaque at the subset area and transparent everywhere else, and
   * alpha pre-multiplication is then performed. This format of having an alpha channel in the UV
   * coordinates is the format used by UV passes in render engines, hence the mentioned logic. */
  float alpha = texture_load(srt.uv_tx, texel).z;

  float4 result = sampled_color * alpha;

  imageStore(srt.output_img, texel, result);
}

}  // namespace compositor::map_uv

PipelineCompute compositor_map_uv(
    compositor::map_uv::compute_main,
    compositor::map_uv::Resources{
        .sampling_method = compositor::map_uv::SAMPLING_METHOD_STANDARD,
    });
PipelineCompute compositor_map_uv_bicubic(
    compositor::map_uv::compute_main,
    compositor::map_uv::Resources{
        .sampling_method = compositor::map_uv::SAMPLING_METHOD_BICUBIC,
    });
