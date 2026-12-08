/* SPDX-FileCopyrightText: 2018-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_view.bsl.hh"
#include "gpu_shader_attribute_load.bsl.hh"
#include "gpu_shader_index_load.bsl.hh"
#include "gpu_shader_math_matrix_transform.bsl.hh"
#include "gpu_shader_math_vector.bsl.hh"
#include "overlay_common.bsl.hh"

namespace overlay::motion_path {

namespace line {

struct Lines {
  [[resource_table]] IndexLoad indices;
  [[resource_table]] Uniform uni;
  [[resource_table]] Clipping clip;
  [[resource_table]] draw::View views;

  [[storage(0, read), frequency(GEOMETRY)]] float (&pos)[];
  [[push_constant]] int2 gpu_attr_0;
  [[push_constant]] int gpu_attr_0_len;

  [[push_constant]] int4 mpath_line_settings;
  [[push_constant]] bool selected;
  [[push_constant]] float3 custom_color_pre;
  [[push_constant]] float3 custom_color_post;
  [[push_constant]] int line_thickness; /* In pixels. */
  [[push_constant]] float4x4 camera_object_persinv;

  struct VertIn {
    float3 P;
    uint vert_id;
  };

  VertIn input_assembly(uint in_vertex_id) const
  {
    uint v_i = indices.load(in_vertex_id);
    float3 P = gpu_attr_load_float3(pos, gpu_attr_0, v_i);
    return {.P = P, .vert_id = v_i};
  }

  struct VertOut {
    float3 ws_P;
    float4 hs_P;
    float2 ss_P;
    float4 color;
  };

  VertOut vertex_main(ViewMatrices view, VertIn vert_in) const
  {
    const UniformData &theme = uni.uniform_buf;

    int frame_current = mpath_line_settings.x;
    // int frameStart = mpath_line_settings.y; /* UNUSED */
    // int frameEnd = mpath_line_settings.z; /* UNUSED */
    int cache_start = mpath_line_settings.w;

    VertOut vert_out;
    /* Optionally transform from view space to world space for screen space motion paths. */
    vert_out.ws_P = project_point(camera_object_persinv, vert_in.P);
    vert_out.hs_P = view.point_world_to_homogenous(vert_out.ws_P);
    vert_out.ss_P = view.ndc_to_screen(view.perspective_divide(vert_out.hs_P)).xy *
                    uni.uniform_buf.size_viewport;

    int frame = int(vert_in.vert_id) + cache_start;

    float3 blend_base =
        (abs(frame - frame_current) == 0) ?
            theme.colors.current_frame.rgb :
            theme.colors.background.rgb; /* "bleed" CFRAME color to ease color blending */
    bool use_custom_color = custom_color_pre.x >= 0.0f;

    if (frame < frame_current) {
      vert_out.color.rgb = use_custom_color ? custom_color_pre : theme.colors.before_frame.rgb;
    }
    else if (frame > frame_current) {
      vert_out.color.rgb = use_custom_color ? custom_color_post : theme.colors.after_frame.rgb;
    }
    else /* if (frame == frame_current) */ {
      vert_out.color.rgb = use_custom_color ? theme.colors.current_frame.rgb : blend_base;
    }
    vert_out.color.a = 1.0f;

    return vert_out;
  }

  struct GeomOut {
    float4 gpu_position;
    float4 color;
    float3 ws_P;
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

    if (out_strip_index != strip_index) {
      return;
    }

    out_geom = geom_out;
  }

  void geometry_main(ViewMatrices view,
                     VertOut geom_in[2],
                     uint out_vertex_id,
                     uint out_primitive_id,
                     uint /*out_invocation_id*/,
                     GeomOut &out_geom) const
  {
    const UniformData &theme = uni.uniform_buf;

    float2 ss_P0 = geom_in[0].ss_P;
    float2 ss_P1 = geom_in[1].ss_P;

    float2 edge_dir = orthogonal(normalize(ss_P1 - ss_P0 + 1e-8f)) *
                      uni.uniform_buf.size_viewport_inv;

    bool is_persp = (view.winmat[3][3] == 0.0f);
    float line_size = float(line_thickness) * theme.sizes.pixel;

    GeomOut geom_out;

    float2 t0 = edge_dir * (line_size * (is_persp ? geom_in[0].hs_P.w : 1.0f));
    geom_out.gpu_position = geom_in[0].hs_P + float4(t0, 0.0f, 0.0f);
    geom_out.color = geom_in[0].color;
    geom_out.ws_P = geom_in[0].ws_P;
    strip_EmitVertex(0, out_vertex_id, out_primitive_id, geom_out, out_geom);

    geom_out.gpu_position = geom_in[0].hs_P - float4(t0, 0.0f, 0.0f);
    strip_EmitVertex(1, out_vertex_id, out_primitive_id, geom_out, out_geom);

    float2 t1 = edge_dir * (line_size * (is_persp ? geom_in[1].hs_P.w : 1.0f));
    geom_out.gpu_position = geom_in[1].hs_P + float4(t1, 0.0f, 0.0f);
    geom_out.ws_P = geom_in[1].ws_P;
    geom_out.color = geom_in[1].color;
    strip_EmitVertex(2, out_vertex_id, out_primitive_id, geom_out, out_geom);

    geom_out.gpu_position = geom_in[1].hs_P - float4(t1, 0.0f, 0.0f);
    strip_EmitVertex(3, out_vertex_id, out_primitive_id, geom_out, out_geom);
  }
};

[[vertex]]
void vert_main([[resource_table]] const Lines &srt,
               [[instance_index]] const int inst_index,
               [[vertex_id]] const int vert_id,
               [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
               [[out]] VertOutSmooth &v_out,
               [[position]] float4 &out_pos)
{
  /* Point list primitive. */
  constexpr uint input_primitive_vertex_count = 1u;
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

  const ViewMatrices view = srt.views.get(0);

  /* Read current and next point. */
  Lines::VertIn vert_in[2];
  vert_in[0] = srt.input_assembly(in_primitive_first_vertex + 0u);
  vert_in[1] = srt.input_assembly(in_primitive_first_vertex + 1u);

  Lines::VertOut vert_out[2];
  vert_out[0] = srt.vertex_main(view, vert_in[0]);
  vert_out[1] = srt.vertex_main(view, vert_in[1]);

  /* Discard by default. */
  Lines::GeomOut geom = {.gpu_position = float4(NAN_FLT)};
  srt.geometry_main(view, vert_out, out_vertex_id, out_primitive_id, out_invocation_id, geom);

  out_pos = geom.gpu_position;
  v_out.final_color = geom.color;
  v_out.edge_pos = v_out.edge_start = float2(0.0f);

  if (srt.clip.constants.use_clipping) [[static_branch]] {
    srt.clip.set_clipping_distances(geom.ws_P,
                                    clip_distances[0],
                                    clip_distances[1],
                                    clip_distances[2],
                                    clip_distances[3],
                                    clip_distances[4],
                                    clip_distances[5]);
  }
}

}  // namespace line

namespace point {

struct VertIn {
  [[attribute(0)]] float3 pos;
  [[attribute(1)]] int flag;
};

struct Points {
  [[push_constant]] int4 mpath_point_settings;
  [[push_constant]] bool show_key_frames;
  [[push_constant]] float3 custom_color_pre;
  [[push_constant]] float3 custom_color_post;
  [[push_constant]] float4x4 camera_object_persinv;
};

[[vertex]]
void vert_main([[resource_table]] const Points &srt,
               [[resource_table]] Uniform uni,
               [[resource_table]] Clipping clip,
               [[resource_table]] draw::View views,
               [[instance_index]] const int inst_index,
               [[vertex_id]] const int vert_id,
               [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
               [[in]] const VertIn &v_in,
               [[out]] VertOut &v_out,
               [[point_size]] float &out_pt_size,
               [[position]] float4 &out_pos)
{
  const ViewMatrices view = views.get(0);
  const UniformData &theme = uni.uniform_buf;

  int pt_size = srt.mpath_point_settings.x;
  int frameCurrent = srt.mpath_point_settings.y;
  int cacheStart = srt.mpath_point_settings.z;
  int stepSize = srt.mpath_point_settings.w;

  float3 ws_P = project_point(srt.camera_object_persinv, v_in.pos);
  out_pos = view.point_world_to_homogenous(ws_P);
  out_pt_size = float(pt_size + 2);

  int frame = vert_id + cacheStart;
  bool use_custom_color = srt.custom_color_pre.x >= 0.0f;
  v_out.final_color = (use_custom_color) ? float4(srt.custom_color_pre, 1.0f) : theme.colors.vert;

  /* Bias to reduce z fighting with the path */
  out_pos.z -= 1e-4f;

  if (vert_id % stepSize == 0) {
    out_pt_size = float(pt_size) + 4;
  }

  /* Draw special dot where the current frame is. */
  if (frame == frameCurrent) {
    out_pt_size = float(pt_size + 8);
    v_out.final_color = theme.colors.current_frame;
    /* Bias more to get these on top of keyframes */
    out_pos.z -= 1e-4f;
  }
  else if (frame < frameCurrent) {
    if (use_custom_color) {
      v_out.final_color = float4(srt.custom_color_pre, 1.0f);
    }
  }
  else {
    /* frame > frameCurrent */
    if (use_custom_color) {
      v_out.final_color = float4(srt.custom_color_post, 1.0f);
    }
  }

  if (srt.show_key_frames) {
    /* Overrides the color to highlight points that are keyframes. */
    if ((uint(v_in.flag) & MOTIONPATH_VERT_KEY) != 0u) {
      out_pt_size = float(pt_size + 5);
      v_out.final_color = theme.colors.vert_select;
      /* Bias more to get these on top of regular points */
      out_pos.z -= 1e-4f;
    }
  }

  out_pt_size *= theme.sizes.pixel;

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

}  // namespace point

}  // namespace overlay::motion_path

namespace overlay {

PipelineGraphic motion_path_line(motion_path::line::vert_main,
                                 wire_frag_smooth_no_aa,
                                 ClippingConstant{.use_clipping = false},
                                 draw::SelectConstant{.selectable = false});
PipelineGraphic motion_path_line_clipped(motion_path::line::vert_main,
                                         wire_frag_smooth_no_aa,
                                         ClippingConstant{.use_clipping = true},
                                         draw::SelectConstant{.selectable = false});

PipelineGraphic motion_path_point(motion_path::point::vert_main,
                                  point_frag,
                                  ClippingConstant{.use_clipping = false},
                                  draw::SelectConstant{.selectable = false});
PipelineGraphic motion_path_point_clipped(motion_path::point::vert_main,
                                          point_frag,
                                          ClippingConstant{.use_clipping = true},
                                          draw::SelectConstant{.selectable = false});

}  // namespace overlay
