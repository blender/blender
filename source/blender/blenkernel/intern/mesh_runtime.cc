/* SPDX-FileCopyrightText: 2005 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#include "BLI_array_utils.hh"
#include "BLI_math_geom_c.hh"
#include "BLI_ranked_bit_span.hh"
#include "BLI_task.hh"

#include "BKE_bake_data_block_id.hh"
#include "BKE_bvhutils.hh"
#include "BKE_customdata.hh"
#include "BKE_editmesh_cache.hh"
#include "BKE_lib_id.hh"
#include "BKE_mesh.hh"
#include "BKE_mesh_mapping.hh"
#include "BKE_mesh_runtime.hh"
#include "BKE_shrinkwrap.hh"
#include "BKE_subdiv_ccg.hh"

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Mesh Runtime Struct Utils
 * \{ */

namespace bke {

static void free_mesh_eval(MeshRuntime &mesh_runtime)
{
  if (mesh_runtime.mesh_eval != nullptr) {
    BKE_id_free(nullptr, mesh_runtime.mesh_eval);
    mesh_runtime.mesh_eval = nullptr;
  }
}

static void free_batch_cache(MeshRuntime &mesh_runtime)
{
  if (mesh_runtime.batch_cache) {
    BKE_mesh_batch_cache_free(mesh_runtime.batch_cache);
    mesh_runtime.batch_cache = nullptr;
  }
}

static void free_bvh_caches(MeshRuntime &mesh_runtime)
{
  mesh_runtime.bvh_cache_edges.tag_dirty();
  mesh_runtime.bvh_cache_faces.tag_dirty();
  mesh_runtime.bvh_cache_corner_tris.tag_dirty();
  mesh_runtime.bvh_cache_corner_tris_no_hidden.tag_dirty();
  mesh_runtime.bvh_cache_loose_verts.tag_dirty();
  mesh_runtime.bvh_cache_loose_verts_no_hidden.tag_dirty();
  mesh_runtime.bvh_cache_loose_edges.tag_dirty();
  mesh_runtime.bvh_cache_loose_edges_no_hidden.tag_dirty();
  mesh_runtime.bvh_embree_tris_cache.tag_dirty();
  mesh_runtime.bvh_embree_verts_cache.tag_dirty();
  mesh_runtime.bvh_embree_edges_cache.tag_dirty();
}

MeshRuntime::MeshRuntime() = default;

MeshRuntime::~MeshRuntime()
{
  free_mesh_eval(*this);
  free_batch_cache(*this);
}

static void set_bools(MutableSpan<bool> bools, const Span<int> indices_to_set)
{
  threading::memory_bandwidth_bound_task(indices_to_set.size(), [&]() {
    threading::parallel_for(indices_to_set.index_range(), 8192, [&](const IndexRange range) {
      for (const int i : range) {
        bools[indices_to_set[i]] = true;
      }
    });
  });
}

/**
 * If there are no loose edges and no loose vertices, all vertices are used by faces.
 */
static void try_tag_verts_no_face_none(const Mesh &mesh)
{
  if (!mesh.runtime->loose_edges_cache.is_cached() || !mesh.loose_edges().is_empty()) {
    return;
  }
  if (!mesh.runtime->loose_verts_cache.is_cached() || !mesh.loose_verts().is_empty()) {
    return;
  }
  mesh.runtime->verts_no_face_cache.ensure([&](LooseGeomCache &r_data) {
    r_data.allocator.~LinearAllocator<>();
    new (&r_data.allocator) LinearAllocator<>();
    r_data.mask = {};
  });
}

}  // namespace bke

RankedBitSpan Mesh::corner_to_face_map() const
{
  this->runtime->corner_to_face_map_cache.ensure([&](bke::CornerToFaceMapCache &r_data) {
    r_data.face_ends.resize(this->corners_num);
    r_data.int_offsets.reinitialize(RankedBitSpan::int_offsets_num(this->corners_num));
    RankedBitSpan::from_group_ends(this->faces(), r_data.face_ends, r_data.int_offsets);
  });
  const bke::CornerToFaceMapCache &data = this->runtime->corner_to_face_map_cache.data();
  return RankedBitSpan(data.face_ends, data.int_offsets);
}

OffsetIndices<int> Mesh::vert_to_face_map_offsets() const
{
  this->runtime->vert_to_face_offset_cache.ensure([&](Array<int> &r_data) {
    r_data = Array<int>(this->verts_num + 1, 0);
    offset_indices::build_reverse_offsets(this->corner_verts(), r_data);
  });
  return OffsetIndices<int>(this->runtime->vert_to_face_offset_cache.data());
}

GroupedSpan<int> Mesh::vert_to_face_map() const
{
  const OffsetIndices offsets = this->vert_to_face_map_offsets();
  this->runtime->vert_to_face_map_cache.ensure([&](Array<int> &r_data) {
    r_data.reinitialize(this->corners_num);
    if (this->runtime->vert_to_corner_map_cache.is_cached() &&
        this->runtime->corner_to_face_map_cache.is_cached())
    {
      /* The vertex to face cache can be built from the vertex to face corner
       * and face corner to face maps if they are both already cached. */
      const RankedBitSpan corner_to_face = this->corner_to_face_map();
      const Span<int> vert_to_corner = this->runtime->vert_to_corner_map_cache.data();
      threading::parallel_for(vert_to_corner.index_range(), 4096, [&](const IndexRange range) {
        for (const int i : range) {
          r_data[i] = corner_to_face.rank(vert_to_corner[i]);
        }
      });
    }
    else {
      bke::mesh::build_vert_to_face_indices(this->faces(), this->corner_verts(), offsets, r_data);
    }
  });
  return {offsets, this->runtime->vert_to_face_map_cache.data()};
}

GroupedSpan<int> Mesh::vert_to_corner_map() const
{
  const OffsetIndices offsets = this->vert_to_face_map_offsets();
  this->runtime->vert_to_corner_map_cache.ensure([&](Array<int> &r_data) {
    r_data = bke::mesh::build_vert_to_corner_indices(this->corner_verts(), offsets);
  });
  return {offsets, this->runtime->vert_to_corner_map_cache.data()};
}

GroupedSpan<int> Mesh::edge_to_corner_map() const
{
  this->runtime->edge_to_corner_offset_cache.ensure([&](Array<int> &r_data) {
    r_data = Array<int>(this->edges_num + 1, 0);
    offset_indices::build_reverse_offsets(this->corner_edges(), r_data);
  });
  const OffsetIndices<int> offsets(this->runtime->edge_to_corner_offset_cache.data());
  this->runtime->edge_to_corner_map_cache.ensure([&](Array<int> &r_data) {
    r_data.reinitialize(offsets.total_size());
    offset_indices::reverse_indices_in_groups(this->corner_edges(), offsets, r_data);
  });
  return {offsets, this->runtime->edge_to_corner_map_cache.data()};
}

const IndexMask &Mesh::loose_verts() const
{
  using namespace blender::bke;
  this->runtime->loose_verts_cache.ensure([&](LooseGeomCache &r_data) {
    Array<bool, 256> bools(this->verts_num, false);
    set_bools(bools, this->edges().cast<int>());
    r_data.allocator.~LinearAllocator<>();
    new (&r_data.allocator) LinearAllocator<>();
    r_data.mask = IndexMask::from_bools_inverse(bools, r_data.allocator);
  });
  return this->runtime->loose_verts_cache.data().mask;
}

const IndexMask &Mesh::verts_no_face() const
{
  using namespace blender::bke;
  this->runtime->verts_no_face_cache.ensure([&](LooseGeomCache &r_data) {
    Array<bool, 256> bools(this->verts_num, false);
    set_bools(bools, this->corner_verts());
    r_data.allocator.~LinearAllocator<>();
    new (&r_data.allocator) LinearAllocator<>();
    r_data.mask = IndexMask::from_bools_inverse(bools, r_data.allocator);
  });
  return this->runtime->verts_no_face_cache.data().mask;
}

bool Mesh::no_overlapping_topology() const
{
  return this->flag & ME_NO_OVERLAPPING_TOPOLOGY;
}

const IndexMask &Mesh::loose_edges() const
{
  using namespace blender::bke;
  this->runtime->loose_edges_cache.ensure([&](LooseGeomCache &r_data) {
    Array<bool, 256> bools(this->edges_num, false);
    set_bools(bools, this->corner_edges());
    r_data.allocator.~LinearAllocator<>();
    new (&r_data.allocator) LinearAllocator<>();
    r_data.mask = IndexMask::from_bools_inverse(bools, r_data.allocator);
  });
  return this->runtime->loose_edges_cache.data().mask;
}

void Mesh::tag_loose_verts_none() const
{
  using namespace blender::bke;
  this->runtime->loose_verts_cache.ensure([&](LooseGeomCache &r_data) {
    r_data.allocator.~LinearAllocator<>();
    new (&r_data.allocator) LinearAllocator<>();
    r_data.mask = {};
  });
  try_tag_verts_no_face_none(*this);
}

void Mesh::tag_loose_edges_none() const
{
  using namespace blender::bke;
  this->runtime->loose_edges_cache.ensure([&](LooseGeomCache &r_data) {
    r_data.allocator.~LinearAllocator<>();
    new (&r_data.allocator) LinearAllocator<>();
    r_data.mask = {};
  });
  try_tag_verts_no_face_none(*this);
}

void Mesh::tag_overlapping_none()
{
  using namespace blender::bke;
  this->flag |= ME_NO_OVERLAPPING_TOPOLOGY;
}

namespace bke {

void TrianglesCache::freeze()
{
  if (!this->frozen) {
    /* Share the cache, so that it is computed only once if it isn't computed yet. Tagging #data
     * dirty afterwards gives it a new cache rather than clearing the shared one. */
    this->frozen = this->data;
  }
}

void TrianglesCache::unfreeze()
{
  /* If #data wasn't tagged dirty while frozen, it still shares the frozen triangulation. */
  this->frozen.reset();
}

void TrianglesCache::tag_topology_changed()
{
  this->data.tag_dirty();
  if (this->frozen) {
    this->frozen = this->data;
  }
}

}  // namespace bke

Span<int3> Mesh::corner_tris() const
{
  bke::TrianglesCache &tris_cache = this->runtime->corner_tris_cache;
  SharedCache<Array<int3>> &cache = tris_cache.frozen ? *tris_cache.frozen : tris_cache.data;
  cache.ensure([&](Array<int3> &r_data) {
    const Span<float3> positions = this->vert_positions();
    const OffsetIndices faces = this->faces();
    const Span<int> corner_verts = this->corner_verts();

    r_data.reinitialize(poly_to_tri_count(faces.size(), corner_verts.size()));

    if (BKE_mesh_face_normals_are_dirty(this)) {
      bke::mesh::corner_tris_calc(positions, faces, corner_verts, r_data);
    }
    else {
      bke::mesh::corner_tris_calc_with_normals(
          positions, faces, corner_verts, this->face_normals(), r_data);
    }
  });
  return cache.data();
}

Span<int> Mesh::corner_tri_faces() const
{
  this->runtime->corner_tri_faces_cache.ensure([&](Array<int> &r_data) {
    const OffsetIndices faces = this->faces();
    r_data.reinitialize(poly_to_tri_count(faces.size(), this->corners_num));
    bke::mesh::corner_tris_calc_face_indices(faces, r_data);
  });
  return this->runtime->corner_tri_faces_cache.data();
}

int BKE_mesh_runtime_corner_tris_len(const Mesh *mesh)
{
  /* Allow returning the size without calculating the cache. */
  return poly_to_tri_count(mesh->faces_num, mesh->corners_num);
}

void BKE_mesh_runtime_bmesh_wrapper_data_ensure(Mesh *mesh)
{
  if (!mesh->runtime->bmesh_wrapper_data) {
    mesh->runtime->bmesh_wrapper_data = std::make_unique<bke::MeshWrapperCacheData>();
  }
}

void BKE_mesh_runtime_clear_cache(Mesh *mesh)
{
  using namespace blender::bke;
  free_mesh_eval(*mesh->runtime);
  free_batch_cache(*mesh->runtime);
  mesh->runtime->bmesh_wrapper_data.reset();
  BKE_mesh_runtime_clear_geometry(mesh);
}

void BKE_mesh_runtime_clear_geometry(Mesh *mesh)
{
  /* Tagging shared caches dirty will free the allocated data if there is only one user. */
  free_bvh_caches(*mesh->runtime);
  mesh->runtime->subdiv_ccg.reset();
  mesh->runtime->bounds_cache.tag_dirty();
  mesh->runtime->vert_to_face_offset_cache.tag_dirty();
  mesh->runtime->vert_to_face_map_cache.tag_dirty();
  mesh->runtime->vert_to_corner_map_cache.tag_dirty();
  mesh->runtime->corner_to_face_map_cache.tag_dirty();
  mesh->runtime->edge_to_corner_offset_cache.tag_dirty();
  mesh->runtime->edge_to_corner_map_cache.tag_dirty();
  mesh->runtime->vert_normals_cache.tag_dirty();
  mesh->runtime->vert_normals_true_cache.tag_dirty();
  mesh->runtime->face_normals_cache.tag_dirty();
  mesh->runtime->face_normals_true_cache.tag_dirty();
  mesh->runtime->corner_normals_cache.tag_dirty();
  mesh->runtime->loose_edges_cache.tag_dirty();
  mesh->runtime->loose_verts_cache.tag_dirty();
  mesh->runtime->verts_no_face_cache.tag_dirty();
  mesh->runtime->corner_tris_cache.tag_topology_changed();
  mesh->runtime->corner_tri_faces_cache.tag_dirty();
  mesh->runtime->shrinkwrap_boundary_cache.tag_dirty();
  mesh->runtime->max_material_index.tag_dirty();
  mesh->runtime->bmesh_max_material_index_mutex.tag_dirty();
  mesh->runtime->bmesh_used_material_indices_mutex.tag_dirty();
  mesh->runtime->subsurf_face_dot_tags.clear_and_shrink();
  mesh->runtime->subsurf_optimal_display_edges.clear_and_shrink();
  mesh->runtime->spatial_groups.reset();
  mesh->flag &= ~(ME_NO_OVERLAPPING_TOPOLOGY | ME_FLAG_UV_SELECT_SYNC_VALID);
}

void Mesh::tag_edges_split()
{
  /* Triangulation didn't change because vertex positions and loop vertex indices didn't change. */
  free_bvh_caches(*this->runtime);
  this->runtime->vert_normals_cache.tag_dirty();
  this->runtime->corner_normals_cache.tag_dirty();
  this->runtime->subdiv_ccg.reset();
  this->runtime->vert_to_face_offset_cache.tag_dirty();
  this->runtime->vert_to_face_map_cache.tag_dirty();
  this->runtime->vert_to_corner_map_cache.tag_dirty();
  this->runtime->edge_to_corner_offset_cache.tag_dirty();
  this->runtime->edge_to_corner_map_cache.tag_dirty();
  if (this->runtime->loose_edges_cache.is_cached() &&
      !this->runtime->loose_edges_cache.data().mask.is_empty())
  {
    this->runtime->loose_edges_cache.tag_dirty();
  }
  if (this->runtime->loose_verts_cache.is_cached() &&
      !this->runtime->loose_verts_cache.data().mask.is_empty())
  {
    this->runtime->loose_verts_cache.tag_dirty();
  }
  if (this->runtime->verts_no_face_cache.is_cached() &&
      !this->runtime->verts_no_face_cache.data().mask.is_empty())
  {
    this->runtime->verts_no_face_cache.tag_dirty();
  }
  this->runtime->subsurf_face_dot_tags.clear_and_shrink();
  this->runtime->subsurf_optimal_display_edges.clear_and_shrink();
  this->runtime->shrinkwrap_boundary_cache.tag_dirty();
}

void Mesh::tag_sharpness_changed()
{
  this->runtime->vert_normals_cache.tag_dirty();
  this->runtime->face_normals_cache.tag_dirty();
  this->runtime->corner_normals_cache.tag_dirty();
}

void Mesh::tag_custom_normals_changed()
{
  this->runtime->vert_normals_cache.tag_dirty();
  this->runtime->face_normals_cache.tag_dirty();
  this->runtime->corner_normals_cache.tag_dirty();
}

void Mesh::tag_face_winding_changed()
{
  this->runtime->vert_normals_cache.tag_dirty();
  this->runtime->face_normals_cache.tag_dirty();
  this->runtime->vert_normals_true_cache.tag_dirty();
  this->runtime->face_normals_true_cache.tag_dirty();
  this->runtime->corner_normals_cache.tag_dirty();
  this->runtime->vert_to_corner_map_cache.tag_dirty();
  /* Reversing faces swaps edges stored for each of its corners, but the number of corners using
   * each edge doesn't change, so only the indices are recalculated, not the offsets. */
  this->runtime->edge_to_corner_map_cache.tag_dirty();
  this->runtime->shrinkwrap_boundary_cache.tag_dirty();
}

void Mesh::tag_positions_changed()
{
  this->runtime->vert_normals_cache.tag_dirty();
  this->runtime->face_normals_cache.tag_dirty();
  this->runtime->vert_normals_true_cache.tag_dirty();
  this->runtime->face_normals_true_cache.tag_dirty();
  this->runtime->corner_normals_cache.tag_dirty();
  this->runtime->shrinkwrap_boundary_cache.tag_dirty();
  this->tag_positions_changed_no_normals();
}

void Mesh::tag_positions_changed_no_normals()
{
  free_bvh_caches(*this->runtime);
  this->runtime->corner_tris_cache.data.tag_dirty();
  this->runtime->bounds_cache.tag_dirty();
  this->runtime->shrinkwrap_boundary_cache.tag_dirty();
}

void Mesh::tag_positions_changed_uniformly()
{
  /* The normals and triangulation didn't change, since all verts moved by the same amount. */
  free_bvh_caches(*this->runtime);
  this->runtime->bounds_cache.tag_dirty();
}

void Mesh::tag_topology_changed()
{
  BKE_mesh_runtime_clear_geometry(this);
}

void Mesh::tag_visibility_changed()
{
  this->runtime->bvh_cache_corner_tris_no_hidden.tag_dirty();
  this->runtime->bvh_cache_loose_verts_no_hidden.tag_dirty();
  this->runtime->bvh_cache_loose_edges_no_hidden.tag_dirty();
}

void Mesh::tag_material_index_changed()
{
  this->runtime->max_material_index.tag_dirty();
  this->runtime->bmesh_max_material_index_mutex.tag_dirty();
  this->runtime->bmesh_used_material_indices_mutex.tag_dirty();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Mesh Batch Cache Callbacks
 * \{ */

/* Draw Engine */

void (*BKE_mesh_batch_cache_dirty_tag_cb)(Mesh *mesh, eMeshBatchDirtyMode mode) = nullptr;
void (*BKE_mesh_batch_cache_free_cb)(draw::MeshBatchCache *batch_cache) = nullptr;

void BKE_mesh_batch_cache_dirty_tag(Mesh *mesh, eMeshBatchDirtyMode mode)
{
  if (mesh->runtime->batch_cache) {
    BKE_mesh_batch_cache_dirty_tag_cb(mesh, mode);
  }

  /* Also tag batch cache for subdivided mesh, if it exists this will be
   * the mesh that is actually being drawn. */
  Mesh *mesh_eval = mesh->runtime->mesh_eval;
  if (mesh_eval && mesh_eval->runtime->batch_cache) {
    BKE_mesh_batch_cache_dirty_tag_cb(mesh_eval, mode);
  }
}
void BKE_mesh_batch_cache_free(draw::MeshBatchCache *batch_cache)
{
  BKE_mesh_batch_cache_free_cb(batch_cache);
}

/** \} */

}  // namespace blender
