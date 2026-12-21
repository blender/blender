/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup bke
 */

#include "BLI_math_vector_types.hh"
#include "BLI_offset_indices.hh"
#include "BLI_span.hh"
#include "BLI_vector.hh"

namespace blender {

struct Mesh;
struct OrderedEdge;

namespace bke {

struct AttributeFilter;

/** Calculate edges from faces. */
void mesh_calc_edges(Mesh &mesh, bool keep_existing_edges, bool select_new_edges);

void mesh_calc_edges(Mesh &mesh,
                     bool keep_existing_edges,
                     bool select_new_edges,
                     const AttributeFilter &attribute_filter);

namespace mesh {

/** Unique edges among existing edges followed by other edges. */
struct UniqueEdges {
  /** For every unique edge, the index of its first occurrence. */
  Vector<int> first_indices;
  /** The number of unique edges that are existing edges. */
  int src_unique_num;

  /** Whether the unique edge is one of the existing edges. */
  bool is_existing(const int unique_edge) const
  {
    /* Unique edges are ordered by their first occurrence and existing edges precede other
     * edges, so the unique existing edges are the first #src_unique_num unique edges. */
    return unique_edge < this->src_unique_num;
  }
};

/**
 * \param src_edges_num: The number of existing edges at the start of \a all_edges.
 * \param r_all_edge_to_unique: For every edge, the index of its unique edge.
 */
UniqueEdges find_unique_edges(Span<OrderedEdge> all_edges,
                              int src_edges_num,
                              MutableSpan<int> r_all_edge_to_unique);

/**
 * Combine an array of \a edges followed by the edge of every face corner, as input for
 * #find_unique_edges.
 */
void gather_edges_and_corner_edges(Span<int2> edges,
                                   OffsetIndices<int> faces,
                                   Span<int> corner_verts,
                                   MutableSpan<OrderedEdge> r_all_edges);

/**
 * Find the index of the edge connecting each pair of vertices, or -1 when there is no such edge.
 * If there are duplicate edges, the lowest index is used.
 */
void find_edge_indices(Span<int2> edges, Span<int2> vert_pairs, MutableSpan<int> r_edge_indices);

}  // namespace mesh

}  // namespace bke

}  // namespace blender
