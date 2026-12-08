/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_curves.bsl.hh"
#include "draw_model.bsl.hh"
#include "draw_view.bsl.hh"
#include "overlay_common.bsl.hh"

#if defined(GPU_NVIDIA) && defined(GPU_OPENGL)
/* WORKAROUND: Fix legacy driver compiler issue (see #148472). */
#  define const
#endif

namespace overlay::sculpt_curves {

namespace selection {

struct VertOut {
  [[smooth]] float mask_weight;
};

struct Resources {
  [[push_constant]] bool is_point_domain;
  [[push_constant]] float selection_opacity;

  [[sampler(2)]] samplerBuffer selection_tx;

  float retrieve_selection(const draw::curves::Point pt) const
  {
    if (is_point_domain) {
      return texelFetch(selection_tx, pt.point_id).r;
    }
    return texelFetch(selection_tx, pt.curve_id).r;
  }
};

[[vertex]]
void vert_main([[resource_table]] const Resources &srt,
               [[resource_table]] const Clipping &clip,
               [[resource_table]] const draw::Model &models,
               [[resource_table]] const draw::View &views,
               [[resource_table]] const draw::Curves &curves,
               [[resource_table]] const draw::Resource &resources,
               [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
               [[instance_index]] const int inst_index,
               [[vertex_id]] const int vert_id,
               [[out]] VertOut &v_out,
               [[position]] float4 &out_pos)
{
  const uint resource_id = resources.get(inst_index).resource_id<1>();
  const ObjectMatrices model = models.get(resource_id);
  const ViewMatrices view = views.get(0);

  const draw::curves::Point ls_pt = curves.point_get(uint(vert_id));
  const draw::curves::Point ws_pt = curves.object_to_world(ls_pt, model.model);
  float3 world_pos = curves.shape_point_get(ws_pt, view.world_incident_vector(ws_pt.P)).P;

  out_pos = view.point_world_to_homogenous(world_pos);

  v_out.mask_weight = 1.0f - (srt.selection_opacity -
                              srt.retrieve_selection(ws_pt) * srt.selection_opacity);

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
  frag_out.color = float4(float3(0.0f), 1.0f - v_out.mask_weight);
  frag_out.line_output = float4(0.0f);
}

}  // namespace selection

/* TODO(fclem): Does this needs its own shader? Seems too generic. */
namespace cage {

struct VertIn {
  [[attribute(0)]] float3 pos;
  [[attribute(1)]] float selection;
};

struct Resources {
  [[push_constant]] float opacity;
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
               [[out]] VertOutSmooth &v_out,
               [[position]] float4 &out_pos)
{
  const uint resource_id = resources.get(inst_index).resource_id<1>();
  const ObjectMatrices model = models.get(resource_id);
  const ViewMatrices view = views.get(0);

  float3 world_pos = model.point_object_to_world(v_in.pos);
  out_pos = view.point_world_to_homogenous(world_pos);
  /* Small bias to always be on top of the geom. */
  out_pos.z -= 1e-3f;

  v_out.final_color = float4(v_in.selection);
  v_out.final_color.a *= srt.opacity;

  /* Convert to screen position [0..sizeVp]. */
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

}  // namespace cage

}  // namespace overlay::sculpt_curves

namespace overlay {

PipelineGraphic sculpt_curves_selection(sculpt_curves::selection::vert_main,
                                        sculpt_curves::selection::frag_main,
                                        ClippingConstant{.use_clipping = false});
PipelineGraphic sculpt_curves_selection_clipped(sculpt_curves::selection::vert_main,
                                                sculpt_curves::selection::frag_main,
                                                ClippingConstant{.use_clipping = true});

PipelineGraphic sculpt_curves_cage(sculpt_curves::cage::vert_main,
                                   wire_frag_smooth,
                                   ClippingConstant{.use_clipping = false});
PipelineGraphic sculpt_curves_cage_clipped(sculpt_curves::cage::vert_main,
                                           wire_frag_smooth,
                                           ClippingConstant{.use_clipping = true});

}  // namespace overlay
