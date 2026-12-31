/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::glare_streaks_accumulate {

struct Resources {
  [[push_constant]] const float attenuation_factor;
  [[sampler(0)]] const sampler2D streak_tx;
  [[image(0, read_write, SFLOAT_16_16_16_16)]] image2D accumulated_streaks_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);
  float4 attenuated_streak = texture_load(srt.streak_tx, texel) * srt.attenuation_factor;
  float4 current_accumulated_streaks = imageLoad(srt.accumulated_streaks_img, texel);
  float4 combined_streaks = current_accumulated_streaks + attenuated_streak;
  imageStore(srt.accumulated_streaks_img, texel, float4(combined_streaks.rgb, 1.0f));
}

}  // namespace compositor::glare_streaks_accumulate

PipelineCompute compositor_glare_streaks_accumulate(
    compositor::glare_streaks_accumulate::compute_main);
