/* SPDX-FileCopyrightText: 2021-2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_colormanagement.bsl.hh"
#include "draw_view.bsl.hh"
#include "overlay_common.bsl.hh"

namespace overlay::edit_uv::image {

struct VertIn {
  [[attribute(0)]] float3 pos;
};

struct VertOut {
  [[smooth]] float2 uvs;
};

struct Resources {
  [[sampler(0)]] sampler2D img_tx;

  [[push_constant]] bool img_premultiplied;
  [[push_constant]] bool img_alpha_blend;

  [[push_constant]] float4 color;
  [[push_constant]] float2 brush_offset;
  [[push_constant]] float2 brush_scale;
};

[[vertex]]
void vert_main([[resource_table]] const Resources &srt,
               [[resource_table]] const draw::View &views,
               [[in]] const VertIn &v_in,
               [[out]] VertOut &v_out,
               [[position]] float4 &out_pos)
{
  ViewMatrices view = views.get(0);
  /* `pos` contains the coordinates of a quad (-1..1). but we need the coordinates of an image
   * plane (0..1) */
  float3 image_pos = v_in.pos * 0.5f + 0.5f;
  float3 P = float3(image_pos.xy * srt.brush_scale + srt.brush_offset, 0.0f);
  out_pos = view.point_world_to_homogenous(P);
  v_out.uvs = image_pos.xy;
}

[[fragment]]
void stencil_frag([[resource_table]] const Resources &srt,
                  [[in]] const VertOut &v_out,
                  [[out]] FragOut &frag_out)
{
  frag_out.color = texture_read_as_linearrgb(srt.img_tx, true, saturate(v_out.uvs));
  frag_out.color *= srt.color;
  /* Pre-multiplied blending. */
  frag_out.color.rgb *= frag_out.color.a;
  frag_out.line_output = float4(0.0f);
}

struct Mask {
  [[push_constant]] float opacity;
};

[[fragment]]
void mask_frag([[resource_table]] const Resources &srt,
               [[resource_table]] const Mask &msk,
               [[in]] const VertOut &v_out,
               [[out]] FragOut &frag_out)
{
  float mask_value = texture_read_as_linearrgb(srt.img_tx, true, saturate(v_out.uvs)).r;
  mask_value = mix(1.0f, mask_value, msk.opacity);

  frag_out.color = float4(mask_value, mask_value, mask_value, 1.0f);
  frag_out.color *= srt.color;
  frag_out.line_output = float4(0.0f);
}

}  // namespace overlay::edit_uv::image

namespace overlay {
PipelineGraphic edit_uv_stencil_image(edit_uv::image::vert_main, edit_uv::image::stencil_frag);
PipelineGraphic edit_uv_mask_image(edit_uv::image::vert_main, edit_uv::image::mask_frag);
}  // namespace overlay
