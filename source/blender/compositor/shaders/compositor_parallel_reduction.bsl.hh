/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"
#include "gpu_shader_math_base.bsl.hh"

namespace compositor::parallel_reduction {

template<typename T, enum TextureWriteFormat format, uint work_group_size> struct Resources {
  [[compilation_constant]] const bool need_bounds;
  [[compilation_constant]] const bool need_subtrahend;
  [[compilation_constant]] const bool need_luminance_coefficients;
  [[push_constant]] const bool is_initial_reduction;
  [[push_constant, condition(need_bounds)]] const T lower_bound;
  [[push_constant, condition(need_bounds)]] const T upper_bound;
  [[push_constant, condition(need_subtrahend)]] const T subtrahend;
  [[push_constant, condition(need_luminance_coefficients)]] const float3 luminance_coefficients;
  [[shared]] T reduction_data[work_group_size * work_group_size];
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, format)]] image2D output_img;
};

template struct Resources<float4, SFLOAT_32_32_32_32, 16>;
template struct Resources<float4, SFLOAT_32_32_32_32, 32>;
template struct Resources<float2, SFLOAT_32_32, 16>;
template struct Resources<float, SFLOAT_32, 16>;

/* Texture Loading Utilities.
 *
 * Utility functions to load the appropriate type from the float4 returned by the generic texture
 * loading function. This is just a swizzle in most cases. */
template<typename T> T load(float4 value)
{
  return value;
}

template<> float load<float>(float4 value)
{
  return value.x;
}

template<> float2 load<float2>(float4 value)
{
  return value.xy;
}

template<> float4 load<float4>(float4 value)
{
  return value;
}

/* Image Storing Utilities.
 *
 * Utility functions to convert the input value into a float4 value since this is what the image
 * store functions expect. */
float4 to_storage_value(float value)
{
  return float4(value);
}

float4 to_storage_value(float2 value)
{
  return value.xyyy;
}

float4 to_storage_value(float4 value)
{
  return value;
}

/* Identity Functions.
 *
 * This should return the value of the type that does not affect the output of the reduction. For
 * instance, sum reductions have an identity of 0, while max value reductions have an identity of
 * the minimum possible float value. */
struct IdentityZero {};
struct IdentityMinimumFloat {};
struct IdentityMaximumFloat {};
struct IdentityLowerBound {};
struct IdentityUpperBound {};

template<typename T, enum TextureWriteFormat format, uint work_group_size, typename IdentityValue>
T identity(const Resources<T, format, work_group_size> & /*srt*/)
{
  return T(0);
}

template<>
float identity<float, SFLOAT_32, 16, IdentityZero>(const Resources<float, SFLOAT_32, 16> & /*srt*/)
{
  return 0.0f;
}

template<>
float4 identity<float4, SFLOAT_32_32_32_32, 16, IdentityZero>(
    const Resources<float4, SFLOAT_32_32_32_32, 16> & /*srt*/)
{
  return float4(0.0f);
}

template<>
float4 identity<float4, SFLOAT_32_32_32_32, 32, IdentityZero>(
    const Resources<float4, SFLOAT_32_32_32_32, 32> & /*srt*/)
{
  return float4(0.0f);
}

template<>
float identity<float, SFLOAT_32, 16, IdentityMinimumFloat>(
    const Resources<float, SFLOAT_32, 16> & /*srt*/)
{
  return -FLT_MAX;
}

template<>
float2 identity<float2, SFLOAT_32_32, 16, IdentityMinimumFloat>(
    const Resources<float2, SFLOAT_32_32, 16> & /*srt*/)
{
  return float2(-FLT_MAX);
}

template<>
float4 identity<float4, SFLOAT_32_32_32_32, 16, IdentityMinimumFloat>(
    const Resources<float4, SFLOAT_32_32_32_32, 16> & /*srt*/)
{
  return float4(-FLT_MAX);
}

template<>
float identity<float, SFLOAT_32, 16, IdentityMaximumFloat>(
    const Resources<float, SFLOAT_32, 16> & /*srt*/)
{
  return FLT_MAX;
}

template<>
float4 identity<float4, SFLOAT_32_32_32_32, 16, IdentityMaximumFloat>(
    const Resources<float4, SFLOAT_32_32_32_32, 16> & /*srt*/)
{
  return float4(FLT_MAX);
}

template<>
float identity<float, SFLOAT_32, 16, IdentityLowerBound>(
    const Resources<float, SFLOAT_32, 16> &srt)
{
  if (srt.need_bounds) [[static_branch]] {
    return srt.lower_bound;
  }
  return 0.0f;
}

template<>
float identity<float, SFLOAT_32, 16, IdentityUpperBound>(
    const Resources<float, SFLOAT_32, 16> &srt)
{
  if (srt.need_bounds) [[static_branch]] {
    return srt.upper_bound;
  }
  return 0.0f;
}

/* Initialize Functions.
 *
 * This should compute the value that should be reduced from the loaded value. For instance, a sum
 * reduction would simply return the value while a sum squared difference reduction would compute
 * square the difference from a subtrahend. */
struct InitializeDefault {};
struct InitializeSquaredDifference {};
struct InitializeMinimumInRange {};
struct InitializeMaximumInRange {};
struct InitializeLuminance {};
struct InitializeLogLuminance {};

template<typename T,
         enum TextureWriteFormat format,
         uint work_group_size,
         typename InitializeFunction>
T initialize(const Resources<T, format, work_group_size> & /*srt*/, float4 value)
{
  return value;
}

template<>
float initialize<float, SFLOAT_32, 16, InitializeDefault>(
    const Resources<float, SFLOAT_32, 16> & /*srt*/, float4 value)
{
  return value.x;
}

template<>
float2 initialize<float2, SFLOAT_32_32, 16, InitializeDefault>(
    const Resources<float2, SFLOAT_32_32, 16> & /*srt*/, float4 value)
{
  return value.xy;
}

template<>
float4 initialize<float4, SFLOAT_32_32_32_32, 16, InitializeDefault>(
    const Resources<float4, SFLOAT_32_32_32_32, 16> & /*srt*/, float4 value)
{
  return value;
}

template<>
float4 initialize<float4, SFLOAT_32_32_32_32, 32, InitializeDefault>(
    const Resources<float4, SFLOAT_32_32_32_32, 32> & /*srt*/, float4 value)
{
  return value;
}

template<>
float4 initialize<float4, SFLOAT_32_32_32_32, 16, InitializeSquaredDifference>(
    const Resources<float4, SFLOAT_32_32_32_32, 16> &srt, float4 value)
{
  if (srt.need_subtrahend) [[static_branch]] {
    return square(value - srt.subtrahend);
  }
  return float4(0.0f);
}

template<>
float initialize<float, SFLOAT_32, 16, InitializeMinimumInRange>(
    const Resources<float, SFLOAT_32, 16> &srt, float4 value)
{
  if (srt.need_bounds) [[static_branch]] {
    return ((value.x <= srt.upper_bound) && (value.x >= srt.lower_bound)) ? value.x :
                                                                            srt.upper_bound;
  }
  return 0.0f;
}

template<>
float initialize<float, SFLOAT_32, 16, InitializeMaximumInRange>(
    const Resources<float, SFLOAT_32, 16> &srt, float4 value)
{
  if (srt.need_bounds) [[static_branch]] {
    return ((value.x <= srt.upper_bound) && (value.x >= srt.lower_bound)) ? value.x :
                                                                            srt.lower_bound;
  }
  return 0.0f;
}

template<>
float initialize<float, SFLOAT_32, 16, InitializeLuminance>(
    const Resources<float, SFLOAT_32, 16> &srt, float4 value)
{
  if (srt.need_luminance_coefficients) [[static_branch]] {
    return dot(value.rgb, srt.luminance_coefficients);
  }
  return 0.0f;
}

template<>
float initialize<float, SFLOAT_32, 16, InitializeLogLuminance>(
    const Resources<float, SFLOAT_32, 16> &srt, float4 value)
{
  if (srt.need_luminance_coefficients) [[static_branch]] {
    return log(max(dot(value.rgb, srt.luminance_coefficients), 1e-5f));
  }
  return 0.0f;
}

/* Reduce Functions.
 *
 * This should be a commutative and associative binary operator suitable for parallel reduction. */
struct ReduceSum {};
struct ReduceMinimum {};
struct ReduceMaximum {};
struct ReduceMinimumInRange {};
struct ReduceMaximumInRange {};
struct ReduceMaximumVelocity {};

template<typename T, enum TextureWriteFormat format, uint work_group_size, typename ReduceFunction>
T reduce(const Resources<T, format, work_group_size> & /*srt*/, T lhs, T rhs)
{
  return lhs + rhs;
}

template<>
float4 reduce<float4, SFLOAT_32_32_32_32, 16, ReduceSum>(
    const Resources<float4, SFLOAT_32_32_32_32, 16> & /*srt*/, float4 lhs, float4 rhs)
{
  return lhs + rhs;
}

template<>
float reduce<float, SFLOAT_32, 16, ReduceSum>(const Resources<float, SFLOAT_32, 16> & /*srt*/,
                                              float lhs,
                                              float rhs)
{
  return lhs + rhs;
}

template<>
float reduce<float, SFLOAT_32, 16, ReduceMinimum>(const Resources<float, SFLOAT_32, 16> & /*srt*/,
                                                  float lhs,
                                                  float rhs)
{
  return min(lhs, rhs);
}

template<>
float4 reduce<float4, SFLOAT_32_32_32_32, 16, ReduceMinimum>(
    const Resources<float4, SFLOAT_32_32_32_32, 16> & /*srt*/, float4 lhs, float4 rhs)
{
  return min(lhs, rhs);
}

template<>
float reduce<float, SFLOAT_32, 16, ReduceMaximum>(const Resources<float, SFLOAT_32, 16> & /*srt*/,
                                                  float lhs,
                                                  float rhs)
{
  return max(lhs, rhs);
}

template<>
float2 reduce<float2, SFLOAT_32_32, 16, ReduceMaximum>(
    const Resources<float2, SFLOAT_32_32, 16> & /*srt*/, float2 lhs, float2 rhs)
{
  return max(lhs, rhs);
}

template<>
float4 reduce<float4, SFLOAT_32_32_32_32, 16, ReduceMaximum>(
    const Resources<float4, SFLOAT_32_32_32_32, 16> & /*srt*/, float4 lhs, float4 rhs)
{
  return max(lhs, rhs);
}

template<>
float reduce<float, SFLOAT_32, 16, ReduceMinimumInRange>(
    const Resources<float, SFLOAT_32, 16> &srt, float lhs, float rhs)
{
  if (srt.need_bounds) [[static_branch]] {
    return ((rhs < lhs) && (rhs >= srt.lower_bound)) ? rhs : lhs;
  }
  return lhs;
}

template<>
float reduce<float, SFLOAT_32, 16, ReduceMaximumInRange>(
    const Resources<float, SFLOAT_32, 16> &srt, float lhs, float rhs)
{
  if (srt.need_bounds) [[static_branch]] {
    return ((rhs > lhs) && (rhs <= srt.upper_bound)) ? rhs : lhs;
  }
  return lhs;
}

template<>
float4 reduce<float4, SFLOAT_32_32_32_32, 32, ReduceMaximumVelocity>(
    const Resources<float4, SFLOAT_32_32_32_32, 32> & /*srt*/, float4 lhs, float4 rhs)
{
  return float4(dot(lhs.xy, lhs.xy) > dot(rhs.xy, rhs.xy) ? lhs.xy : rhs.xy,
                dot(lhs.zw, lhs.zw) > dot(rhs.zw, rhs.zw) ? lhs.zw : rhs.zw);
}

/* This shader reduces the given texture into a smaller texture of a size equal to the number of
 * work groups. In particular, each work group reduces its contents into a single value and writes
 * that value to a single pixel in the output image. The shader can be dispatched multiple times to
 * eventually reduce the image into a single pixel.
 *
 * The shader works by loading the whole data of each work group into a linear array, then it
 * reduces the second half of the array onto the first half of the array, then it reduces the
 * second quarter of the array onto the first quarter or the array, and so on until only one
 * element remains. The following figure illustrates the process for sum reduction on 8 elements.
 *
 *     .---. .---. .---. .---. .---. .---. .---. .---.
 *     | 0 | | 1 | | 2 | | 3 | | 4 | | 5 | | 6 | | 7 |  Original data.
 *     '---' '---' '---' '---' '---' '---' '---' '---'
 *       |.____|_____|_____|_____|     |     |     |
 *       ||    |.____|_____|___________|     |     |
 *       ||    ||    |.____|_________________|     |
 *       ||    ||    ||    |.______________________|  <--First reduction. Stride = 4.
 *       ||    ||    ||    ||
 *     .---. .---. .---. .----.
 *     | 4 | | 6 | | 8 | | 10 |                       <--Data after first reduction.
 *     '---' '---' '---' '----'
 *       |.____|_____|     |
 *       ||    |.__________|                          <--Second reduction. Stride = 2.
 *       ||    ||
 *     .----. .----.
 *     | 12 | | 16 |                                  <--Data after second reduction.
 *     '----' '----'
 *       |.____|
 *       ||                                           <--Third reduction. Stride = 1.
 *     .----.
 *     | 28 |
 *     '----'                                         <--Data after third reduction.
 *
 *
 * The shader is generic enough to implement many types of reductions. This is done by using
 * templating as can be seen in the implementation and the above templates.
 *
 * Doing the reduction in shared memory is faster, so a shared array is used where the whole data
 * of the work group will be loaded and reduced. The 2D structure of the work group is irrelevant
 * for reduction, so we just load the data in a 1D array to simplify reduction. */
template<typename T,
         enum TextureWriteFormat format,
         uint work_group_size,
         typename IdentityValue,
         typename InitializeFunction,
         typename ReduceFunction>
void reduction(Resources<T, format, work_group_size> &srt,
               const uint3 global_id,
               const uint local_index,
               const uint3 group_id)
{
  int2 texel = int2(global_id.xy);

  /* Initialize the shared array for out of bound invocations using the identity value of the
   * operation. */
  if (any(lessThan(texel, int2(0))) || any(greaterThanEqual(texel, texture_size(srt.input_tx)))) {
    srt.reduction_data[local_index] = identity<T, format, work_group_size, IdentityValue>(srt);
  }
  else {
    float4 value = texture_load_unbound(srt.input_tx, texel);

    /* Initialize the shared array given the previously loaded value. This step can be different
     * depending on whether this is the initial reduction pass or a latter one. Indeed, the input
     * texture for the initial reduction is the source texture itself, while the input texture to a
     * latter reduction pass is an intermediate texture after one or more reductions have happened.
     * This is significant because the data being reduced might be computed from the original data
     * and different from it, for instance, when summing the luminance of an image, the original
     * data is a float4 color, while the reduced data is a float luminance value. So for the
     * initial reduction pass, the luminance will be computed from the color, reduced, then stored
     * into an intermediate float texture. On the other hand, for latter reduction passes, the
     * luminance will be loaded directly and reduced without extra processing. */
    T data = srt.is_initial_reduction ?
                 initialize<T, format, work_group_size, InitializeFunction>(srt, value) :
                 load<T>(value);
    srt.reduction_data[local_index] = data;
  }

  /* Reduce the reduction data by half on every iteration until only one element remains. See the
   * above figure for an intuitive understanding of the stride value. */
  constexpr uint reduction_size = work_group_size * work_group_size;
  for (uint stride = reduction_size / 2; stride > 0; stride /= 2) {
    barrier();

    /* Only the threads up to the current stride should be active as can be seen in the diagram
     * above. Clamp the second read index to avoid out-of-bounds access for invocations at the
     * end of the work group, which would be undefined behavior in Vulkan. */
    const T first_value = srt.reduction_data[local_index];
    const T second_value = srt.reduction_data[min(local_index + stride, reduction_size - 1u)];

    /* Barrier ensures all reads complete before any writes begin. */
    barrier();

    /* Only the threads up to the current stride should be active as can be seen in the diagram
     * above. */
    if (local_index < stride) {
      /* Reduce each two elements that are stride apart, writing the result to the element with the
       * lower index, as can be seen in the diagram above. */
      const T result = reduce<T, format, work_group_size, ReduceFunction>(
          srt, first_value, second_value);
      srt.reduction_data[local_index] = result;
    }
  }

  /* Finally, the result of the reduction is available as the first element in the reduction data,
   * write it to the pixel corresponding to the work group, making sure only the one thread writes
   * it. */
  barrier();
  if (local_index == 0) {
    imageStore(srt.output_img, int2(group_id.xy), to_storage_value(srt.reduction_data[0]));
  }
}

template<typename T,
         enum TextureWriteFormat format,
         typename IdentityValue,
         typename InitializeFunction,
         typename ReduceFunction>
[[compute, local_size(16, 16)]]
void reduction16([[resource_table]] Resources<T, format, 16> &srt,
                 [[global_invocation_id]] const uint3 global_id,
                 [[local_invocation_index]] const uint local_index,
                 [[work_group_id]] const uint3 group_id)
{
  reduction<T, format, 16, IdentityValue, InitializeFunction, ReduceFunction>(
      srt, global_id, local_index, group_id);
}

template<typename T,
         enum TextureWriteFormat format,
         typename IdentityValue,
         typename InitializeFunction,
         typename ReduceFunction>
[[compute, local_size(32, 32)]]
void reduction32([[resource_table]] Resources<T, format, 32> &srt,
                 [[global_invocation_id]] const uint3 global_id,
                 [[local_invocation_index]] const uint local_index,
                 [[work_group_id]] const uint3 group_id)
{
  reduction<T, format, 32, IdentityValue, InitializeFunction, ReduceFunction>(
      srt, global_id, local_index, group_id);
}

template void reduction<float4,
                        SFLOAT_32_32_32_32,
                        16,
                        IdentityZero,
                        InitializeDefault,
                        ReduceSum>(Resources<float4, SFLOAT_32_32_32_32, 16> &srt,
                                   const uint3 global_id,
                                   const uint local_index,
                                   const uint3 group_id);
template void reduction16<float4, SFLOAT_32_32_32_32, IdentityZero, InitializeDefault, ReduceSum>(
    Resources<float4, SFLOAT_32_32_32_32, 16> &srt,
    const uint3 global_id,
    const uint local_index,
    const uint3 group_id);

template void reduction<float, SFLOAT_32, 16, IdentityZero, InitializeLogLuminance, ReduceSum>(
    Resources<float, SFLOAT_32, 16> &srt,
    const uint3 global_id,
    const uint local_index,
    const uint3 group_id);
template void reduction16<float, SFLOAT_32, IdentityZero, InitializeLogLuminance, ReduceSum>(
    Resources<float, SFLOAT_32, 16> &srt,
    const uint3 global_id,
    const uint local_index,
    const uint3 group_id);

template void reduction<float4,
                        SFLOAT_32_32_32_32,
                        16,
                        IdentityZero,
                        InitializeSquaredDifference,
                        ReduceSum>(Resources<float4, SFLOAT_32_32_32_32, 16> &srt,
                                   const uint3 global_id,
                                   const uint local_index,
                                   const uint3 group_id);
template void reduction16<float4,
                          SFLOAT_32_32_32_32,
                          IdentityZero,
                          InitializeSquaredDifference,
                          ReduceSum>(Resources<float4, SFLOAT_32_32_32_32, 16> &srt,
                                     const uint3 global_id,
                                     const uint local_index,
                                     const uint3 group_id);

template void reduction<float,
                        SFLOAT_32,
                        16,
                        IdentityMaximumFloat,
                        InitializeDefault,
                        ReduceMinimum>(Resources<float, SFLOAT_32, 16> &srt,
                                       const uint3 global_id,
                                       const uint local_index,
                                       const uint3 group_id);
template void reduction16<float,
                          SFLOAT_32,
                          IdentityMaximumFloat,
                          InitializeDefault,
                          ReduceMinimum>(Resources<float, SFLOAT_32, 16> &srt,
                                         const uint3 global_id,
                                         const uint local_index,
                                         const uint3 group_id);

template void reduction<float4,
                        SFLOAT_32_32_32_32,
                        16,
                        IdentityMaximumFloat,
                        InitializeDefault,
                        ReduceMinimum>(Resources<float4, SFLOAT_32_32_32_32, 16> &srt,
                                       const uint3 global_id,
                                       const uint local_index,
                                       const uint3 group_id);
template void reduction16<float4,
                          SFLOAT_32_32_32_32,
                          IdentityMaximumFloat,
                          InitializeDefault,
                          ReduceMinimum>(Resources<float4, SFLOAT_32_32_32_32, 16> &srt,
                                         const uint3 global_id,
                                         const uint local_index,
                                         const uint3 group_id);

template void reduction<float,
                        SFLOAT_32,
                        16,
                        IdentityMaximumFloat,
                        InitializeLuminance,
                        ReduceMinimum>(Resources<float, SFLOAT_32, 16> &srt,
                                       const uint3 global_id,
                                       const uint local_index,
                                       const uint3 group_id);
template void reduction16<float,
                          SFLOAT_32,
                          IdentityMaximumFloat,
                          InitializeLuminance,
                          ReduceMinimum>(Resources<float, SFLOAT_32, 16> &srt,
                                         const uint3 global_id,
                                         const uint local_index,
                                         const uint3 group_id);

template void reduction<float,
                        SFLOAT_32,
                        16,
                        IdentityUpperBound,
                        InitializeMinimumInRange,
                        ReduceMinimumInRange>(Resources<float, SFLOAT_32, 16> &srt,
                                              const uint3 global_id,
                                              const uint local_index,
                                              const uint3 group_id);
template void reduction16<float,
                          SFLOAT_32,
                          IdentityUpperBound,
                          InitializeMinimumInRange,
                          ReduceMinimumInRange>(Resources<float, SFLOAT_32, 16> &srt,
                                                const uint3 global_id,
                                                const uint local_index,
                                                const uint3 group_id);

template void reduction<float,
                        SFLOAT_32,
                        16,
                        IdentityMinimumFloat,
                        InitializeDefault,
                        ReduceMaximum>(Resources<float, SFLOAT_32, 16> &srt,
                                       const uint3 global_id,
                                       const uint local_index,
                                       const uint3 group_id);
template void reduction16<float,
                          SFLOAT_32,
                          IdentityMinimumFloat,
                          InitializeDefault,
                          ReduceMaximum>(Resources<float, SFLOAT_32, 16> &srt,
                                         const uint3 global_id,
                                         const uint local_index,
                                         const uint3 group_id);

template void reduction<float2,
                        SFLOAT_32_32,
                        16,
                        IdentityMinimumFloat,
                        InitializeDefault,
                        ReduceMaximum>(Resources<float2, SFLOAT_32_32, 16> &srt,
                                       const uint3 global_id,
                                       const uint local_index,
                                       const uint3 group_id);
template void reduction16<float2,
                          SFLOAT_32_32,
                          IdentityMinimumFloat,
                          InitializeDefault,
                          ReduceMaximum>(Resources<float2, SFLOAT_32_32, 16> &srt,
                                         const uint3 global_id,
                                         const uint local_index,
                                         const uint3 group_id);

template void reduction<float4,
                        SFLOAT_32_32_32_32,
                        16,
                        IdentityMinimumFloat,
                        InitializeDefault,
                        ReduceMaximum>(Resources<float4, SFLOAT_32_32_32_32, 16> &srt,
                                       const uint3 global_id,
                                       const uint local_index,
                                       const uint3 group_id);
template void reduction16<float4,
                          SFLOAT_32_32_32_32,
                          IdentityMinimumFloat,
                          InitializeDefault,
                          ReduceMaximum>(Resources<float4, SFLOAT_32_32_32_32, 16> &srt,
                                         const uint3 global_id,
                                         const uint local_index,
                                         const uint3 group_id);

template void reduction<float,
                        SFLOAT_32,
                        16,
                        IdentityMinimumFloat,
                        InitializeLuminance,
                        ReduceMaximum>(Resources<float, SFLOAT_32, 16> &srt,
                                       const uint3 global_id,
                                       const uint local_index,
                                       const uint3 group_id);
template void reduction16<float,
                          SFLOAT_32,
                          IdentityMinimumFloat,
                          InitializeLuminance,
                          ReduceMaximum>(Resources<float, SFLOAT_32, 16> &srt,
                                         const uint3 global_id,
                                         const uint local_index,
                                         const uint3 group_id);

template void reduction<float,
                        SFLOAT_32,
                        16,
                        IdentityLowerBound,
                        InitializeMaximumInRange,
                        ReduceMaximumInRange>(Resources<float, SFLOAT_32, 16> &srt,
                                              const uint3 global_id,
                                              const uint local_index,
                                              const uint3 group_id);
template void reduction16<float,
                          SFLOAT_32,
                          IdentityLowerBound,
                          InitializeMaximumInRange,
                          ReduceMaximumInRange>(Resources<float, SFLOAT_32, 16> &srt,
                                                const uint3 global_id,
                                                const uint local_index,
                                                const uint3 group_id);

template void reduction<float4,
                        SFLOAT_32_32_32_32,
                        32,
                        IdentityZero,
                        InitializeDefault,
                        ReduceMaximumVelocity>(Resources<float4, SFLOAT_32_32_32_32, 32> &srt,
                                               const uint3 global_id,
                                               const uint local_index,
                                               const uint3 group_id);
template void reduction32<float4,
                          SFLOAT_32_32_32_32,
                          IdentityZero,
                          InitializeDefault,
                          ReduceMaximumVelocity>(Resources<float4, SFLOAT_32_32_32_32, 32> &srt,
                                                 const uint3 global_id,
                                                 const uint local_index,
                                                 const uint3 group_id);

}  // namespace compositor::parallel_reduction

PipelineCompute compositor_sum_color(
    compositor::parallel_reduction::reduction16<float4,
                                                SFLOAT_32_32_32_32,
                                                compositor::parallel_reduction::IdentityZero,
                                                compositor::parallel_reduction::InitializeDefault,
                                                compositor::parallel_reduction::ReduceSum>,
    compositor::parallel_reduction::Resources<float4, SFLOAT_32_32_32_32, 16>{
        .need_bounds = false,
        .need_subtrahend = false,
        .need_luminance_coefficients = false,
    });
PipelineCompute compositor_sum_log_luminance(
    compositor::parallel_reduction::reduction16<
        float,
        SFLOAT_32,
        compositor::parallel_reduction::IdentityZero,
        compositor::parallel_reduction::InitializeLogLuminance,
        compositor::parallel_reduction::ReduceSum>,
    compositor::parallel_reduction::Resources<float, SFLOAT_32, 16>{
        .need_bounds = false,
        .need_subtrahend = false,
        .need_luminance_coefficients = true,
    });
PipelineCompute compositor_sum_squared_difference_color(
    compositor::parallel_reduction::reduction16<
        float4,
        SFLOAT_32_32_32_32,
        compositor::parallel_reduction::IdentityZero,
        compositor::parallel_reduction::InitializeSquaredDifference,
        compositor::parallel_reduction::ReduceSum>,
    compositor::parallel_reduction::Resources<float4, SFLOAT_32_32_32_32, 16>{
        .need_bounds = false,
        .need_subtrahend = true,
        .need_luminance_coefficients = false,
    });
PipelineCompute compositor_minimum_float(
    compositor::parallel_reduction::reduction16<
        float,
        SFLOAT_32,
        compositor::parallel_reduction::IdentityMaximumFloat,
        compositor::parallel_reduction::InitializeDefault,
        compositor::parallel_reduction::ReduceMinimum>,
    compositor::parallel_reduction::Resources<float, SFLOAT_32, 16>{
        .need_bounds = false,
        .need_subtrahend = false,
        .need_luminance_coefficients = false,
    });
PipelineCompute compositor_minimum_float4(
    compositor::parallel_reduction::reduction16<
        float4,
        SFLOAT_32_32_32_32,
        compositor::parallel_reduction::IdentityMaximumFloat,
        compositor::parallel_reduction::InitializeDefault,
        compositor::parallel_reduction::ReduceMinimum>,
    compositor::parallel_reduction::Resources<float4, SFLOAT_32_32_32_32, 16>{
        .need_bounds = false,
        .need_subtrahend = false,
        .need_luminance_coefficients = false,
    });
PipelineCompute compositor_minimum_luminance(
    compositor::parallel_reduction::reduction16<
        float,
        SFLOAT_32,
        compositor::parallel_reduction::IdentityMaximumFloat,
        compositor::parallel_reduction::InitializeLuminance,
        compositor::parallel_reduction::ReduceMinimum>,
    compositor::parallel_reduction::Resources<float, SFLOAT_32, 16>{
        .need_bounds = false,
        .need_subtrahend = false,
        .need_luminance_coefficients = true,
    });
PipelineCompute compositor_minimum_float_in_range(
    compositor::parallel_reduction::reduction16<
        float,
        SFLOAT_32,
        compositor::parallel_reduction::IdentityUpperBound,
        compositor::parallel_reduction::InitializeMinimumInRange,
        compositor::parallel_reduction::ReduceMinimumInRange>,
    compositor::parallel_reduction::Resources<float, SFLOAT_32, 16>{
        .need_bounds = true,
        .need_subtrahend = false,
        .need_luminance_coefficients = false,
    });
PipelineCompute compositor_maximum_float(
    compositor::parallel_reduction::reduction16<
        float,
        SFLOAT_32,
        compositor::parallel_reduction::IdentityMinimumFloat,
        compositor::parallel_reduction::InitializeDefault,
        compositor::parallel_reduction::ReduceMaximum>,
    compositor::parallel_reduction::Resources<float, SFLOAT_32, 16>{
        .need_bounds = false,
        .need_subtrahend = false,
        .need_luminance_coefficients = false,
    });
PipelineCompute compositor_maximum_float2(
    compositor::parallel_reduction::reduction16<
        float2,
        SFLOAT_32_32,
        compositor::parallel_reduction::IdentityMinimumFloat,
        compositor::parallel_reduction::InitializeDefault,
        compositor::parallel_reduction::ReduceMaximum>,
    compositor::parallel_reduction::Resources<float2, SFLOAT_32_32, 16>{
        .need_bounds = false,
        .need_subtrahend = false,
        .need_luminance_coefficients = false,
    });
PipelineCompute compositor_maximum_float4(
    compositor::parallel_reduction::reduction16<
        float4,
        SFLOAT_32_32_32_32,
        compositor::parallel_reduction::IdentityMinimumFloat,
        compositor::parallel_reduction::InitializeDefault,
        compositor::parallel_reduction::ReduceMaximum>,
    compositor::parallel_reduction::Resources<float4, SFLOAT_32_32_32_32, 16>{
        .need_bounds = false,
        .need_subtrahend = false,
        .need_luminance_coefficients = false,
    });
PipelineCompute compositor_maximum_luminance(
    compositor::parallel_reduction::reduction16<
        float,
        SFLOAT_32,
        compositor::parallel_reduction::IdentityMinimumFloat,
        compositor::parallel_reduction::InitializeLuminance,
        compositor::parallel_reduction::ReduceMaximum>,
    compositor::parallel_reduction::Resources<float, SFLOAT_32, 16>{
        .need_bounds = false,
        .need_subtrahend = false,
        .need_luminance_coefficients = true,
    });
PipelineCompute compositor_maximum_float_in_range(
    compositor::parallel_reduction::reduction16<
        float,
        SFLOAT_32,
        compositor::parallel_reduction::IdentityLowerBound,
        compositor::parallel_reduction::InitializeMaximumInRange,
        compositor::parallel_reduction::ReduceMaximumInRange>,
    compositor::parallel_reduction::Resources<float, SFLOAT_32, 16>{
        .need_bounds = true,
        .need_subtrahend = false,
        .need_luminance_coefficients = false,
    });
PipelineCompute compositor_maximum_velocity(
    compositor::parallel_reduction::reduction32<
        float4,
        SFLOAT_32_32_32_32,
        compositor::parallel_reduction::IdentityZero,
        compositor::parallel_reduction::InitializeDefault,
        compositor::parallel_reduction::ReduceMaximumVelocity>,
    compositor::parallel_reduction::Resources<float4, SFLOAT_32_32_32_32, 32>{
        .need_bounds = false,
        .need_subtrahend = false,
        .need_luminance_coefficients = false,
    });
