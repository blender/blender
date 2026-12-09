/* SPDX-FileCopyrightText: 2018-2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 */

#pragma once

#include "draw_model.bsl.hh"
#include "draw_view.bsl.hh"
#include "gpu_shader_attribute_load.bsl.hh"
#include "gpu_shader_index_load.bsl.hh"
#include "gpu_shader_math_constants.bsl.hh"
#include "overlay_common.bsl.hh"

namespace overlay::edit_curves {

namespace handle_lines {

struct Handles {
  [[resource_table]] Uniform uni;
  [[resource_table]] Clipping clip;
  [[resource_table]] draw::View views;
  [[resource_table]] draw::Model models;
  [[resource_table]] draw::Resource resources;
  [[resource_table]] IndexLoad indices;

  [[storage(0, read), frequency(GEOMETRY)]] float (&pos)[];
  [[storage(1, read), frequency(GEOMETRY)]] float (&rad)[];
  [[storage(2, read), frequency(GEOMETRY)]] uint (&data)[];
  [[storage(3, read), frequency(GEOMETRY)]] float (&selection)[];

  [[push_constant]] int2 gpu_attr_0;
  [[push_constant]] int2 gpu_attr_1;
  [[push_constant]] int2 gpu_attr_2;
  [[push_constant]] int2 gpu_attr_3;

  [[push_constant]] int curve_handle_display;

  struct VertIn {
    /* Local Position. */
    float3 ls_P;
    float radius;
    /* Edit Flags and Data. */
    uint e_data;
    float sel;
  };

  VertIn input_assembly(uint in_vertex_id) const
  {
    uint v_i = indices.load(in_vertex_id);

    float3 ls_P = gpu_attr_load_float3(pos, gpu_attr_0, v_i);
    return {
        .ls_P = ls_P,
        .radius = rad[gpu_attr_load_index(v_i, gpu_attr_1)],
        .e_data = data[gpu_attr_load_index(v_i, gpu_attr_2)],
        .sel = selection[gpu_attr_load_index(v_i, gpu_attr_3)],
    };
  }

  struct VertOut {
    float3 ws_P;
    float4 gpu_position;
    uint flag;
    float sel;
  };

  VertOut vertex_main(ObjectMatrices obj, ViewMatrices view, VertIn vert_in) const
  {
    VertOut vert;
    vert.flag = vert_in.e_data;
    vert.ws_P = obj.point_object_to_world(vert_in.ls_P);
    {
      /* Offset the curve radius in the incoming direction,
       * so the curve geometry doesn't occlude the handle.
       * But ensure we don't offset past the near plane. */
      float3 I = view.world_incident_vector(vert.ws_P);
      float vs_depth = dot(view.position() - vert.ws_P, I);
      float near_plane_distance = abs(view.near()) / dot(I, view.forward());
      float max_offset = vs_depth - (near_plane_distance * 1.01f);
      max_offset = max(0.0f, max_offset);
      /* Compensate for view angle. */
      float radius = abs(vert_in.radius) * 1.5f;
      vert.ws_P += I * min(radius, max_offset);
    }
    vert.gpu_position = view.point_world_to_homogenous(vert.ws_P);
    vert.sel = vert_in.sel;
    return vert;
  }

  struct GeomOut {
    float4 gpu_position;
    float3 ws_P;
    float2 offset;
    float4 color;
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

  void output_vertex_pair(const uint line_id,
                          uint out_vertex_id,
                          uint out_primitive_id,
                          VertOut geom_in[2],
                          float2 offset,
                          float4 color,
                          GeomOut &out_geom) const
  {
    GeomOut geom_out;
    geom_out.color = color;
    geom_out.offset = offset;

    geom_out.gpu_position = geom_in[0].gpu_position;
    geom_out.ws_P = geom_in[0].ws_P;
    strip_EmitVertex(line_id * 2 + 0, out_vertex_id, out_primitive_id, geom_out, out_geom);

    geom_out.gpu_position = geom_in[1].gpu_position;
    geom_out.ws_P = geom_in[1].ws_P;
    strip_EmitVertex(line_id * 2 + 1, out_vertex_id, out_primitive_id, geom_out, out_geom);
  }

  float4 get_bezier_handle_color(uint color_id, float sel) const
  {
    const UniformData &theme = uni.uniform_buf;

    switch (color_id) {
      case 0u: /* BEZIER_HANDLE_FREE */
        return mix(theme.colors.handle_free, theme.colors.handle_sel_free, sel);
      case 1u: /* BEZIER_HANDLE_AUTO */
        return mix(theme.colors.handle_auto, theme.colors.handle_sel_auto, sel);
      case 2u: /* BEZIER_HANDLE_VECTOR */
        return mix(theme.colors.handle_vect, theme.colors.handle_sel_vect, sel);
      case 3u: /* BEZIER_HANDLE_ALIGN */
        return mix(theme.colors.handle_align, theme.colors.handle_sel_align, sel);
    }
    return mix(theme.colors.handle_autoclamp, theme.colors.handle_sel_autoclamp, sel);
  }

  void geometry_main(VertOut geom_in[2],
                     uint out_vertex_id,
                     uint out_primitive_id,
                     uint /*out_invocation_id*/,
                     GeomOut &out_geom) const
  {
    const UniformData &theme = uni.uniform_buf;

    float4 v1 = geom_in[0].gpu_position;
    float4 v2 = geom_in[1].gpu_position;

    bool is_active = (geom_in[0].flag & EDIT_CURVES_ACTIVE_HANDLE) != 0u;
    uint color_id = (geom_in[0].flag >> EDIT_CURVES_HANDLE_TYPES_SHIFT) & 7u;

    bool is_bezier_handle = (geom_in[0].flag & EDIT_CURVES_BEZIER_HANDLE) != 0;
    /* Don't output any edges if we don't show handles */
    if ((uint(curve_handle_display) == CURVE_HANDLE_NONE) && is_bezier_handle) {
      return;
    }

    /* If handle type is only selected and the edge is not selected, don't show.
     * Nurbs and other curves must show the handles always. */
    if ((uint(curve_handle_display) == CURVE_HANDLE_SELECTED) && is_bezier_handle && !is_active) {
      return;
    }

    bool is_odd_vertex = (out_vertex_id & 1u) != 0u;
    bool is_odd_primitive = (out_primitive_id & 1u) != 0u;
    uint line_end_point = (is_odd_primitive && !is_odd_vertex) ||
                                  (!is_odd_primitive && is_odd_vertex) ?
                              1u :
                              0u;
    float4 inner_color;
    if ((geom_in[line_end_point].flag & (EDIT_CURVES_BEZIER_HANDLE | EDIT_CURVES_BEZIER_KNOT)) !=
        0u)
    {
      inner_color = get_bezier_handle_color(color_id, geom_in[line_end_point].sel);
    }
    else if ((geom_in[line_end_point].flag & EDIT_CURVES_NURBS_CONTROL_POINT) != 0u) {
      inner_color = mix(
          theme.colors.nurb_uline, theme.colors.nurb_sel_uline, geom_in[line_end_point].sel);
    }
    else {
      inner_color = mix(theme.colors.wire, theme.colors.vert_select, geom_in[line_end_point].sel);
    }

    /* Minimize active color bleeding on inner_color. */
    float4 active_color = mix(float4(0.0f, 0.0f, 0.0f, 1.0f), inner_color, 0.25f);
    float4 outer_color = is_active ? active_color : float4(inner_color.rgb, 0.0f);

    float2 v1_2 = (v2.xy / v2.w - v1.xy / v1.w);
    float2 offset = theme.sizes.edge * 4.0f * theme.size_viewport_inv; /* 4.0f is eyeballed */

    /* Match the GLSL `#define M_TAN_PI_BY_8 tan(M_PI / 8)` constants. */
    constexpr float M_TAN_PI_BY_8 = 0.41421356237309503f;
    constexpr float M_TAN_3_PI_BY_8 = 2.4142135623730951f;

    if (abs(v1_2.x) <= M_TAN_PI_BY_8 * abs(v1_2.y)) {
      offset.y = 0.0f;
    }
    else if (abs(v1_2.x) <= M_TAN_3_PI_BY_8 * abs(v1_2.y)) {
      offset = offset * float2(-M_SQRT1_2 * sign(v1_2.x), M_SQRT1_2 * sign(v1_2.y));
    }
    else {
      offset.x = 0.0f;
    }

    const float4 border_color = float4(0.0f, 0.0f, 0.0f, 0.0f);
    /* Draw the transparent border (AA). */
    if (is_active) {
      offset *= 0.75f; /* Don't make the active "halo" appear very thick. */
      output_vertex_pair(
          0, out_vertex_id, out_primitive_id, geom_in, offset * 2.0f, border_color, out_geom);
    }
    /* Draw the outline. */
    output_vertex_pair(1, out_vertex_id, out_primitive_id, geom_in, offset, outer_color, out_geom);
    /* Draw the core of the line. */
    output_vertex_pair(
        2, out_vertex_id, out_primitive_id, geom_in, float2(0.0f), inner_color, out_geom);
    /* Draw the outline. */
    output_vertex_pair(
        3, out_vertex_id, out_primitive_id, geom_in, -offset, outer_color, out_geom);
    /* Draw the transparent border (AA). */
    if (is_active) {
      output_vertex_pair(
          4, out_vertex_id, out_primitive_id, geom_in, -offset * 2.0f, border_color, out_geom);
    }
  }
};

[[vertex]]
void handle_lines_vert([[resource_table]] const Handles &srt,
                       [[instance_index]] const int inst_index,
                       [[vertex_id]] const int vert_id,
                       [[out]] VertOutSmooth &v_out,
                       [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
                       [[position]] float4 &out_pos)
{
  const uint id = srt.resources.get(inst_index).resource_id<1>();
  const ObjectMatrices obj = srt.models.get(id);
  const ViewMatrices view = srt.views.get(0);

  /* Line list primitive. */
  constexpr uint input_primitive_vertex_count = 2u;
  /* Triangle list primitive (emulating triangle strip). */
  constexpr uint output_primitive_vertex_count = 3u;
  constexpr uint output_primitive_count = 8u;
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

  Handles::VertIn vert_in[input_primitive_vertex_count];
  vert_in[0] = srt.input_assembly(in_primitive_first_vertex + 0u);
  vert_in[1] = srt.input_assembly(in_primitive_first_vertex + 1u);

  Handles::VertOut vert_out[input_primitive_vertex_count];
  vert_out[0] = srt.vertex_main(obj, view, vert_in[0]);
  vert_out[1] = srt.vertex_main(obj, view, vert_in[1]);

  Handles::GeomOut geom_out = {
      /* Discard by default. */
      .gpu_position = float4(NAN_FLT),
      .ws_P = float3(0.0f),
      .offset = float2(0.0f),
      .color = float4(0.0f),
  };
  srt.geometry_main(vert_out, out_vertex_id, out_primitive_id, out_invocation_id, geom_out);

  v_out.final_color = geom_out.color;
  /* Not used. But needs to be written. */
  v_out.edge_pos = v_out.edge_start = float2(0.0f);

  out_pos = geom_out.gpu_position;
  out_pos.xy += geom_out.offset * out_pos.w;

  if (srt.clip.constants.use_clipping) [[static_branch]] {
    srt.clip.set_clipping_distances(geom_out.ws_P,
                                    clip_distances[0],
                                    clip_distances[1],
                                    clip_distances[2],
                                    clip_distances[3],
                                    clip_distances[4],
                                    clip_distances[5]);
  }
}

}  // namespace handle_lines

/* clang-format off */
PipelineGraphic handle(        handle_lines::handle_lines_vert, wire_frag_smooth_no_aa, ClippingConstant{.use_clipping = false});
PipelineGraphic handle_clipped(handle_lines::handle_lines_vert, wire_frag_smooth_no_aa, ClippingConstant{.use_clipping = true});
/* clang-format on */

namespace handle_points {

struct VertIn {
  [[attribute(0)]] float3 pos;
  [[attribute(1)]] float rad;
  [[attribute(2)]] uint data;
  [[attribute(3)]] float selection;
  /* Grease pencil stroke point flags. */
  [[attribute(4)]] uint vflag;
};

struct Resources {
  [[push_constant]] bool do_stroke_endpoints;
  [[push_constant]] bool use_weight;
  [[push_constant]] bool use_grease_pencil;
  [[push_constant]] int curve_handle_display;
};

[[vertex]]
void points_vert([[resource_table]] const Resources &srt,
                 [[resource_table]] const Uniform uni,
                 [[resource_table]] const Clipping clip,
                 [[resource_table]] const draw::View views,
                 [[resource_table]] const draw::Model models,
                 [[resource_table]] const draw::Resource resources,
                 [[resource_table]] const WeightMap &weight_map,
                 [[instance_index]] const int inst_index,
                 [[in]] const VertIn &v_in,
                 [[out]] VertOut &v_out,
                 [[point_size]] float &out_point_size,
                 [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
                 [[position]] float4 &out_pos)
{
  const UniformData &theme = uni.uniform_buf;

  uint id = resources.get(inst_index).resource_id<1>();
  ObjectMatrices model = models.get(id);
  ViewMatrices view = views.get(0);

  bool is_active = (v_in.data & EDIT_CURVES_ACTIVE_HANDLE) != 0u;
  bool is_bezier_handle = (v_in.data & EDIT_CURVES_BEZIER_HANDLE) != 0u;

  if (is_bezier_handle &&
      ((uint(srt.curve_handle_display) == CURVE_HANDLE_NONE) ||
       ((uint(srt.curve_handle_display) == CURVE_HANDLE_SELECTED) && !is_active)))
  {
    /* We set the vertex at the camera origin to generate 0 fragments. */
    out_pos = float4(0.0f, 0.0f, -3e36f, 0.0f);
    out_point_size = 0.0f;
    v_out.final_color = float4(0.0f);
    /* Not an edge shader. */
    v_out.edge_start = v_out.edge_pos = float2(0.0f);
    return;
  }

  float3 ws_P = model.point_object_to_world(v_in.pos);
  {
    /* Offset the curve radius in the incoming direction,
     * so the curve geometry doesn't occlude the handle.
     * But ensure we don't offset past the near plane. */
    float3 I = view.world_incident_vector(ws_P);
    float vs_depth = dot(view.position() - ws_P, I);
    float near_plane_distance = abs(view.near()) / dot(I, view.forward());
    float max_offset = vs_depth - (near_plane_distance * 1.01f);
    max_offset = max(0.0f, max_offset);
    /* Compensate for view angle. */
    float radius = abs(v_in.rad) * 1.5f;
    ws_P += I * min(radius, max_offset);
  }
  out_pos = view.point_world_to_homogenous(ws_P);

  float end_point_size_factor = 1.0f;

  if (srt.use_weight) {
    v_out.final_color = float4(weight_map.weight_to_rgb(v_in.selection), 1.0f);
  }
  else {
    float4 color_selected = srt.use_grease_pencil ? theme.colors.gpencil_vertex_select :
                                                    theme.colors.vert_select;
    float4 color_not_selected = srt.use_grease_pencil ? theme.colors.gpencil_vertex :
                                                        theme.colors.vert;
    v_out.final_color = mix(color_not_selected, color_selected, v_in.selection);

    if (srt.do_stroke_endpoints) {
      bool is_stroke_start = (v_in.vflag & GP_EDIT_STROKE_START) != 0u;
      bool is_stroke_end = (v_in.vflag & GP_EDIT_STROKE_END) != 0u;

      if (is_stroke_start) {
        end_point_size_factor *= 2.0f;
        v_out.final_color.rgb = float3(0.0f, 1.0f, 0.0f);
      }
      else if (is_stroke_end) {
        end_point_size_factor *= 1.5f;
        v_out.final_color.rgb = float3(1.0f, 0.0f, 0.0f);
      }
    }
  }
  /* Not an edge shader. */
  v_out.edge_start = v_out.edge_pos = float2(0.0f);

  float vsize = srt.use_grease_pencil ? theme.sizes.vertex_gpencil : theme.sizes.vert;
  out_point_size = vsize * 2.0f * end_point_size_factor;

  if (clip.constants.use_clipping) [[static_branch]] {
    clip.set_clipping_distances(ws_P,
                                clip_distances[0],
                                clip_distances[1],
                                clip_distances[2],
                                clip_distances[3],
                                clip_distances[4],
                                clip_distances[5]);
  }
}

}  // namespace handle_points

/* clang-format off */
PipelineGraphic point(        handle_points::points_vert, point_frag, ClippingConstant{.use_clipping = false});
PipelineGraphic point_clipped(handle_points::points_vert, point_frag, ClippingConstant{.use_clipping = true});
/* clang-format on */

namespace lines {

struct VertIn {
  [[attribute(0)]] float3 pos;
  [[attribute(1)]] float selection;
};

struct Resources {
  [[push_constant]] bool use_weight;
  [[push_constant]] bool use_grease_pencil;
  [[push_constant]] bool skip_unselected;
};

[[vertex]]
void lines_vert([[resource_table]] const Resources &srt,
                [[resource_table]] const Uniform uni,
                [[resource_table]] const Clipping clip,
                [[resource_table]] const draw::View views,
                [[resource_table]] const draw::Model models,
                [[resource_table]] const draw::Resource resources,
                [[resource_table]] const WeightMap &weight_map,
                [[instance_index]] const int inst_index,
                [[in]] const VertIn &v_in,
                [[out]] VertOutSmooth &v_out,
                [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
                [[position]] float4 &out_pos)
{
  const UniformData &theme = uni.uniform_buf;

  uint id = resources.get(inst_index).resource_id<1>();
  ObjectMatrices model = models.get(id);
  ViewMatrices view = views.get(0);

  if (srt.skip_unselected && v_in.selection <= 0.0f) {
    /* Discard. */
    out_pos = float4(NAN_FLT);
    v_out.final_color = float4(0.0f);
    /* Not an edge shader. */
    v_out.edge_start = v_out.edge_pos = float2(0.0f);
    return;
  }

  float3 ws_P = model.point_object_to_world(v_in.pos);
  out_pos = view.point_world_to_homogenous(ws_P);

  if (srt.use_weight) {
    v_out.final_color = float4(weight_map.weight_to_rgb(v_in.selection), 1.0f);
  }
  else {
    float4 wire_color = srt.use_grease_pencil ? theme.colors.gpencil_wire_edit :
                                                theme.colors.wire_edit;
    float4 selection_color = srt.use_grease_pencil ? theme.colors.gpencil_vertex_select :
                                                     theme.colors.vert_select;
    v_out.final_color = mix(wire_color, selection_color, v_in.selection);
  }

  v_out.edge_start = v_out.edge_pos = float2(0.0f);

  if (clip.constants.use_clipping) [[static_branch]] {
    clip.set_clipping_distances(ws_P,
                                clip_distances[0],
                                clip_distances[1],
                                clip_distances[2],
                                clip_distances[3],
                                clip_distances[4],
                                clip_distances[5]);
  }
}

}  // namespace lines

/* clang-format off */
PipelineGraphic line(        lines::lines_vert, wire_frag_smooth_no_aa, ClippingConstant{.use_clipping = false});
PipelineGraphic line_clipped(lines::lines_vert, wire_frag_smooth_no_aa, ClippingConstant{.use_clipping = true});
/* clang-format on */

}  // namespace overlay::edit_curves
