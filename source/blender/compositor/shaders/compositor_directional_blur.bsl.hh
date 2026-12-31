/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::directional_blur {

struct Resources {
  [[push_constant]] const int iterations;
  [[push_constant]] const float2 origin;
  [[push_constant]] const float2 delta_translation;
  [[push_constant]] const float delta_rotation_sin;
  [[push_constant]] const float delta_rotation_cos;
  [[push_constant]] const float delta_scale;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  float2 input_size = float2(texture_size(srt.input_tx));

  float2 coordinates = float2(texel) + float2(0.5f);

  float current_sin = 0.0f;
  float current_cos = 1.0f;
  float current_scale = 1.0f;
  float2 current_translation = float2(0.0f);

  /* For each iteration, accumulate the input at the transformed coordinates, then increment the
   * transformations for the next iteration. */
  float4 accumulated_color = float4(0.0f);
  for (int i = 0; i < srt.iterations; i++) {
    /* Transform the coordinates by first offsetting the origin, scaling, translating, rotating,
     * then finally restoring the origin. Notice that we do the inverse of each of the transforms,
     * since we are transforming the coordinates, not the image. */
    float2 transformed_coordinates = coordinates;
    transformed_coordinates -= srt.origin;
    transformed_coordinates /= current_scale;
    transformed_coordinates -= current_translation;
    transformed_coordinates = transformed_coordinates *
                              float2x2(current_cos, current_sin, -current_sin, current_cos);
    transformed_coordinates += srt.origin;

    accumulated_color += texture(srt.input_tx, transformed_coordinates / input_size);

    current_scale += srt.delta_scale;
    current_translation += srt.delta_translation;

    /* Those are the sine and cosine addition identities. Used to avoid computing sine and cosine
     * at each iteration. */
    float new_sin = current_sin * srt.delta_rotation_cos + current_cos * srt.delta_rotation_sin;
    current_cos = current_cos * srt.delta_rotation_cos - current_sin * srt.delta_rotation_sin;
    current_sin = new_sin;
  }

  imageStore(srt.output_img, texel, accumulated_color / srt.iterations);
}

}  // namespace compositor::directional_blur

PipelineCompute compositor_directional_blur(compositor::directional_blur::compute_main);
