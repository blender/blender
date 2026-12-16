/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "infos/gpu_shader_test_infos.hh"

COMPUTE_SHADER_CREATE_INFO(gpu_buffer_binding_array_test)

void main()
{
  int vertex_index = int(gl_GlobalInvocationID.x);
  int buffer_index = int(gl_GlobalInvocationID.y);
  out_buffers[buffer_index]._ptr[vertex_index] = in_buffers[buffer_index]._ptr[vertex_index];
}
