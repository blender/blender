/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_common_color_utils.bsl.hh"
#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::keying_extract_chroma {

struct Resources {
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float4 color_ycca;
  rgba_to_ycca_itu_709(texture_load(srt.input_tx, texel), color_ycca);

  imageStore(srt.output_img, texel, color_ycca);
}

}  // namespace compositor::keying_extract_chroma

PipelineCompute compositor_keying_extract_chroma(compositor::keying_extract_chroma::compute_main);
