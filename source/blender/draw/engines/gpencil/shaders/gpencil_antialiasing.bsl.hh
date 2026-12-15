/* SPDX-FileCopyrightText: 2020-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_fullscreen.bsl.hh"
#include "gpu_shader_smaa_lib.bsl.hh"

namespace gpencil::antialiasing {

[[vertex]] void vert_main([[vertex_id]] const int vert_id, [[position]] float4 &out_pos)
{
  fullscreen_vertex(vert_id, out_pos);
}

struct Resources {
  [[image(0, read, SFLOAT_16_16_16_16 /* GPENCIL_RENDER_FORMAT */)]] image2D src_img;
  [[image(1, read_write, SFLOAT_16_16_16_16 /* GPENCIL_ACCUM_FORMAT */)]] image2D dst_img;
  [[push_constant]] float weight_src;
  [[push_constant]] float weight_dst;
};

float4 colorspace_scene_to_perceptual(float4 color)
{
  return float4(log2(color.rgb + 0.5f), color.a);
}

float4 colorspace_perceptual_to_scene(float4 color)
{
  return float4(exp2(color.rgb) - 0.5f, color.a);
}

[[fragment]] void accumulation_frag([[resource_table]] Resources &srt,
                                    [[frag_coord]] const float4 frag_co)
{
  int2 texel = int2(frag_co.xy);
  float4 data_src = colorspace_scene_to_perceptual(
      max(float4(0.0f), imageLoadFast(srt.src_img, texel)));
  float4 data_dst = colorspace_scene_to_perceptual(
      max(float4(0.0f), imageLoadFast(srt.dst_img, texel)));
  float4 result = data_src * srt.weight_src;
  if (srt.weight_dst > 0.0f) {
    /* Avoid uncleared data to mess with the result value. */
    result += data_dst * srt.weight_dst;
  }
  if (data_src.a == 1.0f && data_dst.a == 1.0f) {
    /* Avoid float imprecision leading to non fully opaque renders. */
    result.a = 1.0f;
  }
  imageStoreFast(srt.dst_img, texel, colorspace_perceptual_to_scene(result));
}

}  // namespace gpencil::antialiasing

PipelineGraphic gpencil_antialiasing_accumulation(gpencil::antialiasing::vert_main,
                                                  gpencil::antialiasing::accumulation_frag);

namespace gpencil::smaa {

struct VertOut {
  [[smooth]] float2 uvs;
  [[smooth]] float2 pixcoord;
  [[smooth]] float4 offset0;
  [[smooth]] float4 offset1;
  [[smooth]] float4 offset2;
};

struct Constant {
  [[compilation_constant]] int stage;
};

[[vertex]]
void vert_main([[resource_table]] const Constant &consts,
               [[resource_table]] SMAA &aa,
               [[vertex_id]] const int vert_id,
               [[out]] VertOut &v_out,
               [[position]] float4 &out_pos)
{
  int v = vert_id % 3;
  float x = -1.0f + float((v & 1) << 2);
  float y = -1.0f + float((v & 2) << 1);
  out_pos = float4(x, y, 1.0f, 1.0f);
  v_out.uvs = (out_pos.xy + 1.0f) * 0.5f;
  v_out.pixcoord = float2(0.0f);

  float4 offset[3];

  if (consts.stage == 0) [[static_branch]] {
    aa.SMAAEdgeDetectionVS(v_out.uvs, offset);
  }
  else if (consts.stage == 1) [[static_branch]] {
    aa.SMAABlendingWeightCalculationVS(v_out.uvs, v_out.pixcoord, offset);
  }
  else if (consts.stage == 2) [[static_branch]] {
    aa.SMAANeighborhoodBlendingVS(v_out.uvs, offset[0]);
  }

  v_out.offset0 = offset[0];
  v_out.offset1 = offset[1];
  v_out.offset2 = offset[2];
}

struct Stage0 {
  [[sampler(0)]] sampler2D color_tx;
  [[sampler(1)]] sampler2D reveal_tx;
};

struct Stage1 {
  [[sampler(0)]] sampler2D edges_tx;
  [[sampler(1)]] sampler2D area_tx;
  [[sampler(2)]] sampler2D search_tx;
};

struct Stage2 {
  [[sampler(0)]] sampler2D color_tx;
  [[sampler(1)]] sampler2D reveal_tx;
  [[sampler(2)]] sampler2D blend_tx;
  [[push_constant]] float mix_factor;
  [[push_constant]] float taa_accumulated_weight;
  [[push_constant]] bool do_anti_aliasing;
  [[push_constant]] bool only_alpha;
  [[push_constant]] float4 clipping_rect;
};

struct FragOutStage0 {
  [[frag_color(0)]] float2 edges;
};

struct FragOutStage1 {
  [[frag_color(0)]] float4 weights;
};

struct FragOutStage2 {
  /* Reminder: Blending func is `reveal * DST + color`. */
  [[frag_color(0), index(0)]] float4 color;
  [[frag_color(0), index(1)]] float4 reveal;
};

[[fragment]]
void frag_main([[resource_table]] const Constant &consts,
               [[resource_table]] SMAA &aa,
               [[resource_table, condition(stage == 0)]] const Stage0 &stage_0,
               [[resource_table, condition(stage == 1)]] const Stage1 &stage_1,
               [[resource_table, condition(stage == 2)]] const Stage2 &stage_2,
               [[out, condition(stage == 0)]] FragOutStage0 &frag_out_0,
               [[out, condition(stage == 1)]] FragOutStage1 &frag_out_1,
               [[out, condition(stage == 2)]] FragOutStage2 &frag_out_2,
               [[frag_coord]] const float4 frag_co,
               [[in]] const VertOut &v_out)
{
  float4 offset[3];
  offset[0] = v_out.offset0;
  offset[1] = v_out.offset1;
  offset[2] = v_out.offset2;

  if (consts.stage == 0) [[static_branch]] {
    /* Detect edges in color and revealage buffer. */
    frag_out_0.edges = aa.SMAALumaEdgeDetectionPS(v_out.uvs, offset, stage_0.color_tx);
    frag_out_0.edges = max(frag_out_0.edges,
                           aa.SMAALumaEdgeDetectionPS(v_out.uvs, offset, stage_0.reveal_tx));
    /* Discard if there is no edge. */
    if (dot(frag_out_0.edges, float2(1.0f, 1.0f)) == 0.0f) {
      gpu_discard_fragment();
      return;
    }
  }
  else if (consts.stage == 1) [[static_branch]] {
    frag_out_1.weights = aa.SMAABlendingWeightCalculationPS(v_out.uvs,
                                                            v_out.pixcoord,
                                                            offset,
                                                            stage_1.edges_tx,
                                                            stage_1.area_tx,
                                                            stage_1.search_tx,
                                                            float4(0));
  }
  else if (consts.stage == 2) [[static_branch]] {
    /* Resolve both buffers. */
    if (stage_2.do_anti_aliasing) {
      frag_out_2.color = aa.SMAANeighborhoodBlendingPS(
          v_out.uvs, offset[0], stage_2.color_tx, stage_2.blend_tx);
      frag_out_2.reveal = aa.SMAANeighborhoodBlendingPS(
          v_out.uvs, offset[0], stage_2.reveal_tx, stage_2.blend_tx);
    }
    else {
      frag_out_2.color = texture(stage_2.color_tx, v_out.uvs);
      frag_out_2.reveal = texture(stage_2.reveal_tx, v_out.uvs);
    }

    /* Revealage, how much light passes through. */
    /* Average for alpha channel. */
    frag_out_2.reveal.a = saturate(dot(frag_out_2.reveal.rgb, float3(0.333334f)));
    /* Color buffer is already pre-multiplied. Just add it to the color. */
    /* Add the alpha. */
    frag_out_2.color.a = 1.0f - frag_out_2.reveal.a;

    if (frag_co.x < stage_2.clipping_rect.x || frag_co.x > stage_2.clipping_rect.z ||
        frag_co.y < stage_2.clipping_rect.y || frag_co.y > stage_2.clipping_rect.w)
    {
      frag_out_2.color = float4(0.0f);
      frag_out_2.reveal = float4(1.0f);
    }

    if (stage_2.only_alpha) {
      /* Special case in wire-frame X-ray mode. */
      frag_out_2.color = float4(0.0f);
      frag_out_2.reveal.rgb = frag_out_2.reveal.aaa;
    }
  }
}
}  // namespace gpencil::smaa

PipelineGraphic gpencil_antialiasing_stage_0(gpencil::smaa::vert_main,
                                             gpencil::smaa::frag_main,
                                             gpencil::smaa::Constant{.stage = 0});
PipelineGraphic gpencil_antialiasing_stage_1(gpencil::smaa::vert_main,
                                             gpencil::smaa::frag_main,
                                             gpencil::smaa::Constant{.stage = 1});
PipelineGraphic gpencil_antialiasing_stage_2(gpencil::smaa::vert_main,
                                             gpencil::smaa::frag_main,
                                             gpencil::smaa::Constant{.stage = 2});
