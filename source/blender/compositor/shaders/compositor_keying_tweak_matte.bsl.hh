/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::keying_tweak_matte {

struct Resources {
  [[compilation_constant]] const bool should_compute_edges;
  [[push_constant]] const int edge_search_radius;
  [[push_constant]] const float edge_tolerance;
  [[push_constant]] const float black_level;
  [[push_constant]] const float white_level;
  [[sampler(0)]] const sampler2D input_matte_tx;
  [[sampler(1)]] const sampler2D garbage_matte_tx;
  [[sampler(2)]] const sampler2D core_matte_tx;
  [[image(0, write, SFLOAT_16)]] image2D output_matte_img;
  [[image(1, write, SFLOAT_16), condition(should_compute_edges)]] image2D output_edges_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float matte = texture_load(srt.input_matte_tx, texel).x;

  /* Search the neighborhood around the current matte value and identify if it lies along the
   * edges of the matte. This is needs to be computed only when we need to compute the edges output
   * or tweak the levels of the matte. */
  bool is_edge = false;
  bool compute_edges = false;
  if (srt.should_compute_edges) [[static_branch]] {
    compute_edges = true;
  }
  else {
    compute_edges = srt.black_level != 0.0f || srt.white_level != 1.0f;
  }
  if (compute_edges) {
    /* Count the number of neighbors whose matte is sufficiently similar to the current matte,
     * as controlled by the edge_tolerance factor. */
    int count = 0;
    for (int j = -srt.edge_search_radius; j <= srt.edge_search_radius; j++) {
      for (int i = -srt.edge_search_radius; i <= srt.edge_search_radius; i++) {
        float neighbor_matte = texture_load(srt.input_matte_tx, texel + int2(i, j)).x;
        count += int(abs(matte - neighbor_matte) < srt.edge_tolerance);
      }
    }

    /* If the number of neighbors that are sufficiently similar to the center matte is less that
     * 90% of the total number of neighbors, then that means the variance is high in that areas
     * and it is considered an edge. */
    is_edge = count < ((srt.edge_search_radius * 2 + 1) * (srt.edge_search_radius * 2 + 1)) * 0.9f;
  }

  float tweaked_matte = matte;

  /* Remap the matte using the black and white levels, but only for areas that are not on the edge
   * of the matte to preserve details. Also check for equality between levels to avoid zero
   * division. */
  if (!is_edge && srt.white_level != srt.black_level) {
    tweaked_matte = clamp(
        (matte - srt.black_level) / (srt.white_level - srt.black_level), 0.0f, 1.0f);
  }

  /* Exclude unwanted areas using the provided garbage matte, 1 means unwanted, so invert the
   * garbage matte and take the minimum. */
  float garbage_matte = texture_load(srt.garbage_matte_tx, texel).x;
  tweaked_matte = min(tweaked_matte, 1.0f - garbage_matte);

  /* Include wanted areas that were incorrectly keyed using the provided core matte. */
  float core_matte = texture_load(srt.core_matte_tx, texel).x;
  tweaked_matte = max(tweaked_matte, core_matte);

  imageStore(srt.output_matte_img, texel, float4(tweaked_matte));
  if (srt.should_compute_edges) [[static_branch]] {
    imageStore(srt.output_edges_img, texel, float4(is_edge ? 1.0f : 0.0f));
  }
}

}  // namespace compositor::keying_tweak_matte

PipelineCompute compositor_keying_tweak_matte_without_edges(
    compositor::keying_tweak_matte::compute_main,
    compositor::keying_tweak_matte::Resources{
        .should_compute_edges = false,
    });
PipelineCompute compositor_keying_tweak_matte_with_edges(
    compositor::keying_tweak_matte::compute_main,
    compositor::keying_tweak_matte::Resources{
        .should_compute_edges = true,
    });
