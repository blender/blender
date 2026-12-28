/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"

/* Matches CMPNodeAlphaConvertMode. */
enum AlphaConvertMode : int {
  CMP_NODE_ALPHA_CONVERT_PREMULTIPLY = 0,
  CMP_NODE_ALPHA_CONVERT_UNPREMULTIPLY = 1,
};

[[node]]
void node_composite_convert_alpha(const float4 color, const int type, float4 &result)
{
  result = color;
  switch (type) {
    case CMP_NODE_ALPHA_CONVERT_PREMULTIPLY:
      result = float4(color.xyz() * color.w, color.w);
      break;
    case CMP_NODE_ALPHA_CONVERT_UNPREMULTIPLY:
      result = color.w == 0.0f ? color : float4(color.xyz() / color.w, color.w);
      break;
  }
}
