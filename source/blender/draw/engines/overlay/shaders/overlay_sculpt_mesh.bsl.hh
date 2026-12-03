/* SPDX-FileCopyrightText: 2020-2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_model.bsl.hh"
#include "draw_view.bsl.hh"
#include "overlay_common.bsl.hh"

namespace overlay::sculpt_mesh::mask {

struct VertIn {
  [[attribute(0)]] float3 pos;
  [[attribute(1)]] float3 fset;
  [[attribute(2)]] float msk;
};

struct VertOut {
  [[flat]] float3 faceset_color;
  [[smooth]] float mask_color;
};

struct Resources {
  [[push_constant]] float mask_opacity;
  [[push_constant]] float face_sets_opacity;
};

[[vertex]]
void vert_main([[resource_table]] const Resources &srt,
               [[resource_table]] const Uniform &uni,
               [[resource_table]] const Clipping &clip,
               [[resource_table]] const draw::Model &models,
               [[resource_table]] const draw::View &views,
               [[resource_table]] const draw::Resource &resources,
               [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
               [[instance_index]] const int inst_index,
               [[in]] const VertIn &v_in,
               [[out]] VertOut &v_out,
               [[position]] float4 &out_pos)
{
  const uint resource_id = resources.get(inst_index).resource_id<1>();
  const ObjectMatrices model = models.get(resource_id);
  const ViewMatrices view = views.get(0);

  float3 world_pos = model.point_object_to_world(v_in.pos);
  out_pos = view.point_world_to_homogenous(world_pos);

  v_out.faceset_color = mix(float3(1.0f), v_in.fset, srt.face_sets_opacity);
  v_out.mask_color = 1.0f - (v_in.msk * srt.mask_opacity);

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

[[fragment]]
void frag_main([[in]] const VertOut &v_out, [[out]] FragOut &frag_out)
{
  frag_out.color = float4(v_out.faceset_color * v_out.mask_color, 1.0f);
  frag_out.line_output = float4(0.0f);
}

}  // namespace overlay::sculpt_mesh::mask

namespace overlay {

PipelineGraphic sculpt_mask(sculpt_mesh::mask::vert_main,
                            sculpt_mesh::mask::frag_main,
                            ClippingConstant{.use_clipping = false});
PipelineGraphic sculpt_mask_clipped(sculpt_mesh::mask::vert_main,
                                    sculpt_mesh::mask::frag_main,
                                    ClippingConstant{.use_clipping = true});

}  // namespace overlay
