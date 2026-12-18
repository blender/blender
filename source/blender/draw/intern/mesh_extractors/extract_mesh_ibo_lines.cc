/* SPDX-FileCopyrightText: 2021 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 */

#include <atomic>
#include <optional>

#include "BLI_array_utils.hh"
#include "BLI_math_vector.hh"
#include "BLI_ranked_bit_span.hh"

#include "GPU_index_buffer.hh"

#include "extract_mesh.hh"

#include "draw_cache_inline.hh"
#include "draw_subdivision.hh"

namespace blender::draw {

static IndexMask calc_mesh_edge_visibility(const MeshRenderData &mr,
                                           const IndexMask &mask,
                                           IndexMaskMemory &memory)
{
  IndexMask visible = mask;
  if (!mr.mesh->runtime->subsurf_optimal_display_edges.is_empty()) {
    const BoundedBitSpan visible_bits = mr.mesh->runtime->subsurf_optimal_display_edges;
    visible = IndexMask::from_bits(visible, visible_bits, memory);
  }
  if (!mr.hide_edge.is_empty()) {
    visible = IndexMask::from_bools_inverse(visible, mr.hide_edge, memory);
  }
  if (mr.hide_unmapped_edges && mr.orig_index_edge != nullptr) {
    const int *orig_index = mr.orig_index_edge;
    static_assert(ORIGINDEX_NONE == -1);
    visible = array_utils::indices_non_negative(visible, Span(orig_index, mr.edges_num), memory);
  }
  return visible;
}

static void fill_loose_lines_ibo(const MeshRenderData &mr,
                                 const IndexMask &visible,
                                 MutableSpan<uint2> data)
{
  /* Vertices for loose edges are not shared in the GPU vertex buffers, so the indices are simply
   * an increasing contiguous range. Ideally this would be generated on the GPU itself, or just
   * unnecessary, but a large number of loose edges isn't expected to be a common performance
   * bottleneck either. */
  threading::memory_bandwidth_bound_task(data.size_in_bytes(), [&]() {
    const uint loose_start = mr.corners_num;
    if (visible.size() == mr.loose_edges.size()) {
      array_utils::fill_index_range(data.cast<uint>(), loose_start);
    }
    else {
      visible.foreach_index_optimized<int>(
          [&](const int i, const int pos) {
            data[pos] = loose_start + uint2(i * 2 + 0, i * 2 + 1);
          },
          exec_mode::grain_size(4096));
    }
  });
}

static IndexMask calc_visible_loose_edge_indices(const MeshRenderData &mr, IndexMaskMemory &memory)
{
  /* Since we're building a mask of the full loose edge data arrays (i.e. rather than a mask
   * of the mesh's edges) we need random access to the IndexMask indices. */
  Array<int, 64> loose_edges(mr.loose_edges.size());
  mr.loose_edges.to_indices(loose_edges.as_mutable_span());
  IndexMask visible(loose_edges.size());
  if (!mr.hide_edge.is_empty()) {
    const Span<bool> hide_edge = mr.hide_edge;
    visible = IndexMask::from_predicate(
        visible, memory, [&](const int i) { return !hide_edge[loose_edges[i]]; });
  }
  if (mr.hide_unmapped_edges && mr.orig_index_edge != nullptr) {
    const int *orig_index = mr.orig_index_edge;
    visible = IndexMask::from_predicate(visible, memory, [&](const int64_t i) {
      return orig_index[loose_edges[i]] != ORIGINDEX_NONE;
    });
  }
  return visible;
}

static float edge_cos_threshold_calc(const float threshold)
{
  /* Use `sqrt` since the cosine varies quadratically with small angles, making the slider
   * response more proportional to angle. */
  const float factor = math::sqrt(math::clamp(threshold, 0.0f, 1.0f));
  return 1.0f - (1.0f - factor) / 200.0f;
}

static IndexMask filter_mesh_edges_by_threshold(const MeshRenderData &mr,
                                                const IndexMask &mask,
                                                const float threshold,
                                                IndexMaskMemory &memory)
{
  if (mask.is_empty()) {
    return {};
  }

  const float cos_threshold = edge_cos_threshold_calc(threshold);
  const OffsetIndices faces = mr.faces;
  const Span<int> corner_edges = mr.corner_edges;
  const Span<float3> face_normals = mr.face_normals;

  const auto store = [](auto &dst, const auto value) {
    std::atomic_ref(dst).store(value, std::memory_order_relaxed);
  };
  const auto load = [](auto &src) { return std::atomic_ref(src).load(std::memory_order_relaxed); };

  Array<int> edge_first_face(mr.edges_num, NoInitialization());
  Array<int> edge_second_face(mr.edges_num, NoInitialization());
  Array<bool> edge_hidden(mr.edges_num, false);

  /* Choose an arbitrary face of each edge as its first face. */
  threading::parallel_for(faces.index_range(), 2048, [&](const IndexRange range) {
    for (const int face : range) {
      for (const int corner : faces[face]) {
        store(edge_first_face[corner_edges[corner]], face);
      }
    }
  });

  /* Every other face of the edge compares its normal with the first face, and also stores itself
   * as the edge's second face. When there are multiple other faces, only one of them is kept. */
  threading::parallel_for(faces.index_range(), 2048, [&](const IndexRange range) {
    for (const int face : range) {
      for (const int corner : faces[face]) {
        const int edge = corner_edges[corner];
        const int first_face = load(edge_first_face[edge]);
        if (first_face == face) {
          continue;
        }
        store(edge_second_face[edge], face);
        const float cosine = math::dot(face_normals[first_face], face_normals[face]);
        store(edge_hidden[edge], cosine > cos_threshold);
      }
    }
  });

  /* For a manifold edge, the only other face finds itself stored as the second face. If one of
   * the other faces finds a different face there, the edge has at least three faces. Such
   * non-manifold edges are always visible. */
  threading::parallel_for(faces.index_range(), 2048, [&](const IndexRange range) {
    for (const int face : range) {
      for (const int corner : faces[face]) {
        const int edge = corner_edges[corner];
        if (load(edge_first_face[edge]) == face) {
          continue;
        }
        if (load(edge_second_face[edge]) != face) {
          store(edge_hidden[edge], false);
        }
      }
    }
  });

  return IndexMask::from_bools_inverse(mask, edge_hidden, memory);
}

static void extract_lines_mesh(const MeshRenderData &mr,
                               gpu::IndexBufPtr *lines,
                               gpu::IndexBufPtr *lines_loose,
                               const std::optional<float> threshold,
                               bool &no_loose_wire)
{
  IndexMaskMemory memory;
  const IndexMask visible_loose_edges = calc_visible_loose_edge_indices(mr, memory);
  const int max_index = mr.corners_num + mr.loose_edges.size() * 2;

  no_loose_wire = visible_loose_edges.is_empty();

  if (lines_loose && !lines) {
    GPUIndexBufBuilder builder;
    GPU_indexbuf_init(&builder, GPU_PRIM_LINES, visible_loose_edges.size(), max_index);
    MutableSpan<uint2> data = GPU_indexbuf_get_data(&builder).cast<uint2>();
    fill_loose_lines_ibo(mr, visible_loose_edges, data);
    *lines_loose = gpu::IndexBufPtr(GPU_indexbuf_build_ex(&builder, 0, max_index, false));
    return;
  }

  const IndexMask non_loose_edges = mr.loose_edges.complement(IndexRange(mr.edges_num), memory);
  IndexMask visible_non_loose_edges = calc_mesh_edge_visibility(mr, non_loose_edges, memory);
  if (threshold.has_value()) {
    visible_non_loose_edges = filter_mesh_edges_by_threshold(
        mr, visible_non_loose_edges, *threshold, memory);
  }

  GPUIndexBufBuilder builder;
  GPU_indexbuf_init(&builder,
                    GPU_PRIM_LINES,
                    visible_non_loose_edges.size() + visible_loose_edges.size(),
                    max_index);
  MutableSpan<uint2> data = GPU_indexbuf_get_data(&builder).cast<uint2>();

  /* This code fills the index buffer in a non-deterministic way, allowing multiple threads to
   * write to the same edge index. This is okay because any of the possible face corner indices are
   * correct, since they all correspond to the same #Mesh vertex. */
  const OffsetIndices faces = mr.faces;
  const Span<int> corner_edges = mr.corner_edges;
  if (visible_non_loose_edges.size() == mr.edges_num) {
    /* All edges in the mesh are visible, so the edges in the GPU buffer have the same order as
     * the mesh's edges and no remapping is necessary. */
    threading::memory_bandwidth_bound_task(
        data.size_in_bytes() + corner_edges.size_in_bytes(), [&]() {
          threading::parallel_for(faces.index_range(), 2048, [&](const IndexRange range) {
            for (const int face_index : range) {
              const IndexRange face = faces[face_index];
              for (const int corner : face) {
                data[corner_edges[corner]] = edge_from_corners(face, corner);
              }
            }
          });
        });
  }
  else if (!visible_non_loose_edges.is_empty()) {
    const RankedBitSpan edge_to_ibo = RankedBitSpan::from_mask(
        visible_non_loose_edges, mr.edges_num, memory);
    threading::memory_bandwidth_bound_task(
        data.size_in_bytes() + corner_edges.size_in_bytes(), [&]() {
          threading::parallel_for(faces.index_range(), 2048, [&](const IndexRange range) {
            for (const int face_index : range) {
              const IndexRange face = faces[face_index];
              for (const int corner : face) {
                const int ibo_index = edge_to_ibo.index_of_try(corner_edges[corner]);
                if (ibo_index != -1) {
                  data[ibo_index] = edge_from_corners(face, corner);
                }
              }
            }
          });
        });
  }

  fill_loose_lines_ibo(mr, visible_loose_edges, data.take_back(visible_loose_edges.size()));

  *lines = gpu::IndexBufPtr(GPU_indexbuf_build_ex(&builder, 0, max_index, false));
  if (lines_loose) {
    *lines_loose = gpu::IndexBufPtr(GPU_indexbuf_create_subrange(
        lines->get(), visible_non_loose_edges.size() * 2, visible_loose_edges.size() * 2));
  }
}

static void extract_lines_bmesh(const MeshRenderData &mr,
                                gpu::IndexBufPtr *lines,
                                gpu::IndexBufPtr *lines_loose,
                                const std::optional<float> threshold,
                                bool &no_loose_wire)
{
  const BMesh &bm = *mr.bm;
  Array<int, 64> loose_edges(mr.loose_edges.size());
  mr.loose_edges.to_indices(loose_edges.as_mutable_span());

  IndexMaskMemory memory;
  const IndexMask visible_loose_edges = IndexMask::from_predicate(
      loose_edges.index_range(), memory, [&](const int i) {
        const BMEdge &edge = *BM_edge_at_index(&const_cast<BMesh &>(bm), loose_edges[i]);
        return !BM_elem_flag_test_bool(&edge, BM_ELEM_HIDDEN);
      });
  const int max_index = mr.corners_num + loose_edges.size() * 2;

  no_loose_wire = visible_loose_edges.is_empty();

  if (lines_loose && !lines) {
    GPUIndexBufBuilder builder;
    GPU_indexbuf_init(&builder, GPU_PRIM_LINES, visible_loose_edges.size(), max_index);
    MutableSpan<uint2> data = GPU_indexbuf_get_data(&builder).cast<uint2>();
    fill_loose_lines_ibo(mr, visible_loose_edges, data);
    *lines_loose = gpu::IndexBufPtr(GPU_indexbuf_build_ex(&builder, 0, max_index, false));
    return;
  }

  const IndexMask non_loose_edges = mr.loose_edges.complement(IndexRange(bm.totedge), memory);
  const IndexMask visible_non_loose_edges = [&]() {
    if (threshold.has_value()) {
      const float cos_threshold = edge_cos_threshold_calc(*threshold);
      return IndexMask::from_predicate(non_loose_edges, memory, [&](const int i) {
        const BMEdge &edge = *BM_edge_at_index(&const_cast<BMesh &>(bm), i);
        if (BM_elem_flag_test_bool(&edge, BM_ELEM_HIDDEN)) {
          return false;
        }
        if (BM_edge_is_manifold(&edge)) {
          const float3 no_a = float3(bm_face_no_get(mr, edge.l->f));
          const float3 no_b = float3(bm_face_no_get(mr, edge.l->radial_next->f));
          if (math::dot(no_a, no_b) > cos_threshold) {
            return false;
          }
        }
        return true;
      });
    }
    return IndexMask::from_predicate(non_loose_edges, memory, [&](const int i) {
      const BMEdge &edge = *BM_edge_at_index(&const_cast<BMesh &>(bm), i);
      return !BM_elem_flag_test_bool(&edge, BM_ELEM_HIDDEN);
    });
  }();

  GPUIndexBufBuilder builder;
  GPU_indexbuf_init(&builder,
                    GPU_PRIM_LINES,
                    visible_non_loose_edges.size() + visible_loose_edges.size(),
                    max_index);
  MutableSpan<uint2> data = GPU_indexbuf_get_data(&builder).cast<uint2>();

  /* Make use of BMesh's edge to loop topology knowledge to iterate over edges instead of
   * iterating over faces and defining edges implicitly as done in the #Mesh extraction. */
  visible_non_loose_edges.foreach_index(
      [&](const int i, const int pos) {
        const BMEdge &edge = *BM_edge_at_index(&const_cast<BMesh &>(bm), i);
        data[pos] = uint2(BM_elem_index_get(edge.l), BM_elem_index_get(edge.l->next));
      },
      exec_mode::grain_size(4096));

  fill_loose_lines_ibo(mr, visible_loose_edges, data.take_back(visible_loose_edges.size()));

  *lines = gpu::IndexBufPtr(GPU_indexbuf_build_ex(&builder, 0, max_index, false));
  if (lines_loose) {
    *lines_loose = gpu::IndexBufPtr(GPU_indexbuf_create_subrange(
        lines->get(), visible_non_loose_edges.size() * 2, visible_loose_edges.size() * 2));
  }
}

void extract_lines(const MeshRenderData &mr,
                   gpu::IndexBufPtr *lines,
                   gpu::IndexBufPtr *lines_loose,
                   bool &no_loose_wire)
{
  if (mr.extract_type == MeshExtractType::Mesh) {
    extract_lines_mesh(mr, lines, lines_loose, std::nullopt, no_loose_wire);
  }
  else {
    extract_lines_bmesh(mr, lines, lines_loose, std::nullopt, no_loose_wire);
  }
}

gpu::IndexBufPtr extract_lines_with_threshold(const MeshRenderData &mr,
                                              const float threshold,
                                              bool &no_loose_wire)
{
  gpu::IndexBufPtr lines;
  if (mr.extract_type == MeshExtractType::Mesh) {
    extract_lines_mesh(mr, &lines, nullptr, threshold, no_loose_wire);
  }
  else {
    extract_lines_bmesh(mr, &lines, nullptr, threshold, no_loose_wire);
  }
  return lines;
}

static void fill_loose_edge_hide_flags_subdiv_bmesh(const MeshRenderData &mr,
                                                    const Span<int> loose_edges,
                                                    const int edges_per_edge,
                                                    MutableSpan<uint> flags_data)
{
  BMesh *bm = mr.bm;
  for (const int i : loose_edges.index_range()) {
    const BMEdge *bm_edge = BM_edge_at_index(bm, loose_edges[i]);
    const bool value = BM_elem_flag_test_bool(bm_edge, BM_ELEM_HIDDEN);
    flags_data.slice(i * edges_per_edge, edges_per_edge).fill(value);
  }
}

/** Visibility from the original #BMesh edges, where edges without an original are hidden. */
static void fill_loose_edge_hide_flags_subdiv_mapped_bmesh(const MeshRenderData &mr,
                                                           const Span<int> loose_edges,
                                                           const int edges_per_edge,
                                                           MutableSpan<uint> flags_data)
{
  for (const int i : loose_edges.index_range()) {
    const BMEdge *bm_edge = bm_original_edge_get(mr, loose_edges[i]);
    const int value = (bm_edge) ? BM_elem_flag_test_bool(bm_edge, BM_ELEM_HIDDEN) : true;
    flags_data.slice(i * edges_per_edge, edges_per_edge).fill(value);
  }
}

/**
 * Visibility from the original mesh in edit mode without a #BMesh, where edges without an original
 * are hidden.
 */
static void fill_loose_edge_hide_flags_subdiv_mapped_mesh(const MeshRenderData &mr,
                                                          const Span<int> loose_edges,
                                                          const int edges_per_edge,
                                                          MutableSpan<uint> flags_data)
{
  const Span<bool> hide_edge = mr.orig_hide_edge;
  for (const int i : loose_edges.index_range()) {
    const int orig_edge = mr.orig_index_edge[loose_edges[i]];
    const bool value = orig_edge == ORIGINDEX_NONE ||
                       (!hide_edge.is_empty() && hide_edge[orig_edge]);
    flags_data.slice(i * edges_per_edge, edges_per_edge).fill(value);
  }
}

static void fill_loose_edge_hide_flags_subdiv_mesh(const MeshRenderData &mr,
                                                   const Span<int> loose_edges,
                                                   const int edges_per_edge,
                                                   MutableSpan<uint> flags_data)
{
  const Span<bool> hide_edge = mr.hide_edge;
  if (hide_edge.is_empty()) {
    flags_data.fill(0);
    return;
  }
  const int *orig_index_edge = (mr.hide_unmapped_edges) ? mr.orig_index_edge : nullptr;
  for (const int i : loose_edges.index_range()) {
    const bool value = (orig_index_edge && orig_index_edge[loose_edges[i]] == ORIGINDEX_NONE) ?
                           false :
                           hide_edge[loose_edges[i]];
    flags_data.slice(i * edges_per_edge, edges_per_edge).fill(value);
  }
}

static void extract_lines_loose_geom_subdiv(const DRWSubdivCache &subdiv_cache,
                                            const MeshRenderData &mr,
                                            const int edge_loose_offset,
                                            gpu::IndexBuf *ibo)
{
  Array<int, 64> loose_edges(mr.loose_edges.size());
  mr.loose_edges.to_indices(loose_edges.as_mutable_span());
  if (loose_edges.is_empty()) {
    return;
  }
  const int edges_per_edge = subdiv_edges_per_coarse_edge(subdiv_cache);
  const int loose_edges_num = subdiv_loose_edges_num(mr, subdiv_cache);

  /* Update flags for loose edges, points are already handled. */
  static const GPUVertFormat format = GPU_vertformat_from_attribute("data",
                                                                    gpu::VertAttrType::UINT_32);

  gpu::VertBuf *flags = GPU_vertbuf_calloc();
  GPU_vertbuf_init_with_format(*flags, format);

  GPU_vertbuf_data_alloc(*flags, loose_edges_num);

  MutableSpan<uint> flags_data = flags->data<uint>();

  if (mr.extract_type == MeshExtractType::BMesh) {
    fill_loose_edge_hide_flags_subdiv_bmesh(mr, loose_edges, edges_per_edge, flags_data);
  }
  else if (mr.bm && mr.hide_unmapped_edges && mr.orig_index_edge) {
    fill_loose_edge_hide_flags_subdiv_mapped_bmesh(mr, loose_edges, edges_per_edge, flags_data);
  }
  else if (mr.hide_unmapped_edges && mr.orig_index_edge) {
    fill_loose_edge_hide_flags_subdiv_mapped_mesh(mr, loose_edges, edges_per_edge, flags_data);
  }
  else {
    fill_loose_edge_hide_flags_subdiv_mesh(mr, loose_edges, edges_per_edge, flags_data);
  }

  draw_subdiv_build_lines_loose_buffer(
      subdiv_cache, ibo, flags, uint(edge_loose_offset), loose_edges_num);

  GPU_vertbuf_discard(flags);
}

void extract_lines_subdiv(const DRWSubdivCache &subdiv_cache,
                          const MeshRenderData &mr,
                          gpu::IndexBufPtr *lines,
                          gpu::IndexBufPtr *lines_loose,
                          bool &no_loose_wire)
{
  const int loose_ibo_size = subdiv_loose_edges_num(mr, subdiv_cache) * 2;
  no_loose_wire = loose_ibo_size == 0;

  if (lines_loose && !lines) {
    *lines_loose = gpu::IndexBufPtr(GPU_indexbuf_build_on_device(loose_ibo_size));
    extract_lines_loose_geom_subdiv(subdiv_cache, mr, 0, lines_loose->get());
    return;
  }

  const int non_loose_ibo_size = subdiv_cache.num_subdiv_loops * 2;

  *lines = gpu::IndexBufPtr(GPU_indexbuf_build_on_device(non_loose_ibo_size + loose_ibo_size));
  if (non_loose_ibo_size > 0) {
    draw_subdiv_build_lines_buffer(subdiv_cache, lines->get());
  }
  extract_lines_loose_geom_subdiv(subdiv_cache, mr, non_loose_ibo_size, lines->get());

  if (lines_loose) {
    /* Multiply by 2 because these are edges indices. */
    *lines_loose = gpu::IndexBufPtr(
        GPU_indexbuf_create_subrange(lines->get(), non_loose_ibo_size, loose_ibo_size));
  }
}

void extract_lines_with_threshold_subdiv(const DRWSubdivCache &subdiv_cache,
                                         const MeshRenderData &mr,
                                         gpu::VertBuf &pos,
                                         const Span<WireframeThreshold> thresholds,
                                         MutableSpan<gpu::IndexBufPtr> r_ibos,
                                         bool &no_loose_wire)
{
  const int loose_ibo_size = subdiv_loose_edges_num(mr, subdiv_cache) * 2;
  no_loose_wire = loose_ibo_size == 0;

  const int non_loose_ibo_size = subdiv_cache.num_subdiv_loops * 2;

  for (const int i : thresholds.index_range()) {
    const float cos_threshold = edge_cos_threshold_calc(thresholds[i]);
    r_ibos[i] = gpu::IndexBufPtr(
        GPU_indexbuf_build_on_device(non_loose_ibo_size + loose_ibo_size));
    if (non_loose_ibo_size > 0) {
      draw_subdiv_build_lines_threshold_buffer(subdiv_cache, &pos, cos_threshold, r_ibos[i].get());
    }
    extract_lines_loose_geom_subdiv(subdiv_cache, mr, non_loose_ibo_size, r_ibos[i].get());
  }
}

}  // namespace blender::draw
