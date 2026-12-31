/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"

namespace compositor::image_coordinates_normalized {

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

  const float2 coordinates = float2(srt.data_offset + texel) + 0.5f;
  const float2 normalized_coordinates = coordinates / float2(srt.display_size);

  imageStore(srt.output_img, texel, float4(normalized_coordinates, float2(0.0f)));
}

}  // namespace compositor::image_coordinates_normalized

PipelineCompute compositor_image_coordinates_normalized(
    compositor::image_coordinates_normalized::compute_main);
