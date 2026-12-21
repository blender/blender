/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "DNA_customdata_types.h"

#include "BLI_math_base_c.hh"

#include "rna_internal.hh" /* own include */

#ifdef RNA_RUNTIME

#  include "DNA_mesh_types.h"

#  include "BKE_anim_data.hh"
#  include "BKE_attribute.hh"
#  include "BKE_customdata.hh"
#  include "BKE_geometry_compare.hh"
#  include "BKE_mesh.h"
#  include "BKE_mesh.hh"
#  include "BKE_mesh_edges.hh"
#  include "BKE_mesh_mapping.hh"
#  include "BKE_mesh_runtime.hh"
#  include "BKE_mesh_tangent.hh"
#  include "BKE_report.hh"

#  include "ED_mesh.hh"

#  include "DEG_depsgraph.hh"

#  include "WM_api.hh"

namespace blender {

static const char *rna_Mesh_unit_test_compare(Mesh *mesh, Mesh *mesh2, float threshold)
{
  using namespace bke::compare_geometry;
  const std::optional<GeoMismatch> mismatch = compare_meshes(*mesh, *mesh2, threshold);

  if (!mismatch) {
    return "Same";
  }

  return mismatch_to_string(mismatch.value());
}

static void rna_Mesh_sharp_from_angle_set(Mesh *mesh, const float angle)
{
  mesh->attributes_for_write().remove("sharp_edge");
  mesh->attributes_for_write().remove("sharp_face");
  bke::mesh_sharp_edges_set_from_angle(*mesh, angle);
  DEG_id_tag_update(&mesh->id, ID_RECALC_GEOMETRY);
}

static void rna_Mesh_calc_tangents(Mesh *mesh, ReportList *reports, const char *uvmap)
{
  float4 *r_looptangents;
  if (CustomData_has_layer(&mesh->corner_data, CD_MLOOPTANGENT)) {
    r_looptangents = static_cast<float4 *>(
        CustomData_get_layer_for_write(&mesh->corner_data, CD_MLOOPTANGENT, mesh->corners_num));
    memset(reinterpret_cast<void *>(r_looptangents), 0, sizeof(float4) * mesh->corners_num);
  }
  else {
    r_looptangents = static_cast<float4 *>(CustomData_add_layer(
        &mesh->corner_data, CD_MLOOPTANGENT, CD_SET_DEFAULT, mesh->corners_num));
    CustomData_set_layer_flag(&mesh->corner_data, CD_MLOOPTANGENT, CD_FLAG_TEMPORARY);
  }

  if (!uvmap) {
    uvmap = mesh->active_uv_map_name().c_str();
  }

  const bke::AttributeAccessor attributes = mesh->attributes();
  const VArraySpan uv_map = *attributes.lookup<float2>(uvmap, bke::AttrDomain::Corner);
  if (uv_map.is_empty()) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Tangent space computation needs a UV Map, \"%s\" not found, aborting",
                uvmap);
    return;
  }

  bke::mesh::calc_uv_tangent_tris_quads(mesh->vert_positions(),
                                        mesh->faces(),
                                        mesh->corner_verts(),
                                        mesh->corner_normals(),
                                        uv_map,
                                        {r_looptangents, mesh->corners_num},
                                        reports);
}

static void rna_Mesh_free_tangents(Mesh *mesh)
{
  CustomData_free_layers(&mesh->corner_data, CD_MLOOPTANGENT);
}

static void rna_Mesh_calc_corner_tri(Mesh *mesh)
{
  mesh->corner_tris();
}

static void rna_Mesh_calc_smooth_groups(Mesh *mesh,
                                        bool use_bitflags,
                                        bool use_boundary_vertices_for_bitflags,
                                        int **r_poly_group,
                                        int *r_poly_group_num,
                                        int *r_group_total)
{
  *r_poly_group_num = mesh->faces_num;
  const bke::AttributeAccessor attributes = mesh->attributes();
  const VArraySpan sharp_edges = *attributes.lookup<bool>("sharp_edge", bke::AttrDomain::Edge);
  const VArraySpan sharp_faces = *attributes.lookup<bool>("sharp_face", bke::AttrDomain::Face);
  if (use_bitflags) {
    *r_poly_group = BKE_mesh_calc_smoothgroups_bitflags(mesh->edges_num,
                                                        mesh->verts_num,
                                                        mesh->faces(),
                                                        mesh->corner_edges(),
                                                        mesh->corner_verts(),
                                                        sharp_edges,
                                                        sharp_faces,
                                                        use_boundary_vertices_for_bitflags,
                                                        r_group_total);
  }
  else {
    *r_poly_group = BKE_mesh_calc_smoothgroups(mesh->edges_num,
                                               mesh->faces(),
                                               mesh->corner_edges(),
                                               sharp_edges,
                                               sharp_faces,
                                               r_group_total);
  }
}

static void rna_Mesh_normals_split_custom_set(Mesh *mesh,
                                              ReportList *reports,
                                              const float *normals,
                                              int normals_num)
{
  float3 *corner_normals = reinterpret_cast<float3 *>(const_cast<float *>(normals));
  const int numloops = mesh->corners_num;
  if (normals_num != numloops * 3) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Number of custom normals is not number of loops (%f / %d)",
                float(normals_num) / 3.0f,
                numloops);
    return;
  }

  bke::mesh_set_custom_normals(*mesh, {corner_normals, numloops});

  DEG_id_tag_update(&mesh->id, 0);
}

static void rna_Mesh_normals_split_custom_set_from_vertices(Mesh *mesh,
                                                            ReportList *reports,
                                                            const float *normals,
                                                            int normals_num)
{
  float3 *vert_normals = reinterpret_cast<float3 *>(const_cast<float *>(normals));
  const int numverts = mesh->verts_num;
  if (normals_num != numverts * 3) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Number of custom normals is not number of vertices (%f / %d)",
                float(normals_num) / 3.0f,
                numverts);
    return;
  }

  bke::mesh_set_custom_normals_from_verts(*mesh, {vert_normals, numverts});

  DEG_id_tag_update(&mesh->id, 0);
}

static void rna_Mesh_transform(Mesh *mesh, const float mat[16], bool shape_keys)
{
  bke::mesh_transform(*mesh, float4x4(mat), shape_keys);

  DEG_id_tag_update(&mesh->id, 0);
}

static void rna_Mesh_flip_normals(Mesh *mesh)
{
  bke::mesh_flip_faces(*mesh, IndexMask(mesh->faces_num));
  BKE_mesh_tessface_clear(mesh);
  BKE_mesh_runtime_clear_geometry(mesh);
  DEG_id_tag_update(&mesh->id, 0);
}

static void rna_Mesh_update(Mesh *mesh,
                            bContext *C,
                            const bool calc_edges,
                            const bool calc_edges_loose)
{
  if (calc_edges || ((mesh->faces_num || mesh->totface_legacy) && mesh->edges_num == 0)) {
    bke::mesh_calc_edges(*mesh, calc_edges, true);
  }

  if (calc_edges_loose) {
    mesh->runtime->loose_edges_cache.tag_dirty();
  }

  /* Default state is not to have tessface's so make sure this is the case. */
  BKE_mesh_tessface_clear(mesh);

  mesh->runtime->vert_normals_cache.tag_dirty();
  mesh->runtime->face_normals_cache.tag_dirty();
  mesh->runtime->corner_normals_cache.tag_dirty();
  mesh->runtime->vert_normals_true_cache.tag_dirty();
  mesh->runtime->face_normals_true_cache.tag_dirty();

  DEG_id_tag_update(&mesh->id, 0);
  WM_event_add_notifier(C, NC_GEOM | ND_DATA, mesh);
}

static void rna_Mesh_update_gpu_tag(Mesh *mesh)
{
  BKE_mesh_batch_cache_dirty_tag(mesh, BKE_MESH_BATCH_DIRTY_ALL);
}

static void rna_Mesh_count_selected_items(Mesh *mesh, int r_count[3])
{
  BKE_mesh_count_selected_items(mesh, r_count);
}

static void rna_Mesh_clear_geometry(Mesh *mesh)
{
  BKE_mesh_clear_geometry_and_metadata(mesh);
  BKE_animdata_free(&mesh->id, false);

  bke::mesh_ensure_required_data_layers(*mesh);

  DEG_id_tag_update(&mesh->id, ID_RECALC_GEOMETRY_ALL_MODES);
  WM_main_add_notifier(NC_GEOM | ND_DATA, mesh);
}

static bool rna_Mesh_validate(Mesh *mesh, const bool verbose, const bool /*clean_customdata*/)
{
  return !bke::mesh_validate(*mesh, verbose);
}

static bool rna_Mesh_validate_material_indices(Mesh *mesh)
{
  return !bke::mesh_validate_material_indices(*mesh);
}

}  // namespace blender

#else

namespace blender {

void RNA_api_mesh(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("transform", "rna_Mesh_transform");
  func.description(
      "Transform mesh vertices by a matrix "
      "(Warning: inverts normals if matrix is negative)");
  func.add_float_array("matrix", {4, 4}, PROP_MATRIX)
      .label("")
      .description("Matrix")
      .soft_range(0.0f, 0.0f)
      .step(1)
      .required();
  func.add_bool("shape_keys").label("").description("Transform Shape Keys");

  func = srna.add_function("flip_normals", "rna_Mesh_flip_normals");
  func.description(
      "Invert winding of all polygons "
      "(clears tessellation, does not handle custom normals)");

  func = srna.add_function("set_sharp_from_angle", "rna_Mesh_sharp_from_angle_set");
  func.description(
      "Reset and fill the \"sharp_edge\" attribute based on the angle "
      "of faces neighboring manifold edges");
  func.add_float("angle")
      .label("Angle")
      .description("Angle between faces beyond which edges are marked sharp")
      .default_value(M_PI)
      .range(0.0f, M_PI)
      .step(1);

  func = srna.add_function("split_faces", "ED_mesh_split_faces");
  func.description("Split faces based on the edge angle");

  func = srna.add_function("calc_tangents", "rna_Mesh_calc_tangents");
  func.use_reports().description(
      "Compute tangents and bitangent signs, to be used together with the custom normals "
      "to get a complete tangent space for normal mapping "
      "(custom normals are also computed if not yet present)");
  func.add_string("uvmap")
      .label("")
      .description("Name of the UV map to use for tangent space computation")
      .maxlength(MAX_CUSTOMDATA_LAYER_NAME_NO_PREFIX);

  func = srna.add_function("free_tangents", "rna_Mesh_free_tangents");
  func.description("Free tangents");

  func = srna.add_function("calc_loop_triangles", "rna_Mesh_calc_corner_tri");
  func.description("Calculate loop triangle tessellation (supports editmode too)");

  func = srna.add_function("calc_smooth_groups", "rna_Mesh_calc_smooth_groups");
  func.description("Calculate smooth groups from sharp edges");
  func.add_bool("use_bitflags")
      .label("")
      .description("Produce bitflags groups instead of simple numeric values");
  func.add_bool("use_boundary_vertices_for_bitflags")
      .label("")
      .description(
          "Also consider different smoothgroups sharing only vertices (but without any common "
          "edge) "
          "as neighbors, preventing them from sharing the same bitflag value. Only effective when "
          "``use_bitflags`` is set. "
          "WARNING: Will overflow (run out of available bits) easily with some types of topology, "
          "e.g. large fans of sharp edges");
  /* return values */
  func.add_int_array("poly_groups", 1)
      .dynamic()
      .label("")
      .description("Smooth Groups")
      .soft_range(0, 0)
      .output();
  func.add_int("groups")
      .label("groups")
      .description("Total number of groups")
      .range(0, INT_MAX)
      .output();

  func = srna.add_function("normals_split_custom_set", "rna_Mesh_normals_split_custom_set");
  func.description(
          "Define custom normals of this mesh "
          "(use zero-vectors to keep auto ones)")
      .use_reports();
  /* TODO: see how array size of 0 works, this shouldn't be used. */
  func.add_float_array("normals", {1, 3})
      .label("")
      .description("Normals")
      .range(-1.0f, 1.0f)
      .soft_range(0.0f, 0.0f)
      .step(1)
      .dynamic()
      .required();

  func = srna.add_function("normals_split_custom_set_from_vertices",
                           "rna_Mesh_normals_split_custom_set_from_vertices");
  func.description(
          "Define custom normals of this mesh, from vertices' normals "
          "(use zero-vectors to keep auto ones)")
      .use_reports();
  /* TODO: see how array size of 0 works, this shouldn't be used. */
  func.add_float_array("normals", {1, 3})
      .label("")
      .description("Normals")
      .range(-1.0f, 1.0f)
      .soft_range(0.0f, 0.0f)
      .step(1)
      .dynamic()
      .required();

  func = srna.add_function("update", "rna_Mesh_update");
  func.add_bool("calc_edges").label("Calculate Edges").description("Force recalculation of edges");
  func.add_bool("calc_edges_loose")
      .label("Calculate Loose Edges")
      .description("Calculate the loose state of each edge");
  func.use_context();

  srna.add_function("update_gpu_tag", "rna_Mesh_update_gpu_tag");

  func = srna.add_function("unit_test_compare", "rna_Mesh_unit_test_compare");
  func.add_pointer("mesh").struct_type("Mesh").label("").description("Mesh to compare to");
  func.add_float("threshold", PROP_FACTOR)
      .label("Threshold")
      .description("Comparison tolerance threshold")
      .default_value(FLT_EPSILON * 60)
      .range(0.0f, FLT_MAX)
      .step(1);
  /* return value */
  func.add_string("result")
      .label("Return value")
      .description("String description of result of comparison")
      .maxlength(64)
      .default_value("nothing")
      .function_return();

  func = srna.add_function("clear_geometry", "rna_Mesh_clear_geometry");
  func.description(
      "Remove all geometry from the mesh. Note that this does not free shape keys or materials.");

  func = srna.add_function("validate", "rna_Mesh_validate");
  func.description(
      "Validate geometry, return True when the mesh has had "
      "invalid geometry corrected/removed");
  func.add_bool("verbose").label("Verbose").description(
      "Output information about the errors found");
  func.add_bool("clean_customdata")
      .label("Clean Custom Data")
      .description("Deprecated, has no effect")
      .default_value(true);
  func.add_bool("result").label("Result").function_return();

  func = srna.add_function("validate_material_indices", "rna_Mesh_validate_material_indices");
  func.description(
      "Validate material indices of polygons, return True when the mesh has had "
      "invalid indices corrected (to default 0)");
  func.add_bool("result").label("Result").function_return();

  func = srna.add_function("count_selected_items", "rna_Mesh_count_selected_items ");
  func.description("Return the number of selected items (vert, edge, face)");
  func.add_int_array("result", 3, PROP_XYZ)
      .label("Result")
      .description(nullptr)
      .range(0, INT_MAX)
      .function_output();
}

}  // namespace blender

#endif
