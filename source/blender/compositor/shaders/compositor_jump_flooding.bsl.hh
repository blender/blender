/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* This shader implements a single pass of the Jump Flooding algorithm described in sections 3.1
 * and 3.2 of the paper:
 *
 *   Rong, Guodong, and Tiow-Seng Tan. "Jump flooding in GPU with applications to Voronoi diagram
 *   and distance transform." Proceedings of the 2006 symposium on Interactive 3D graphics and
 *   games. 2006.
 *
 * The shader is a straightforward implementation of the aforementioned sections of the paper,
 * noting that the nil special value in the paper is equivalent to JUMP_FLOODING_NON_FLOODED_VALUE.
 *
 * The `gpu_shader_compositor_jump_flooding_lib.bsl.hh` library contains the necessary utility
 * functions to initialize and encode the jump flooding values. */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_jump_flooding_lib.bsl.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"
#include "gpu_shader_math_vector.bsl.hh"

namespace compositor::jump_flooding {

struct Resources {
  [[push_constant]] const int step_size;
  [[sampler(0)]] const isampler2D input_tx;
  [[image(0, write, SINT_16_16)]] iimage2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  /* For each of the previously flooded pixels in the 3x3 window of the given step size around the
   * center pixel, find the position of the closest seed pixel that is closest to the current
   * center pixel. */
  int2 closest_seed_texel = int2(0.0f);
  float minimum_squared_distance = FLT_MAX;
  for (int j = -1; j <= 1; j++) {
    for (int i = -1; i <= 1; i++) {
      int2 offset = int2(i, j) * srt.step_size;

      /* Use #JUMP_FLOODING_NON_FLOODED_VALUE as a fallback value to exempt out of bound pixels
       * from the loop as can be seen in the following continue condition. */
      int4 fallback = int4(JUMP_FLOODING_NON_FLOODED_VALUE, int2(0));
      int2 jump_flooding_value = texture_load(srt.input_tx, texel + offset, fallback).xy;

      /* The pixel is either not flooded yet or is out of bound, so skip it. */
      if (all(equal(jump_flooding_value, JUMP_FLOODING_NON_FLOODED_VALUE))) {
        continue;
      }

      /* The neighboring pixel is flooded, so its flooding value is the texel of the closest seed
       * pixel to this neighboring pixel. */
      int2 closest_seed_texel_to_neighbor = jump_flooding_value;

      /* Compute the squared distance to the neighbor's closest seed pixel. */
      float squared_distance = distance_squared(float2(closest_seed_texel_to_neighbor),
                                                float2(texel));

      if (squared_distance < minimum_squared_distance) {
        minimum_squared_distance = squared_distance;
        closest_seed_texel = closest_seed_texel_to_neighbor;
      }
    }
  }

  /* If the minimum squared distance is still #FLT_MAX, that means the loop never got past the
   * continue condition and thus no flooding happened. If flooding happened, we encode the closest
   * seed texel in the format expected by the algorithm. */
  bool flooding_happened = minimum_squared_distance != FLT_MAX;
  int2 jump_flooding_value = encode_jump_flooding_value(closest_seed_texel, flooding_happened);

  imageStore(srt.output_img, texel, int4(jump_flooding_value, int2(0)));
}

}  // namespace compositor::jump_flooding

PipelineCompute compositor_jump_flooding(compositor::jump_flooding::compute_main);
