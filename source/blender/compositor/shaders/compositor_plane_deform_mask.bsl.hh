/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"

namespace compositor::plane_deform_mask {

struct Resources {
  [[push_constant]] const float4x4 homography_matrix;
  [[push_constant]] const bool is_x_clipped;
  [[push_constant]] const bool is_y_clipped;
  [[image(0, write, SFLOAT_16)]] image2D mask_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float2 coordinates = (float2(texel) + float2(0.5f)) / float2(imageSize(srt.mask_img));

  float3 transformed_coordinates = to_float3x3(srt.homography_matrix) * float3(coordinates, 1.0f);
  /* Point is at infinity and will be zero when sampled, so early exit. */
  if (transformed_coordinates.z == 0.0f) {
    imageStore(srt.mask_img, texel, float4(0.0f));
    return;
  }
  float2 projected_coordinates = transformed_coordinates.xy / transformed_coordinates.z;

  bool is_inside_plane_x = projected_coordinates.x >= 0.0f && projected_coordinates.x <= 1.0f;
  bool is_inside_plane_y = projected_coordinates.y >= 0.0f && projected_coordinates.y <= 1.0f;

  bool is_x_masked = is_inside_plane_x || !srt.is_x_clipped;
  bool is_y_masked = is_inside_plane_y || !srt.is_y_clipped;

  float mask_value = is_x_masked && is_y_masked ? 1.0f : 0.0f;

  imageStore(srt.mask_img, texel, float4(mask_value));
}

}  // namespace compositor::plane_deform_mask

PipelineCompute compositor_plane_deform_mask(compositor::plane_deform_mask::compute_main);
