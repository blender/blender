/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* Blur the input horizontally by applying a fourth order IIR filter approximating a Gaussian
 * filter using Deriche's design method. This is based on the following paper:
 *
 *   Deriche, Rachid. Recursively implementating the Gaussian and its derivatives. Diss. INRIA,
 *   1993.
 *
 * We run two filters per row in parallel, one for the causal filter and one for the non causal
 * filter, storing the result of each separately. See the DericheGaussianCoefficients class and the
 * implementation for more information. */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::deriche_gaussian_blur {

struct Resources {
  [[push_constant]] const float4 causal_feedforward_coefficients;
  [[push_constant]] const float4 non_causal_feedforward_coefficients;
  [[push_constant]] const float4 feedback_coefficients;
  [[push_constant]] const float causal_boundary_coefficient;
  [[push_constant]] const float non_causal_boundary_coefficient;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D causal_output_img;
  [[image(1, write, SFLOAT_16_16_16_16)]] image2D non_causal_output_img;
};

[[compute, local_size(128, 2)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  constexpr int filter_order = 4;
  /* The shader runs parallel across rows but serially across columns. */
  int y = int(global_id.x);
  int width = texture_size(srt.input_tx).x;

  /* The second dispatch dimension is two dispatches, one for the causal filter and one for the non
   * causal one. */
  bool is_causal = global_id.y == 0;
  float4 feedforward_coefficients = is_causal ? srt.causal_feedforward_coefficients :
                                                srt.non_causal_feedforward_coefficients;
  float boundary_coefficient = is_causal ? srt.causal_boundary_coefficient :
                                           srt.non_causal_boundary_coefficient;

  /* Create an array that holds the last filter_order inputs along with the current input. The
   * current input is at index 0 and the oldest input is at index filter_order. We assume Neumann
   * boundary condition, so we initialize all inputs by the boundary pixel. */
  int2 boundary_texel = is_causal ? int2(0, y) : int2(width - 1, y);
  float4 input_boundary = texture_load(srt.input_tx, boundary_texel);
  float4 inputs[filter_order + 1] = {
      input_boundary, input_boundary, input_boundary, input_boundary, input_boundary};

  /* Create an array that holds the last filter_order outputs along with the current output. The
   * current output is at index 0 and the oldest output is at index filter_order. We assume Neumann
   * boundary condition, so we initialize all outputs by the boundary pixel multiplied by the
   * boundary coefficient. See the DericheGaussianCoefficients class for more information on the
   * boundary handing. */
  float4 output_boundary = input_boundary * boundary_coefficient;
  float4 outputs[filter_order + 1] = {
      output_boundary, output_boundary, output_boundary, output_boundary, output_boundary};

  for (int x = 0; x < width; x++) {
    /* Run forward across rows for the causal filter and backward for the non causal filter. */
    int2 texel = is_causal ? int2(x, y) : int2(width - 1 - x, y);
    inputs[0] = texture_load(srt.input_tx, texel);

    /* Compute Equation (28) for the causal filter or Equation (29) for the non causal filter. The
     * only difference is that the non causal filter ignores the current value and starts from the
     * previous input, as can be seen in the subscript of the first input term in both equations.
     * So add one while indexing the non causal inputs. */
    outputs[0] = float4(0.0f);
    int first_input_index = is_causal ? 0 : 1;
    for (int i = 0; i < filter_order; i++) {
      outputs[0] += feedforward_coefficients[i] * inputs[first_input_index + i];
      outputs[0] -= srt.feedback_coefficients[i] * outputs[i + 1];
    }

    /* Store the causal and non causal outputs independently, then sum them in a separate shader
     * dispatch for better parallelism. */
    if (is_causal) {
      imageStore(srt.causal_output_img, texel, outputs[0]);
    }
    else {
      imageStore(srt.non_causal_output_img, texel, outputs[0]);
    }

    /* Shift the inputs temporally by one. The oldest input is discarded, while the current input
     * will retain its value but will be overwritten with the new current value in the next
     * iteration. */
    for (int i = filter_order; i >= 1; i--) {
      inputs[i] = inputs[i - 1];
    }

    /* Shift the outputs temporally by one. The oldest output is discarded, while the current
     * output will retain its value but will be overwritten with the new current value in the next
     * iteration. */
    for (int i = filter_order; i >= 1; i--) {
      outputs[i] = outputs[i - 1];
    }
  }
}

}  // namespace compositor::deriche_gaussian_blur

PipelineCompute compositor_deriche_gaussian_blur(compositor::deriche_gaussian_blur::compute_main);
