/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"
#include "gpu_shader_math_vector_safe.bsl.hh"

namespace compositor::defocus_blur {

struct Resources {
  [[push_constant]] const int search_radius;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D weights_tx;
  [[sampler(2)]] const sampler2D radius_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

/* Given the texel in the range [-radius, radius] in both axis, load the appropriate weight from
 * the weights texture, where the given texel (0, 0) corresponds the center of weights texture.
 * Note that we load the weights texture inverted along both directions to maintain the shape of
 * the weights if it was not symmetrical. To understand why inversion makes sense, consider a 1D
 * weights texture whose right half is all ones and whose left half is all zeros. Further, consider
 * that we are blurring a single white pixel on a black background. When computing the value of a
 * pixel that is to the right of the white pixel, the white pixel will be in the left region of the
 * search window, and consequently, without inversion, a zero will be sampled from the left side of
 * the weights texture and result will be zero. However, what we expect is that pixels to the right
 * of the white pixel will be white, that is, they should sample a weight of 1 from the right side
 * of the weights texture, hence the need for inversion. */
float4 load_weight(const sampler2D weights_tx, const int2 texel, const float radius)
{
  /* Add the radius to transform the texel into the range [0, radius * 2], with an additional 0.5f
   * to sample at the center of the pixels, then divide by the upper bound plus one to transform
   * the texel into the normalized range [0, 1] needed to sample the weights sampler. Finally,
   * invert the textures coordinates by subtracting from 1 to maintain the shape of the weights as
   * mentioned in the function description. */
  return texture(weights_tx,
                 1.0f - ((float2(texel) + float2(radius + 0.5f)) / (radius * 2.0f + 1.0f)));
}

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float center_radius = max(0.0f, texture_load(srt.radius_tx, texel).x);

  /* Go over the window of the given search radius and accumulate the colors multiplied by their
   * respective weights as well as the weights themselves, but only if both the radius of the
   * center pixel and the radius of the candidate pixel are less than both the x and y distances of
   * the candidate pixel. */
  float4 accumulated_color = float4(0.0f);
  float4 accumulated_weight = float4(0.0f);
  for (int y = -srt.search_radius; y <= srt.search_radius; y++) {
    for (int x = -srt.search_radius; x <= srt.search_radius; x++) {
      float candidate_radius = max(0.0f, texture_load(srt.radius_tx, texel + int2(x, y)).x);

      /* Skip accumulation if either the x or y distances of the candidate pixel are larger than
       * either the center or candidate pixel radius. Note that the max and min functions here
       * denote "either" in the aforementioned description. */
      float radius = min(center_radius, candidate_radius);
      if (max(abs(x), abs(y)) > radius) {
        continue;
      }

      float4 weight = load_weight(srt.weights_tx, int2(x, y), radius);
      float4 input_color = texture_load(srt.input_tx, texel + int2(x, y));

      accumulated_color += input_color * weight;
      accumulated_weight += weight;
    }
  }

  accumulated_color = safe_divide(accumulated_color, accumulated_weight);

  imageStore(srt.output_img, texel, accumulated_color);
}

}  // namespace compositor::defocus_blur

PipelineCompute compositor_defocus_blur(compositor::defocus_blur::compute_main);
