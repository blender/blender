/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::flip {

struct Resources {
  [[push_constant]] const bool flip_x;
  [[push_constant]] const bool flip_y;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  int2 size = texture_size(srt.input_tx);
  int2 flipped_texel = texel;
  if (srt.flip_x) {
    flipped_texel.x = size.x - texel.x - 1;
  }
  if (srt.flip_y) {
    flipped_texel.y = size.y - texel.y - 1;
  }
  imageStore(srt.output_img, texel, texture_load(srt.input_tx, flipped_texel));
}

}  // namespace compositor::flip

PipelineCompute compositor_flip(compositor::flip::compute_main);
