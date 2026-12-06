/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_model.bsl.hh"
#include "draw_view.bsl.hh"
#include "overlay_common.bsl.hh"

/* Legacy particle system. */
namespace overlay::edit_ptcloud {

struct VertIn {
  [[attribute(0)]] float4 pos_rad;
};

struct Resources {
  [[push_constant]] bool use_weight;
  [[push_constant]] bool skip_unselected;
};

[[vertex]]
void vert_main([[resource_table]] const Resources &srt,
               [[resource_table]] const Uniform uni,
               [[resource_table]] const Clipping clip,
               [[resource_table]] const draw::View views,
               [[resource_table]] const draw::Model models,
               [[resource_table]] const draw::Resource resources,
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

  float radius = v_in.pos_rad.w;

  float3 world_pos = model.point_object_to_world(v_in.pos_rad.xyz);
  float3 V = view.world_incident_vector(world_pos);

  /* Offset the position so the selection point is always
   * drawn in from of the point, regardless of the radius. */
  world_pos += V * radius;

  out_pos = view.point_world_to_homogenous(world_pos);
  /* Small offset in Z for depth precision. */
  out_pos.z -= 3e-4f;

  v_out.edge_start = v_out.edge_pos = ((out_pos.xy / out_pos.w) * 0.5f + 0.5f) *
                                      uni.uniform_buf.size_viewport;
  v_out.final_color = theme.colors.vert_select;

  out_point_size = theme.sizes.vert * 2.0f;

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

}  // namespace overlay::edit_ptcloud

namespace overlay {

/* clang-format off */
PipelineGraphic edit_pointcloud(        edit_ptcloud::vert_main, point_frag, ClippingConstant{.use_clipping = false}, draw::SelectConstant{.selectable = false});
PipelineGraphic edit_pointcloud_clipped(edit_ptcloud::vert_main, point_frag, ClippingConstant{.use_clipping = true},  draw::SelectConstant{.selectable = false});
/* clang-format on */

}  // namespace overlay
