/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_summed_area_table_lib.bsl.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::kuwahara_classic {

enum Algorithm : uchar {
  ALGORITHM_CONVOLUTION = 0,
  ALGORITHM_SUMMED_AREA_TABLE = 1,
};

struct Resources {
  [[compilation_constant]] const Algorithm algorithm;
  [[compilation_constant]] const bool is_single_value_size;
  [[push_constant]] const float pixel_size;
  [[push_constant, condition(is_single_value_size)]] const int size;
  [[sampler(0), condition(algorithm == ALGORITHM_CONVOLUTION)]] const sampler2D input_tx;
  [[sampler(0), condition(algorithm == ALGORITHM_SUMMED_AREA_TABLE)]] const sampler2D table_tx;
  [[sampler(1),
    condition(algorithm == ALGORITHM_SUMMED_AREA_TABLE)]] const sampler2D squared_table_tx;
  [[sampler(2), condition(!is_single_value_size)]] const sampler2D size_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  int radius = 0;
  if (srt.is_single_value_size) [[static_branch]] {
    radius = max(0, int(srt.size * srt.pixel_size));
  }
  else {
    radius = max(0, int(texture_load(srt.size_tx, texel).x * srt.pixel_size));
  }

  float4 mean_of_squared_color_of_quadrants[4] = {
      float4(0.0f), float4(0.0f), float4(0.0f), float4(0.0f)};
  float4 mean_of_color_of_quadrants[4] = {float4(0.0f), float4(0.0f), float4(0.0f), float4(0.0f)};

  /* Compute the above statistics for each of the quadrants around the current pixel. */
  for (int q = 0; q < 4; q++) {
    /* A fancy expression to compute the sign of the quadrant q. */
    int2 sign = int2((q % 2) * 2 - 1, ((q / 2) * 2 - 1));

    int2 lower_bound = texel - int2(sign.x > 0 ? 0 : radius, sign.y > 0 ? 0 : radius);
    int2 upper_bound = texel + int2(sign.x < 0 ? 0 : radius, sign.y < 0 ? 0 : radius);

    /* Limit the quadrants to the image bounds. */
    int2 image_bound = imageSize(srt.output_img) - int2(1);
    int2 corrected_lower_bound = min(image_bound, max(int2(0), lower_bound));
    int2 corrected_upper_bound = min(image_bound, max(int2(0), upper_bound));
    int2 region_size = corrected_upper_bound - corrected_lower_bound + int2(1);
    int quadrant_pixel_count = region_size.x * region_size.y;

    if (srt.algorithm == ALGORITHM_SUMMED_AREA_TABLE) [[static_branch]] {
      mean_of_color_of_quadrants[q] = summed_area_table_sum(
          srt.table_tx, lower_bound, upper_bound);
      mean_of_squared_color_of_quadrants[q] = summed_area_table_sum(
          srt.squared_table_tx, lower_bound, upper_bound);
    }
    else if (srt.algorithm == ALGORITHM_CONVOLUTION) [[static_branch]] {
      for (int j = 0; j <= radius; j++) {
        for (int i = 0; i <= radius; i++) {
          float4 color = texture_load(srt.input_tx, texel + int2(i, j) * sign, float4(0.0f));
          mean_of_color_of_quadrants[q] += color;
          mean_of_squared_color_of_quadrants[q] += color * color;
        }
      }
    }
    mean_of_color_of_quadrants[q] /= quadrant_pixel_count;
    mean_of_squared_color_of_quadrants[q] /= quadrant_pixel_count;
  }

  /* Find the quadrant which has the minimum variance. */
  float minimum_variance = FLT_MAX;
  float4 mean_color_of_chosen_quadrant = mean_of_color_of_quadrants[0];
  for (int q = 0; q < 4; q++) {
    float4 color_mean = mean_of_color_of_quadrants[q];
    float4 squared_color_mean = mean_of_squared_color_of_quadrants[q];
    float4 color_variance = squared_color_mean - color_mean * color_mean;

    float variance = dot(color_variance.rgb, float3(1.0f));
    if (variance < minimum_variance) {
      minimum_variance = variance;
      mean_color_of_chosen_quadrant = color_mean;
    }
  }

  imageStore(srt.output_img, texel, mean_color_of_chosen_quadrant);
}

}  // namespace compositor::kuwahara_classic

PipelineCompute compositor_kuwahara_classic_convolution_constant_size(
    compositor::kuwahara_classic::compute_main,
    compositor::kuwahara_classic::Resources{
        .algorithm = compositor::kuwahara_classic::ALGORITHM_CONVOLUTION,
        .is_single_value_size = true,
    });
PipelineCompute compositor_kuwahara_classic_convolution_variable_size(
    compositor::kuwahara_classic::compute_main,
    compositor::kuwahara_classic::Resources{
        .algorithm = compositor::kuwahara_classic::ALGORITHM_CONVOLUTION,
        .is_single_value_size = false,
    });
PipelineCompute compositor_kuwahara_classic_summed_area_table_constant_size(
    compositor::kuwahara_classic::compute_main,
    compositor::kuwahara_classic::Resources{
        .algorithm = compositor::kuwahara_classic::ALGORITHM_SUMMED_AREA_TABLE,
        .is_single_value_size = true,
    });
PipelineCompute compositor_kuwahara_classic_summed_area_table_variable_size(
    compositor::kuwahara_classic::compute_main,
    compositor::kuwahara_classic::Resources{
        .algorithm = compositor::kuwahara_classic::ALGORITHM_SUMMED_AREA_TABLE,
        .is_single_value_size = false,
    });
