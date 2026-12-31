/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::glare_simple_star_vertical_pass {

struct Resources {
  [[push_constant]] const int iterations;
  [[push_constant]] const float fade_factor;
  [[sampler(0)]] const sampler2D horizontal_tx;
  [[image(0, read_write, SFLOAT_16_16_16_16)]] image2D vertical_img;
};

[[compute, local_size(16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int height = imageSize(srt.vertical_img).y;

  /* For each iteration, apply a causal filter followed by a non causal filters along the column
   * mapped to the current thread invocation. */
  for (int i = 0; i < srt.iterations; i++) {
    /* Causal Pass:
     * Sequentially apply a causal filter running from bottom to top by mixing the value of the
     * pixel in the column with the average value of the previous output and next input in the same
     * column. */
    for (int y = 0; y < height; y++) {
      int2 texel = int2(global_id.x, y);
      float4 previous_output = imageLoad(srt.vertical_img, texel - int2(0, i));
      float4 current_input = imageLoad(srt.vertical_img, texel);
      float4 next_input = imageLoad(srt.vertical_img, texel + int2(0, i));

      float4 neighbor_average = (previous_output + next_input) / 2.0f;
      float4 causal_output = mix(current_input, neighbor_average, srt.fade_factor);
      imageStore(srt.vertical_img, texel, causal_output);
      imageFence(srt.vertical_img);
    }

    /* Non Causal Pass:
     * Sequentially apply a non causal filter running from top to bottom by mixing the value of the
     * pixel in the column with the average value of the previous output and next input in the same
     * column. */
    for (int y = height - 1; y >= 0; y--) {
      int2 texel = int2(global_id.x, y);
      float4 previous_output = imageLoad(srt.vertical_img, texel + int2(0, i));
      float4 current_input = imageLoad(srt.vertical_img, texel);
      float4 next_input = imageLoad(srt.vertical_img, texel - int2(0, i));

      float4 neighbor_average = (previous_output + next_input) / 2.0f;
      float4 non_causal_output = mix(current_input, neighbor_average, srt.fade_factor);
      imageStore(srt.vertical_img, texel, non_causal_output);
      imageFence(srt.vertical_img);
    }
  }

  /* For each pixel in the column mapped to the current invocation thread, add the result of the
   * horizontal pass to the vertical pass. */
  for (int y = 0; y < height; y++) {
    int2 texel = int2(global_id.x, y);
    float4 horizontal = texture_load(srt.horizontal_tx, texel);
    float4 vertical = imageLoad(srt.vertical_img, texel);
    float4 combined = horizontal + vertical;
    imageStore(srt.vertical_img, texel, float4(combined.rgb, 1.0f));
  }
}

}  // namespace compositor::glare_simple_star_vertical_pass

PipelineCompute compositor_glare_simple_star_vertical_pass(
    compositor::glare_simple_star_vertical_pass::compute_main);
