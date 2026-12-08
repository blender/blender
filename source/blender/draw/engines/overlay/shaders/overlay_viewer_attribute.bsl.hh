/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_curves.bsl.hh"
#include "draw_pointcloud.bsl.hh"
#include "draw_view.bsl.hh"
#include "overlay_common.bsl.hh"

#if defined(GPU_NVIDIA) && defined(GPU_OPENGL)
/* WORKAROUND: Fix legacy driver compiler issue (see #148472). */
#  define const
#endif

namespace overlay::viewer_attribute {

struct VertIn {
  [[attribute(0)]] float3 pos;
  [[attribute(1)]] float4 attribute_value;
};

enum GeometryType : int {
  MESH = 0,
  CURVES = 1,
  POINTCLOUD = 2,
};

struct Resources {
  [[compilation_constant]] const int object_type;

  [[push_constant]] float opacity;

  [[sampler(2), condition(object_type == CURVES)]] samplerBuffer color_tx;
  [[push_constant, condition(object_type == CURVES)]] bool is_point_domain;

  [[sampler(3), condition(object_type == POINTCLOUD)]] samplerBuffer attribute_tx;
};

[[vertex]]
void vert_main([[resource_table]] const Resources &srt,
               [[resource_table]] const Uniform &uni,
               [[resource_table, condition(!selectable)]] draw::Resource &resources,
               [[resource_table, condition(selectable)]] draw::ResourceCustomID &resources_with_id,
               [[resource_table, condition(selectable)]] const draw::Select &sel,
               [[resource_table]] const draw::Model &models,
               [[resource_table]] const draw::Infos &infos,
               [[resource_table]] const draw::View &views,
               [[in, condition(object_type == MESH)]] const VertIn &v_in,
               [[resource_table, condition(object_type == CURVES)]] draw::Curves &curves,
               [[resource_table, condition(object_type == POINTCLOUD)]] draw::PointCloud &pt_cloud,
               [[resource_table]] const Clipping &clip,
               [[instance_index]] const int inst_index,
               [[vertex_id]] const int vert_id,
               [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
               [[out, condition(selectable)]] draw::SelectOut &sel_out,
               [[out]] VertOutSmooth &v_out,
               [[position]] float4 &out_pos)
{
  uint resource_id;
  if (sel.consts.selectable) [[static_branch]] {
    sel_out.select_id = resources_with_id.get_custom_id(inst_index);
    resource_id = resources_with_id.get(inst_index).resource_id<1>();
  }
  else {
    resource_id = resources.get(inst_index).resource_id<1>();
  }

  const ObjectMatrices obj = models.get(resource_id);
  const ObjectInfos info = infos.get(resource_id);
  const ViewMatrices view = views.get(0);

  float3 world_pos;
  float4 color;
  if (srt.object_type == MESH) [[static_branch]] {
    world_pos = obj.point_object_to_world(v_in.pos);
    color = v_in.attribute_value;
  }
  else if (srt.object_type == CURVES) [[static_branch]] {
    const draw::curves::Point ls_pt = curves.point_get(uint(vert_id));
    draw::curves::Point ws_pt = curves.object_to_world(ls_pt, obj.model);

    const draw::curves::ShapePoint pt = curves.shape_point_get(
        ws_pt, view.world_incident_vector(ws_pt.P));
    world_pos = pt.P;
    color = texelFetch(srt.color_tx, srt.is_point_domain ? ws_pt.point_id : ws_pt.curve_id);
  }
  else if (srt.object_type == POINTCLOUD) [[static_branch]] {
    const draw::pointcloud::Point ls_pt = pt_cloud.point_get(uint(vert_id));
    const draw::pointcloud::Point ws_pt = draw::pointcloud::object_to_world(ls_pt, obj.model);
    const draw::pointcloud::ShapePoint pt = draw::pointcloud::shape_point_get(
        ws_pt, view.world_incident_vector(ws_pt.P), view.up(), info.flag);

    world_pos = pt.P;
    color = texelFetch(srt.attribute_tx, ws_pt.point_id);
  }

  color.a *= srt.opacity;

  v_out.final_color = color;
  v_out.edge_start = v_out.edge_pos = float2(0.0f);

  out_pos = view.point_world_to_homogenous(world_pos);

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

/* clang-format off */
PipelineGraphic mesh(        vert_main, wire_frag_smooth_no_aa, Resources{.object_type = MESH}, ClippingConstant{.use_clipping = false}, draw::SelectConstant{.selectable = false});
PipelineGraphic mesh_clipped(vert_main, wire_frag_smooth_no_aa, Resources{.object_type = MESH}, ClippingConstant{.use_clipping = true }, draw::SelectConstant{.selectable = false});

PipelineGraphic pointcloud(        vert_main, wire_frag_smooth_no_aa, Resources{.object_type = POINTCLOUD}, ClippingConstant{.use_clipping = false}, draw::SelectConstant{.selectable = false});
PipelineGraphic pointcloud_clipped(vert_main, wire_frag_smooth_no_aa, Resources{.object_type = POINTCLOUD}, ClippingConstant{.use_clipping = true }, draw::SelectConstant{.selectable = false});

PipelineGraphic curves(        vert_main, wire_frag_smooth_no_aa, Resources{.object_type = CURVES}, ClippingConstant{.use_clipping = false}, draw::SelectConstant{.selectable = false});
PipelineGraphic curves_clipped(vert_main, wire_frag_smooth_no_aa, Resources{.object_type = CURVES}, ClippingConstant{.use_clipping = true }, draw::SelectConstant{.selectable = false});
/* clang-format on */

}  // namespace overlay::viewer_attribute
