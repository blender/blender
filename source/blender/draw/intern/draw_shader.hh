/* SPDX-FileCopyrightText: 2021 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 */

#pragma once

#include "draw_curves_private.hh"
#include "draw_gsplat_private.hh"
#include "draw_hair_private.hh"

namespace blender {

namespace gpu {
class Shader;
}  // namespace gpu

/* draw_shader.cc */

gpu::Shader *DRW_shader_curves_topology_get();
gpu::Shader *DRW_shader_curves_refine_get(draw::CurvesEvalShader type);

gpu::Shader *DRW_shader_gsplat_compute_get(draw::GSplatEvalShader type);

gpu::Shader *DRW_shader_debug_draw_display_get();
gpu::Shader *DRW_shader_draw_visibility_compute_get();
gpu::Shader *DRW_shader_draw_view_finalize_get();
gpu::Shader *DRW_shader_draw_resource_finalize_get();
gpu::Shader *DRW_shader_draw_command_generate_get();

/** \param element_size: The size of each copied element in bytes: 4, 8, 12, or 16. */
gpu::Shader *DRW_shader_mesh_gather_get(int element_size);
gpu::Shader *DRW_shader_mesh_scatter_faces_get(int element_size);

gpu::Shader *DRW_shader_mesh_compress_normals_get(bool use_hq);

/* Subdivision */
enum class SubdivShaderType {
  BUFFER_LINES = 0,
  BUFFER_LINES_LOOSE = 1,
  BUFFER_LINES_THRESHOLD = 2,
  BUFFER_LNOR = 3,
  BUFFER_TRIS = 4,
  BUFFER_TRIS_MULTIPLE_MATERIALS = 5,
  BUFFER_NORMALS_ACCUMULATE = 6,
  BUFFER_PAINT_OVERLAY_FLAG = 7,
  PATCH_EVALUATION = 8,
  PATCH_EVALUATION_FVAR = 9,
  PATCH_EVALUATION_FACE_DOTS = 10,
  PATCH_EVALUATION_FACE_DOTS_WITH_NORMALS = 11,
  PATCH_EVALUATION_ORCO = 12,
  COMP_CUSTOM_DATA_INTERP = 13,
  BUFFER_SCULPT_DATA = 14,
  BUFFER_UV_STRETCH_ANGLE = 15,
  BUFFER_UV_STRETCH_AREA = 16,
};
constexpr int SUBDIVISION_MAX_SHADERS = 17;

gpu::Shader *DRW_shader_subdiv_get(SubdivShaderType shader_type);
gpu::Shader *DRW_shader_subdiv_custom_data_get(GPUVertCompType comp_type, int dimensions);
gpu::Shader *DRW_shader_subdiv_interp_corner_normals_get(bool use_hq);

void DRW_shaders_free();

}  // namespace blender
