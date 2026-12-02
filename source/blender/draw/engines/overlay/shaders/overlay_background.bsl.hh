/* SPDX-FileCopyrightText: 2020-2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "draw_view.bsl.hh"
#include "gpu_shader_fullscreen.bsl.hh"
#include "gpu_shader_math_constants.bsl.hh"
#include "overlay_common.bsl.hh"

namespace overlay::background {

float dither(float2 frag_co)
{
  /* NOTE(Metal): Declaring constant array in function scope to avoid increasing local shader
   * memory pressure. */
  /* 4x4 bayer matrix prepared for 8bit UNORM precision error. */
  const float4 dither_mat4x4[4] = {
      float4((((0.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f)),
             (((8.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f)),
             (((2.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f)),
             (((10.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f))),
      float4((((12.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f)),
             (((4.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f)),
             (((14.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f)),
             (((6.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f))),
      float4((((3.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f)),
             (((11.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f)),
             (((1.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f)),
             (((9.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f))),
      float4((((15.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f)),
             (((7.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f)),
             (((13.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f)),
             (((5.0f + 0.5f) * (1.0f / 16.0f) - 0.5f) * (1.0f / 255.0f)))};

  int2 co = int2(frag_co) % 4;
  return dither_mat4x4[co.x][co.y];
}

struct FragOut {
  [[frag_color(0)]] float4 color;
};

struct Background {
  [[sampler(0)]] sampler2D color_buffer;
  [[sampler(1)]] sampler2DDepth depth_buffer;

  [[push_constant]] int bg_type;
  [[push_constant]] float4 color_override;
  [[push_constant]] bool vignette_enabled;
  [[push_constant]] float vignette_aperture;
};

[[vertex]]
void background_vert([[vertex_id]] const int vert_id, [[position]] float4 &out_pos)
{
  fullscreen_vertex(vert_id, out_pos);
}

/* The blend equation is:
 * `result.rgb = SRC.rgb * (1 - DST.a) + DST.rgb * (SRC.a)`
 * `result.a = SRC.a * 0 + DST.a * SRC.a`
 * This removes the alpha channel and put the background behind reference images
 * while masking the reference images by the render alpha.
 */
[[fragment]]
void background_frag([[resource_table]] const Background &srt,
                     [[resource_table]] const Uniform &uni,
                     [[frag_coord]] const float4 frag_co,
                     [[out]] FragOut &frag_out)
{
  const UniformData &theme = uni.uniform_buf;

  const float2 screen_uv = frag_co.xy / float2(textureSize(srt.depth_buffer, 0));

  float alpha = 0.0f;
  float depth = 0.0f;

  if (srt.vignette_enabled) {
    const float dist = length(screen_uv - 0.5f);
    const float falloff = 0.15f;
    alpha = smoothstep(srt.vignette_aperture, srt.vignette_aperture + falloff, dist);
    depth = 0.0f;
  }
  else {
    alpha = texture(srt.color_buffer, screen_uv).a;
    depth = texture(srt.depth_buffer, screen_uv).r;
  }

  float3 bg_col = float3(0.0f);
  float3 col_high = float3(0.0f);
  float3 col_low = float3(0.0f);

  OVERLAY_BackgroundType type = OVERLAY_BackgroundType(srt.bg_type);
  /* BG_SOLID_CHECKER selects BG_SOLID when no pixel has been drawn otherwise use BG_CHECKER. */
  type = type == BG_SOLID_CHECKER ? (depth == 1.0f ? BG_SOLID : BG_CHECKER) : type;

  switch (type) {
    case BG_SOLID:
      bg_col = theme.colors.background.rgb;
      break;
    case BG_GRADIENT:
      /* XXX do interpolation in a non-linear space to have a better visual result. */
      col_high = pow(theme.colors.background.rgb, float3(1.0f / 2.2f));
      col_low = pow(theme.colors.background_gradient.rgb, float3(1.0f / 2.2f));
      bg_col = mix(col_low, col_high, screen_uv.y);
      /* Convert back to linear. */
      bg_col = pow(bg_col, float3(2.2f));
      /* Dither to hide low precision buffer. (Could be improved) */
      bg_col += dither(frag_co.xy);
      break;
    case BG_RADIAL: {
      /* Do interpolation in a non-linear space to have a better visual result. */
      col_high = pow(theme.colors.background.rgb, float3(1.0f / 2.2f));
      col_low = pow(theme.colors.background_gradient.rgb, float3(1.0f / 2.2f));

      float2 uv_n = screen_uv - 0.5f;
      bg_col = mix(col_high, col_low, length(uv_n) * M_SQRT2);

      /* Convert back to linear. */
      bg_col = pow(bg_col, float3(2.2f));
      /* Dither to hide low precision buffer. (Could be improved). */
      bg_col += dither(frag_co.xy);
      break;
    }
    case BG_CHECKER: {
      float size = theme.sizes.checker * theme.sizes.pixel;
      int2 p = int2(floor(frag_co.xy / size));
      bool check = mod(p.x, 2) == mod(p.y, 2);
      bg_col = (check) ? theme.colors.checker_primary.rgb : theme.colors.checker_secondary.rgb;
      break;
    }
    case BG_MASK:
      frag_out.color = float4(float3(1.0f - alpha), 0.0f);
      return;
    case BG_SOLID_CHECKER:
      /* Unreachable. */
      assert(false);
      return;
  }

  bg_col = mix(bg_col, srt.color_override.rgb, srt.color_override.a);

  if (srt.vignette_enabled) {
    frag_out.color = float4(bg_col, alpha);
  }
  else {
    /* Mimic alpha under behavior. Result is premultiplied. */
    frag_out.color = float4(bg_col, 1.0f) * (1.0f - alpha);

    /* Special case: If the render is not transparent, do not clear alpha values. */
    if (depth == 1.0f && alpha == 1.0f) {
      frag_out.color.a = 1.0f;
    }
  }
}

struct ClipBound {
  [[push_constant]] float4 ucolor;

  [[uniform(0)]] const float4 (&boundbox)[8];
};

[[vertex]]
void clip_bound_vert([[resource_table]] const ClipBound &srt,
                     [[resource_table]] const draw::View &views,
                     [[vertex_id]] const int vert_id,
                     [[position]] float4 &out_pos)
{
  float3 world_pos = srt.boundbox[vert_id].xyz;
  out_pos = views.get(0).point_world_to_homogenous(world_pos);

  /* Result in a position at 1.0 (far plane). Small epsilon to avoid precision issue.
   * This mimics the effect of infinite projection matrix
   * (see http://www.terathon.com/gdc07_lengyel.pdf). */
  out_pos.z = out_pos.w - 2.4e-7f;
}

[[fragment]]
void clip_bound_frag([[resource_table]] const ClipBound &srt,
                     [[in]] const VertOut &v_out,
                     [[out]] FragOut &frag_out)
{
  frag_out.color = srt.ucolor;
}

}  // namespace overlay::background

PipelineGraphic overlay_background(overlay::background::background_vert,
                                   overlay::background::background_frag);

PipelineGraphic overlay_clipbound(overlay::background::clip_bound_vert,
                                  overlay::background::clip_bound_frag);
