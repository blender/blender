/* SPDX-FileCopyrightText: 2021 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 */

#include <atomic>

#include "BLI_map.hh"
#include "BLI_math_geom.hh"
#include "BLI_offset_indices.hh"

#include "BKE_editmesh.hh"
#include "BKE_mesh.hh"

#include "GPU_index_buffer.hh"

#include "draw_subdivision.hh"
#include "extract_mesh.hh"

namespace blender::draw {

/**
 * Each primitive contains a triangle edge and the corners opposite to it in the
 * two triangles that use it. A face edge is identified by its first corner, `a` below.
 *
 *              z
 *             / \       Face A has a triangle (z, a, b) containing its edge from `a` to `b`.
 *            /   \      `z` is the "opposite" corner of `a`.
 *           /  A  \
 *          a ----> b
 *          q <---- p    Face B uses the same edge in the other direction, from `p` to `q`.
 *           \  B  /     `p` is the "partner" of `a` (and `a` is the partner of `p`).
 *            \   /      `w` is the opposite corner of `p`.
 *             \ /
 *              w        The primitive is (z, a, b, w).
 *
 * An edge not used by exactly two faces with consistent winding has no partner and gets a separate
 * primitive with the same corner at both ends (z, a, b, z) for every face. A face's inner edges
 * are shared by two triangles of that face, like a face edge with a partner.
 *
 * Primitives are stored in face order, so their positions can be found with a prefix sum of the
 * number of primitives in each face. Each shared edge is added by only one of its triangles.
 */

/**
 * The corner of another triangle in the same face that is opposite the edge from a to b
 * (the diagonal is used in the opposite direction there).
 */
static int find_diagonal_opposite(const Span<int3> tris, const int a, const int b)
{
  for (const int3 &tri : tris) {
    for (const int i : IndexRange(3)) {
      if (tri[i] == b && tri[(i + 1) % 3] == a) {
        return tri[(i + 2) % 3];
      }
    }
  }
  return -1;
}

/**
 * Pair each face's diagonals with the corner opposite them in the other triangle. A linear search
 * is fast for small faces, but large N-gons need a map to avoid quadratic time complexity.
 */
class DiagonalOpposites {
  Span<int3> tris_;
  Map<int2, int> map_;

 public:
  DiagonalOpposites(const IndexRange face, const Span<int3> tris) : tris_(tris)
  {
    if (tris.size() <= 16) {
      return;
    }
    map_.reserve(tris.size() * 2);
    for (const int3 &tri : tris) {
      for (const int i : IndexRange(3)) {
        const int a = tri[i];
        const int b = tri[(i + 1) % 3];
        if (b != bke::mesh::face_corner_next(face, a)) {
          map_.add({a, b}, tri[(i + 2) % 3]);
        }
      }
    }
  }

  int lookup(const int a, const int b) const
  {
    if (map_.is_empty()) {
      return find_diagonal_opposite(tris_, a, b);
    }
    return map_.lookup_default({b, a}, -1);
  }
};

/**
 * \param face_corners: Return the corners of a face as an #IndexRange.
 * \param face_tris: Return the triangles of a face, with corner indices.
 * \param corner_partner: The partner of each visible corner, or -1 for corners with
 * non-manifold edges (including inconsistent face winding).
 */
template<typename FaceCornersFn, typename FaceTrisFn>
static gpu::IndexBufPtr build_lines_adjacency(const IndexMask &visible_faces,
                                              const int faces_num,
                                              const int corners_num,
                                              const FaceCornersFn &face_corners,
                                              const FaceTrisFn &face_tris,
                                              const Span<int> corner_partner,
                                              bool &r_is_manifold)
{
  Array<int> corner_opposite(corners_num, NoInitialization());
  Array<int> prim_offset_data(faces_num + 1, 0);
  std::atomic<bool> is_manifold = true;

  /* Count the primitives in each face, and find the opposite corner of each face edge. */
  visible_faces.foreach_index(
      [&](const int face_index) {
        const IndexRange face = face_corners(face_index);
        const auto tris_data = face_tris(face_index);
        const Span<int3> tris(tris_data);
        int prims_num = 0;
        bool face_is_manifold = true;
        for (const int3 &tri : tris) {
          for (const int i : IndexRange(3)) {
            const int a = tri[i];
            const int b = tri[(i + 1) % 3];
            if (b == bke::mesh::face_corner_next(face, a)) {
              /* The triangle edge is a face edge. */
              corner_opposite[a] = tri[(i + 2) % 3];
              const int partner = corner_partner[a];
              if (partner == -1) {
                /* A boundary/non-manifold edge: the face edge always gets its own primitive. */
                face_is_manifold = false;
                prims_num++;
              }
              else if (a < partner) {
                /* Shared with the partner's face, which skips the edge. */
                prims_num++;
              }
            }
            else if (a < b) {
              /* The triangle edge is inside a face, not a face edge. */
              prims_num++;
            }
          }
        }
        prim_offset_data[face_index] = prims_num;
        /* Check before writing to avoid contention when many faces are non-manifold. */
        if (!face_is_manifold && is_manifold.load(std::memory_order_relaxed)) {
          is_manifold.store(false, std::memory_order_relaxed);
        }
      },
      exec_mode::grain_size(1024));

  const OffsetIndices prim_offsets = offset_indices::accumulate_counts_to_offsets(
      prim_offset_data);

  GPUIndexBufBuilder builder;
  GPU_indexbuf_init(&builder, GPU_PRIM_LINES_ADJ, prim_offsets.total_size(), corners_num);
  MutableSpan<uint4> data = GPU_indexbuf_get_data(&builder).cast<uint4>();

  /* Fill each face's range of primitives, with the same conditions as when counting above. */
  visible_faces.foreach_index(
      [&](const int face_index) {
        const IndexRange face = face_corners(face_index);
        const auto tris_data = face_tris(face_index);
        const Span<int3> tris(tris_data);
        const DiagonalOpposites diagonals(face, tris);
        MutableSpan<uint4> face_data = data.slice(prim_offsets[face_index]);
        int pos = 0;
        for (const int3 &tri : tris) {
          for (const int i : IndexRange(3)) {
            const int a = tri[i];
            const int b = tri[(i + 1) % 3];
            const int opposite = tri[(i + 2) % 3];
            if (b == bke::mesh::face_corner_next(face, a)) {
              /* The triangle edge is a face edge. */
              const int partner = corner_partner[a];
              if (partner == -1) {
                /* Non-manifold primitive with the same opposite corner at both ends. */
                face_data[pos++] = uint4(opposite, a, b, opposite);
              }
              else if (a < partner) {
                face_data[pos++] = uint4(opposite, a, b, corner_opposite[partner]);
              }
            }
            else if (a < b) {
              /* An inner triangle edge. */
              const int other_opposite = diagonals.lookup(a, b);
              BLI_assert(other_opposite != -1);
              face_data[pos++] = uint4(
                  opposite, a, b, other_opposite == -1 ? opposite : other_opposite);
            }
          }
        }
        BLI_assert(pos == face_data.size());
      },
      exec_mode::grain_size(1024));

  r_is_manifold = is_manifold;
  return gpu::IndexBufPtr(GPU_indexbuf_build_ex(&builder, 0, corners_num, false));
}

/**
 * Find the partner of each corner of the visible faces, or -1 if it has none.
 */
template<typename FaceCornersFn>
static Array<int> calc_corner_partners(const IndexMask &visible_faces,
                                       const FaceCornersFn &face_corners,
                                       const Span<int> corner_verts,
                                       const Span<int> corner_edges,
                                       const int edges_num)
{
  Array<int> edge_users_num(edges_num, 0);
  Array<int2> edge_corners(edges_num, NoInitialization());

  /* Count the users of every edge in parallel. The atomic increment gives each user a unique
   * index, so the first two users can store their corner without conflicts. */
  visible_faces.foreach_index(
      [&](const int face_index) {
        for (const int corner : face_corners(face_index)) {
          const int edge = corner_edges[corner];
          const int user =
              std::atomic_ref(edge_users_num[edge]).fetch_add(1, std::memory_order_relaxed);
          if (user < 2) {
            edge_corners[edge][user] = corner;
          }
        }
      },
      exec_mode::grain_size(1024));

  Array<int> corner_partner(corner_verts.size(), NoInitialization());
  visible_faces.foreach_index(
      [&](const int face_index) {
        for (const int corner : face_corners(face_index)) {
          const int edge = corner_edges[corner];
          if (edge_users_num[edge] != 2) {
            /* Boundary/non-manifold edge. */
            corner_partner[corner] = -1;
            continue;
          }
          const int2 corners = edge_corners[edge];
          const int other = corners[0] == corner ? corners[1] : corners[0];
          /* When both corners start at the same vertex, the edge has the same direction in both
           * faces, so their winding is inconsistent and they aren't connected. */
          corner_partner[corner] = corner_verts[other] == corner_verts[corner] ? -1 : other;
        }
      },
      exec_mode::grain_size(1024));
  return corner_partner;
}

static gpu::IndexBufPtr extract_lines_adjacency_mesh(const MeshRenderData &mr, bool &r_is_manifold)
{
  const OffsetIndices faces = mr.faces;
  const Span<int3> corner_tris = mr.mesh->corner_tris();
  IndexMaskMemory memory;
  const IndexMask visible_faces = mr.hide_poly.is_empty() ?
                                      IndexMask(faces.size()) :
                                      IndexMask::from_bools_inverse(mr.hide_poly, memory);

  const auto face_corners = [&](const int face) { return faces[face]; };
  const auto face_tris = [&](const int face) {
    return corner_tris.slice(bke::mesh::face_triangles_range(faces, face));
  };

  const Array<int> corner_partner = calc_corner_partners(
      visible_faces, face_corners, mr.corner_verts, mr.corner_edges, mr.edges_num);
  return build_lines_adjacency(visible_faces,
                               faces.size(),
                               mr.corners_num,
                               face_corners,
                               face_tris,
                               corner_partner,
                               r_is_manifold);
}

/** The BMesh equivalent of #calc_corner_partners. */
static int bm_corner_partner(const BMLoop &loop)
{
  /* Look for exactly one other visible face around the edge. */
  const BMLoop *partner = nullptr;
  for (const BMLoop *other = loop.radial_next; other != &loop; other = other->radial_next) {
    if (BM_elem_flag_test(other->f, BM_ELEM_HIDDEN)) {
      continue;
    }
    if (partner) {
      return -1;
    }
    partner = other;
  }
  if (!partner) {
    return -1;
  }
  if (partner->v == loop.v) {
    /* The edge has the same direction in both faces, so their winding is inconsistent. */
    return -1;
  }
  return BM_elem_index_get(partner);
}

static gpu::IndexBufPtr extract_lines_adjacency_bmesh(const MeshRenderData &mr,
                                                      bool &r_is_manifold)
{
  BMesh &bm = *mr.bm;
  const Span<std::array<BMLoop *, 3>> looptris = mr.edit_mesh->looptris;
  IndexMaskMemory memory;
  const IndexMask visible_faces = IndexMask::from_predicate(
      IndexRange(bm.totface), memory, [&](const int face) {
        return !BM_elem_flag_test(BM_face_at_index(&bm, face), BM_ELEM_HIDDEN);
      });

  const auto face_corners = [&](const int face_index) {
    const BMFace &face = *BM_face_at_index(&bm, face_index);
    return IndexRange(BM_elem_index_get(BM_FACE_FIRST_LOOP(&face)), face.len);
  };
  const auto face_tris = [&](const int face_index) {
    const IndexRange face = face_corners(face_index);
    const Span<std::array<BMLoop *, 3>> face_looptris = looptris.slice(
        poly_to_tri_count(face_index, face.start()), bke::mesh::face_triangles_num(face.size()));
    Array<int3, 16> tris(face_looptris.size());
    for (const int i : face_looptris.index_range()) {
      tris[i] = int3(BM_elem_index_get(face_looptris[i][0]),
                     BM_elem_index_get(face_looptris[i][1]),
                     BM_elem_index_get(face_looptris[i][2]));
    }
    return tris;
  };

  Array<int> corner_partner(bm.totloop, NoInitialization());
  visible_faces.foreach_index(
      [&](const int face_index) {
        const BMFace &face = *BM_face_at_index(&bm, face_index);
        const BMLoop *loop = BM_FACE_FIRST_LOOP(&face);
        do {
          corner_partner[BM_elem_index_get(loop)] = bm_corner_partner(*loop);
        } while ((loop = loop->next) != BM_FACE_FIRST_LOOP(&face));
      },
      exec_mode::grain_size(1024));

  return build_lines_adjacency(visible_faces,
                               bm.totface,
                               bm.totloop,
                               face_corners,
                               face_tris,
                               corner_partner,
                               r_is_manifold);
}

gpu::IndexBufPtr extract_lines_adjacency(const MeshRenderData &mr, bool &r_is_manifold)
{
  if (mr.extract_type == MeshExtractType::Mesh) {
    return extract_lines_adjacency_mesh(mr, r_is_manifold);
  }
  return extract_lines_adjacency_bmesh(mr, r_is_manifold);
}

gpu::IndexBufPtr extract_lines_adjacency_subdiv(const DRWSubdivCache &subdiv_cache,
                                                bool &r_is_manifold)
{
  const int quads_num = subdiv_cache.num_subdiv_quads;
  const int corners_num = subdiv_cache.num_subdiv_loops;
  const IndexMask all_quads(quads_num);

  const auto quad_corners = [&](const int quad) { return IndexRange(quad * 4, 4); };
  const auto quad_tris = [&](const int quad) {
    const int corner = quad * 4;
    return std::array<int3, 2>{
        int3(corner + 0, corner + 1, corner + 2),
        int3(corner + 0, corner + 2, corner + 3),
    };
  };

  const Array<int> corner_partner = calc_corner_partners(
      all_quads,
      quad_corners,
      Span(subdiv_cache.subdiv_loop_subdiv_vert_index, corners_num),
      Span(subdiv_cache.subdiv_loop_subdiv_edge_index, corners_num),
      subdiv_cache.num_subdiv_edges);
  return build_lines_adjacency(
      all_quads, quads_num, corners_num, quad_corners, quad_tris, corner_partner, r_is_manifold);
}

}  // namespace blender::draw
