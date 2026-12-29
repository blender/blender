/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* Fill the inpainting region by sampling the color of the nearest boundary pixel. Additionally,
 * compute some information about the inpainting region, like the distance to the boundary, as well
 * as the blur radius to use to smooth out that region. */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"
#include "gpu_shader_math_constants.bsl.hh"

namespace compositor::inpaint_fill_region {

struct Resources {
  [[push_constant]] const int max_distance;
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const isampler2D flooded_boundary_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D filled_region_img;
  [[image(1, write, SFLOAT_16)]] image2D distance_to_boundary_img;
  [[image(2, write, SFLOAT_16)]] image2D smoothing_radius_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float4 color = texture_load(srt.input_tx, texel);

  /* An opaque pixel, not part of the inpainting region. */
  constexpr float alpha_threshold = 1.0f - 1e-3f;
  if (color.a >= alpha_threshold) {
    imageStore(srt.filled_region_img, texel, color);
    imageStore(srt.smoothing_radius_img, texel, float4(0.0f));
    imageStore(srt.distance_to_boundary_img, texel, float4(0.0f));
    return;
  }

  int2 closest_boundary_texel = texture_load(srt.flooded_boundary_tx, texel).xy;
  float distance_to_boundary = distance(float2(texel), float2(closest_boundary_texel));
  imageStore(srt.distance_to_boundary_img, texel, float4(distance_to_boundary));

  /* We follow this shader by a blur shader that smooths out the inpainting region, where the blur
   * radius is the radius of the circle that touches the boundary. We can imagine the blur window
   * to be inscribed in that circle and thus the blur radius is the distance to the boundary
   * divided by square root two. As a performance optimization, we limit the blurring to areas that
   * will affect the inpainting region, that is, whose distance to boundary is less than double the
   * inpainting distance. Additionally, we clamp to the distance to the inpainting distance since
   * areas outside of the clamp range only indirectly affect the inpainting region due to blurring
   * and thus needn't use higher blur radii. */
  float blur_window_size = min(float(srt.max_distance), distance_to_boundary) / M_SQRT2;
  bool skip_smoothing = distance_to_boundary > (srt.max_distance * 2.0f);
  float smoothing_radius = skip_smoothing ? 0.0f : blur_window_size;
  imageStore(srt.smoothing_radius_img, texel, float4(smoothing_radius));

  /* Mix the boundary color with the original color using its alpha because semi-transparent areas
   * are considered to be partially inpainted. */
  float4 boundary_color = texture_load(srt.input_tx, closest_boundary_texel);
  imageStore(srt.filled_region_img, texel, mix(boundary_color, color, color.a));
}

}  // namespace compositor::inpaint_fill_region

PipelineCompute compositor_inpaint_fill_region(compositor::inpaint_fill_region::compute_main);
