/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"

namespace compositor::glare_write_highlights_output {

struct Resources {
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float2 normalized_coordinates = (float2(texel) + float2(0.5f)) /
                                  float2(imageSize(srt.output_img));
  imageStore(srt.output_img, texel, texture(srt.input_tx, normalized_coordinates));
}

}  // namespace compositor::glare_write_highlights_output

PipelineCompute compositor_glare_write_highlights_output(
    compositor::glare_write_highlights_output::compute_main);
