/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup overlay
 *
 * Flat colored display of geometry passed to the viewer node in overlay bundles.
 */

#pragma once

#include "draw_model.bsl.hh"
#include "draw_pointcloud.bsl.hh"
#include "draw_view.bsl.hh"
#include "gpu_shader_attribute_load.bsl.hh"
#include "gpu_shader_index_load.bsl.hh"
#include "gpu_shader_utildefines.bsl.hh"
#include "overlay_common.bsl.hh"

namespace overlay::viewer_flat_geometry {

/* -------------------------------------------------------------------- */
/** \name Edges
 *
 * Expand each line into a screen space quad with a configurable width. The vertex data is read
 * from storage buffers, and every invocation computes a single corner of the quad.
 * \{ */

namespace edge {

struct Resources {
  [[resource_table]] IndexLoad indices;

  [[storage(0, read), frequency(GEOMETRY)]] const float (&pos)[];
  [[storage(1, read), frequency(GEOMETRY)]] const float (&attribute_value)[];

  [[push_constant]] const int2 gpu_attr_0;
  [[push_constant]] const int2 gpu_attr_1;
  /* Full width of the edges in pixels. */
  [[push_constant]] const float edge_width;
};

struct Vert {
  float4 hs_P;
  float3 world_pos;
  float4 color;
};

Vert load_vertex([[resource_table]] const Resources &srt,
                 const UniformData &theme,
                 ObjectMatrices model,
                 ViewMatrices view,
                 uint in_vertex_id)
{
  uint v_i = srt.indices.load(in_vertex_id);
  uint color_i = gpu_attr_load_index(v_i, srt.gpu_attr_1);

  float3 object_pos = gpu_attr_load_float3(srt.pos, srt.gpu_attr_0, v_i);

  Vert vert;
  vert.world_pos = model.point_object_to_world(object_pos);
  /* Move the line towards the camera by its width, to avoid intersecting with surfaces and other
   * overlays that it lies on. */
  float pixel_size = mul_project_m4_v3_zfac(view, theme.pixel_fac, vert.world_pos);
  float3 to_camera = view.world_incident_vector(vert.world_pos);
  vert.world_pos += to_camera * (srt.edge_width * pixel_size);
  vert.hs_P = view.point_world_to_homogenous(vert.world_pos);
  vert.color = float4(srt.attribute_value[color_i + 0u],
                      srt.attribute_value[color_i + 1u],
                      srt.attribute_value[color_i + 2u],
                      srt.attribute_value[color_i + 3u]);
  return vert;
}

/** Move a vertex behind the near plane onto it, along the line towards the other vertex. */
Vert clip_to_near_plane(Vert vert, Vert other)
{
  float dist = vert.hs_P.z + vert.hs_P.w;
  if (dist >= 0.0f) {
    return vert;
  }
  float t = dist / (dist - (other.hs_P.z + other.hs_P.w));
  vert.hs_P = mix(vert.hs_P, other.hs_P, t);
  vert.world_pos = mix(vert.world_pos, other.world_pos, t);
  vert.color = mix(vert.color, other.color, t);
  return vert;
}

struct VertOut {
  [[smooth]] float4 final_color;
  [[no_perspective]] float edge_coord;
};

[[vertex]]
void vert([[resource_table]] const Resources &srt,
          [[resource_table]] const Uniform &uni,
          [[resource_table]] const Clipping &clip,
          [[resource_table]] const draw::Model &models,
          [[resource_table]] const draw::View &views,
          [[resource_table]] const draw::Resource &resources,
          [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
          [[instance_index]] const int inst_index,
          [[vertex_id]] const int vert_id,
          [[out]] VertOut &v_out,
          [[position]] float4 &out_pos)
{
  const UniformData &theme = uni.uniform_buf;
  uint id = resources.get(inst_index).resource_id<1>();
  ObjectMatrices model = models.get(id);
  ViewMatrices view = views.get(0);

  /* Each line is drawn as two triangles, with the quad corners in triangle strip order:
   * (0, 1, 2) and (3, 2, 1). Corners 0 and 1 are at the line start, 2 and 3 at the end. */
  uint line_id = uint(vert_id) / 6u;
  uint triangle_vert = uint(vert_id) % 3u;
  bool is_second_triangle = ((uint(vert_id) / 3u) % 2u) == 1u;
  uint corner = is_second_triangle ? 3u - triangle_vert : triangle_vert;
  bool is_end = corner >= 2u;
  float side = ((corner & 1u) == 0u) ? 1.0f : -1.0f;

  Vert v0 = load_vertex(srt, theme, model, view, line_id * 2u + 0u);
  Vert v1 = load_vertex(srt, theme, model, view, line_id * 2u + 1u);
  if (v0.hs_P.z + v0.hs_P.w < 0.0f && v1.hs_P.z + v1.hs_P.w < 0.0f) {
    /* The line is completely behind the near plane. */
    out_pos = float4(NAN_FLT);
    return;
  }
  Vert clipped_v0 = clip_to_near_plane(v0, v1);
  Vert clipped_v1 = clip_to_near_plane(v1, v0);

  /* Line direction in pixels. */
  float2 line_vec = (clipped_v1.hs_P.xy / clipped_v1.hs_P.w -
                     clipped_v0.hs_P.xy / clipped_v0.hs_P.w) *
                    theme.size_viewport;
  float line_len = length(line_vec);
  float2 line_dir = (line_len > 1e-6f) ? line_vec / line_len : float2(1.0f, 0.0f);
  float2 line_perp = float2(-line_dir.y, line_dir.x);

  float half_size = srt.edge_width * 0.5f;
  /* Add 1px for anti-aliasing. */
  float half_size_aa = half_size + 1.0f;

  /* Offset in pixels. The ends are extended by half the width (square caps) to fill gaps between
   * connected edges. */
  float2 offset = line_perp * side * half_size_aa + line_dir * (is_end ? half_size : -half_size);

  Vert vert = is_end ? clipped_v1 : clipped_v0;
  out_pos = vert.hs_P;
  /* Convert from pixels to NDC, where the range is [-1..1]. */
  out_pos.xy += offset * 2.0f * theme.size_viewport_inv * vert.hs_P.w;
  v_out.final_color = vert.color;
  v_out.edge_coord = side * half_size_aa;

  if (clip.constants.use_clipping) [[static_branch]] {
    clip.set_clipping_distances(vert.world_pos,
                                clip_distances[0],
                                clip_distances[1],
                                clip_distances[2],
                                clip_distances[3],
                                clip_distances[4],
                                clip_distances[5]);
  }
}

[[fragment]]
void frag([[resource_table]] const Resources &srt,
          [[in]] const VertOut &v_in,
          [[out]] FragOut &frag_out)
{
  /* Distance in pixels from the edge of the line, anti-aliased with a smooth falloff. */
  float dist = abs(v_in.edge_coord) - (srt.edge_width * 0.5f - 0.5f);
  float coverage = 1.0f - smoothstep(LINE_SMOOTH_START, LINE_SMOOTH_END, dist);
  /* Fade out lines that are thinner than a pixel instead of making them thinner. */
  coverage *= min(srt.edge_width, 1.0f);

  frag_out.color = v_in.final_color;
  frag_out.color.a *= coverage;
  if (frag_out.color.a <= 0.0f) {
    /* Avoid writing depth for the fully transparent anti-aliasing margin. */
    gpu_discard_fragment();
    return;
  }
  frag_out.line_output = pack_line_data_no_aa();
}

}  // namespace edge

PipelineGraphic edges(edge::vert, edge::frag, ClippingConstant{.use_clipping = false});
PipelineGraphic edges_clipped(edge::vert, edge::frag, ClippingConstant{.use_clipping = true});

/** \} */

/* -------------------------------------------------------------------- */
/** \name Points
 *
 * Draw point cloud points with a radius in pixels instead of world space.
 * \{ */

namespace point {

struct Resources {
  [[sampler(3)]] samplerBuffer attribute_tx;
  /* Radius of the points in pixels, before UI scale. */
  [[sampler(4)]] samplerBuffer radius_tx;

  [[push_constant]] const float opacity;
};

struct VertOut {
  [[smooth]] float4 final_color;
};

[[vertex]]
void vert([[resource_table]] const Resources &srt,
          [[resource_table]] const Uniform &uni,
          [[resource_table]] const Clipping &clip,
          [[resource_table]] const draw::PointCloud &ptcloud,
          [[resource_table]] const draw::Model &models,
          [[resource_table]] const draw::Infos &infos,
          [[resource_table]] const draw::View &views,
          [[resource_table]] const draw::Resource &resources,
          [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
          [[instance_index]] const int inst_index,
          [[vertex_id]] const int vert_id,
          [[out]] VertOut &v_out,
          [[position]] float4 &out_pos)
{
  const UniformData &theme = uni.uniform_buf;
  uint id = resources.get(inst_index).resource_id<1>();
  ObjectMatrices model = models.get(id);
  ViewMatrices view = views.get(0);
  const eObjectInfoFlag ob_flag = infos.get(id).flag;

  draw::pointcloud::Point ws_pt = ptcloud.point_get(uint(vert_id));
  ws_pt.P = model.point_object_to_world(ws_pt.P);
  /* Convert the radius from pixels to world space at the point's depth. The object's scale is
   * ignored so that the size on screen stays constant. */
  float pixel_size = mul_project_m4_v3_zfac(view, theme.pixel_fac, ws_pt.P) * theme.sizes.pixel;
  ws_pt.radius = draw::pointcloud::get_customdata_float(ws_pt.point_id, srt.radius_tx) *
                 pixel_size;
  const draw::pointcloud::ShapePoint pt = draw::pointcloud::shape_point_get(
      ws_pt, view.world_incident_vector(ws_pt.P), view.up(), ob_flag);

  out_pos = view.point_world_to_homogenous(pt.P);
  v_out.final_color = draw::pointcloud::get_customdata_vec4(ws_pt.point_id, srt.attribute_tx);

  if (clip.constants.use_clipping) [[static_branch]] {
    clip.set_clipping_distances(pt.P,
                                clip_distances[0],
                                clip_distances[1],
                                clip_distances[2],
                                clip_distances[3],
                                clip_distances[4],
                                clip_distances[5]);
  }
}

[[fragment]]
void frag([[resource_table]] const Resources &srt,
          [[in]] const VertOut &v_in,
          [[out]] FragOut &frag_out)
{
  frag_out.color = v_in.final_color;
  frag_out.color.a *= srt.opacity;
  /* Overwrite the line data of overlays drawn below, like the wireframe. Otherwise the
   * anti-aliasing pass would treat the blended color as a line color. */
  frag_out.line_output = pack_line_data_no_aa();
}

}  // namespace point

PipelineGraphic points(point::vert, point::frag, ClippingConstant{.use_clipping = false});
PipelineGraphic points_clipped(point::vert, point::frag, ClippingConstant{.use_clipping = true});

/** \} */

}  // namespace overlay::viewer_flat_geometry
