/* SPDX-FileCopyrightText: 2021 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 */

#include "BKE_attribute.hh"

#include "extract_mesh.hh"

namespace blender::draw {

struct SkinRootData {
  float size;
  float3 local_pos;
};

static void extract_skin_roots_bmesh(const MeshRenderData &mr, Vector<SkinRootData> &skin_roots)
{
  const int radius_offset = CustomData_get_offset_named(
      &mr.bm->vdata, CD_PROP_FLOAT2, "skin_modifier_radius");
  const int root_offset = CustomData_get_offset_named(
      &mr.bm->vdata, CD_PROP_BOOL, "skin_modifier_root");
  if (radius_offset == -1 || root_offset == -1) {
    return;
  }

  BMIter iter;
  BMVert *vert;
  BM_ITER_MESH (vert, &iter, mr.bm, BM_VERTS_OF_MESH) {
    if (BM_ELEM_CD_GET_BOOL(vert, root_offset)) {
      const float2 *radius = static_cast<const float2 *>(
          BM_ELEM_CD_GET_VOID_P(vert, radius_offset));
      skin_roots.append({((*radius)[0] + (*radius)[1]) * 0.5f, bm_vert_co_get(mr, vert)});
    }
  }
}

static void extract_skin_roots_mesh(const MeshRenderData &mr, Vector<SkinRootData> &skin_roots)
{
  const bke::AttributeAccessor attributes = mr.orig_mesh->attributes();
  const VArraySpan<float2> radius = *attributes.lookup<float2>("skin_modifier_radius",
                                                               bke::AttrDomain::Point);
  const VArraySpan<bool> root = *attributes.lookup<bool>("skin_modifier_root",
                                                         bke::AttrDomain::Point);
  if (radius.is_empty() || root.is_empty()) {
    return;
  }

  for (const int vert : IndexRange(mr.verts_num)) {
    const int vert_orig = orig_index_get(mr.orig_index_vert, vert);
    if (vert_orig == ORIGINDEX_NONE) {
      continue;
    }
    if (root[vert_orig]) {
      skin_roots.append(
          {(radius[vert_orig][0] + radius[vert_orig][1]) * 0.5f, mr.vert_positions[vert]});
    }
  }
}

gpu::VertBufPtr extract_skin_roots(const MeshRenderData &mr)
{
  static const GPUVertFormat format = []() {
    GPUVertFormat format{};
    GPU_vertformat_attr_add(&format, "size", gpu::VertAttrType::SFLOAT_32);
    GPU_vertformat_attr_add(&format, "local_pos", gpu::VertAttrType::SFLOAT_32_32_32);
    return format;
  }();

  Vector<SkinRootData> skin_roots;
  if (mr.bm) {
    extract_skin_roots_bmesh(mr, skin_roots);
  }
  else {
    extract_skin_roots_mesh(mr, skin_roots);
  }

  gpu::VertBufPtr vbo = gpu::VertBufPtr(GPU_vertbuf_create_with_format(format));
  GPU_vertbuf_data_alloc(*vbo, skin_roots.size());
  vbo->data<SkinRootData>().copy_from(skin_roots);
  return vbo;
}

}  // namespace blender::draw
