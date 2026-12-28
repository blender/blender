/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_math_matrix_transform.bsl.hh"

[[node]]
void node_function_project_point(const float3 point,
                                 const float4x4 transform,
                                 float3 &projected_point)
{
  projected_point = project_point_safe(transform, point);
}
