/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_mesh_types.h"
#include "DNA_meshdata_types.h"

#include "BKE_attribute.h"
#include "BKE_editmesh.hh"
#include "BKE_mesh_types.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "RNA_types.hh"

#include "rna_internal.hh"

#include "WM_types.hh"

namespace blender {

static const EnumPropertyItem rna_enum_mesh_delimit_mode_items_data[] = {
    {BMO_DELIM_NORMAL, "NORMAL", 0, "Normal", "Delimit by face directions"},
    {BMO_DELIM_MATERIAL, "MATERIAL", 0, "Material", "Delimit by face material"},
    {BMO_DELIM_SEAM, "SEAM", 0, "Seam", "Delimit by edge seams"},
    {BMO_DELIM_SHARP, "SHARP", 0, "Sharp", "Delimit by sharp edges"},
    {BMO_DELIM_UV, "UV", 0, "UVs", "Delimit by UV coordinates"},
};

const Span<EnumPropertyItem> rna_enum_mesh_delimit_mode_items =
    rna_enum_mesh_delimit_mode_items_data;

static const EnumPropertyItem rna_enum_mesh_walk_delimit_edge_loop_items_data[] = {
    {BMW_DELIMIT_EDGE_MARK_SEAM, "SEAM", 0, "Seam", "Delimit edge loop selection at seams"},
    {BMW_DELIMIT_EDGE_MARK_SHARP,
     "SHARP",
     0,
     "Sharp",
     "Delimit edge loop selection at sharp edges"},
    {BMW_DELIMIT_EDGE_LOOP_NGONS, "NGONS", 0, "N-gons", "Stop boundary selection at n-gons"},
    {BMW_DELIMIT_EDGE_LOOP_INNER_CORNERS,
     "INNER_CORNERS",
     0,
     "Inner Corners",
     "Stop boundary selection at vertices with more than three edges"},
    {BMW_DELIMIT_EDGE_LOOP_OUTER_CORNERS,
     "OUTER_CORNERS",
     0,
     "Outer Corners",
     "Stop boundary selection at vertices with two edges when they share a face that is not an "
     "n-gon"},
};

const Span<EnumPropertyItem> rna_enum_mesh_walk_delimit_edge_loop_items =
    rna_enum_mesh_walk_delimit_edge_loop_items_data;

static const EnumPropertyItem rna_enum_mesh_walk_delimit_edge_ring_items_data[] = {
    {BMW_DELIMIT_EDGE_MARK_SEAM, "SEAM", 0, "Seam", "Delimit edge ring selection at seams"},
    {BMW_DELIMIT_EDGE_MARK_SHARP,
     "SHARP",
     0,
     "Sharp",
     "Delimit edge ring selection at sharp edges"},
    {BMW_DELIMIT_FACE_MARK_MATERIAL,
     "MATERIAL",
     0,
     "Material",
     "Delimit edge ring selection at material boundaries"},
    {BMW_DELIMIT_EDGE_RING_NGONS,
     "NGONS",
     0,
     "N-gons",
     "Allow edge ring selection to step over n-gons with an even number of sides"},
};

const Span<EnumPropertyItem> rna_enum_mesh_walk_delimit_edge_ring_items =
    rna_enum_mesh_walk_delimit_edge_ring_items_data;

static const EnumPropertyItem rna_enum_mesh_walk_delimit_face_loop_items_data[] = {
    {BMW_DELIMIT_EDGE_MARK_SEAM, "SEAM", 0, "Seam", "Delimit face loop selection at seams"},
    {BMW_DELIMIT_EDGE_MARK_SHARP,
     "SHARP",
     0,
     "Sharp",
     "Delimit face loop selection at sharp edges"},
    {BMW_DELIMIT_FACE_MARK_MATERIAL,
     "MATERIAL",
     0,
     "Material",
     "Delimit face loop selection at material boundaries"},
};

const Span<EnumPropertyItem> rna_enum_mesh_walk_delimit_face_loop_items =
    rna_enum_mesh_walk_delimit_face_loop_items_data;

static const EnumPropertyItem rna_enum_mesh_remesh_mode_items[] = {
    {REMESH_VOXEL, "VOXEL", 0, "Voxel", "Use the voxel remesher"},
    {REMESH_QUAD, "QUAD", 0, "Quad", "Use the quad remesher"},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "DNA_material_types.h"
#  include "DNA_scene_types.h"
#  include "DNA_world_types.h"

#  include "BLI_math_geom_c.hh"
#  include "BLI_math_vector_c.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

#  include "BKE_anonymous_attribute_id.hh"
#  include "BKE_attribute.hh"
#  include "BKE_attribute_legacy_convert.hh"
#  include "BKE_customdata.hh"
#  include "BKE_lib_id.hh"
#  include "BKE_main.hh"
#  include "BKE_mesh.hh"
#  include "BKE_mesh_runtime.hh"
#  include "BKE_report.hh"

#  include "DEG_depsgraph.hh"

#  include "ED_mesh.hh" /* XXX Bad level call */

#  include "WM_api.hh"

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Generic Helpers
 * \{ */

static Mesh *rna_mesh(const PointerRNA *ptr)
{
  Mesh *mesh = id_cast<Mesh *>(ptr->owner_id);
  return mesh;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Generic CustomData Layer Functions
 * \{ */

static bool rna_Mesh_has_custom_normals_get(PointerRNA *ptr)
{
  Mesh *mesh = static_cast<Mesh *>(ptr->data);
  return BKE_mesh_has_custom_loop_normals(mesh);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Update Callbacks
 *
 * \note Skipping meshes without users is a simple way to avoid updates on newly created meshes.
 * This speeds up importers that manipulate mesh data before linking it to an object & collection.
 *
 * \{ */

/**
 * \warning This calls `DEG_id_tag_update(id, 0)` which is something that should be phased out
 * (see #deg_graph_node_tag_zero), for now it's kept since changes to updates must be carefully
 * tested to make sure there aren't any regressions.
 *
 * This function should be replaced with more specific update flags where possible.
 */
static void rna_Mesh_update_data_legacy_deg_tag_all(Main * /*bmain*/,
                                                    Scene * /*scene*/,
                                                    PointerRNA *ptr)
{
  ID *id = ptr->owner_id;
  if (id->us <= 0) { /* See note in section heading. */
    return;
  }

  DEG_id_tag_update(id, 0);
  WM_main_add_notifier(NC_GEOM | ND_DATA, id);
}

static void rna_Mesh_update_geom_and_params(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;
  if (id->us <= 0) { /* See note in section heading. */
    return;
  }

  DEG_id_tag_update(id, ID_RECALC_GEOMETRY | ID_RECALC_PARAMETERS);
  WM_main_add_notifier(NC_GEOM | ND_DATA, id);
}

static void rna_Mesh_update_data_edit_weight(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  BKE_mesh_batch_cache_dirty_tag(rna_mesh(ptr), BKE_MESH_BATCH_DIRTY_ALL);

  rna_Mesh_update_data_legacy_deg_tag_all(bmain, scene, ptr);
}

static void rna_Mesh_update_data_edit_active_color(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  BKE_mesh_batch_cache_dirty_tag(rna_mesh(ptr), BKE_MESH_BATCH_DIRTY_ALL);

  rna_Mesh_update_data_legacy_deg_tag_all(bmain, scene, ptr);
}
static void rna_Mesh_update_select(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;
  if (id->us <= 0) { /* See note in section heading. */
    return;
  }

  WM_main_add_notifier(NC_GEOM | ND_SELECT, id);
}

void rna_Mesh_update_draw(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;
  if (id->us <= 0) { /* See note in section heading. */
    return;
  }

  WM_main_add_notifier(NC_GEOM | ND_DATA, id);
}

static void rna_Mesh_update_bone_selection_mode(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Mesh *mesh = static_cast<Mesh *>(ptr->data);
  mesh->editflag &= ~ME_EDIT_PAINT_VERT_SEL;
  mesh->editflag &= ~ME_EDIT_PAINT_FACE_SEL;

  BKE_mesh_batch_cache_dirty_tag(mesh, BKE_MESH_BATCH_DIRTY_ALL);

  rna_Mesh_update_draw(bmain, scene, ptr);
}

static void rna_Mesh_update_vertmask(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Mesh *mesh = static_cast<Mesh *>(ptr->data);
  if ((mesh->editflag & ME_EDIT_PAINT_VERT_SEL) && (mesh->editflag & ME_EDIT_PAINT_FACE_SEL)) {
    mesh->editflag &= ~ME_EDIT_PAINT_FACE_SEL;
  }

  BKE_mesh_batch_cache_dirty_tag(mesh, BKE_MESH_BATCH_DIRTY_ALL);

  rna_Mesh_update_draw(bmain, scene, ptr);
}

static void rna_Mesh_update_facemask(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Mesh *mesh = static_cast<Mesh *>(ptr->data);
  if ((mesh->editflag & ME_EDIT_PAINT_VERT_SEL) && (mesh->editflag & ME_EDIT_PAINT_FACE_SEL)) {
    mesh->editflag &= ~ME_EDIT_PAINT_VERT_SEL;
  }

  BKE_mesh_batch_cache_dirty_tag(mesh, BKE_MESH_BATCH_DIRTY_ALL);

  rna_Mesh_update_draw(bmain, scene, ptr);
}

static void rna_Mesh_update_positions_tag(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_Mesh_update_data_legacy_deg_tag_all(bmain, scene, ptr);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Property get/set Callbacks
 * \{ */

static int rna_MeshVertex_index_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const float3 *position = static_cast<const float3 *>(ptr->data);
  const int index = int(position - mesh->vert_positions().data());
  BLI_assert(index >= 0);
  BLI_assert(index < mesh->verts_num);
  return index;
}

static int rna_MeshEdge_index_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int2 *edge = static_cast<const int2 *>(ptr->data);
  const int2 *edges = mesh->edges().data();
  const int index = int(edge - edges);
  BLI_assert(index >= 0);
  BLI_assert(index < mesh->edges_num);
  return index;
}

static int rna_MeshPolygon_index_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int *face_offset = static_cast<const int *>(ptr->data);
  const int index = int(face_offset - mesh->face_offsets().data());
  BLI_assert(index >= 0);
  BLI_assert(index < mesh->faces_num);
  return index;
}

static int rna_MeshLoop_index_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int *corner_vert = static_cast<const int *>(ptr->data);
  const int index = int(corner_vert - mesh->corner_verts().data());
  BLI_assert(index >= 0);
  BLI_assert(index < mesh->corners_num);
  return index;
}

static int rna_MeshLoopTriangle_index_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int3 *tri = static_cast<const int3 *>(ptr->data);
  const int index = int(tri - mesh->corner_tris().data());
  BLI_assert(index >= 0);
  BLI_assert(index < BKE_mesh_runtime_corner_tris_len(mesh));
  return index;
}

static int rna_MeshLoopTriangle_polygon_index_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshLoopTriangle_index_get(ptr);
  return mesh->corner_tri_faces()[index];
}

static void rna_Mesh_loop_triangles_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const Span<int3> corner_tris = mesh->corner_tris();
  rna_iterator_array_begin(iter,
                           ptr,
                           const_cast<int3 *>(corner_tris.data()),
                           sizeof(int3),
                           corner_tris.size(),
                           false,
                           nullptr);
}

static int rna_Mesh_loop_triangles_length(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  return BKE_mesh_runtime_corner_tris_len(mesh);
}

bool rna_Mesh_loop_triangles_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  if (index < 0 || index >= BKE_mesh_runtime_corner_tris_len(mesh)) {
    return false;
  }
  /* Casting away const is okay because this RNA type doesn't allow changing the value. */
  rna_pointer_create_with_ancestors(
      *ptr, RNA_MeshLoopTriangle, const_cast<int3 *>(&mesh->corner_tris()[index]), *r_ptr);
  return true;
}

static void rna_Mesh_loop_triangle_polygons_begin(CollectionPropertyIterator *iter,
                                                  PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  rna_iterator_array_begin(iter,
                           ptr,
                           const_cast<int *>(mesh->corner_tri_faces().data()),
                           sizeof(int),
                           BKE_mesh_runtime_corner_tris_len(mesh),
                           false,
                           nullptr);
}

bool rna_Mesh_loop_triangle_polygons_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  if (index < 0 || index >= BKE_mesh_runtime_corner_tris_len(mesh)) {
    return false;
  }
  /* Casting away const is okay because this RNA type doesn't allow changing the value. */
  rna_pointer_create_with_ancestors(
      *ptr, RNA_ReadOnlyInteger, const_cast<int *>(&mesh->corner_tri_faces()[index]), *r_ptr);
  return true;
}

static void rna_MeshVertex_co_get(PointerRNA *ptr, float *value)
{
  copy_v3_v3(value, static_cast<const float *>(ptr->data));
}

static void rna_MeshVertex_co_set(PointerRNA *ptr, const float *value)
{
  copy_v3_v3(static_cast<float *>(ptr->data), value);
  Mesh *mesh = rna_mesh(ptr);
  mesh->tag_positions_changed();
}

static void rna_MeshVertex_normal_get(PointerRNA *ptr, float *value)
{
  Mesh *mesh = rna_mesh(ptr);
  const Span<float3> vert_normals = mesh->vert_normals();
  const int index = rna_MeshVertex_index_get(ptr);
  copy_v3_v3(value, vert_normals[index]);
}

static bool rna_MeshVertex_hide_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const bke::AttributeAccessor attributes = mesh->attributes();
  const VArray hide_vert = *attributes.lookup_or_default<bool>(
      ".hide_vert", bke::AttrDomain::Point, false);
  const int index = rna_MeshVertex_index_get(ptr);
  return hide_vert[index];
}

static void rna_MeshVertex_hide_set(PointerRNA *ptr, bool value)
{
  Mesh *mesh = rna_mesh(ptr);
  bke::MutableAttributeAccessor attributes = mesh->attributes_for_write();
  bke::AttributeWriter hide_vert = attributes.ensure_for_write<bool>(
      ".hide_vert", bke::AttrDomain::Point, bke::AttributeInitDefaultValue());
  const int index = rna_MeshVertex_index_get(ptr);
  hide_vert.varray.set(index, value);
  hide_vert.finish();
}

static bool rna_MeshVertex_select_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshVertex_index_get(ptr);
  const bke::AttributeAccessor attributes = mesh->attributes();
  const VArray select_vert = *attributes.lookup_or_default<bool>(
      ".select_vert", bke::AttrDomain::Point, false);
  return select_vert[index];
}

static void rna_MeshVertex_select_set(PointerRNA *ptr, bool value)
{
  Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshVertex_index_get(ptr);
  bke::MutableAttributeAccessor attributes = mesh->attributes_for_write();
  bke::AttributeWriter select_vert = attributes.ensure_for_write<bool>(
      ".select_vert", bke::AttrDomain::Point, bke::AttributeInitDefaultValue());
  select_vert.varray.set(index, value);
  select_vert.finish();
}

static int rna_MeshLoop_vertex_index_get(PointerRNA *ptr)
{
  return *static_cast<int *>(ptr->data);
}

static void rna_MeshLoop_vertex_index_set(PointerRNA *ptr, int value)
{
  *static_cast<int *>(ptr->data) = value;
}

static int rna_MeshLoop_edge_index_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshLoop_index_get(ptr);
  return mesh->corner_edges()[index];
}

static void rna_MeshLoop_edge_index_set(PointerRNA *ptr, int value)
{
  Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshLoop_index_get(ptr);
  mesh->corner_edges_for_write()[index] = value;
}

static void rna_MeshLoop_normal_get(PointerRNA *ptr, float *values)
{
  Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshLoop_index_get(ptr);
  copy_v3_v3(values, mesh->corner_normals()[index]);
}

static void rna_MeshLoop_tangent_get(PointerRNA *ptr, float *values)
{
  Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshLoop_index_get(ptr);
  const float4 *layer = static_cast<const float4 *>(
      CustomData_get_layer(&mesh->corner_data, CD_MLOOPTANGENT));

  if (!layer) {
    zero_v3(values);
  }
  else {
    copy_v3_v3(values, reinterpret_cast<const float *>(layer + index));
  }
}

static float rna_MeshLoop_bitangent_sign_get(PointerRNA *ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshLoop_index_get(ptr);
  const float4 *vec = static_cast<const float4 *>(
      CustomData_get_layer(&mesh->corner_data, CD_MLOOPTANGENT));

  return (vec) ? vec[index][3] : 0.0f;
}

static void rna_MeshLoop_bitangent_get(PointerRNA *ptr, float *values)
{
  Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshLoop_index_get(ptr);
  const float4 *vec = static_cast<const float4 *>(
      CustomData_get_layer(&mesh->corner_data, CD_MLOOPTANGENT));

  if (vec) {
    cross_v3_v3v3(values, mesh->corner_normals()[index], vec[index]);
    mul_v3_fl(values, vec[index][3]);
  }
  else {
    zero_v3(values);
  }
}

static void rna_MeshPolygon_normal_get(PointerRNA *ptr, float *values)
{
  Mesh *mesh = rna_mesh(ptr);
  const int poly_start = *(static_cast<const int *>(ptr->data));
  const int poly_size = *((static_cast<const int *>(ptr->data)) + 1) - poly_start;
  const Span<int> face_verts = mesh->corner_verts().slice(poly_start, poly_size);
  const float3 result = bke::mesh::face_normal_calc(mesh->vert_positions(), face_verts);
  copy_v3_v3(values, result);
}

static bool rna_MeshPolygon_hide_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshPolygon_index_get(ptr);
  const bke::AttributeAccessor attributes = mesh->attributes();
  const VArray hide_poly = *attributes.lookup_or_default<bool>(
      ".hide_poly", bke::AttrDomain::Face, false);
  return hide_poly[index];
}

static void rna_MeshPolygon_hide_set(PointerRNA *ptr, bool value)
{
  Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshPolygon_index_get(ptr);
  bke::MutableAttributeAccessor attributes = mesh->attributes_for_write();
  bke::AttributeWriter hide_poly = attributes.ensure_for_write<bool>(
      ".hide_poly", bke::AttrDomain::Face, bke::AttributeInitDefaultValue());
  hide_poly.varray.set(index, value);
  hide_poly.finish();
}

static bool rna_MeshPolygon_use_smooth_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshPolygon_index_get(ptr);
  const bke::AttributeAccessor attributes = mesh->attributes();
  const VArray sharp_face = *attributes.lookup_or_default<bool>(
      "sharp_face", bke::AttrDomain::Face, false);
  return !sharp_face[index];
}

static void rna_MeshPolygon_use_smooth_set(PointerRNA *ptr, bool value)
{
  Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshPolygon_index_get(ptr);
  bke::MutableAttributeAccessor attributes = mesh->attributes_for_write();
  bke::AttributeWriter sharp_face = attributes.ensure_for_write<bool>(
      "sharp_face", bke::AttrDomain::Face, bke::AttributeInitDefaultValue());
  sharp_face.varray.set(index, !value);
  sharp_face.finish();
}

static bool rna_MeshPolygon_select_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshPolygon_index_get(ptr);
  const bke::AttributeAccessor attributes = mesh->attributes();
  const VArray select_poly = *attributes.lookup_or_default<bool>(
      ".select_poly", bke::AttrDomain::Face, false);
  return select_poly[index];
}

static void rna_MeshPolygon_select_set(PointerRNA *ptr, bool value)
{
  Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshPolygon_index_get(ptr);
  bke::MutableAttributeAccessor attributes = mesh->attributes_for_write();
  bke::AttributeWriter select_poly = attributes.ensure_for_write<bool>(
      ".select_poly", bke::AttrDomain::Face, bke::AttributeInitDefaultValue());
  select_poly.varray.set(index, value);
  select_poly.finish();
}

static int rna_MeshPolygon_material_index_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const bke::AttributeAccessor attributes = mesh->attributes();
  const VArray material_index = *attributes.lookup_or_default<int>(
      "material_index", bke::AttrDomain::Face, 0);
  return material_index[rna_MeshPolygon_index_get(ptr)];
}

static void rna_MeshPolygon_material_index_set(PointerRNA *ptr, int value)
{
  Mesh *mesh = rna_mesh(ptr);
  bke::MutableAttributeAccessor attributes = mesh->attributes_for_write();
  bke::AttributeWriter material_index = attributes.ensure_for_write<int>("material_index",
                                                                         bke::AttrDomain::Face);
  material_index.varray.set(rna_MeshPolygon_index_get(ptr), max_ii(0, value));
  material_index.finish();
}

static void rna_MeshPolygon_center_get(PointerRNA *ptr, float *values)
{
  Mesh *mesh = rna_mesh(ptr);
  const int poly_start = *(static_cast<const int *>(ptr->data));
  const int poly_size = *((static_cast<const int *>(ptr->data)) + 1) - poly_start;
  const Span<int> face_verts = mesh->corner_verts().slice(poly_start, poly_size);
  const float3 result = bke::mesh::face_center_calc(mesh->vert_positions(), face_verts);
  copy_v3_v3(values, result);
}

static float rna_MeshPolygon_area_get(PointerRNA *ptr)
{
  Mesh *mesh = id_cast<Mesh *>(ptr->owner_id);
  const int poly_start = *(static_cast<const int *>(ptr->data));
  const int poly_size = *((static_cast<const int *>(ptr->data)) + 1) - poly_start;
  const Span<int> face_verts = mesh->corner_verts().slice(poly_start, poly_size);
  return bke::mesh::face_area_calc(mesh->vert_positions(), face_verts);
}

static void rna_MeshPolygon_flip(ID *id, MIntProperty *poly_offset_p)
{
  Mesh *mesh = id_cast<Mesh *>(id);
  const int index = reinterpret_cast<int *>(poly_offset_p) - mesh->faces().data().data();
  bke::mesh_flip_faces(*mesh, IndexMask(IndexRange(index, 1)));
  BKE_mesh_tessface_clear(mesh);
  BKE_mesh_runtime_clear_geometry(mesh);
}

static void rna_MeshLoopTriangle_verts_get(PointerRNA *ptr, int *values)
{
  Mesh *mesh = rna_mesh(ptr);
  const Span<int> corner_verts = mesh->corner_verts();
  int3 tri = *static_cast<int3 *>(ptr->data);
  values[0] = corner_verts[tri[0]];
  values[1] = corner_verts[tri[1]];
  values[2] = corner_verts[tri[2]];
}

static void rna_MeshLoopTriangle_normal_get(PointerRNA *ptr, float *values)
{
  Mesh *mesh = rna_mesh(ptr);
  int3 tri = *static_cast<int3 *>(ptr->data);
  const Span<float3> positions = mesh->vert_positions();
  const Span<int> corner_verts = mesh->corner_verts();
  const int v1 = corner_verts[tri[0]];
  const int v2 = corner_verts[tri[1]];
  const int v3 = corner_verts[tri[2]];

  normal_tri_v3(values, positions[v1], positions[v2], positions[v3]);
}

static void rna_MeshLoopTriangle_split_normals_get(PointerRNA *ptr, float *values)
{
  Mesh *mesh = rna_mesh(ptr);
  const Span<float3> corner_normals = mesh->corner_normals();
  const int3 tri = *static_cast<const int3 *>(ptr->data);
  copy_v3_v3(values + 0, corner_normals[tri[0]]);
  copy_v3_v3(values + 3, corner_normals[tri[1]]);
  copy_v3_v3(values + 6, corner_normals[tri[2]]);
}

static float rna_MeshLoopTriangle_area_get(PointerRNA *ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  int3 tri = *static_cast<int3 *>(ptr->data);
  const Span<float3> positions = mesh->vert_positions();
  const Span<int> corner_verts = mesh->corner_verts();
  const int v1 = corner_verts[tri[0]];
  const int v2 = corner_verts[tri[1]];
  const int v3 = corner_verts[tri[2]];
  return area_tri_v3(positions[v1], positions[v2], positions[v3]);
}

static void rna_MeshLoopColor_color_get(PointerRNA *ptr, float *values)
{
  MLoopCol *mlcol = static_cast<MLoopCol *>(ptr->data);

  values[0] = mlcol->r / 255.0f;
  values[1] = mlcol->g / 255.0f;
  values[2] = mlcol->b / 255.0f;
  values[3] = mlcol->a / 255.0f;
}

static void rna_MeshLoopColor_color_set(PointerRNA *ptr, const float *values)
{
  MLoopCol *mlcol = static_cast<MLoopCol *>(ptr->data);

  mlcol->r = round_fl_to_uchar_clamp(values[0] * 255.0f);
  mlcol->g = round_fl_to_uchar_clamp(values[1] * 255.0f);
  mlcol->b = round_fl_to_uchar_clamp(values[2] * 255.0f);
  mlcol->a = round_fl_to_uchar_clamp(values[3] * 255.0f);
}

static int rna_Mesh_texspace_editable(const PointerRNA *ptr, const char ** /*r_info*/)
{
  Mesh *mesh = static_cast<Mesh *>(ptr->data);
  return (mesh->texspace_flag & ME_TEXSPACE_FLAG_AUTO) ? PropertyFlag(0) : PROP_EDITABLE;
}

static void rna_Mesh_texspace_size_get(PointerRNA *ptr, float values[3])
{
  Mesh *mesh = static_cast<Mesh *>(ptr->data);

  BKE_mesh_texspace_ensure(mesh);

  copy_v3_v3(values, mesh->texspace_size);
}

static void rna_Mesh_texspace_location_get(PointerRNA *ptr, float values[3])
{
  Mesh *mesh = static_cast<Mesh *>(ptr->data);

  BKE_mesh_texspace_ensure(mesh);

  copy_v3_v3(values, mesh->texspace_location);
}

static void rna_MeshVertex_groups_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  MDeformVert *dverts = mesh->deform_verts_for_write().data();
  if (dverts) {
    const int index = rna_MeshVertex_index_get(ptr);
    MDeformVert *dvert = &dverts[index];

    rna_iterator_array_begin(
        iter, ptr, dvert->dw, sizeof(MDeformWeight), dvert->totweight, 0, nullptr);
  }
  else {
    rna_iterator_array_begin(iter, ptr, nullptr, 0, 0, 0, nullptr);
  }
}

static void rna_MeshVertex_undeformed_co_get(PointerRNA *ptr, float values[3])
{
  Mesh *mesh = rna_mesh(ptr);
  const float *position = static_cast<const float *>(ptr->data);
  const float3 *orco = static_cast<const float3 *>(
      CustomData_get_layer(&mesh->vert_data, CD_ORCO));

  if (orco) {
    const int index = rna_MeshVertex_index_get(ptr);
    /* orco is normalized to 0..1, we do inverse to match the vertex position */
    float texspace_location[3], texspace_size[3];

    BKE_mesh_texspace_get(
        mesh->texcomesh ? mesh->texcomesh : mesh, texspace_location, texspace_size);
    madd_v3_v3v3v3(values, texspace_location, orco[index], texspace_size);
  }
  else {
    copy_v3_v3(values, position);
  }
}

/* uv_layers */

static void rna_Mesh_uv_layers_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  rna_AttributeGroup_iterator_begin(
      iter, ptr, ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_FLOAT2, false);
}

PointerRNA rna_Mesh_uv_layers_iterator_get(CollectionPropertyIterator *iter)
{
  CustomDataLayer *layer = *static_cast<CustomDataLayer **>(rna_iterator_array_get(iter));
  return RNA_pointer_create_with_parent(iter->parent, RNA_MeshUVLoopLayer, layer);
}

static int rna_Mesh_uv_layers_length(PointerRNA *ptr)
{
  AttributeOwner owner = AttributeOwner::from_id(ptr->owner_id);
  return BKE_attributes_length(owner, ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_FLOAT2, false);
}

static void rna_Mesh_uv_layer_index_range(PointerRNA *ptr, int *min, int *max, int *, int *)
{
  AttributeOwner owner = AttributeOwner::from_id(ptr->owner_id);
  *min = 0;
  *max = std::max(
      BKE_attributes_length(owner, ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_FLOAT2, false) - 1, 0);
}

static PointerRNA rna_Mesh_uv_layer_active_get(PointerRNA *ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  PointerRNA attr_ptr = rna_AttributeGroup_lookup_string(
      *ptr, mesh->active_uv_map_name(), ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_FLOAT2);
  attr_ptr.type = RNA_MeshUVLoopLayer;
  return attr_ptr;
}

static void rna_Mesh_uv_layer_active_set(PointerRNA *ptr, PointerRNA value, ReportList *)
{
  Mesh *mesh = rna_mesh(ptr);
  mesh->uv_maps_active_set(rna_Attribute_name_get(value));
  BKE_mesh_tessface_clear(mesh);
}

static int rna_Mesh_uv_layer_active_index_get(PointerRNA *ptr)
{
  AttributeOwner owner = AttributeOwner::from_id(ptr->owner_id);
  return BKE_attribute_to_index(owner,
                                rna_mesh(ptr)->active_uv_map_name(),
                                ATTR_DOMAIN_MASK_CORNER,
                                CD_MASK_PROP_FLOAT2,
                                false);
}

static void rna_Mesh_uv_layer_active_index_set(PointerRNA *ptr, int value)
{
  AttributeOwner owner = AttributeOwner::from_id(ptr->owner_id);
  const std::optional<StringRef> name = BKE_attribute_from_index(
      owner, value, ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_FLOAT2, false);
  if (!name) {
    return;
  }
  Mesh *mesh = rna_mesh(ptr);
  mesh->uv_maps_active_set(*name);
  BKE_mesh_tessface_clear(mesh);
}

static PointerRNA rna_Mesh_uv_layer_default_get(PointerRNA *ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  PointerRNA attr_ptr = rna_AttributeGroup_lookup_string(
      *ptr, mesh->default_uv_map_name(), ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_FLOAT2);
  attr_ptr.type = RNA_MeshUVLoopLayer;
  return attr_ptr;
}

static void rna_Mesh_uv_layer_default_set(PointerRNA *ptr, PointerRNA value, ReportList *)
{
  Mesh *mesh = rna_mesh(ptr);
  mesh->uv_maps_default_set(rna_Attribute_name_get(value));
  BKE_mesh_tessface_clear(mesh);
}

static int rna_Mesh_uv_layer_default_index_get(PointerRNA *ptr)
{
  AttributeOwner owner = AttributeOwner::from_id(ptr->owner_id);
  return BKE_attribute_to_index(owner,
                                rna_mesh(ptr)->default_uv_map_name(),
                                ATTR_DOMAIN_MASK_CORNER,
                                CD_MASK_PROP_FLOAT2,
                                false);
}

static void rna_Mesh_uv_layer_default_index_set(PointerRNA *ptr, int value)
{
  AttributeOwner owner = AttributeOwner::from_id(ptr->owner_id);
  const std::optional<StringRef> name = BKE_attribute_from_index(
      owner, value, ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_FLOAT2, false);
  if (!name) {
    return;
  }
  Mesh *mesh = rna_mesh(ptr);
  mesh->uv_maps_default_set(*name);
  BKE_mesh_tessface_clear(mesh);
}

static PointerRNA rna_Mesh_uv_layer_clone_get(PointerRNA *ptr)
{
  PointerRNA attr_ptr = rna_AttributeGroup_lookup_string(
      *ptr, rna_mesh(ptr)->clone_uv_map_attribute, ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_FLOAT2);
  attr_ptr.type = RNA_MeshUVLoopLayer;
  return attr_ptr;
}

static void rna_Mesh_uv_layer_clone_set(PointerRNA *ptr, PointerRNA value, ReportList *)
{
  Mesh *mesh = rna_mesh(ptr);
  const StringRefNull name = rna_Attribute_name_get(value);
  MEM_SAFE_DELETE(mesh->clone_uv_map_attribute);
  if (name.is_empty()) {
    return;
  }
  mesh->clone_uv_map_attribute = BLI_strdupn(name.c_str(), name.size());
  BKE_mesh_tessface_clear(mesh);
}

static int rna_Mesh_uv_layer_clone_index_get(PointerRNA *ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  const VectorSet<StringRefNull> names = mesh->uv_map_names();
  if (!names.contains_as(mesh->clone_uv_map_attribute)) {
    return 0;
  }
  return names.index_of_as(mesh->clone_uv_map_attribute);
}

static void rna_Mesh_uv_layer_clone_index_set(PointerRNA *ptr, int value)
{
  Mesh *mesh = rna_mesh(ptr);
  MEM_SAFE_DELETE(mesh->clone_uv_map_attribute);
  const VectorSet<StringRefNull> names = mesh->uv_map_names();
  if (!names.index_range().contains(value)) {
    return;
  }
  mesh->clone_uv_map_attribute = BLI_strdupn(names[value].c_str(), names[value].size());
  BKE_mesh_tessface_clear(mesh);
}

static PointerRNA rna_Mesh_uv_layer_stencil_get(PointerRNA *ptr)
{
  PointerRNA attr_ptr = rna_AttributeGroup_lookup_string(
      *ptr, rna_mesh(ptr)->stencil_uv_map_attribute, ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_FLOAT2);
  attr_ptr.type = RNA_MeshUVLoopLayer;
  return attr_ptr;
}

static void rna_Mesh_uv_layer_stencil_set(PointerRNA *ptr, PointerRNA value, ReportList *)
{
  Mesh *mesh = rna_mesh(ptr);
  const StringRefNull name = rna_Attribute_name_get(value);
  MEM_SAFE_DELETE(mesh->stencil_uv_map_attribute);
  if (name.is_empty()) {
    return;
  }
  mesh->stencil_uv_map_attribute = BLI_strdupn(name.c_str(), name.size());
  BKE_mesh_tessface_clear(mesh);
}

static int rna_Mesh_uv_layer_stencil_index_get(PointerRNA *ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  const VectorSet<StringRefNull> names = mesh->uv_map_names();
  if (!names.contains_as(mesh->stencil_uv_map_attribute)) {
    return 0;
  }
  return names.index_of_as(mesh->stencil_uv_map_attribute);
}

static void rna_Mesh_uv_layer_stencil_index_set(PointerRNA *ptr, int value)
{
  Mesh *mesh = rna_mesh(ptr);
  MEM_SAFE_DELETE(mesh->stencil_uv_map_attribute);
  const VectorSet<StringRefNull> names = mesh->uv_map_names();
  if (!names.index_range().contains(value)) {
    return;
  }
  mesh->stencil_uv_map_attribute = BLI_strdupn(names[value].c_str(), names[value].size());
  BKE_mesh_tessface_clear(mesh);
}

/* MeshUVLoopLayer */

static std::optional<std::string> rna_MeshUVLoopLayer_path(const PointerRNA *ptr)
{
  const StringRefNull name = rna_Attribute_name_get(*ptr);
  return fmt::format("uv_layers[\"{}\"]", BLI_str_escape(name.c_str()));
}

static void bool_layer_begin(CollectionPropertyIterator *iter,
                             PointerRNA *ptr,
                             StringRef (*layername_func)(const StringRef uv_name, char *buffer))
{
  Mesh *mesh = rna_mesh(ptr);
  if (BKE_editmesh_bmesh_get(mesh)) {
    rna_iterator_array_begin(iter, ptr, nullptr, 0, 0, 0, nullptr);
    return;
  }
  char buffer[MAX_CUSTOMDATA_LAYER_NAME];
  const StringRef name = rna_Attribute_name_get(*ptr);
  PointerRNA bool_ptr = rna_AttributeGroup_lookup_string(RNA_id_pointer_create(&mesh->id),
                                                         layername_func(name, buffer),
                                                         ATTR_DOMAIN_MASK_CORNER,
                                                         CD_MASK_PROP_BOOL);
  if (!bool_ptr) {
    rna_iterator_array_begin(iter, ptr, nullptr, 0, 0, 0, nullptr);
    return;
  }
  rna_Attribute_data_begin(iter, &bool_ptr);
}

static int bool_layer_length(PointerRNA *ptr,
                             StringRef (*layername_func)(const StringRef uv_name, char *buffer))
{
  char buffer[MAX_CUSTOMDATA_LAYER_NAME];
  Mesh *mesh = rna_mesh(ptr);
  const StringRef name = rna_Attribute_name_get(*ptr);
  PointerRNA bool_ptr = rna_AttributeGroup_lookup_string(RNA_id_pointer_create(&mesh->id),
                                                         layername_func(name, buffer),
                                                         ATTR_DOMAIN_MASK_CORNER,
                                                         CD_MASK_PROP_BOOL);
  return rna_Attribute_data_length(&bool_ptr);
}

static PointerRNA bool_layer_ensure(PointerRNA *ptr,
                                    StringRef (*layername_func)(const StringRef uv_name,
                                                                char *buffer))
{
  char buffer[MAX_CUSTOMDATA_LAYER_NAME];
  Mesh *mesh = rna_mesh(ptr);
  if (BKE_editmesh_bmesh_get(mesh)) {
    return {};
  }
  PointerRNA mesh_ptr = RNA_id_pointer_create(&mesh->id);
  bke::MutableAttributeAccessor attributes = mesh->attributes_for_write();
  const StringRef name = layername_func(rna_Attribute_name_get(*ptr), buffer);
  if (attributes.contains(name)) {
    return rna_AttributeGroup_lookup_string(
        mesh_ptr, name, ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_BOOL);
  }
  attributes.add<bool>(name, bke::AttrDomain::Corner, bke::AttributeInitDefaultValue());
  return rna_AttributeGroup_lookup_string(
      mesh_ptr, name, ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_BOOL);
}

/* Collection accessors for pin. */
static void rna_MeshUVLoopLayer_pin_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  bool_layer_begin(iter, ptr, BKE_uv_map_pin_name_get);
}

static int rna_MeshUVLoopLayer_pin_length(PointerRNA *ptr)
{
  return bool_layer_length(ptr, BKE_uv_map_pin_name_get);
}

static PointerRNA rna_MeshUVLoopLayer_pin_ensure(PointerRNA ptr)
{
  return bool_layer_ensure(&ptr, BKE_uv_map_pin_name_get);
}

static bool rna_MeshUVLoopLayer_active_render_get(PointerRNA *ptr)
{
  return rna_Attribute_name_get(*ptr) == rna_mesh(ptr)->default_uv_map_name();
}

static bool rna_MeshUVLoopLayer_active_get(PointerRNA *ptr)
{
  return rna_Attribute_name_get(*ptr) == rna_mesh(ptr)->active_uv_map_name();
}

static bool rna_MeshUVLoopLayer_clone_get(PointerRNA *ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  const StringRefNull name = rna_Attribute_name_get(*ptr);
  return StringRef(mesh->clone_uv_map_attribute) == name;
}

static void rna_MeshUVLoopLayer_active_render_set(PointerRNA *ptr, bool value)
{
  if (value) {
    Mesh *mesh = rna_mesh(ptr);
    mesh->uv_maps_default_set(rna_Attribute_name_get(*ptr));
  }
}

static void rna_MeshUVLoopLayer_active_set(PointerRNA *ptr, bool value)
{
  if (value) {
    Mesh *mesh = rna_mesh(ptr);
    mesh->uv_maps_active_set(rna_Attribute_name_get(*ptr));
  }
}

static void rna_MeshUVLoopLayer_clone_set(PointerRNA *ptr, bool value)
{
  if (!value) {
    return;
  }
  Mesh *mesh = rna_mesh(ptr);
  const StringRefNull name = rna_Attribute_name_get(*ptr);
  MEM_SAFE_DELETE(mesh->clone_uv_map_attribute);
  if (name.is_empty()) {
    return;
  }
  mesh->clone_uv_map_attribute = BLI_strdupn(name.c_str(), name.size());
  BKE_mesh_tessface_clear(mesh);
}

bool rna_MeshUVLoopLayer_data_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  CollectionPropertyIterator iter;
  rna_Attribute_data_begin(&iter, ptr);
  if (!iter.valid) {
    *r_ptr = {};
    return false;
  }

  ArrayIterator *internal = &iter.internal.array;
  if (index < 0 || index >= internal->length) {
    *r_ptr = {};
    return false;
  }

  internal->ptr += internal->itemsize * index;

  *r_ptr = RNA_pointer_create_with_parent(
      iter.parent, RNA_MeshUVLoop, rna_iterator_array_get(&iter));
  rna_iterator_array_end(&iter);
  return true;
}

static void rna_Mesh_vertex_colors_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  rna_AttributeGroup_iterator_begin(
      iter, ptr, ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_BYTE_COLOR, false);
}

PointerRNA rna_Mesh_vertex_colors_iterator_get(CollectionPropertyIterator *iter)
{
  CustomDataLayer *layer = *static_cast<CustomDataLayer **>(rna_iterator_array_get(iter));
  return RNA_pointer_create_with_parent(iter->parent, RNA_MeshLoopColorLayer, layer);
}

static int rna_Mesh_vertex_colors_length(PointerRNA *ptr)
{
  AttributeOwner owner = AttributeOwner::from_id(ptr->owner_id);
  return BKE_attributes_length(owner, ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_BYTE_COLOR, false);
}

static void rna_Mesh_vertex_color_index_range(PointerRNA *ptr, int *min, int *max, int *, int *)
{
  AttributeOwner owner = AttributeOwner::from_id(ptr->owner_id);
  *min = 0;
  *max = std::max(
      BKE_attributes_length(owner, ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_BYTE_COLOR, false) - 1,
      0);
}

static PointerRNA rna_Mesh_vertex_color_active_get(PointerRNA *ptr)
{
  PointerRNA attr_ptr = rna_AttributeGroup_lookup_string(*ptr,
                                                         rna_mesh(ptr)->active_color_attribute,
                                                         ATTR_DOMAIN_MASK_CORNER,
                                                         CD_MASK_PROP_BYTE_COLOR);
  attr_ptr.type = RNA_MeshLoopColorLayer;
  return attr_ptr;
}

static void rna_Mesh_vertex_color_active_set(PointerRNA *ptr,
                                             const PointerRNA value,
                                             ReportList * /*reports*/)
{
  if (!value) {
    return;
  }
  Mesh *mesh = static_cast<Mesh *>(ptr->data);
  BKE_id_attributes_active_color_set(&mesh->id, rna_Attribute_name_get(value));
}

static int rna_Mesh_vertex_color_active_index_get(PointerRNA *ptr)
{
  Mesh *mesh = static_cast<Mesh *>(ptr->data);
  AttributeOwner owner = AttributeOwner::from_id(ptr->owner_id);
  return BKE_attribute_to_index(owner,
                                mesh->active_color_attribute,
                                ATTR_DOMAIN_MASK_CORNER,
                                CD_MASK_PROP_BYTE_COLOR,
                                false);
}

static void rna_Mesh_vertex_color_active_index_set(PointerRNA *ptr, int value)
{
  Mesh *mesh = static_cast<Mesh *>(ptr->data);
  AttributeOwner owner = AttributeOwner::from_id(ptr->owner_id);
  const std::optional<StringRef> name = BKE_attribute_from_index(
      owner, value, ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_BYTE_COLOR, false);
  if (!name) {
    fprintf(stderr, "Invalid loop byte attribute index %d\n", value);
    return;
  }
  BKE_id_attributes_active_color_set(&mesh->id, name);
}

static bool rna_mesh_color_active_render_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  return rna_Attribute_name_get(*ptr) == StringRef(mesh->default_color_attribute);
}

static bool rna_mesh_color_active_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  return rna_Attribute_name_get(*ptr) == StringRef(mesh->active_color_attribute);
}

static void rna_mesh_color_active_render_set(PointerRNA *ptr, bool value)
{
  if (value) {
    Mesh *mesh = rna_mesh(ptr);
    BKE_id_attributes_default_color_set(&mesh->id, rna_Attribute_name_get(*ptr));
  }
}

static void rna_mesh_color_active_set(PointerRNA *ptr, bool value)
{
  if (value) {
    Mesh *mesh = rna_mesh(ptr);
    BKE_id_attributes_active_color_set(&mesh->id, rna_Attribute_name_get(*ptr));
  }
}

static void rna_Mesh_skin_vertices_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  memset(&iter->internal.array, 0, sizeof(iter->internal.array));
  const PointerRNA attr_ptr = rna_AttributeGroup_lookup_string(
      *ptr, "skin_modifier_radius", ATTR_DOMAIN_MASK_POINT, CD_MASK_PROP_FLOAT2);
  void *layer = attr_ptr ? attr_ptr.data : nullptr;
  rna_iterator_array_begin(
      iter, ptr, layer, sizeof(CustomDataLayer), layer ? 1 : 0, false, nullptr);
}

PointerRNA rna_Mesh_skin_vertices_iterator_get(CollectionPropertyIterator *iter)
{
  return RNA_pointer_create_with_parent(
      iter->parent, RNA_MeshSkinVertexLayer, rna_iterator_array_get(iter));
}

static int rna_Mesh_skin_vertices_length(PointerRNA *ptr)
{
  const PointerRNA attr_ptr = rna_AttributeGroup_lookup_string(
      *ptr, "skin_modifier_radius", ATTR_DOMAIN_MASK_POINT, CD_MASK_PROP_FLOAT2);
  return attr_ptr ? 1 : 0;
}

/* poly.vertices - this is faked loop access for convenience */
static int rna_MeshPoly_vertices_get_length(const PointerRNA *ptr,
                                            int length[RNA_MAX_ARRAY_DIMENSION])
{
  const int *poly_offset_p = static_cast<const int *>(ptr->data);
  const int poly_start = *poly_offset_p;
  const int poly_size = *(poly_offset_p + 1) - poly_start;
  /* NOTE: raw access uses dummy item, this _could_ crash,
   * watch out for this, #MFace uses it but it can't work here. */
  return (length[0] = poly_size);
}

static void rna_MeshPoly_vertices_get(PointerRNA *ptr, int *values)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int *poly_offset_p = static_cast<const int *>(ptr->data);
  const int poly_start = *poly_offset_p;
  const int poly_size = *(poly_offset_p + 1) - poly_start;
  memcpy(values, &mesh->corner_verts()[poly_start], sizeof(int) * poly_size);
}

static int rna_MeshPolygon_loop_total_get(PointerRNA *ptr)
{
  const int *data = static_cast<const int *>(ptr->data);
  return *(data + 1) - *data;
}

static void rna_MeshPoly_vertices_set(PointerRNA *ptr, const int *values)
{
  Mesh *mesh = rna_mesh(ptr);
  const int *poly_offset_p = static_cast<const int *>(ptr->data);
  const int poly_start = *poly_offset_p;
  const int poly_size = *(poly_offset_p + 1) - poly_start;
  memcpy(&mesh->corner_verts_for_write()[poly_start], values, sizeof(int) * poly_size);
}

/* disabling, some importers don't know the total material count when assigning materials */
#  if 0
static void rna_MeshPoly_material_index_range(
    PointerRNA *ptr, int *min, int *max, int *softmin, int *softmax)
{
  Mesh *mesh = rna_mesh(ptr);
  *min = 0;
  *max = max_ii(0, mesh->totcol - 1);
}
#  endif

static bool rna_MeshEdge_hide_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshEdge_index_get(ptr);
  const bke::AttributeAccessor attributes = mesh->attributes();
  const VArray hide_edge = *attributes.lookup_or_default<bool>(
      ".hide_edge", bke::AttrDomain::Edge, false);
  return hide_edge[index];
}

static void rna_MeshEdge_hide_set(PointerRNA *ptr, bool value)
{
  Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshEdge_index_get(ptr);
  bke::MutableAttributeAccessor attributes = mesh->attributes_for_write();
  bke::AttributeWriter hide_edge = attributes.ensure_for_write<bool>(
      ".hide_edge", bke::AttrDomain::Edge, bke::AttributeInitDefaultValue());
  hide_edge.varray.set(index, value);
  hide_edge.finish();
}

static bool rna_MeshEdge_select_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshEdge_index_get(ptr);
  const bke::AttributeAccessor attributes = mesh->attributes();
  const VArray select_edge = *attributes.lookup_or_default<bool>(
      ".select_edge", bke::AttrDomain::Edge, false);
  return select_edge[index];
}

static void rna_MeshEdge_select_set(PointerRNA *ptr, bool value)
{
  Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshEdge_index_get(ptr);
  bke::MutableAttributeAccessor attributes = mesh->attributes_for_write();
  bke::AttributeWriter select_edge = attributes.ensure_for_write<bool>(
      ".select_edge", bke::AttrDomain::Edge, bke::AttributeInitDefaultValue());
  select_edge.varray.set(index, value);
  select_edge.finish();
}

static bool rna_MeshEdge_use_edge_sharp_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshEdge_index_get(ptr);
  const bke::AttributeAccessor attributes = mesh->attributes();
  const VArray sharp_edge = *attributes.lookup_or_default<bool>(
      "sharp_edge", bke::AttrDomain::Edge, false);
  return sharp_edge[index];
}

static void rna_MeshEdge_use_edge_sharp_set(PointerRNA *ptr, bool value)
{
  Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshEdge_index_get(ptr);
  bke::MutableAttributeAccessor attributes = mesh->attributes_for_write();
  bke::AttributeWriter sharp_edge = attributes.ensure_for_write<bool>(
      "sharp_edge", bke::AttrDomain::Edge, bke::AttributeInitDefaultValue());
  sharp_edge.varray.set(index, value);
  sharp_edge.finish();
}

static bool rna_MeshEdge_use_seam_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshEdge_index_get(ptr);
  const bke::AttributeAccessor attributes = mesh->attributes();
  const VArray uv_seam = *attributes.lookup_or_default<bool>(
      "uv_seam", bke::AttrDomain::Edge, false);
  return uv_seam[index];
}

static void rna_MeshEdge_use_seam_set(PointerRNA *ptr, bool value)
{
  Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshEdge_index_get(ptr);
  bke::MutableAttributeAccessor attributes = mesh->attributes_for_write();
  bke::AttributeWriter uv_seam = attributes.ensure_for_write<bool>(
      "uv_seam", bke::AttrDomain::Edge, bke::AttributeInitDefaultValue());
  uv_seam.varray.set(index, value);
  uv_seam.finish();
}

static bool rna_MeshEdge_is_loose_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const int index = rna_MeshEdge_index_get(ptr);
  return mesh->loose_edges().contains(index);
}

static int rna_MeshLoopTriangle_material_index_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const bke::AttributeAccessor attributes = mesh->attributes();
  const VArray material_indices = *attributes.lookup_or_default<int>(
      "material_index", bke::AttrDomain::Face, 0);
  return material_indices[rna_MeshLoopTriangle_polygon_index_get(ptr)];
}

static bool rna_MeshLoopTriangle_use_smooth_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const bke::AttributeAccessor attributes = mesh->attributes();
  const VArray sharp_face = *attributes.lookup_or_default<bool>(
      "sharp_face", bke::AttrDomain::Face, false);
  return !sharp_face[rna_MeshLoopTriangle_polygon_index_get(ptr)];
}

/* path construction */

static std::optional<std::string> rna_VertexGroupElement_path(const PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr); /* XXX not always! */
  const MDeformWeight *dw = static_cast<MDeformWeight *>(ptr->data);
  const MDeformVert *dvert = mesh->deform_verts().data();
  int a, b;

  for (a = 0; a < mesh->verts_num; a++, dvert++) {
    for (b = 0; b < dvert->totweight; b++) {
      if (dw == &dvert->dw[b]) {
        return fmt::format("vertices[{}].groups[{}]", a, b);
      }
    }
  }

  return std::nullopt;
}

static std::optional<std::string> rna_MeshPolygon_path(const PointerRNA *ptr)
{
  return fmt::format("polygons[{}]", rna_MeshPolygon_index_get(const_cast<PointerRNA *>(ptr)));
}

static std::optional<std::string> rna_MeshLoopTriangle_path(const PointerRNA *ptr)
{
  const int index = rna_MeshLoopTriangle_index_get(const_cast<PointerRNA *>(ptr));
  return fmt::format("loop_triangles[{}]", index);
}

static std::optional<std::string> rna_MeshEdge_path(const PointerRNA *ptr)
{
  return fmt::format("edges[{}]", rna_MeshEdge_index_get(const_cast<PointerRNA *>(ptr)));
}

static std::optional<std::string> rna_MeshLoop_path(const PointerRNA *ptr)
{
  return fmt::format("loops[{}]", rna_MeshLoop_index_get(const_cast<PointerRNA *>(ptr)));
}

static std::optional<std::string> rna_MeshVertex_path(const PointerRNA *ptr)
{
  return fmt::format("vertices[{}]", rna_MeshVertex_index_get(const_cast<PointerRNA *>(ptr)));
}

struct AttrReverseLookup {
  StringRefNull name;
  int index_in_group;
  int elem_index;
};
static std::optional<AttrReverseLookup> find_attr_from_data_ptr(const PointerRNA *ptr,
                                                                const AttrDomainMask domain_mask,
                                                                const eCustomDataMask cd_type_mask)
{
  const Mesh *mesh = rna_mesh(ptr);
  const void *value = static_cast<const void *>(ptr->data);

  std::optional<AttrReverseLookup> result;

  int index_in_group = -1;
  mesh->attributes().foreach_attribute([&](const bke::AttributeIter &iter) {
    if (!(ATTR_DOMAIN_AS_MASK(iter.domain) & domain_mask)) {
      return;
    }
    if (!(CD_TYPE_AS_MASK(*bke::attr_type_to_custom_data_type(iter.data_type)) & cd_type_mask)) {
      return;
    }
    const GVArray data = *iter.get();
    if (!data.is_span()) {
      /* All these attributes should be spans currently. If not, this pointer comparison contains
       * test needs to be updated. */
      BLI_assert_unreachable();
      return;
    }
    index_in_group++;
    const GSpan span = data.get_internal_span();
    int64_t index = reinterpret_cast<const std::byte *>(value) -
                    reinterpret_cast<const std::byte *>(span.data());
    if (index < 0) {
      return;
    }
    index /= span.type().size;
    if (index >= span.size()) {
      return;
    }
    result = AttrReverseLookup{iter.name, index_in_group, int(index)};
    iter.stop();
  });

  return result;
}

static std::optional<std::string> rna_LoopCustomData_data_path(const PointerRNA *ptr,
                                                               const StringRef collection,
                                                               eCustomDataType type)
{
  const std::optional<AttrReverseLookup> lookup = find_attr_from_data_ptr(
      ptr, ATTR_DOMAIN_MASK_CORNER, CD_TYPE_AS_MASK(type));
  if (!lookup) {
    return std::nullopt;
  }
  return fmt::format(
      "{}[\"{}\"].data[{}]", collection, BLI_str_escape(lookup->name), lookup->elem_index);
}

static void rna_Mesh_vertices_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  rna_iterator_array_begin(iter,
                           ptr,
                           mesh->vert_positions_for_write().data(),
                           sizeof(float3),
                           mesh->verts_num,
                           false,
                           nullptr);
}
static int rna_Mesh_vertices_length(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  return mesh->verts_num;
}
bool rna_Mesh_vertices_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  if (index < 0 || index >= mesh->verts_num) {
    return false;
  }
  rna_pointer_create_with_ancestors(
      *ptr, RNA_MeshVertex, &mesh->vert_positions_for_write()[index], *r_ptr);
  return true;
}

static void rna_Mesh_edges_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  MutableSpan<int2> edges = mesh->edges_for_write();
  rna_iterator_array_begin(iter, ptr, edges.data(), sizeof(int2), edges.size(), false, nullptr);
}
static int rna_Mesh_edges_length(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  return mesh->edges_num;
}
bool rna_Mesh_edges_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  if (index < 0 || index >= mesh->edges_num) {
    return false;
  }
  MutableSpan<int2> edges = mesh->edges_for_write();
  rna_pointer_create_with_ancestors(*ptr, RNA_MeshEdge, &edges[index], *r_ptr);
  return true;
}

static void rna_Mesh_polygons_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  rna_iterator_array_begin(iter,
                           ptr,
                           mesh->face_offsets_for_write().data(),
                           sizeof(int),
                           mesh->faces_num,
                           false,
                           nullptr);
}
static int rna_Mesh_polygons_length(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  return mesh->faces_num;
}
bool rna_Mesh_polygons_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  if (index < 0 || index >= mesh->faces_num) {
    return false;
  }
  rna_pointer_create_with_ancestors(
      *ptr, RNA_MeshPolygon, &mesh->face_offsets_for_write()[index], *r_ptr);
  return true;
}

static void rna_Mesh_loops_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  rna_iterator_array_begin(iter,
                           ptr,
                           mesh->corner_verts_for_write().data(),
                           sizeof(int),
                           mesh->corners_num,
                           false,
                           nullptr);
}
static int rna_Mesh_loops_length(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  return mesh->corners_num;
}
bool rna_Mesh_loops_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  if (index < 0 || index >= mesh->corners_num) {
    return false;
  }
  rna_pointer_create_with_ancestors(
      *ptr, RNA_MeshLoop, &mesh->corner_verts_for_write()[index], *r_ptr);
  return true;
}

static int rna_Mesh_normals_domain_get(PointerRNA *ptr)
{
  return int(rna_mesh(ptr)->normals_domain());
}

static void rna_Mesh_vertex_normals_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const Span<float3> normals = mesh->vert_normals();
  rna_iterator_array_begin(iter,
                           ptr,
                           const_cast<float3 *>(normals.data()),
                           sizeof(float3),
                           normals.size(),
                           false,
                           nullptr);
}

static int rna_Mesh_vertex_normals_length(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  return mesh->verts_num;
}

bool rna_Mesh_vertex_normals_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  if (index < 0 || index >= mesh->verts_num) {
    return false;
  }
  /* Casting away const is okay because this RNA type doesn't allow changing the value. */
  rna_pointer_create_with_ancestors(
      *ptr, RNA_MeshNormalValue, const_cast<float3 *>(&mesh->vert_normals()[index]), *r_ptr);
  return true;
}

static void rna_Mesh_poly_normals_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const Span<float3> normals = mesh->face_normals();
  rna_iterator_array_begin(iter,
                           ptr,
                           const_cast<float3 *>(normals.data()),
                           sizeof(float3),
                           normals.size(),
                           false,
                           nullptr);
}

static int rna_Mesh_poly_normals_length(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  return mesh->faces_num;
}

bool rna_Mesh_poly_normals_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  if (index < 0 || index >= mesh->faces_num) {
    return false;
  }
  /* Casting away const is okay because this RNA type doesn't allow changing the value. */
  rna_pointer_create_with_ancestors(
      *ptr, RNA_MeshNormalValue, const_cast<float3 *>(&mesh->face_normals()[index]), *r_ptr);
  return true;
}

static void rna_Mesh_corner_normals_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const Span<float3> normals = mesh->corner_normals();
  if (normals.is_empty()) {
    iter->valid = false;
    return;
  }
  rna_iterator_array_begin(
      iter, ptr, (void *)normals.data(), sizeof(float[3]), mesh->corners_num, false, nullptr);
}

static int rna_Mesh_corner_normals_length(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  return mesh->corners_num;
}

bool rna_Mesh_corner_normals_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const Span<float3> normals = mesh->corner_normals();
  if (index < 0 || index >= mesh->corners_num || normals.is_empty()) {
    return false;
  }
  /* Casting away const is okay because this RNA type doesn't allow changing the value. */
  rna_pointer_create_with_ancestors(
      *ptr, RNA_MeshNormalValue, const_cast<float3 *>(&normals[index]), *r_ptr);
  return true;
}

static std::optional<std::string> rna_MeshUVLoop_path(const PointerRNA *ptr)
{
  return rna_LoopCustomData_data_path(ptr, "uv_layers", CD_PROP_FLOAT2);
}

/**
 * The `rna_MeshUVLoop_*_get/set()` functions get passed a pointer to
 * the (float2) uv attribute. This is for historical reasons because
 * the API used to wrap `MLoopUV`, which contained the UV and all the selection
 * pin states in a single struct. But since that struct no longer exists and
 * we still can use only a single pointer to access these, we need to look up
 * the original attribute layer and the index of the UV in it to be able to
 * find the associated bool layers. So we scan the available #float2 layers
 * to find into which layer the pointer we got passed points.
 */
static std::optional<AttrReverseLookup> find_uv_from_data_ptr(const PointerRNA *ptr)
{
  return find_attr_from_data_ptr(ptr, ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_FLOAT2);
}

static bool rna_MeshUVLoop_pin_uv_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  if (const std::optional<AttrReverseLookup> lookup = find_uv_from_data_ptr(ptr)) {
    const VArray<bool> pin_uv = ED_mesh_uv_map_pin_layer_get(mesh, lookup->index_in_group);
    return pin_uv[lookup->elem_index];
  }
  return false;
}

static void rna_MeshUVLoop_pin_uv_set(PointerRNA *ptr, const bool value)
{
  Mesh *mesh = rna_mesh(ptr);
  if (const std::optional<AttrReverseLookup> lookup = find_uv_from_data_ptr(ptr)) {
    bke::AttributeWriter<bool> pin_uv = ED_mesh_uv_map_pin_layer_ensure(mesh,
                                                                        lookup->index_in_group);
    pin_uv.varray.set(lookup->elem_index, value);
    pin_uv.finish();
  }
}

static void rna_MeshUVLoop_uv_get(PointerRNA *ptr, float *value)
{
  copy_v2_v2(value, static_cast<const float *>(ptr->data));
}

static void rna_MeshUVLoop_uv_set(PointerRNA *ptr, const float *value)
{
  copy_v2_v2(static_cast<float *>(ptr->data), value);
}

static std::optional<std::string> rna_MeshSkinVertexLayer_path(const PointerRNA * /*ptr*/)
{
  /* Strange name-based path to replicate legacy behavior. */
  return "skin_vertices[\"\"]";
}

static std::optional<int> vert_index_from_skin_data_ptr(const PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  const bke::AttributeReader<float2> radius = mesh->attributes().lookup<float2>(
      "skin_modifier_radius", bke::AttrDomain::Point);
  if (!radius) {
    return std::nullopt;
  }
  if (!radius.varray.is_span()) {
    return std::nullopt;
  }
  const Span<float2> data = radius.varray.get_internal_span();
  const int64_t index = static_cast<const float2 *>(ptr->data) - data.data();
  if (index < 0 || index >= data.size()) {
    return std::nullopt;
  }
  return int(index);
}

static std::optional<std::string> rna_MeshSkinVertex_path(const PointerRNA *ptr)
{
  const std::optional<int> index = vert_index_from_skin_data_ptr(ptr);
  if (!index) {
    return std::nullopt;
  }
  return fmt::format("skin_vertices[\"\"].data[{}]", *index);
}

static void rna_MeshSkinVertex_radius_get(PointerRNA *ptr, float *value)
{
  copy_v2_v2(value, static_cast<const float *>(ptr->data));
}

static void rna_MeshSkinVertex_radius_set(PointerRNA *ptr, const float *value)
{
  copy_v2_v2(static_cast<float *>(ptr->data), value);
}

static bool rna_MeshSkinVertex_use_root_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  if (const std::optional<int> index = vert_index_from_skin_data_ptr(ptr)) {
    const VArray<bool> root = *mesh->attributes().lookup_or_default<bool>(
        "skin_modifier_root", bke::AttrDomain::Point, false);
    return root[*index];
  }
  return false;
}

static void rna_MeshSkinVertex_use_root_set(PointerRNA *ptr, const bool value)
{
  Mesh *mesh = rna_mesh(ptr);
  if (const std::optional<int> index = vert_index_from_skin_data_ptr(ptr)) {
    bke::AttributeWriter<bool> root = mesh->attributes_for_write().ensure_for_write<bool>(
        "skin_modifier_root", bke::AttrDomain::Point);
    root.varray.set(*index, value);
    root.finish();
  }
}

static bool rna_MeshSkinVertex_use_loose_get(PointerRNA *ptr)
{
  const Mesh *mesh = rna_mesh(ptr);
  if (const std::optional<int> index = vert_index_from_skin_data_ptr(ptr)) {
    const VArray<bool> loose = *mesh->attributes().lookup_or_default<bool>(
        "skin_modifier_loose", bke::AttrDomain::Point, false);
    return loose[*index];
  }
  return false;
}

static void rna_MeshSkinVertex_use_loose_set(PointerRNA *ptr, const bool value)
{
  Mesh *mesh = rna_mesh(ptr);
  if (const std::optional<int> index = vert_index_from_skin_data_ptr(ptr)) {
    bke::AttributeWriter<bool> loose = mesh->attributes_for_write().ensure_for_write<bool>(
        "skin_modifier_loose", bke::AttrDomain::Point);
    loose.varray.set(*index, value);
    loose.finish();
  }
}

static bool rna_MeshSkinVertexLayer_data_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  CollectionPropertyIterator iter;
  rna_Attribute_data_begin(&iter, ptr);
  if (!iter.valid) {
    *r_ptr = {};
    return false;
  }

  ArrayIterator *internal = &iter.internal.array;
  if (index < 0 || index >= internal->length) {
    *r_ptr = {};
    return false;
  }

  internal->ptr += internal->itemsize * index;

  *r_ptr = RNA_pointer_create_with_parent(
      iter.parent, RNA_MeshSkinVertex, rna_iterator_array_get(&iter));
  rna_iterator_array_end(&iter);
  return true;
}

static std::optional<std::string> rna_MeshLoopColorLayer_path(const PointerRNA *ptr)
{
  return fmt::format("vertex_colors[\"{}\"]", BLI_str_escape(rna_Attribute_name_get(*ptr)));
}

static std::optional<std::string> rna_MeshColor_path(const PointerRNA *ptr)
{
  return rna_LoopCustomData_data_path(ptr, "vertex_colors", CD_PROP_BYTE_COLOR);
}

/***************************************/

static int rna_Mesh_tot_vert_get(PointerRNA *ptr)
{
  int count[3];
  BKE_mesh_count_selected_items(rna_mesh(ptr), count);
  return count[0];
}
static int rna_Mesh_tot_edge_get(PointerRNA *ptr)
{
  int count[3];
  BKE_mesh_count_selected_items(rna_mesh(ptr), count);
  return count[1];
}
static int rna_Mesh_tot_face_get(PointerRNA *ptr)
{
  int count[3];
  BKE_mesh_count_selected_items(rna_mesh(ptr), count);
  return count[2];
}

static PointerRNA rna_Mesh_vertex_color_new(Mesh *mesh,
                                            ReportList *reports,
                                            const char *name,
                                            const bool do_init)
{
  const std::optional<std::string> new_name = ED_mesh_color_add(
      mesh, name, false, do_init, reports);
  if (!new_name) {
    return {};
  }

  if (!mesh->active_color_attribute) {
    mesh->active_color_attribute = BLI_strdup(new_name->c_str());
  }
  if (!mesh->default_color_attribute) {
    mesh->default_color_attribute = BLI_strdup(new_name->c_str());
  }

  PointerRNA attr_ptr = rna_AttributeGroup_lookup_string(RNA_id_pointer_create(&mesh->id),
                                                         *new_name,
                                                         ATTR_DOMAIN_MASK_CORNER,
                                                         CD_MASK_PROP_BYTE_COLOR);
  attr_ptr.type = RNA_MeshLoopColorLayer;
  return attr_ptr;
}

static void rna_Mesh_vertex_color_remove(Mesh *mesh, ReportList *reports, PointerRNA *ptr)
{
  AttributeOwner owner = AttributeOwner::from_id(&mesh->id);
  BKE_attribute_remove(owner, rna_Attribute_name_get(*ptr), reports);
}

static PointerRNA rna_Mesh_uv_layers_new(Mesh *mesh,
                                         ReportList *reports,
                                         const char *name,
                                         const bool do_init)
{
  const std::optional<std::string> new_name = ED_mesh_uv_add(mesh, name, false, do_init, reports);
  if (!new_name) {
    return {};
  }
  PointerRNA attr_ptr = rna_AttributeGroup_lookup_string(
      RNA_id_pointer_create(&mesh->id), *new_name, ATTR_DOMAIN_MASK_CORNER, CD_MASK_PROP_FLOAT2);
  if (mesh->active_uv_map_name().is_empty()) {
    mesh->uv_maps_active_set(*new_name);
  }
  if (mesh->default_uv_map_name().is_empty()) {
    mesh->uv_maps_default_set(*new_name);
  }
  attr_ptr.type = RNA_MeshUVLoopLayer;
  return attr_ptr;
}

static void rna_Mesh_uv_layers_remove(Mesh *mesh, ReportList *reports, PointerRNA *uv_ptr)
{
  AttributeOwner owner = AttributeOwner::from_id(&mesh->id);
  const StringRefNull name = rna_Attribute_name_get(*uv_ptr);
  if (BMesh *bm = BKE_editmesh_bmesh_get_for_write(mesh)) {
    if (!CustomData_has_layer_named(&bm->ldata, CD_PROP_FLOAT2, name)) {
      BKE_reportf(reports, RPT_ERROR, "UV map '%s' not found", name.c_str());
      return;
    }
  }
  else {
    bke::AttributeAccessor attributes = *owner.get_accessor();
    if (!attributes.contains(name)) {
      BKE_reportf(reports, RPT_ERROR, "UV map '%s' not found", name.c_str());
      return;
    }
  }
  BKE_attribute_remove(owner, name, reports);
}

static bool rna_Mesh_is_editmode_get(PointerRNA *ptr)
{
  Mesh *mesh = rna_mesh(ptr);
  return (mesh->runtime->edit_mesh != nullptr);
}

static bool rna_Mesh_materials_override_apply(Main *bmain,
                                              RNAPropertyOverrideApplyContext &rnaapply_ctx)
{
  PointerRNA *ptr_dst = &rnaapply_ctx.ptr_dst;
  PropertyRNA *prop_dst = rnaapply_ctx.prop_dst;
  PointerRNA *ptr_item_dst = &rnaapply_ctx.ptr_item_dst;
  PointerRNA *ptr_item_src = &rnaapply_ctx.ptr_item_src;
  IDOverrideLibraryPropertyOperation *opop = rnaapply_ctx.liboverride_operation;

  BLI_assert_msg(opop->operation == LIBOVERRIDE_OP_REPLACE,
                 "Unsupported RNA override operation on collections' objects");
  UNUSED_VARS_NDEBUG(opop);

  Mesh *mesh_dst = id_cast<Mesh *>(ptr_dst->owner_id);

  if (!ptr_item_dst->has_type() || !ptr_item_src->has_type()) {
    // BLI_assert_msg(0, "invalid source or destination material.");
    return false;
  }

  Material *mat_dst = static_cast<Material *>(ptr_item_dst->data);
  Material *mat_src = static_cast<Material *>(ptr_item_src->data);

  if (mat_src == mat_dst) {
    return true;
  }

  bool is_modified = false;
  for (int i = 0; i < mesh_dst->totcol; i++) {
    if (mesh_dst->mat[i] == mat_dst) {
      id_us_min(&mat_dst->id);
      mesh_dst->mat[i] = mat_src;
      id_us_plus(&mat_src->id);
      is_modified = true;
    }
  }

  if (is_modified && bmain) {
    RNA_property_update_main(bmain, nullptr, ptr_dst, prop_dst);
  }

  return true;
}

/** \} */

}  // namespace blender

#else

namespace blender {

/* -------------------------------------------------------------------- */
/** \name RNA Mesh Definition
 * \{ */

static void rna_def_mvert_group(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "VertexGroupElement");
  srna.sdna("MDeformWeight")
      .path_func("rna_VertexGroupElement_path")
      .label("Vertex Group Element")
      .description("Weight value of a vertex in a vertex group")
      .icon(ICON_GROUP_VERTEX);

  /* we can't point to actual group, it is in the object and so
   * there is no unique group to point to, hence the index */
  srna.add_int("group", PROP_UNSIGNED)
      .sdna("def_nr")
      .editable(false)
      .label("Group Index")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_float("weight")
      .range(0.0f, 1.0f)
      .label("Weight")
      .description("Vertex Weight")
      .update("rna_Mesh_update_data_edit_weight");
}

static void rna_def_mvert(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MeshVertex");
  srna.label("Mesh Vertex")
      .description("Vertex in a Mesh data-block")
      .path_func("rna_MeshVertex_path")
      .icon(ICON_VERTEXSEL);

  srna.add_float_array("co", 3, PROP_TRANSLATION)
      .funcs("rna_MeshVertex_co_get", "rna_MeshVertex_co_set")
      .label("Position")
      .update("rna_Mesh_update_positions_tag");

  srna.add_float_array("normal", 3, PROP_DIRECTION)
      .editable(false)
      .funcs("rna_MeshVertex_normal_get")
      .label("Normal")
      .description("Vertex Normal");

  srna.add_bool("select")
      .funcs("rna_MeshVertex_select_get", "rna_MeshVertex_select_set")
      .animatable(false)
      .label("Select")
      .update("rna_Mesh_update_select");

  srna.add_bool("hide")
      .animatable(false)
      .label("Hide")
      .funcs("rna_MeshVertex_hide_get", "rna_MeshVertex_hide_set")
      .update("rna_Mesh_update_select");

  srna.add_collection("groups")
      .funcs("rna_MeshVertex_groups_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get")
      .struct_type("VertexGroupElement")
      .label("Groups")
      .description("Weights for the vertex groups this vertex is member of");

  srna.add_int("index", PROP_UNSIGNED)
      .editable(false)
      .funcs("rna_MeshVertex_index_get")
      .label("Index")
      .description("Index of this vertex");

  srna.add_float_array("undeformed_co", 3, PROP_TRANSLATION)
      .label("Undeformed Location")
      .description(
          "For meshes with modifiers applied, the coordinate of the vertex with no deforming "
          "modifiers applied, as used for generated texture coordinates")
      .funcs("rna_MeshVertex_undeformed_co_get")
      .editable(false);
}

static void rna_def_medge(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MeshEdge");
  srna.sdna("vec2i")
      .label("Mesh Edge")
      .description("Edge in a Mesh data-block")
      .path_func("rna_MeshEdge_path")
      .icon(ICON_EDGESEL);

  srna.add_int_array("vertices", 2, PROP_UNSIGNED)
      .sdna("x")
      .animatable(false)
      .label("Vertices")
      .description("Vertex indices");
  /* XXX allows creating invalid meshes */

  srna.add_bool("select")
      .funcs("rna_MeshEdge_select_get", "rna_MeshEdge_select_set")
      .animatable(false)
      .label("Select")
      .update("rna_Mesh_update_select");

  srna.add_bool("hide")
      .animatable(false)
      .label("Hide")
      .funcs("rna_MeshEdge_hide_get", "rna_MeshEdge_hide_set")
      .update("rna_Mesh_update_select");

  srna.add_bool("use_seam")
      .funcs("rna_MeshEdge_use_seam_get", "rna_MeshEdge_use_seam_set")
      .label("Seam")
      .description("Seam edge for UV unwrapping")
      .update("rna_Mesh_update_select");

  srna.add_bool("use_edge_sharp")
      .funcs("rna_MeshEdge_use_edge_sharp_get", "rna_MeshEdge_use_edge_sharp_set")
      .label("Sharp")
      .description("Sharp edge for shading")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_bool("is_loose")
      .editable(false)
      .funcs("rna_MeshEdge_is_loose_get")
      .label("Loose")
      .description("Edge is not connected to any faces");

  srna.add_int("index", PROP_UNSIGNED)
      .editable(false)
      .funcs("rna_MeshEdge_index_get")
      .label("Index")
      .description("Index of this edge");
}

static void rna_def_mlooptri(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MeshLoopTriangle");
  srna.sdna("vec3i")
      .label("Mesh Loop Triangle")
      .description("Tessellated triangle in a Mesh data-block")
      .path_func("rna_MeshLoopTriangle_path")
      .icon(ICON_FACESEL);

  srna.add_int_array("vertices", 3, PROP_UNSIGNED)
      .funcs("rna_MeshLoopTriangle_verts_get")
      .label("Vertices")
      .description("Indices of triangle vertices")
      .editable(false);

  srna.add_int_array("loops", 3, PROP_UNSIGNED)
      .sdna("x")
      .label("Loops")
      .description("Indices of mesh loops that make up the triangle")
      .editable(false);

  srna.add_int("polygon_index", PROP_UNSIGNED)
      .funcs("rna_MeshLoopTriangle_polygon_index_get")
      .label("Polygon")
      .description("Index of mesh face that the triangle is a part of")
      .editable(false);

  srna.add_float_array("normal", 3, PROP_DIRECTION)
      .range(-1.0f, 1.0f)
      .editable(false)
      .funcs("rna_MeshLoopTriangle_normal_get")
      .label("Triangle Normal")
      .description("Local space unit length normal vector for this triangle");

  srna.add_float_array("split_normals", {3, 3}, PROP_DIRECTION)
      .range(-1.0f, 1.0f)
      .editable(false)
      .funcs("rna_MeshLoopTriangle_split_normals_get")
      .label("Custom Normals")
      .description(
          "Local space unit length custom normal vectors of the face corners of this triangle");

  srna.add_float("area", PROP_UNSIGNED)
      .editable(false)
      .funcs("rna_MeshLoopTriangle_area_get")
      .label("Triangle Area")
      .description("Area of this triangle");

  srna.add_int("index", PROP_UNSIGNED)
      .editable(false)
      .funcs("rna_MeshLoopTriangle_index_get")
      .label("Index")
      .description("Index of this loop triangle");

  srna.add_int("material_index", PROP_UNSIGNED)
      .editable(false)
      .funcs("rna_MeshLoopTriangle_material_index_get")
      .label("Material Index")
      .description("Material slot index of this triangle");

  srna.add_bool("use_smooth")
      .editable(false)
      .funcs("rna_MeshLoopTriangle_use_smooth_get")
      .label("Smooth");
}

static void rna_def_mloop(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MeshLoop");
  srna.label("Mesh Loop")
      .description("Loop in a Mesh data-block")
      .path_func("rna_MeshLoop_path")
      .icon(ICON_EDGESEL);

  srna.add_int("vertex_index", PROP_UNSIGNED)
      .funcs("rna_MeshLoop_vertex_index_get", "rna_MeshLoop_vertex_index_set")
      .animatable(false)
      .label("Vertex")
      .description("Vertex index");

  srna.add_int("edge_index", PROP_UNSIGNED)
      .funcs("rna_MeshLoop_edge_index_get", "rna_MeshLoop_edge_index_set")
      .animatable(false)
      .label("Edge")
      .description("Edge index");

  srna.add_int("index", PROP_UNSIGNED)
      .editable(false)
      .funcs("rna_MeshLoop_index_get")
      .label("Index")
      .description("Index of this loop");

  srna.add_float_array("normal", 3, PROP_DIRECTION)
      .editable(false)
      .range(-1.0f, 1.0f)
      .funcs("rna_MeshLoop_normal_get")
      .label("Normal")
      .description(
          "The normal direction of the face corner, taking into account sharp "
          "faces, sharp edges, and custom normal data");

  srna.add_float_array("tangent", 3, PROP_DIRECTION)
      .range(-1.0f, 1.0f)
      .editable(false)
      .funcs("rna_MeshLoop_tangent_get")
      .label("Tangent")
      .description(
          "Local space unit length tangent vector of this vertex for this face "
          "(must be computed beforehand using calc_tangents)");

  srna.add_float("bitangent_sign")
      .range(-1.0f, 1.0f)
      .editable(false)
      .funcs("rna_MeshLoop_bitangent_sign_get")
      .label("Bitangent Sign")
      .description(
          "Sign of the bitangent vector of this vertex for this face (must be computed "
          "beforehand using calc_tangents, bitangent = bitangent_sign * cross(normal, tangent))");

  srna.add_float_array("bitangent", 3, PROP_DIRECTION)
      .range(-1.0f, 1.0f)
      .editable(false)
      .funcs("rna_MeshLoop_bitangent_get")
      .label("Bitangent")
      .description(
          "Bitangent vector of this vertex for this face (must be computed beforehand using "
          "calc_tangents, use it only if really needed, slower access than bitangent_sign)");
}

static void rna_def_mpolygon(BlenderRNA *brna)
{
  rna::FunctionBuilder func;

  rna::StructBuilder srna = rna::add_struct(brna, "MeshPolygon");
  srna.sdna("MIntProperty")
      .label("Mesh Polygon")
      .description("Polygon in a Mesh data-block")
      .path_func("rna_MeshPolygon_path")
      .icon(ICON_FACESEL);

  /* Faked, actually access to loop vertex values, don't this way because manually setting up
   * vertex/edge per loop is very low level.
   * Instead we setup face sizes, assign indices, then calc edges automatic when creating
   * meshes from rna/py. */
  srna.add_int_array("vertices", 3, PROP_UNSIGNED)
      /* Eek, this is still used in some cases but in fact we don't want to use it at all here. */
      .dynamic("rna_MeshPoly_vertices_get_length")
      .funcs("rna_MeshPoly_vertices_get", "rna_MeshPoly_vertices_set")
      .animatable(false)
      .label("Vertices")
      .description("Vertex indices");

  /* these are both very low level access */
  srna.add_int("loop_start", PROP_UNSIGNED)
      .sdna("i")
      .animatable(false)
      .label("Loop Start")
      .description("Index of the first loop of this face");
  /* also low level */
  srna.add_int("loop_total", PROP_UNSIGNED)
      .editable(false)
      .funcs("rna_MeshPolygon_loop_total_get")
      .label("Loop Total")
      .description("Number of loops used by this face");

  srna.add_int("material_index", PROP_UNSIGNED)
      .funcs("rna_MeshPolygon_material_index_get", "rna_MeshPolygon_material_index_set")
      .label("Material Index")
      .description("Material slot index of this face")
#  if 0
      .funcs(nullptr, nullptr, "rna_MeshPoly_material_index_range")
#  endif
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_bool("select")
      .funcs("rna_MeshPolygon_select_get", "rna_MeshPolygon_select_set")
      .animatable(false)
      .label("Select")
      .update("rna_Mesh_update_select");

  srna.add_bool("hide")
      .animatable(false)
      .label("Hide")
      .funcs("rna_MeshPolygon_hide_get", "rna_MeshPolygon_hide_set")
      .update("rna_Mesh_update_select");

  srna.add_bool("use_smooth")
      .funcs("rna_MeshPolygon_use_smooth_get", "rna_MeshPolygon_use_smooth_set")
      .label("Smooth")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_float_array("normal", 3, PROP_DIRECTION)
      .range(-1.0f, 1.0f)
      .editable(false)
      .funcs("rna_MeshPolygon_normal_get")
      .label("Polygon Normal")
      .description("Local space unit length normal vector for this face");

  srna.add_float_array("center", 3, PROP_XYZ)
      .editable(false)
      .funcs("rna_MeshPolygon_center_get")
      .label("Polygon Center")
      .description("Center of this face");

  srna.add_float("area", PROP_UNSIGNED)
      .editable(false)
      .funcs("rna_MeshPolygon_area_get")
      .label("Polygon Area")
      .description("Read only area of this face");

  srna.add_int("index", PROP_UNSIGNED)
      .editable(false)
      .funcs("rna_MeshPolygon_index_get")
      .label("Index")
      .description("Index of this face");

  func = srna.add_function("flip", "rna_MeshPolygon_flip");
  func.use_self_id().description("Invert winding of this face (flip its normal)");
}

/* mesh.loop_uvs */
static void rna_def_mloopuv(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MeshUVLoopLayer");
  srna.path_func("rna_MeshUVLoopLayer_path");

  srna.add_collection("data")
      .struct_type("MeshUVLoop")
      .label("MeshUVLoop (Deprecated)")
      .description(
          "Deprecated, use 'uv', 'vertex_select', 'edge_select' or 'pin' properties instead")
      .override_ignore()
      .funcs("rna_Attribute_data_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_Attribute_data_length",
             "rna_MeshUVLoopLayer_data_lookup_int");

  srna.add_string("name")
      .name_property()
      .funcs("rna_Attribute_name_get", "rna_Attribute_name_length", "rna_Attribute_name_set")
      .maxlength(MAX_CUSTOMDATA_LAYER_NAME_NO_PREFIX)
      .label("Name")
      .description("Name of UV map")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_bool("active")
      .funcs("rna_MeshUVLoopLayer_active_get", "rna_MeshUVLoopLayer_active_set")
      .animatable(false)
      .label("Active")
      .description("Set the map as active for display and editing")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_bool("active_render")
      .funcs("rna_MeshUVLoopLayer_active_render_get", "rna_MeshUVLoopLayer_active_render_set")
      .animatable(false)
      .label("Active Render")
      .description("Set the UV map as active for rendering")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_bool("active_clone")
      .funcs("rna_MeshUVLoopLayer_clone_get", "rna_MeshUVLoopLayer_clone_set")
      .animatable(false)
      .label("Active Clone")
      .description("Set the map as active for cloning")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_collection("uv")
      .struct_type("Float2AttributeValue")
      .label("UV")
      .description("UV coordinates on face corners")
      .override_ignore()
      .funcs("rna_Attribute_data_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_Attribute_data_length",
             "rna_Attribute_data_lookup_int");

  srna.add_collection("pin")
      .struct_type("BoolAttributeValue")
      .animatable(false)
      .label("UV Pin")
      .description("UV pinned state in the UV editor")
      .override_ignore()
      .funcs("rna_MeshUVLoopLayer_pin_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_MeshUVLoopLayer_pin_length",
             "rna_Attribute_data_lookup_int");

  rna::FunctionBuilder func = srna.add_function("pin_ensure", "rna_MeshUVLoopLayer_pin_ensure");
  func.self_as_rna();
  func.add_pointer("layer")
      .struct_type("BoolAttribute")
      .label("")
      .description("The boolean attribute")
      .rna_pointer()
      .function_return();

  srna = rna::add_struct(brna, "MeshUVLoop");
  srna.label("Mesh UV Layer")
      .description("(Deprecated) Layer of UV coordinates in a Mesh data-block")
      .path_func("rna_MeshUVLoop_path");

  srna.add_float_array("uv", 2, PROP_XYZ)
      .funcs("rna_MeshUVLoop_uv_get", "rna_MeshUVLoop_uv_set")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_bool("pin_uv")
      .funcs("rna_MeshUVLoop_pin_uv_get", "rna_MeshUVLoop_pin_uv_set")
      .animatable(false)
      .label("UV Pinned");
}

static void rna_def_mloopcol(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MeshLoopColorLayer");
  srna.label("Mesh Vertex Color Layer")
      .description("Layer of vertex colors in a Mesh data-block")
      .path_func("rna_MeshLoopColorLayer_path")
      .icon(ICON_GROUP_VCOL);

  srna.add_string("name")
      .name_property()
      .funcs("rna_Attribute_name_get", "rna_Attribute_name_length", "rna_Attribute_name_set")
      .maxlength(MAX_CUSTOMDATA_LAYER_NAME_NO_PREFIX)
      .label("Name")
      .description("Name of Vertex color layer")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_bool("active")
      .funcs("rna_mesh_color_active_get", "rna_mesh_color_active_set")
      .animatable(false)
      .label("Active")
      .description("Sets the layer as active for display and editing")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_bool("active_render")
      .funcs("rna_mesh_color_active_render_get", "rna_mesh_color_active_render_set")
      .animatable(false)
      .label("Active Render")
      .description("Sets the layer as active for rendering")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_collection("data")
      .struct_type("MeshLoopColor")
      .label("Data")
      .override_ignore()
      .funcs("rna_Attribute_data_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_Attribute_data_length");

  srna = rna::add_struct(brna, "MeshLoopColor");
  srna.sdna("MLoopCol")
      .label("Mesh Vertex Color")
      .description("Vertex loop colors in a Mesh")
      .path_func("rna_MeshColor_path");

  srna.add_float_array("color", 4, PROP_COLOR)
      .range(0.0f, 1.0f)
      .funcs("rna_MeshLoopColor_color_get", "rna_MeshLoopColor_color_set")
      .label("Color")
      .description("Color in sRGB color space")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");
}

void rna_def_texmat_common(rna::StructBuilder srna, const char *texspace_editable)
{
  /* texture space */
  srna.add_bool("auto_texspace")
      .sdna("texspace_flag", ME_TEXSPACE_FLAG_AUTO)
      .label("Auto Texture Space")
      .description("Adjust active object's texture space automatically when transforming object");

  srna.add_float_array("texspace_location", 3, PROP_TRANSLATION)
      .sdna("texspace_location")
      .label("Texture Space Location")
      .description("Texture space location")
      .funcs("rna_Mesh_texspace_location_get")
      .editable_func(texspace_editable)
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_float_array("texspace_size", 3, PROP_XYZ)
      .sdna("texspace_size")
      .proportional()
      .label("Texture Space Size")
      .description("Texture space size")
      .funcs("rna_Mesh_texspace_size_get")
      .editable_func(texspace_editable)
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  /* materials */
  srna.add_collection("materials")
      .sdna("mat", "totcol")
      .struct_type("Material")
      .label("Materials")
      .srna("IDMaterials") /* see rna_ID.cc */
      .overridable_library()
      .override_funcs(nullptr, nullptr, "rna_Mesh_materials_override_apply")
      .funcs(nullptr,
             nullptr,
             nullptr,
             nullptr,
             nullptr,
             nullptr,
             nullptr,
             "rna_IDMaterials_assign_int");
}

/* scene.objects */
/* mesh.vertices */
static void rna_def_mesh_vertices(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  // PropertyRNA *prop;

  cprop.srna("MeshVertices");
  rna::StructBuilder srna = rna::add_struct(brna, "MeshVertices");
  srna.sdna("Mesh").label("Mesh Vertices").description("Collection of mesh vertices");

  rna::FunctionBuilder func = srna.add_function("add", "ED_mesh_verts_add");
  func.use_reports();
  func.add_int("count")
      .label("Count")
      .description("Number of vertices to add")
      .range(0, INT_MAX)
      .required();
#  if 0 /* BMESH_TODO Remove until BMesh merge */
  func = srna.add_function("remove", "ED_mesh_verts_remove");
  func
      .use_reports();
  func.add_int("count")
      .label("Count")
      .description("Number of vertices to remove")
      .range(0, INT_MAX);
#  endif
}

/* mesh.edges */
static void rna_def_mesh_edges(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  // PropertyRNA *prop;

  cprop.srna("MeshEdges");
  rna::StructBuilder srna = rna::add_struct(brna, "MeshEdges");
  srna.sdna("Mesh").label("Mesh Edges").description("Collection of mesh edges");

  rna::FunctionBuilder func = srna.add_function("add", "ED_mesh_edges_add");
  func.use_reports();
  func.add_int("count")
      .label("Count")
      .description("Number of edges to add")
      .range(0, INT_MAX)
      .required();
#  if 0 /* BMESH_TODO Remove until BMesh merge */
  func = srna.add_function("remove", "ED_mesh_edges_remove");
  func
      .use_reports();
  func.add_int("count")
      .label("Count")
      .description("Number of edges to remove")
      .range(0, INT_MAX);
#  endif
}

/* mesh.loop_triangles */
static void rna_def_mesh_looptris(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("MeshLoopTriangles");
  rna::StructBuilder srna = rna::add_struct(brna, "MeshLoopTriangles");
  srna.sdna("Mesh")
      .label("Mesh Loop Triangles")
      .description("Tessellation of mesh polygons into triangles");
}

/* mesh.loops */
static void rna_def_mesh_loops(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  // PropertyRNA *prop;

  cprop.srna("MeshLoops");
  rna::StructBuilder srna = rna::add_struct(brna, "MeshLoops");
  srna.sdna("Mesh").label("Mesh Loops").description("Collection of mesh loops");

  rna::FunctionBuilder func = srna.add_function("add", "ED_mesh_loops_add");
  func.use_reports();
  func.add_int("count")
      .label("Count")
      .description("Number of loops to add")
      .range(0, INT_MAX)
      .required();
}

/* mesh.polygons */
static void rna_def_mesh_polygons(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("MeshPolygons");
  rna::StructBuilder srna = rna::add_struct(brna, "MeshPolygons");
  srna.sdna("Mesh").label("Mesh Polygons").description("Collection of mesh polygons");

  srna.add_int("active")
      .sdna("act_face")
      .animatable(false)
      .label("Active Polygon")
      .description("The active face for this mesh");

  rna::FunctionBuilder func = srna.add_function("add", "ED_mesh_faces_add");
  func.use_reports();
  func.add_int("count")
      .label("Count")
      .description("Number of polygons to add")
      .range(0, INT_MAX)
      .required();
}

/* Defines a read-only vector type since normals can not be modified manually. */
static void rna_def_normal_layer_value(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MeshNormalValue");
  srna.sdna("vec3f").label("Mesh Normal Vector").description("Vector in a mesh normal array");

  srna.add_float_array("vector", 3, PROP_DIRECTION)
      .label("Vector")
      .description("3D vector")
      .sdna("x")
      .editable(false);
}

static void rna_def_loop_colors(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("LoopColors");
  rna::StructBuilder srna = rna::add_struct(brna, "LoopColors");
  srna.sdna("Mesh").label("Loop Colors").description("Collection of vertex colors");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Mesh_vertex_color_new");
  func.description("Add a vertex color layer to Mesh").use_reports();
  func.add_string("name").label("").description("Vertex color name").default_value("Col");
  func.add_bool("do_init")
      .label("")
      .description("Whether new layer's data should be initialized by copying current active one")
      .default_value(true);
  func.add_pointer("layer")
      .struct_type("MeshLoopColorLayer")
      .label("")
      .description("The newly created layer")
      .never_null()
      .rna_pointer()
      .function_return();

  func = srna.add_function("remove", "rna_Mesh_vertex_color_remove");
  func.description("Remove a vertex color layer").use_reports();
  func.add_pointer("layer")
      .struct_type("MeshLoopColorLayer")
      .label("")
      .description("The layer to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  srna.add_pointer("active")
      .struct_type("MeshLoopColorLayer")
      .funcs("rna_Mesh_vertex_color_active_get", "rna_Mesh_vertex_color_active_set")
      .editable()
      .never_unlink()
      .label("Active Vertex Color Layer")
      .description("Active vertex color layer")
      .update("rna_Mesh_update_data_edit_active_color");

  srna.add_int("active_index", PROP_UNSIGNED)
      .funcs("rna_Mesh_vertex_color_active_index_get",
             "rna_Mesh_vertex_color_active_index_set",
             "rna_Mesh_vertex_color_index_range")
      .animatable(false)
      .label("Active Vertex Color Index")
      .description("Active vertex color index")
      .update("rna_Mesh_update_data_edit_active_color");
}

static void rna_def_uv_layers(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("UVLoopLayers");
  rna::StructBuilder srna = rna::add_struct(brna, "UVLoopLayers");
  srna.sdna("Mesh").label("UV Map Layers").description("Collection of UV map layers");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Mesh_uv_layers_new");
  func.use_reports().description("Add a UV map layer to Mesh");
  func.add_string("name").label("").description("UV map name").default_value("UVMap");
  func.add_bool("do_init")
      .label("")
      .description(
          "Whether new layer's data should be initialized by copying current active one, "
          "or if none is active, with a default UVmap")
      .default_value(true);
  func.add_pointer("layer")
      .struct_type("MeshUVLoopLayer")
      .label("")
      .description("The newly created layer")
      .rna_pointer()
      .function_return();

  func = srna.add_function("remove", "rna_Mesh_uv_layers_remove");
  func.description("Remove a UV map layer").use_reports();
  func.add_pointer("layer")
      .struct_type("MeshUVLoopLayer")
      .label("")
      .description("The layer to remove")
      .never_null()
      .required()
      .rna_pointer();

  srna.add_pointer("active")
      .struct_type("MeshUVLoopLayer")
      .funcs("rna_Mesh_uv_layer_active_get", "rna_Mesh_uv_layer_active_set")
      .animatable(false)
      .editable()
      .never_unlink()
      .label("Active UV Map Layer")
      .description("Active UV Map layer")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_int("active_index", PROP_UNSIGNED)
      .funcs("rna_Mesh_uv_layer_active_index_get",
             "rna_Mesh_uv_layer_active_index_set",
             "rna_Mesh_uv_layer_index_range")
      .animatable(false)
      .label("Active UV Map Index")
      .description("Active UV map index")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_pointer("active_render")
      .struct_type("MeshUVLoopLayer")
      .funcs("rna_Mesh_uv_layer_default_get", "rna_Mesh_uv_layer_default_set")
      .animatable(false)
      .editable()
      .never_unlink()
      .label("Active Render UV Map Layer")
      .description("Active Render UV Map layer")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_int("active_render_index", PROP_UNSIGNED)
      .funcs("rna_Mesh_uv_layer_default_index_get",
             "rna_Mesh_uv_layer_default_index_set",
             "rna_Mesh_uv_layer_index_range")
      .animatable(false)
      .label("Active Render UV Map Index")
      .description("Active Render UV map index")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");
}

/** TODO: Remove API in 6.0. */
static void rna_def_skin_vertices(BlenderRNA *brna, PropertyRNA * /*cprop*/)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MeshSkinVertexLayer");
  srna.label("Mesh Skin Vertex Layer")
      .description("Per-vertex skin data for use with the Skin modifier")
      .path_func("rna_MeshSkinVertexLayer_path");

  srna.add_string("name")
      .name_property()
      .funcs("rna_Attribute_name_get", "rna_Attribute_name_length", "rna_Attribute_name_set")
      .maxlength(MAX_CUSTOMDATA_LAYER_NAME_NO_PREFIX)
      .label("Name")
      .description("Name of skin layer")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_collection("data")
      .struct_type("MeshSkinVertex")
      .label("Data")
      .override_ignore()
      .funcs("rna_Attribute_data_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_Attribute_data_length",
             "rna_MeshSkinVertexLayer_data_lookup_int");

  /* SkinVertex struct */
  srna = rna::add_struct(brna, "MeshSkinVertex");
  srna.label("Skin Vertex")
      .description("Per-vertex skin data for use with the Skin modifier")
      .path_func("rna_MeshSkinVertex_path");

  srna.add_float_array("radius", 2, PROP_UNSIGNED)
      .funcs("rna_MeshSkinVertex_radius_get", "rna_MeshSkinVertex_radius_set")
      .soft_range(0.001, 100.0)
      .step(1)
      .label("Radius")
      .description("Radius of the skin")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  /* Flags */

  srna.add_bool("use_root")
      .funcs("rna_MeshSkinVertex_use_root_get", "rna_MeshSkinVertex_use_root_set")
      .label("Root")
      .description(
          "Vertex is a root for rotation calculations and armature generation, "
          "setting this flag does not clear other roots in the same mesh island")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  srna.add_bool("use_loose")
      .funcs("rna_MeshSkinVertex_use_loose_get", "rna_MeshSkinVertex_use_loose_set")
      .label("Loose")
      .description("If vertex has multiple adjacent edges, it is hulled to them directly")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");
}

static void rna_def_looptri_poly_value(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ReadOnlyInteger");
  srna.sdna("MIntProperty").label("Read-only Integer");

  srna.add_int("value").label("Value").sdna("i").editable(false);
}

static void rna_def_mesh(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "Mesh", "ID");
  srna.label("Mesh")
      .description("Mesh data-block defining geometric surfaces")
      .icon(ICON_MESH_DATA);

  prop = srna.add_collection("vertices")
             .funcs("rna_Mesh_vertices_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_iterator_array_get",
                    "rna_Mesh_vertices_length",
                    "rna_Mesh_vertices_lookup_int")
             .struct_type("MeshVertex")
             .override_ignore()
             .label("Vertices")
             .description("Vertices of the mesh");
  rna_def_mesh_vertices(brna, prop);

  prop = srna.add_collection("edges")
             .funcs("rna_Mesh_edges_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_iterator_array_get",
                    "rna_Mesh_edges_length",
                    "rna_Mesh_edges_lookup_int")
             .struct_type("MeshEdge")
             .override_ignore()
             .label("Edges")
             .description("Edges of the mesh");
  rna_def_mesh_edges(brna, prop);

  prop = srna.add_collection("loops")
             .funcs("rna_Mesh_loops_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_iterator_array_get",
                    "rna_Mesh_loops_length",
                    "rna_Mesh_loops_lookup_int")
             .struct_type("MeshLoop")
             .override_ignore()
             .label("Loops")
             .description("Loops of the mesh (face corners)");
  rna_def_mesh_loops(brna, prop);

  prop = srna.add_collection("polygons")
             .funcs("rna_Mesh_polygons_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_iterator_array_get",
                    "rna_Mesh_polygons_length",
                    "rna_Mesh_polygons_lookup_int")
             .struct_type("MeshPolygon")
             .override_ignore()
             .label("Polygons")
             .description("Polygons of the mesh");
  rna_def_mesh_polygons(brna, prop);

  rna_def_normal_layer_value(brna);

  static const EnumPropertyItem normal_domain_items[] = {
      {int(bke::MeshNormalDomain::Point), "POINT", 0, "Point", ""},
      {int(bke::MeshNormalDomain::Face), "FACE", 0, "Face", ""},
      {int(bke::MeshNormalDomain::Corner), "CORNER", 0, "Corner", ""},
  };

  srna.add_enum("normals_domain")
      .items(normal_domain_items)
      .label("Normal Domain")
      .description(
          "The attribute domain that gives enough information to represent the mesh's normals")
      .editable(false)
      .funcs("rna_Mesh_normals_domain_get");

  srna.add_collection("vertex_normals")
      .struct_type("MeshNormalValue")
      .override_ignore()
      .label("Vertex Normals")
      .description(
          "The normal direction of each vertex, defined as the average of the "
          "surrounding face normals")
      .funcs("rna_Mesh_vertex_normals_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_Mesh_vertex_normals_length",
             "rna_Mesh_vertex_normals_lookup_int");

  srna.add_collection("polygon_normals")
      .struct_type("MeshNormalValue")
      .override_ignore()
      .label("Polygon Normals")
      .description(
          "The normal direction of each face, defined by the winding order "
          "and position of its vertices")
      .funcs("rna_Mesh_poly_normals_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_Mesh_poly_normals_length",
             "rna_Mesh_poly_normals_lookup_int");

  srna.add_collection("corner_normals")
      .struct_type("MeshNormalValue")
      .override_ignore()
      .label("Corner Normals")
      .description(
          "The \"split\" normal direction of each face corner, influenced by vertex normals, "
          "sharp faces, sharp edges, and custom normals. May be empty.")
      .funcs("rna_Mesh_corner_normals_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_Mesh_corner_normals_length",
             "rna_Mesh_corner_normals_lookup_int");

  prop = srna.add_collection("loop_triangles")
             .funcs("rna_Mesh_loop_triangles_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_iterator_array_get",
                    "rna_Mesh_loop_triangles_length",
                    "rna_Mesh_loop_triangles_lookup_int")
             .struct_type("MeshLoopTriangle")
             .override_ignore()
             .label("Loop Triangles")
             .description("Tessellation of mesh polygons into triangles");
  rna_def_mesh_looptris(brna, prop);

  rna_def_looptri_poly_value(brna);

  srna.add_collection("loop_triangle_polygons")
      .funcs("rna_Mesh_loop_triangle_polygons_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_Mesh_loop_triangles_length",
             "rna_Mesh_loop_triangle_polygons_lookup_int")
      .struct_type("ReadOnlyInteger")
      .override_ignore()
      .editable(false)
      .label("Triangle Faces")
      .description("The face index for each loop triangle");

  srna.add_pointer("texture_mesh")
      .sdna("texcomesh")
      .editable()
      .id_self_check()
      .overridable_library()
      .label("Texture Mesh")
      .description("Use another mesh for texture indices (vertex indices must be aligned)");

  /* UV loop layers */
  prop = srna.add_collection("uv_layers")
             .funcs("rna_Mesh_uv_layers_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_Mesh_uv_layers_iterator_get",
                    "rna_Mesh_uv_layers_length")
             .struct_type("MeshUVLoopLayer")
             .override_ignore()
             .label("UV Loop Layers")
             .description("All UV loop layers");
  rna_def_uv_layers(brna, prop);

  srna.add_pointer("uv_layer_clone")
      .struct_type("MeshUVLoopLayer")
      .funcs("rna_Mesh_uv_layer_clone_get", "rna_Mesh_uv_layer_clone_set")
      .editable()
      .override_ignore()
      .label("Clone UV Loop Layer")
      .description("UV loop layer to be used as cloning source");

  srna.add_int("uv_layer_clone_index", PROP_UNSIGNED)
      .funcs("rna_Mesh_uv_layer_clone_index_get",
             "rna_Mesh_uv_layer_clone_index_set",
             "rna_Mesh_uv_layer_index_range")
      .animatable(false)
      .label("Clone UV Loop Layer Index")
      .description("Clone UV loop layer index");

  srna.add_pointer("uv_layer_stencil")
      .struct_type("MeshUVLoopLayer")
      .funcs("rna_Mesh_uv_layer_stencil_get", "rna_Mesh_uv_layer_stencil_set")
      .editable()
      .override_ignore()
      .label("Mask UV Loop Layer")
      .description("UV loop layer to mask the painted area");

  srna.add_int("uv_layer_stencil_index", PROP_UNSIGNED)
      .funcs("rna_Mesh_uv_layer_stencil_index_get",
             "rna_Mesh_uv_layer_stencil_index_set",
             "rna_Mesh_uv_layer_index_range")
      .animatable(false)
      .label("Mask UV Loop Layer Index")
      .description("Mask UV loop layer index")
      .update("rna_Mesh_update_data_legacy_deg_tag_all");

  /* Vertex colors */

  prop = srna.add_collection("vertex_colors")
             .funcs("rna_Mesh_vertex_colors_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_Mesh_vertex_colors_iterator_get",
                    "rna_Mesh_vertex_colors_length")
             .struct_type("MeshLoopColorLayer")
             .override_ignore()
             .label("Vertex Colors")
             .description("Legacy vertex color layers. Deprecated, use color attributes instead.");
  rna_def_loop_colors(brna, prop);

  /* Skin vertices */
  prop = srna.add_collection("skin_vertices")
             .funcs("rna_Mesh_skin_vertices_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_Mesh_skin_vertices_iterator_get",
                    "rna_Mesh_skin_vertices_length")
             .struct_type("MeshSkinVertexLayer")
             .override_ignore()
             .label("Skin Vertices")
             .description("All skin vertices");
  rna_def_skin_vertices(brna, prop);
  /* End skin vertices */

  /* Attributes */
  rna_def_attributes_common(srna, AttributeOwnerType::Mesh);

  /* Remesh */
  srna.add_float("remesh_voxel_size", PROP_DISTANCE)
      /* NOTE: allow zero (which skips computation), to avoid zero clamping
       * to a small value which is likely to run out of memory, see: #130526. */
      .sdna("remesh_voxel_size")
      .range(0, FLT_MAX)
      .soft_range(0.0001f, FLT_MAX)
      .step(0.01)
      .precision(4)
      .label("Voxel Size")
      .description(
          "Size of the voxel in object space used for volume evaluation. Lower "
          "values preserve finer details.")
      .update("rna_Mesh_update_draw")
      .animatable(false)
      .no_deg_update();

  srna.add_float("remesh_voxel_adaptivity")
      .sdna("remesh_voxel_adaptivity")
      .range(0.0f, 1.0f)
      .step(0.01)
      .precision(4)
      .label("Adaptivity")
      .description(
          "Reduces the final face count by simplifying geometry where detail is not needed, "
          "generating triangles. A value greater than 0 disables Fix Poles.")
      .update("rna_Mesh_update_draw")
      .animatable(false)
      .no_deg_update();

  srna.add_bool("use_remesh_fix_poles")
      .sdna("flag", ME_REMESH_FIX_POLES)
      .label("Fix Poles")
      .description("Produces fewer poles and a better topology flow")
      .update("rna_Mesh_update_draw")
      .animatable(false)
      .no_deg_update();

  srna.add_bool("use_remesh_preserve_volume")
      .sdna("flag", ME_REMESH_REPROJECT_VOLUME)
      .default_value(true)
      .label("Preserve Volume")
      .description("Projects the mesh to preserve the volume and details of the original mesh")
      .update("rna_Mesh_update_draw")
      .animatable(false)
      .no_deg_update();

  srna.add_bool("use_remesh_preserve_attributes")
      .sdna("flag", ME_REMESH_REPROJECT_ATTRIBUTES)
      .default_value(true)
      .label("Preserve Attributes")
      .description("Transfer all attributes to the new mesh")
      .update("rna_Mesh_update_draw")
      .animatable(false)
      .no_deg_update();

  srna.add_enum("remesh_mode")
      .sdna("remesh_mode")
      .items(rna_enum_mesh_remesh_mode_items)
      .label("Remesh Mode")
      .update("rna_Mesh_update_draw")
      .animatable(false)
      .no_deg_update();

  /* End remesh */

  /* Symmetry */
  srna.add_bool("use_mirror_x")
      .sdna("symmetry", ME_SYMMETRY_X)
      .animatable(false)
      .label("X")
      .description("Enable symmetry in the X axis")
      .update("rna_Mesh_update_draw");

  srna.add_bool("use_mirror_y")
      .sdna("symmetry", ME_SYMMETRY_Y)
      .animatable(false)
      .label("Y")
      .description("Enable symmetry in the Y axis")
      .update("rna_Mesh_update_draw");

  srna.add_bool("use_mirror_z")
      .sdna("symmetry", ME_SYMMETRY_Z)
      .animatable(false)
      .label("Z")
      .description("Enable symmetry in the Z axis")
      .update("rna_Mesh_update_draw");

  srna.add_bool("use_mirror_vertex_groups")
      .sdna("editflag", ME_EDIT_MIRROR_VERTEX_GROUPS)
      .animatable(false)
      .label("Mirror Vertex Groups")
      .description(
          "Mirror the left/right vertex groups when painting. The symmetry axis "
          "is determined by the symmetry settings.")
      .update("rna_Mesh_update_draw");

  srna.add_bool("use_radial_symmetry")
      .sdna("symmetry", ME_SYMMETRY_RADIAL)
      .animatable(false)
      .label("Radial Symmetry")
      .description("Mirror brush strokes radially around a central axis.")
      .update("rna_Mesh_update_draw");

  srna.add_int_array("radial_symmetry", 3, PROP_XYZ)
      .sdna("radial_symmetry")
      .animatable(false)
      .default_value(1)
      .range(1, 64)
      .soft_range(1, 32)
      .label("Radial Symmetry Count")
      .description("Number of mirrored regions around a central axis");
  /* End Symmetry */

  RNA_define_verify_sdna(false);
  srna.add_bool("has_custom_normals")
      .sdna("")
      .editable(false)
      .label("Has Custom Normals")
      .description("True if there is custom normal data for this mesh")
      .funcs("rna_Mesh_has_custom_normals_get");
  RNA_define_verify_sdna(true);

  srna.add_pointer("texco_mesh")
      .sdna("texcomesh")
      .editable()
      .overridable_library()
      .label("Texture Space Mesh")
      .description("Derive texture coordinates from another mesh");

  srna.add_pointer("shape_keys")
      .sdna("key")
      .overridable_library()
      .no_ownership(false)
      .label("Shape Keys");

  /* texture space */
  srna.add_bool("use_auto_texspace")
      .sdna("texspace_flag", ME_TEXSPACE_FLAG_AUTO)
      .label("Auto Texture Space")
      .description("Adjust active object's texture space automatically when transforming object")
      .update("rna_Mesh_update_geom_and_params");

#  if 0
  srna.add_float_array("texspace_location", 3, PROP_TRANSLATION)
      .label("Texture Space Location")
      .description("Texture space location")
      .editable_func("rna_Mesh_texspace_editable")
      .funcs("rna_Mesh_texspace_location_get", "rna_Mesh_texspace_location_set")
      .update("rna_Mesh_update_draw");
#  endif

  /* editflag */
  srna.add_bool("use_mirror_topology")
      .sdna("editflag", ME_EDIT_MIRROR_TOPO)
      .animatable(false)
      .label("Topology Mirror")
      .description(
          "Use topology based mirroring "
          "(for when both sides of mesh have matching, unique topology)");

  srna.add_bool("use_paint_bone_selection")
      .sdna_negative("editflag", ME_EDIT_PAINT_FACE_SEL | ME_EDIT_PAINT_VERT_SEL)
      .animatable(false)
      .label("Bone Selection")
      .description("Bone selection during painting")
      .icon(ICON_BONE_DATA)
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_Mesh_update_bone_selection_mode");

  srna.add_bool("use_paint_mask")
      .sdna("editflag", ME_EDIT_PAINT_FACE_SEL)
      .animatable(false)
      .label("Paint Mask")
      .description("Face selection masking for painting")
      .icon(ICON_FACESEL)
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_Mesh_update_facemask");

  srna.add_bool("use_paint_mask_vertex")
      .sdna("editflag", ME_EDIT_PAINT_VERT_SEL)
      .animatable(false)
      .label("Vertex Selection")
      .description("Vertex selection masking for painting")
      .icon(ICON_VERTEXSEL)
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_Mesh_update_vertmask");

  /* readonly editmesh info - use for extrude menu */
  srna.add_int("total_vert_sel", PROP_UNSIGNED)
      .funcs("rna_Mesh_tot_vert_get")
      .label("Selected Vertex Total")
      .description("Selected vertex count in editmode")
      .editable(false);

  srna.add_int("total_edge_sel", PROP_UNSIGNED)
      .funcs("rna_Mesh_tot_edge_get")
      .label("Selected Edge Total")
      .description("Selected edge count in editmode")
      .editable(false);

  srna.add_int("total_face_sel", PROP_UNSIGNED)
      .funcs("rna_Mesh_tot_face_get")
      .label("Selected Face Total")
      .description("Selected face count in editmode")
      .editable(false);

  srna.add_bool("is_editmode")
      .funcs("rna_Mesh_is_editmode_get")
      .editable(false)
      .label("Is Editmode")
      .description("True when used in editmode");

  /* pointers */
  rna_def_animdata_common(srna);
  rna_def_texmat_common(srna, "rna_Mesh_texspace_editable");

  RNA_api_mesh(srna);
}

void RNA_def_mesh(BlenderRNA *brna)
{
  rna_def_mesh(brna);
  rna_def_mvert(brna);
  rna_def_mvert_group(brna);
  rna_def_medge(brna);
  rna_def_mlooptri(brna);
  rna_def_mloop(brna);
  rna_def_mpolygon(brna);
  rna_def_mloopuv(brna);
  rna_def_mloopcol(brna);
}

}  // namespace blender

#endif

/** \} */
