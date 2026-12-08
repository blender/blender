/* SPDX-FileCopyrightText: 2021 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 */

#include "BLI_ranked_bit_span.hh"

#include <atomic>

#include "GPU_index_buffer.hh"

#include "draw_subdivision.hh"
#include "extract_mesh.hh"

namespace blender::draw {

/**
 * The number of selected faces using each edge, saturated at 2 (concurrent increments can make
 * it a bit larger, which doesn't matter). Edges used by multiple selected faces are inside the
 * selection and aren't drawn. Edges that aren't drawn for other reasons (loose, hidden, or
 * unmapped) also start at 2, so a count below 2 means the edge is drawn.
 */
static Array<uint8_t> count_selected_faces_per_edge(const MeshRenderData &mr)
{
  const OffsetIndices faces = mr.faces;
  const Span<int> corner_edges = mr.corner_edges;
  const Span<bool> select_poly = mr.select_poly;
  const Span<bool> hide_edge = mr.hide_edge;
  const int *orig_index_edge = mr.orig_index_edge;

  Array<uint8_t> counts(mr.edges_num, NoInitialization());
  threading::parallel_for(counts.index_range(), 4096, [&](const IndexRange range) {
    for (const int edge : range) {
      const bool hidden = (!hide_edge.is_empty() && hide_edge[edge]) ||
                          (orig_index_edge && orig_index_edge[edge] == ORIGINDEX_NONE);
      counts[edge] = hidden ? 2 : 0;
    }
  });
  index_mask::masked_fill(counts.as_mutable_span(), uint8_t(2), mr.loose_edges);

  if (select_poly.is_empty()) {
    return counts;
  }
  threading::parallel_for(faces.index_range(), 2048, [&](const IndexRange range) {
    for (const int face : range) {
      if (!select_poly[face]) {
        continue;
      }
      for (const int edge : corner_edges.slice(faces[face])) {
        std::atomic_ref count(counts[edge]);
        if (count.load(std::memory_order_relaxed) < 2) {
          count.fetch_add(1, std::memory_order_relaxed);
        }
      }
    }
  });
  return counts;
}

/**
 * For selected faces only draw the edges using a single selected face. Other visible edges have no
 * selected faces, and can use any face's corners.
 */
static uint8_t selected_faces_num_to_write(const Span<bool> select_poly, const int face)
{
  return (!select_poly.is_empty() && select_poly[face]) ? 1 : 0;
}

gpu::IndexBufPtr extract_lines_paint_mask(const MeshRenderData &mr)
{
  const OffsetIndices faces = mr.faces;
  const Span<int> corner_edges = mr.corner_edges;
  const Span<bool> select_poly = mr.select_poly;

  const Array<uint8_t> selected_faces_num = count_selected_faces_per_edge(mr);

  IndexMaskMemory memory;
  const RankedBitSpan edge_to_ibo = RankedBitSpan::from_predicate(
      mr.edges_num, memory, [&](const int edge) { return selected_faces_num[edge] < 2; });

  GPUIndexBufBuilder builder;
  const int max_index = mr.corners_num;
  GPU_indexbuf_init(&builder, GPU_PRIM_LINES, edge_to_ibo.size(), max_index);
  MutableSpan<uint2> data = GPU_indexbuf_get_data(&builder).cast<uint2>();

  /* Like #extract_lines, multiple unselected faces may write the same edge. */
  const bool all_visible = edge_to_ibo.size() == mr.edges_num;
  threading::parallel_for(faces.index_range(), 2048, [&](const IndexRange range) {
    for (const int face_index : range) {
      const IndexRange face = faces[face_index];
      const uint8_t write_num = selected_faces_num_to_write(select_poly, face_index);
      for (const int corner : face) {
        const int edge = corner_edges[corner];
        if (selected_faces_num[edge] == write_num) {
          const int ibo_index = all_visible ? edge : edge_to_ibo.index_of(edge);
          data[ibo_index] = edge_from_corners(face, corner);
        }
      }
    }
  });

  return gpu::IndexBufPtr(GPU_indexbuf_build_ex(&builder, 0, max_index, false));
}

gpu::IndexBufPtr extract_lines_paint_mask_subdiv(const MeshRenderData &mr,
                                                 const DRWSubdivCache &subdiv_cache)
{
  const Span<bool> select_poly = mr.select_poly;
  const int edges_per_edge = subdiv_edges_per_coarse_edge(subdiv_cache);
  const int quads_num = subdiv_cache.num_subdiv_quads;
  const int max_index = subdiv_cache.num_subdiv_loops;

  GPUIndexBufBuilder builder;
  if (quads_num == 0) {
    GPU_indexbuf_init(&builder, GPU_PRIM_LINES, 0, max_index);
    return gpu::IndexBufPtr(GPU_indexbuf_build_ex(&builder, 0, max_index, false));
  }

  /* Visibility and selection come from the base mesh. */
  const Array<uint8_t> selected_faces_num = count_selected_faces_per_edge(mr);

  IndexMaskMemory memory;
  const RankedBitSpan edge_to_ibo = RankedBitSpan::from_predicate(
      mr.edges_num, memory, [&](const int edge) { return selected_faces_num[edge] < 2; });

  GPU_indexbuf_init(&builder, GPU_PRIM_LINES, edge_to_ibo.size() * edges_per_edge, max_index);
  MutableSpan<uint2> data = GPU_indexbuf_get_data(&builder).cast<uint2>();

  /* The first subdivided edges are grouped by the base mesh edge they come from, see
   * #bke::subdiv::MeshLayout. The rest are inside base mesh faces and aren't drawn. */
  const int base_edge_subdiv_edges_num = mr.edges_num * edges_per_edge;
  const Span<int> subdiv_loop_face_index(subdiv_cache.subdiv_loop_face_index,
                                         subdiv_cache.num_subdiv_loops);
  const Span<int> subdiv_loop_subdiv_edge_index(subdiv_cache.subdiv_loop_subdiv_edge_index,
                                                subdiv_cache.num_subdiv_loops);
  threading::parallel_for(IndexRange(quads_num), 4096, [&](const IndexRange range) {
    for (const int subdiv_quad_index : range) {
      const int coarse_face_index = subdiv_loop_face_index[subdiv_quad_index * 4];
      const uint8_t write_num = selected_faces_num_to_write(select_poly, coarse_face_index);
      const IndexRange subdiv_face(subdiv_quad_index * 4, 4);
      for (const int corner : subdiv_face) {
        const int subdiv_edge = subdiv_loop_subdiv_edge_index[corner];
        if (subdiv_edge >= base_edge_subdiv_edges_num) {
          continue;
        }
        const int coarse_edge = subdiv_edge / edges_per_edge;
        if (selected_faces_num[coarse_edge] == write_num) {
          const int ibo_index = edge_to_ibo.index_of(coarse_edge) * edges_per_edge +
                                subdiv_edge % edges_per_edge;
          data[ibo_index] = edge_from_corners(subdiv_face, corner);
        }
      }
    }
  });

  return gpu::IndexBufPtr(GPU_indexbuf_build_ex(&builder, 0, max_index, false));
}

}  // namespace blender::draw
