/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::crop_alpha {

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
  /* The lower bound is inclusive and upper bound is exclusive. */
  bool is_inside = all(greaterThanEqual(texel, srt.lower_bound)) &&
                   all(lessThan(texel, srt.upper_bound));
  /* Write the pixel color if it is inside the cropping region, otherwise, write zero. */
  float4 color = is_inside ? texture_load(srt.input_tx, texel) : float4(0.0f);
  imageStore(srt.output_img, texel, color);
}

}  // namespace compositor::crop_alpha

PipelineCompute compositor_crop_alpha(compositor::crop_alpha::compute_main);
