/* SPDX-FileCopyrightText: 2020-2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_view.bsl.hh"
#include "overlay_common.bsl.hh"

namespace overlay::edit_uv::border {

struct VertIn {
  [[attribute(0)]] float3 pos;
};

struct Resources {
  [[push_constant]] float4 color;
  [[push_constant]] float3 tile_scale;
  [[push_constant]] float3 tile_pos;
};

[[vertex]]
void vert_main([[resource_table]] const Resources &srt,
               [[resource_table]] const Uniform &uni,
               [[resource_table]] const draw::View &views,
               [[in]] const VertIn &v_in,
               [[out]] VertOut &v_out,
               [[position]] float4 &out_pos)
{
  ViewMatrices view = views.get(0);
  /* `pos` contains the coordinates of a quad (-1..1). but we need the coordinates of an image
   * plane (0..1) */
  float3 image_pos = v_in.pos * 0.5f + 0.5f;
  out_pos = view.point_world_to_homogenous(srt.tile_scale * image_pos + srt.tile_pos);

  v_out.final_color = srt.color;
  v_out.edge_start = v_out.edge_pos = ((out_pos.xy / out_pos.w) * 0.5f + 0.5f) *
                                      uni.uniform_buf.size_viewport;
}

}  // namespace overlay::edit_uv::border

namespace overlay {
PipelineGraphic image_border(edit_uv::border::vert_main,
                             wire_frag_no_aa,
                             draw::SelectConstant{.selectable = false});

}  // namespace overlay
