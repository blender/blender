/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_array_utils.hh"
#include "BLI_noise.hh"
#include "BLI_offset_indices.hh"
#include "BLI_span.hh"
#include "BLI_task.hh"

#include "DNA_pointcloud_types.h"

#include "BKE_curves.hh"
#include "BKE_customdata.hh"
#include "BKE_grease_pencil.hh"
#include "BKE_instances.hh"
#include "BKE_mesh.h"
#include "BKE_mesh.hh"
#include "BKE_pointcloud.hh"

#include "node_geometry_util.hh"

#include "NOD_rna_define.hh"

#include "GEO_foreach_geometry.hh"

#include "FN_multi_function_registry.hh"

#include "UI_interface_layout.hh"
#include "UI_resources.hh"

namespace blender::nodes::node_geo_duplicate_elements_cc {

NODE_STORAGE_FUNCS(NodeGeometryDuplicateElements);

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Geometry>("Geometry"_ustr).description("Geometry to duplicate elements of");
  b.add_input<decl::Bool>("Selection"_ustr)
      .default_value(true)
      .hide_value()
      .evaluated_geometry_field();
  b.add_input<decl::Int>("Amount"_ustr)
      .min(0)
      .default_value(1)
      .evaluated_geometry_field()
      .description("The number of duplicates to create for each element")
      .translation_context(BLT_I18NCONTEXT_COUNTABLE);

  b.add_output<decl::Geometry>("Geometry"_ustr)
      .propagate_all_geometry()
      .description("The duplicated geometry, not including the original geometry");
  b.add_output<decl::Int>("Duplicate Index"_ustr)
      .anonymous_attribute_output()
      .description("The indices of the duplicates for each element");
}

static void node_init(bNodeTree * /*tree*/, bNode *node)
{
  NodeGeometryDuplicateElements *data = MEM_new<NodeGeometryDuplicateElements>(__func__);
  data->domain = int8_t(AttrDomain::Point);
  node->storage = data;
}

static void node_layout(ui::Layout &layout, bContext * /*C*/, PointerRNA *ptr)
{
  layout.prop(ptr, "domain", UI_ITEM_NONE, "", ICON_NONE);
}

struct IndexAttributes {
  std::optional<std::string> duplicate_index;
};

/* -------------------------------------------------------------------- */
/** \name Utility Functions
 * \{ */

static OffsetIndices<int> accumulate_counts_to_offsets(const IndexMask &selection,
                                                       const VArray<int> &counts,
                                                       Array<int> &r_offset_data)
{
  r_offset_data.reinitialize(selection.size() + 1);
  if (const std::optional<int> count = counts.get_if_single()) {
    offset_indices::fill_constant_group_size(*count, 0, r_offset_data);
  }
  else {
    array_utils::gather(counts,
                        selection,
                        r_offset_data.as_mutable_span().drop_back(1),
                        exec_mode::grain_size(1024));
    offset_indices::accumulate_counts_to_offsets(r_offset_data);
  }
  return OffsetIndices<int>(r_offset_data);
}

static void copy_hashed_ids(const Span<int> src, const int hash, MutableSpan<int> dst)
{
  for (const int i : src.index_range()) {
    dst[i] = noise::hash(src[i], hash);
  }
}

static void threaded_id_offset_copy(const OffsetIndices<int> offsets,
                                    const Span<int> src,
                                    MutableSpan<int> all_dst)
{
  BLI_assert(offsets.total_size() == all_dst.size());
  threading::parallel_for(offsets.index_range(), 512, [&](IndexRange range) {
    for (const int i : range) {
      MutableSpan<int> dst = all_dst.slice(offsets[i]);
      if (dst.is_empty()) {
        continue;
      }
      dst.first() = src[i];
      for (const int i_duplicate : dst.index_range().drop_front(1)) {
        dst[i_duplicate] = noise::hash(src[i], i_duplicate);
      }
    }
  });
}

/** Create the copy indices for the duplication domain. */
static void create_duplicate_index_attribute(bke::MutableAttributeAccessor attributes,
                                             const AttrDomain output_domain,
                                             const IndexMask &selection,
                                             const IndexAttributes &attribute_outputs,
                                             const OffsetIndices<int> offsets)
{
  if (SpanAttributeWriter<int> duplicate_indices =
          attributes.lookup_or_add_for_write_only_span<int>(*attribute_outputs.duplicate_index,
                                                            output_domain))
  {
    for (const int i : selection.index_range()) {
      array_utils::fill_index_range(duplicate_indices.span.slice(offsets[i]));
    }
    duplicate_indices.finish();
  }
}

/**
 * Copy the stable ids to the first duplicate and create new ids based on a hash of the original id
 * and the duplicate number. This function is used for the point domain elements.
 */
static void copy_stable_id_point(const OffsetIndices<int> offsets,
                                 const bke::AttributeAccessor src_attributes,
                                 bke::MutableAttributeAccessor dst_attributes)
{
  GAttributeReader src_attribute = src_attributes.lookup("id");
  if (!src_attribute) {
    return;
  }
  if (!ELEM(src_attribute.domain, AttrDomain::Point, AttrDomain::Instance)) {
    return;
  }
  if (!src_attribute.varray.type().is<int>()) {
    return;
  }
  SpanAttributeWriter dst_attribute = dst_attributes.ensure_for_write_only_span<int>(
      "id", AttrDomain::Point);

  VArraySpan<int> src{src_attribute.varray.typed<int>()};
  MutableSpan<int> dst = dst_attribute.span;
  threaded_id_offset_copy(offsets, src, dst);
  dst_attribute.finish();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Duplicate Curves
 * \{ */

/**
 * Copies the attributes for curve duplicates. If copying the curve domain, the attributes are
 * copied with an offset fill, otherwise a mapping is used.
 */
static void copy_curve_attributes_without_id(const bke::CurvesGeometry &src_curves,
                                             const IndexMask &selection,
                                             const OffsetIndices<int> curve_offsets,
                                             const AttributeFilter &attribute_filter,
                                             bke::CurvesGeometry &dst_curves)
{
  const OffsetIndices src_points_by_curve = src_curves.points_by_curve();
  const OffsetIndices dst_points_by_curve = dst_curves.points_by_curve();

  /* The source points of every result curve. */
  Array<IndexRange> src_point_ranges(dst_curves.curves_num(), NoInitialization());
  selection.foreach_index(
      [&](const int64_t src_curve, const int64_t i_selection) {
        src_point_ranges.as_mutable_span()
            .slice(curve_offsets[i_selection])
            .fill(src_points_by_curve[src_curve]);
      },
      exec_mode::grain_size(512));

  for (auto &attribute : bke::retrieve_attributes_for_transfer(
           src_curves.attributes(),
           dst_curves.attributes_for_write(),
           {bke::AttrDomain::Point, bke::AttrDomain::Curve},
           bke::attribute_filter_with_skip_ref(attribute_filter, {"id"})))
  {
    switch (attribute.meta_data.domain) {
      case AttrDomain::Curve:
        array_utils::gather_to_groups(curve_offsets, selection, attribute.src, attribute.dst.span);
        break;
      case AttrDomain::Point:
        array_utils::gather_ranges_to_groups(
            src_point_ranges, dst_points_by_curve, attribute.src, attribute.dst.span);
        break;
      default:
        BLI_assert_unreachable();
        break;
    }
    attribute.dst.finish();
  }
}

/**
 * Copy the stable ids to the first duplicate and create new ids based on a hash of the original id
 * and the duplicate number. In the curve case, copy the entire curve's points to the
 * destination,
 * then loop over the remaining ones point by point, hashing their ids to the new ids.
 */
static void copy_stable_id_curves(const bke::CurvesGeometry &src_curves,
                                  const IndexMask &selection,
                                  const OffsetIndices<int> offsets,
                                  bke::CurvesGeometry &dst_curves)
{
  GAttributeReader src_attribute = src_curves.attributes().lookup("id");
  if (!src_attribute) {
    return;
  }
  if (src_attribute.domain != AttrDomain::Point) {
    return;
  }
  if (!src_attribute.varray.type().is<int>()) {
    return;
  }

  SpanAttributeWriter dst_attribute =
      dst_curves.attributes_for_write().lookup_or_add_for_write_only_span<int>("id",
                                                                               AttrDomain::Point);
  if (!dst_attribute) {
    return;
  }

  VArraySpan<int> src{src_attribute.varray.typed<int>()};
  MutableSpan<int> dst = dst_attribute.span;

  const OffsetIndices src_points_by_curve = src_curves.points_by_curve();
  const OffsetIndices dst_points_by_curve = dst_curves.points_by_curve();

  selection.foreach_index(
      [&](const int64_t i_src_curve, const int64_t i_selection) {
        const Span<int> curve_src = src.slice(src_points_by_curve[i_src_curve]);
        const IndexRange duplicates_range = offsets[i_selection];
        dst.slice(dst_points_by_curve[duplicates_range.first()]).copy_from(curve_src);
        for (const int i_duplicate : duplicates_range.index_range().drop_front(1)) {
          const int i_dst_curve = duplicates_range[i_duplicate];
          copy_hashed_ids(curve_src, i_duplicate, dst.slice(dst_points_by_curve[i_dst_curve]));
        }
      },
      exec_mode::grain_size(512));

  dst_attribute.finish();
}

static bke::CurvesGeometry duplicate_curves_CurveGeometry(const bke::CurvesGeometry &curves,
                                                          const FieldContext &field_context,
                                                          const Field<int> &count_field,
                                                          const Field<bool> &selection_field,
                                                          const IndexAttributes &attribute_outputs,
                                                          const AttributeFilter &attribute_filter)
{
  FieldEvaluator evaluator{field_context, curves.curves_num()};
  evaluator.add(count_field);
  evaluator.set_selection(selection_field);
  evaluator.evaluate();
  const VArray<int> counts = evaluator.get_evaluated<int>(0);
  const IndexMask selection = evaluator.get_evaluated_selection_as_mask();

  const OffsetIndices points_by_curve = curves.points_by_curve();

  /* The offset in the result curve domain at every selected input curve. */
  Array<int> curve_offset_data(selection.size() + 1);
  Array<int> point_offset_data(selection.size() + 1);

  int dst_curves_num = 0;
  int dst_points_num = 0;

  selection.foreach_index_optimized<int>([&](const int index, const int i_curve) {
    const int count = counts[index];
    curve_offset_data[i_curve] = dst_curves_num;
    point_offset_data[i_curve] = dst_points_num;
    dst_curves_num += count;
    dst_points_num += count * points_by_curve[index].size();
  });

  if (dst_points_num == 0) {
    return {};
  }

  curve_offset_data.last() = dst_curves_num;
  point_offset_data.last() = dst_points_num;

  const OffsetIndices<int> curve_offsets(curve_offset_data);
  const OffsetIndices<int> point_offsets(point_offset_data);

  bke::CurvesGeometry new_curves{dst_points_num, dst_curves_num};
  MutableSpan<int> all_dst_offsets = new_curves.offsets_for_write();
  selection.foreach_index(
      [&](const int64_t i_src_curve, const int64_t i_selection) {
        const IndexRange src_curve_range = points_by_curve[i_src_curve];
        const IndexRange dst_curves_range = curve_offsets[i_selection];
        MutableSpan<int> dst_offsets = all_dst_offsets.slice(dst_curves_range);
        for (const int i_duplicate : IndexRange(dst_curves_range.size())) {
          dst_offsets[i_duplicate] = point_offsets[i_selection].start() +
                                     src_curve_range.size() * i_duplicate;
        }
      },
      exec_mode::grain_size(512));
  all_dst_offsets.last() = dst_points_num;

  copy_curve_attributes_without_id(curves, selection, curve_offsets, attribute_filter, new_curves);
  copy_stable_id_curves(curves, selection, curve_offsets, new_curves);

  if (attribute_outputs.duplicate_index) {
    create_duplicate_index_attribute(new_curves.attributes_for_write(),
                                     AttrDomain::Curve,
                                     selection,
                                     attribute_outputs,
                                     curve_offsets);
  }

  new_curves.update_curve_types();
  return new_curves;
}

static void duplicate_curves(GeometrySet &geometry_set,
                             const Field<int> &count_field,
                             const Field<bool> &selection_field,
                             const IndexAttributes &attribute_outputs,
                             const AttributeFilter &attribute_filter)
{
  geometry_set.keep_only({GeometryComponent::Type::Curve,
                          GeometryComponent::Type::GreasePencil,
                          GeometryComponent::Type::Edit});
  GeometryComponentEditData::remember_deformed_positions_if_necessary(geometry_set);
  if (const Curves *curves_id = geometry_set.get_curves()) {
    const bke::CurvesFieldContext field_context{*curves_id, AttrDomain::Curve};
    bke::CurvesGeometry new_curves = duplicate_curves_CurveGeometry(curves_id->geometry.wrap(),
                                                                    field_context,
                                                                    count_field,
                                                                    selection_field,
                                                                    attribute_outputs,
                                                                    attribute_filter);
    Curves *new_curves_id = bke::curves_new_nomain(std::move(new_curves));
    bke::curves_copy_parameters(*curves_id, *new_curves_id);
    geometry_set.replace_curves(new_curves_id);
  }
  if (GreasePencil *grease_pencil = geometry_set.get_grease_pencil_for_write()) {
    using namespace bke::greasepencil;
    threading::parallel_for(
        grease_pencil->layers().index_range(), 16, [&](const IndexRange layers_range) {
          for (const int layer_i : layers_range) {
            Layer &layer = grease_pencil->layer(layer_i);
            Drawing *drawing = grease_pencil->get_eval_drawing(layer);
            if (!drawing) {
              continue;
            }
            bke::CurvesGeometry &curves = drawing->strokes_for_write();
            const bke::GreasePencilLayerFieldContext field_context{
                *grease_pencil, AttrDomain::Curve, layer_i};
            curves = duplicate_curves_CurveGeometry(curves,
                                                    field_context,
                                                    count_field,
                                                    selection_field,
                                                    attribute_outputs,
                                                    attribute_filter);
            drawing->tag_topology_changed();
          }
        });
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Duplicate Faces
 * \{ */

/**
 * Copies the attributes for face duplicates. If copying the face domain, the attributes are
 * copied with an offset fill, otherwise a mapping is used.
 */
static void copy_face_attributes_without_id(const Span<int> edge_mapping,
                                            const Span<int> vert_mapping,
                                            const Span<int> loop_mapping,
                                            const OffsetIndices<int> offsets,
                                            const IndexMask &selection,
                                            const AttributeFilter &attribute_filter,
                                            const bke::AttributeAccessor src_attributes,
                                            bke::MutableAttributeAccessor dst_attributes)
{
  for (auto &attribute : bke::retrieve_attributes_for_transfer(
           src_attributes,
           dst_attributes,
           {bke::AttrDomain::Point,
            bke::AttrDomain::Edge,
            bke::AttrDomain::Face,
            bke::AttrDomain::Corner},
           bke::attribute_filter_with_skip_ref(
               attribute_filter, {"id", ".corner_vert", ".corner_edge", ".edge_verts"})))
  {
    switch (attribute.meta_data.domain) {
      case AttrDomain::Point:
        array_utils::gather(attribute.src, vert_mapping, attribute.dst.span);
        break;
      case AttrDomain::Edge:
        array_utils::gather(attribute.src, edge_mapping, attribute.dst.span);
        break;
      case AttrDomain::Face:
        array_utils::gather_to_groups(offsets, selection, attribute.src, attribute.dst.span);
        break;
      case AttrDomain::Corner:
        array_utils::gather(attribute.src, loop_mapping, attribute.dst.span);
        break;
      default:
        BLI_assert_unreachable();
        break;
    }
    attribute.dst.finish();
  }
}

/**
 * Copy the stable ids to the first duplicate and create new ids based on a hash of the original id
 * and the duplicate number. This function is used for points when duplicating the face domain.
 *
 * This function could be threaded in the future, but since it is only 1 attribute and the
 * `face->edge->vert` mapping would mean creating a 1/1 mapping to allow for it, is it worth it?
 */
static void copy_stable_id_faces(const Mesh &mesh,
                                 const IndexMask &selection,
                                 const OffsetIndices<int> face_offsets,
                                 const Span<int> vert_mapping,
                                 const bke::AttributeAccessor src_attributes,
                                 bke::MutableAttributeAccessor dst_attributes)
{
  GAttributeReader src_attribute = src_attributes.lookup("id");
  if (!src_attribute) {
    return;
  }
  if (src_attribute.domain != AttrDomain::Point) {
    return;
  }
  if (!src_attribute.varray.type().is<int>()) {
    return;
  }
  SpanAttributeWriter dst_attribute = dst_attributes.ensure_for_write_only_span<int>(
      "id", AttrDomain::Point);

  VArraySpan<int> src{src_attribute.varray.typed<int>()};
  MutableSpan<int> dst = dst_attribute.span;

  const OffsetIndices faces = mesh.faces();
  int loop_index = 0;
  for (const int i_face : selection.index_range()) {
    const IndexRange range = face_offsets[i_face];
    if (range.is_empty()) {
      continue;
    }
    const IndexRange source = faces[i_face];
    for ([[maybe_unused]] const int i_duplicate : IndexRange(range.size())) {
      for ([[maybe_unused]] const int i_loops : IndexRange(source.size())) {
        if (i_duplicate == 0) {
          dst[loop_index] = src[vert_mapping[loop_index]];
        }
        else {
          dst[loop_index] = noise::hash(src[vert_mapping[loop_index]], i_duplicate);
        }
        loop_index++;
      }
    }
  }

  dst_attribute.finish();
}

static void duplicate_faces(GeometrySet &geometry_set,
                            const Field<int> &count_field,
                            const Field<bool> &selection_field,
                            const IndexAttributes &attribute_outputs,
                            const AttributeFilter &attribute_filter)
{
  if (!geometry_set.has_mesh()) {
    geometry_set.clear();
    return;
  }
  geometry_set.keep_only({GeometryComponent::Type::Mesh, GeometryComponent::Type::Edit});

  const Mesh &mesh = *geometry_set.get_mesh();
  const OffsetIndices faces = mesh.faces();
  const Span<int> corner_verts = mesh.corner_verts();
  const Span<int> corner_edges = mesh.corner_edges();

  const bke::MeshFieldContext field_context{mesh, AttrDomain::Face};
  FieldEvaluator evaluator(field_context, faces.size());
  evaluator.add(count_field);
  evaluator.set_selection(selection_field);
  evaluator.evaluate();
  const IndexMask selection = evaluator.get_evaluated_selection_as_mask();
  const VArray<int> counts = evaluator.get_evaluated<int>(0);

  int total_faces = 0;
  int total_loops = 0;
  Array<int> offset_data(selection.size() + 1);
  selection.foreach_index_optimized<int>([&](const int index, const int i_selection) {
    const int count = counts[index];
    offset_data[i_selection] = total_faces;
    total_faces += count;
    total_loops += count * faces[index].size();
  });
  offset_data[selection.size()] = total_faces;

  const OffsetIndices<int> duplicates(offset_data);

  Mesh *new_mesh = BKE_mesh_new_nomain(total_loops, total_loops, total_faces, total_loops);
  BKE_mesh_copy_parameters_for_eval(new_mesh, &mesh);
  MutableSpan<int2> new_edges = new_mesh->edges_for_write();
  MutableSpan<int> new_face_offsets = new_mesh->face_offsets_for_write();
  MutableSpan<int> new_corner_verts = new_mesh->corner_verts_for_write();
  MutableSpan<int> new_corner_edges = new_mesh->corner_edges_for_write();

  Array<int> vert_mapping(new_mesh->verts_num);
  Array<int> edge_mapping(new_edges.size());
  Array<int> loop_mapping(total_loops);

  int face_index = 0;
  int loop_index = 0;
  selection.foreach_index_optimized<int>([&](const int index, const int i_selection) {
    const IndexRange face_range = duplicates[i_selection];
    const IndexRange source = faces[index];
    for ([[maybe_unused]] const int i_duplicate : face_range.index_range()) {
      new_face_offsets[face_index] = loop_index;
      for (const int src_corner : source) {
        loop_mapping[loop_index] = src_corner;
        vert_mapping[loop_index] = corner_verts[src_corner];
        edge_mapping[loop_index] = corner_edges[src_corner];
        new_edges[loop_index][0] = loop_index;
        if (src_corner != source.last()) {
          new_edges[loop_index][1] = loop_index + 1;
        }
        else {
          new_edges[loop_index][1] = new_face_offsets[face_index];
        }
        loop_index++;
      }
      face_index++;
    }
  });
  array_utils::fill_index_range<int>(new_corner_verts);
  array_utils::fill_index_range<int>(new_corner_edges);

  new_mesh->tag_loose_verts_none();
  new_mesh->tag_loose_edges_none();
  new_mesh->tag_overlapping_none();

  copy_face_attributes_without_id(edge_mapping,
                                  vert_mapping,
                                  loop_mapping,
                                  duplicates,
                                  selection,
                                  attribute_filter,
                                  mesh.attributes(),
                                  new_mesh->attributes_for_write());

  if (CustomData_has_layer(&mesh.vert_data, CD_ORIGINDEX)) {
    const Span src(static_cast<const int *>(CustomData_get_layer(&mesh.vert_data, CD_ORIGINDEX)),
                   mesh.verts_num);
    MutableSpan dst(static_cast<int *>(CustomData_add_layer(
                        &new_mesh->vert_data, CD_ORIGINDEX, CD_CONSTRUCT, new_mesh->verts_num)),
                    new_mesh->verts_num);
    array_utils::gather(src, vert_mapping.as_span(), dst);
  }

  if (CustomData_has_layer(&mesh.edge_data, CD_ORIGINDEX)) {
    const Span src(static_cast<const int *>(CustomData_get_layer(&mesh.edge_data, CD_ORIGINDEX)),
                   mesh.edges_num);
    MutableSpan dst(static_cast<int *>(CustomData_add_layer(
                        &new_mesh->edge_data, CD_ORIGINDEX, CD_CONSTRUCT, new_mesh->edges_num)),
                    new_mesh->edges_num);
    array_utils::gather(src, edge_mapping.as_span(), dst);
  }

  if (CustomData_has_layer(&mesh.face_data, CD_ORIGINDEX)) {
    const Span src(static_cast<const int *>(CustomData_get_layer(&mesh.face_data, CD_ORIGINDEX)),
                   mesh.faces_num);
    MutableSpan dst(static_cast<int *>(CustomData_add_layer(
                        &new_mesh->face_data, CD_ORIGINDEX, CD_CONSTRUCT, new_mesh->faces_num)),
                    new_mesh->faces_num);
    array_utils::gather_to_groups(duplicates, selection, src, dst);
  }

  copy_stable_id_faces(mesh,
                       selection,
                       duplicates,
                       vert_mapping,
                       mesh.attributes(),
                       new_mesh->attributes_for_write());

  if (attribute_outputs.duplicate_index) {
    create_duplicate_index_attribute(new_mesh->attributes_for_write(),
                                     AttrDomain::Face,
                                     selection,
                                     attribute_outputs,
                                     duplicates);
  }

  geometry_set.replace_mesh(new_mesh);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Duplicate Edges
 * \{ */

/**
 * Copies the attributes for edge duplicates. If copying the edge domain, the attributes are
 * copied with an offset fill, for point domain a mapping is used.
 */
static void copy_edge_attributes_without_id(const Span<int> point_mapping,
                                            const OffsetIndices<int> offsets,
                                            const IndexMask &selection,
                                            const AttributeFilter &attribute_filter,
                                            const bke::AttributeAccessor src_attributes,
                                            bke::MutableAttributeAccessor dst_attributes)
{
  for (auto &attribute : bke::retrieve_attributes_for_transfer(
           src_attributes,
           dst_attributes,
           {bke::AttrDomain::Point, bke::AttrDomain::Edge},
           bke::attribute_filter_with_skip_ref(attribute_filter, {"id", ".edge_verts"})))
  {
    switch (attribute.meta_data.domain) {
      case AttrDomain::Edge:
        array_utils::gather_to_groups(offsets, selection, attribute.src, attribute.dst.span);
        break;
      case AttrDomain::Point:
        array_utils::gather(attribute.src, point_mapping, attribute.dst.span);
        break;
      default:
        BLI_assert_unreachable();
        break;
    }
    attribute.dst.finish();
  }
}

/**
 * Copy attributes from domains that are not represented by the output topology to the domain of
 * the duplicated elements. The source attributes are adapted before gathering, so their values
 * are interpolated in the same way as for field evaluation.
 */
static void copy_attributes_from_other_domains(const bke::AttributeAccessor src_attributes,
                                               const AttrDomain domain,
                                               const Span<AttrDomain> copied_domains,
                                               const OffsetIndices<int> offsets,
                                               const IndexMask &selection,
                                               const AttributeFilter &attribute_filter,
                                               bke::MutableAttributeAccessor dst_attributes)
{
  src_attributes.foreach_attribute([&](const bke::AttributeIter &iter) {
    if (copied_domains.contains(iter.domain)) {
      return;
    }
    if (dst_attributes.contains(iter.name)) {
      return;
    }
    if (iter.is_builtin || bke::mesh::is_uv_map({iter.domain, iter.data_type}) ||
        iter.name == "id" || iter.data_type == bke::AttrType::String ||
        attribute_filter.allow_skip(iter.name))
    {
      return;
    }
    if (ELEM(iter.name,
             ".corner_vert",
             ".corner_edge",
             ".edge_verts",
             ".select_edge",
             ".select_poly",
             ".hide_edge",
             ".hide_poly",
             ".sculpt_face_set",
             "custom_normal"))
    {
      return;
    }

    const bke::GAttributeReader src = iter.get(domain);
    if (!src) {
      return;
    }
    const CommonVArrayInfo info = src.varray.common_info();
    if (info.type == CommonVArrayInfo::Type::Single) {
      const CPPType &type = src.varray.type();
      const bke::AttributeInitValue init(GPointer(type, info.data));
      dst_attributes.add(iter.name, domain, iter.data_type, init);
      return;
    }

    GSpanAttributeWriter dst = dst_attributes.lookup_or_add_for_write_only_span(
        iter.name, domain, iter.data_type);
    if (!dst) {
      return;
    }
    const GVArraySpan src_span = src.varray;
    array_utils::gather_to_groups(offsets, selection, src_span, dst.span);
    dst.finish();
  });
}

/**
 * Copy the stable ids to the first duplicate and create new ids based on a hash of the original id
 * and the duplicate number. This function is used for points when duplicating the edge domain.
 */
static void copy_stable_id_edges(const Mesh &mesh,
                                 const IndexMask &selection,
                                 const OffsetIndices<int> offsets,
                                 const bke::AttributeAccessor src_attributes,
                                 bke::MutableAttributeAccessor dst_attributes)
{
  GAttributeReader src_attribute = src_attributes.lookup("id");
  if (!src_attribute) {
    return;
  }
  if (src_attribute.domain != AttrDomain::Point) {
    return;
  }
  if (!src_attribute.varray.type().is<int>()) {
    return;
  }
  SpanAttributeWriter dst_attribute = dst_attributes.ensure_for_write_only_span<int>(
      "id", AttrDomain::Point);

  const Span<int2> edges = mesh.edges();

  VArraySpan<int> src{src_attribute.varray.typed<int>()};
  MutableSpan<int> dst = dst_attribute.span;
  selection.foreach_index(
      [&](const int64_t index, const int64_t i_selection) {
        const IndexRange edge_range = offsets[i_selection];
        if (edge_range.is_empty()) {
          return;
        }
        const int2 &edge = edges[index];
        const IndexRange vert_range = {edge_range.start() * 2, edge_range.size() * 2};

        dst[vert_range[0]] = src[edge[0]];
        dst[vert_range[1]] = src[edge[1]];
        for (const int i_duplicate : IndexRange(1, edge_range.size() - 1)) {
          dst[vert_range[i_duplicate * 2]] = noise::hash(src[edge[0]], i_duplicate);
          dst[vert_range[i_duplicate * 2 + 1]] = noise::hash(src[edge[1]], i_duplicate);
        }
      },
      exec_mode::grain_size(1024));
  dst_attribute.finish();
}

static void duplicate_edges(GeometrySet &geometry_set,
                            const Field<int> &count_field,
                            const Field<bool> &selection_field,
                            const IndexAttributes &attribute_outputs,
                            const AttributeFilter &attribute_filter)
{
  if (!geometry_set.has_mesh()) {
    geometry_set.clear();
    return;
  };
  const Mesh &mesh = *geometry_set.get_mesh();
  const Span<int2> edges = mesh.edges();

  const bke::MeshFieldContext field_context{mesh, AttrDomain::Edge};
  FieldEvaluator evaluator{field_context, edges.size()};
  evaluator.add(count_field);
  evaluator.set_selection(selection_field);
  evaluator.evaluate();
  const VArray<int> counts = evaluator.get_evaluated<int>(0);
  const IndexMask selection = evaluator.get_evaluated_selection_as_mask();

  Array<int> offset_data;
  const OffsetIndices<int> duplicates = accumulate_counts_to_offsets(
      selection, counts, offset_data);
  const int output_edges_num = duplicates.total_size();

  Mesh *new_mesh = BKE_mesh_new_nomain(output_edges_num * 2, output_edges_num, 0, 0);
  BKE_mesh_copy_parameters_for_eval(new_mesh, &mesh);
  MutableSpan<int2> new_edges = new_mesh->edges_for_write();

  Array<int> vert_orig_indices(output_edges_num * 2);
  selection.foreach_index(
      [&](const int64_t index, const int64_t i_selection) {
        const int2 &edge = edges[index];
        const IndexRange edge_range = duplicates[i_selection];
        const IndexRange vert_range(edge_range.start() * 2, edge_range.size() * 2);

        for (const int i_duplicate : IndexRange(edge_range.size())) {
          vert_orig_indices[vert_range[i_duplicate * 2]] = edge[0];
          vert_orig_indices[vert_range[i_duplicate * 2 + 1]] = edge[1];
        }
      },
      exec_mode::grain_size(1024));

  threading::parallel_for(selection.index_range(), 1024, [&](IndexRange range) {
    for (const int i_selection : range) {
      const IndexRange edge_range = duplicates[i_selection];
      const IndexRange vert_range(edge_range.start() * 2, edge_range.size() * 2);
      for (const int i_duplicate : IndexRange(edge_range.size())) {
        int2 &new_edge = new_edges[edge_range[i_duplicate]];
        new_edge[0] = vert_range[i_duplicate * 2];
        new_edge[1] = vert_range[i_duplicate * 2] + 1;
      }
    }
  });

  copy_edge_attributes_without_id(vert_orig_indices,
                                  duplicates,
                                  selection,
                                  attribute_filter,
                                  mesh.attributes(),
                                  new_mesh->attributes_for_write());

  copy_attributes_from_other_domains(mesh.attributes(),
                                     AttrDomain::Edge,
                                     {AttrDomain::Point, AttrDomain::Edge},
                                     duplicates,
                                     selection,
                                     attribute_filter,
                                     new_mesh->attributes_for_write());

  if (CustomData_has_layer(&mesh.vert_data, CD_ORIGINDEX)) {
    const Span src(static_cast<const int *>(CustomData_get_layer(&mesh.vert_data, CD_ORIGINDEX)),
                   mesh.verts_num);
    MutableSpan dst(static_cast<int *>(CustomData_add_layer(
                        &new_mesh->vert_data, CD_ORIGINDEX, CD_CONSTRUCT, new_mesh->verts_num)),
                    new_mesh->verts_num);
    array_utils::gather(src, vert_orig_indices.as_span(), dst);
  }

  if (CustomData_has_layer(&mesh.edge_data, CD_ORIGINDEX)) {
    const Span src(static_cast<const int *>(CustomData_get_layer(&mesh.edge_data, CD_ORIGINDEX)),
                   mesh.edges_num);
    MutableSpan dst(static_cast<int *>(CustomData_add_layer(
                        &new_mesh->edge_data, CD_ORIGINDEX, CD_CONSTRUCT, new_mesh->edges_num)),
                    new_mesh->edges_num);
    array_utils::gather_to_groups(duplicates, selection, src, dst);
  }

  copy_stable_id_edges(
      mesh, selection, duplicates, mesh.attributes(), new_mesh->attributes_for_write());

  if (attribute_outputs.duplicate_index) {
    create_duplicate_index_attribute(new_mesh->attributes_for_write(),
                                     AttrDomain::Edge,
                                     selection,
                                     attribute_outputs,
                                     duplicates);
  }

  new_mesh->tag_overlapping_none();

  geometry_set.replace_mesh(new_mesh);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Duplicate Points (Curves)
 * \{ */

static bke::CurvesGeometry duplicate_points_CurvesGeometry(
    const bke::CurvesGeometry &src_curves,
    const FieldContext &field_context,
    const Field<int> &count_field,
    const Field<bool> &selection_field,
    const IndexAttributes &attribute_outputs,
    const AttributeFilter &attribute_filter)
{
  if (src_curves.is_empty()) {
    return {};
  }

  FieldEvaluator evaluator{field_context, src_curves.points_num()};
  evaluator.add(count_field);
  evaluator.set_selection(selection_field);
  evaluator.evaluate();
  const VArray<int> counts = evaluator.get_evaluated<int>(0);
  const IndexMask selection = evaluator.get_evaluated_selection_as_mask();

  Array<int> offset_data;
  const OffsetIndices<int> duplicates = accumulate_counts_to_offsets(
      selection, counts, offset_data);
  const int dst_num = duplicates.total_size();

  const OffsetIndices points_by_curve = src_curves.points_by_curve();

  bke::CurvesGeometry new_curves{dst_num, dst_num};
  offset_indices::fill_constant_group_size(1, 0, new_curves.offsets_for_write());

  bke::gather_attributes_to_groups(src_curves.attributes(),
                                   AttrDomain::Point,
                                   AttrDomain::Point,
                                   attribute_filter,
                                   duplicates,
                                   selection,
                                   new_curves.attributes_for_write());

  /* Every result point is its own curve. The duplicates of each source curve's selected points are
   * contiguous, so each source curve's value is copied to a single range of result curves. */
  Array<int> dst_curve_offset_data(src_curves.curves_num() + 1);
  threading::parallel_for(src_curves.curves_range(), 1024, [&](const IndexRange range) {
    for (const int curve : range) {
      const auto first_selected = selection.find_larger_equal(points_by_curve[curve].start());
      const int64_t pos = first_selected ? selection.iterator_to_index(*first_selected) :
                                           selection.size();
      dst_curve_offset_data[curve] = offset_data[pos];
    }
  });
  dst_curve_offset_data.last() = dst_num;
  bke::gather_attributes_to_groups(src_curves.attributes(),
                                   AttrDomain::Curve,
                                   AttrDomain::Curve,
                                   bke::attribute_filter_with_skip_ref(attribute_filter, {"id"}),
                                   OffsetIndices<int>(dst_curve_offset_data),
                                   src_curves.curves_range(),
                                   new_curves.attributes_for_write());

  copy_stable_id_point(duplicates, src_curves.attributes(), new_curves.attributes_for_write());

  if (attribute_outputs.duplicate_index) {
    create_duplicate_index_attribute(new_curves.attributes_for_write(),
                                     AttrDomain::Point,
                                     selection,
                                     attribute_outputs,
                                     duplicates);
  }

  return new_curves;
}

static void duplicate_points_curve(GeometrySet &geometry_set,
                                   const Field<int> &count_field,
                                   const Field<bool> &selection_field,
                                   const IndexAttributes &attribute_outputs,
                                   const AttributeFilter &attribute_filter)
{
  const Curves &src_curves_id = *geometry_set.get_curves();
  const bke::CurvesGeometry &src_curves = src_curves_id.geometry.wrap();

  const bke::CurvesFieldContext field_context{src_curves_id, AttrDomain::Point};
  bke::CurvesGeometry new_curves = duplicate_points_CurvesGeometry(src_curves,
                                                                   field_context,
                                                                   count_field,
                                                                   selection_field,
                                                                   attribute_outputs,
                                                                   attribute_filter);

  Curves *new_curves_id = bke::curves_new_nomain(std::move(new_curves));
  bke::curves_copy_parameters(src_curves_id, *new_curves_id);
  geometry_set.replace_curves(new_curves_id);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Duplicate Points (Grease Pencil)
 * \{ */

static void duplicate_points_grease_pencil(GeometrySet &geometry_set,
                                           const Field<int> &count_field,
                                           const Field<bool> &selection_field,
                                           const IndexAttributes &attribute_outputs,
                                           const AttributeFilter &attribute_filter)
{
  using namespace bke::greasepencil;
  GreasePencil &grease_pencil = *geometry_set.get_grease_pencil_for_write();
  threading::parallel_for(
      grease_pencil.layers().index_range(), 16, [&](const IndexRange layers_range) {
        for (const int layer_i : layers_range) {
          Layer &layer = grease_pencil.layer(layer_i);
          Drawing *drawing = grease_pencil.get_eval_drawing(layer);
          if (!drawing) {
            continue;
          }
          bke::CurvesGeometry &curves = drawing->strokes_for_write();
          const bke::GreasePencilLayerFieldContext field_context{
              grease_pencil, AttrDomain::Point, layer_i};
          curves = duplicate_points_CurvesGeometry(curves,
                                                   field_context,
                                                   count_field,
                                                   selection_field,
                                                   attribute_outputs,
                                                   attribute_filter);
          drawing->tag_topology_changed();
        }
      });
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Duplicate Points (Mesh)
 * \{ */

static void duplicate_points_mesh(GeometrySet &geometry_set,
                                  const Field<int> &count_field,
                                  const Field<bool> &selection_field,
                                  const IndexAttributes &attribute_outputs,
                                  const AttributeFilter &attribute_filter)
{
  const Mesh &mesh = *geometry_set.get_mesh();

  const bke::MeshFieldContext field_context{mesh, AttrDomain::Point};
  FieldEvaluator evaluator{field_context, mesh.verts_num};
  evaluator.add(count_field);
  evaluator.set_selection(selection_field);
  evaluator.evaluate();
  const VArray<int> counts = evaluator.get_evaluated<int>(0);
  const IndexMask selection = evaluator.get_evaluated_selection_as_mask();

  Array<int> offset_data;
  const OffsetIndices<int> duplicates = accumulate_counts_to_offsets(
      selection, counts, offset_data);

  Mesh *new_mesh = BKE_mesh_new_nomain(duplicates.total_size(), 0, 0, 0);
  BKE_mesh_copy_parameters_for_eval(new_mesh, &mesh);

  bke::gather_attributes_to_groups(mesh.attributes(),
                                   AttrDomain::Point,
                                   AttrDomain::Point,
                                   bke::attribute_filter_with_skip_ref(attribute_filter, {"id"}),
                                   duplicates,
                                   selection,
                                   new_mesh->attributes_for_write());

  copy_attributes_from_other_domains(mesh.attributes(),
                                     AttrDomain::Point,
                                     {AttrDomain::Point},
                                     duplicates,
                                     selection,
                                     attribute_filter,
                                     new_mesh->attributes_for_write());

  copy_stable_id_point(duplicates, mesh.attributes(), new_mesh->attributes_for_write());

  if (attribute_outputs.duplicate_index) {
    create_duplicate_index_attribute(new_mesh->attributes_for_write(),
                                     AttrDomain::Point,
                                     selection,
                                     attribute_outputs,
                                     duplicates);
  }

  if (CustomData_has_layer(&mesh.vert_data, CD_ORIGINDEX)) {
    const Span src(static_cast<const int *>(CustomData_get_layer(&mesh.vert_data, CD_ORIGINDEX)),
                   mesh.verts_num);
    MutableSpan dst(static_cast<int *>(CustomData_add_layer(
                        &new_mesh->vert_data, CD_ORIGINDEX, CD_CONSTRUCT, new_mesh->verts_num)),
                    new_mesh->verts_num);
    array_utils::gather_to_groups(duplicates, selection, src, dst);
  }

  new_mesh->tag_overlapping_none();

  geometry_set.replace_mesh(new_mesh);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Duplicate Points (Point Cloud)
 * \{ */

static void duplicate_points_pointcloud(GeometrySet &geometry_set,
                                        const Field<int> &count_field,
                                        const Field<bool> &selection_field,
                                        const IndexAttributes &attribute_outputs,
                                        const AttributeFilter &attribute_filter)
{
  const PointCloud &src_points = *geometry_set.get_pointcloud();

  const bke::PointCloudFieldContext field_context{src_points};
  FieldEvaluator evaluator{field_context, src_points.totpoint};
  evaluator.add(count_field);
  evaluator.set_selection(selection_field);
  evaluator.evaluate();
  const VArray<int> counts = evaluator.get_evaluated<int>(0);
  const IndexMask selection = evaluator.get_evaluated_selection_as_mask();

  Array<int> offset_data;
  const OffsetIndices<int> duplicates = accumulate_counts_to_offsets(
      selection, counts, offset_data);

  PointCloud *pointcloud = BKE_pointcloud_new_nomain(src_points.type, duplicates.total_size());

  bke::gather_attributes_to_groups(src_points.attributes(),
                                   AttrDomain::Point,
                                   AttrDomain::Point,
                                   bke::attribute_filter_with_skip_ref(attribute_filter, {"id"}),
                                   duplicates,
                                   selection,
                                   pointcloud->attributes_for_write());

  copy_stable_id_point(duplicates, src_points.attributes(), pointcloud->attributes_for_write());

  if (attribute_outputs.duplicate_index) {
    create_duplicate_index_attribute(pointcloud->attributes_for_write(),
                                     AttrDomain::Point,
                                     selection,
                                     attribute_outputs,
                                     duplicates);
  }
  geometry_set.replace_pointcloud(pointcloud);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Duplicate Points
 * \{ */

static void duplicate_points(GeometrySet &geometry_set,
                             const Field<int> &count_field,
                             const Field<bool> &selection_field,
                             const IndexAttributes &attribute_outputs,
                             const AttributeFilter &attribute_filter)
{
  Vector<GeometryComponent::Type> component_types = geometry_set.gather_component_types(true,
                                                                                        true);
  for (const GeometryComponent::Type component_type : component_types) {
    switch (component_type) {
      case GeometryComponent::Type::PointCloud:
        if (geometry_set.has_pointcloud()) {
          duplicate_points_pointcloud(
              geometry_set, count_field, selection_field, attribute_outputs, attribute_filter);
        }
        break;
      case GeometryComponent::Type::Mesh:
        if (geometry_set.has_mesh()) {
          duplicate_points_mesh(
              geometry_set, count_field, selection_field, attribute_outputs, attribute_filter);
        }
        break;
      case GeometryComponent::Type::Curve:
        if (geometry_set.has_curves()) {
          duplicate_points_curve(
              geometry_set, count_field, selection_field, attribute_outputs, attribute_filter);
        }
        break;
      case GeometryComponent::Type::GreasePencil: {
        if (geometry_set.has_grease_pencil()) {
          duplicate_points_grease_pencil(
              geometry_set, count_field, selection_field, attribute_outputs, attribute_filter);
        }
        break;
      }
      default:
        break;
    }
  }
  component_types.append(GeometryComponent::Type::Edit);
  geometry_set.keep_only(component_types);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Duplicate Layers
 * \{ */

static void duplicate_layers(GeometrySet &geometry_set,
                             const Field<int> &count_field,
                             const Field<bool> &selection_field,
                             const IndexAttributes &attribute_outputs,
                             const AttributeFilter &attribute_filter)
{
  using namespace bke::greasepencil;
  if (!geometry_set.has_grease_pencil()) {
    geometry_set.clear();
    return;
  }
  geometry_set.keep_only({GeometryComponent::Type::GreasePencil, GeometryComponent::Type::Edit});
  GeometryComponentEditData::remember_deformed_positions_if_necessary(geometry_set);
  const GreasePencil &src_grease_pencil = *geometry_set.get_grease_pencil();

  bke::GreasePencilFieldContext field_context{src_grease_pencil};
  FieldEvaluator evaluator{field_context, src_grease_pencil.layers().size()};
  evaluator.add(count_field);
  evaluator.set_selection(selection_field);
  evaluator.evaluate();
  const IndexMask selection = evaluator.get_evaluated_selection_as_mask();
  const VArray<int> counts = evaluator.get_evaluated<int>(0);

  Array<int> offset_data;
  const OffsetIndices<int> duplicates = accumulate_counts_to_offsets(
      selection, counts, offset_data);
  const int new_layers_num = duplicates.total_size();
  if (new_layers_num == 0) {
    geometry_set.clear();
    return;
  }

  GreasePencil *new_grease_pencil = BKE_grease_pencil_new_nomain();
  BKE_grease_pencil_copy_parameters(src_grease_pencil, *new_grease_pencil);

  new_grease_pencil->add_layers_with_empty_drawings_for_eval(new_layers_num);
  static bke::CurvesGeometry static_empty_curves;
  selection.foreach_index([&](const int src_layer_i, const int pos) {
    const IndexRange range = duplicates[pos];
    if (range.is_empty()) {
      return;
    }
    const Layer &src_layer = src_grease_pencil.layer(src_layer_i);
    const Drawing *src_drawing = src_grease_pencil.get_eval_drawing(src_layer);
    const bke::CurvesGeometry &src_curves = src_drawing ? src_drawing->strokes() :
                                                          static_empty_curves;
    const StringRefNull src_layer_name = src_layer.name();
    for (Layer *new_layer : new_grease_pencil->layers_for_write().slice(range)) {
      BKE_grease_pencil_copy_layer_parameters(src_layer, *new_layer);
      new_layer->set_name(src_layer_name);
      Drawing *new_drawing = new_grease_pencil->get_eval_drawing(*new_layer);
      new_drawing->strokes_for_write() = src_curves;
    }
  });

  bke::gather_attributes_to_groups(src_grease_pencil.attributes(),
                                   AttrDomain::Layer,
                                   AttrDomain::Layer,
                                   attribute_filter,
                                   duplicates,
                                   selection,
                                   new_grease_pencil->attributes_for_write());

  if (attribute_outputs.duplicate_index) {
    create_duplicate_index_attribute(new_grease_pencil->attributes_for_write(),
                                     AttrDomain::Layer,
                                     selection,
                                     attribute_outputs,
                                     duplicates);
  }

  geometry_set.replace_grease_pencil(new_grease_pencil);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Duplicate Instances
 * \{ */

static void duplicate_instances(GeometrySet &geometry_set,
                                const Field<int> &count_field,
                                const Field<bool> &selection_field,
                                const IndexAttributes &attribute_outputs,
                                const AttributeFilter &attribute_filter)
{
  if (!geometry_set.has_instances()) {
    geometry_set.clear();
    return;
  }

  const bke::Instances &src_instances = *geometry_set.get_instances();

  bke::InstancesFieldContext field_context{src_instances};
  FieldEvaluator evaluator{field_context, src_instances.instances_num()};
  evaluator.add(count_field);
  evaluator.set_selection(selection_field);
  evaluator.evaluate();
  IndexMask selection = evaluator.get_evaluated_selection_as_mask();
  const VArray<int> counts = evaluator.get_evaluated<int>(0);

  Array<int> offset_data;
  const OffsetIndices<int> duplicates = accumulate_counts_to_offsets(
      selection, counts, offset_data);
  if (duplicates.total_size() == 0) {
    geometry_set.clear();
    return;
  }

  const Span<bke::InstanceReference> src_references = src_instances.references();
  const Span<int> src_handles = src_instances.reference_handles();

  auto dst_instances = std::make_unique<bke::Instances>(duplicates.total_size());

  MutableSpan<int> handles = dst_instances->reference_handles_for_write();
  selection.foreach_index([&](const int i_src, const int i_dst) {
    const IndexRange range = duplicates[i_dst];
    if (range.is_empty()) {
      return;
    }
    const int old_handle = src_handles[i_src];
    const bke::InstanceReference reference = src_references[old_handle];
    const int new_handle = dst_instances->add_reference(reference);
    handles.slice(range).fill(new_handle);
  });

  bke::gather_attributes_to_groups(
      src_instances.attributes(),
      AttrDomain::Instance,
      AttrDomain::Instance,
      bke::attribute_filter_with_skip_ref(attribute_filter, {"id", ".reference_index"}),
      duplicates,
      selection,
      dst_instances->attributes_for_write());

  if (attribute_outputs.duplicate_index) {
    create_duplicate_index_attribute(dst_instances->attributes_for_write(),
                                     AttrDomain::Instance,
                                     selection,
                                     attribute_outputs,
                                     duplicates);
  }

  geometry_set = GeometrySet::from_instances(std::move(dst_instances));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Entry Point
 * \{ */

static void node_geo_exec(GeoNodeExecParams params)
{
  GeometrySet geometry_set = params.extract_input<GeometrySet>("Geometry"_ustr);

  const NodeGeometryDuplicateElements &storage = node_storage(params.node());
  const AttrDomain duplicate_domain = AttrDomain(storage.domain);

  const Field<int> count_field(
      FieldOperation::from(fn::multi_function::registry::lookup("max(int, int)"_ustr),
                           {fn::Field<int>(0), params.extract_input<Field<int>>("Amount"_ustr)}));

  Field<bool> selection_field = params.extract_input<Field<bool>>("Selection"_ustr);
  IndexAttributes attribute_outputs;
  attribute_outputs.duplicate_index = params.get_output_anonymous_attribute_id_if_needed(
      "Duplicate Index"_ustr);

  const NodeAttributeFilter &attribute_filter = params.get_attribute_filter("Geometry"_ustr);

  if (duplicate_domain == AttrDomain::Instance) {
    duplicate_instances(
        geometry_set, count_field, selection_field, attribute_outputs, attribute_filter);
  }
  else {
    geometry::foreach_real_geometry(geometry_set, [&](GeometrySet &geometry_set) {
      switch (duplicate_domain) {
        case AttrDomain::Curve:
          duplicate_curves(
              geometry_set, count_field, selection_field, attribute_outputs, attribute_filter);
          break;
        case AttrDomain::Face:
          duplicate_faces(
              geometry_set, count_field, selection_field, attribute_outputs, attribute_filter);
          break;
        case AttrDomain::Edge:
          duplicate_edges(
              geometry_set, count_field, selection_field, attribute_outputs, attribute_filter);
          break;
        case AttrDomain::Point:
          duplicate_points(
              geometry_set, count_field, selection_field, attribute_outputs, attribute_filter);
          break;
        case AttrDomain::Layer:
          duplicate_layers(
              geometry_set, count_field, selection_field, attribute_outputs, attribute_filter);
          break;
        default:
          BLI_assert_unreachable();
          break;
      }
    });
  }

  if (geometry_set.is_empty()) {
    params.set_default_remaining_outputs();
    return;
  }

  params.set_output("Geometry"_ustr, std::move(geometry_set));
}

/** \} */

static void node_rna(StructRNA *srna)
{
  static const EnumPropertyItem domain_items[] = {
      {int(AttrDomain::Point), "POINT", 0, "Point", ""},
      {int(AttrDomain::Edge), "EDGE", 0, "Edge", ""},
      {int(AttrDomain::Face), "FACE", 0, "Face", ""},
      {int(AttrDomain::Curve), "SPLINE", 0, "Spline", ""},
      {int(AttrDomain::Layer), "LAYER", 0, "Layer", ""},
      {int(AttrDomain::Instance), "INSTANCE", 0, "Instance", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  RNA_def_node_enum(srna,
                    "domain",
                    "Domain",
                    "Which domain to duplicate",
                    domain_items,
                    NOD_storage_enum_accessors(domain),
                    int(AttrDomain::Point),
                    nullptr,
                    true);
}

static void node_register()
{
  static bke::bNodeType ntype;
  geo_node_type_base(&ntype, "GeometryNodeDuplicateElements"_ustr, GEO_NODE_DUPLICATE_ELEMENTS);
  ntype.ui_name = "Duplicate Elements";
  ntype.ui_description = "Generate an arbitrary number copies of each selected input element";
  ntype.enum_name_legacy = "DUPLICATE_ELEMENTS";
  ntype.nclass = NODE_CLASS_GEOMETRY;
  bke::node_type_storage(ntype,
                         "NodeGeometryDuplicateElements",
                         node_free_standard_storage<NodeGeometryDuplicateElements>,
                         node_copy_standard_storage<NodeGeometryDuplicateElements>);

  ntype.initfunc = node_init;
  ntype.draw_buttons = node_layout;
  ntype.geometry_node_execute = node_geo_exec;
  ntype.declare = node_declare;
  bke::node_register_type(ntype);

  node_rna(ntype.rna_ext.srna);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_duplicate_elements_cc
