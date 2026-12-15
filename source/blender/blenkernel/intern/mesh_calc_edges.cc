/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#include <atomic>

#include "BLI_array_utils.hh"
#include "BLI_binary_search.hh"
#include "BLI_group_values.hh"
#include "BLI_implicit_sharing.hh"
#include "BLI_ordered_edge.hh"
#include "BLI_task.hh"

#include "BKE_attribute.hh"
#include "BKE_attribute_filter.hh"
#include "BKE_attribute_legacy_convert.hh"
#include "BKE_customdata.hh"
#include "BKE_mesh.hh"

namespace blender::bke {

/** Gather existing edges followed by the edge of every face corner. */
static Array<OrderedEdge> gather_edges(const Span<int2> src_edges,
                                       const OffsetIndices<int> faces,
                                       const Span<int> corner_verts)
{
  Array<OrderedEdge> edges(src_edges.size() + corner_verts.size(), NoInitialization());
  MutableSpan<OrderedEdge> dst_src_edges = edges.as_mutable_span().take_front(src_edges.size());
  threading::parallel_for(src_edges.index_range(), 4096, [&](const IndexRange range) {
    for (const int edge : range) {
      dst_src_edges[edge] = OrderedEdge(src_edges[edge]);
    }
  });
  MutableSpan<OrderedEdge> corner_edges = edges.as_mutable_span().drop_front(src_edges.size());
  threading::parallel_for(faces.index_range(), 1024, [&](const IndexRange range) {
    for (const int face_i : range) {
      const IndexRange face = faces[face_i];
      for (const int corner : face) {
        corner_edges[corner] = OrderedEdge(corner_verts[corner],
                                           corner_verts[mesh::face_corner_next(face, corner)]);
      }
    }
  });
  return edges;
}

void mesh_calc_edges(Mesh &mesh,
                     bool keep_existing_edges,
                     const bool select_new_edges,
                     const AttributeFilter &attribute_filter)
{

  if (mesh.edges_num == 0 && mesh.corners_num == 0) {
    /* BLI_assert(mesh_is_valid(mesh)); */
    return;
  }

  if (mesh.corners_num == 0 && !keep_existing_edges) {
    CustomData_free(&mesh.edge_data);
    mesh.attribute_storage.wrap().resize(AttrDomain::Edge, 0);
    mesh.edges_num = 0;
    mesh.tag_loose_edges_none();
    /* BLI_assert(mesh_is_valid(mesh)); */
    return;
  }

  BLI_assert(std::all_of(mesh.edges().begin(), mesh.edges().end(), [&](const int2 edge) {
    return edge.x != edge.y;
  }));

  const Span<int2> src_edges = mesh.edges();
  const OffsetIndices<int> faces = mesh.faces();
  const Span<int> corner_verts = mesh.corner_verts();

  const Array<OrderedEdge> all_edges = gather_edges(src_edges, faces, corner_verts);

  Array<int> all_edge_to_unique_data;
  MutableSpan<int> all_edge_to_unique;
  if (src_edges.is_empty()) {
    /* Write the unique edge of every corner directly, since there are no existing edges. */
    mesh.attributes_for_write().add<int>(
        ".corner_edge", AttrDomain::Corner, AttributeInitConstruct());
    all_edge_to_unique = mesh.corner_edges_for_write();
  }
  else {
    /* An array is needed because #group_values_to_indices needs an output slot for every input. */
    all_edge_to_unique_data.reinitialize(all_edges.size());
    all_edge_to_unique = all_edge_to_unique_data;
  }

  Vector<int> unique_edge_first_indices;
  const int unique_num = array_utils::group_values_to_indices(all_edges.as_span(),
                                                              all_edges.index_range(),
                                                              all_edge_to_unique,
                                                              &unique_edge_first_indices);
  const Span<int> corner_unique_edges = all_edge_to_unique.drop_front(src_edges.size());
  /* Check how many of the existing edges at the start of #all_edges were duplicates. */
  const int src_unique_num = binary_search::first_if(
      unique_edge_first_indices, [&](const int edge) { return edge >= src_edges.size(); });

  if (corner_verts.is_empty() && keep_existing_edges && src_unique_num == src_edges.size()) {
    /* BLI_assert(mesh_is_valid(&mesh)); */
    return;
  }

  MutableAttributeAccessor dst_attributes = mesh.attributes_for_write();
  if (!src_edges.is_empty()) {
    dst_attributes.add<int>(".corner_edge", AttrDomain::Corner, AttributeInitConstruct());
  }
  MutableSpan<int> corner_edges = mesh.corner_edges_for_write();

  if (keep_existing_edges && src_unique_num == src_edges.size() && unique_num == src_edges.size())
  {
    /* The existing edges are distinct and there are no new edges, so only corner edges change. */
    corner_edges.copy_from(corner_unique_edges);
    BLI_assert(mesh_is_valid(mesh));
    return;
  }

  /* The result edges are the kept existing edges, followed by new edges from corners.
   * Duplicate existing edges are removed by keeping only the first occurrence. */
  IndexMaskMemory memory;
  /* The existing edges to keep, in the order of the result edges. */
  IndexMask src_to_dst_mask;
  int result_edges_num;
  if (keep_existing_edges || src_edges.is_empty()) {
    /* Every unique edge becomes a result edge, so their indices are already the result indices. */
    result_edges_num = unique_num;
    src_to_dst_mask = IndexMask::from_indices(
        unique_edge_first_indices.as_span().take_front(src_unique_num), memory);
    if (!src_edges.is_empty()) {
      corner_edges.copy_from(corner_unique_edges);
    }
  }
  else {
    /* Only keep existing edges that are used by at least one face corner. */
    Array<bool> src_unique_edge_used(src_unique_num, false);
    threading::parallel_for(corner_unique_edges.index_range(), 4096, [&](const IndexRange range) {
      for (const int unique_edge : corner_unique_edges.slice(range)) {
        if (unique_edge < src_unique_num) {
          /* Every thread only writes true, so the order of writes is irrelevant. */
          std::atomic_ref(src_unique_edge_used[unique_edge])
              .store(true, std::memory_order_relaxed);
        }
      }
    });
    const IndexMask src_edges_used_by_faces = IndexMask::from_bools(src_unique_edge_used, memory);
    const int new_edges_num = unique_num - src_unique_num;
    result_edges_num = src_edges_used_by_faces.size() + new_edges_num;

    /* Removing unused existing edges shifts the indices of the following unique edges, so map
     * from the unique edge to the result edge. Values for unused existing edges are never read. */
    Array<int> unique_to_result_edge(unique_num);
    Array<int> used_src_edges(src_edges_used_by_faces.size());
    src_edges_used_by_faces.foreach_index_optimized<int>(
        [&](const int unique_edge, const int edge) {
          unique_to_result_edge[unique_edge] = edge;
          used_src_edges[edge] = unique_edge_first_indices[unique_edge];
        },
        exec_mode::grain_size(4096));
    /* All new edges are kept, after the used existing edges. */
    array_utils::fill_index_range(
        unique_to_result_edge.as_mutable_span().drop_front(src_unique_num),
        int(src_edges_used_by_faces.size()));
    src_to_dst_mask = IndexMask::from_indices(used_src_edges.as_span(), memory);
    array_utils::gather(unique_to_result_edge.as_span(), corner_unique_edges, corner_edges);
  }
  const IndexRange back_range_of_new_edges =
      IndexRange(result_edges_num).drop_front(src_to_dst_mask.size());

  auto *edge_verts_data = new ImplicitSharedValue<Array<int2>>(result_edges_num);
  MutableSpan<int2> edge_verts = edge_verts_data->data;
  array_utils::gather(src_edges, src_to_dst_mask, edge_verts.take_front(src_to_dst_mask.size()));
  const Span<int> new_edge_first_indices = unique_edge_first_indices.as_span().drop_front(
      src_unique_num);
  MutableSpan<int2> new_edge_verts = edge_verts.slice(back_range_of_new_edges);
  threading::parallel_for(new_edge_verts.index_range(), 4096, [&](const IndexRange range) {
    for (const int i : range) {
      new_edge_verts[i] = int2(all_edges[new_edge_first_indices[i]]);
    }
  });

  BLI_assert(std::all_of(
      edge_verts.begin(), edge_verts.end(), [&](const int2 edge) { return edge.x != edge.y; }));

  BLI_assert(!corner_edges.contains(-1));
  BLI_assert(!edge_verts.contains(int2(-1)));

  BLI_assert(src_to_dst_mask.size() + back_range_of_new_edges.size() == result_edges_num);
  BLI_assert(back_range_of_new_edges.one_after_last() == result_edges_num);

  Vector<std::string> attributes_to_drop;
  /* TODO: Need ::all_pass() on #attribute_filter to know if this loop can be skipped. */
  mesh.attributes().foreach_attribute([&](const AttributeIter &attribute) {
    if (attribute.data_type == AttrType::String) {
      return;
    }
    if (attribute.domain != AttrDomain::Edge) {
      return;
    }
    if (!attribute_filter.allow_skip(attribute.name)) {
      return;
    }
    attributes_to_drop.append(attribute.name);
  });

  for (const StringRef attribute : attributes_to_drop) {
    dst_attributes.remove(attribute);
  }

  mesh.attribute_storage.wrap().remove(".edge_verts");
  for (bke::Attribute &attr : mesh.attribute_storage.wrap()) {
    if (attr.domain() != bke::AttrDomain::Edge) {
      continue;
    }
    switch (attr.storage_type()) {
      case GList::StorageType::Single: {
        attr.data().resize(result_edges_num);
        break;
      }
      case GList::StorageType::Array: {
        const CPPType &type = bke::attribute_type_to_cpp_type(attr.data_type());
        const GSpan src = std::get<GSpan>(attr.data().values());
        GArray<> dst_data(type, result_edges_num, NoInitialization());
        GMutableSpan dst = dst_data.as_mutable_span();
        array_utils::gather(src, src_to_dst_mask, dst.take_front(src_to_dst_mask.size()));
        type.fill_construct_n(type.default_value(),
                              dst.slice(back_range_of_new_edges).data(),
                              dst.slice(back_range_of_new_edges).size());
        attr.assign_data(bke::GList(std::move(dst_data)));
        break;
      }
    }
  }

  {
    const int orig_index_layer = CustomData_get_layer_index(&mesh.edge_data, CD_ORIGINDEX);
    if (orig_index_layer != -1) {
      CustomDataLayer &layer = mesh.edge_data.layers[orig_index_layer];
      const int *src_data = static_cast<const int *>(layer.data);

      int *dst_data = MEM_new_array_uninitialized<int>(result_edges_num, __func__);
      MutableSpan dst(dst_data, result_edges_num);
      if (src_data != nullptr) {
        const Span src(src_data, mesh.edges_num);
        array_utils::gather(src, src_to_dst_mask, dst.take_front(src_to_dst_mask.size()));
      }
      dst.slice(back_range_of_new_edges).fill(-1);
      layer.sharing_info->remove_user_and_delete_if_last();
      layer.data = dst_data;
      layer.sharing_info = implicit_sharing::info_for_mem_free(dst_data);
    }
  }

  mesh.edges_num = result_edges_num;

  dst_attributes.add<int2>(
      ".edge_verts", AttrDomain::Edge, AttributeInitShared(edge_verts.data(), *edge_verts_data));
  edge_verts_data->remove_user_and_delete_if_last();

  if (select_new_edges) {
    dst_attributes.remove(".select_edge");
    if (ELEM(back_range_of_new_edges.size(), 0, mesh.edges_num)) {
      const bool fill_value = back_range_of_new_edges.size() == mesh.edges_num;
      dst_attributes.add<bool>(".select_edge", AttrDomain::Edge, AttributeInitValue(fill_value));
    }
    else {
      SpanAttributeWriter<bool> select_edge = dst_attributes.ensure_for_write_span<bool>(
          ".select_edge", AttrDomain::Edge);
      select_edge.span.drop_back(back_range_of_new_edges.size()).fill(false);
      select_edge.span.take_back(back_range_of_new_edges.size()).fill(true);
      select_edge.finish();
    }
  }

  if (!keep_existing_edges) {
    /* All edges are rebuilt from the faces, so there are no loose edges. */
    mesh.tag_loose_edges_none();
  }

  /* BLI_assert(mesh_is_valid(mesh)); */
}

void mesh_calc_edges(Mesh &mesh, bool keep_existing_edges, const bool select_new_edges)
{
  mesh_calc_edges(mesh, keep_existing_edges, select_new_edges, AttributeFilter::default_filter());
}

}  // namespace blender::bke
