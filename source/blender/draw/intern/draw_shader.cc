/* SPDX-FileCopyrightText: 2020 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw_engine
 */

#include "draw_shader.hh"

#include "GPU_batch.hh"
#include "GPU_capabilities.hh"

#include "opensubdiv_capi_type.hh"
#include "opensubdiv_evaluator_capi.hh"

#include "DRW_render.hh"

namespace blender {

#define SHADER_CUSTOM_DATA_INTERP_MAX_DIMENSIONS 4

static StringRefNull get_subdiv_shader_info_name(SubdivShaderType shader_type)
{
  switch (shader_type) {
    case SubdivShaderType::BUFFER_LINES:
      return "subdiv_lines";

    case SubdivShaderType::BUFFER_LINES_LOOSE:
      return "subdiv_lines_loose";

    case SubdivShaderType::BUFFER_TRIS:
      return "subdiv_tris_single_material";

    case SubdivShaderType::BUFFER_TRIS_MULTIPLE_MATERIALS:
      return "subdiv_tris_multiple_materials";

    case SubdivShaderType::BUFFER_LINES_THRESHOLD:
      return "subdiv_lines_threshold";

    case SubdivShaderType::BUFFER_SCULPT_DATA:
      return "subdiv_sculpt_data";

    case SubdivShaderType::PATCH_EVALUATION:
      return "subdiv_patch_evaluation_verts";

    case SubdivShaderType::PATCH_EVALUATION_FVAR:
      return "subdiv_patch_evaluation_fvar";

    case SubdivShaderType::PATCH_EVALUATION_FACE_DOTS:
      return "subdiv_patch_evaluation_fdots";

    case SubdivShaderType::PATCH_EVALUATION_FACE_DOTS_WITH_NORMALS:
      return "subdiv_patch_evaluation_fdots_normals";

    case SubdivShaderType::PATCH_EVALUATION_ORCO:
      return "subdiv_patch_evaluation_verts_orcos";

    case SubdivShaderType::BUFFER_UV_STRETCH_ANGLE:
      return "subdiv_edituv_stretch_angle";

    case SubdivShaderType::BUFFER_UV_STRETCH_AREA:
      return "subdiv_edituv_stretch_area";

    case SubdivShaderType::BUFFER_NORMALS_ACCUMULATE:
      return "subdiv_normals_accumulate";

    case SubdivShaderType::BUFFER_PAINT_OVERLAY_FLAG:
      return "subdiv_paint_overlay_flag";

    case SubdivShaderType::BUFFER_LNOR:
      return "subdiv_loop_normals";

    case SubdivShaderType::COMP_CUSTOM_DATA_INTERP:
      break;

    default:
      break;
  }
  BLI_assert_unreachable();
  return "";
}

namespace draw::Shader {

class ShaderCache {
  static gpu::StaticShaderCache<ShaderCache> &get_static_cache()
  {
    static gpu::StaticShaderCache<ShaderCache> static_cache;
    return static_cache;
  }

 public:
  static ShaderCache &get()
  {
    return get_static_cache().get();
  }
  static void release()
  {
    get_static_cache().release();
  }

  gpu::StaticShader curves_topology = {"draw_curves_topology"};
  gpu::StaticShader curves_evaluate_position = {"draw_curves_interpolate_position"};
  gpu::StaticShader curves_evaluate_float4 = {"draw_curves_interpolate_float4_attribute"};
  gpu::StaticShader curves_evaluate_float3 = {"draw_curves_interpolate_float3_attribute"};
  gpu::StaticShader curves_evaluate_float2 = {"draw_curves_interpolate_float2_attribute"};
  gpu::StaticShader curves_evaluate_float = {"draw_curves_interpolate_float_attribute"};
  gpu::StaticShader curves_evaluate_length_intercept = {"draw_curves_evaluate_length_intercept"};

  gpu::StaticShader gsplat_compute_ellipses = {"draw_gsplat_compute_ellipses"};
  gpu::StaticShader gsplat_compute_radiance = {"draw_gsplat_compute_radiance"};
  gpu::StaticShader gsplat_compute_ellipses_radiance = {"draw_gsplat_compute_ellipses_radiance"};

  gpu::StaticShader debug_draw_display = {"draw_debug_draw_display"};
  gpu::StaticShader draw_visibility_compute = {"draw_visibility_compute"};
  gpu::StaticShader draw_view_finalize = {"draw_view_finalize"};
  gpu::StaticShader draw_resource_finalize = {"draw_resource_finalize"};
  gpu::StaticShader draw_command_generate = {"draw_command_generate"};

  /* Indexed by the element size in 32-bit words, minus one. */
  gpu::StaticShader mesh_gather[4] = {{"draw_mesh_gather_4"},
                                      {"draw_mesh_gather_8"},
                                      {"draw_mesh_gather_12"},
                                      {"draw_mesh_gather_16"}};
  gpu::StaticShader mesh_scatter_faces[4] = {{"draw_mesh_scatter_faces_4"},
                                             {"draw_mesh_scatter_faces_8"},
                                             {"draw_mesh_scatter_faces_12"},
                                             {"draw_mesh_scatter_faces_16"}};

  gpu::StaticShader mesh_compress_normals_lq_sh = {"draw_mesh_compress_normal_lq"};
  gpu::StaticShader mesh_compress_normals_hq_sh = {"draw_mesh_compress_normal_hq"};

  gpu::StaticShader subdiv_sh[SUBDIVISION_MAX_SHADERS];
  gpu::StaticShader subdiv_custom_data_sh[SHADER_CUSTOM_DATA_INTERP_MAX_DIMENSIONS][GPU_COMP_MAX];
  gpu::StaticShader subdiv_interp_corner_normals_lq_sh = {
      "subdiv_custom_data_interp_4d_i10_normalize"};
  gpu::StaticShader subdiv_interp_corner_normals_hq_sh = {
      "subdiv_custom_data_interp_4d_i16_normalize"};

  ShaderCache()
  {
    for (int i : IndexRange(SUBDIVISION_MAX_SHADERS)) {
      if (SubdivShaderType(i) == SubdivShaderType::COMP_CUSTOM_DATA_INTERP) {
        continue;
      }
      subdiv_sh[i] = {get_subdiv_shader_info_name(SubdivShaderType(i)).c_str()};
    }

    for (int dimension : IndexRange(SHADER_CUSTOM_DATA_INTERP_MAX_DIMENSIONS)) {
      for (GPUVertCompType comp_type : {GPU_COMP_U16, GPU_COMP_I32, GPU_COMP_F32}) {
        std::string info_name = "subdiv_custom_data_interp";
        const char *dimension_names[] = {"_1d", "_2d", "_3d", "_4d"};
        info_name += dimension_names[dimension];

        switch (comp_type) {
          case GPU_COMP_U16:
            info_name += "_u16";
            break;
          case GPU_COMP_I32:
            info_name += "_i32";
            break;
          case GPU_COMP_F32:
            info_name += "_f32";
            break;
          default:
            BLI_assert_unreachable();
        }

        subdiv_custom_data_sh[dimension][comp_type] = {info_name};
      }
    }
  }
};

}  // namespace draw::Shader

using namespace blender::draw::Shader;

gpu::Shader *DRW_shader_curves_topology_get()
{
  return ShaderCache::get().curves_topology.get();
}

gpu::Shader *DRW_shader_curves_refine_get(draw::CurvesEvalShader type)
{
  switch (type) {
    case draw::CURVES_EVAL_POSITION:
      return ShaderCache::get().curves_evaluate_position.get();
    case draw::CURVES_EVAL_FLOAT4:
      return ShaderCache::get().curves_evaluate_float4.get();
    case draw::CURVES_EVAL_FLOAT3:
      return ShaderCache::get().curves_evaluate_float3.get();
    case draw::CURVES_EVAL_FLOAT2:
      return ShaderCache::get().curves_evaluate_float2.get();
    case draw::CURVES_EVAL_FLOAT:
      return ShaderCache::get().curves_evaluate_float.get();
    case draw::CURVES_EVAL_LENGTH_INTERCEPT:
      return ShaderCache::get().curves_evaluate_length_intercept.get();
  }
  BLI_assert_unreachable();
  return nullptr;
}

gpu::Shader *DRW_shader_gsplat_compute_get(draw::GSplatEvalShader type)
{
  switch (type) {
    case draw::GSplatEvalShader::Ellipses:
      return ShaderCache::get().gsplat_compute_ellipses.get();
    case draw::GSplatEvalShader::Radiance:
      return ShaderCache::get().gsplat_compute_radiance.get();
    case draw::GSplatEvalShader::EllipsesRadiance:
      return ShaderCache::get().gsplat_compute_ellipses_radiance.get();
  }
  BLI_assert_unreachable();
  return nullptr;
}

gpu::Shader *DRW_shader_debug_draw_display_get()
{
  return ShaderCache::get().debug_draw_display.get();
}

gpu::Shader *DRW_shader_draw_visibility_compute_get()
{
  return ShaderCache::get().draw_visibility_compute.get();
}

gpu::Shader *DRW_shader_draw_view_finalize_get()
{
  return ShaderCache::get().draw_view_finalize.get();
}

gpu::Shader *DRW_shader_draw_resource_finalize_get()
{
  return ShaderCache::get().draw_resource_finalize.get();
}

gpu::Shader *DRW_shader_draw_command_generate_get()
{
  return ShaderCache::get().draw_command_generate.get();
}

gpu::Shader *DRW_shader_mesh_gather_get(const int element_size)
{
  BLI_assert(ELEM(element_size, 4, 8, 12, 16));
  return ShaderCache::get().mesh_gather[element_size / 4 - 1].get();
}

gpu::Shader *DRW_shader_mesh_scatter_faces_get(const int element_size)
{
  BLI_assert(ELEM(element_size, 4, 8, 12, 16));
  return ShaderCache::get().mesh_scatter_faces[element_size / 4 - 1].get();
}

gpu::Shader *DRW_shader_mesh_compress_normals_get(const bool use_hq)
{
  return use_hq ? ShaderCache::get().mesh_compress_normals_hq_sh.get() :
                  ShaderCache::get().mesh_compress_normals_lq_sh.get();
}

gpu::Shader *DRW_shader_subdiv_get(SubdivShaderType shader_type)
{
  BLI_assert(!ELEM(shader_type, SubdivShaderType::COMP_CUSTOM_DATA_INTERP));
  return ShaderCache::get().subdiv_sh[uint(shader_type)].get();
}

gpu::Shader *DRW_shader_subdiv_custom_data_get(GPUVertCompType comp_type, int dimensions)
{
  BLI_assert(dimensions >= 1 && dimensions <= SHADER_CUSTOM_DATA_INTERP_MAX_DIMENSIONS);
  if (comp_type == GPU_COMP_U16) {
    BLI_assert(dimensions == 4);
  }
  BLI_assert(ELEM(comp_type, GPU_COMP_U16, GPU_COMP_I32, GPU_COMP_F32));

  return ShaderCache::get().subdiv_custom_data_sh[dimensions - 1][comp_type].get();
}

gpu::Shader *DRW_shader_subdiv_interp_corner_normals_get(bool use_hq)
{
  return use_hq ? ShaderCache::get().subdiv_interp_corner_normals_hq_sh.get() :
                  ShaderCache::get().subdiv_interp_corner_normals_lq_sh.get();
}

void DRW_shaders_free()
{
  GPU_shader_unbind();
  ShaderCache::release();
}

}  // namespace blender
