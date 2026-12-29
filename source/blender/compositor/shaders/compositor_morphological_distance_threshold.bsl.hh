/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::morphological_distance_threshold {

struct Resources {
  [[push_constant]] const int distance_offset;
  [[push_constant]] const float falloff_size;
  [[sampler(0)]] const sampler2D mask_tx;
  [[sampler(1)]] const isampler2D flooded_masked_pixels_tx;
  [[sampler(2)]] const isampler2D flooded_unmasked_pixels_tx;
  [[image(0, write, SFLOAT_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  const bool is_masked = texture_load(srt.mask_tx, texel).x > 0.5f;
  const int2 closest_masked_texel = texture_load(srt.flooded_masked_pixels_tx, texel).xy;
  const int2 closest_unmasked_texel = texture_load(srt.flooded_unmasked_pixels_tx, texel).xy;
  const int2 closest_different_texel = is_masked ? closest_unmasked_texel : closest_masked_texel;
  const float distance_to_different = distance(float2(texel), float2(closest_different_texel));
  const float signed_distance = is_masked ? distance_to_different : -distance_to_different;
  const float value = clamp(
      (signed_distance + srt.distance_offset) / srt.falloff_size, 0.0f, 1.0f);

  imageStore(srt.output_img, texel, float4(value));
}

}  // namespace compositor::morphological_distance_threshold

PipelineCompute compositor_morphological_distance_threshold(
    compositor::morphological_distance_threshold::compute_main);
