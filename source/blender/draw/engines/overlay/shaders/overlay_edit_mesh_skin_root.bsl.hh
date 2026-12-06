/* SPDX-FileCopyrightText: 2019-2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_model.bsl.hh"
#include "draw_view.bsl.hh"
#include "gpu_shader_math_constants.bsl.hh"
#include "overlay_common.bsl.hh"

namespace overlay::edit_mesh::skin_root {

struct VertIn {
  packed_float3 pos;
  float size;
};

struct Resources {
  /* Note: Bind position as it is the first attribute in the vertex format. */
  [[storage(0, read), frequency(GEOMETRY)]] VertIn (&local_pos)[];

  [[push_constant]] const int2 gpu_attr_0;
};

[[vertex]]
void vert_main([[resource_table]] const Resources &srt,
               [[resource_table]] const Uniform &uni,
               [[resource_table]] const Clipping &clip,
               [[resource_table]] const draw::View &views,
               [[resource_table]] const draw::Model &models,
               [[resource_table]] const draw::Resource &resources,
               [[instance_index]] const int inst_index,
               [[vertex_id]] const int in_vert_id,
               [[position]] float4 &out_pos,
               [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
               [[out]] VertOut &v_out)
{
  const UniformData &theme = uni.uniform_buf;

  const uint id = resources.get(inst_index).resource_id<1>();
  const ObjectMatrices model = models.get(id);
  const ViewMatrices view = views.get(0);

  const float3x3 imat = to_float3x3(model.model_inverse);
  const float3 right = normalize(imat * view.right());
  const float3 up = normalize(imat * view.up());

  /* Increment count. */
  const int circle_vert_count = 30;
  const int instance_id = in_vert_id / circle_vert_count;
  const int vert_id = in_vert_id % circle_vert_count;

  auto [lP, circle_size] = srt.local_pos[instance_id];

  const float theta = M_TAU * (float(vert_id) / float(circle_vert_count));
  const float3 circle_P = float3(cos(theta), 0.0f, sin(theta));
  v_out.final_color = theme.colors.skinroot;

  const float3 screen_pos = (right * circle_P.x + up * circle_P.z) * circle_size;
  const float3 world_pos = model.point_object_to_world(lP + screen_pos);
  out_pos = view.point_world_to_homogenous(world_pos);

  v_out.edge_start = v_out.edge_pos = ((out_pos.xy / out_pos.w) * 0.5f + 0.5f) *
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

}  // namespace overlay::edit_mesh::skin_root

namespace overlay {

/* clang-format off */
PipelineGraphic edit_mesh_skin_root(        edit_mesh::skin_root::vert_main, wire_frag, ClippingConstant{.use_clipping = false}, draw::SelectConstant{.selectable = false});
PipelineGraphic edit_mesh_skin_root_clipped(edit_mesh::skin_root::vert_main, wire_frag, ClippingConstant{.use_clipping = true},  draw::SelectConstant{.selectable = false});
/* clang-format on */

}  // namespace overlay
