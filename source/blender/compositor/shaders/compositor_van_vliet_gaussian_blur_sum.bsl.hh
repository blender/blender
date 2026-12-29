/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::van_vliet_gaussian_blur_sum {

struct Resources {
  [[sampler(0)]] const sampler2D first_causal_input_tx;
  [[sampler(1)]] const sampler2D first_non_causal_input_tx;
  [[sampler(2)]] const sampler2D second_causal_input_tx;
  [[sampler(3)]] const sampler2D second_non_causal_input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  /* The Van Vliet filter is a parallel interconnection filter, meaning its output is the sum of
   * all of its causal and non causal filters. */
  float4 filter_output = texture_load(srt.first_causal_input_tx, texel) +
                         texture_load(srt.first_non_causal_input_tx, texel) +
                         texture_load(srt.second_causal_input_tx, texel) +
                         texture_load(srt.second_non_causal_input_tx, texel);

  /* Write the color using the transposed texel. See the sum_causal_and_non_causal_results method
   * in the van_vliet_gaussian_blur.cc file for more information on the rational behind this. */
  imageStore(srt.output_img, texel.yx, filter_output);
}

}  // namespace compositor::van_vliet_gaussian_blur_sum

PipelineCompute compositor_van_vliet_gaussian_blur_sum(
    compositor::van_vliet_gaussian_blur_sum::compute_main);
