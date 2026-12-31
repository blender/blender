/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"
#include "gpu_shader_math_safe.bsl.hh"
#include "gpu_shader_math_vector_reduce.bsl.hh"

namespace compositor::glare_bloom_downsample {

struct Resources {
  [[compilation_constant]] const bool use_karis_average;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

/* Computes the weighted average of the given four colors, which are assumed to the colors of
 * spatially neighboring pixels. The weights are computed so as to reduce the contributions of
 * fireflies on the result by applying a form of local tone mapping as described by Brian Karis in
 * the article "Graphic Rants: Tone Mapping".
 *
 * https://graphicrants.blogspot.com/2013/12/tone-mapping.html */
float4 karis_brightness_weighted_sum(float4 color1, float4 color2, float4 color3, float4 color4)
{
  float4 brightness = float4(
      reduce_max(color1), reduce_max(color2), reduce_max(color3), reduce_max(color4));
  float4 weights = 1.0f / (brightness + 1.0f);
  return ((color1 * weights[0] + color2 * weights[1] + color3 * weights[2] + color4 * weights[3]) *
          safe_rcp(weights[0] + weights[1] + weights[2] + weights[3]));
}

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  /* Each invocation corresponds to one output pixel, where the output has half the size of the
   * input. */
  int2 texel = int2(global_id.xy);

  /* Add 0.5 to evaluate the sampler at the center of the pixel and divide by the image size to
   * get the coordinates into the sampler's expected [0, 1] range. */
  float2 coordinates = (float2(texel) + float2(0.5f)) / float2(imageSize(srt.output_img));

  /* All the offsets in the following code section are in the normalized pixel space of the input
   * texture, so compute its normalized pixel size. */
  float2 pixel_size = 1.0f / float2(texture_size(srt.input_tx));

  /* Each invocation downsamples a 6x6 area of pixels around the center of the corresponding output
   * pixel, but instead of sampling each of the 36 pixels in the area, we only sample 13 positions
   * using bilinear fetches at the center of a number of overlapping square 4-pixel groups. This
   * downsampling strategy is described in the talk:
   *
   *   Next Generation Post Processing in Call of Duty: Advanced Warfare
   *   https://www.iryoku.com/next-generation-post-processing-in-call-of-duty-advanced-warfare
   *
   * In particular, the downsampling strategy is described and illustrated in slide 153 titled
   * "Downsampling - Our Solution". This is employed as it significantly improves the stability of
   * the glare as can be seen in the videos in the talk. */
  float4 center = texture(srt.input_tx, coordinates);
  float4 upper_left_near = texture(srt.input_tx, coordinates + pixel_size * float2(-1.0f, 1.0f));
  float4 upper_right_near = texture(srt.input_tx, coordinates + pixel_size * float2(1.0f, 1.0f));
  float4 lower_left_near = texture(srt.input_tx, coordinates + pixel_size * float2(-1.0f, -1.0f));
  float4 lower_right_near = texture(srt.input_tx, coordinates + pixel_size * float2(1.0f, -1.0f));
  float4 left_far = texture(srt.input_tx, coordinates + pixel_size * float2(-2.0f, 0.0f));
  float4 right_far = texture(srt.input_tx, coordinates + pixel_size * float2(2.0f, 0.0f));
  float4 upper_far = texture(srt.input_tx, coordinates + pixel_size * float2(0.0f, 2.0f));
  float4 lower_far = texture(srt.input_tx, coordinates + pixel_size * float2(0.0f, -2.0f));
  float4 upper_left_far = texture(srt.input_tx, coordinates + pixel_size * float2(-2.0f, 2.0f));
  float4 upper_right_far = texture(srt.input_tx, coordinates + pixel_size * float2(2.0f, 2.0f));
  float4 lower_left_far = texture(srt.input_tx, coordinates + pixel_size * float2(-2.0f, -2.0f));
  float4 lower_right_far = texture(srt.input_tx, coordinates + pixel_size * float2(2.0f, -2.0f));

  if (!srt.use_karis_average) [[static_branch]] {
    /* The original weights equation mentioned in slide 153 is:
     *   0.5 + 0.125 + 0.125 + 0.125 + 0.125 = 1
     * The 0.5 corresponds to the center group of pixels and the 0.125f corresponds to the other
     * groups of pixels. The center is sampled 4 times, the far non corner pixels are sampled 2
     * times, the near corner pixels are sampled only once; but their weight is quadruple the
     * weights of other groups; so they count as sampled 4 times, finally the far corner pixels are
     * sampled only once, essentially totaling 32 samples. So the weights are as used in the
     * following code section. */
    float4 result = (4.0f / 32.0f) * center +
                    (4.0f / 32.0f) *
                        (upper_left_near + upper_right_near + lower_left_near + lower_right_near) +
                    (2.0f / 32.0f) * (left_far + right_far + upper_far + lower_far) +
                    (1.0f / 32.0f) *
                        (upper_left_far + upper_right_far + lower_left_far + lower_right_far);
    imageStore(srt.output_img, texel, result);
  }
  else {
    /* Reduce the contributions of fireflies on the result by reducing each group of pixels using a
     * Karis brightness weighted sum. This is described in slide 168 titled "Fireflies - Partial
     * Karis Average".
     *
     * This needn't be done on all downsampling passes, but only the first one, since fireflies
     * will not survive the first pass, later passes can use the weighted average. */
    float4 center_weighted_sum = karis_brightness_weighted_sum(
        upper_left_near, upper_right_near, lower_right_near, lower_left_near);
    float4 upper_left_weighted_sum = karis_brightness_weighted_sum(
        upper_left_far, upper_far, center, left_far);
    float4 upper_right_weighted_sum = karis_brightness_weighted_sum(
        upper_far, upper_right_far, right_far, center);
    float4 lower_right_weighted_sum = karis_brightness_weighted_sum(
        center, right_far, lower_right_far, lower_far);
    float4 lower_left_weighted_sum = karis_brightness_weighted_sum(
        left_far, center, lower_far, lower_left_far);

    /* The original weights equation mentioned in slide 153 is:
     *   0.5 + 0.125 + 0.125 + 0.125 + 0.125 = 1
     * Multiply both sides by 8 and you get:
     *   4 + 1 + 1 + 1 + 1 = 8
     * So the weights are as used in the following code section. */
    float4 result = (4.0f / 8.0f) * center_weighted_sum +
                    (1.0f / 8.0f) * (upper_left_weighted_sum + upper_right_weighted_sum +
                                     lower_left_weighted_sum + lower_right_weighted_sum);
    imageStore(srt.output_img, texel, result);
  }
}

}  // namespace compositor::glare_bloom_downsample

PipelineCompute compositor_glare_bloom_downsample_simple_average(
    compositor::glare_bloom_downsample::compute_main,
    compositor::glare_bloom_downsample::Resources{
        .use_karis_average = false,
    });
PipelineCompute compositor_glare_bloom_downsample_karis_average(
    compositor::glare_bloom_downsample::compute_main,
    compositor::glare_bloom_downsample::Resources{
        .use_karis_average = true,
    });
