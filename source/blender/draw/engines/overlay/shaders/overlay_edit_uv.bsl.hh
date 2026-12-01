/* SPDX-FileCopyrightText: 2020-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_model.bsl.hh"
#include "draw_view.bsl.hh"
#include "gpu_shader_attribute_load.bsl.hh"
#include "gpu_shader_index_load.bsl.hh"
#include "gpu_shader_math_constants.bsl.hh"
#include "overlay_common.bsl.hh"

namespace overlay::edit_uv {

struct VertIn {
  [[attribute(0)]] float2 au;
  [[attribute(1)]] uint flag;
};

namespace edges {

struct VertOut {
  [[smooth]] float selection_fac;
  [[flat]] float2 stipple_start;
  [[flat]] int is_active_object;
  [[no_perspective]] float2 stipple_pos;
  [[no_perspective]] float edge_coord;
};

struct Constants {
  [[compilation_constant]] bool wireframe;
};

struct UvEdges {
  [[resource_table]] Constants consts;

  [[resource_table]] Uniform uni;
  [[resource_table]] draw::View views;
  [[resource_table]] draw::Model models;
  [[resource_table]] draw::Resource resources;
  [[resource_table]] draw::Infos infos;

  [[resource_table]] IndexLoad indices;

  [[storage(0, read), frequency(GEOMETRY)]] float (&au)[];
  [[storage(1, read), frequency(GEOMETRY)]] [[condition(!wireframe)]] uint (&data)[];

  [[push_constant]] int2 gpu_attr_0;
  [[push_constant]] int2 gpu_attr_1;
  [[push_constant]] int line_style;
  [[push_constant]] bool do_smooth_wire;
  [[push_constant]] float alpha;
  [[push_constant]] float dash_length;

  [[specialization_constant(false)]] bool use_edge_select;

  struct VertIn {
    float2 uv;
    uint flag;
  };

  VertIn input_assembly(uint in_vertex_id) const
  {
    const uint v_i = indices.load(in_vertex_id);
    float2 uv = gpu_attr_load_float2(au, gpu_attr_0, v_i);
    uint flag = 0;
    if (!consts.wireframe) [[static_branch]] {
      uint4 flags = gpu_attr_decode_uchar4_to_uint4(data[gpu_attr_load_index(v_i, gpu_attr_1)]);
      flag = flags.x;
    }
    return {
        .uv = uv,
        .flag = flag,
    };
  }

  struct VertOut {
    float4 hs_P;
    float2 stipple_start;
    float2 stipple_pos;
    bool selected;
  };

  VertOut vertex_main(VertIn v_in) const
  {
    ViewMatrices view = views.get(0);

    VertOut vert_out;

    float3 world_pos = float3(v_in.uv, 0.0f);
    vert_out.hs_P = view.point_world_to_homogenous(world_pos);
    /* Snap vertices to the pixel grid to reduce artifacts. */
    float2 half_viewport_res = uni.uniform_buf.size_viewport * 0.5f;
    float2 half_pixel_offset = uni.uniform_buf.size_viewport_inv * 0.5f;
    vert_out.hs_P.xy = floor(vert_out.hs_P.xy * half_viewport_res) / half_viewport_res +
                       half_pixel_offset;

    const uint selection_flag = use_edge_select ? uint(EDGE_UV_SELECT) : uint(VERT_UV_SELECT);
    vert_out.selected = flag_test(v_in.flag, selection_flag);

    /* Move selected edges to the top so that they occlude unselected edges.
     * - Vertices are between 0.0 and 0.2 depth.
     * - Edges between 0.2 and 0.4 depth.
     * - Image pixels are at 0.75 depth.
     * - 1.0 is used for the background. */
    vert_out.hs_P.z = vert_out.selected ? 0.25f : 0.35f;

    /* Avoid precision loss. */
    vert_out.stipple_pos = 500.0f + 500.0f * (vert_out.hs_P.xy / vert_out.hs_P.w);
    vert_out.stipple_start = vert_out.stipple_pos;

    return vert_out;
  }

  struct GeomOut {
    float4 gpu_position;
    float2 stipple_start;
    float2 stipple_pos;
    float edge_coord;
    bool selected;
  };

  void strip_EmitVertex(const uint strip_index,
                        uint out_vertex_id,
                        uint out_primitive_id,
                        GeomOut geom_out,
                        GeomOut &out_geom) const
  {
    bool is_odd_primitive = (out_primitive_id & 1u) != 0u;
    /* Maps triangle list primitives to triangle strip indices. */
    uint out_strip_index = (is_odd_primitive ? (2u - out_vertex_id) : out_vertex_id) +
                           out_primitive_id;

    if (out_strip_index == strip_index) {
      out_geom = geom_out;
    }
  }

  void geometry_main(VertOut geom_in[2],
                     uint out_vertex_id,
                     uint out_primitive_id,
                     uint /*out_invocation_id*/,
                     GeomOut &out_geom) const
  {
    const UniformData &theme = uni.uniform_buf;
    ViewMatrices view = views.get(0);

    float2 ss_pos0 = view.perspective_divide(geom_in[0].hs_P).xy;
    float2 ss_pos1 = view.perspective_divide(geom_in[1].hs_P).xy;

    float half_size = theme.sizes.edge;
    /* Enlarge edge for outline drawing. */
    /* Factor of 3.0 out of nowhere! Seems to fix issues with float imprecision. */
    half_size += (OVERLAY_UVLineStyle(line_style) == OVERLAY_UV_LINE_STYLE_OUTLINE) ?
                     max(theme.sizes.edge * (do_smooth_wire ? 1.0f : 3.0f), 1.0f) :
                     0.0f;
    /* Add 1 PX for AA. */
    if (do_smooth_wire) {
      half_size += 0.5f;
    }

    float2 line_dir = normalize(ss_pos0 - ss_pos1);
    float2 line_perp = float2(-line_dir.y, line_dir.x);
    float2 edge_ofs = line_perp * theme.size_viewport_inv * ceil(half_size);
    /* Multiply offset by 2 because gl_Position range is [-1..1]. */
    edge_ofs *= 2.0f;

    bool select_0 = geom_in[0].selected;
    /* No blending with edge selection. */
    bool select_1 = use_edge_select ? geom_in[0].selected : geom_in[1].selected;

    GeomOut geom_out;
    geom_out.stipple_start = geom_in[0].stipple_start;
    geom_out.stipple_pos = geom_in[0].stipple_pos;
    geom_out.gpu_position = geom_in[0].hs_P + float4(edge_ofs, 0.0f, 0.0f);
    geom_out.edge_coord = half_size;
    geom_out.selected = select_0;
    strip_EmitVertex(0, out_vertex_id, out_primitive_id, geom_out, out_geom);

    geom_out.gpu_position = geom_in[0].hs_P - float4(edge_ofs, 0.0f, 0.0f);
    geom_out.edge_coord = -half_size;
    strip_EmitVertex(1, out_vertex_id, out_primitive_id, geom_out, out_geom);

    geom_out.stipple_start = geom_in[1].stipple_start;
    geom_out.stipple_pos = geom_in[1].stipple_pos;
    geom_out.gpu_position = geom_in[1].hs_P + float4(edge_ofs, 0.0f, 0.0f);
    geom_out.edge_coord = half_size;
    geom_out.selected = select_1;
    strip_EmitVertex(2, out_vertex_id, out_primitive_id, geom_out, out_geom);

    geom_out.gpu_position = geom_in[1].hs_P - float4(edge_ofs, 0.0f, 0.0f);
    geom_out.edge_coord = -half_size;
    strip_EmitVertex(3, out_vertex_id, out_primitive_id, geom_out, out_geom);
  }
};

[[vertex]]
void vert_main([[resource_table]] const UvEdges &srt,
               [[instance_index]] const int inst_index,
               [[vertex_id]] const int vert_id,
               [[out]] VertOut &v_out,
               [[position]] float4 &out_pos)
{
  /* Line list primitive. */
  constexpr uint input_primitive_vertex_count = 2u;
  /* Triangle list primitive. */
  constexpr uint output_primitive_vertex_count = 3u;
  constexpr uint output_primitive_count = 2u;
  constexpr uint output_invocation_count = 1u;

  constexpr uint output_vertex_count_per_invocation = output_primitive_count *
                                                      output_primitive_vertex_count;
  constexpr uint output_vertex_count_per_input_primitive = output_vertex_count_per_invocation *
                                                           output_invocation_count;

  uint in_primitive_id = uint(vert_id) / output_vertex_count_per_input_primitive;
  uint in_primitive_first_vertex = in_primitive_id * input_primitive_vertex_count;

  uint out_vertex_id = uint(vert_id) % output_primitive_vertex_count;
  uint out_primitive_id = (uint(vert_id) / output_primitive_vertex_count) % output_primitive_count;
  uint out_invocation_id = (uint(vert_id) / output_vertex_count_per_invocation) %
                           output_invocation_count;

  uint id = srt.resources.get(inst_index).resource_id<1>();
  eObjectInfoFlag ob_flag = srt.infos.get(id).flag;

  UvEdges::VertIn vert_in[input_primitive_vertex_count];
  vert_in[0] = srt.input_assembly(in_primitive_first_vertex + 0u);
  vert_in[1] = srt.input_assembly(in_primitive_first_vertex + 1u);

  UvEdges::VertOut vert_out[input_primitive_vertex_count];
  vert_out[0] = srt.vertex_main(vert_in[0]);
  vert_out[1] = srt.vertex_main(vert_in[1]);

  /* Discard by default. */
  UvEdges::GeomOut geom = {.gpu_position = float4(NAN_FLT)};
  srt.geometry_main(vert_out, out_vertex_id, out_primitive_id, out_invocation_id, geom);

  out_pos = geom.gpu_position;
  v_out.edge_coord = geom.edge_coord;
  v_out.stipple_pos = geom.stipple_pos;
  v_out.stipple_start = geom.stipple_start;
  v_out.selection_fac = float(geom.selected);
  v_out.is_active_object = int(flag_test(ob_flag, OBJECT_ACTIVE_EDIT_MODE));
}

[[fragment]]
void frag_main([[resource_table]] const UvEdges &srt,
               [[in]] const VertOut &v_out,
               [[out]] FragOut &frag_out)
{
  const UniformData &theme = srt.uni.uniform_buf;

  float4 inner_color = float4(float3(0.0f), 1.0f);
  float4 outer_color = float4(0.0f);

  float2 dd = gpu_fwidth(v_out.stipple_pos);
  float line_distance = distance(v_out.stipple_pos, v_out.stipple_start) / max(dd.x, dd.y);

  switch (OVERLAY_UVLineStyle(srt.line_style)) {
    case OVERLAY_UV_LINE_STYLE_OUTLINE:
      if (srt.use_edge_select) {
        /* TODO(@ideasman42): The current wire-edit color contrast enough against the selection.
         * Look into changing the default theme color instead of reducing contrast with
         * edge-select.
         */
        inner_color = (v_out.selection_fac != 0.0f) ? theme.colors.edge_select :
                                                      (theme.colors.wire_edit * 0.5f);
      }
      else {
        inner_color = mix(theme.colors.wire_edit, theme.colors.edge_select, v_out.selection_fac);
      }
      outer_color = float4(float3(0.0f), 1.0f);
      break;
    case OVERLAY_UV_LINE_STYLE_DASH:
      if (fract(line_distance / float(srt.dash_length)) < 0.5f) {
        inner_color = mix(
            float4(float3(0.35f), 1.0f), theme.colors.edge_select, v_out.selection_fac);
      }
      break;
    case OVERLAY_UV_LINE_STYLE_BLACK: {
      float4 base_color = float4(float3(0.0f), 1.0f);
      inner_color = mix(base_color, theme.colors.edge_select, v_out.selection_fac);
      break;
    }
    case OVERLAY_UV_LINE_STYLE_WHITE: {
      float4 base_color = float4(1.0f);
      inner_color = mix(base_color, theme.colors.edge_select, v_out.selection_fac);
      break;
    }
    case OVERLAY_UV_LINE_STYLE_SHADOW:
      inner_color = theme.colors.uv_shadow;
      break;
  }

  float dist = abs(v_out.edge_coord) - max(theme.sizes.edge - 0.5f, 0.0f);
  float dist_outer = dist - max(theme.sizes.edge, 1.0f);
  float mix_w;
  float mix_w_outer;

  if (srt.do_smooth_wire) {
    mix_w = smoothstep(LINE_SMOOTH_START, LINE_SMOOTH_END, dist);
    mix_w_outer = smoothstep(LINE_SMOOTH_START, LINE_SMOOTH_END, dist_outer);
  }
  else {
    mix_w = step(0.5f, dist);
    mix_w_outer = step(0.5f, dist_outer);
  }

  float4 final_color = mix(outer_color, inner_color, 1.0f - mix_w * outer_color.a);
  final_color.a *= 1.0f - (outer_color.a > 0.0f ? mix_w_outer : mix_w);

  final_color.a *= v_out.is_active_object != 0 ? srt.alpha : (srt.alpha * 0.25f);

  frag_out.color = final_color;
}

}  // namespace edges

namespace face_dots {

struct Resources {
  [[push_constant]] float dot_size;
};

[[vertex]]
void vert_main([[resource_table]] const Resources srt,
               [[resource_table]] const draw::View views,
               [[resource_table]] const Uniform uni,
               [[in]] const VertIn &v_in,
               [[point_size]] float &out_pt_size,
               [[out]] VertOut &v_out,
               [[position]] float4 &out_pos)
{
  const UniformData &theme = uni.uniform_buf;
  ViewMatrices view = views.get(0);

  float3 world_pos = float3(v_in.au, 0.0f);
  out_pos = view.point_world_to_homogenous(world_pos);

  v_out.final_color = ((v_in.flag & FACE_UV_SELECT) != 0u) ? theme.colors.facedot :
                                                             float4(theme.colors.wire.rgb, 1.0f);
  out_pt_size = srt.dot_size;
}

}  // namespace face_dots

namespace faces {

struct Resources {
  [[push_constant]] float uv_opacity;
};

[[vertex]]
void vert_main([[resource_table]] const Resources srt,
               [[resource_table]] draw::Resource resources,
               [[resource_table]] draw::Infos infos,
               [[resource_table]] const draw::View views,
               [[resource_table]] const Uniform uni,
               [[instance_index]] const int inst_index,
               [[in]] const VertIn &v_in,
               [[out]] VertOut &v_out,
               [[position]] float4 &out_pos)
{
  const UniformData &theme = uni.uniform_buf;
  const ViewMatrices view = views.get(0);

  const float3 world_pos = float3(v_in.au, 0.0f);
  out_pos = view.point_world_to_homogenous(world_pos);

  const uint id = resources.get(inst_index).resource_id<1>();
  const eObjectInfoFlag ob_flag = infos.get(id).flag;

  const bool is_selected = (v_in.flag & FACE_UV_SELECT) != 0u;
  const bool is_active = (v_in.flag & FACE_UV_ACTIVE) != 0u;
  const bool is_object_active = flag_test(ob_flag, OBJECT_ACTIVE_EDIT_MODE);

  v_out.final_color = (is_selected) ? theme.colors.face_select : theme.colors.face;
  v_out.final_color = (is_active) ? theme.colors.edit_mesh_active : v_out.final_color;
  v_out.final_color.a *= is_object_active ? srt.uv_opacity : (srt.uv_opacity * 0.25f);
}

}  // namespace faces

namespace verts {

struct Resources {
  [[push_constant]] float dot_size;
  [[push_constant]] float outline_width;
  [[push_constant]] float4 color;
};

[[vertex]]
void vert_main([[resource_table]] const Resources srt,
               [[resource_table]] const draw::View views,
               [[resource_table]] const Uniform uni,
               [[in]] const VertIn &v_in,
               [[point_size]] float &out_pt_size,
               [[out]] VertOutPointOutline &v_out,
               [[position]] float4 &out_pos)
{
  const UniformData &theme = uni.uniform_buf;
  const ViewMatrices view = views.get(0);

  /* TODO(fclem): Add theme color. */
  constexpr float4 pinned_col = float4(1.0f, 0.0f, 0.0f, 1.0f);

  bool is_selected = (v_in.flag & (VERT_UV_SELECT | FACE_UV_SELECT)) != 0u;
  bool is_pinned = (v_in.flag & VERT_UV_PINNED) != 0u;
  float4 deselect_col = (is_pinned) ? pinned_col : float4(srt.color.rgb, 1.0f);
  v_out.inner_color = (is_selected) ? theme.colors.vert_select : deselect_col;
  v_out.outline_color = (is_pinned) ? pinned_col : float4(v_out.inner_color.rgb, 0.0f);

  float3 world_pos = float3(v_in.au, 0.0f);
  /* Move selected vertices to the top
   * Vertices are between 0.0 and 0.2, Edges between 0.2 and 0.4
   * actual pixels are at 0.75, 1.0 is used for the background. */
  float depth = is_selected ? (is_pinned ? 0.05f : 0.10f) : 0.15f;
  out_pos = float4(view.point_world_to_homogenous(world_pos).xy, depth, 1.0f);
  out_pt_size = srt.dot_size;

  /* Calculate concentric radii in pixels. */
  float radius = 0.5f * srt.dot_size;

  /* start at the outside and progress toward the center. */
  v_out.radii[0] = radius;
  v_out.radii[1] = radius - 1.0f;
  v_out.radii[2] = radius - srt.outline_width;
  v_out.radii[3] = radius - srt.outline_width - 1.0f;

  /* Convert to PointCoord units. */
  v_out.radii /= srt.dot_size;
}

}  // namespace verts

}  // namespace overlay::edit_uv

PipelineGraphic overlay_edit_uv_edges(overlay::edit_uv::edges::vert_main,
                                      overlay::edit_uv::edges::frag_main,
                                      overlay::edit_uv::edges::Constants{.wireframe = false});

/* TODO(fclem): Split to wireframe shader and make simpler. */
PipelineGraphic overlay_wireframe_uv(overlay::edit_uv::edges::vert_main,
                                     overlay::edit_uv::edges::frag_main,
                                     overlay::edit_uv::edges::Constants{.wireframe = true});

PipelineGraphic overlay_edit_uv_face_dots(overlay::edit_uv::face_dots::vert_main,
                                          overlay::wire_frag_no_aa, /* Squared points. */
                                          draw::SelectConstant{.selectable = false});

PipelineGraphic overlay_edit_uv_verts(overlay::edit_uv::verts::vert_main,
                                      overlay::point_with_outline_frag,
                                      draw::SelectConstant{.selectable = false});

PipelineGraphic overlay_edit_uv_faces(overlay::edit_uv::faces::vert_main,
                                      overlay::wire_frag_no_aa,
                                      draw::SelectConstant{.selectable = false});

namespace overlay::uv_stretch {

float2 angle_to_v2(float angle)
{
  return float2(cos(angle), sin(angle));
}

struct Constants {
  [[compilation_constant]] bool do_angle_stretch;
};

struct Resources {
  [[push_constant]] float2 aspect;
  [[push_constant]] float stretch_opacity;
  [[push_constant]] float total_area_ratio;

  /* Adapted from BLI_math_vector_c.hh */
  float angle_normalized_v2v2(float2 v1, float2 v2) const
  {
    v1 = normalize(v1 * aspect);
    v2 = normalize(v2 * aspect);
    /* this is the same as acos(dot_v3v3(v1, v2)), but more accurate */
    bool q = (dot(v1, v2) >= 0.0f);
    float2 v = (q) ? (v1 - v2) : (v1 + v2);
    float a = 2.0f * asin(length(v) / 2.0f);
    return (q) ? a : M_PI - a;
  }

  float area_ratio_to_stretch(float ratio) const
  {
    ratio *= total_area_ratio;
    return (ratio > 1.0f) ? (1.0f / ratio) : ratio;
  }
};

struct VertIn {
  [[attribute(0)]] float2 pos;
  [[attribute(1)]] float ratio;
  [[attribute(2)]] float2 uv_angles;
  [[attribute(3)]] float angle;
};

[[vertex]]
void vert_main([[resource_table]] const Resources &srt,
               [[resource_table]] const Constants &consts,
               [[resource_table]] const WeightMap &weight_map,
               [[resource_table]] const draw::View &views,
               [[instance_index]] const int inst_index,
               [[vertex_id]] const int vert_id,
               [[in]] const VertIn &v_in,
               [[out]] VertOutSmooth &v_out,
               [[position]] float4 &out_pos)
{
  const ViewMatrices view = views.get(0);

  float3 world_pos = float3(v_in.pos, 0.0f);
  out_pos = view.point_world_to_homogenous(world_pos);

  float stretch;
  if (consts.do_angle_stretch) [[static_branch]] {
    float2 v1 = angle_to_v2(v_in.uv_angles.x * M_PI);
    float2 v2 = angle_to_v2(v_in.uv_angles.y * M_PI);
    float uv_angle = srt.angle_normalized_v2v2(v1, v2) / M_PI;
    stretch = abs(uv_angle - v_in.angle);
    stretch = 1.0f - square(1.0f - stretch);
  }
  else {
    stretch = 1.0f - srt.area_ratio_to_stretch(v_in.ratio);
  }

  v_out.final_color = float4(weight_map.weight_to_rgb(stretch), srt.stretch_opacity);
  v_out.edge_pos = v_out.edge_start = float2(0.0f);
}

}  // namespace overlay::uv_stretch

PipelineGraphic overlay_edit_uv_stretching_area(overlay::uv_stretch::vert_main,
                                                overlay::wire_frag_smooth_no_aa,
                                                draw::SelectConstant{.selectable = false},
                                                overlay::uv_stretch::Constants{
                                                    .do_angle_stretch = false});
PipelineGraphic overlay_edit_uv_stretching_angle(overlay::uv_stretch::vert_main,
                                                 overlay::wire_frag_smooth_no_aa,
                                                 draw::SelectConstant{.selectable = false},
                                                 overlay::uv_stretch::Constants{
                                                     .do_angle_stretch = true});
