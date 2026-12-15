/* SPDX-FileCopyrightText: 2021 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 */

#include "BLI_array_utils.hh"

#include "GPU_attribute_convert.hh"

#include "draw_subdivision.hh"
#include "extract_mesh.hh"

namespace blender::draw {

static void extract_vert_normals_mesh(const MeshRenderData &mr,
                                      MutableSpan<int1010102_norm> vert_data,
                                      MutableSpan<int1010102_norm> loose_data)
{
  const Span<float3> vert_normals = mr.mesh->vert_normals();
  gpu::convert_normals(vert_normals, vert_data);

  /* Use the original normals rather than the converted values, since #vert_data is only written
   * to. */
  Array<float3> loose_normals(loose_data.size());
  MutableSpan loose_edge_normals = loose_normals.as_mutable_span().take_front(
      mr.loose_edges.size() * 2);
  MutableSpan loose_vert_normals = loose_normals.as_mutable_span().take_back(
      mr.loose_verts.size());
  extract_mesh_loose_edge_data(vert_normals, mr.edges, mr.loose_edges, loose_edge_normals);
  array_utils::gather(vert_normals, mr.loose_verts, loose_vert_normals);
  gpu::convert_normals(loose_normals.as_span(), loose_data);
}

static void extract_vert_normals_bmesh(const MeshRenderData &mr,
                                       MutableSpan<int1010102_norm> vert_data,
                                       MutableSpan<int1010102_norm> loose_data)
{
  const BMesh &bm = *mr.bm;
  MutableSpan loose_edge_data = loose_data.take_front(mr.loose_edges.size() * 2);
  MutableSpan loose_vert_data = loose_data.take_back(mr.loose_verts.size());

  threading::parallel_for(IndexRange(bm.totvert), 4096, [&](const IndexRange range) {
    for (const int i : range) {
      const BMVert *vert = BM_vert_at_index(&const_cast<BMesh &>(bm), i);
      vert_data[i] = gpu::convert_normal<int1010102_norm>(bm_vert_no_get(mr, vert));
    }
  });

  mr.loose_edges.foreach_index(
      [&](const int i, const int pos) {
        const BMEdge &edge = *BM_edge_at_index(&const_cast<BMesh &>(bm), i);
        loose_edge_data[pos * 2 + 0] = gpu::convert_normal<int1010102_norm>(
            bm_vert_no_get(mr, edge.v1));
        loose_edge_data[pos * 2 + 1] = gpu::convert_normal<int1010102_norm>(
            bm_vert_no_get(mr, edge.v2));
      },
      exec_mode::grain_size(2048));

  mr.loose_verts.foreach_index(
      [&](const int i, const int pos) {
        const BMVert *vert = BM_vert_at_index(&const_cast<BMesh &>(bm), i);
        loose_vert_data[pos] = gpu::convert_normal<int1010102_norm>(bm_vert_no_get(mr, vert));
      },
      exec_mode::grain_size(2048));
}

static const GPUVertFormat &get_vert_normals_format()
{
  static const GPUVertFormat format = GPU_vertformat_from_attribute(
      "vnor", gpu::VertAttrType::SNORM_10_10_10_2);
  return format;
}

gpu::VertBufPtr extract_vert_normals(const MeshRenderData &mr, MeshBufferCache &cache)
{
  const GPUVertFormat &format = get_vert_normals_format();

  gpu::VertBufPtr vert_vbo = gpu::VertBufPtr(GPU_vertbuf_create_with_format(format));
  GPU_vertbuf_data_alloc(*vert_vbo, mr.verts_num);
  Array<int1010102_norm> loose_data(mr.loose_indices_num);
  if (mr.extract_type == MeshExtractType::Mesh) {
    extract_vert_normals_mesh(mr, vert_vbo->data<int1010102_norm>(), loose_data);
  }
  else {
    extract_vert_normals_bmesh(mr, vert_vbo->data<int1010102_norm>(), loose_data);
  }

  gpu::VertBufPtr vbo = gpu::VertBufPtr(
      GPU_vertbuf_create_on_device(format, mr.corners_num + mr.loose_indices_num));
  gather_vert_to_corner_gpu(mr, cache, *vert_vbo, *vbo);
  loose_data_upload(mr, loose_data.as_span(), *vbo);
  return vbo;
}

/**
 * Like vertex normals of the CPU subdivided mesh, loose geometry uses normalized positions.
 * Matches #extract_loose_positions_subdiv.
 */
static void update_loose_vert_normals_subdiv(const MeshRenderData &mr,
                                             const DRWSubdivCache &subdiv_cache,
                                             gpu::VertBuf &vbo)
{
  const int loose_edges_num = mr.loose_edges.size();
  const int resolution = subdiv_cache.resolution;
  const int verts_per_edge = subdiv_verts_per_coarse_edge(subdiv_cache);
  const int edges_per_edge = subdiv_edges_per_coarse_edge(subdiv_cache);
  const Span<float3> cached_positions = subdiv_cache.loose_edge_positions;

  Array<float3> loose_normals(subdiv_full_vbo_size(mr, subdiv_cache) -
                              subdiv_cache.num_subdiv_loops);
  if (loose_normals.is_empty()) {
    return;
  }

  for (const int i : IndexRange(loose_edges_num)) {
    const Span<float3> positions = cached_positions.slice(i * resolution, resolution);
    for (const int edge : IndexRange(edges_per_edge)) {
      loose_normals[i * verts_per_edge + edge * 2 + 0] = math::normalize(positions[edge + 0]);
      loose_normals[i * verts_per_edge + edge * 2 + 1] = math::normalize(positions[edge + 1]);
    }
  }
  const int loose_verts_start = loose_edges_num * verts_per_edge;
  mr.loose_verts.foreach_index([&](const int i, const int pos) {
    loose_normals[loose_verts_start + pos] = math::normalize(mr.vert_positions[i]);
  });

  Array<int1010102_norm> loose_data(loose_normals.size());
  gpu::convert_normals(loose_normals.as_span(), loose_data.as_mutable_span());

  GPU_vertbuf_use(&vbo);
  GPU_vertbuf_update_sub(&vbo,
                         subdiv_cache.num_subdiv_loops * sizeof(int1010102_norm),
                         loose_data.as_span().size_in_bytes(),
                         loose_data.data());
}

gpu::VertBufPtr extract_vert_normals_subdiv(const MeshRenderData &mr,
                                            const DRWSubdivCache &subdiv_cache,
                                            gpu::VertBuf &pos)
{
  const GPUVertFormat &format = get_vert_normals_format();

  const int vbo_size = subdiv_full_vbo_size(mr, subdiv_cache);

  gpu::VertBufPtr vnor = gpu::VertBufPtr(GPU_vertbuf_create_on_device(format, vbo_size));
  if (subdiv_cache.num_subdiv_loops == 0) {
    update_loose_vert_normals_subdiv(mr, subdiv_cache, *vnor);
    return vnor;
  }

  /* Calculate normals of the subdivided vertices, and copy them to all face corners, also for
   * flat faces. */
  gpu::VertBufPtr vert_normals = gpu::VertBufPtr(
      GPU_vertbuf_create_on_device(format, subdiv_cache.num_subdiv_verts));
  draw_subdiv_accumulate_normals(subdiv_cache,
                                 &pos,
                                 subdiv_cache.subdiv_vert_face_adjacency_offsets,
                                 subdiv_cache.subdiv_vert_face_adjacency,
                                 subdiv_cache.subdiv_corner_verts,
                                 vert_normals.get());
  draw_subdiv_build_lnor_buffer(
      subdiv_cache, &pos, vert_normals.get(), subdiv_cache.subdiv_corner_verts, vnor.get(), true);

  update_loose_vert_normals_subdiv(mr, subdiv_cache, *vnor);
  return vnor;
}

}  // namespace blender::draw
