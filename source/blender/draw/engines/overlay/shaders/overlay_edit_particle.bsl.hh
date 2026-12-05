/* SPDX-FileCopyrightText: 2017-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_model.bsl.hh"
#include "draw_view.bsl.hh"
#include "overlay_common.bsl.hh"

/* Legacy particle system. */
namespace overlay::edit_particle {

struct VertIn {
  [[attribute(0)]] float3 pos;
  [[attribute(1)]] float selection;
};

struct Resources {
  [[compilation_constant]] bool is_point;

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
               [[resource_table]] const WeightMap &weight_map,
               [[instance_index]] const int inst_index,
               [[in]] const VertIn &v_in,
               [[out, condition(is_point)]] VertOut &v_out,
               [[out, condition(!is_point)]] VertOutSmooth &v_out_smooth,
               [[point_size, condition(is_point)]] float &out_point_size,
               [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
               [[position]] float4 &out_pos)
{
  const UniformData &theme = uni.uniform_buf;

  uint id = resources.get(inst_index).resource_id<1>();
  ObjectMatrices model = models.get(id);
  ViewMatrices view = views.get(0);

  float3 world_pos = model.point_object_to_world(v_in.pos);

  out_pos = view.point_world_to_homogenous(world_pos);

  float4 color;
  if (srt.use_weight) {
    color = float4(weight_map.weight_to_rgb(v_in.selection), 1.0f);
  }
  else if (srt.is_point) {
    color = mix(theme.colors.vert, theme.colors.vert_select, v_in.selection);
  }
  else {
    color = mix(theme.colors.wire_edit, theme.colors.vert_select, v_in.selection);
  }

  const float2 edge_start = ((out_pos.xy / out_pos.w) * 0.5f + 0.5f) *
                            uni.uniform_buf.size_viewport;

  if (srt.is_point) [[static_branch]] {
    v_out.edge_start = v_out.edge_pos = edge_start;
    v_out.final_color = color;
  }
  else {
    v_out_smooth.edge_start = v_out_smooth.edge_pos = edge_start;
    v_out_smooth.final_color = color;
  }

  if (srt.is_point) [[static_branch]] {
    out_point_size = theme.sizes.vert * 2.0f;
  }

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

}  // namespace overlay::edit_particle

namespace overlay {

/* clang-format off */
PipelineGraphic edit_particle_legacy_point(        edit_particle::vert_main, point_frag, edit_particle::Resources{.is_point = true}, ClippingConstant{.use_clipping = false}, draw::SelectConstant{.selectable = false});
PipelineGraphic edit_particle_legacy_point_clipped(edit_particle::vert_main, point_frag, edit_particle::Resources{.is_point = true}, ClippingConstant{.use_clipping = true}, draw::SelectConstant{.selectable = false});

PipelineGraphic edit_particle_legacy_strand(        edit_particle::vert_main, wire_frag_smooth, edit_particle::Resources{.is_point = false}, ClippingConstant{.use_clipping = false}, draw::SelectConstant{.selectable = false});
PipelineGraphic edit_particle_legacy_strand_clipped(edit_particle::vert_main, wire_frag_smooth, edit_particle::Resources{.is_point = false}, ClippingConstant{.use_clipping = true}, draw::SelectConstant{.selectable = false});
/* clang-format on */

}  // namespace overlay
