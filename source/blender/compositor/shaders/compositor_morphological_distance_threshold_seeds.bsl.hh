/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_jump_flooding_lib.bsl.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::morphological_distance_threshold_seeds {

struct Resources {
  [[sampler(0)]] const sampler2D mask_tx;
  [[image(0, write, SINT_16_16)]] iimage2D masked_pixels_img;
  [[image(1, write, SINT_16_16)]] iimage2D unmasked_pixels_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  const bool is_masked = texture_load(srt.mask_tx, texel).x > 0.5f;

  const int2 masked_jump_flooding_value = initialize_jump_flooding_value(texel, is_masked);
  imageStore(srt.masked_pixels_img, texel, int4(masked_jump_flooding_value, int2(0)));

  const int2 unmasked_jump_flooding_value = initialize_jump_flooding_value(texel, !is_masked);
  imageStore(srt.unmasked_pixels_img, texel, int4(unmasked_jump_flooding_value, int2(0)));
}

}  // namespace compositor::morphological_distance_threshold_seeds

PipelineCompute compositor_morphological_distance_threshold_seeds(
    compositor::morphological_distance_threshold_seeds::compute_main);
