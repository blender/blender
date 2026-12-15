/* SPDX-FileCopyrightText: 2021 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 *
 * \brief Extraction of Mesh data into VBO to feed to GPU.
 */

#pragma once

#include "BLI_array.hh"
#include "BLI_bit_span.hh"
#include "BLI_index_mask.hh"
#include "BLI_math_bits.hh"
#include "BLI_math_matrix_types.hh"
#include "BLI_math_vector_types.hh"
#include "BLI_task.hh"
#include "BLI_virtual_array.hh"

#include "DNA_scene_types.h"

#include "BKE_mesh.hh"
#include "BKE_object.hh"

#include "ED_uvedit.hh"

#include "bmesh.hh"

#include "GPU_vertex_buffer.hh"

#include "draw_cache_extract.hh"

struct DRWSubdivCache;

namespace blender {

struct BMVert;
struct BMEdge;
struct EditMesh;
struct BMFace;
struct BMLoop;

namespace draw {

/* ---------------------------------------------------------------------- */
/** \name Mesh Render Data
 * \{ */

enum class MeshExtractType {
  BMesh,
  Mesh,
};

struct MeshRenderData {
  MeshExtractType extract_type;

  int verts_num;
  int edges_num;
  int faces_num;
  int corners_num;

  int loose_edges_num;
  int loose_verts_num;
  int loose_indices_num;

  int corner_tris_num;
  int materials_num;

  bool use_hide;
  bool use_subsurf_fdots;
  bool hide_unmapped_edges;
  bool use_simplify_normals;
  /** The object is in edit mode, whether its data is in #bm or in the original #Mesh. */
  bool is_edit_mode;

  const ToolSettings *toolsettings;
  /** Edit Mesh */
  EditMesh *edit_mesh;
  BMesh *bm;
  bke::MeshWrapperCacheData *bmesh_wrapper_data;

  /* For deformed edit-mesh data. */
  /* Use for #ME_WRAPPER_TYPE_BMESH. */
  Span<float3> bm_vert_coords;
  Span<float3> bm_vert_normals;
  Span<float3> bm_face_normals;
  Array<float3> bm_loop_normals;
  int bm_free_normal_offset_vert = -1;
  int bm_free_normal_offset_face = -1;
  int bm_free_normal_offset_corner = -1;

  const int *orig_index_vert;
  const int *orig_index_edge;
  const int *orig_index_face;
  int edge_crease_ofs;
  int vert_crease_ofs;
  int bweight_ofs;
  int freestyle_edge_ofs;
  int freestyle_face_ofs;
  /** Mesh */
  const Mesh *mesh;
  /* Paint-mode selection flags from the *original* mesh: the evaluated mesh's copy is a CoW
   * snapshot that can be stale when the flag toggles without a modifier re-eval (see #167215).
   * The overlay's draw decision (overlay_paint.hh) already reads the original mesh's flag. */
  eMesh_EditFlag orig_editflag = eMesh_EditFlag(0);
  Span<float3> vert_positions;
  Span<int2> edges;
  OffsetIndices<int> faces;
  Span<int> corner_verts;
  Span<int> corner_edges;

  BMVert *eve_act;
  BMEdge *eed_act;
  BMFace *efa_act;
  BMFace *efa_act_uv;
  VArraySpan<int> material_indices;

  bke::MeshNormalDomain normals_domain;
  Span<float3> face_normals;
  Span<float3> corner_normals;

  VArraySpan<bool> hide_vert;
  VArraySpan<bool> hide_edge;
  VArraySpan<bool> hide_poly;
  VArraySpan<bool> select_vert;
  VArraySpan<bool> select_edge;
  VArraySpan<bool> select_poly;
  VArraySpan<bool> sharp_faces;

  IndexMask loose_verts;
  IndexMask loose_edges;

  const char *active_color_name;
  const char *default_color_name;

  /**
   * Edit mode without a #BMesh: the original mesh, and the parts of its state that are not
   * propagated to the evaluated mesh. Indexed by original element.
   */
  const Mesh *orig_mesh;
  VArraySpan<bool> orig_select_vert;
  VArraySpan<bool> orig_select_edge;
  VArraySpan<bool> orig_select_poly;
  VArraySpan<bool> orig_hide_edge;
  VArraySpan<bool> orig_hide_poly;
  int orig_act_vert = -1;
  int orig_act_edge = -1;
  int orig_act_face = -1;
};

inline const Mesh &editmesh_final_or_this(const Object &object, const Mesh &mesh)
{
  if (mesh.runtime->edit_mesh != nullptr) {
    if (const Mesh *editmesh_eval_final = BKE_object_get_editmesh_eval_final(&object)) {
      return *editmesh_eval_final;
    }
  }

  return mesh;
}

/**
 * Index of the original element an evaluated one came from, or -1 without an original.
 * Without an original index layer there is no mapping: modifiers like Ocean and Remesh create
 * new topology without original indices, but keep the edit mesh pointer.
 */
inline int orig_index_get(const int *orig_index, const int index)
{
  return orig_index ? orig_index[index] : ORIGINDEX_NONE;
}

BLI_INLINE BMFace *bm_original_face_get(const MeshRenderData &mr, int idx)
{
  const int orig = orig_index_get(mr.orig_index_face, idx);
  return orig == ORIGINDEX_NONE ? nullptr : BM_face_at_index(mr.bm, orig);
}

BLI_INLINE BMEdge *bm_original_edge_get(const MeshRenderData &mr, int idx)
{
  const int orig = orig_index_get(mr.orig_index_edge, idx);
  return orig == ORIGINDEX_NONE ? nullptr : BM_edge_at_index(mr.bm, orig);
}

BLI_INLINE BMVert *bm_original_vert_get(const MeshRenderData &mr, int idx)
{
  const int orig = orig_index_get(mr.orig_index_vert, idx);
  return orig == ORIGINDEX_NONE ? nullptr : BM_vert_at_index(mr.bm, orig);
}

BLI_INLINE const float *bm_vert_co_get(const MeshRenderData &mr, const BMVert *eve)
{
  if (!mr.bm_vert_coords.is_empty()) {
    return mr.bm_vert_coords[BM_elem_index_get(eve)];
  }
  return eve->co;
}

BLI_INLINE const float *bm_vert_no_get(const MeshRenderData &mr, const BMVert *eve)
{
  if (mr.bm_free_normal_offset_vert != -1) {
    return BM_ELEM_CD_GET_FLOAT_P(eve, mr.bm_free_normal_offset_vert);
  }
  if (!mr.bm_vert_normals.is_empty()) {
    return mr.bm_vert_normals[BM_elem_index_get(eve)];
  }
  return eve->no;
}

BLI_INLINE const float *bm_face_no_get(const MeshRenderData &mr, const BMFace *efa)
{
  if (mr.bm_free_normal_offset_face != -1) {
    return BM_ELEM_CD_GET_FLOAT_P(efa, mr.bm_free_normal_offset_face);
  }
  if (!mr.bm_face_normals.is_empty()) {
    return mr.bm_face_normals[BM_elem_index_get(efa)];
  }
  return efa->no;
}

/** \} */

/* `draw_cache_extract_mesh_render_data.cc` */

/**
 * \param is_editmode: When true, use the modifiers from the edit-data,
 * otherwise don't use modifiers as they are not from this object.
 */
MeshRenderData mesh_render_data_create(Object &object,
                                       Mesh &mesh,
                                       bool is_editmode,
                                       bool is_paint_mode,
                                       bool do_final,
                                       bool do_uvedit,
                                       bool use_hide,
                                       const ToolSettings *ts);
/** Render data for the CPU subdivided mesh, to compute data GPU subdivision does not support. */
MeshRenderData mesh_render_data_create_subdiv_cpu(const MeshRenderData &mr,
                                                  const Mesh &subdiv_mesh);
void mesh_render_data_update_corner_normals(MeshRenderData &mr);
void mesh_render_data_update_face_normals(MeshRenderData &mr);
void mesh_render_data_update_loose_geom(MeshRenderData &mr, MeshBufferCache &cache);
const SortedFaceData &mesh_render_data_faces_sorted_ensure(const MeshRenderData &mr,
                                                           MeshBufferCache &cache);

/* draw_cache_extract_mesh_extractors.c */

struct EditLoopData {
  uchar v_flag;
  uchar e_flag;
  /* This is used for both vertex and edge creases. The edge crease value is stored in the bottom 4
   * bits, while the vertex crease is stored in the upper 4 bits. */
  uchar crease;
  uchar bweight;
};

inline EditLoopData operator|(const EditLoopData a, const EditLoopData b)
{
  return {uchar(a.v_flag | b.v_flag),
          uchar(a.e_flag | b.e_flag),
          uchar(a.crease | b.crease),
          uchar(a.bweight | b.bweight)};
}

/** Face flags (active, selected) of an original face, for edit mode without a #BMesh. */
void mesh_render_data_face_flag_mesh(const MeshRenderData &mr, int face, EditLoopData &eattr);

/**
 * The UV editor flags of the original mesh for edit mode without a #BMesh, the counterparts of the
 * UV parts of #mesh_render_data_face_flag and the loop flag functions. Face and corner indices are
 * into the original mesh.
 */
void mesh_render_data_face_flag_uv_mesh(const MeshRenderData &mr,
                                        const ed::uv::MeshUVSelectState &uv_state,
                                        int face,
                                        EditLoopData &eattr);
void mesh_render_data_loop_flag_mesh(const MeshRenderData &mr,
                                     const ed::uv::MeshUVSelectState &uv_state,
                                     Span<bool> uv_pin,
                                     int corner,
                                     EditLoopData &eattr);
void mesh_render_data_loop_edge_flag_mesh(const MeshRenderData &mr,
                                          const ed::uv::MeshUVSelectState &uv_state,
                                          int corner,
                                          EditLoopData &eattr);

void mesh_render_data_face_flag(const MeshRenderData &mr,
                                const BMFace *efa,
                                const BMUVOffsets &offsets,
                                EditLoopData &eattr);
void mesh_render_data_loop_flag(const MeshRenderData &mr,
                                const BMLoop *l,
                                const BMUVOffsets &offsets,
                                EditLoopData &eattr);
void mesh_render_data_loop_edge_flag(const MeshRenderData &mr,
                                     const BMLoop *l,
                                     const BMUVOffsets &offsets,
                                     EditLoopData &eattr);

/* In the GPU vertex buffers, the value for each vertex is duplicated to each of its vertex
 * corners. So the edges on the GPU connect face corners rather than vertices. */
inline uint2 edge_from_corners(const IndexRange face, const int corner)
{
  const int corner_next = bke::mesh::face_corner_next(face, corner);
  return uint2(corner, corner_next);
}

template<typename T>
void extract_mesh_loose_edge_data(const Span<T> vert_data,
                                  const Span<int2> edges,
                                  const IndexMask &loose_edges,
                                  MutableSpan<T> gpu_data)
{
  loose_edges.foreach_index_optimized<int>(
      [&](const int i, const int pos) {
        const int2 edge = edges[i];
        gpu_data[pos * 2 + 0] = vert_data[edge[0]];
        gpu_data[pos * 2 + 1] = vert_data[edge[1]];
      },
      exec_mode::grain_size(4096));
}

/* ---------------------------------------------------------------------- */
/** \name Copy to Face Corners on the GPU
 *
 * Vertex, edge, and face data is copied to face corners on the GPU to reduce the size of data
 * uploads. For example, on a typical quad mesh there are four times as many corners as faces and
 * vertices. Topology data used for the copy (see #MeshBufferCache::corner_verts, etc.) is only
 * uploaded once and is shared by all buffers.
 *
 * In each function, \a src has a value for every element of the source domain, and \a dst is a
 * device-only buffer with the same format and a value for every face corner, optionally followed
 * by values for loose geometry. These GPU tasks can only be submitted from the thread with the GPU
 * context.
 * \{ */

void gather_vert_to_corner_gpu(const MeshRenderData &mr,
                               MeshBufferCache &cache,
                               gpu::VertBuf &src,
                               gpu::VertBuf &dst);
void gather_edge_to_corner_gpu(const MeshRenderData &mr,
                               MeshBufferCache &cache,
                               gpu::VertBuf &src,
                               gpu::VertBuf &dst);
void scatter_face_to_corner_gpu(const MeshRenderData &mr,
                                MeshBufferCache &cache,
                                gpu::VertBuf &src,
                                gpu::VertBuf &dst);

/** Upload values for loose geometry after the face corner values in \a dst. */
template<typename T>
void loose_data_upload(const MeshRenderData &mr, const Span<T> loose_data, gpu::VertBuf &dst)
{
  if (loose_data.is_empty()) {
    return;
  }
  BLI_assert(GPU_vertbuf_get_format(&dst)->stride == sizeof(T));
  GPU_vertbuf_use(&dst);
  GPU_vertbuf_update_sub(
      &dst, mr.corners_num * sizeof(T), loose_data.size_in_bytes(), loose_data.data());
}

/** \} */

/* ---------------------------------------------------------------------- */
/** \name GPU side attribute compression
 * \{ */

void mesh_compress_normals(gpu::VertBuf &src, gpu::VertBuf &dst);

/** \} */

const GPUVertFormat &get_fdots_nor_format(bool use_hq);

gpu::VertBufPtr extract_positions(const MeshRenderData &mr, MeshBufferCache &cache);
gpu::VertBufPtr extract_positions_subdiv(const DRWSubdivCache &subdiv_cache,
                                         const MeshRenderData &mr,
                                         gpu::VertBufPtr *orco_vbo);

gpu::VertBufPtr extract_face_dots_position(const MeshRenderData &mr);
void extract_face_dots_subdiv(const DRWSubdivCache &subdiv_cache,
                              gpu::VertBufPtr &fdots_pos,
                              gpu::VertBufPtr *fdots_nor,
                              gpu::IndexBufPtr &fdots,
                              bool use_hq);

void update_loose_normals(const MeshRenderData &mr,
                          const DRWSubdivCache &subdiv_cache,
                          gpu::VertBuf &lnor);
gpu::VertBufPtr extract_normals(const MeshRenderData &mr, MeshBufferCache &cache, bool use_hq);
gpu::VertBufPtr extract_normals_subdiv(const MeshRenderData &mr,
                                       const DRWSubdivCache &subdiv_cache,
                                       gpu::VertBuf &pos,
                                       bool use_hq);
gpu::VertBufPtr extract_vert_normals(const MeshRenderData &mr, MeshBufferCache &cache);
gpu::VertBufPtr extract_vert_normals_subdiv(const MeshRenderData &mr,
                                            const DRWSubdivCache &subdiv_cache,
                                            gpu::VertBuf &pos);
gpu::VertBufPtr extract_face_dot_normals(const MeshRenderData &mr, bool use_hq);

gpu::IndexBufPtr extract_tris(const MeshRenderData &mr, const SortedFaceData &face_sorted);
void create_material_subranges(const SortedFaceData &face_sorted,
                               gpu::IndexBuf &tris_ibo,
                               MutableSpan<gpu::IndexBufPtr> ibos);
gpu::IndexBufPtr extract_tris_subdiv(const DRWSubdivCache &subdiv_cache, MeshBatchCache &cache);

void extract_lines(const MeshRenderData &mr,
                   gpu::IndexBufPtr *lines,
                   gpu::IndexBufPtr *lines_loose,
                   bool &no_loose_wire);
gpu::IndexBufPtr extract_lines_with_threshold(const MeshRenderData &mr,
                                              float threshold,
                                              bool &no_loose_wire);
void extract_lines_subdiv(const DRWSubdivCache &subdiv_cache,
                          const MeshRenderData &mr,
                          gpu::IndexBufPtr *lines,
                          gpu::IndexBufPtr *lines_loose,
                          bool &no_loose_wire);
void extract_lines_with_threshold_subdiv(const DRWSubdivCache &subdiv_cache,
                                         const MeshRenderData &mr,
                                         gpu::VertBuf &pos,
                                         Span<WireframeThreshold> thresholds,
                                         MutableSpan<gpu::IndexBufPtr> r_ibos,
                                         bool &no_loose_wire);

gpu::IndexBufPtr extract_points(const MeshRenderData &mr);
gpu::IndexBufPtr extract_points_subdiv(const MeshRenderData &mr,
                                       const DRWSubdivCache &subdiv_cache);

gpu::VertBufPtr extract_edit_data(const MeshRenderData &mr);
gpu::VertBufPtr extract_edit_data_subdiv(const MeshRenderData &mr,
                                         const DRWSubdivCache &subdiv_cache);

gpu::VertBufPtr extract_tangents(const MeshRenderData &mr,
                                 const MeshBatchCache &cache,
                                 bool use_hq);
gpu::VertBufPtr extract_tangents_subdiv(const MeshRenderData &mr,
                                        const DRWSubdivCache &subdiv_cache,
                                        const MeshBatchCache &cache);

gpu::VertBufPtr extract_vert_index(const MeshRenderData &mr);
gpu::VertBufPtr extract_edge_index(const MeshRenderData &mr);
gpu::VertBufPtr extract_face_index(const MeshRenderData &mr);
gpu::VertBufPtr extract_face_dot_index(const MeshRenderData &mr);

gpu::VertBufPtr extract_vert_index_subdiv(const DRWSubdivCache &subdiv_cache,
                                          const MeshRenderData &mr);
gpu::VertBufPtr extract_edge_index_subdiv(const DRWSubdivCache &subdiv_cache,
                                          const MeshRenderData &mr);
gpu::VertBufPtr extract_face_index_subdiv(const DRWSubdivCache &subdiv_cache,
                                          const MeshRenderData &mr);

gpu::VertBufPtr extract_weights(const MeshRenderData &mr,
                                const MeshBatchCache &batch_cache,
                                MeshBufferCache &cache);
gpu::VertBufPtr extract_weights_subdiv(const MeshRenderData &mr,
                                       const DRWSubdivCache &subdiv_cache,
                                       const MeshBatchCache &batch_cache,
                                       MeshBufferCache &cache);

gpu::IndexBufPtr extract_face_dots(const MeshRenderData &mr);

gpu::VertBufPtr extract_face_dots_uv(const MeshRenderData &mr);
gpu::VertBufPtr extract_face_dots_edituv_data(const MeshRenderData &mr);

gpu::IndexBufPtr extract_lines_paint_mask(const MeshRenderData &mr);
gpu::IndexBufPtr extract_lines_paint_mask_subdiv(const MeshRenderData &mr,
                                                 const DRWSubdivCache &subdiv_cache);

gpu::IndexBufPtr extract_lines_adjacency(const MeshRenderData &mr, bool &r_is_manifold);
gpu::IndexBufPtr extract_lines_adjacency_subdiv(const DRWSubdivCache &subdiv_cache,
                                                bool &r_is_manifold);

gpu::VertBufPtr extract_uv_maps(const MeshRenderData &mr, const MeshBatchCache &cache);
gpu::VertBufPtr extract_uv_maps_subdiv(const DRWSubdivCache &subdiv_cache,
                                       const MeshBatchCache &cache);
gpu::VertBufPtr extract_edituv_stretch_area(const MeshRenderData &mr,
                                            float &tot_area,
                                            float &tot_uv_area);
gpu::VertBufPtr extract_edituv_stretch_area_subdiv(const MeshRenderData &mr,
                                                   const DRWSubdivCache &subdiv_cache,
                                                   float &tot_area,
                                                   float &tot_uv_area);
gpu::VertBufPtr extract_edituv_stretch_angle(const MeshRenderData &mr);
gpu::VertBufPtr extract_edituv_stretch_angle_subdiv(const MeshRenderData &mr,
                                                    const DRWSubdivCache &subdiv_cache,
                                                    const MeshBatchCache &cache);
gpu::VertBufPtr extract_edituv_data(const MeshRenderData &mr);
gpu::VertBufPtr extract_edituv_data_subdiv(const MeshRenderData &mr,
                                           const DRWSubdivCache &subdiv_cache);
gpu::IndexBufPtr extract_edituv_tris(const MeshRenderData &mr, bool edit_uvs);
gpu::IndexBufPtr extract_edituv_tris_subdiv(const MeshRenderData &mr,
                                            const DRWSubdivCache &subdiv_cache);

enum class UvExtractionMode : int8_t {
  Edit,
  Selection,
  All,
};

gpu::IndexBufPtr extract_edituv_lines(const MeshRenderData &mr, UvExtractionMode mode);
gpu::IndexBufPtr extract_edituv_lines_subdiv(const MeshRenderData &mr,
                                             const DRWSubdivCache &subdiv_cache,
                                             UvExtractionMode mode);
gpu::IndexBufPtr extract_edituv_points(const MeshRenderData &mr);
gpu::IndexBufPtr extract_edituv_points_subdiv(const MeshRenderData &mr,
                                              const DRWSubdivCache &subdiv_cache);
gpu::IndexBufPtr extract_edituv_face_dots(const MeshRenderData &mr);

gpu::VertBufPtr extract_mesh_analysis(const MeshRenderData &mr, const float4x4 &object_to_world);
gpu::VertBufPtr extract_mesh_analysis_subdiv(const MeshRenderData &mr,
                                             const DRWSubdivCache &subdiv_cache,
                                             const float4x4 &object_to_world);

gpu::VertBufPtr extract_skin_roots(const MeshRenderData &mr);

gpu::VertBufPtr extract_sculpt_data(const MeshRenderData &mr);
gpu::VertBufPtr extract_sculpt_data_subdiv(const MeshRenderData &mr,
                                           const DRWSubdivCache &subdiv_cache);

gpu::VertBufPtr extract_orco(const MeshRenderData &mr, MeshBufferCache &cache);

gpu::VertBufPtr extract_attribute(const MeshRenderData &mr,
                                  MeshBufferCache &cache,
                                  StringRef name);
gpu::VertBufPtr extract_attribute_subdiv(const MeshRenderData &mr,
                                         MeshBufferCache &cache,
                                         const DRWSubdivCache &subdiv_cache,
                                         StringRef name);
gpu::VertBufPtr extract_attr_viewer(const MeshRenderData &mr, MeshBufferCache &cache);
gpu::VertBufPtr extract_viewer_color(const MeshRenderData &mr, MeshBufferCache &cache);

gpu::VertBufPtr extract_paint_overlay_flags(const MeshRenderData &mr);
gpu::VertBufPtr extract_paint_overlay_flags_subdiv(const MeshRenderData &mr,
                                                   const DRWSubdivCache &subdiv_cache);

}  // namespace draw
}  // namespace blender
