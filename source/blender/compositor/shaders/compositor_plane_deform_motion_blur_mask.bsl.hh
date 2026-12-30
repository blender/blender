/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"

namespace compositor::plane_deform_motion_blur_mask {

struct Resources {
  [[push_constant]] const int number_of_motion_blur_samples;
  [[uniform(0)]] const float4x4 (&homography_matrices)[64];
  [[image(0, write, SFLOAT_16)]] image2D mask_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  float2 coordinates = (float2(texel) + float2(0.5f)) / float2(imageSize(srt.mask_img));

  float accumulated_mask = 0.0f;
  for (int i = 0; i < srt.number_of_motion_blur_samples; i++) {
    float3x3 homography_matrix = to_float3x3(srt.homography_matrices[i]);

    float3 transformed_coordinates = homography_matrix * float3(coordinates, 1.0f);
    /* Point is at infinity and will be zero when sampled, so early exit. */
    if (transformed_coordinates.z == 0.0f) {
      continue;
    }
    float2 projected_coordinates = transformed_coordinates.xy / transformed_coordinates.z;

    bool is_inside_plane = all(greaterThanEqual(projected_coordinates, float2(0.0f))) &&
                           all(lessThanEqual(projected_coordinates, float2(1.0f)));
    accumulated_mask += is_inside_plane ? 1.0f : 0.0f;
  }

  accumulated_mask /= srt.number_of_motion_blur_samples;

  imageStore(srt.mask_img, texel, float4(accumulated_mask));
}

}  // namespace compositor::plane_deform_motion_blur_mask

PipelineCompute compositor_plane_deform_motion_blur_mask(
    compositor::plane_deform_motion_blur_mask::compute_main);
