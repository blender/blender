/* SPDX-FileCopyrightText: 2017-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/**
 * Depth shader that can stochastically discard transparent pixel.
 */
#pragma once

#include "draw_transparency_lib.bsl.hh"
#include "eevee_nodetree_frag_lib.bsl.hh"
#include "eevee_sampling_lib.bsl.hh"
#include "eevee_surf_common.bsl.hh"
#include "eevee_utility_tx.bsl.hh"
#include "eevee_velocity.bsl.hh"

float4 closure_to_rgba_depth(KernelGlobals &kg, ShadingData &sd, Closure /*cl*/)
{
  float4 out_color;
  out_color.rgb = sd.emission;
  out_color.a = saturate(1.0f - average(sd.transmittance));

  /* Reset for the next closure tree. */
  closure_weights_reset(kg, sd, 0.0f);

  return out_color;
}

namespace eevee {

/* WORKAROUND(fclem): This is not supposed to be needed.
 * But Metal still writes to the velocity buffer if the frag output is defined. And conditions are
 * not yet supported on in/out. */
template<bool with_velocity> struct SurfaceDepthFragOut {};

template<> struct SurfaceDepthFragOut<false> {
  [[frag_color(PREPASS_FRAG_OUT_NORMAL)]] float4 normal;
  [[frag_color(PREPASS_FRAG_OUT_OB_ID)]] uint object_id;
};

template<> struct SurfaceDepthFragOut<true> {
  [[frag_color(PREPASS_FRAG_OUT_NORMAL)]] float4 normal;
  [[frag_color(PREPASS_FRAG_OUT_OB_ID)]] uint object_id;
  [[frag_color(PREPASS_FRAG_OUT_VELOCITY)]] float4 velocity;
};

template<bool with_velocity>
[[fragment]]
void surf_depth([[resource_table]] KernelGlobals &kg,
                [[resource_table]] PipelineConstants &pipe,
                [[resource_table]] const Uniform &uni,
                [[resource_table]] const Sampling &sampling,
                [[resource_table]] const UtilityTexture & /*util_tx*/,
                [[resource_table]] const draw::View &views,
                [[resource_table]] [[condition(use_velocity)]] const GeometryVelocity &geo_vel,
                [[frag_coord]] const float4 frag_co,
                [[in]] const VertOutCommon &interp,
                [[in]] [[condition(is_curves)]] const VertOutCurves &curves_interp,
                [[in]] [[condition(is_pointcloud)]] const VertOutPointcloud &ptcloud_interp,
                [[in]] [[condition(is_gsplat)]] const VertOutGSplat &gsplat_interp,
                [[in]] [[condition(use_velocity)]] const VertOutVelocity &motion,
                [[in]] [[condition(use_clip_plane)]] const VertOutClipPlane &clip_interp,
                [[out]] SurfaceDepthFragOut<with_velocity> &frag_out,
                [[bary_coord]] [[condition(use_barycentric)]] const float3 bary_co,
                [[front_facing]] const bool front_face)
{
  if (pipe.use_transparency) [[static_branch]] {
    const ViewMatrices view = views.get(0);

    float3 barycentric_co = float3(0.0f);
    if (pipe.use_barycentric) [[static_branch]] {
      barycentric_co = bary_co;
    }

    ShadingData sd = init_globals(pipe, uni, interp, view, front_face, frag_co);
    if (pipe.is_mesh) [[static_branch]] {
      init_globals_mesh(interp, sd, barycentric_co);
    }
    else if (pipe.is_curves) [[static_branch]] {
      init_globals_curves(interp, curves_interp, sd, view);
    }
    else if (pipe.is_pointcloud) [[static_branch]] {
      init_globals_pointcloud(ptcloud_interp, sd);
    }

    nodetree_surface(kg, sd, 0.0f);

    if (pipe.is_gsplat) [[static_branch]] {
      sd.transmittance = gsplat_amend_transmittance(gsplat_interp, sd.transmittance);
    }

    /* Hashed alpha test. Transparency is 1 - alpha, so `(1 - alpha) > alpha_threshold`. */
    const float alpha_hash_offset = sampling.rng_1D_get(SAMPLING_TRANSPARENCY);
    const float alpha_threshold = draw::transparency::hashed_alpha_threshold(
        uni.pipeline_buf.alpha_hash_scale, alpha_hash_offset, sd.P);
    const float transparency = average(sd.transmittance);
    if (transparency > alpha_threshold) {
      gpu_discard_fragment();
      return;
    }
  }

  if (pipe.use_clip_plane) [[static_branch]] {
    /* Do not use hardware clip planes as they modify the rasterization (some GPUs add vertices).
     * This would in turn create a discrepancy between the pre-pass depth and the G-buffer depth
     * which exhibits missing pixels data. */
    if (clip_interp.clip_distance > 0.0f) {
      gpu_discard_fragment();
      return;
    }
  }

  if constexpr (with_velocity) {
    if (pipe.use_velocity) [[static_branch]] {
      float3 P_prv = interp.P + motion.prev;
      float3 P_nxt = interp.P + motion.next;
      const ViewMatrices view = views.get(0);
      frag_out.velocity = velocity::pack(
          geo_vel.camera.surface_velocity_local(view, P_prv, interp.P, P_nxt));
    }
  }

  /* Always written, but may be optimized out by frame-buffer/subpass setup. */
  frag_out.normal.rgb = normalize(interp.N) * 0.5f + 0.5f;
  frag_out.object_id = interp.resource_id_raw & uint(0xFFFF);
}

template void surf_depth<true>(KernelGlobals &,
                               PipelineConstants &,
                               const Uniform &,
                               const Sampling &,
                               const UtilityTexture &,
                               const draw::View &,
                               const GeometryVelocity &,
                               const float4,
                               const VertOutCommon &,
                               const VertOutCurves &,
                               const VertOutPointcloud &,
                               const VertOutGSplat &,
                               const VertOutVelocity &,
                               const VertOutClipPlane &,
                               SurfaceDepthFragOut<true> &,
                               const float3,
                               const bool);
template void surf_depth<false>(KernelGlobals &,
                                PipelineConstants &,
                                const Uniform &,
                                const Sampling &,
                                const UtilityTexture &,
                                const draw::View &,
                                const GeometryVelocity &,
                                const float4,
                                const VertOutCommon &,
                                const VertOutCurves &,
                                const VertOutPointcloud &,
                                const VertOutGSplat &,
                                const VertOutVelocity &,
                                const VertOutClipPlane &,
                                SurfaceDepthFragOut<false> &,
                                const float3,
                                const bool);

}  // namespace eevee
