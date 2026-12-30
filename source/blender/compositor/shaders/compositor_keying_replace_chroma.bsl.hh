/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_common_color_utils.bsl.hh"
#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::keying_replace_chroma {

struct Resources {
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D new_chroma_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float4 color_ycca;
  rgba_to_ycca_itu_709(texture_load(srt.input_tx, texel), color_ycca);

  color_ycca.yz = texture_load(srt.new_chroma_tx, texel).yz;

  float4 color_rgba;
  ycca_to_rgba_itu_709(color_ycca, color_rgba);

  imageStore(srt.output_img, texel, color_rgba);
}

}  // namespace compositor::keying_replace_chroma

PipelineCompute compositor_keying_replace_chroma(compositor::keying_replace_chroma::compute_main);
