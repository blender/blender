/* SPDX-FileCopyrightText: 2021 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 */

#include "extract_mesh.hh"

#include "GPU_attribute_convert.hh"

namespace blender::draw {

#define NOR_AND_FLAG_DEFAULT 0
#define NOR_AND_FLAG_SELECT 1
#define NOR_AND_FLAG_ACTIVE -1
#define NOR_AND_FLAG_HIDDEN -2

const GPUVertFormat &get_fdots_nor_format(bool use_hq)
{
  static const GPUVertFormat format = GPU_vertformat_from_attribute(
      "norAndFlag", gpu::VertAttrType::SNORM_10_10_10_2);
  static const GPUVertFormat format_hq = GPU_vertformat_from_attribute(
      "norAndFlag", gpu::VertAttrType::SNORM_16_16_16_16);
  return use_hq ? format_hq : format;
}

template<typename GPUType>
static void extract_face_dot_normals_mapped_bmesh(const MeshRenderData &mr,
                                                  MutableSpan<GPUType> normals)
{
  const Span<float3> face_normals = mr.face_normals;
  const GPUType invalid_normal = gpu::convert_normal<GPUType>(float3(0));
  threading::parallel_for(IndexRange(mr.faces_num), 4096, [&](const IndexRange range) {
    for (const int i : range) {
      const BMFace *face = bm_original_face_get(mr, i);
      GPUType value;
      if (!face || BM_elem_flag_test(face, BM_ELEM_HIDDEN)) {
        value = invalid_normal;
        value.w = NOR_AND_FLAG_HIDDEN;
      }
      else {
        value = gpu::convert_normal<GPUType>(face_normals[i]);
        if (BM_elem_flag_test(face, BM_ELEM_SELECT)) {
          value.w = (face == mr.efa_act) ? NOR_AND_FLAG_ACTIVE : NOR_AND_FLAG_SELECT;
        }
      }
      normals[i] = value;
    }
  });
}

template<typename GPUType>
static void extract_face_dot_normals_mapped_mesh(const MeshRenderData &mr,
                                                 MutableSpan<GPUType> normals)
{
  const Span<float3> face_normals = mr.face_normals;
  const GPUType invalid_normal = gpu::convert_normal<GPUType>(float3(0));

  threading::parallel_for(IndexRange(mr.faces_num), 4096, [&](const IndexRange range) {
    for (const int i : range) {
      const int face = orig_index_get(mr.orig_index_face, i);
      const bool hidden = face == ORIGINDEX_NONE ||
                          (!mr.orig_hide_poly.is_empty() && mr.orig_hide_poly[face]);
      GPUType value;
      if (hidden) {
        value = invalid_normal;
        value.w = NOR_AND_FLAG_HIDDEN;
      }
      else {
        value = gpu::convert_normal<GPUType>(face_normals[i]);
        if (!mr.orig_select_poly.is_empty() && mr.orig_select_poly[face]) {
          value.w = (face == mr.orig_act_face) ? NOR_AND_FLAG_ACTIVE : NOR_AND_FLAG_SELECT;
        }
      }
      normals[i] = value;
    }
  });
}

template<typename GPUType>
void extract_face_dot_normals_bmesh(const MeshRenderData &mr, MutableSpan<GPUType> normals)
{
  const GPUType invalid_normal = gpu::convert_normal<GPUType>(float3(0));
  threading::parallel_for(IndexRange(mr.faces_num), 4096, [&](const IndexRange range) {
    for (const int i : range) {
      BMFace *face = BM_face_at_index(mr.bm, i);
      GPUType value;
      if (BM_elem_flag_test(face, BM_ELEM_HIDDEN)) {
        value = invalid_normal;
        value.w = NOR_AND_FLAG_HIDDEN;
      }
      else {
        value = gpu::convert_normal<GPUType>(bm_face_no_get(mr, face));
        value.w = (BM_elem_flag_test(face, BM_ELEM_SELECT) ?
                       ((face == mr.efa_act) ? NOR_AND_FLAG_ACTIVE : NOR_AND_FLAG_SELECT) :
                       NOR_AND_FLAG_DEFAULT);
      }
      normals[i] = value;
    }
  });
}

gpu::VertBufPtr extract_face_dot_normals(const MeshRenderData &mr, const bool use_hq)
{
  const GPUVertFormat &format = get_fdots_nor_format(use_hq);
  gpu::VertBufPtr vbo = gpu::VertBufPtr(GPU_vertbuf_create_with_format(format));
  GPU_vertbuf_data_alloc(*vbo, mr.faces_num);
  if (use_hq) {
    MutableSpan vbo_data = vbo->data<short4>();
    if (mr.extract_type == MeshExtractType::Mesh) {
      if (mr.bm) {
        extract_face_dot_normals_mapped_bmesh(mr, vbo_data);
      }
      else {
        extract_face_dot_normals_mapped_mesh(mr, vbo_data);
      }
    }
    else {
      extract_face_dot_normals_bmesh(mr, vbo_data);
    }
  }
  else {
    MutableSpan vbo_data = vbo->data<int1010102_norm>();
    if (mr.extract_type == MeshExtractType::Mesh) {
      if (mr.bm) {
        extract_face_dot_normals_mapped_bmesh(mr, vbo_data);
      }
      else {
        extract_face_dot_normals_mapped_mesh(mr, vbo_data);
      }
    }
    else {
      extract_face_dot_normals_bmesh(mr, vbo_data);
    }
  }
  return vbo;
}

}  // namespace blender::draw
