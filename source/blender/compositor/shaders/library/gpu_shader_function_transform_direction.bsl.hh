/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_math_matrix_transform.bsl.hh"

[[node]]
void node_function_transform_direction(const float3 direction,
                                       const float4x4 transform,
                                       float3 &transformed_direction)
{
  transformed_direction = transform_direction(transform, direction);
}
