/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::morphological_distance {

enum OperatorType : uchar {
  OPERATOR_TYPE_DILATE,
  OPERATOR_TYPE_ERODE,
};

struct Resources {
  [[compilation_constant]] const OperatorType operator_type;
  [[push_constant]] const int radius;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  int2 image_size = texture_size(srt.input_tx);

  int radius_squared = srt.radius * srt.radius;

  /* Compute the start and end bounds of the window such that no out-of-bounds processing happen
   * in the loops. */
  int2 start = max(texel - srt.radius, int2(0)) - texel;
  int2 end = min(texel + srt.radius + 1, image_size) - texel;

  /* Find the minimum/maximum value in the circular window of the given radius around the pixel. By
   * circular window, we mean that pixels in the window whose distance to the center of window is
   * larger than the given radius are skipped and not considered. Consequently, the dilation or
   * erosion that take place produces round results as opposed to squarish ones. This is
   * essentially a morphological operator with a circular structuring element. */
  float value = -FLT_MAX;
  if (srt.operator_type == OPERATOR_TYPE_DILATE) [[static_branch]] {
    value = -FLT_MAX;
  }
  else if (srt.operator_type == OPERATOR_TYPE_ERODE) [[static_branch]] {
    value = FLT_MAX;
  }
  for (int y = start.y; y < end.y; y++) {
    int yy = y * y;
    for (int x = start.x; x < end.y; x++) {
      if (x * x + yy > radius_squared) {
        continue;
      }
      const float input_value = texture_load(srt.input_tx, texel + int2(x, y)).x;
      if (srt.operator_type == OPERATOR_TYPE_DILATE) [[static_branch]] {
        value = max(value, input_value);
      }
      else if (srt.operator_type == OPERATOR_TYPE_ERODE) [[static_branch]] {
        value = min(value, input_value);
      }
    }
  }

  imageStore(srt.output_img, texel, float4(value));
}

}  // namespace compositor::morphological_distance

PipelineCompute compositor_morphological_distance_dilate(
    compositor::morphological_distance::compute_main,
    compositor::morphological_distance::Resources{
        .operator_type = compositor::morphological_distance::OPERATOR_TYPE_DILATE,
    });
PipelineCompute compositor_morphological_distance_erode(
    compositor::morphological_distance::compute_main,
    compositor::morphological_distance::Resources{
        .operator_type = compositor::morphological_distance::OPERATOR_TYPE_ERODE,
    });
