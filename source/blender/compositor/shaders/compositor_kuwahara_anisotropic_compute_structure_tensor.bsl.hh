/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* Computes the structure tensor of the image using a Dirac delta window function as described in
 * section "3.2 Local Structure Estimation" of the paper:
 *
 *   Kyprianidis, Jan Eric. "Image and video abstraction by multi-scale anisotropic Kuwahara
 *   filtering." 2011.
 *
 * The structure tensor should then be smoothed using a Gaussian function to eliminate high
 * frequency details. */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::kuwahara_anisotropic_compute_structure_tensor {

struct Resources {
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D structure_tensor_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  /* The weight kernels of the filter optimized for rotational symmetry described in section
   * "3.2.1 Gradient Calculation". */
  constexpr float corner_weight = 0.182f;
  constexpr float center_weight = 1.0f - 2.0f * corner_weight;

  float3 x_partial_derivative =
      texture_load(srt.input_tx, texel + int2(-1, 1)).rgb * -corner_weight +
      texture_load(srt.input_tx, texel + int2(-1, 0)).rgb * -center_weight +
      texture_load(srt.input_tx, texel + int2(-1, -1)).rgb * -corner_weight +
      texture_load(srt.input_tx, texel + int2(1, 1)).rgb * corner_weight +
      texture_load(srt.input_tx, texel + int2(1, 0)).rgb * center_weight +
      texture_load(srt.input_tx, texel + int2(1, -1)).rgb * corner_weight;

  float3 y_partial_derivative =
      texture_load(srt.input_tx, texel + int2(-1, 1)).rgb * corner_weight +
      texture_load(srt.input_tx, texel + int2(0, 1)).rgb * center_weight +
      texture_load(srt.input_tx, texel + int2(1, 1)).rgb * corner_weight +
      texture_load(srt.input_tx, texel + int2(-1, -1)).rgb * -corner_weight +
      texture_load(srt.input_tx, texel + int2(0, -1)).rgb * -center_weight +
      texture_load(srt.input_tx, texel + int2(1, -1)).rgb * -corner_weight;

  float dxdx = dot(x_partial_derivative, x_partial_derivative);
  float dxdy = dot(x_partial_derivative, y_partial_derivative);
  float dydy = dot(y_partial_derivative, y_partial_derivative);

  /* We encode the structure tensor in a vec4 using a column major storage order. */
  float4 structure_tensor = float4(dxdx, dxdy, dxdy, dydy);

  imageStore(srt.structure_tensor_img, texel, structure_tensor);
}

}  // namespace compositor::kuwahara_anisotropic_compute_structure_tensor

PipelineCompute compositor_kuwahara_anisotropic_compute_structure_tensor(
    compositor::kuwahara_anisotropic_compute_structure_tensor::compute_main);
