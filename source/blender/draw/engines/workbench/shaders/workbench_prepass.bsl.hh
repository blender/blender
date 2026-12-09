/* SPDX-FileCopyrightText: 2018-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_curves.bsl.hh"
#include "draw_gsplat_lib.bsl.hh"
#include "draw_model.bsl.hh"
#include "draw_pointcloud.bsl.hh"
#include "draw_transparency_lib.bsl.hh"
#include "draw_view.bsl.hh"
#include "gpu_shader_math_base.bsl.hh"
#include "workbench_common.bsl.hh"
#include "workbench_image.bsl.hh"
#include "workbench_matcap.bsl.hh"
#include "workbench_material.bsl.hh"
#include "workbench_world_light.bsl.hh"

#if defined(GPU_NVIDIA) && defined(GPU_OPENGL)
/* WORKAROUND: Fix legacy driver compiler issue (see #148472). */
#  define const
#endif

namespace workbench::prepass {

struct ClippingConstant {
  [[compilation_constant]] const bool use_clipping;
};

struct Clipping {
  [[resource_table]] ClippingConstant constants;

  [[uniform(DRW_CLIPPING_UBO_SLOT)]] const float4 (&drw_clipping_)[6];

  void set_clipping_distances(float3 ws_P,
                              float &dist0,
                              float &dist1,
                              float &dist2,
                              float &dist3,
                              float &dist4,
                              float &dist5) const
  {
    float4 pos_4d = float4(ws_P, 1.0f);
    dist0 = dot(drw_clipping_[0], pos_4d);
    dist1 = dot(drw_clipping_[1], pos_4d);
    dist2 = dot(drw_clipping_[2], pos_4d);
    dist3 = dot(drw_clipping_[3], pos_4d);
    dist4 = dot(drw_clipping_[4], pos_4d);
    dist5 = dot(drw_clipping_[5], pos_4d);
  }
};

/* Special function only to be used with calculate_transparent_weight(). */
float linear_zdepth(float depth, float4x4 proj_mat)
{
  if (proj_mat[3][3] == 0.0f) {
    float d = 2.0f * depth - 1.0f;
    return -proj_mat[3][2] / (d + proj_mat[2][2]);
  }
  /* Return depth from near plane. */
  float z_delta = -2.0f / proj_mat[2][2];
  return depth * z_delta;
}

/* Based on :
 * McGuire and Bavoil, Weighted Blended Order-Independent Transparency, Journal of
 * Computer Graphics Techniques (JCGT), vol. 2, no. 2, 122–141, 2013
 */
float calculate_transparent_weight(float frag_z, float4x4 proj_mat)
{
  float z = linear_zdepth(frag_z, proj_mat);
#if 0
  /* Eq 10 : Good for surfaces with varying opacity (like particles) */
  float a = min(1.0f, alpha * 10.0f) + 0.01f;
  float b = -frag_z * 0.95f + 1.0f;
  float w = a * a * a * 3e2f * b * b * b;
#else
  /* Eq 7 put more emphasis on surfaces closer to the view. */
  // float w = 10.0f / (1e-5f + pow(abs(z) / 5.0f, 2.0f) + pow(abs(z) / 200.0f, 6.0f)); /* Eq 7 */
  // float w = 10.0f / (1e-5f + pow(abs(z) / 10.0f, 3.0f) + pow(abs(z) / 200.0f, 6.0f)); /* Eq 8 */
  // float w = 10.0f / (1e-5f + pow(abs(z) / 200.0f, 4.0f)); /* Eq 9 */
  /* Same as eq 7, but optimized. */
  float a = abs(z) / 5.0f;
  float b = abs(z) / 200.0f;
  b *= b;
  float w = 10.0f / ((1e-5f + a * a) + b * (b * b)); /* Eq 7 */
#endif
  return clamp(w, 1e-2f, 3e2f);
}

/* From http://libnoise.sourceforge.net/noisegen/index.html */
float integer_noise(int n)
{
  /* Integer bit-shifts cause precision issues due to overflow
   * in a number of workbench tests. Use uint instead. */
  uint nn = (uint(n) >> 13u) ^ uint(n);
  nn = (nn * (nn * nn * 60493u + 19990303u) + 1376312589u) & 0x7fffffffu;
  return (float(nn) / 1073741824.0f);
}

float3 hair_random_normal(float3 tangent, float3 binor, float3 nor, float rand)
{
  /* To "simulate" anisotropic shading, randomize hair normal per strand. */
  nor = normalize(mix(nor, -tangent, rand * 0.1f));
  float cos_theta = (rand * 2.0f - 1.0f) * 0.2f;
  float sin_theta = sin_from_cos(cos_theta);
  nor = nor * sin_theta + binor * cos_theta;
  return nor;
}

void hair_random_material(float rand, float3 &color, float &roughness)
{
  /* Center noise around 0. */
  rand -= 0.5f;
  rand *= 0.1f;
  /* Add some variation to the hairs to avoid uniform look. */
  roughness = saturate(roughness + rand);
  /* Modulate by color intensity to reduce very high contrast when color is dark. */
  color = saturate(color + rand * (color + 0.05f));
}

struct VertOutCommon {
  [[smooth]] float3 normal;
  [[smooth]] float3 color;
  [[smooth]] float2 uv;
  [[smooth]] float alpha;
  [[flat]] uint object_id;
  [[flat]] float roughness;
  [[flat]] float metallic;
};

struct VertOutGsplat {
  [[smooth]] float3 P;
};

struct MeshIn {
  [[attribute(0)]] float3 pos;
  [[attribute(1)]] float3 nor;
  [[attribute(2)]] float4 ac;
  [[attribute(3)]] float2 au;
};

[[vertex]] void vert_mesh([[resource_table]] color::Materials &materials,
                          [[resource_table]] draw::View &views,
                          [[resource_table]] draw::Model &models,
                          [[resource_table]] draw::ResourceCustomID &resources,
                          [[resource_table]] const Clipping &clip,
                          [[clip_distance]] [[condition(use_clipping)]] float (&clip_distances)[6],
                          [[instance_index]] const int inst_id,
                          [[in]] const MeshIn &v_in,
                          [[out]] VertOutCommon &v_out,
                          [[position]] float4 &out_position)
{
  int custom_id = int(resources.get_custom_id(inst_id));

  draw::ID id = resources.get(inst_id);
  ViewMatrices view = views.get(id.view_id<1>());
  ObjectMatrices obj = models.get(id.resource_id<1>());

  float3 world_pos = obj.point_object_to_world(v_in.pos);
  out_position = view.point_world_to_homogenous(world_pos);

  if (clip.constants.use_clipping) [[static_branch]] {
    clip.set_clipping_distances(world_pos,
                                clip_distances[0],
                                clip_distances[1],
                                clip_distances[2],
                                clip_distances[3],
                                clip_distances[4],
                                clip_distances[5]);
  }

  v_out.uv = v_in.au;

  v_out.normal = normalize(obj.normal_object_to_view(view, v_in.nor));

  v_out.object_id = uint(id.resource_id<1>() & 0xFFFFu);

  materials.material_data_get(
      custom_id, v_in.ac.rgb, v_out.color, v_out.alpha, v_out.roughness, v_out.metallic);
}

struct Curves {
  [[sampler(WB_CURVES_COLOR_SLOT), frequency(BATCH)]] samplerBuffer ac;
  [[sampler(WB_CURVES_UV_SLOT), frequency(BATCH)]] samplerBuffer au;
  [[push_constant]] const int emitter_object_id;
};

[[vertex]] void vert_curves(
    [[resource_table]] Curves &srt,
    [[resource_table]] color::Materials &materials,
    [[resource_table]] draw::View &views,
    [[resource_table]] draw::Model &models,
    [[resource_table]] draw::ResourceCustomID &resources,
    [[resource_table]] draw::Curves &curves,
    [[instance_index]] const int inst_id,
    [[resource_table]] const Clipping &clip,
    [[clip_distance]] [[condition(use_clipping)]] float (&clip_distances)[6],
    [[vertex_id]] const int vert_id,
    [[out]] VertOutCommon &v_out,
    [[position]] float4 &out_position)
{
  int custom_id = int(resources.get_custom_id(inst_id));

  draw::ID id = resources.get(inst_id);
  ViewMatrices view = views.get(id.view_id<1>());
  ObjectMatrices obj = models.get(id.resource_id<1>());

  const draw::curves::Point ls_pt = curves.point_get(uint(vert_id));
  const draw::curves::Point ws_pt = curves.object_to_world(ls_pt, obj.model);
  const draw::curves::ShapePoint pt = curves.shape_point_get(ws_pt,
                                                             view.world_incident_vector(ws_pt.P));
  float3 world_pos = pt.P;

  out_position = view.point_world_to_homogenous(world_pos);

  float hair_rand = workbench::prepass::integer_noise(ws_pt.curve_id);

  float3 nor = pt.N;
  if (curves.drw_curves.half_cylinder_face_count == 1) {
    /* Very cheap smooth normal using attribute interpolator.
     * Using the correct normals over the cylinder (-1..1) leads to unwanted result as the
     * interpolation is not spherical but linear. So we use a smaller range (-SQRT2..SQRT2) in
     * which the linear interpolation is close enough to the desired result. */
    nor = pt.N + pt.curve_N;
  }
  else if (curves.drw_curves.half_cylinder_face_count == 0) {
    nor = hair_random_normal(pt.curve_T, pt.curve_B, pt.curve_N, hair_rand);
  }

  if (clip.constants.use_clipping) [[static_branch]] {
    clip.set_clipping_distances(world_pos,
                                clip_distances[0],
                                clip_distances[1],
                                clip_distances[2],
                                clip_distances[3],
                                clip_distances[4],
                                clip_distances[5]);
  }

  v_out.uv = draw::curves::get_customdata_vec2(ws_pt.curve_id, srt.au);

  v_out.normal = normalize(view.normal_world_to_view(nor));

  float3 vert_col = draw::curves::get_customdata_vec3(ws_pt.curve_id, srt.ac);
  materials.material_data_get(
      custom_id, vert_col, v_out.color, v_out.alpha, v_out.roughness, v_out.metallic);

  /* Hairs have lots of layer and can rapidly become the most prominent surface.
   * So we lower their alpha artificially. */
  v_out.alpha *= 0.3f;

  hair_random_material(hair_rand, v_out.color, v_out.roughness);

  v_out.object_id = uint(id.resource_id<1>() & 0xFFFFu);
  if (srt.emitter_object_id != 0) {
    v_out.object_id = uint(srt.emitter_object_id & 0xFFFFu);
  }
}

[[vertex]] void vert_pointcloud(
    [[resource_table]] color::Materials &materials,
    [[resource_table]] draw::View &views,
    [[resource_table]] draw::Infos &infos,
    [[resource_table]] draw::Model &models,
    [[resource_table]] draw::PointCloud &pt_cloud,
    [[resource_table]] draw::ResourceCustomID &resources,
    [[resource_table]] const Clipping &clip,
    [[clip_distance]] [[condition(use_clipping)]] float (&clip_distances)[6],
    [[instance_index]] const int inst_id,
    [[vertex_id]] const int vert_id,
    [[out]] VertOutCommon &v_out,
    [[position]] float4 &out_position)
{
  int custom_id = int(resources.get_custom_id(inst_id));

  draw::ID id = resources.get(inst_id);
  uint res_id = id.resource_id<1>();

  ViewMatrices view = views.get(id.view_id<1>());
  ObjectMatrices obj = models.get(res_id);
  const ObjectInfos ob_infos = infos.get(res_id);
  const eObjectInfoFlag ob_flag = ob_infos.flag;

  const draw::pointcloud::Point ls_pt = pt_cloud.point_get(uint(vert_id));
  const draw::pointcloud::Point ws_pt = draw::pointcloud::object_to_world(ls_pt, obj.model);
  const draw::pointcloud::ShapePoint pt = draw::pointcloud::shape_point_get(
      ws_pt, view.world_incident_vector(ws_pt.P), view.up(), ob_flag);

  v_out.normal = normalize(view.normal_world_to_view(pt.N));

  out_position = view.point_world_to_homogenous(pt.P);

  if (clip.constants.use_clipping) [[static_branch]] {
    clip.set_clipping_distances(pt.P,
                                clip_distances[0],
                                clip_distances[1],
                                clip_distances[2],
                                clip_distances[3],
                                clip_distances[4],
                                clip_distances[5]);
  }

  v_out.uv = float2(0.0f);

  materials.material_data_get(
      custom_id, float3(1.0f), v_out.color, v_out.alpha, v_out.roughness, v_out.metallic);

  v_out.object_id = uint(id.resource_id<1>() & 0xFFFFu);
}

[[vertex]] void vert_gsplat(
    [[resource_table]] const color::Materials &materials,
    [[resource_table]] const draw::gsplat::ShapeResource &shape,
    [[resource_table]] const draw::View &views,
    [[resource_table]] const draw::Model &models,
    [[resource_table]] const draw::ResourceCustomID &resources,
    [[resource_table]] const Clipping &clip,
    [[clip_distance]] [[condition(use_clipping)]] float (&clip_distances)[6],
    [[instance_index]] const int inst_id,
    [[vertex_id]] const int vert_id,
    [[out]] VertOutCommon &v_out,
    [[out]] VertOutGsplat &v_out_gsplat,
    [[position]] float4 &out_position)
{
  int custom_id = int(resources.get_custom_id(inst_id));

  draw::ID id = resources.get(inst_id);
  uint res_id = id.resource_id<1>();

  ViewMatrices view = views.get(id.view_id<1>());
  ObjectMatrices obj = models.get(res_id);

  const draw::gsplat::SplatShape gs = shape.get_splat(uint(vert_id), obj, view);
  if (gs.is_culled()) {
    out_position = float4(NAN_FLT);
    return;
  }

  v_out_gsplat.P = gs.wP;
  v_out.normal = normalize(view.normal_world_to_view(gs.wN));
  v_out.uv = gs.shape_offset;
  /* Encode a modulo of the splat id with the object id. */
  v_out.object_id = uint(id.resource_id<1>() & 0xFFFFu) | (gs.id << 16u);

  out_position = gs.hP;

  if (clip.constants.use_clipping) [[static_branch]] {
    clip.set_clipping_distances(gs.wP,
                                clip_distances[0],
                                clip_distances[1],
                                clip_distances[2],
                                clip_distances[3],
                                clip_distances[4],
                                clip_distances[5]);
  }

  materials.material_data_get(
      custom_id, float3(1.0f), v_out.color, v_out.alpha, v_out.roughness, v_out.metallic);

  /* GSplats apply color/alpha on top of the existing workbench material. */
  v_out.color *= shape.get_radiance(gs.id);
  v_out.alpha *= shape.get_opacity(gs.id);
}

struct Resources {
  [[compilation_constant]] const int lighting_mode;
  [[compilation_constant]] const bool use_texture;
  [[compilation_constant]] const bool use_gsplat;

  [[push_constant]] const bool force_shadowing;

  [[resource_table, condition(use_texture)]] color::Texture texture;

  [[sampler(WB_MATCAP_SLOT), condition(lighting_mode == WORKBENCH_LIGHTING_MATCAP)]]
  sampler2DArray matcap_tx;
};

struct OpaqueOut {
  [[frag_color(0)]] float4 material;
  [[frag_color(1)]] float2 normal;
  [[frag_color(2)]] uint object_id;
};

[[fragment]] void frag_opaque([[resource_table]] Resources &srt,
                              [[resource_table]] World &world,
                              [[in]] const VertOutCommon &v_out,
                              [[in, condition(use_gsplat)]] const VertOutGsplat &v_out_gs,
                              [[frag_coord]] const float4 frag_co,
                              [[front_facing]] const bool facing,
                              [[out]] OpaqueOut &frag_out)
{
  /* Add 1 to object_id to distinguiush from background. */
  frag_out.object_id = (v_out.object_id & 0xFFFFu) + 1;

  frag_out.normal = normal_encode(facing, v_out.normal);

  frag_out.material = float4(v_out.color, float_pair_encode(v_out.roughness, v_out.metallic));

  if (srt.use_texture) [[static_branch]] {
    frag_out.material.rgb = color::image_color(srt.texture, v_out.uv);
  }

  if (srt.lighting_mode == WORKBENCH_LIGHTING_MATCAP) [[static_branch]] {
    /* For matcaps, save front facing in alpha channel. */
    frag_out.material.a = float(facing);
  }

  if (srt.use_gsplat) [[static_branch]] {
    /* Hashed alpha test. Splats do a dithered discard instead of proper transparency. */
    const float alpha = draw::gsplat::evaluate_gaussian(v_out.uv, v_out.alpha);
    /* Hash the splat id into [0..1], as whole number offsets have no effect. */
    const float alpha_hash_offset = random::pcg(float(v_out.object_id >> 16u));
    const float alpha_threshold = draw::transparency::hashed_alpha_threshold(
        world.world_data.alpha_hash_scale, alpha_hash_offset, v_out_gs.P);
    if (alpha_threshold > alpha) {
      gpu_discard_fragment();
    }
  }
}

struct TransparentOut {
  [[frag_color(0)]] float4 transparent_accum;
  [[frag_color(1)]] float4 revealage_accum;
  [[frag_color(2)]] uint object_id;
};

[[fragment]] void frag_transparent([[resource_table]] Resources &srt,
                                   [[resource_table]] World &world,
                                   [[resource_table]] draw::View &views,
                                   [[frag_coord]] const float4 frag_co,
                                   [[in]] const VertOutCommon &v_out,
                                   [[out]] TransparentOut &frag_out)
{
  const ViewMatrices view = views.get(0);
  /* Normal and Incident vector are in view-space. Lighting is evaluated in view-space. */
  float2 uv_viewport = frag_co.xy * world.world_data.viewport_size_inv;
  float3 vP = view.point_screen_to_view(float3(uv_viewport, 0.5f));
  float3 I = view.view_incident_vector(vP);
  float3 N = normalize(v_out.normal);

  float3 color = v_out.color;

  if (srt.use_texture) [[static_branch]] {
    color = color::image_color(srt.texture, v_out.uv);
  }

  float3 shaded_color = float3(0.0f, 1.0f, 1.0f);
  if (srt.lighting_mode == WORKBENCH_LIGHTING_MATCAP) [[static_branch]] {
    shaded_color = get_matcap_lighting(world, srt.matcap_tx, color, N, I);
  }
  else if (srt.lighting_mode == WORKBENCH_LIGHTING_STUDIO) [[static_branch]] {
    shaded_color = get_world_lighting(world, color, v_out.roughness, v_out.metallic, N, I);
  }
  else if (srt.lighting_mode == WORKBENCH_LIGHTING_FLAT) [[static_branch]] {
    shaded_color = color;
  }

  shaded_color *= get_shadow(world, N, srt.force_shadowing);

  float alpha;
  if (srt.use_gsplat) [[static_branch]] {
    alpha = draw::gsplat::evaluate_gaussian(v_out.uv, v_out.alpha);
    if (world.world_data.xray_mode) {
      alpha *= world.world_data.xray_alpha;
    }
  }
  else {
    /* Listing 4. */
    alpha = v_out.alpha * world.world_data.xray_alpha;
  }
  float weight = calculate_transparent_weight(frag_co.z, view.winmat) * alpha;

  frag_out.transparent_accum = float4(shaded_color * weight, alpha);
  frag_out.revealage_accum = float4(weight);

  frag_out.object_id = uint(v_out.object_id);
}

/* clang-format off */
PipelineGraphic mesh_opaque_studio_material_clip(            vert_mesh,       frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic mesh_opaque_studio_material_no_clip(         vert_mesh,       frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic mesh_opaque_studio_texture_clip(             vert_mesh,       frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic mesh_opaque_studio_texture_no_clip(          vert_mesh,       frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic mesh_opaque_matcap_material_clip(            vert_mesh,       frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic mesh_opaque_matcap_material_no_clip(         vert_mesh,       frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic mesh_opaque_matcap_texture_clip(             vert_mesh,       frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic mesh_opaque_matcap_texture_no_clip(          vert_mesh,       frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic mesh_opaque_flat_material_clip(              vert_mesh,       frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic mesh_opaque_flat_material_no_clip(           vert_mesh,       frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic mesh_opaque_flat_texture_clip(               vert_mesh,       frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic mesh_opaque_flat_texture_no_clip(            vert_mesh,       frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic curves_opaque_studio_material_clip(          vert_curves,     frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic curves_opaque_studio_material_no_clip(       vert_curves,     frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic curves_opaque_studio_texture_clip(           vert_curves,     frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic curves_opaque_studio_texture_no_clip(        vert_curves,     frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic curves_opaque_matcap_material_clip(          vert_curves,     frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic curves_opaque_matcap_material_no_clip(       vert_curves,     frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic curves_opaque_matcap_texture_clip(           vert_curves,     frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic curves_opaque_matcap_texture_no_clip(        vert_curves,     frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic curves_opaque_flat_material_clip(            vert_curves,     frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic curves_opaque_flat_material_no_clip(         vert_curves,     frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic curves_opaque_flat_texture_clip(             vert_curves,     frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic curves_opaque_flat_texture_no_clip(          vert_curves,     frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic ptcloud_opaque_studio_material_clip(         vert_pointcloud, frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic ptcloud_opaque_studio_material_no_clip(      vert_pointcloud, frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic ptcloud_opaque_studio_texture_clip(          vert_pointcloud, frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic ptcloud_opaque_studio_texture_no_clip(       vert_pointcloud, frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic ptcloud_opaque_matcap_material_clip(         vert_pointcloud, frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic ptcloud_opaque_matcap_material_no_clip(      vert_pointcloud, frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic ptcloud_opaque_matcap_texture_clip(          vert_pointcloud, frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic ptcloud_opaque_matcap_texture_no_clip(       vert_pointcloud, frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic ptcloud_opaque_flat_material_clip(           vert_pointcloud, frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic ptcloud_opaque_flat_material_no_clip(        vert_pointcloud, frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic ptcloud_opaque_flat_texture_clip(            vert_pointcloud, frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic ptcloud_opaque_flat_texture_no_clip(         vert_pointcloud, frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic gsplat_opaque_studio_material_clip(          vert_gsplat,     frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = true},  ClippingConstant{.use_clipping = true });
PipelineGraphic gsplat_opaque_studio_material_no_clip(       vert_gsplat,     frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = true},  ClippingConstant{.use_clipping = false});
PipelineGraphic gsplat_opaque_studio_texture_clip(           vert_gsplat,     frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = true},  ClippingConstant{.use_clipping = true });
PipelineGraphic gsplat_opaque_studio_texture_no_clip(        vert_gsplat,     frag_opaque,      Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = true},  ClippingConstant{.use_clipping = false});
PipelineGraphic gsplat_opaque_matcap_material_clip(          vert_gsplat,     frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = true},  ClippingConstant{.use_clipping = true });
PipelineGraphic gsplat_opaque_matcap_material_no_clip(       vert_gsplat,     frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = true},  ClippingConstant{.use_clipping = false});
PipelineGraphic gsplat_opaque_matcap_texture_clip(           vert_gsplat,     frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = true},  ClippingConstant{.use_clipping = true });
PipelineGraphic gsplat_opaque_matcap_texture_no_clip(        vert_gsplat,     frag_opaque,      Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = true},  ClippingConstant{.use_clipping = false});
PipelineGraphic gsplat_opaque_flat_material_clip(            vert_gsplat,     frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = true},  ClippingConstant{.use_clipping = true });
PipelineGraphic gsplat_opaque_flat_material_no_clip(         vert_gsplat,     frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = true},  ClippingConstant{.use_clipping = false});
PipelineGraphic gsplat_opaque_flat_texture_clip(             vert_gsplat,     frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = true},  ClippingConstant{.use_clipping = true });
PipelineGraphic gsplat_opaque_flat_texture_no_clip(          vert_gsplat,     frag_opaque,      Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = true},  ClippingConstant{.use_clipping = false});
PipelineGraphic mesh_transparent_studio_material_clip(       vert_mesh,       frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic mesh_transparent_studio_material_no_clip(    vert_mesh,       frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic mesh_transparent_studio_texture_clip(        vert_mesh,       frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic mesh_transparent_studio_texture_no_clip(     vert_mesh,       frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic mesh_transparent_matcap_material_clip(       vert_mesh,       frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic mesh_transparent_matcap_material_no_clip(    vert_mesh,       frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic mesh_transparent_matcap_texture_clip(        vert_mesh,       frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic mesh_transparent_matcap_texture_no_clip(     vert_mesh,       frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic mesh_transparent_flat_material_clip(         vert_mesh,       frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic mesh_transparent_flat_material_no_clip(      vert_mesh,       frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic mesh_transparent_flat_texture_clip(          vert_mesh,       frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic mesh_transparent_flat_texture_no_clip(       vert_mesh,       frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic curves_transparent_studio_material_clip(     vert_curves,     frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic curves_transparent_studio_material_no_clip(  vert_curves,     frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic curves_transparent_studio_texture_clip(      vert_curves,     frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic curves_transparent_studio_texture_no_clip(   vert_curves,     frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic curves_transparent_matcap_material_clip(     vert_curves,     frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic curves_transparent_matcap_material_no_clip(  vert_curves,     frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic curves_transparent_matcap_texture_clip(      vert_curves,     frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic curves_transparent_matcap_texture_no_clip(   vert_curves,     frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic curves_transparent_flat_material_clip(       vert_curves,     frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic curves_transparent_flat_material_no_clip(    vert_curves,     frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic curves_transparent_flat_texture_clip(        vert_curves,     frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic curves_transparent_flat_texture_no_clip(     vert_curves,     frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic ptcloud_transparent_studio_material_clip(    vert_pointcloud, frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic ptcloud_transparent_studio_material_no_clip( vert_pointcloud, frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic ptcloud_transparent_studio_texture_clip(     vert_pointcloud, frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic ptcloud_transparent_studio_texture_no_clip(  vert_pointcloud, frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic ptcloud_transparent_matcap_material_clip(    vert_pointcloud, frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic ptcloud_transparent_matcap_material_no_clip( vert_pointcloud, frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic ptcloud_transparent_matcap_texture_clip(     vert_pointcloud, frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic ptcloud_transparent_matcap_texture_no_clip(  vert_pointcloud, frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic ptcloud_transparent_flat_material_clip(      vert_pointcloud, frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic ptcloud_transparent_flat_material_no_clip(   vert_pointcloud, frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic ptcloud_transparent_flat_texture_clip(       vert_pointcloud, frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = true });
PipelineGraphic ptcloud_transparent_flat_texture_no_clip(    vert_pointcloud, frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = false}, ClippingConstant{.use_clipping = false});
PipelineGraphic gsplat_transparent_studio_material_clip(     vert_gsplat,     frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = true},  ClippingConstant{.use_clipping = true });
PipelineGraphic gsplat_transparent_studio_material_no_clip(  vert_gsplat,     frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = false, .use_gsplat = true},  ClippingConstant{.use_clipping = false});
PipelineGraphic gsplat_transparent_studio_texture_clip(      vert_gsplat,     frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = true},  ClippingConstant{.use_clipping = true });
PipelineGraphic gsplat_transparent_studio_texture_no_clip(   vert_gsplat,     frag_transparent, Resources{.lighting_mode = 0 /* WORKBENCH_LIGHTING_STUDIO */, .use_texture = true,  .use_gsplat = true},  ClippingConstant{.use_clipping = false});
PipelineGraphic gsplat_transparent_matcap_material_clip(     vert_gsplat,     frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = true},  ClippingConstant{.use_clipping = true });
PipelineGraphic gsplat_transparent_matcap_material_no_clip(  vert_gsplat,     frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = false, .use_gsplat = true},  ClippingConstant{.use_clipping = false});
PipelineGraphic gsplat_transparent_matcap_texture_clip(      vert_gsplat,     frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = true},  ClippingConstant{.use_clipping = true });
PipelineGraphic gsplat_transparent_matcap_texture_no_clip(   vert_gsplat,     frag_transparent, Resources{.lighting_mode = 1 /* WORKBENCH_LIGHTING_MATCAP */, .use_texture = true,  .use_gsplat = true},  ClippingConstant{.use_clipping = false});
PipelineGraphic gsplat_transparent_flat_material_clip(       vert_gsplat,     frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = true},  ClippingConstant{.use_clipping = true });
PipelineGraphic gsplat_transparent_flat_material_no_clip(    vert_gsplat,     frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = false, .use_gsplat = true},  ClippingConstant{.use_clipping = false});
PipelineGraphic gsplat_transparent_flat_texture_clip(        vert_gsplat,     frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = true},  ClippingConstant{.use_clipping = true });
PipelineGraphic gsplat_transparent_flat_texture_no_clip(     vert_gsplat,     frag_transparent, Resources{.lighting_mode = 2 /* WORKBENCH_LIGHTING_FLAT */,   .use_texture = true,  .use_gsplat = true},  ClippingConstant{.use_clipping = false});
/* clang-format on */

}  // namespace workbench::prepass

#if defined(GPU_NVIDIA) && defined(GPU_OPENGL)
/* WORKAROUND: Fix legacy driver compiler issue (see #148472). */
#  undef const
#endif
