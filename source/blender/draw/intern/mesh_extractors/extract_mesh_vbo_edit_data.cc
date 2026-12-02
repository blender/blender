/* SPDX-FileCopyrightText: 2021 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 */

#include "DNA_meshdata_types.h"

#include "BKE_attribute.hh"

#include "extract_mesh.hh"

#include "draw_cache_impl.hh"

#include "draw_subdivision.hh"

namespace blender::draw {

static void mesh_render_data_edge_flag(const MeshRenderData &mr,
                                       const BMEdge *eed,
                                       EditLoopData &eattr)
{
  const ToolSettings *ts = mr.toolsettings;
  const bool is_vertex_select_mode = (ts != nullptr) && (ts->selectmode & SCE_SELECT_VERTEX) != 0;
  const bool is_face_only_select_mode = (ts != nullptr) && (ts->selectmode == SCE_SELECT_FACE);

  if (eed == mr.eed_act) {
    eattr.e_flag |= VFLAG_EDGE_ACTIVE;
  }
  if (!is_vertex_select_mode && BM_elem_flag_test(eed, BM_ELEM_SELECT)) {
    eattr.e_flag |= VFLAG_EDGE_SELECTED;
  }
  if (is_vertex_select_mode && BM_elem_flag_test(eed->v1, BM_ELEM_SELECT) &&
      BM_elem_flag_test(eed->v2, BM_ELEM_SELECT))
  {
    eattr.e_flag |= VFLAG_EDGE_SELECTED;
    eattr.e_flag |= VFLAG_VERT_SELECTED;
  }
  if (BM_elem_flag_test(eed, BM_ELEM_SEAM)) {
    eattr.e_flag |= VFLAG_EDGE_SEAM;
  }
  if (!BM_elem_flag_test(eed, BM_ELEM_SMOOTH)) {
    eattr.e_flag |= VFLAG_EDGE_SHARP;
  }

  /* Use active edge color for active face edges because
   * specular highlights make it hard to see #55456#510873.
   *
   * This isn't ideal since it can't be used when mixing edge/face modes
   * but it's still better than not being able to see the active face. */
  if (is_face_only_select_mode) {
    if (mr.efa_act != nullptr) {
      if (BM_edge_in_face(eed, mr.efa_act)) {
        eattr.e_flag |= VFLAG_EDGE_ACTIVE;
      }
    }
  }

  /* Use half a byte for value range */
  if (mr.edge_crease_ofs != -1) {
    float crease = BM_ELEM_CD_GET_FLOAT(eed, mr.edge_crease_ofs);
    if (crease > 0) {
      eattr.crease |= uchar(ceil(crease * 15.0f));
    }
  }
  /* Use a byte for value range */
  if (mr.bweight_ofs != -1) {
    float bweight = BM_ELEM_CD_GET_FLOAT(eed, mr.bweight_ofs);
    if (bweight > 0) {
      eattr.bweight = uchar(bweight * 255.0f);
    }
  }
#ifdef WITH_FREESTYLE
  if (mr.freestyle_edge_ofs != -1) {
    if (BM_ELEM_CD_GET_BOOL(eed, mr.freestyle_edge_ofs)) {
      eattr.e_flag |= VFLAG_EDGE_FREESTYLE;
    }
  }
#endif
}

static void mesh_render_data_vert_flag(const MeshRenderData &mr,
                                       const BMVert *eve,
                                       EditLoopData &eattr)
{
  if (eve == mr.eve_act) {
    eattr.e_flag |= VFLAG_VERT_ACTIVE;
  }
  if (BM_elem_flag_test(eve, BM_ELEM_SELECT)) {
    eattr.e_flag |= VFLAG_VERT_SELECTED;
  }
  /* Use half a byte for value range */
  if (mr.vert_crease_ofs != -1) {
    float crease = BM_ELEM_CD_GET_FLOAT(eve, mr.vert_crease_ofs);
    if (crease > 0) {
      eattr.crease |= uchar(ceil(crease * 15.0f)) << 4;
    }
  }
}

/* The edit flags of each element of the original mesh, for edit mode without a #BMesh. The
 * flags of evaluated elements are combined from these through the original indices. */

static Array<EditLoopData> calc_orig_vert_flags(const MeshRenderData &mr)
{
  const Mesh &mesh = *mr.orig_mesh;
  const Span<bool> select_vert = mr.orig_select_vert;
  const VArraySpan<float> crease_vert = *mesh.attributes().lookup<float>("crease_vert",
                                                                         bke::AttrDomain::Point);
  Array<EditLoopData> flags(mesh.verts_num);
  threading::parallel_for(flags.index_range(), 4096, [&](const IndexRange range) {
    for (const int vert : range) {
      EditLoopData value = {};
      if (!select_vert.is_empty() && select_vert[vert]) {
        value.e_flag |= VFLAG_VERT_SELECTED;
      }
      /* Use half a byte for value range */
      if (!crease_vert.is_empty() && crease_vert[vert] > 0) {
        value.crease |= uchar(ceil(crease_vert[vert] * 15.0f)) << 4;
      }
      flags[vert] = value;
    }
  });
  if (mr.orig_act_vert != -1) {
    flags[mr.orig_act_vert].e_flag |= VFLAG_VERT_ACTIVE;
  }
  return flags;
}

static Array<EditLoopData> calc_orig_edge_flags(const MeshRenderData &mr)
{
  const Mesh &mesh = *mr.orig_mesh;
  const ToolSettings *ts = mr.toolsettings;
  const bool is_vertex_select_mode = (ts != nullptr) && (ts->selectmode & SCE_SELECT_VERTEX) != 0;
  const bool is_face_only_select_mode = (ts != nullptr) && (ts->selectmode == SCE_SELECT_FACE);
  const Span<int2> edges = mesh.edges();
  const Span<bool> select_vert = mr.orig_select_vert;
  const Span<bool> select_edge = mr.orig_select_edge;
  const bke::AttributeAccessor attributes = mesh.attributes();
  const VArraySpan<bool> sharp_edge = *attributes.lookup<bool>("sharp_edge",
                                                               bke::AttrDomain::Edge);
  const VArraySpan<bool> uv_seam = *attributes.lookup<bool>("uv_seam", bke::AttrDomain::Edge);
  const VArraySpan<float> crease_edge = *attributes.lookup<float>("crease_edge",
                                                                  bke::AttrDomain::Edge);
  const VArraySpan<float> bweight_edge = *attributes.lookup<float>("bevel_weight_edge",
                                                                   bke::AttrDomain::Edge);
#ifdef WITH_FREESTYLE
  const VArraySpan<bool> freestyle_edge = *attributes.lookup<bool>("freestyle_edge",
                                                                   bke::AttrDomain::Edge);
#endif
  Array<EditLoopData> flags(mesh.edges_num);
  threading::parallel_for(flags.index_range(), 4096, [&](const IndexRange range) {
    for (const int edge : range) {
      EditLoopData value = {};
      if (!is_vertex_select_mode && !select_edge.is_empty() && select_edge[edge]) {
        value.e_flag |= VFLAG_EDGE_SELECTED;
      }
      if (is_vertex_select_mode && !select_vert.is_empty() && select_vert[edges[edge][0]] &&
          select_vert[edges[edge][1]])
      {
        value.e_flag |= VFLAG_EDGE_SELECTED;
        value.e_flag |= VFLAG_VERT_SELECTED;
      }
      if (!uv_seam.is_empty() && uv_seam[edge]) {
        value.e_flag |= VFLAG_EDGE_SEAM;
      }
      if (!sharp_edge.is_empty() && sharp_edge[edge]) {
        value.e_flag |= VFLAG_EDGE_SHARP;
      }
      /* Use half a byte for value range */
      if (!crease_edge.is_empty() && crease_edge[edge] > 0) {
        value.crease |= uchar(ceil(crease_edge[edge] * 15.0f));
      }
      /* Use a byte for value range */
      if (!bweight_edge.is_empty() && bweight_edge[edge] > 0) {
        value.bweight = uchar(bweight_edge[edge] * 255.0f);
      }
#ifdef WITH_FREESTYLE
      if (!freestyle_edge.is_empty() && freestyle_edge[edge]) {
        value.e_flag |= VFLAG_EDGE_FREESTYLE;
      }
#endif
      flags[edge] = value;
    }
  });
  if (mr.orig_act_edge != -1) {
    flags[mr.orig_act_edge].e_flag |= VFLAG_EDGE_ACTIVE;
  }
  /* Use active edge color for active face edges, see the #BMesh version for why. */
  if (is_face_only_select_mode && mr.orig_act_face != -1) {
    for (const int edge : mesh.corner_edges().slice(mesh.faces()[mr.orig_act_face])) {
      flags[edge].e_flag |= VFLAG_EDGE_ACTIVE;
    }
  }
  return flags;
}

static Array<EditLoopData> calc_orig_face_flags(const MeshRenderData &mr)
{
  const Mesh &mesh = *mr.orig_mesh;
#ifdef WITH_FREESTYLE
  const VArraySpan<bool> freestyle_face = *mesh.attributes().lookup<bool>("freestyle_face",
                                                                          bke::AttrDomain::Face);
#endif
  Array<EditLoopData> flags(mesh.faces_num);
  threading::parallel_for(flags.index_range(), 4096, [&](const IndexRange range) {
    for (const int face : range) {
      EditLoopData value = {};
      mesh_render_data_face_flag_mesh(mr, face, value);
#ifdef WITH_FREESTYLE
      if (!freestyle_face.is_empty() && freestyle_face[face]) {
        value.v_flag |= VFLAG_FACE_FREESTYLE;
      }
#endif
      flags[face] = value;
    }
  });
  return flags;
}

/** The flags of the original element an evaluated one maps to, or none. */
static EditLoopData orig_flags_get(const Span<EditLoopData> orig_flags,
                                   const int *orig_index,
                                   const int index)
{
  const int orig = orig_index_get(orig_index, index);
  return orig == ORIGINDEX_NONE ? EditLoopData{} : orig_flags[orig];
}

static const GPUVertFormat &get_edit_data_format()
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

static void extract_edit_data_mapped_bmesh(const MeshRenderData &mr,
                                           MutableSpan<EditLoopData> vbo_data)
{
  MutableSpan corners_data = vbo_data.take_front(mr.corners_num);
  MutableSpan loose_edge_data = vbo_data.slice(mr.corners_num, mr.loose_edges.size() * 2);
  MutableSpan loose_vert_data = vbo_data.take_back(mr.loose_verts.size());

  const BMUVOffsets uv_offsets_none = BMUVOFFSETS_NONE;
  const OffsetIndices faces = mr.faces;
  const Span<int> corner_verts = mr.corner_verts;
  const Span<int> corner_edges = mr.corner_edges;
  threading::parallel_for(faces.index_range(), 2048, [&](const IndexRange range) {
    for (const int face : range) {
      EditLoopData face_value = {};
      if (const BMFace *bm_face = bm_original_face_get(mr, face)) {
        mesh_render_data_face_flag(mr, bm_face, uv_offsets_none, face_value);
      }
      for (const int corner : faces[face]) {
        EditLoopData value = face_value;
        if (const BMVert *bm_vert = bm_original_vert_get(mr, corner_verts[corner])) {
          mesh_render_data_vert_flag(mr, bm_vert, value);
        }
        if (const BMEdge *bm_edge = bm_original_edge_get(mr, corner_edges[corner])) {
          mesh_render_data_edge_flag(mr, bm_edge, value);
        }
        corners_data[corner] = value;
      }
    }
  });

  const Span<int2> edges = mr.edges;
  mr.loose_edges.foreach_index(
      [&](const int edge_i, const int pos) {
        EditLoopData value_1 = {};
        if (const BMEdge *bm_edge = bm_original_edge_get(mr, edge_i)) {
          mesh_render_data_edge_flag(mr, bm_edge, value_1);
        }
        EditLoopData value_2 = value_1;
        const int2 edge = edges[edge_i];
        if (const BMVert *bm_vert = bm_original_vert_get(mr, edge[0])) {
          mesh_render_data_vert_flag(mr, bm_vert, value_1);
        }
        if (const BMVert *bm_vert = bm_original_vert_get(mr, edge[1])) {
          mesh_render_data_vert_flag(mr, bm_vert, value_2);
        }
        loose_edge_data[pos * 2 + 0] = value_1;
        loose_edge_data[pos * 2 + 1] = value_2;
      },
      exec_mode::grain_size(2048));

  mr.loose_verts.foreach_index(
      [&](const int vert, const int pos) {
        EditLoopData value = {};
        if (const BMVert *eve = bm_original_vert_get(mr, vert)) {
          mesh_render_data_vert_flag(mr, eve, value);
        }
        loose_vert_data[pos] = value;
      },
      exec_mode::grain_size(2048));
}

static void extract_edit_data_mapped_mesh(const MeshRenderData &mr,
                                          MutableSpan<EditLoopData> vbo_data)
{
  const Array<EditLoopData> vert_flags = calc_orig_vert_flags(mr);
  const Array<EditLoopData> edge_flags = calc_orig_edge_flags(mr);
  const Array<EditLoopData> face_flags = calc_orig_face_flags(mr);

  MutableSpan corners_data = vbo_data.take_front(mr.corners_num);
  MutableSpan loose_edge_data = vbo_data.slice(mr.corners_num, mr.loose_edges.size() * 2);
  MutableSpan loose_vert_data = vbo_data.take_back(mr.loose_verts.size());

  const OffsetIndices faces = mr.faces;
  const Span<int> corner_verts = mr.corner_verts;
  const Span<int> corner_edges = mr.corner_edges;
  threading::parallel_for(faces.index_range(), 2048, [&](const IndexRange range) {
    for (const int face : range) {
      const EditLoopData face_value = orig_flags_get(face_flags, mr.orig_index_face, face);
      for (const int corner : faces[face]) {
        corners_data[corner] =
            face_value | orig_flags_get(vert_flags, mr.orig_index_vert, corner_verts[corner]) |
            orig_flags_get(edge_flags, mr.orig_index_edge, corner_edges[corner]);
      }
    }
  });

  const Span<int2> edges = mr.edges;
  mr.loose_edges.foreach_index(
      [&](const int edge_i, const int pos) {
        const EditLoopData value = orig_flags_get(edge_flags, mr.orig_index_edge, edge_i);
        const int2 edge = edges[edge_i];
        loose_edge_data[pos * 2 + 0] = value |
                                       orig_flags_get(vert_flags, mr.orig_index_vert, edge[0]);
        loose_edge_data[pos * 2 + 1] = value |
                                       orig_flags_get(vert_flags, mr.orig_index_vert, edge[1]);
      },
      exec_mode::grain_size(2048));

  mr.loose_verts.foreach_index(
      [&](const int vert, const int pos) {
        loose_vert_data[pos] = orig_flags_get(vert_flags, mr.orig_index_vert, vert);
      },
      exec_mode::grain_size(2048));
}

static void extract_edit_data_bmesh(const MeshRenderData &mr, MutableSpan<EditLoopData> vbo_data)
{
  MutableSpan corners_data = vbo_data.take_front(mr.corners_num);
  MutableSpan loose_edge_data = vbo_data.slice(mr.corners_num, mr.loose_edges.size() * 2);
  MutableSpan loose_vert_data = vbo_data.take_back(mr.loose_verts.size());

  const BMesh &bm = *mr.bm;
  const BMUVOffsets uv_offsets_none = BMUVOFFSETS_NONE;

  threading::parallel_for(IndexRange(bm.totface), 2048, [&](const IndexRange range) {
    for (const int face_index : range) {
      const BMFace &face = *BM_face_at_index(&const_cast<BMesh &>(bm), face_index);
      EditLoopData face_value = {};
      mesh_render_data_face_flag(mr, &face, uv_offsets_none, face_value);
      const BMLoop *loop = BM_FACE_FIRST_LOOP(&face);
      for ([[maybe_unused]] const int i : IndexRange(face.len)) {
        EditLoopData value = face_value;
        mesh_render_data_edge_flag(mr, loop->e, value);
        mesh_render_data_vert_flag(mr, loop->v, value);
        corners_data[BM_elem_index_get(loop)] = value;
        loop = loop->next;
      }
    }
  });

  mr.loose_edges.foreach_index(
      [&](const int edge_i, const int pos) {
        const BMEdge &edge = *BM_edge_at_index(&const_cast<BMesh &>(bm), edge_i);
        EditLoopData value_1 = {};
        mesh_render_data_edge_flag(mr, &edge, value_1);
        EditLoopData value_2 = value_1;
        mesh_render_data_vert_flag(mr, edge.v1, value_1);
        mesh_render_data_vert_flag(mr, edge.v2, value_2);
        loose_edge_data[pos * 2 + 0] = value_1;
        loose_edge_data[pos * 2 + 1] = value_2;
      },
      exec_mode::grain_size(2048));

  mr.loose_verts.foreach_index(
      [&](const int vert_i, const int pos) {
        const BMVert &vert = *BM_vert_at_index(&const_cast<BMesh &>(bm), vert_i);
        EditLoopData value = {};
        mesh_render_data_vert_flag(mr, &vert, value);
        loose_vert_data[pos] = value;
      },
      exec_mode::grain_size(2048));
}

gpu::VertBufPtr extract_edit_data(const MeshRenderData &mr)
{
  gpu::VertBufPtr vbo = gpu::VertBufPtr(GPU_vertbuf_create_with_format(get_edit_data_format()));
  const int size = mr.corners_num + mr.loose_indices_num;
  GPU_vertbuf_data_alloc(*vbo, size);
  MutableSpan vbo_data = vbo->data<EditLoopData>();
  if (mr.extract_type == MeshExtractType::Mesh) {
    if (mr.bm) {
      extract_edit_data_mapped_bmesh(mr, vbo_data);
    }
    else {
      extract_edit_data_mapped_mesh(mr, vbo_data);
    }
  }
  else {
    extract_edit_data_bmesh(mr, vbo_data);
  }
  return vbo;
}

static void extract_edit_subdiv_data_mapped_bmesh(const MeshRenderData &mr,
                                                  const DRWSubdivCache &subdiv_cache,
                                                  MutableSpan<EditLoopData> vbo_data)
{
  const BMUVOffsets uv_offsets_none = BMUVOFFSETS_NONE;
  const int corners_num = subdiv_cache.num_subdiv_loops;
  const int loose_edges_num = mr.loose_edges.size();
  const int verts_per_edge = subdiv_verts_per_coarse_edge(subdiv_cache);
  const Span<int> subdiv_loop_face_index(subdiv_cache.subdiv_loop_face_index, corners_num);
  const Span<int> subdiv_loop_vert_index = subdiv_cache.verts_orig_index->data<int>();
  /* NOTE: #subdiv_loop_edge_index already has the origindex layer baked in. */
  const Span<int> subdiv_loop_edge_index = subdiv_cache.edges_orig_index->data<int>();

  MutableSpan corners_data = vbo_data.take_front(corners_num);
  MutableSpan loose_edge_data = vbo_data.slice(corners_num, loose_edges_num * verts_per_edge);
  MutableSpan loose_vert_data = vbo_data.take_back(mr.loose_verts.size());

  threading::parallel_for(IndexRange(subdiv_cache.num_subdiv_quads), 2048, [&](IndexRange range) {
    for (const int subdiv_quad : range) {
      const int coarse_face = subdiv_loop_face_index[subdiv_quad * 4];

      EditLoopData face_value = {};
      if (const BMFace *bm_face = bm_original_face_get(mr, coarse_face)) {
        mesh_render_data_face_flag(mr, bm_face, uv_offsets_none, face_value);
      }
      for (const int subdiv_corner : IndexRange(subdiv_quad * 4, 4)) {
        EditLoopData &value = corners_data[subdiv_corner];
        value = face_value;

        const int vert_origindex = subdiv_loop_vert_index[subdiv_corner];
        if (vert_origindex != -1) {
          if (const BMVert *bm_vert = bm_original_vert_get(mr, vert_origindex)) {
            mesh_render_data_vert_flag(mr, bm_vert, value);
          }
        }

        const int edge_origindex = subdiv_loop_edge_index[subdiv_corner];
        if (edge_origindex != -1) {
          if (const BMEdge *bm_edge = BM_edge_at_index(mr.bm, edge_origindex)) {
            mesh_render_data_edge_flag(mr, bm_edge, value);
          }
        }
      }
    }
  });

  const Span<int2> edges = mr.edges;
  mr.loose_edges.foreach_index(
      [&](const int edge_i, const int pos) {
        MutableSpan<EditLoopData> data = loose_edge_data.slice(pos * verts_per_edge,
                                                               verts_per_edge);
        if (const BMEdge *edge = bm_original_edge_get(mr, edge_i)) {
          EditLoopData value{};
          mesh_render_data_edge_flag(mr, edge, value);
          data.fill(value);
        }
        else {
          data.fill({});
        }
        const int2 edge = edges[edge_i];
        if (const BMVert *bm_vert = bm_original_vert_get(mr, edge[0])) {
          mesh_render_data_vert_flag(mr, bm_vert, data.first());
        }
        if (const BMVert *bm_vert = bm_original_vert_get(mr, edge[1])) {
          mesh_render_data_vert_flag(mr, bm_vert, data.last());
        }
      },
      exec_mode::grain_size(2048));

  mr.loose_verts.foreach_index(
      [&](const int vert, const int pos) {
        loose_vert_data[pos] = {};
        if (const BMVert *eve = bm_original_vert_get(mr, vert)) {
          mesh_render_data_vert_flag(mr, eve, loose_vert_data[pos]);
        }
      },
      exec_mode::grain_size(2048));
}

static void extract_edit_subdiv_data_mapped_mesh(const MeshRenderData &mr,
                                                 const DRWSubdivCache &subdiv_cache,
                                                 MutableSpan<EditLoopData> vbo_data)
{
  const Array<EditLoopData> vert_flags = calc_orig_vert_flags(mr);
  const Array<EditLoopData> edge_flags = calc_orig_edge_flags(mr);
  const Array<EditLoopData> face_flags = calc_orig_face_flags(mr);

  const int corners_num = subdiv_cache.num_subdiv_loops;
  const int loose_edges_num = mr.loose_edges.size();
  const int verts_per_edge = subdiv_verts_per_coarse_edge(subdiv_cache);
  const Span<int> subdiv_loop_face_index(subdiv_cache.subdiv_loop_face_index, corners_num);
  const Span<int> subdiv_loop_vert_index = subdiv_cache.verts_orig_index->data<int>();
  /* NOTE: #subdiv_loop_edge_index already has the origindex layer baked in. */
  const Span<int> subdiv_loop_edge_index = subdiv_cache.edges_orig_index->data<int>();

  MutableSpan corners_data = vbo_data.take_front(corners_num);
  MutableSpan loose_edge_data = vbo_data.slice(corners_num, loose_edges_num * verts_per_edge);
  MutableSpan loose_vert_data = vbo_data.take_back(mr.loose_verts.size());

  threading::parallel_for(IndexRange(subdiv_cache.num_subdiv_quads), 2048, [&](IndexRange range) {
    for (const int subdiv_quad : range) {
      const int coarse_face = subdiv_loop_face_index[subdiv_quad * 4];
      const EditLoopData face_value = orig_flags_get(face_flags, mr.orig_index_face, coarse_face);
      for (const int subdiv_corner : IndexRange(subdiv_quad * 4, 4)) {
        EditLoopData value = face_value;
        const int vert_origindex = subdiv_loop_vert_index[subdiv_corner];
        if (vert_origindex != -1) {
          value = value | orig_flags_get(vert_flags, mr.orig_index_vert, vert_origindex);
        }
        const int edge_origindex = subdiv_loop_edge_index[subdiv_corner];
        if (edge_origindex != -1) {
          value = value | edge_flags[edge_origindex];
        }
        corners_data[subdiv_corner] = value;
      }
    }
  });

  const Span<int2> edges = mr.edges;
  mr.loose_edges.foreach_index(
      [&](const int edge_i, const int pos) {
        MutableSpan<EditLoopData> data = loose_edge_data.slice(pos * verts_per_edge,
                                                               verts_per_edge);
        data.fill(orig_flags_get(edge_flags, mr.orig_index_edge, edge_i));
        const int2 edge = edges[edge_i];
        data.first() = data.first() | orig_flags_get(vert_flags, mr.orig_index_vert, edge[0]);
        data.last() = data.last() | orig_flags_get(vert_flags, mr.orig_index_vert, edge[1]);
      },
      exec_mode::grain_size(2048));

  mr.loose_verts.foreach_index(
      [&](const int vert, const int pos) {
        loose_vert_data[pos] = orig_flags_get(vert_flags, mr.orig_index_vert, vert);
      },
      exec_mode::grain_size(2048));
}

static void extract_edit_subdiv_data_bmesh(const MeshRenderData &mr,
                                           const DRWSubdivCache &subdiv_cache,
                                           MutableSpan<EditLoopData> vbo_data)
{
  const BMUVOffsets uv_offsets_none = BMUVOFFSETS_NONE;
  const int corners_num = subdiv_cache.num_subdiv_loops;
  const int loose_edges_num = mr.loose_edges.size();
  const int verts_per_edge = subdiv_verts_per_coarse_edge(subdiv_cache);
  const Span<int> subdiv_loop_face_index(subdiv_cache.subdiv_loop_face_index, corners_num);
  const Span<int> subdiv_loop_vert_index = subdiv_cache.verts_orig_index->data<int>();
  const Span<int> subdiv_loop_edge_index = subdiv_cache.edges_orig_index->data<int>();

  MutableSpan corners_data = vbo_data.take_front(corners_num);
  MutableSpan loose_edge_data = vbo_data.slice(corners_num, loose_edges_num * verts_per_edge);
  MutableSpan loose_vert_data = vbo_data.take_back(mr.loose_verts.size());

  BMesh &bm = *mr.bm;
  threading::parallel_for(IndexRange(subdiv_cache.num_subdiv_quads), 2048, [&](IndexRange range) {
    for (const int subdiv_quad : range) {
      const int coarse_face = subdiv_loop_face_index[subdiv_quad * 4];
      const BMFace *bm_face = BM_face_at_index(&bm, coarse_face);

      EditLoopData face_value = {};
      mesh_render_data_face_flag(mr, bm_face, uv_offsets_none, face_value);

      for (const int subdiv_corner : IndexRange(subdiv_quad * 4, 4)) {
        EditLoopData &value = corners_data[subdiv_corner];
        value = face_value;

        const int vert_origindex = subdiv_loop_vert_index[subdiv_corner];
        if (vert_origindex != -1) {
          const BMVert *bm_vert = BM_vert_at_index(mr.bm, vert_origindex);
          mesh_render_data_vert_flag(mr, bm_vert, value);
        }

        const int edge_origindex = subdiv_loop_edge_index[subdiv_corner];
        if (edge_origindex != -1) {
          const BMEdge *bm_edge = BM_edge_at_index(mr.bm, edge_origindex);
          mesh_render_data_edge_flag(mr, bm_edge, value);
        }
      }
    }
  });

  mr.loose_edges.foreach_index(
      [&](const int edge_i, const int pos) {
        MutableSpan<EditLoopData> data = loose_edge_data.slice(pos * verts_per_edge,
                                                               verts_per_edge);
        const BMEdge *edge = BM_edge_at_index(&bm, edge_i);
        EditLoopData value{};
        mesh_render_data_edge_flag(mr, edge, value);
        data.fill(value);
        mesh_render_data_vert_flag(mr, edge->v1, data.first());
        mesh_render_data_vert_flag(mr, edge->v2, data.last());
      },
      exec_mode::grain_size(2048));

  mr.loose_verts.foreach_index(
      [&](const int vert_i, const int pos) {
        loose_vert_data[pos] = {};
        const BMVert *vert = BM_vert_at_index(&bm, vert_i);
        mesh_render_data_vert_flag(mr, vert, loose_vert_data[pos]);
      },
      exec_mode::grain_size(2048));
}

gpu::VertBufPtr extract_edit_data_subdiv(const MeshRenderData &mr,
                                         const DRWSubdivCache &subdiv_cache)
{
  gpu::VertBufPtr vbo = gpu::VertBufPtr(GPU_vertbuf_create_with_format(get_edit_data_format()));
  const int size = subdiv_full_vbo_size(mr, subdiv_cache);
  GPU_vertbuf_data_alloc(*vbo, size);
  MutableSpan vbo_data = vbo->data<EditLoopData>();
  if (mr.extract_type == MeshExtractType::Mesh) {
    if (mr.bm) {
      extract_edit_subdiv_data_mapped_bmesh(mr, subdiv_cache, vbo_data);
    }
    else {
      extract_edit_subdiv_data_mapped_mesh(mr, subdiv_cache, vbo_data);
    }
  }
  else {
    extract_edit_subdiv_data_bmesh(mr, subdiv_cache, vbo_data);
  }
  return vbo;
}

}  // namespace blender::draw
