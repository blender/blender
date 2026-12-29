/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::write_output {

struct Resources {
  [[push_constant]] const int2 lower_bound;
  [[push_constant]] const int2 upper_bound;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  int2 output_texel = texel + srt.lower_bound;
  if (any(greaterThan(output_texel, srt.upper_bound))) {
    return;
  }

  imageStore(srt.output_img, texel + srt.lower_bound, texture_load(srt.input_tx, texel));
}

}  // namespace compositor::write_output

PipelineCompute compositor_write_output(compositor::write_output::compute_main);
