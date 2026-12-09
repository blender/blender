/* SPDX-FileCopyrightText: 2017-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_curves.bsl.hh"
#include "draw_model.bsl.hh"
#include "draw_pointcloud.bsl.hh"
#include "draw_view.bsl.hh"
#include "overlay_common.bsl.hh"
#include "select_lib.bsl.hh"

namespace overlay::uniform {

struct VertIn {
  [[attribute(0)]] float3 pos;
};

struct Resources {
  [[push_constant]] float4 color;
};

[[vertex]]
void vert_main([[resource_table]] Resources &srt,
               [[resource_table]] draw::Resource &resources,
               [[resource_table]] const draw::Model &models,
               [[resource_table]] const draw::View &views,
               [[in]] const VertIn &v_in,
               [[out]] VertOut &v_out,
               [[resource_table]] const Clipping &clip,
               [[instance_index]] const int inst_index,
               [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
               [[position]] float4 &out_pos)
{
  uint resource_id = resources.get(inst_index).resource_id<1>();

  const ObjectMatrices obj = models.get(resource_id);
  const ViewMatrices view = views.get(0);

  float3 P = obj.point_object_to_world(v_in.pos);
  out_pos = view.point_world_to_homogenous(P);

  v_out.final_color = srt.color;
  /* Not used. But needs to be written. */
  v_out.edge_pos = v_out.edge_start = float2(0.0f);

  if (clip.constants.use_clipping) [[static_branch]] {
    clip.set_clipping_distances(P,
                                clip_distances[0],
                                clip_distances[1],
                                clip_distances[2],
                                clip_distances[3],
                                clip_distances[4],
                                clip_distances[5]);
  }
}
}  // namespace overlay::uniform

namespace overlay {

/* clang-format off */
PipelineGraphic uniform_color(        uniform::vert_main, wire_frag_no_aa, ClippingConstant{.use_clipping = false}, draw::SelectConstant{.selectable = false});
PipelineGraphic uniform_color_clipped(uniform::vert_main, wire_frag_no_aa, ClippingConstant{.use_clipping = true }, draw::SelectConstant{.selectable = false});
/* clang-format on */

}  // namespace overlay
