/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"

namespace compositor::compute_preview {

struct Resources {
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D preview_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  float2 coordinates = (float2(texel) + float2(0.5f)) / float2(imageSize(srt.preview_img));
  imageStore(srt.preview_img, texel, texture(srt.input_tx, coordinates));
}

}  // namespace compositor::compute_preview

PipelineCompute compositor_compute_preview(compositor::compute_preview::compute_main);
