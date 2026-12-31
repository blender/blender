/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"

namespace compositor::glare_simple_star_horizontal_pass {

struct Resources {
  [[push_constant]] const int iterations;
  [[push_constant]] const float fade_factor;
  [[image(0, read_write, SFLOAT_16_16_16_16)]] image2D horizontal_img;
};

[[compute, local_size(16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int width = imageSize(srt.horizontal_img).x;

  /* For each iteration, apply a causal filter followed by a non causal filters along the row
   * mapped to the current thread invocation. */
  for (int i = 0; i < srt.iterations; i++) {
    /* Causal Pass:
     * Sequentially apply a causal filter running from left to right by mixing the value of the
     * pixel in the row with the average value of the previous output and next input in the same
     * row. */
    for (int x = 0; x < width; x++) {
      int2 texel = int2(x, global_id.x);
      float4 previous_output = imageLoad(srt.horizontal_img, texel - int2(i, 0));
      float4 current_input = imageLoad(srt.horizontal_img, texel);
      float4 next_input = imageLoad(srt.horizontal_img, texel + int2(i, 0));

      float4 neighbor_average = (previous_output + next_input) / 2.0f;
      float4 causal_output = mix(current_input, neighbor_average, srt.fade_factor);
      imageStore(srt.horizontal_img, texel, causal_output);
      imageFence(srt.horizontal_img);
    }

    /* Non Causal Pass:
     * Sequentially apply a non causal filter running from right to left by mixing the value of the
     * pixel in the row with the average value of the previous output and next input in the same
     * row. */
    for (int x = width - 1; x >= 0; x--) {
      int2 texel = int2(x, global_id.x);
      float4 previous_output = imageLoad(srt.horizontal_img, texel + int2(i, 0));
      float4 current_input = imageLoad(srt.horizontal_img, texel);
      float4 next_input = imageLoad(srt.horizontal_img, texel - int2(i, 0));

      float4 neighbor_average = (previous_output + next_input) / 2.0f;
      float4 non_causal_output = mix(current_input, neighbor_average, srt.fade_factor);
      imageStore(srt.horizontal_img, texel, non_causal_output);
      imageFence(srt.horizontal_img);
    }
  }
}

}  // namespace compositor::glare_simple_star_horizontal_pass

PipelineCompute compositor_glare_simple_star_horizontal_pass(
    compositor::glare_simple_star_horizontal_pass::compute_main);
