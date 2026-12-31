/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* Given a depth texture, compute the radius of the circle of confusion in pixels based on equation
 * (8) of the paper:
 *
 *   Potmesil, Michael, and Indranil Chakravarty. "A lens and aperture camera model for synthetic
 *   image generation." ACM SIGGRAPH Computer Graphics 15.3 (1981): 297-305. */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::defocus_radius_from_depth {

struct Resources {
  [[push_constant]] const float f_stop;
  [[push_constant]] const float max_radius;
  [[push_constant]] const float focal_length;
  [[push_constant]] const float pixels_per_meter;
  [[push_constant]] const float distance_to_image_of_focus;
  [[sampler(0)]] const sampler2D depth_tx;
  [[image(0, write, SFLOAT_16)]] image2D radius_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  float depth = texture_load(srt.depth_tx, texel).x;

  /* Compute `Vu` in equation (7). */
  const float distance_to_image_of_object = (srt.focal_length * depth) /
                                            (depth - srt.focal_length);

  /* Compute C in equation (8). Notice that the last multiplier was included in the absolute since
   * it is negative when the object distance is less than the focal length, as noted in equation
   * (7). */
  float diameter = abs((distance_to_image_of_object - srt.distance_to_image_of_focus) *
                       (srt.focal_length / (srt.f_stop * distance_to_image_of_object)));

  /* The diameter is in meters, so multiply by the pixels per meter. */
  float radius = (diameter / 2.0f) * srt.pixels_per_meter;

  imageStore(srt.radius_img, texel, float4(min(srt.max_radius, radius)));
}

}  // namespace compositor::defocus_radius_from_depth

PipelineCompute compositor_defocus_radius_from_depth(
    compositor::defocus_radius_from_depth::compute_main);
