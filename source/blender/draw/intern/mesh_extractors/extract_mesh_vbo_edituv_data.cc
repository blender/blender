/* SPDX-FileCopyrightText: 2021 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 */

#include "BKE_attribute.h"
#include "BKE_attribute.hh"
#include "BKE_mesh.hh"

#include "extract_mesh.hh"

#include "draw_cache_impl.hh"

#include "draw_subdivision.hh"

namespace blender::draw {

/* ---------------------------------------------------------------------- */
/** \name Extract Edit UV Data / Flags
 * \{ */

static const GPUVertFormat &edituv_data_format()
{
  static const GPUVertFormat format = []() {
    GPUVertFormat format{};
    /* WARNING: Adjust #EditLoopData struct accordingly. */
    GPU_vertformat_attr_add(&format, "data", gpu::VertAttrType::UINT_8_8_8_8);
    GPU_vertformat_alias_add(&format, "flag");
    return format;
  }();
  return format;
}

static void extract_edituv_data_bmesh(const MeshRenderData &mr, MutableSpan<EditLoopData> vbo_data)
{
  const BMesh &bm = *mr.bm;
  const BMUVOffsets offsets = BM_uv_map_offsets_get(&bm);
  threading::parallel_for(IndexRange(bm.totface), 2048, [&](const IndexRange range) {
    for (const int face_index : range) {
      const BMFace &face = *BM_face_at_index(&const_cast<BMesh &>(bm), face_index);
      EditLoopData face_value = {};
      mesh_render_data_face_flag(mr, &face, offsets, face_value);
      const BMLoop *loop = BM_FACE_FIRST_LOOP(&face);
      for ([[maybe_unused]] const int i : IndexRange(face.len)) {
        EditLoopData value = face_value;
        mesh_render_data_loop_flag(mr, loop, offsets, value);
        mesh_render_data_loop_edge_flag(mr, loop, offsets, value);
        vbo_data[BM_elem_index_get(loop)] = value;
        loop = loop->next;
      }
    }
  });
}

/** The pin state of the active UV map's corners, or nothing when there is no UV map. */
static VArraySpan<bool> uv_pin_lookup(const Mesh &mesh)
{
  const StringRef uv_map_name = mesh.active_uv_map_name();
  if (uv_map_name.is_empty()) {
    return {};
  }
  char buffer[MAX_CUSTOMDATA_LAYER_NAME];
  return *mesh.attributes().lookup<bool>(BKE_uv_map_pin_name_get(uv_map_name, buffer),
                                         bke::AttrDomain::Corner);
}

/**
 * The corner of the original face whose edge is the given original edge, or -1.
 * Mesh equivalent of #BM_face_edge_share_loop.
 */
static int orig_face_edge_corner(const OffsetIndices<int> faces,
                                 const Span<int> corner_edges,
                                 const int face,
                                 const int edge)
{
  for (const int corner : faces[face]) {
    if (corner_edges[corner] == edge) {
      return corner;
    }
  }
  return -1;
}

static void extract_edituv_data_mapped_bmesh(const MeshRenderData &mr,
                                             MutableSpan<EditLoopData> vbo_data)
{
  const BMesh &bm = *mr.bm;
  const BMUVOffsets offsets = BM_uv_map_offsets_get(&bm);
  const OffsetIndices faces = mr.faces;
  const Span<int> corner_verts = mr.corner_verts;
  const Span<int> corner_edges = mr.corner_edges;
  threading::parallel_for(faces.index_range(), 2048, [&](const IndexRange range) {
    for (const int face_index : range) {
      const IndexRange face = faces[face_index];
      BMFace *face_orig = bm_original_face_get(mr, face_index);
      if (!face_orig) {
        vbo_data.slice(face).fill({});
        continue;
      }
      EditLoopData face_value = {};
      mesh_render_data_face_flag(mr, face_orig, offsets, face_value);
      for (const int corner : face) {
        EditLoopData value = face_value;
        BMVert *vert = bm_original_vert_get(mr, corner_verts[corner]);
        BMEdge *edge = bm_original_edge_get(mr, corner_edges[corner]);
        if (edge && vert) {
          /* Loop on an edge endpoint. */
          BMLoop *l = BM_face_edge_share_loop(face_orig, edge);
          mesh_render_data_loop_flag(mr, l, offsets, value);
          mesh_render_data_loop_edge_flag(mr, l, offsets, value);
        }
        else {
          if (edge == nullptr) {
            /* Find if the loop's vert is not part of an edit edge.
             * For this, we check if the previous loop was on an edge. */
            const int corner_prev = bke::mesh::face_corner_prev(face, corner);
            edge = bm_original_edge_get(mr, corner_edges[corner_prev]);
          }
          if (edge) {
            /* Mapped points on an edge between two edit verts. */
            BMLoop *l = BM_face_edge_share_loop(face_orig, edge);
            mesh_render_data_loop_edge_flag(mr, l, offsets, value);
          }
        }
        vbo_data[corner] = value;
      }
    }
  });
}

static void extract_edituv_data_mapped_mesh(const MeshRenderData &mr,
                                            MutableSpan<EditLoopData> vbo_data)
{
  const ed::uv::MeshUVSelectState uv_state = ed::uv::MeshUVSelectState::from_mesh(*mr.orig_mesh);
  const VArraySpan<bool> uv_pin = uv_pin_lookup(*mr.orig_mesh);
  const OffsetIndices orig_faces = mr.orig_mesh->faces();
  const Span<int> orig_corner_edges = mr.orig_mesh->corner_edges();
  const OffsetIndices faces = mr.faces;
  const Span<int> corner_verts = mr.corner_verts;
  const Span<int> corner_edges = mr.corner_edges;
  /* Without any original index layers the topology is unchanged, so corners map directly. */
  const bool is_identity = !mr.orig_index_vert && !mr.orig_index_edge && !mr.orig_index_face;
  threading::parallel_for(faces.index_range(), 2048, [&](const IndexRange range) {
    for (const int face_index : range) {
      const IndexRange face = faces[face_index];
      const int orig_face = orig_index_get(mr.orig_index_face, face_index);
      if (orig_face == ORIGINDEX_NONE) {
        vbo_data.slice(face).fill({});
        continue;
      }
      EditLoopData face_value = {};
      mesh_render_data_face_flag_mesh(mr, orig_face, face_value);
      mesh_render_data_face_flag_uv_mesh(mr, uv_state, orig_face, face_value);

      for (const int corner : face) {
        EditLoopData &value = vbo_data[corner];
        value = face_value;
        if (is_identity) {
          mesh_render_data_loop_flag_mesh(mr, uv_state, uv_pin, corner, value);
          mesh_render_data_loop_edge_flag_mesh(mr, uv_state, corner, value);
          continue;
        }
        const int vert = orig_index_get(mr.orig_index_vert, corner_verts[corner]);
        int edge = orig_index_get(mr.orig_index_edge, corner_edges[corner]);
        if (edge != ORIGINDEX_NONE && vert != ORIGINDEX_NONE) {
          /* Loop on an edge endpoint. */
          const int orig_corner = orig_face_edge_corner(
              orig_faces, orig_corner_edges, orig_face, edge);
          if (orig_corner != -1) {
            mesh_render_data_loop_flag_mesh(mr, uv_state, uv_pin, orig_corner, value);
            mesh_render_data_loop_edge_flag_mesh(mr, uv_state, orig_corner, value);
          }
        }
        else {
          if (edge == ORIGINDEX_NONE) {
            /* Find if the loop's vert is not part of an edit edge.
             * For this, we check if the previous loop was on an edge. */
            const int corner_prev = bke::mesh::face_corner_prev(face, corner);
            edge = orig_index_get(mr.orig_index_edge, corner_edges[corner_prev]);
          }
          if (edge != ORIGINDEX_NONE) {
            /* Mapped points on an edge between two edit verts. */
            const int orig_corner = orig_face_edge_corner(
                orig_faces, orig_corner_edges, orig_face, edge);
            if (orig_corner != -1) {
              mesh_render_data_loop_edge_flag_mesh(mr, uv_state, orig_corner, value);
            }
          }
        }
      }
    }
  });
}

gpu::VertBufPtr extract_edituv_data(const MeshRenderData &mr)
{
  gpu::VertBufPtr vbo = gpu::VertBufPtr(GPU_vertbuf_create_with_format(edituv_data_format()));
  GPU_vertbuf_data_alloc(*vbo, mr.corners_num);
  MutableSpan vbo_data = vbo->data<EditLoopData>();

  if (mr.extract_type == MeshExtractType::BMesh) {
    extract_edituv_data_bmesh(mr, vbo_data);
  }
  else if (mr.bm) {
    extract_edituv_data_mapped_bmesh(mr, vbo_data);
  }
  else {
    extract_edituv_data_mapped_mesh(mr, vbo_data);
  }
  return vbo;
}

static void extract_edituv_data_iter_subdiv_bmesh(const MeshRenderData &mr,
                                                  const BMUVOffsets &offsets,
                                                  const Span<int> subdiv_loop_vert_index,
                                                  const Span<int> subdiv_loop_edge_index,
                                                  const int subdiv_quad_index,
                                                  const BMFace *coarse_quad,
                                                  MutableSpan<EditLoopData> vbo_data)
{

  uint start_loop_idx = subdiv_quad_index * 4;
  uint end_loop_idx = (subdiv_quad_index + 1) * 4;
  EditLoopData edit_loop_data_face = {};
  mesh_render_data_face_flag(mr, coarse_quad, offsets, edit_loop_data_face);
  for (uint i = start_loop_idx; i < end_loop_idx; i++) {
    const int vert_origindex = subdiv_loop_vert_index[i];
    int edge_origindex = subdiv_loop_edge_index[i];

    EditLoopData *edit_loop_data = &vbo_data[i];
    *edit_loop_data = edit_loop_data_face;

    if (vert_origindex != -1 && edge_origindex != -1) {
      BMEdge *eed = BM_edge_at_index(mr.bm, edge_origindex);
      /* Loop on an edge endpoint. */
      BMLoop *l = BM_face_edge_share_loop(const_cast<BMFace *>(coarse_quad), eed);
      mesh_render_data_loop_flag(mr, l, offsets, *edit_loop_data);
      mesh_render_data_loop_edge_flag(mr, l, offsets, *edit_loop_data);
    }
    else {
      if (edge_origindex == -1) {
        /* Find if the loop's vert is not part of an edit edge.
         * For this, we check if the previous loop was on an edge. */
        const uint loop_index_last = (i == start_loop_idx) ? end_loop_idx - 1 : i - 1;
        edge_origindex = subdiv_loop_edge_index[loop_index_last];
      }
      if (edge_origindex != -1) {
        /* Mapped points on an edge between two edit verts. */
        BMEdge *eed = BM_edge_at_index(mr.bm, edge_origindex);
        BMLoop *l = BM_face_edge_share_loop(const_cast<BMFace *>(coarse_quad), eed);
        mesh_render_data_loop_edge_flag(mr, l, offsets, *edit_loop_data);
      }
    }
  }
}

static void extract_edituv_subdiv_data_bmesh(const MeshRenderData &mr,
                                             const DRWSubdivCache &subdiv_cache,
                                             MutableSpan<EditLoopData> vbo_data)
{
  const int corners_num = subdiv_cache.num_subdiv_loops;
  const Span<int> subdiv_loop_face_index(subdiv_cache.subdiv_loop_face_index, corners_num);
  const Span<int> subdiv_loop_vert_index = subdiv_cache.verts_orig_index->data<int>();
  /* NOTE: #subdiv_loop_edge_index already has the origindex layer baked in. */
  const Span<int> subdiv_loop_edge_index = subdiv_cache.edges_orig_index->data<int>();

  const BMUVOffsets offsets = BM_uv_map_offsets_get(mr.bm);
  threading::parallel_for(IndexRange(subdiv_cache.num_subdiv_quads), 2048, [&](IndexRange range) {
    for (const int subdiv_quad : range) {
      const int coarse_face = subdiv_loop_face_index[subdiv_quad * 4];
      extract_edituv_data_iter_subdiv_bmesh(mr,
                                            offsets,
                                            subdiv_loop_vert_index,
                                            subdiv_loop_edge_index,
                                            subdiv_quad,
                                            BM_face_at_index(mr.bm, coarse_face),
                                            vbo_data);
    }
  });
}

static void extract_edituv_subdiv_data_mapped_bmesh(const MeshRenderData &mr,
                                                    const DRWSubdivCache &subdiv_cache,
                                                    MutableSpan<EditLoopData> vbo_data)
{
  const int corners_num = subdiv_cache.num_subdiv_loops;
  const Span<int> subdiv_loop_face_index(subdiv_cache.subdiv_loop_face_index, corners_num);
  const Span<int> subdiv_loop_vert_index = subdiv_cache.verts_orig_index->data<int>();
  /* NOTE: #subdiv_loop_edge_index already has the origindex layer baked in. */
  const Span<int> subdiv_loop_edge_index = subdiv_cache.edges_orig_index->data<int>();

  const BMUVOffsets offsets = BM_uv_map_offsets_get(mr.bm);
  threading::parallel_for(IndexRange(subdiv_cache.num_subdiv_quads), 2048, [&](IndexRange range) {
    for (const int subdiv_quad : range) {
      const int coarse_face = subdiv_loop_face_index[subdiv_quad * 4];
      const BMFace *face = bm_original_face_get(mr, coarse_face);
      if (face == nullptr) {
        vbo_data.slice(subdiv_quad * 4, 4).fill({});
        continue;
      }
      extract_edituv_data_iter_subdiv_bmesh(mr,
                                            offsets,
                                            subdiv_loop_vert_index,
                                            subdiv_loop_edge_index,
                                            subdiv_quad,
                                            face,
                                            vbo_data);
    }
  });
}

static void extract_edituv_subdiv_data_mapped_mesh(const MeshRenderData &mr,
                                                   const DRWSubdivCache &subdiv_cache,
                                                   MutableSpan<EditLoopData> vbo_data)
{
  const int corners_num = subdiv_cache.num_subdiv_loops;
  const Span<int> subdiv_loop_face_index(subdiv_cache.subdiv_loop_face_index, corners_num);
  const Span<int> subdiv_loop_vert_index = subdiv_cache.verts_orig_index->data<int>();
  /* NOTE: #subdiv_loop_edge_index already has the origindex layer baked in. */
  const Span<int> subdiv_loop_edge_index = subdiv_cache.edges_orig_index->data<int>();

  const ed::uv::MeshUVSelectState uv_state = ed::uv::MeshUVSelectState::from_mesh(*mr.orig_mesh);
  const VArraySpan<bool> uv_pin = uv_pin_lookup(*mr.orig_mesh);
  const OffsetIndices orig_faces = mr.orig_mesh->faces();
  const Span<int> orig_corner_edges = mr.orig_mesh->corner_edges();
  threading::parallel_for(
      IndexRange(subdiv_cache.num_subdiv_quads), 2048, [&](const IndexRange range) {
        for (const int subdiv_quad : range) {
          const IndexRange subdiv_face(subdiv_quad * 4, 4);
          const int orig_face = orig_index_get(mr.orig_index_face,
                                               subdiv_loop_face_index[subdiv_face.start()]);
          if (orig_face == ORIGINDEX_NONE) {
            vbo_data.slice(subdiv_face).fill({});
            continue;
          }
          EditLoopData face_value = {};
          mesh_render_data_face_flag_mesh(mr, orig_face, face_value);
          mesh_render_data_face_flag_uv_mesh(mr, uv_state, orig_face, face_value);
          for (const int subdiv_corner : subdiv_face) {
            EditLoopData &value = vbo_data[subdiv_corner];
            value = face_value;
            const int vert_origindex = subdiv_loop_vert_index[subdiv_corner];
            int edge_origindex = subdiv_loop_edge_index[subdiv_corner];
            if (vert_origindex != -1 && edge_origindex != -1) {
              /* Loop on an edge endpoint. */
              const int corner = orig_face_edge_corner(
                  orig_faces, orig_corner_edges, orig_face, edge_origindex);
              if (corner != -1) {
                mesh_render_data_loop_flag_mesh(mr, uv_state, uv_pin, corner, value);
                mesh_render_data_loop_edge_flag_mesh(mr, uv_state, corner, value);
              }
            }
            else {
              if (edge_origindex == -1) {
                /* Find if the loop's vert is not part of an edit edge.
                 * For this, we check if the previous loop was on an edge. */
                edge_origindex = subdiv_loop_edge_index[bke::mesh::face_corner_prev(
                    subdiv_face, subdiv_corner)];
              }
              if (edge_origindex != -1) {
                /* Mapped points on an edge between two edit verts. */
                const int corner = orig_face_edge_corner(
                    orig_faces, orig_corner_edges, orig_face, edge_origindex);
                if (corner != -1) {
                  mesh_render_data_loop_edge_flag_mesh(mr, uv_state, corner, value);
                }
              }
            }
          }
        }
      });
}

gpu::VertBufPtr extract_edituv_data_subdiv(const MeshRenderData &mr,
                                           const DRWSubdivCache &subdiv_cache)
{
  gpu::VertBufPtr vbo = gpu::VertBufPtr(GPU_vertbuf_create_with_format(edituv_data_format()));
  const int size = subdiv_cache.num_subdiv_loops;
  GPU_vertbuf_data_alloc(*vbo, size);
  MutableSpan vbo_data = vbo->data<EditLoopData>();

  if (mr.extract_type == MeshExtractType::BMesh) {
    extract_edituv_subdiv_data_bmesh(mr, subdiv_cache, vbo_data);
  }
  else if (mr.bm) {
    extract_edituv_subdiv_data_mapped_bmesh(mr, subdiv_cache, vbo_data);
  }
  else {
    extract_edituv_subdiv_data_mapped_mesh(mr, subdiv_cache, vbo_data);
  }
  return vbo;
}

/** \} */

}  // namespace blender::draw
