/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"
#include "gpu_shader_math_vector_safe.bsl.hh"

namespace compositor::bokeh_blur_variable_size {

struct Resources {
  [[push_constant]] const int search_radius;
  [[push_constant]] const float pixel_size;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D weights_tx;
  [[sampler(2)]] const sampler2D size_tx;
  [[sampler(3)]] const sampler2D mask_tx;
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
  /* The center zero texel is always assigned a unit weight regardless of the corresponding weight
   * in the weights texture. That's to guarantee that at last the center pixel will be accumulated
   * even if the weights texture is zero at its center. */
  if (texel.x == 0 && texel.y == 0) {
    return float4(1.0f);
  }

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

  /* The mask input is treated as a boolean. If it is zero, then no blurring happens for this
   * pixel. Otherwise, the pixel is blurred normally and the mask value is irrelevant. */
  float mask = texture_load(srt.mask_tx, texel).x;
  if (mask == 0.0f) {
    imageStore(srt.output_img, texel, texture_load(srt.input_tx, texel));
    return;
  }

  float center_size = max(0.0f, texture_load(srt.size_tx, texel).x * srt.pixel_size);

  /* Go over the window of the given search radius and accumulate the colors multiplied by their
   * respective weights as well as the weights themselves, but only if both the size of the center
   * pixel and the size of the candidate pixel are less than both the x and y distances of the
   * candidate pixel. */
  float4 accumulated_color = float4(0.0f);
  float4 accumulated_weight = float4(0.0f);
  for (int y = -srt.search_radius; y <= srt.search_radius; y++) {
    for (int x = -srt.search_radius; x <= srt.search_radius; x++) {
      const float loaded_size = texture_load(srt.size_tx, texel + int2(x, y)).x;
      const float candidate_size = max(0.0f, loaded_size * srt.pixel_size);

      /* Skip accumulation if either the x or y distances of the candidate pixel are larger than
       * either the center or candidate pixel size. Note that the max and min functions here denote
       * "either" in the aforementioned description. */
      float size = min(center_size, candidate_size);
      if (max(abs(x), abs(y)) > size) {
        continue;
      }

      float4 weight = load_weight(srt.weights_tx, int2(x, y), size);
      accumulated_color += texture_load(srt.input_tx, texel + int2(x, y)) * weight;
      accumulated_weight += weight;
    }
  }

  imageStore(srt.output_img, texel, safe_divide(accumulated_color, accumulated_weight));
}

}  // namespace compositor::bokeh_blur_variable_size

PipelineCompute compositor_bokeh_blur_variable_size(
    compositor::bokeh_blur_variable_size::compute_main);
