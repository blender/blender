/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::movie_distortion {

struct Resources {
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D distortion_grid_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  imageStore(srt.output_img,
             texel,
             texture(srt.input_tx, texture_load(srt.distortion_grid_tx, texel).xy));
}

}  // namespace compositor::movie_distortion

PipelineCompute compositor_movie_distortion(compositor::movie_distortion::compute_main);
