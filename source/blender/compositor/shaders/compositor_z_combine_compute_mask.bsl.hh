/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::z_combine_compute_mask {

struct Resources {
  [[sampler(0)]] const sampler2D first_z_tx;
  [[sampler(1)]] const sampler2D second_z_tx;
  [[image(0, write, SFLOAT_16)]] image2D mask_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float first_z_value = texture_load(srt.first_z_tx, texel).x;
  float second_z_value = texture_load(srt.second_z_tx, texel).x;

  float z_combine_factor = float(first_z_value < second_z_value);

  imageStore(srt.mask_img, texel, float4(z_combine_factor));
}

}  // namespace compositor::z_combine_compute_mask

PipelineCompute compositor_z_combine_compute_mask(
    compositor::z_combine_compute_mask::compute_main);
