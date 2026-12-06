/* SPDX-FileCopyrightText: 2017-2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_colormanagement.bsl.hh"
#include "draw_model.bsl.hh"
#include "draw_view.bsl.hh"
#include "overlay_common.bsl.hh"

namespace overlay::paint::texture {

struct VertIn {
  [[attribute(0)]] float3 pos;
  [[attribute(1)]] float2 mu; /* Masking uv map. */
};

struct VertOut {
  [[smooth]] float2 uv;
};

struct Resources {
  [[push_constant]] float3 mask_color;
  [[push_constant]] float opacity; /* `1.0f` by default. */
  [[push_constant]] bool mask_invert_stencil;
  [[push_constant]] bool mask_image_premultiplied;

  [[sampler(0)]] sampler2D mask_image;
};

/**
 * Used in Texture Paint mode for the Stencil Image Masking.
 */
[[vertex]] void vert_main([[resource_table]] const draw::Resource &resources,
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

  float3 world_pos = obj.point_object_to_world(v_in.pos);
  out_pos = view.point_world_to_homogenous(world_pos);

  v_out.uv = v_in.mu;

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
void frag_main([[resource_table]] const Resources &srt,
               [[in]] const VertOut &v_out,
               [[out]] FragOut &frag_out)
{
  float4 mask = texture_read_as_srgb(srt.mask_image, srt.mask_image_premultiplied, v_out.uv);
  mask.a = 1.0f;

  if (srt.mask_invert_stencil) {
    mask.rgb = 1.0f - mask.rgb;
  }
  float mask_step = smoothstep(0.0f, 3.0f, mask.r + mask.g + mask.b);
  mask.rgb *= srt.mask_color;
  mask.a = mask_step * srt.opacity;

  frag_out.color = mask;
  frag_out.line_output = float4(0.0f);
}

}  // namespace overlay::paint::texture

namespace overlay {

PipelineGraphic paint_texture(paint::texture::vert_main,
                              paint::texture::frag_main,
                              ClippingConstant{.use_clipping = false});
PipelineGraphic paint_texture_clipped(paint::texture::vert_main,
                                      paint::texture::frag_main,
                                      ClippingConstant{.use_clipping = true});

}  // namespace overlay
