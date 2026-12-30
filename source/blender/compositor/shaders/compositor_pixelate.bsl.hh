/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::pixelate {

struct Resources {
  [[push_constant]] const int pixel_size;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  int2 start = (texel / int2(srt.pixel_size)) * int2(srt.pixel_size);
  int2 end = min(start + int2(srt.pixel_size), texture_size(srt.input_tx));

  float4 accumulated_color = float4(0.0f);
  for (int y = start.y; y < end.y; y++) {
    for (int x = start.x; x < end.x; x++) {
      accumulated_color += texture_load_unbound(srt.input_tx, int2(x, y));
    }
  }

  int2 size = end - start;
  int count = size.x * size.y;
  imageStore(srt.output_img, texel, accumulated_color / count);
}

}  // namespace compositor::pixelate

PipelineCompute compositor_pixelate(compositor::pixelate::compute_main);
