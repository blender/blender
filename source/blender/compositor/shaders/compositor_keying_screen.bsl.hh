/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_math_base.bsl.hh"

namespace compositor::keying_screen {

struct Resources {
  /* A cache value for each element in the work group: 16 * 16 = 256. */
  [[shared]] float2 cached_marker_positions[256];
  [[shared]] float4 cached_marker_colors[256];
  [[push_constant]] const float smoothness;
  [[push_constant]] const int number_of_markers;
  [[storage(0, read)]] const float2 (&marker_positions)[];
  [[storage(1, read)]] const float4 (&marker_colors)[];
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

/* Cache the initial part of the marker SSBOs in shared memory to make the interpolation loop
 * faster. */
void populate_cache([[resource_table]] Resources &srt, const uint local_index)
{
  if (int(local_index) < srt.number_of_markers) {
    srt.cached_marker_positions[local_index] = srt.marker_positions[local_index];
    srt.cached_marker_colors[local_index] = srt.marker_colors[local_index];
  }
  barrier();
}

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id,
                  [[local_invocation_index]] uint local_index)
{
  int2 texel = int2(global_id.xy);
  constexpr int CACHE_SIZE = 16 * 16;

  int2 size = imageSize(srt.output_img);
  float2 normalized_pixel_location = (float2(texel) + float2(0.5f)) / float2(size);
  float squared_shape_parameter = square(1.0f / srt.smoothness);

  populate_cache(srt, local_index);

  /* Interpolate the markers using a Gaussian Radial Basis Function Interpolation with the
   * reciprocal of the smoothness as the shaping parameter. Equal weights are assigned to all
   * markers, so no RBF fitting is required. */
  float sum_of_weights = 0.0f;
  float4 weighted_sum = float4(0.0f);
  for (int i = 0; i < srt.number_of_markers; i++) {
    bool use_cache = i < CACHE_SIZE;

    float2 marker_position = use_cache ? srt.cached_marker_positions[i] : srt.marker_positions[i];
    float2 difference = normalized_pixel_location - marker_position;
    float squared_distance = dot(difference, difference);
    float gaussian = exp(-squared_distance * squared_shape_parameter);

    float4 marker_color = use_cache ? srt.cached_marker_colors[i] : srt.marker_colors[i];
    weighted_sum += marker_color * gaussian;
    sum_of_weights += gaussian;
  }
  weighted_sum /= sum_of_weights;

  imageStore(srt.output_img, texel, weighted_sum);
}

}  // namespace compositor::keying_screen

PipelineCompute compositor_keying_screen(compositor::keying_screen::compute_main);
