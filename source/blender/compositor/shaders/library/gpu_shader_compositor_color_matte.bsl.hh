/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_common_color_utils.bsl.hh"
#include "gpu_shader_compat.hh"

[[node]]
void node_composite_color_matte(float4 color,
                                float4 key,
                                float hue_threshold,
                                float saturation_epsilon,
                                float value_epsilon,
                                float4 &result,
                                float &matte)

{
  float4 color_hsva;
  rgb_to_hsv(color, color_hsva);
  float4 key_hsva;
  rgb_to_hsv(key, key_hsva);

  /* Divide by 2 because the hue wraps around. */
  float hue_epsilon = hue_threshold / 2.0f;

  bool is_within_saturation = abs(color_hsva.y - key_hsva.y) < saturation_epsilon;
  bool is_within_value = abs(color_hsva.z - key_hsva.z) < value_epsilon;
  bool is_within_hue = abs(color_hsva.x - key_hsva.x) < hue_epsilon;
  /* Hue wraps around, so check the distance around the boundary. */
  float min_hue = min(color_hsva.x, key_hsva.x);
  float max_hue = max(color_hsva.x, key_hsva.x);
  is_within_hue = is_within_hue || ((min_hue + (1.0f - max_hue)) < hue_epsilon);

  matte = (is_within_hue && is_within_saturation && is_within_value) ? 0.0f : color.a;
  result = color * matte;
}
