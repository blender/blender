/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"
#include "gpu_shader_math_vector_reduce.bsl.hh"

namespace compositor::keying_compute_matte {

struct Resources {
  [[push_constant]] const float key_balance;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D key_tx;
  [[image(0, write, SFLOAT_16)]] image2D output_img;
};

int3 compute_saturation_indices(float3 v)
{
  int index_of_max = ((v.x > v.y) ? ((v.x > v.z) ? 0 : 2) : ((v.y > v.z) ? 1 : 2));
  int2 other_indices = (int2(index_of_max) + int2(1, 2)) % 3;
  int min_index = min(other_indices.x, other_indices.y);
  int max_index = max(other_indices.x, other_indices.y);
  return int3(index_of_max, max_index, min_index);
}

float compute_saturation(float4 color, int3 indices, float key_balance)
{
  float weighted_average = mix(color[indices.y], color[indices.z], key_balance);
  return (color[indices.x] - weighted_average) * abs(1.0f - weighted_average);
}

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float4 input_color = texture_load(srt.input_tx, texel);

  /* We assume that the keying screen will not be overexposed in the image, so if the input
   * brightness is high, we assume the pixel is opaque. */
  if (reduce_min(input_color) > 1.0f) {
    imageStore(srt.output_img, texel, float4(1.0f));
    return;
  }

  float4 key_color = texture_load(srt.key_tx, texel);
  int3 key_saturation_indices = compute_saturation_indices(key_color.rgb);
  float input_saturation = compute_saturation(
      input_color, key_saturation_indices, srt.key_balance);
  float key_saturation = compute_saturation(key_color, key_saturation_indices, srt.key_balance);

  float matte;
  if (input_saturation < 0) {
    /* Means main channel of pixel is different from screen, assume this is completely a
     * foreground. */
    matte = 1.0f;
  }
  else if (input_saturation >= key_saturation) {
    /* Matched main channels and higher saturation on pixel is treated as completely background. */
    matte = 0.0f;
  }
  else {
    matte = 1.0f - clamp(input_saturation / key_saturation, 0.0f, 1.0f);
  }

  imageStore(srt.output_img, texel, float4(matte));
}

}  // namespace compositor::keying_compute_matte

PipelineCompute compositor_keying_compute_matte(compositor::keying_compute_matte::compute_main);
