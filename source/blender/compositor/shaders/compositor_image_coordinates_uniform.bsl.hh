/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_math_vector_reduce.bsl.hh"

namespace compositor::image_coordinates_uniform {

struct Resources {
  [[push_constant]] const int2 data_offset;
  [[push_constant]] const int2 display_size;
  [[image(0, write, SFLOAT_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  const int max_display_size = reduce_max(srt.display_size);

  const float2 coordinates = float2(srt.data_offset + texel) + 0.5f;
  const float2 centered_coordinates = coordinates - float2(srt.display_size) / 2.0f;
  const float2 normalized_coordinates = (centered_coordinates / max_display_size) * 2.0f;

  imageStore(srt.output_img, texel, float4(normalized_coordinates, float2(0.0f)));
}

}  // namespace compositor::image_coordinates_uniform

PipelineCompute compositor_image_coordinates_uniform(
    compositor::image_coordinates_uniform::compute_main);
