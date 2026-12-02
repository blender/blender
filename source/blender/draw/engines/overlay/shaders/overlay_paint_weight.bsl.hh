/* SPDX-FileCopyrightText: 2018-2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/**
 * Used to display Vertex Weights.
 * `overlay paint weight` is for wireframe display mode.
 */

#pragma once

#include "draw_model.bsl.hh"
#include "draw_view.bsl.hh"
#include "overlay_common.bsl.hh"

namespace overlay::paint::weight {

struct VertIn {
  [[attribute(0)]] float3 pos;
  [[attribute(1)]] float3 nor;
  [[attribute(2)]] float weight; /* Negative weight on error. */
};

struct VertOut {
  [[smooth]] float weight;
  [[smooth]] float alert; /* zero if no alert, non-zero otherwise. */
  [[smooth]] float color_fac;
};

struct Resources {
  [[push_constant]] float opacity;      /* `1.0f` by default. */
  [[push_constant]] bool draw_contours; /* `false` by default. */
  [[push_constant]] bool shadeless;

  [[sampler(0)]] sampler1D color_ramp;
};

[[vertex]] void vert_main([[resource_table]] const Resources &srt,
                          [[resource_table]] const Uniform &uni,
                          [[resource_table]] const draw::Resource &resources,
                          [[resource_table]] const draw::Model &models,
                          [[resource_table]] const draw::Infos &infos,
                          [[resource_table]] const draw::View &views,
                          [[in]] const VertIn &v_in,
                          [[resource_table]] const Clipping &clip,
                          [[instance_index]] const int inst_index,
                          [[vertex_id]] const int vert_id,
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

  /* Separate actual weight and alerts for independent interpolation */
  v_out.weight = max(v_in.weight, 0.0f);
  v_out.alert = max(-v_in.weight, 0.0f);

  if (srt.shadeless) {
    v_out.color_fac = 1.0f;
  }
  else {
    /* Arbitrary light to give a hint of the geometry behind the weights. */
    const float3 light_dir = normalize(float3(0.0f, 0.5f, 0.86602f));
    /* Saturate the weight to give a hint of the geometry behind the weights. */
    float3 view_normal = normalize(obj.normal_object_to_view(view, v_in.nor));
    v_out.color_fac = abs(dot(view_normal, light_dir));
    v_out.color_fac = v_out.color_fac * 0.9f + 0.1f;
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

float contours(float value, float steps, float width_px, float max_rel_width, float gradient)
{
  /* Minimum visible and minimum full strength line width in screen space for fade out. */
  constexpr float min_width_px = 1.3f, fade_width_px = 2.3f;
  /* Line is thinner towards the increase in the weight gradient by this factor. */
  constexpr float hi_bias = 2.0f;

  /* Don't draw lines at 0 or 1. */
  float rel_value = value * steps;

  if (rel_value < 0.5f || rel_value > steps - 0.5f) {
    return 0.0f;
  }

  /* Check if completely invisible due to fade out. */
  float rel_gradient = gradient * steps;
  float rel_min_width = min_width_px * rel_gradient;

  if (max_rel_width <= rel_min_width) {
    return 0.0f;
  }

  /* Main shape of the line, accounting for width bias and maximum weight space width. */
  float rel_width = width_px * rel_gradient;

  float offset = fract(rel_value + 0.5f) - 0.5f;

  float base_alpha = 1.0f - max(offset * hi_bias, -offset) / min(max_rel_width, rel_width);

  /* Line fade-out when too thin in screen-space. */
  float rel_fade_width = fade_width_px * rel_gradient;

  float fade_alpha = (max_rel_width - rel_min_width) / (rel_fade_width - rel_min_width);

  return clamp(base_alpha, 0.0f, 1.0f) * clamp(fade_alpha, 0.0f, 1.0f);
}

float4 contour_grid(float weight, float weight_gradient)
{
  /* Fade away when the gradient is too low to avoid big fills and noise. */
  float flt_eps = max(1e-8f, 1e-6f * weight);

  if (weight_gradient <= flt_eps) {
    return float4(0.0f);
  }

  /* Three levels of grid lines */
  float grid10 = contours(weight, 10.0f, 5.0f, 0.3f, weight_gradient);
  float grid100 = contours(weight, 100.0f, 3.5f, 0.35f, weight_gradient) * 0.6f;
  float grid1000 = contours(weight, 1000.0f, 2.5f, 0.4f, weight_gradient) * 0.25f;

  /* White lines for 0.1 and 0.01, and black for 0.001. */
  float4 grid = float4(1.0f) * max(grid10, grid100);

  grid.a = max(grid.a, grid1000);

  return grid * clamp((weight_gradient - flt_eps) / flt_eps, 0.0f, 1.0f);
}

float4 apply_color_fac(float4 color_in, float color_fac)
{
  float4 color = color_in;
  color.rgb = max(float3(0.005f), color_in.rgb) * color_fac;
  return color;
}

[[fragment]]
void frag_main([[resource_table]] const Resources &srt,
               [[resource_table]] const Uniform &uni,
               [[frag_coord]] const float4 frag_coord,
               [[in]] const VertOut &v_out,
               [[out]] FragOut &frag_out)
{
  const UniformData &theme = uni.uniform_buf;

  float4 color;
  /* Missing vertex group alert color. Uniform in practice. */
  if (v_out.alert > 1.1f) {
    color = apply_color_fac(theme.colors.vert_missing_data, v_out.color_fac);
  }
  /* Weights are available. */
  else {
    float4 weight_color = texture(srt.color_ramp, v_out.weight);
    weight_color = apply_color_fac(weight_color, v_out.color_fac);

    /* Contour display. */
    if (srt.draw_contours) {
      /* This must be executed uniformly for all fragments. */
      float weight_gradient = length(float2(gpu_dfdx(v_out.weight), gpu_dfdy(v_out.weight)));

      float4 grid = contour_grid(v_out.weight, weight_gradient);

      weight_color = grid + weight_color * (1 - grid.a);
    }

    /* Zero weight alert color. Nonlinear blend to reduce impact. */
    float4 color_unreferenced = apply_color_fac(theme.colors.vert_unreferenced, v_out.color_fac);
    color = mix(weight_color, color_unreferenced, square(v_out.alert));
  }

  frag_out.color = float4(color.rgb, srt.opacity);
  frag_out.line_output = float4(0.0f);
}

}  // namespace overlay::paint::weight

namespace overlay {

PipelineGraphic paint_weight(paint::weight::vert_main,
                             paint::weight::frag_main,
                             ClippingConstant{.use_clipping = false});
PipelineGraphic paint_weight_clipped(paint::weight::vert_main,
                                     paint::weight::frag_main,
                                     ClippingConstant{.use_clipping = false});

}  // namespace overlay
