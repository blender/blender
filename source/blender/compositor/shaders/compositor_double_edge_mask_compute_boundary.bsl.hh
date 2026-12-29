/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* The Double Edge Mask operation uses a jump flood algorithm to compute a distance transform to
 * the boundary of the inner and outer masks. The algorithm expects an input image whose values are
 * those returned by the initialize_jump_flooding_value function, given the texel location and a
 * boolean specifying if the pixel is a boundary one.
 *
 * Technically, we needn't restrict the output to just the boundary pixels, since the algorithm can
 * still operate if the interior of the masks was also included. However, the algorithm operates
 * more accurately when the number of pixels to be flooded is minimum. */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_jump_flooding_lib.bsl.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::double_edge_mask_compute_boundary {

struct Resources {
  [[push_constant]] const bool include_all_inner_edges;
  [[push_constant]] const bool include_edges_of_image;
  [[sampler(0)]] const sampler2D inner_mask_tx;
  [[sampler(1)]] const sampler2D outer_mask_tx;
  [[image(0, write, SINT_16_16)]] iimage2D inner_boundary_img;
  [[image(1, write, SINT_16_16)]] iimage2D outer_boundary_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  /* Identify if any of the 8 neighbors around the center pixel are not masked. */
  bool has_inner_non_masked_neighbors = false;
  bool has_outer_non_masked_neighbors = false;
  for (int j = -1; j <= 1; j++) {
    for (int i = -1; i <= 1; i++) {
      int2 offset = int2(i, j);

      /* Exempt the center pixel. */
      if (all(equal(offset, int2(0)))) {
        continue;
      }

      if (texture_load(srt.inner_mask_tx, texel + offset).x == 0.0f) {
        has_inner_non_masked_neighbors = true;
      }

      /* If the user specified include_edges_of_image to be true, then we assume the outer mask is
       * bounded by the image boundary, otherwise, we assume the outer mask is open-ended. This is
       * practically implemented by falling back to 0.0 or 1.0 for out of bound pixels. */
      float4 boundary_fallback = srt.include_edges_of_image ? float4(0.0f) : float4(1.0f);
      if (texture_load(srt.outer_mask_tx, texel + offset, boundary_fallback).x == 0.0f) {
        has_outer_non_masked_neighbors = true;
      }

      /* Both are true, no need to continue. */
      if (has_inner_non_masked_neighbors && has_outer_non_masked_neighbors) {
        break;
      }
    }
  }

  bool is_inner_masked = texture_load(srt.inner_mask_tx, texel).x > 0.0f;
  bool is_outer_masked = texture_load(srt.outer_mask_tx, texel).x > 0.0f;

  /* The pixels at the boundary are those that are masked and have non masked neighbors. The inner
   * boundary has a specialization, if include_all_inner_edges is false, only inner boundaries that
   * lie inside the outer mask will be considered a boundary. The outer boundary is only considered
   * if it is not inside the inner mask. */
  bool is_inner_boundary = is_inner_masked && has_inner_non_masked_neighbors &&
                           (is_outer_masked || srt.include_all_inner_edges);
  bool is_outer_boundary = is_outer_masked && !is_inner_masked && has_outer_non_masked_neighbors;

  /* Encode the boundary information in the format expected by the jump flooding algorithm. */
  int2 inner_jump_flooding_value = initialize_jump_flooding_value(texel, is_inner_boundary);
  int2 outer_jump_flooding_value = initialize_jump_flooding_value(texel, is_outer_boundary);

  imageStore(srt.inner_boundary_img, texel, int4(inner_jump_flooding_value, int2(0)));
  imageStore(srt.outer_boundary_img, texel, int4(outer_jump_flooding_value, int2(0)));
}

}  // namespace compositor::double_edge_mask_compute_boundary

PipelineCompute compositor_double_edge_mask_compute_boundary(
    compositor::double_edge_mask_compute_boundary::compute_main);
