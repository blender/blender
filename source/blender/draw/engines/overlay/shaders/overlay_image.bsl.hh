/* SPDX-FileCopyrightText: 2019-2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_colormanagement.bsl.hh"
#include "draw_model.bsl.hh"
#include "draw_view.bsl.hh"
#include "overlay_common.bsl.hh"
#include "select_lib.bsl.hh"

namespace overlay::image {

struct VertIn {
  [[attribute(0)]] float3 pos;
};

struct VertOut {
  [[smooth]] float2 uvs;
};

struct Resources {
  [[push_constant]] bool depth_set;
  [[push_constant]] bool is_camera_background;
  [[push_constant]] bool img_premultiplied;
  [[push_constant]] bool img_alpha_blend;
  [[push_constant]] float4 ucolor;

  [[push_constant]] float4x4 winmat;

  [[sampler(0)]] sampler2D img_tx;
};

[[vertex]]
void vert_main([[resource_table]] const Resources &srt,
               [[resource_table, condition(!selectable)]] draw::Resource &resources,
               [[resource_table, condition(selectable)]] draw::ResourceCustomID &resources_with_id,
               [[resource_table, condition(selectable)]] const draw::Select &sel,
               [[resource_table]] const draw::Model &models,
               [[resource_table]] const draw::View &views,
               [[resource_table]] const Clipping &clip,
               [[instance_index]] const int inst_index,
               [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
               [[in]] const VertIn &v_in,
               [[out, condition(selectable)]] draw::SelectOut &sel_out,
               [[out]] VertOut &v_out,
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
  const ViewMatrices view = views.get(0);

  float3 world_pos = obj.point_object_to_world(v_in.pos);
  if (srt.is_camera_background) {
    /* Model matrix converts to view position to avoid jittering (see #91398). */
    out_pos = srt.winmat * float4(world_pos, 1.0f);
  }
  else {
    out_pos = srt.winmat * (view.viewmat * float4(world_pos, 1.0f));
  }

  if (srt.depth_set) {
    /* Result in a position at 1.0 (far plane). Small epsilon to avoid precision issue.
     * This mimics the effect of infinite projection matrix
     * (see http://www.terathon.com/gdc07_lengyel.pdf). */
    out_pos.z = out_pos.w - 2.4e-7f;
  }

  v_out.uvs = v_in.pos.xy * 0.5f + 0.5f;

  if (clip.constants.use_clipping) [[static_branch]] {
    if (!srt.is_camera_background && !srt.depth_set) {
      clip.set_clipping_distances(world_pos,
                                  clip_distances[0],
                                  clip_distances[1],
                                  clip_distances[2],
                                  clip_distances[3],
                                  clip_distances[4],
                                  clip_distances[5]);
    }
    else {
      /* Camera background images are not really part of the 3D space.
       * It makes no sense to apply clipping on them. */
      clip_distances[0] = 0.0f;
      clip_distances[1] = 0.0f;
      clip_distances[2] = 0.0f;
      clip_distances[3] = 0.0f;
      clip_distances[4] = 0.0f;
      clip_distances[5] = 0.0f;
    }
  }
}

[[fragment]]
void frag_main([[resource_table]] const Resources &srt,
               [[resource_table, condition(selectable)]] draw::Select &sel,
               [[frag_coord]] const float4 frag_co,
               [[in]] const VertOut &v_out,
               [[in, condition(selectable)]] const draw::SelectOut &sel_out,
               [[out]] FragOut &frag_out)
{
  float2 uvs_clamped = clamp(v_out.uvs, 0.0f, 1.0f);
  float4 tex_color;
  tex_color = texture_read_as_linearrgb(srt.img_tx, srt.img_premultiplied, uvs_clamped);

  frag_out.color = tex_color * srt.ucolor;

  if (!srt.img_alpha_blend) {
    /* Arbitrary discard anything below 5% opacity.
     * Note that this could be exposed to the User. */
    if (tex_color.a < 0.05f) {
      gpu_discard_fragment();
    }
    else {
      frag_out.color.a = 1.0f;
    }
  }

  /* Pre-multiplied blending. */
  frag_out.color.rgb *= frag_out.color.a;

  if (sel.consts.selectable) [[static_branch]] {
    sel.select_id_output(sel_out.select_id, frag_co);
  }
}

}  // namespace overlay::image

namespace overlay {

/* clang-format off */
PipelineGraphic image_plane(                   image::vert_main,image::frag_main, ClippingConstant{.use_clipping = false}, draw::SelectConstant{.selectable = false});
PipelineGraphic image_plane_clipped(           image::vert_main,image::frag_main, ClippingConstant{.use_clipping = true},  draw::SelectConstant{.selectable = false});
PipelineGraphic image_plane_selectable(        image::vert_main,image::frag_main, ClippingConstant{.use_clipping = false}, draw::SelectConstant{.selectable = true});
PipelineGraphic image_plane_selectable_clipped(image::vert_main,image::frag_main, ClippingConstant{.use_clipping = true},  draw::SelectConstant{.selectable = true});
/* clang-format on */

}  // namespace overlay
