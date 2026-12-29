/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_bicubic_sampler.bsl.hh"
#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::translate_wrapped {

struct Resources {
  [[compilation_constant]] const bool is_bicubic;
  [[push_constant]] const float2 translation;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  int2 size = texture_size(srt.input_tx);
  float2 translated_coordinates = (float2(texel) + float2(0.5f) - srt.translation) / float2(size);

  if (srt.is_bicubic) [[static_branch]] {
    imageStore(srt.output_img, texel, texture_bicubic(srt.input_tx, translated_coordinates));
  }
  else {
    imageStore(srt.output_img, texel, texture(srt.input_tx, translated_coordinates));
  }
}

}  // namespace compositor::translate_wrapped

PipelineCompute compositor_translate_wrapped(compositor::translate_wrapped::compute_main,
                                             compositor::translate_wrapped::Resources{
                                                 .is_bicubic = false,
                                             });
PipelineCompute compositor_translate_wrapped_bicubic(compositor::translate_wrapped::compute_main,
                                                     compositor::translate_wrapped::Resources{
                                                         .is_bicubic = true,
                                                     });
