/* SPDX-FileCopyrightText: 2011-2022 Blender Foundation
 *
 * SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include "kernel/film/light_passes.h"

#include "kernel/integrator/path_state.h"
#include "kernel/integrator/state_flow.h"
#include "kernel/light/light.h"
#include "kernel/light/sample.h"

#include "kernel/geom/object.h"
#include "kernel/types.h"

CCL_NAMESPACE_BEGIN

ccl_device_inline ShaderEvalResult integrate_light_forward(
    KernelGlobals kg, IntegratorState state, ccl_global float *ccl_restrict render_buffer)
{
  /* Setup light sample. */
  Intersection isect ccl_optional_struct_init;
  integrator_state_read_isect(state, &isect);

  guiding_record_light_surface_segment(kg, state, &isect);

  const float3 ray_P = INTEGRATOR_STATE(state, ray, P);
  const float3 ray_D = INTEGRATOR_STATE(state, ray, D);

  /* Advance ray to new start distance. */
  INTEGRATOR_STATE_WRITE(state, ray, tmin) = intersection_t_offset(isect.t);

  const ccl_global KernelLight *klight = &kernel_data_fetch(lights, isect.prim);
  const uint32_t path_flag = INTEGRATOR_STATE(state, path, flag);
  const float3 N = (light_eval_from_intersection_uses_normal(klight)) ?
                       float3(INTEGRATOR_STATE(state, path, mis_origin_n)) :
                       zero_float3();

  const LightEval light_eval = light_eval_from_intersection(
      kg, &isect, ray_P, ray_D, N, path_flag);
  if (light_eval.eval_fac == 0.0f) {
    return SHADER_EVAL_EMPTY;
  }

  const PathRayVisibility path_visibility = INTEGRATOR_STATE(state, path, visibility);

  /* Use visibility flag to skip lights. */
#ifdef __PASSES__
  if (!is_light_shader_visible_to_path(klight->shader_id, path_visibility, path_flag)) {
    return SHADER_EVAL_EMPTY;
  }
#endif

  /* Evaluate light shader. */
  Spectrum shader_eval;
  const ShaderEvalResult eval_result = light_sample_shader_eval_forward(
      kg, state, isect.prim, ray_P, ray_D, isect.t, shader_eval);
  if (eval_result == SHADER_EVAL_CACHE_MISS) {
    return SHADER_EVAL_CACHE_MISS;
  }
  const float3 eval = shader_eval * light_eval.eval_fac;
  if (is_zero(eval)) {
    return SHADER_EVAL_EMPTY;
  }

  /* MIS weighting. */
  const float mis_weight = light_sample_mis_weight_forward_lamp(
      kg, state, path_visibility, path_flag, isect.object, light_eval.pdf, ray_P);

  /* Write to render buffer. */
  guiding_record_surface_emission(kg, state, eval, mis_weight);
  film_write_surface_emission(
      kg, state, eval, mis_weight, render_buffer, object_lightgroup(kg, klight->object_id));
  return SHADER_EVAL_OK;
}

/* Evaluate light shader at intersection in forward path tracing. */
ccl_device void integrator_shade_light_forward(KernelGlobals kg,
                                               IntegratorState state,
                                               ccl_global float *ccl_restrict render_buffer)
{
  PROFILING_INIT(kg, PROFILING_SHADE_LIGHT_SETUP);

  const ShaderEvalResult result = integrate_light_forward(kg, state, render_buffer);
  if (result == SHADER_EVAL_CACHE_MISS) {
    integrator_path_cache_miss(state, DEVICE_KERNEL_INTEGRATOR_SHADE_LIGHT_FORWARD);
    return;
  }

  /* TODO: we could get stuck in an infinite loop if there are precision issues
   * and the same light is hit again.
   *
   * As a workaround count this as a transparent bounce. It makes some sense
   * to interpret lights as transparent surfaces (and support making them opaque),
   * but this needs to be revisited. */
  const int transparent_bounce = INTEGRATOR_STATE(state, path, transparent_bounce) + 1;
  INTEGRATOR_STATE_WRITE(state, path, transparent_bounce) = transparent_bounce;

  if (transparent_bounce >= kernel_data.integrator.transparent_max_bounce) {
    integrator_path_terminate(
        kg, state, render_buffer, DEVICE_KERNEL_INTEGRATOR_SHADE_LIGHT_FORWARD);
    return;
  }

  integrator_path_next(state,
                       DEVICE_KERNEL_INTEGRATOR_SHADE_LIGHT_FORWARD,
                       DEVICE_KERNEL_INTEGRATOR_INTERSECT_CLOSEST);

  /* TODO: in some cases we could continue directly to SHADE_BACKGROUND, but
   * probably that optimization is probably not practical if we add lights to
   * scene geometry. */
}

ccl_device ShaderEvalResult integrate_light_nee(KernelGlobals kg, IntegratorShadowState state)
{
  /* Read intersection and ray. */
  const float3 ray_P = INTEGRATOR_STATE(state, shadow_ray, P);
  const float3 ray_D = INTEGRATOR_STATE(state, shadow_ray, D);
  const float ray_time = INTEGRATOR_STATE(state, shadow_ray, time);

  Intersection isect = {};

#ifdef __SHADOW_LINKING__
  const bool is_shadow_linking = INTEGRATOR_STATE(state, shadow_path, flag) &
                                 PATH_RAY_SHADOW_FOR_LIGHT_LINKING;

  if (is_shadow_linking) {
    /* Shadow linking stores the intersection in the shadow state,
     * so it can be used directly. This can be any type of primitive. */
    integrator_state_read_shadow_light_isect(state, &isect);
  }
  else
#endif
  {
    /* NEE sampling from shade_surface only does lights and triangles. Here we
     * have to recover the triangle UV from the ray, since the shadow state
     * isect is used by shadow ray intersection and we want to save memory. */
    isect.object = INTEGRATOR_STATE(state, shadow_ray, self_light_object);
    isect.prim = INTEGRATOR_STATE(state, shadow_ray, self_light_prim);
    isect.type = kernel_data_fetch(objects, isect.object).primitive_type;
    isect.t = INTEGRATOR_STATE(state, shadow_ray, tmax);

    if (isect.type & PRIMITIVE_TRIANGLE) {
      /* Triangles. */
      const float2 uv = triangle_light_uv(kg, isect.object, isect.prim, ray_time, ray_P, ray_D);
      isect.u = uv.x;
      isect.v = uv.y;
    }
    else {
      /* No NEE sampling for curves, points, etc. */
      kernel_assert(isect.type == PRIMITIVE_LAMP);
      isect.u = 0.0f;
      isect.v = 0.0f;
    }
  }

  kernel_assert(isect.object != OBJECT_NONE);
  kernel_assert(isect.prim != PRIM_NONE);

  float3 eval = zero_spectrum();
  bool is_background = false;

  /* Setup shader data */
  ShaderDataCausticsStorage emission_sd_storage;
  ccl_private ShaderData *emission_sd = AS_SHADER_DATA(&emission_sd_storage);

  PROFILING_INIT_FOR_SHADER(kg, PROFILING_SHADE_LIGHT_SETUP);
  if (isect.type == PRIMITIVE_LAMP) {
    /* Lights. */
    const ccl_global KernelLight *klight = &kernel_data_fetch(lights, isect.prim);
    const LightType light_type = LightType(klight->type);

    if (light_type == LIGHT_BACKGROUND) {
      /* Background light. */
#ifdef __RAY_DIFFERENTIALS__
      const float ray_dD = background_light_clamp_dD(kg, INTEGRATOR_STATE(state, shadow_ray, dD));
#else
      const float ray_dD = 0.0f;
#endif
      shader_setup_from_background(kg, emission_sd, ray_P, ray_D, ray_dD, ray_time);
      is_background = true;
    }
    else {
      /* Other light types.
       * Compute Ng and UV on demand so we don't have to store it in integrator state. */
      const float3 P = (isect.t == FLT_MAX) ? -ray_D : ray_P + isect.t * ray_D;
      float3 Ng = zero_float3();
      float2 uv = zero_float2();
      light_normal_uv_from_position(kg, klight, P, ray_D, Ng, uv);

      shader_setup_from_sample(kg,
                               emission_sd,
                               P,
                               Ng,
                               -ray_D,
                               klight->shader_id,
                               isect.object,
                               isect.prim,
                               uv.x,
                               uv.y,
                               isect.t,
                               ray_time,
                               false,
                               true);
    }
  }
  else {
    Ray ray ccl_optional_struct_init;
    ray.P = ray_P;
    ray.D = ray_D;
    ray.time = ray_time;
    ray.dP = INTEGRATOR_STATE(state, shadow_ray, dP);
    ray.dD = INTEGRATOR_STATE(state, shadow_ray, dD);

    shader_setup_from_ray(kg, emission_sd, &ray, &isect);
  }

  /* Evaluate shader. */
  PROFILING_SHADER(emission_sd->object, emission_sd->shader);
  PROFILING_EVENT(PROFILING_SHADE_LIGHT_EVAL);

  /* No proper path flag, we're evaluating this for all closures. that's
   * weak but we'd have to do multiple evaluations otherwise. */
  surface_shader_eval<KERNEL_FEATURE_NODE_MASK_SURFACE_LIGHT>(
      kg, state, emission_sd, nullptr, PATH_RAY_VISIBILITY_NONE, PATH_RAY_EMISSION);

#if defined(__KERNEL_CUDA__) && !defined(__KERNEL_OPTIX__) && __CUDACC_VER_MAJOR__ == 13 && \
    __CUDACC_VER_MINOR__ <= 5
  /* Work around compiler bug causing missing reconvergence before a uniform register containing
   * the SVM stack pointer is reused. OptiX does not support __syncwarp. */
  if (__popc(threadIdx.x) <= threadIdx.x) {
    __syncwarp();
  }
#endif

  if (emission_sd->runtime_flag & SR_CACHE_MISS) {
    return SHADER_EVAL_CACHE_MISS;
  }

  /* Evaluate emission closures. */
  eval = (is_background) ? surface_shader_background(emission_sd) :
                           surface_shader_emission(emission_sd);

  /* Probabilistic light termination.
   * Light threshold is only used without light tree. */
  if (!(kernel_data.kernel_features & KERNEL_FEATURE_LIGHT_TREE)) {
    RNGState rng_state;
    shadow_path_state_rng_load(state, &rng_state);
    const float rand_terminate = path_state_rng_light_termination(kg, &rng_state);
    const float bsdf_eval_average = INTEGRATOR_STATE(state, shadow_path, bsdf_eval_average);
    if (light_sample_terminate(kg, eval, bsdf_eval_average, rand_terminate)) {
      return SHADER_EVAL_EMPTY;
    }
  }
  else if (is_zero(eval)) {
    return SHADER_EVAL_EMPTY;
  }

  /* Update throughput. */
  INTEGRATOR_STATE(state, shadow_path, throughput) *= eval;

  return SHADER_EVAL_OK;
}

/* Evaluate light shader for next event estimation, after shade_surface and shade_volume and before
 * shadow ray intersection. Only when the light has non-constant emission. */
ccl_device void integrator_shade_light_nee(KernelGlobals kg,
                                           IntegratorShadowState state,
                                           ccl_global float *ccl_restrict /*render_buffer*/)
{
  PROFILING_INIT(kg, PROFILING_SHADE_LIGHT_SETUP);

  const ShaderEvalResult result = integrate_light_nee(kg, state);

  if (result == SHADER_EVAL_CACHE_MISS) {
    integrator_shadow_path_cache_miss(state, DEVICE_KERNEL_INTEGRATOR_SHADE_LIGHT_NEE);
  }
  else if (result == SHADER_EVAL_EMPTY) {
    integrator_shadow_path_terminate(state, DEVICE_KERNEL_INTEGRATOR_SHADE_LIGHT_NEE);
  }
  else {
    integrator_shadow_path_next(state,
                                DEVICE_KERNEL_INTEGRATOR_SHADE_LIGHT_NEE,
                                DEVICE_KERNEL_INTEGRATOR_INTERSECT_SHADOW);
  }
}

CCL_NAMESPACE_END
