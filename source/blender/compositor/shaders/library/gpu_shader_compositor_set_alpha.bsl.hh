/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"

/* Matches CMPNodeSetAlphaMode. */
enum SetAlphaMode : int {
  CMP_NODE_SETALPHA_MODE_APPLY = 0,
  CMP_NODE_SETALPHA_MODE_REPLACE_ALPHA = 1,
};

[[node]]
void node_composite_set_alpha(float4 color, float alpha, int type, float4 &result)
{
  switch (type) {
    case CMP_NODE_SETALPHA_MODE_APPLY:
      result = color * alpha;
      break;
    case CMP_NODE_SETALPHA_MODE_REPLACE_ALPHA:
      result = float4(color.rgb, alpha);
      break;
  }
}
