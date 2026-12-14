/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw_engine
 */

#pragma once

#include "draw_view.bsl.hh"

#include "gpu_shader_compat.hh"
#include "gpu_shader_fullscreen.bsl.hh"
#include "gpu_shader_math_matrix_transform.bsl.hh"
#include "gpu_shader_tiled_image_lookup.bsl.hh"
#include "gpu_shader_utildefines.bsl.hh"

#include "image_shader_shared.hh"

#define Z_DEPTH_BORDER 1.0f
#define Z_DEPTH_IMAGE 0.75f

namespace image {

struct VertIn {
  [[attribute(0)]] int2 pos;
  [[attribute(1)]] float2 uv;
};

struct VertOut {
  [[smooth]] float2 uv;
};

struct FragOut {
  [[frag_color(0)]] float4 color;
};

struct ColorPass {
  [[push_constant]] float4 shuffle;
  [[push_constant]] float2 far_near_distances;
  [[push_constant]] int2 offset;
  [[push_constant]] int draw_flags;
  [[push_constant]] bool is_image_premultiplied;
  [[sampler(0)]] sampler2D image_tx;
  [[sampler(1)]] sampler2DDepth depth_tx;
};

struct DepthPass {
  [[push_constant]] float4 min_max_uv;
};

struct Image {
  [[push_constant]] float4x4 image_matrix;
  [[push_constant]] float4 shuffle;
  [[push_constant]] float2 far_near_distances;
  [[push_constant]] int draw_flags;
  [[push_constant]] bool is_image_premultiplied;
  [[push_constant]] bool is_repeated;
  [[sampler(0)]] sampler2D image_tx;
};

struct ImageTiled {
  [[push_constant]] float4x4 image_matrix;
  [[push_constant]] float4 shuffle;
  [[push_constant]] float2 far_near_distances;
  [[push_constant]] int draw_flags;
  [[push_constant]] bool is_image_premultiplied;
  [[sampler(0)]] sampler2DArray image_tile_array;
  [[sampler(1)]] sampler1DArray image_tile_data;
};

float4 image_engine_apply_parameters(float4 color,
                                     int flags,
                                     bool is_image_premultiplied,
                                     float4 shuffle_color,
                                     float far_distance,
                                     float near_distance)
{
  float4 result = color;
  if (flag_test(flags, IMAGE_DRAW_FLAG_APPLY_ALPHA)) {
    if (!is_image_premultiplied) {
      result.rgb *= result.a;
    }
  }
  if (flag_test(flags, IMAGE_DRAW_FLAG_DEPTH)) {
    result = smoothstep(far_distance, near_distance, result);
  }

  if (flag_test(flags, IMAGE_DRAW_FLAG_SHUFFLING)) {
    result = float4(dot(result, shuffle_color));
  }
  if (!flag_test(flags, IMAGE_DRAW_FLAG_SHOW_ALPHA)) {
    result.a = 1.0f;
  }
  return result;
}

[[vertex]]
void fullscreen_vert([[vertex_id]] const int vert_id,
                     [[position]] float4 &out_position,
                     [[out]] VertOut &v_out)
{
  fullscreen_vertex(vert_id, out_position, v_out.uv);
}

[[fragment]]
void image_main([[resource_table]] const Image &srt,
                [[in]] const VertOut &v_out,
                [[frag_depth(any)]] float &out_depth,
                [[out]] FragOut &frag_out)
{
  const float2 coordinates = transform_point(to_float3x3(srt.image_matrix), v_out.uv);

  if (!srt.is_repeated &&
      (any(lessThan(coordinates, float2(0.0f))) || any(greaterThan(coordinates, float2(1.0f)))))
  {
    frag_out.color = float4(0.0f);
    out_depth = Z_DEPTH_BORDER;
    return;
  }

  const float4 image_color = texture(srt.image_tx, coordinates);

  frag_out.color = image_engine_apply_parameters(image_color,
                                                 srt.draw_flags,
                                                 srt.is_image_premultiplied,
                                                 srt.shuffle,
                                                 srt.far_near_distances.x,
                                                 srt.far_near_distances.y);
  out_depth = Z_DEPTH_IMAGE;
}

[[fragment]]
void image_tile_main([[resource_table]] const ImageTiled &srt,
                     [[in]] const VertOut &v_out,
                     [[frag_depth(any)]] float &out_depth,
                     [[out]] FragOut &frag_out)
{
  const float2 coordinates = transform_point(to_float3x3(srt.image_matrix), v_out.uv);

  float3 tiled_coordinates = float3(coordinates, 0.0f);
  if (!tiled_image_lookup(tiled_coordinates, srt.image_tile_array, srt.image_tile_data)) {
    frag_out.color = float4(0.0f);
    out_depth = Z_DEPTH_BORDER;
    return;
  }

  const float4 image_color = texture(srt.image_tile_array, tiled_coordinates);

  frag_out.color = image_engine_apply_parameters(image_color,
                                                 srt.draw_flags,
                                                 srt.is_image_premultiplied,
                                                 srt.shuffle,
                                                 srt.far_near_distances.x,
                                                 srt.far_near_distances.y);
  out_depth = Z_DEPTH_IMAGE;
}

namespace color {

[[vertex]]
void vert_main([[resource_table]] const draw::View &views,
               [[in]] const VertIn &v_in,
               [[out]] VertOut &v_out,
               [[position]] float4 &out_position)
{
  const ViewMatrices view = views.get(0);

  const float3 image_pos = float3(float2(v_in.pos), 0.0f);
  v_out.uv = image_pos.xy;

  float4 position = view.point_world_to_homogenous(image_pos);
  position.z = 0.0f;
  out_position = position;
}

[[fragment]]
void frag_main([[resource_table]] const ColorPass &srt,
               [[in]] const VertOut &v_out,
               [[out]] FragOut &frag_out)
{
  const int2 uvs_clamped = int2(v_out.uv);

  /* Discard where the depth pre-pass didn't draw (see depth pipeline). */
  if (texelFetch(srt.depth_tx, uvs_clamped, 0).r == 1.0f) {
    gpu_discard_fragment();
    return;
  }

  const float4 tex_color = texelFetch(srt.image_tx, uvs_clamped - srt.offset, 0);

  frag_out.color = image_engine_apply_parameters(tex_color,
                                                 srt.draw_flags,
                                                 srt.is_image_premultiplied,
                                                 srt.shuffle,
                                                 srt.far_near_distances.x,
                                                 srt.far_near_distances.y);
}

}  // namespace color

namespace depth {

[[vertex]]
void vert_main([[resource_table]] const draw::View &views,
               [[in]] const VertIn &v_in,
               [[out]] VertOut &v_out,
               [[position]] float4 &out_position)
{
  const ViewMatrices view = views.get(0);

  const float3 image_pos = float3(float2(v_in.pos), 0.0f);
  v_out.uv = v_in.uv;

  float4 position = view.point_world_to_homogenous(image_pos);
  position.z = 0.0f;
  out_position = position;
}

[[fragment]]
void frag_main([[resource_table]] const DepthPass &srt,
               [[in]] const VertOut &v_out,
               [[frag_depth(any)]] float &out_depth)
{
  const float2 uv = v_out.uv;
  const bool border = (uv.x < srt.min_max_uv.x || uv.y < srt.min_max_uv.y ||
                       uv.x >= srt.min_max_uv.z || uv.y >= srt.min_max_uv.w);
  out_depth = border ? Z_DEPTH_BORDER : Z_DEPTH_IMAGE;
}

}  // namespace depth

}  // namespace image

/* clang-format off */
PipelineGraphic image_engine_color_shader(image::color::vert_main, image::color::frag_main);
PipelineGraphic image_engine_depth_shader(image::depth::vert_main, image::depth::frag_main);
PipelineGraphic image_engine_image_shader(image::fullscreen_vert, image::image_main);
PipelineGraphic image_engine_image_tiled_shader(image::fullscreen_vert, image::image_tile_main);
/* clang-format on */
