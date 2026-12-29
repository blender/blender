/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* Tone mapping based on equation (3) from Reinhard, Erik, et al. "Photographic tone reproduction
 * for digital images." Proceedings of the 29th annual conference on Computer graphics and
 * interactive techniques. 2002. */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"
#include "gpu_shader_math_vector_safe.bsl.hh"

namespace compositor::tone_map_simple {

struct Resources {
  [[push_constant]] const float luminance_scale;
  [[push_constant]] const float luminance_scale_blend_factor;
  [[push_constant]] const float inverse_gamma;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float4 input_color = texture_load(srt.input_tx, texel);

  /* Equation (2) from Reinhard's 2002 paper. */
  float4 scaled_color = input_color * srt.luminance_scale;

  /* Equation (3) from Reinhard's 2002 paper, but with the 1 replaced with the blend factor for
   * more flexibility. See ToneMapOperation::compute_luminance_scale_blend_factor. */
  float4 denominator = srt.luminance_scale_blend_factor + scaled_color;
  float4 tone_mapped_color = safe_divide(scaled_color, denominator);

  if (srt.inverse_gamma != 0.0f) {
    tone_mapped_color = pow(max(tone_mapped_color, float4(0.0f)), float4(srt.inverse_gamma));
  }

  imageStore(srt.output_img, texel, float4(tone_mapped_color.rgb, input_color.a));
}

}  // namespace compositor::tone_map_simple

PipelineCompute compositor_tone_map_simple(compositor::tone_map_simple::compute_main);
