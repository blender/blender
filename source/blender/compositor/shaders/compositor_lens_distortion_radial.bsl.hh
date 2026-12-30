/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_common_hash.bsl.hh"
#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::lens_distortion_radial {

struct Resources {
  [[compilation_constant]] const bool use_jitter;
  [[push_constant]] const float3 chromatic_distortion;
  [[push_constant]] const float scale;
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_16_16_16_16)]] image2D output_img;
};

/* A model that approximates lens distortion parameterized by a distortion parameter and dependent
 * on the squared distance to the center of the image. The distorted pixel is then computed as the
 * scalar multiplication of the pixel coordinates with the value returned by this model. See the
 * compute_distorted_uv function for more details. */
float compute_distortion_scale(const float distortion, const float distance_squared)
{
  return 1.0f / (1.0f + sqrt(max(0.0f, 1.0f - distortion * distance_squared)));
}

/* A vectorized version of compute_distortion_scale that is applied on the chromatic distortion
 * parameters passed to the shader. */
float3 compute_chromatic_distortion_scale(const float3 &chromatic_distortion,
                                          const float distance_squared)
{
  return 1.0f / (1.0f + sqrt(max(float3(0.0f), 1.0f - chromatic_distortion * distance_squared)));
}

/* Compute the image coordinates after distortion by the given distortion scale computed by the
 * compute_distortion_scale function. Note that the function expects centered normalized UV
 * coordinates but outputs non-centered image coordinates. */
float2 compute_distorted_uv(const float2 &uv, const float uv_scale, const int2 &size)
{
  return (uv * uv_scale + 0.5f) * float2(size);
}

/* Compute the number of integration steps that should be used to approximate the distorted pixel
 * using a heuristic, see the compute_number_of_steps function for more details. The numbers of
 * steps is proportional to the number of pixels spanned by the distortion amount. For jitter
 * distortion, the square root of the distortion amount plus 1 is used with a minimum of 2 steps.
 * For non-jitter distortion, the distortion amount plus 1 is used as the number of steps */
int compute_number_of_integration_steps_heuristic(const float distortion, const bool use_jitter)
{
  if (use_jitter) {
    return distortion < 4.0f ? 2 : int(sqrt(distortion + 1.0f));
  }
  return int(distortion + 1.0f);
}

/* Compute the number of integration steps that should be used to compute each channel of the
 * distorted pixel. Each of the channels are distorted by their respective chromatic distortion
 * amount, then the amount of distortion between each two consecutive channels is computed, this
 * amount is then used to heuristically infer the number of needed integration steps, see the
 * integrate_distortion function for more information. */
int4 compute_number_of_integration_steps(const float3 &chromatic_distortion,
                                         const int2 &size,
                                         const float2 &uv,
                                         float distance_squared,
                                         const bool use_jitter)
{
  /* Distort each channel by its respective chromatic distortion amount. */
  float3 distortion_scale = compute_chromatic_distortion_scale(chromatic_distortion,
                                                               distance_squared);
  float2 distorted_uv_red = compute_distorted_uv(uv, distortion_scale.r, size);
  float2 distorted_uv_green = compute_distorted_uv(uv, distortion_scale.g, size);
  float2 distorted_uv_blue = compute_distorted_uv(uv, distortion_scale.b, size);

  /* Infer the number of needed integration steps to compute the distorted red channel starting
   * from the green channel. */
  float distortion_red = distance(distorted_uv_red, distorted_uv_green);
  int steps_red = compute_number_of_integration_steps_heuristic(distortion_red, use_jitter);

  /* Infer the number of needed integration steps to compute the distorted blue channel starting
   * from the green channel. */
  float distortion_blue = distance(distorted_uv_green, distorted_uv_blue);
  int steps_blue = compute_number_of_integration_steps_heuristic(distortion_blue, use_jitter);

  /* The number of integration steps used to compute the green and the alpha channels is the sum of
   * both the red and the blue channel steps because they are computed once with each of them. */
  return int4(steps_red, steps_red + steps_blue, steps_blue, steps_red + steps_blue);
}

/* Returns a random jitter amount, which is essentially a random value in the [0, 1] range. If
 * jitter is not enabled, return a constant 0.5 value instead. */
float get_jitter(const int2 &texel, const int seed, const bool use_jitter)
{
  if (use_jitter) {
    return hash_uint3_to_float(texel.x, texel.y, seed);
  }

  return 0.5f;
}

/* Each color channel may have a different distortion with the guarantee that the red will have the
 * lowest distortion while the blue will have the highest one. If each channel is distorted
 * independently, the image will look disintegrated, with each channel seemingly merely shifted.
 * Consequently, the distorted pixels needs to be computed by integrating along the path of change
 * of distortion starting from one channel to another. For instance, to compute the distorted red
 * from the distorted green, we accumulate the color of the distorted pixel starting from the
 * distortion of the red, taking small steps until we reach the distortion of the green. The pixel
 * color is weighted such that it is maximum at the start distortion and zero at the end distortion
 * in an arithmetic progression. The integration steps can be augmented with random values to
 * simulate lens jitter. Finally, it should be noted that this function integrates both the start
 * and end channels in reverse directions for more efficient computation. */
float4 integrate_distortion(const int2 &texel,
                            const sampler2D input_tx,
                            const int2 &size,
                            const float3 &chromatic_distortion,
                            const int start,
                            const int end,
                            const float distance_squared,
                            const float2 &uv,
                            const int steps,
                            const bool use_jitter)
{
  float4 accumulated_color = float4(0.0f);
  float distortion_amount = chromatic_distortion[end] - chromatic_distortion[start];
  for (int i = 0; i < steps; i++) {
    /* The increment will be in the [0, 1) range across iterations. Include the start channel in
     * the jitter seed to make sure each channel gets a different jitter. */
    float increment = (i + get_jitter(texel, start * steps + i, use_jitter)) / steps;
    float distortion = chromatic_distortion[start] + increment * distortion_amount;
    float distortion_scale = compute_distortion_scale(distortion, distance_squared);

    /* Sample the color at the distorted coordinates and accumulate it weighted by the increment
     * value for both the start and end channels. */
    float2 distorted_uv = compute_distorted_uv(uv, distortion_scale, size);
    float4 color = texture(input_tx, distorted_uv / float2(size));
    accumulated_color[start] += (1.0f - increment) * color[start];
    accumulated_color[end] += increment * color[end];
    accumulated_color.w += color.w;
  }
  return accumulated_color;
}

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id)
{
  int2 texel = int2(global_id.xy);

  /* Compute the UV image coordinates in the range [-1, 1] as well as the squared distance to the
   * center of the image, which is at (0, 0) in the UV coordinates. */
  const int2 input_size = texture_size(srt.input_tx);
  float2 center = float2(input_size) / 2.0f;
  float2 uv = srt.scale * (float2(texel) + float2(0.5f) - center) / center;
  float distance_squared = dot(uv, uv);

  /* If any of the color channels will get distorted outside of the screen beyond what is possible,
   * write a zero transparent color and return. */
  if (any(greaterThan(srt.chromatic_distortion * distance_squared, float3(1.0f)))) {
    imageStore(srt.output_img, texel, float4(0.0f));
    return;
  }

  /* Compute the number of integration steps that should be used to compute each channel of the
   * distorted pixel. */
  int4 number_of_steps = compute_number_of_integration_steps(
      srt.chromatic_distortion, input_size, uv, distance_squared, srt.use_jitter);

  /* Integrate the distortion of the red and green, then the green and blue channels. That means
   * the green will be integrated twice, but this is accounted for in the number of steps which the
   * color will later be divided by. See the compute_number_of_integration_steps function for more
   * details. */
  float4 color = float4(0.0f);
  color += integrate_distortion(texel,
                                srt.input_tx,
                                input_size,
                                srt.chromatic_distortion,
                                0,
                                1,
                                distance_squared,
                                uv,
                                number_of_steps.r,
                                srt.use_jitter);
  color += integrate_distortion(texel,
                                srt.input_tx,
                                input_size,
                                srt.chromatic_distortion,
                                1,
                                2,
                                distance_squared,
                                uv,
                                number_of_steps.b,
                                srt.use_jitter);

  /* The integration above performed weighted accumulation, and thus the color needs to be divided
   * by the sum of the weights. Assuming no jitter, the weights are generated as an arithmetic
   * progression starting from (0.5 / n) to ((n - 0.5) / n) for n terms. The sum of an arithmetic
   * progression can be computed as (n * (start + end) / 2), which when subsisting the start and
   * end reduces to (n / 2). So the color should be multiplied by 2 / n. On the other hand alpha
   * is not weighted by the arithmetic progression, so it is multiplied by (1.0) and it is
   * normalized by averaging only (i.e. division by (n)). The jitter sequence approximately sums to
   * the same value because it is a uniform random value whose mean value is 0.5, so the expression
   * doesn't change regardless of jitter. */
  color *= float4(float3(2.0f), 1.0f) / float4(number_of_steps);

  imageStore(srt.output_img, texel, color);
}

}  // namespace compositor::lens_distortion_radial

PipelineCompute compositor_lens_distortion_radial(compositor::lens_distortion_radial::compute_main,
                                                  compositor::lens_distortion_radial::Resources{
                                                      .use_jitter = false,
                                                  });
PipelineCompute compositor_lens_distortion_radial_jitter(
    compositor::lens_distortion_radial::compute_main,
    compositor::lens_distortion_radial::Resources{
        .use_jitter = true,
    });
