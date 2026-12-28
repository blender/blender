/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_common_color_utils.bsl.hh"
#include "gpu_shader_compat.hh"

[[node]]
void node_composite_invert(
    float4 color, float factor, bool invert_color, bool invert_alpha, float4 &result)
{
  result = color;
  if (invert_color) {
    result.rgb = 1.0f - result.rgb;
  }
  if (invert_alpha) {
    result.a = 1.0f - result.a;
  }
  result = mix(color, result, factor);
}
