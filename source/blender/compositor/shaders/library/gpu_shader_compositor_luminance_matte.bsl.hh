/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_common_color_utils.bsl.hh"
#include "gpu_shader_compat.hh"

[[node]]
void node_composite_luminance_matte(float4 color,
                                    float minimum,
                                    float maximum,
                                    const float3 luminance_coefficients,
                                    float4 &result,
                                    float &matte)
{
  float luminance = get_luminance(color.rgb, luminance_coefficients);
  float alpha = clamp((luminance - minimum) / (maximum - minimum), 0.0f, 1.0f);
  matte = min(alpha, color.a);
  result = color * matte;
}
