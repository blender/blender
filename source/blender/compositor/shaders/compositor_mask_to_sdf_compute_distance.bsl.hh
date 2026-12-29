/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::mask_to_sdf_compute_distance {

struct Resources {
  [[sampler(0)]] const isampler2D mask_tx;
  [[sampler(1)]] const isampler2D flooded_boundary_tx;
  [[image(0, write, SFLOAT_16)]] image2D distance_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  const bool is_inside_mask = bool(texture_load(srt.mask_tx, texel).x);
  const int2 closest_boundary_texel = texture_load(srt.flooded_boundary_tx, texel).xy;
  const float distance_to_boundary = distance(float2(texel), float2(closest_boundary_texel));
  const float signed_distance = is_inside_mask ? -distance_to_boundary : distance_to_boundary;

  imageStore(srt.distance_img, texel, float4(signed_distance));
}

}  // namespace compositor::mask_to_sdf_compute_distance

PipelineCompute compositor_mask_to_sdf_compute_distance(
    compositor::mask_to_sdf_compute_distance::compute_main);
