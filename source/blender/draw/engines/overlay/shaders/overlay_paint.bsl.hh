/* SPDX-FileCopyrightText: 2016-2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_model.bsl.hh"
#include "draw_view.bsl.hh"
#include "overlay_common.bsl.hh"

namespace overlay::paint {

struct VertIn {
  [[attribute(0)]] float3 pos;
  [[attribute(1)]] int paint_overlay_flag;
};

/**
 * Used in face selection mode to display edges of selected faces in Weight, Vertex and Texture
 * paint modes.
 */
namespace wire {

struct Resources {
  [[push_constant]] bool use_select;
};

[[vertex]] void vert_main([[resource_table]] const Resources &srt,
                          [[resource_table]] const Uniform &uni,
                          [[resource_table]] const draw::Resource &resources,
                          [[resource_table]] const draw::Model &models,
                          [[resource_table]] const draw::View &views,
                          [[in]] const VertIn &v_in,
                          [[resource_table]] const Clipping &clip,
                          [[instance_index]] const int inst_index,
                          [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
                          [[out]] VertOut &v_out,
                          [[position]] float4 &out_pos)
{
  const UniformData &theme = uni.uniform_buf;

  const draw::ID id = resources.get(inst_index);
  const uint resource_id = id.resource_id<1>();
  const ViewMatrices view = views.get(0);
  const ObjectMatrices obj = models.get(resource_id);

  const float3 world_pos = obj.point_object_to_world(v_in.pos);

  const bool is_select = (v_in.paint_overlay_flag > 0) && srt.use_select;
  const bool is_hidden = (v_in.paint_overlay_flag < 0) && srt.use_select;

  if (is_hidden) {
    out_pos = float4(-2.0f, -2.0f, -2.0f, 1.0f);
  }
  else {
    /* Add offset in Z to avoid Z-fighting and render selected wires on top. */
    /* TODO: scale this bias using Z-near and Z-far range. */
    out_pos = view.point_world_to_homogenous(world_pos);
    out_pos.z -= is_select ? 2e-4f : 1e-4f;
  }

  if (srt.use_select) {
    v_out.final_color = is_select ? float4(1.0f) : theme.colors.wire;
  }
  else {
    /* Weight paint needs a light color to contrasts with dark weights. */
    v_out.final_color = float4(1.0f, 1.0f, 1.0f, 0.3f);
  }

  v_out.edge_pos = v_out.edge_start = ((out_pos.xy / out_pos.w) * 0.5f + 0.5f) *
                                      uni.uniform_buf.size_viewport;

  if (clip.constants.use_clipping) [[static_branch]] {
    clip.set_clipping_distances(world_pos,
                                clip_distances[0],
                                clip_distances[1],
                                clip_distances[2],
                                clip_distances[3],
                                clip_distances[4],
                                clip_distances[5]);
  }
}

}  // namespace wire

/**
 * Used for face selection mode in Weight, Vertex and Texture Paint.
 */
namespace face {

struct Resources {
  [[push_constant]] float4 ucolor;
};

[[vertex]] void vert_main([[resource_table]] const Resources &srt,
                          [[resource_table]] const Uniform &uni,
                          [[resource_table]] const draw::Resource &resources,
                          [[resource_table]] const draw::Model &models,
                          [[resource_table]] const draw::View &views,
                          [[in]] const VertIn &v_in,
                          [[resource_table]] const Clipping &clip,
                          [[instance_index]] const int inst_index,
                          [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
                          [[out]] VertOut &v_out,
                          [[position]] float4 &out_pos)
{
  const draw::ID id = resources.get(inst_index);
  const uint resource_id = id.resource_id<1>();
  const ViewMatrices view = views.get(0);
  const ObjectMatrices obj = models.get(resource_id);

  const float3 world_pos = obj.point_object_to_world(v_in.pos);

  const bool is_select = (v_in.paint_overlay_flag > 0);
  const bool is_hidden = (v_in.paint_overlay_flag < 0);

  if (is_hidden || is_select) {
    /* Don't draw faces that are selected. */
    out_pos = float4(-2.0f, -2.0f, -2.0f, 1.0f);
  }
  else {
    /* Add offset in Z to avoid Z-fighting and render selected wires on top. */
    /* TODO: scale this bias using Z-near and Z-far range. */
    out_pos = view.point_world_to_homogenous(world_pos);
#ifdef GPU_METAL
    /* Small bias to always be on top of the geom. */
    out_pos.z -= 5e-5f;
#endif
  }

  v_out.final_color = srt.ucolor;
  v_out.edge_pos = v_out.edge_start = float2(0.0f);

  if (clip.constants.use_clipping) [[static_branch]] {
    clip.set_clipping_distances(world_pos,
                                clip_distances[0],
                                clip_distances[1],
                                clip_distances[2],
                                clip_distances[3],
                                clip_distances[4],
                                clip_distances[5]);
  }
}

}  // namespace face

/**
 * Used for vertex selection mode in Weight and Vertex.
 */
namespace vert {

[[vertex]] void vert_main([[resource_table]] const Uniform &uni,
                          [[resource_table]] const draw::Resource &resources,
                          [[resource_table]] const draw::Model &models,
                          [[resource_table]] const draw::View &views,
                          [[in]] const VertIn &v_in,
                          [[resource_table]] const Clipping &clip,
                          [[instance_index]] const int inst_index,
                          [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
                          [[point_size]] float &out_pt_size,
                          [[out]] VertOut &v_out,
                          [[position]] float4 &out_pos)
{
  const UniformData &theme = uni.uniform_buf;

  const draw::ID id = resources.get(inst_index);
  const uint resource_id = id.resource_id<1>();
  const ViewMatrices view = views.get(0);
  const ObjectMatrices obj = models.get(resource_id);

  const float3 world_pos = obj.point_object_to_world(v_in.pos);

  const bool is_select = (v_in.paint_overlay_flag > 0);
  const bool is_hidden = (v_in.paint_overlay_flag < 0);

  if (is_hidden) {
    out_pos = float4(-2.0f, -2.0f, -2.0f, 1.0f);
  }
  else {
    /* Add offset in Z to avoid Z-fighting and render selected wires on top. */
    /* TODO: scale this bias using Z-near and Z-far range. */
    out_pos = view.point_world_to_homogenous(world_pos);
    out_pos.z -= is_select ? 2e-4f : 1e-4f;
  }

  v_out.final_color = (is_select) ? float4(1.0f) : theme.colors.wire;
  v_out.final_color.a = float(v_in.paint_overlay_flag);
  v_out.edge_pos = v_out.edge_start = float2(0.0f);

  out_pt_size = theme.sizes.vert * 2.0f;

  if (clip.constants.use_clipping) [[static_branch]] {
    clip.set_clipping_distances(world_pos,
                                clip_distances[0],
                                clip_distances[1],
                                clip_distances[2],
                                clip_distances[3],
                                clip_distances[4],
                                clip_distances[5]);
  }
}

}  // namespace vert

}  // namespace overlay::paint

namespace overlay {

PipelineGraphic paint_wire(paint::wire::vert_main,
                           wire_frag,
                           ClippingConstant{.use_clipping = false},
                           draw::SelectConstant{.selectable = false});
PipelineGraphic paint_wire_clipped(paint::wire::vert_main,
                                   wire_frag,
                                   ClippingConstant{.use_clipping = true},
                                   draw::SelectConstant{.selectable = false});

PipelineGraphic paint_face(paint::face::vert_main,
                           wire_frag_no_aa,
                           ClippingConstant{.use_clipping = false},
                           draw::SelectConstant{.selectable = false});
PipelineGraphic paint_face_clipped(paint::face::vert_main,
                                   wire_frag_no_aa,
                                   ClippingConstant{.use_clipping = true},
                                   draw::SelectConstant{.selectable = false});

PipelineGraphic paint_point(paint::vert::vert_main,
                            point_frag,
                            ClippingConstant{.use_clipping = false},
                            draw::SelectConstant{.selectable = false});
PipelineGraphic paint_point_clipped(paint::vert::vert_main,
                                    point_frag,
                                    ClippingConstant{.use_clipping = true},
                                    draw::SelectConstant{.selectable = false});

}  // namespace overlay
