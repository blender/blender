/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup bke
 *
 * #Mesh implementation of the UV selection synchronization described by #bmesh_uvselect.hh,
 * which documents the concepts, flags, and flushing rules.
 *
 * - #BM_ELEM_SELECT_UV on a #BMLoop is `.uv_select_vert`, on the corner domain.
 * - #BM_ELEM_SELECT_UV_EDGE on a #BMLoop is `.uv_select_edge`, also on the corner domain.
 * - #BM_ELEM_SELECT_UV on a #BMFace is `.uv_select_face`, on the face domain.
 * - #BMesh::uv_select_sync_valid is #ME_FLAG_UV_SELECT_SYNC_VALID.
 */

#include "BKE_mesh.hh"
#include "BLI_math_vector_types.hh"
#include "BLI_offset_indices.hh"
#include "BLI_ranked_bit_span.hh"
#include "BLI_span.hh"
#include "BLI_virtual_array.hh"

namespace blender::bke::mesh {

/**
 * The mesh state the UV selection connectivity checks need, gathered once so that the checks
 * themselves stay simple and so that the topology maps are looked up once per operation rather
 * than once per element.
 */
struct UVSelectTopology {
  OffsetIndices<int> faces;
  Span<int> corner_verts;
  Span<int> corner_edges;
  RankedBitSpan corner_to_face;
  GroupedSpan<int> vert_to_corner;
  GroupedSpan<int> edge_to_corner;

  /** Empty when no face is hidden. */
  VArraySpan<bool> hide_poly;

  /**
   * The active UV map. When empty, UV connectivity checks are skipped and corners are treated as
   * sharing their UVs, matching `cd_loop_uv_offset` of -1 for the #BMesh versions.
   */
  VArraySpan<float2> uv_map;

  /** Gather the above from \a mesh, building the topology map caches it needs. */
  static UVSelectTopology from_mesh(const Mesh &mesh);

  bool face_hidden(const int face) const
  {
    return !this->hide_poly.is_empty() && this->hide_poly[face];
  }
  int corner_next(const int corner) const
  {
    const IndexRange face = this->faces[this->corner_to_face.rank(corner)];
    return bke::mesh::face_corner_next(face, corner);
  }
  int corner_prev(const int corner) const
  {
    const IndexRange face = this->faces[this->corner_to_face.rank(corner)];
    return bke::mesh::face_corner_prev(face, corner);
  }
};

/**
 * Whether two corners using the same vertex also have the same UV.
 *
 * \note Mirror of #BM_loop_uv_share_vert_check.
 */
inline bool uvselect_corners_share_vert(const UVSelectTopology &topology,
                                        const int corner_a,
                                        const int corner_b)
{
  BLI_assert(topology.corner_verts[corner_a] == topology.corner_verts[corner_b]);
  return topology.uv_map.is_empty() || topology.uv_map[corner_a] == topology.uv_map[corner_b];
}

/**
 * Whether two corners using the same edge also have the same UVs at both of its ends. The corners
 * may wind in opposite directions, in which case the two ends are compared crosswise.
 *
 * \note Mirror of #BM_loop_uv_share_edge_check.
 */
inline bool uvselect_corners_share_edge(const UVSelectTopology &topology,
                                        const int corner_a,
                                        const int corner_b)
{
  BLI_assert(topology.corner_edges[corner_a] == topology.corner_edges[corner_b]);
  if (topology.uv_map.is_empty()) {
    return true;
  }
  const Span<float2> uv_map = topology.uv_map;
  const int next_a = topology.corner_next(corner_a);
  const int next_b = topology.corner_next(corner_b);
  if (topology.corner_verts[corner_a] == topology.corner_verts[corner_b]) {
    return uv_map[corner_a] == uv_map[corner_b] && uv_map[next_a] == uv_map[next_b];
  }
  /* The two faces wind in opposite directions along this edge. */
  return uv_map[corner_a] == uv_map[next_b] && uv_map[next_a] == uv_map[corner_b];
}

}  // namespace blender::bke::mesh
