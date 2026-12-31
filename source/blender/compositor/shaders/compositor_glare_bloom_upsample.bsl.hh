/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"

namespace compositor::glare_bloom_upsample {

struct Resources {
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, read_write, SFLOAT_16_16_16_16)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  /* Each invocation corresponds to one output pixel, where the output has twice the size of the
   * input. */
  int2 texel = int2(global_id.xy);

  /* Add 0.5 to evaluate the sampler at the center of the pixel and divide by the image size to
   * get the coordinates into the sampler's expected [0, 1] range. */
  float2 coordinates = (float2(texel) + float2(0.5f)) / float2(imageSize(srt.output_img));

  /* All the offsets in the following code section are in the normalized pixel space of the output
   * image, so compute its normalized pixel size. */
  float2 pixel_size = 1.0f / float2(imageSize(srt.output_img));

  /* Upsample by applying a 3x3 tent filter on the bi-linearly interpolated values evaluated at
   * the center of neighboring output pixels. As more tent filter upsampling passes are applied,
   * the result approximates a large sized Gaussian filter. This upsampling strategy is described
   * in the talk:
   *
   *   Next Generation Post Processing in Call of Duty: Advanced Warfare
   *   https://www.iryoku.com/next-generation-post-processing-in-call-of-duty-advanced-warfare
   *
   * In particular, the upsampling strategy is described and illustrated in slide 162 titled
   * "Upsampling - Our Solution". */
  float4 upsampled = float4(0.0f);
  upsampled += (4.0f / 16.0f) * texture(srt.input_tx, coordinates);
  upsampled += (2.0f / 16.0f) *
               texture(srt.input_tx, coordinates + pixel_size * float2(-1.0f, 0.0f));
  upsampled += (2.0f / 16.0f) *
               texture(srt.input_tx, coordinates + pixel_size * float2(0.0f, 1.0f));
  upsampled += (2.0f / 16.0f) *
               texture(srt.input_tx, coordinates + pixel_size * float2(1.0f, 0.0f));
  upsampled += (2.0f / 16.0f) *
               texture(srt.input_tx, coordinates + pixel_size * float2(0.0f, -1.0f));
  upsampled += (1.0f / 16.0f) *
               texture(srt.input_tx, coordinates + pixel_size * float2(-1.0f, -1.0f));
  upsampled += (1.0f / 16.0f) *
               texture(srt.input_tx, coordinates + pixel_size * float2(-1.0f, 1.0f));
  upsampled += (1.0f / 16.0f) *
               texture(srt.input_tx, coordinates + pixel_size * float2(1.0f, -1.0f));
  upsampled += (1.0f / 16.0f) *
               texture(srt.input_tx, coordinates + pixel_size * float2(1.0f, 1.0f));

  float4 combined = imageLoad(srt.output_img, texel) + upsampled;
  imageStore(srt.output_img, texel, float4(combined.rgb, 1.0f));
}

}  // namespace compositor::glare_bloom_upsample

PipelineCompute compositor_glare_bloom_upsample(compositor::glare_bloom_upsample::compute_main);
