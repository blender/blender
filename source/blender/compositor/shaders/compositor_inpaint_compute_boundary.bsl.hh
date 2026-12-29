/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* The in-paint operation uses a jump flood algorithm to flood the region to be in-painted with the
 * pixels at its boundary. The algorithms expects an input image whose values are those returned by
 * the initialize_jump_flooding_value function, given the texel location and a boolean specifying
 * if the pixel is a boundary one.
 *
 * Technically, we needn't restrict the output to just the boundary pixels, since the algorithm can
 * still operate if the interior of the region was also included. However, the algorithm operates
 * more accurately when the number of pixels to be flooded is minimum. */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_jump_flooding_lib.bsl.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::inpaint_compute_boundary {

struct Resources {
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SINT_16_16)]] iimage2D boundary_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  /* Identify if any of the 8 neighbors around the center pixel are transparent. */
  bool has_transparent_neighbors = false;
  constexpr float alpha_threshold = 1.0f - 1e-3f;
  for (int j = -1; j <= 1; j++) {
    for (int i = -1; i <= 1; i++) {
      int2 offset = int2(i, j);

      /* Exempt the center pixel. */
      if (all(notEqual(offset, int2(0)))) {
        if (texture_load(srt.input_tx, texel + offset).a < alpha_threshold) {
          has_transparent_neighbors = true;
          break;
        }
      }
    }
  }

  /* The pixels at the boundary are those that are opaque and have transparent neighbors. */
  bool is_opaque = texture_load(srt.input_tx, texel).a >= alpha_threshold;
  bool is_boundary_pixel = is_opaque && has_transparent_neighbors;

  /* Encode the boundary information in the format expected by the jump flooding algorithm. */
  int2 jump_flooding_value = initialize_jump_flooding_value(texel, is_boundary_pixel);

  imageStore(srt.boundary_img, texel, int4(jump_flooding_value, int2(0)));
}

}  // namespace compositor::inpaint_compute_boundary

PipelineCompute compositor_inpaint_compute_boundary(
    compositor::inpaint_compute_boundary::compute_main);
