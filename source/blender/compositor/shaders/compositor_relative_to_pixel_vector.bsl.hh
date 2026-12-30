/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::relative_to_pixel_vector {

struct Resources {
  [[push_constant]] const float2 reference_size;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  imageStore(srt.output_img,
             texel,
             float4(texture_load(srt.input_tx, texel).xy() * srt.reference_size, 0.0f, 0.0f));
}

}  // namespace compositor::relative_to_pixel_vector

PipelineCompute compositor_relative_to_pixel_vector(
    compositor::relative_to_pixel_vector::compute_main);
