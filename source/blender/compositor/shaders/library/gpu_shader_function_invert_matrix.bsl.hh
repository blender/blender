/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_math_matrix_construct.bsl.hh"

[[node]]
void node_function_invert_matrix(const float4x4 matrix,
                                 float4x4 &inverted_matrix,
                                 bool &is_invertable)
{
  const bool is_singular = determinant(matrix) == 0.0f;
  inverted_matrix = is_singular ? mat4x4_identity() : inverse(matrix);
  is_invertable = !is_singular;
}
