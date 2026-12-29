/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::inpaint_compute_region {

struct Resources {
  [[push_constant]] const int max_distance;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D inpainted_region_tx;
  [[sampler(2)]] const sampler2D distance_to_boundary_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float4 color = texture_load(srt.input_tx, texel);

  /* An opaque pixel, not part of the inpainting region, write the original color. */
  constexpr float alpha_threshold = 1.0f - 1e-3f;
  if (color.a >= alpha_threshold) {
    imageStore(srt.output_img, texel, color);
    return;
  }

  float distance_to_boundary = texture_load(srt.distance_to_boundary_tx, texel).x;

  /* Further than the inpainting distance, not part of the inpainting region, write the original
   * color. */
  if (distance_to_boundary > srt.max_distance) {
    imageStore(srt.output_img, texel, color);
    return;
  }

  /* Mix the inpainted color with the original color using its alpha because semi-transparent areas
   * are considered to be partially inpainted. */
  float4 inpainted_color = texture_load(srt.inpainted_region_tx, texel);
  imageStore(srt.output_img, texel, float4(mix(inpainted_color.rgb, color.rgb, color.a), 1.0f));
}

}  // namespace compositor::inpaint_compute_region

PipelineCompute compositor_inpaint_compute_region(
    compositor::inpaint_compute_region::compute_main);
