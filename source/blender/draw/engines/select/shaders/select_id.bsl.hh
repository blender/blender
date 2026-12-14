/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw_engine
 */

#pragma once

#include "draw_model.bsl.hh"
#include "draw_view.bsl.hh"
#include "gpu_shader_fullscreen.bsl.hh"
#include "overlay_common.bsl.hh"

namespace select::edit_mesh {

struct Constants {
  /**
   * When false, the select id of each vertex is computed from its index in the batch plus a per
   * element type offset. Otherwise, the same id (usually zero) is used for the whole draw, which
   * is used for geometry that is not selectable (occlusion or depth only passes).
   */
  [[compilation_constant]] bool uniform_id;
};

struct Resources {
  [[resource_table]] Constants constants;

  [[resource_table]] overlay::Clipping clip;
  [[resource_table]] draw::View views;
  [[resource_table]] draw::Model models;
  [[resource_table]] draw::Resource resources;

  [[push_constant]] float vertex_size;
  [[push_constant, condition(uniform_id)]] int select_id;
  [[push_constant, condition(!uniform_id)]] int offset;
  [[push_constant]] float retopology_offset;
};

struct VertIn {
  [[attribute(0)]] float3 pos;
};

struct VertIndex {
  [[attribute(1)]] int index;
};

struct VertOut {
  [[flat]] int select_id;
};

struct FragOut {
  [[frag_color(0)]] uint frag_color;
};

[[vertex]]
void vert_main([[resource_table]] const Resources &srt,
               [[instance_index]] const int inst_index,
               [[in]] const VertIn &v_in,
               [[in, condition(!uniform_id)]] const VertIndex &v_id,
               [[out]] VertOut &v_out,
               [[point_size]] float &out_point_size,
               [[clip_distance, condition(use_clipping)]] float (&clip_distances)[6],
               [[position]] float4 &out_pos)
{
  if (srt.constants.uniform_id) [[static_branch]] {
    v_out.select_id = srt.select_id;
  }
  else {
    v_out.select_id = srt.offset + v_id.index;
  }

  ObjectMatrices model = srt.models.get(srt.resources.get(inst_index).resource_id<1>());
  ViewMatrices view = srt.views.get(0);

  float3 world_pos = model.point_object_to_world(v_in.pos);
  float3 view_pos = view.point_world_to_view(world_pos);
  out_pos = view.point_view_to_homogenous(view_pos);
  out_point_size = srt.vertex_size;

  /* Offset Z position for retopology selection occlusion. */
  out_pos.z += overlay::get_homogenous_z_offset(
      view.winmat, view_pos.z, out_pos.w, srt.retopology_offset);

  if (srt.clip.constants.use_clipping) [[static_branch]] {
    srt.clip.set_clipping_distances(world_pos,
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
  frag_out.frag_color = floatBitsToUint(intBitsToFloat(v_out.select_id));
}

namespace debug {

struct Resources {
  [[sampler(0)]] usampler2D image;
};

struct VertOut {
  [[smooth]] float2 screen_uv;
};

struct FragOut {
  [[frag_color(0)]] float4 color;
};

[[vertex]]
void fullscreen_vert([[vertex_id]] const int vert_id,
                     [[position]] float4 &out_position,
                     [[out]] VertOut &v_out)
{
  fullscreen_vertex(vert_id, out_position, v_out.screen_uv);
}

/**
 * Output a color code for each selectable element, easing debugging of the select id buffer.
 */
[[fragment]]
void frag_main([[resource_table]] const Resources &srt,
               [[in]] const VertOut &v_out,
               [[out]] FragOut &frag_out)
{
  uint px = texture(srt.image, v_out.screen_uv).r;
  frag_out.color = float4(1.0f, 1.0f, 1.0f, 0.0f);
  if (px != 0u) {
    frag_out.color.a = 1.0f;
    px &= 0x3Fu;
    frag_out.color.r = ((px >> 0) & 0x3u) / float(0x3u);
    frag_out.color.g = ((px >> 2) & 0x3u) / float(0x3u);
    frag_out.color.b = ((px >> 4) & 0x3u) / float(0x3u);
  }
}

}  // namespace debug

}  // namespace select::edit_mesh

/* clang-format off */
PipelineGraphic select_id_flat(        select::edit_mesh::vert_main, select::edit_mesh::frag_main, select::edit_mesh::Constants{.uniform_id = false}, overlay::ClippingConstant{.use_clipping = false});
PipelineGraphic select_id_flat_clipped(select::edit_mesh::vert_main, select::edit_mesh::frag_main, select::edit_mesh::Constants{.uniform_id = false}, overlay::ClippingConstant{.use_clipping = true});
PipelineGraphic select_id_uniform(       select::edit_mesh::vert_main, select::edit_mesh::frag_main, select::edit_mesh::Constants{.uniform_id = true}, overlay::ClippingConstant{.use_clipping = false});
PipelineGraphic select_id_uniform_clipped(select::edit_mesh::vert_main, select::edit_mesh::frag_main, select::edit_mesh::Constants{.uniform_id = true}, overlay::ClippingConstant{.use_clipping = true});

PipelineGraphic select_debug_fullscreen(select::edit_mesh::debug::fullscreen_vert, select::edit_mesh::debug::frag_main);
/* clang-format on */
