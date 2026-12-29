/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* Tone mapping based on equation (1) and the trilinear interpolation between equations (6) and (7)
 * from Reinhard, Erik, and Kate Devlin. "Dynamic range reduction inspired by photoreceptor
 * physiology." IEEE transactions on visualization and computer graphics 11.1 (2005): 13-24. */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"
#include "gpu_shader_math_vector_safe.bsl.hh"

namespace compositor::tone_map_photoreceptor {

struct Resources {
  [[push_constant]] const float4 global_adaptation_level;
  [[push_constant]] const float contrast;
  [[push_constant]] const float intensity;
  [[push_constant]] const float chromatic_adaptation;
  [[push_constant]] const float light_adaptation;
  [[push_constant]] const float3 luminance_coefficients;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  float4 input_color = texture_load(srt.input_tx, texel);
  float input_luminance = dot(input_color.rgb, srt.luminance_coefficients);

  /* Trilinear interpolation between equations (6) and (7) from Reinhard's 2005 paper. */
  float4 local_adaptation_level = mix(
      float4(input_luminance), input_color, srt.chromatic_adaptation);
  float4 adaptation_level = mix(
      srt.global_adaptation_level, local_adaptation_level, srt.light_adaptation);

  /* Equation (1) from Reinhard's 2005 paper, assuming Vmax is 1. */
  float4 semi_saturation = pow(srt.intensity * adaptation_level, float4(srt.contrast));
  float4 tone_mapped_color = safe_divide(input_color, input_color + semi_saturation);

  imageStore(srt.output_img, texel, float4(tone_mapped_color.rgb, input_color.a));
}

}  // namespace compositor::tone_map_photoreceptor

PipelineCompute compositor_tone_map_photoreceptor(
    compositor::tone_map_photoreceptor::compute_main);
