/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup stl
 */

#include <cinttypes>
#include <cmath>

#include "BKE_attribute.hh"
#include "BKE_mesh.hh"
#include "BKE_mesh_edges.hh"

#include "BLI_array.hh"
#include "BLI_array_utils.hh"
#include "BLI_group_values.hh"
#include "BLI_implicit_sharing_ptr.hh"
#include "BLI_index_mask.hh"
#include "BLI_math_vector.hh"
#include "BLI_math_vector_types.hh"
#include "BLI_offset_indices.hh"
#include "BLI_span.hh"
#include "BLI_vector.hh"

#include "DNA_mesh_types.h"

#include "IO_validate.hh"

#include "stl_data.hh"
#include "stl_import_mesh.hh"

#include "CLG_log.h"

namespace blender {

static CLG_LogRef LOG = {"io.stl"};

namespace io::stl {

static bool is_finite(const float3 &value)
{
  return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

/** Add an attribute that takes ownership of the container's data instead of copying it. */
template<typename T, typename Container>
static void add_attribute_with_data(bke::MutableAttributeAccessor &attributes,
                                    const StringRef name,
                                    const bke::AttrDomain domain,
                                    Container &&data)
{
  const ImplicitSharingPtr<ImplicitSharedValue<Container>> sharing_info(
      new ImplicitSharedValue<Container>(std::forward<Container>(data)));
  attributes.add<T>(
      name, domain, bke::AttributeInitShared(sharing_info->data.data(), *sharing_info));
}

Mesh *stl_mesh_from_triangles(const Span<PackedTriangle> tris, const bool use_custom_normals)
{
  if (tris.is_empty()) {
    return BKE_mesh_new_nomain(0, 0, 0, 0);
  }
  if (!validate::size_fits_in_int(tris.size() * 3)) {
    CLOG_ERROR(&LOG, "Too many triangles");
    return nullptr;
  }

  /* Corner arrays are indexed by the triangle index in the file. */
  Array<float3> corner_positions(tris.size() * 3);

  /* Filter invalid triangles before deduplicating vertices so they never leave unused vertices in
   * the mesh. Also copy the positions to a contiguous array while they are loaded. */
  IndexMaskMemory memory;
  const IndexMask valid_tris = IndexMask::from_predicate(
      tris.index_range(), memory, [&](const int64_t i) {
        const PackedTriangle &tri = tris[i];
        const float3 v0 = tri.vertices[0];
        const float3 v1 = tri.vertices[1];
        const float3 v2 = tri.vertices[2];
        corner_positions[i * 3 + 0] = v0;
        corner_positions[i * 3 + 1] = v1;
        corner_positions[i * 3 + 2] = v2;
        if (!is_finite(v0) || !is_finite(v1) || !is_finite(v2)) {
          return false;
        }
        return v0 != v1 && v0 != v2 && v1 != v2;
      });
  const int64_t invalid_tris_num = tris.size() - valid_tris.size();
  if (invalid_tris_num > 0) {
    CLOG_WARN(&LOG,
              "Removed %" PRId64 " degenerate or non-finite triangles during import",
              invalid_tris_num);
  }
  if (valid_tris.is_empty()) {
    return BKE_mesh_new_nomain(0, 0, 0, 0);
  }

  Array<int> face_offset_data(tris.size() + 1);
  offset_indices::fill_constant_group_size(3, 0, face_offset_data);
  const OffsetIndices<int> faces(face_offset_data);
  const IndexMask valid_corners = IndexMask::from_ranges(faces, valid_tris, memory);

  /* Values for invalid triangles are uninitialized. */
  Array<int> corner_verts(tris.size() * 3);
  Vector<int> first_corners;
  if (valid_corners.size() == corner_verts.size()) {
    array_utils::group_values_to_indices(
        corner_positions.as_span(), valid_corners, corner_verts, &first_corners);
  }
  else {
    Array<int> valid_corner_verts(valid_corners.size());
    array_utils::group_values_to_indices(
        corner_positions.as_span(), valid_corners, valid_corner_verts, &first_corners);
    array_utils::scatter(
        valid_corner_verts.as_span(), valid_corners, corner_verts.as_mutable_span());
  }

  Array<float3> positions(first_corners.size());
  array_utils::gather(
      corner_positions.as_span(), first_corners.as_span(), positions.as_mutable_span());
  corner_positions = {};

  const IndexMask duplicate_tris = bke::find_duplicate_faces(
      faces, corner_verts, valid_tris, memory);
  face_offset_data = {};

  if (!duplicate_tris.is_empty()) {
    CLOG_WARN(
        &LOG, "Removed %" PRId64 " duplicate triangles during import", duplicate_tris.size());
  }

  const IndexMask unique_tris = duplicate_tris.complement(valid_tris, memory);

  /* Invalid triangles were skipped before adding vertices, so every vertex is used by at least
   * one triangle and the vertex count cannot exceed the corner count. */
  BLI_assert(positions.size() <= unique_tris.size() * 3);

  const int verts_num = int(positions.size());
  const int faces_num = int(unique_tris.size());
  const int corners_num = faces_num * 3;

  Mesh *mesh = bke::mesh_new_no_attributes(verts_num, 0, faces_num, corners_num);
  bke::MutableAttributeAccessor attributes = mesh->attributes_for_write();

  add_attribute_with_data<float3>(
      attributes, "position", bke::AttrDomain::Point, std::move(positions));

  if (unique_tris.size() == tris.size()) {
    add_attribute_with_data<int>(
        attributes, ".corner_vert", bke::AttrDomain::Corner, std::move(corner_verts));
  }
  else {
    attributes.add<int>(".corner_vert", bke::AttrDomain::Corner, bke::AttributeInitConstruct());
    array_utils::gather(corner_verts.as_span().cast<int3>(),
                        unique_tris,
                        mesh->corner_verts_for_write().cast<int3>());
    corner_verts = {};
  }

  offset_indices::fill_constant_group_size(3, 0, mesh->face_offsets_for_write());
  bke::mesh_smooth_set(*mesh, false);

  /* NOTE: edges must be calculated first before setting custom normals. */
  bke::mesh_calc_edges(*mesh, false, false);

  if (use_custom_normals) {
    Array<float3> corner_normals(corners_num);
    unique_tris.foreach_index_optimized<int>(
        [&](const int tri_i, const int pos) {
          const float3 normal = tris[tri_i].normal;
          /* A zero custom normal means the automatic normal is used. */
          const float3 normalized = is_finite(normal) ? math::normalize(normal) : float3(0);
          corner_normals[pos * 3 + 0] = normalized;
          corner_normals[pos * 3 + 1] = normalized;
          corner_normals[pos * 3 + 2] = normalized;
        },
        exec_mode::grain_size(2048));
    bke::mesh_set_custom_normals_normalized(*mesh, corner_normals);
  }

  return mesh;
}

}  // namespace io::stl
}  // namespace blender
