/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::deriche_gaussian_blur_sum {

struct Resources {
  [[sampler(0)]] const sampler2D causal_input_tx;
  [[sampler(1)]] const sampler2D non_causal_input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  /* The Deriche filter is a parallel interconnection filter, meaning its output is the sum of its
   * causal and non causal filters. */
  float4 filter_output = texture_load(srt.causal_input_tx, texel) +
                         texture_load(srt.non_causal_input_tx, texel);

  /* Write the color using the transposed texel. See the sum_causal_and_non_causal_results method
   * in the deriche_gaussian_blur.cc file for more information on the rational behind this. */
  imageStore(srt.output_img, texel.yx, filter_output);
}

}  // namespace compositor::deriche_gaussian_blur_sum

PipelineCompute compositor_deriche_gaussian_blur_sum(
    compositor::deriche_gaussian_blur_sum::compute_main);
