/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_bicubic_sampler.bsl.hh"
#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::plane_deform {

struct Resources {
  [[compilation_constant]] const bool premultiply_mask;
  [[compilation_constant]] const bool is_bicubic;
  [[push_constant]] const float4x4 homography_matrix;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1), condition(premultiply_mask)]] const sampler2D mask_tx;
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

  float4 plane_color = float4(0.0f);
  if (srt.is_bicubic) [[static_branch]] {
    plane_color = texture_bicubic(srt.input_tx, projected_coordinates);
  }
  else {
    plane_color = texture(srt.input_tx, projected_coordinates);
  }
  /* Premultiply the mask value as an alpha. */
  if (srt.premultiply_mask) [[static_branch]] {
    plane_color *= texture_load(srt.mask_tx, texel).x;
  }

  imageStore(srt.output_img, texel, plane_color);
}

}  // namespace compositor::plane_deform

PipelineCompute compositor_plane_deform(compositor::plane_deform::compute_main,
                                        compositor::plane_deform::Resources{
                                            .premultiply_mask = false,
                                            .is_bicubic = false,
                                        });
PipelineCompute compositor_plane_deform_masked(compositor::plane_deform::compute_main,
                                               compositor::plane_deform::Resources{
                                                   .premultiply_mask = true,
                                                   .is_bicubic = false,
                                               });
PipelineCompute compositor_plane_deform_bicubic(compositor::plane_deform::compute_main,
                                                compositor::plane_deform::Resources{
                                                    .premultiply_mask = false,
                                                    .is_bicubic = true,
                                                });
PipelineCompute compositor_plane_deform_bicubic_masked(compositor::plane_deform::compute_main,
                                                       compositor::plane_deform::Resources{
                                                           .premultiply_mask = true,
                                                           .is_bicubic = true,
                                                       });
