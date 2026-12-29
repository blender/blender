/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* Computes a linear gradient from the outer mask boundary to the inner mask boundary, starting
 * from 0 and ending at 1. This is computed using the equation:
 *
 *   Gradient = O / (O + I)
 *
 * Where O is the distance to the outer boundary and I is the distance to the inner boundary.
 * This can be viewed as computing the ratio between the distance to the outer boundary to the
 * distance between the outer and inner boundaries as can be seen in the following illustration
 * where the $ sign designates a pixel between both boundaries.
 *
 *                   |    O         I    |
 *   Outer Boundary  |---------$---------|  Inner Boundary
 *                   |                   |
 */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::double_edge_mask_compute_gradient {

struct Resources {
  [[sampler(0)]] const sampler2D inner_mask_tx;
  [[sampler(1)]] const sampler2D outer_mask_tx;
  [[sampler(2)]] const isampler2D flooded_inner_boundary_tx;
  [[sampler(3)]] const isampler2D flooded_outer_boundary_tx;
  [[image(0, write, SFLOAT_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  /* Pixels inside the inner mask are always 1.0. */
  float inner_mask = texture_load(srt.inner_mask_tx, texel).x;
  if (inner_mask != 0.0f) {
    imageStore(srt.output_img, texel, float4(1.0f));
    return;
  }

  /* Pixels outside the outer mask are always 0.0. */
  float outer_mask = texture_load(srt.outer_mask_tx, texel).x;
  if (outer_mask == 0.0f) {
    imageStore(srt.output_img, texel, float4(0.0f));
    return;
  }

  /* Compute the distances to the inner and outer boundaries from the jump flooding tables. */
  int2 inner_boundary_texel = texture_load(srt.flooded_inner_boundary_tx, texel).xy;
  int2 outer_boundary_texel = texture_load(srt.flooded_outer_boundary_tx, texel).xy;
  float distance_to_inner = distance(float2(texel), float2(inner_boundary_texel));
  float distance_to_outer = distance(float2(texel), float2(outer_boundary_texel));

  float gradient = distance_to_outer / (distance_to_outer + distance_to_inner);

  imageStore(srt.output_img, texel, float4(gradient));
}

}  // namespace compositor::double_edge_mask_compute_gradient

PipelineCompute compositor_double_edge_mask_compute_gradient(
    compositor::double_edge_mask_compute_gradient::compute_main);
