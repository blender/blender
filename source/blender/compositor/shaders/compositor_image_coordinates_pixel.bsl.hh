/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"

namespace compositor::image_coordinates_pixel {

struct Resources {
  [[push_constant]] const int2 data_offset;
  [[image(0, write, SINT_16_16)]] iimage2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  imageStore(srt.output_img, texel, int4(srt.data_offset + texel, int2(0)));
}

}  // namespace compositor::image_coordinates_pixel

PipelineCompute compositor_image_coordinates_pixel(
    compositor::image_coordinates_pixel::compute_main);
