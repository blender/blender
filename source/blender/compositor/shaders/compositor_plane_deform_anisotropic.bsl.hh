/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"
#include "gpu_shader_math_base.bsl.hh"

namespace compositor::plane_deform_anisotropic {

struct Resources {
  [[push_constant]] const float4x4 homography_matrix;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D mask_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  float2 output_size = float2(imageSize(srt.output_img));

  float2 coordinates = (float2(texel) + float2(0.5f)) / output_size;

  float3 transformed_coordinates = to_float3x3(srt.homography_matrix) * float3(coordinates, 1.0f);
  /* Point is at infinity and will be zero when sampled, so early exit. */
  if (transformed_coordinates.z == 0.0f) {
    imageStore(srt.output_img, texel, float4(0.0f));
    return;
  }
  float2 projected_coordinates = transformed_coordinates.xy / transformed_coordinates.z;

  /* Derivative of transformed_coordinates.xy / transformed_coordinates.z vs texel */
  float2 x_gradient = (srt.homography_matrix[0].xy * transformed_coordinates.z -
                       transformed_coordinates.xy * srt.homography_matrix[0].z) /
                      (square(transformed_coordinates.z) * output_size.x);
  float2 y_gradient = (srt.homography_matrix[1].xy * transformed_coordinates.z -
                       transformed_coordinates.xy * srt.homography_matrix[1].z) /
                      (square(transformed_coordinates.z) * output_size.y);

  float4 sampled_color = textureGrad(srt.input_tx, projected_coordinates, x_gradient, y_gradient);

  /* Premultiply the mask value as an alpha. */
  float4 plane_color = sampled_color * texture_load(srt.mask_tx, texel).x;

  imageStore(srt.output_img, texel, plane_color);
}

}  // namespace compositor::plane_deform_anisotropic

PipelineCompute compositor_plane_deform_anisotropic_masked(
    compositor::plane_deform_anisotropic::compute_main);
