/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup bke
 */

#include <optional>

#include "BLI_array.hh"
#include "BLI_bounds_types.hh"
#include "BLI_cache_mutex.hh"
#include "BLI_math_vector_types.hh"

namespace blender {

struct EditMesh;
struct BMesh;

namespace bke {

struct MeshWrapperCacheData {
  /**
   * Deformed positions calculated by modifiers in the modifier stack that can process an
   * edit mesh input. When this is not empty, the other arrays will depend on the values.
   */
  Array<float3> vert_positions;

  /**
   * Lazily initialized vertex normal cache (used when `vert_positions` is set).
   * Access via #BKE_editmesh_cache_ensure_vert_normals instead of directly.
   */
  Array<float3> vert_normals;
  /**
   * Lazily initialized face normal cache (used when `vert_positions` is set).
   * Access via #BKE_editmesh_cache_ensure_face_normals instead of directly.
   */
  Array<float3> face_normals;
  /**
   * Cache of face centers, also depends on `vert_positions` when it is not empty.
   * Access via #BKE_editmesh_cache_ensure_face_centers instead of directly.
   */
  Array<float3> face_centers;

  /** Bounds of the vertex positions, see #Mesh::bounds_min_max(). */
  Bounds<float3> bounds;
  CacheMutex bounds_mutex;

  MeshWrapperCacheData() = default;
  MeshWrapperCacheData(const MeshWrapperCacheData &other);
};

}  // namespace bke

Span<float3> BKE_editmesh_cache_ensure_face_normals(BMesh &bm, bke::MeshWrapperCacheData &emd);
Span<float3> BKE_editmesh_cache_ensure_vert_normals(BMesh &bm, bke::MeshWrapperCacheData &emd);

Span<float3> BKE_editmesh_cache_ensure_face_centers(BMesh &bm, bke::MeshWrapperCacheData &emd);

std::optional<Bounds<float3>> BKE_editmesh_cache_calc_minmax(BMesh &bm,
                                                             const bke::MeshWrapperCacheData &emd);

}  // namespace blender
