/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::keying_compute_image {

struct Resources {
  [[push_constant]] const float despill_factor;
  [[push_constant]] const float despill_balance;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D matte_tx;
  [[sampler(2)]] const sampler2D key_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

int3 compute_saturation_indices(float3 v)
{
  int index_of_max = ((v.x > v.y) ? ((v.x > v.z) ? 0 : 2) : ((v.y > v.z) ? 1 : 2));
  int2 other_indices = (int2(index_of_max) + int2(1, 2)) % 3;
  int min_index = min(other_indices.x, other_indices.y);
  int max_index = max(other_indices.x, other_indices.y);
  return int3(index_of_max, max_index, min_index);
}

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float4 key = texture_load(srt.key_tx, texel);
  float4 color = texture_load(srt.input_tx, texel);
  float matte = texture_load(srt.matte_tx, texel).x;

  /* Alpha multiply the matte to the image. */
  color *= matte;

  /* Color despill. */
  int3 indices = compute_saturation_indices(key.rgb);
  float weighted_average = mix(color[indices.y], color[indices.z], srt.despill_balance);
  color[indices.x] -= max(0.0f, (color[indices.x] - weighted_average) * srt.despill_factor);

  imageStore(srt.output_img, texel, color);
}

}  // namespace compositor::keying_compute_image

PipelineCompute compositor_keying_compute_image(compositor::keying_compute_image::compute_main);
