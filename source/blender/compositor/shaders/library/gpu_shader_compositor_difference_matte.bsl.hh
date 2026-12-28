/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_math_base.bsl.hh"
#include "gpu_shader_math_safe.bsl.hh"

[[node]]
void node_composite_difference_matte(
    float4 color, float4 key, float tolerance, float falloff, float4 &result, float &matte)
{
  float difference = dot(abs(color - key).rgb, float3(1.0f)) / 3.0f;

  bool is_opaque = difference > tolerance + falloff;
  float alpha = is_opaque ? color.a : safe_divide(max(0.0f, difference - tolerance), falloff);

  matte = min(alpha, color.a);
  result = color * matte;
}
