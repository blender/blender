/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_math_matrix.hh"

#include "DNA_pointcloud_types.h"

#include "BKE_customdata.hh"
#include "BKE_grease_pencil.hh"
#include "BKE_instances.hh"
#include "BKE_pointcloud.hh"

#include "GEO_foreach_geometry.hh"
#include "GEO_join_geometries.hh"
#include "GEO_resample_curves.hh"

#include "NOD_rna_define.hh"

#include "UI_interface_layout.hh"
#include "UI_resources.hh"

#include "node_geometry_util.hh"

namespace blender::nodes::node_geo_curve_to_points_cc {

NODE_STORAGE_FUNCS(NodeGeometryCurveToPoints)

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Geometry>("Curve"_ustr)
      .supported_type({GeometryComponent::Type::Curve, GeometryComponent::Type::GreasePencil})
      .description("Curves to convert to points");
  auto &count = b.add_input<decl::Int>("Count"_ustr)
                    .default_value(10)
                    .min(2)
                    .max(100000)
                    .evaluated_geometry_field()
                    .make_available([](bNode &node) {
                      node_storage(node).mode = GEO_NODE_CURVE_RESAMPLE_COUNT;
                    });
  auto &length = b.add_input<decl::Float>("Length"_ustr)
                     .default_value(0.1f)
                     .min(0.001f)
                     .subtype(PROP_DISTANCE)
                     .evaluated_geometry_field()
                     .make_available([](bNode &node) {
                       node_storage(node).mode = GEO_NODE_CURVE_RESAMPLE_LENGTH;
                     });
  b.add_output<decl::Geometry>("Points"_ustr).propagate_all_geometry();
  b.add_output<decl::Vector>("Tangent"_ustr).anonymous_attribute_output();
  b.add_output<decl::Vector>("Normal"_ustr).anonymous_attribute_output();
  b.add_output<decl::Rotation>("Rotation"_ustr).anonymous_attribute_output();

  const bNode *node = b.node_or_null();
  if (node != nullptr) {
    const NodeGeometryCurveToPoints &storage = node_storage(*node);
    const GeometryNodeCurveResampleMode mode = GeometryNodeCurveResampleMode(storage.mode);

    count.available(mode == GEO_NODE_CURVE_RESAMPLE_COUNT);
    length.available(mode == GEO_NODE_CURVE_RESAMPLE_LENGTH);
  }
}

static void node_layout(ui::Layout &layout, bContext * /*C*/, PointerRNA *ptr)
{
  layout.prop(ptr, "mode", UI_ITEM_NONE, "", ICON_NONE);
}

static void node_init(bNodeTree * /*tree*/, bNode *node)
{
  NodeGeometryCurveToPoints *data = MEM_new<NodeGeometryCurveToPoints>(__func__);

  data->mode = GEO_NODE_CURVE_RESAMPLE_COUNT;
  node->storage = data;
}

static void fill_rotation_attribute(const Span<float3> tangents,
                                    const Span<float3> normals,
                                    MutableSpan<math::Quaternion> rotations)
{
  threading::parallel_for(IndexRange(rotations.size()), 512, [&](IndexRange range) {
    for (const int i : range) {
      const float3 tangent = tangents[i];
      BLI_assert(math::is_unit(tangent));
      const float3 binormal = math::normalize(math::cross(tangent, normals[i]));
      const float3 normal = math::cross(binormal, tangent);
      rotations[i] = math::to_quaternion(float3x3{normal, binormal, tangent});
    }
  });
}

static void copy_curve_domain_attributes(const AttributeAccessor curve_attributes,
                                         const AttributeFilter &attribute_filter,
                                         MutableAttributeAccessor point_attributes)
{
  curve_attributes.foreach_attribute([&](const bke::AttributeIter &iter) {
    if (iter.is_builtin) {
      return;
    }
    if (iter.domain != AttrDomain::Curve) {
      return;
    }
    if (attribute_filter.allow_skip(iter.name)) {
      return;
    }
    if (iter.data_type == bke::AttrType::String) {
      return;
    }
    point_attributes.add(iter.name,
                         AttrDomain::Point,
                         iter.data_type,
                         bke::AttributeInitVArray(*iter.get(AttrDomain::Point)));
  });
}

static PointCloud *curves_to_points(
    const bke::CurvesGeometry &curves,
    const AttributeFilter &attribute_filter,
    const geometry::ResampleCurvesOutputAttributeIDs &resample_attributes,
    const std::optional<StringRef> &rotation_id)
{
  const AttributeAccessor curve_attributes = curves.attributes();

  PointCloud *pointcloud = bke::pointcloud_new_no_attributes(PointCloudType::Points,
                                                             curves.points_num());
  MutableAttributeAccessor point_attributes = pointcloud->attributes_for_write();

  const bke::AttributeFilterFromFunc filter = [&](const StringRef name) {
    if (ELEM(name, resample_attributes.tangent_id, resample_attributes.normal_id, rotation_id)) {
      return bke::AttributeFilter::Result::Process;
    }
    if (attribute_filter.allow_skip(name)) {
      return bke::AttributeFilter::Result::AllowSkip;
    }
    if (curve_attributes.is_builtin(name) && !point_attributes.is_builtin(name)) {
      return bke::AttributeFilter::Result::AllowSkip;
    }
    return bke::AttributeFilter::Result::Process;
  };

  bke::copy_attributes(curves.attributes(),
                       bke::AttrDomain::Point,
                       bke::AttrDomain::Point,
                       filter,
                       pointcloud->attributes_for_write());

  copy_curve_domain_attributes(curve_attributes, filter, point_attributes);

  if (rotation_id) {
    const VArraySpan tangents = *curve_attributes.lookup<float3>(*resample_attributes.tangent_id,
                                                                 AttrDomain::Point);
    const VArraySpan normals = *curve_attributes.lookup<float3>(*resample_attributes.normal_id,
                                                                AttrDomain::Point);
    if (SpanAttributeWriter rotations =
            point_attributes.lookup_or_add_for_write_only_span<math::Quaternion>(
                *rotation_id, AttrDomain::Point))
    {
      fill_rotation_attribute(tangents, normals, rotations.span);
      rotations.finish();
    }
  }

  return pointcloud;
}

static void layer_pointclouds_to_instances(const Span<PointCloud *> pointcloud_by_layer,
                                           const AttributeFilter &attribute_filter,
                                           GeometrySet &geometry)
{
  if (!pointcloud_by_layer.is_empty()) {
    auto instances = std::make_unique<bke::Instances>(pointcloud_by_layer.size());
    MutableSpan<int> handles = instances->reference_handles_for_write();
    instances->transforms_for_write().fill(float4x4::identity());
    for (const int i : pointcloud_by_layer.index_range()) {
      PointCloud *pointcloud = pointcloud_by_layer[i];
      if (!pointcloud) {
        /* Add an empty reference so the number of layers and instances match.
         * This makes it easy to reconstruct the layers afterwards and keep their
         * attributes. */
        handles[i] = instances->add_reference(bke::InstanceReference());
        continue;
      }
      GeometrySet temp_set = GeometrySet::from_pointcloud(pointcloud);
      handles[i] = instances->add_reference(bke::InstanceReference{std::move(temp_set)});
    }

    bke::copy_attributes(geometry.get_grease_pencil()->attributes(),
                         bke::AttrDomain::Layer,
                         bke::AttrDomain::Instance,
                         attribute_filter,
                         instances->attributes_for_write());
    InstancesComponent &dst_component = geometry.get_component_for_write<InstancesComponent>();
    GeometrySet new_instances = geometry::join_geometries(
        {GeometrySet::from_instances(dst_component.release()),
         GeometrySet::from_instances(std::move(instances))},
        attribute_filter);
    dst_component.replace(new_instances.get_component_for_write<InstancesComponent>().release());
  }
}

static void node_geo_exec(GeoNodeExecParams params)
{
  const NodeGeometryCurveToPoints &storage = node_storage(params.node());
  const GeometryNodeCurveResampleMode mode = GeometryNodeCurveResampleMode(storage.mode);
  GeometrySet geometry_set = params.extract_input<GeometrySet>("Curve"_ustr);

  GeometryComponentEditData::remember_deformed_positions_if_necessary(geometry_set);

  std::optional<std::string> rotation_anonymous_id =
      params.get_output_anonymous_attribute_id_if_needed("Rotation"_ustr);
  const bool need_tangent_and_normal = bool(rotation_anonymous_id);
  std::optional<std::string> tangent_anonymous_id =
      params.get_output_anonymous_attribute_id_if_needed("Tangent"_ustr, need_tangent_and_normal);
  std::optional<std::string> normal_anonymous_id =
      params.get_output_anonymous_attribute_id_if_needed("Normal"_ustr, need_tangent_and_normal);

  geometry::ResampleCurvesOutputAttributeIDs resample_attributes;
  resample_attributes.tangent_id = tangent_anonymous_id;
  resample_attributes.normal_id = normal_anonymous_id;
  const NodeAttributeFilter &attribute_filter = params.get_attribute_filter("Points"_ustr);

  switch (mode) {
    case GEO_NODE_CURVE_RESAMPLE_COUNT: {
      const Field<int> count = params.extract_input<Field<int>>("Count"_ustr);
      geometry::foreach_real_geometry(geometry_set, [&](GeometrySet &geometry) {
        if (const Curves *src_curves_id = geometry.get_curves()) {
          bke::CurvesGeometry dst_curves = geometry::resample_to_count(
              src_curves_id->geometry.wrap(),
              bke::CurvesFieldContext(*src_curves_id, AttrDomain::Curve),
              fn::Field<bool>(true),
              count,
              resample_attributes);
          PointCloud *pointcloud = curves_to_points(
              dst_curves, attribute_filter, resample_attributes, rotation_anonymous_id);
          geometry.replace_pointcloud(pointcloud);
        }
        if (const GreasePencil *grease_pencil = geometry.get_grease_pencil()) {
          Array<PointCloud *> pointcloud_by_layer(grease_pencil->layers().size(), nullptr);
          for (const int layer_index : grease_pencil->layers().index_range()) {
            const bke::greasepencil::Drawing *drawing = grease_pencil->get_eval_drawing(
                grease_pencil->layer(layer_index));
            if (drawing == nullptr) {
              continue;
            }
            bke::CurvesGeometry dst_curves = geometry::resample_to_count(
                drawing->strokes(),
                bke::GreasePencilLayerFieldContext(*grease_pencil, AttrDomain::Curve, layer_index),
                fn::Field<bool>(true),
                count,
                resample_attributes);
            pointcloud_by_layer[layer_index] = curves_to_points(
                dst_curves, attribute_filter, resample_attributes, rotation_anonymous_id);
          }
          layer_pointclouds_to_instances(pointcloud_by_layer, attribute_filter, geometry);
        }
        geometry.keep_only({bke::GeometryComponent::Type::PointCloud,
                            bke::GeometryComponent::Type::Instance,
                            bke::GeometryComponent::Type::Edit});
      });
      break;
    }
    case GEO_NODE_CURVE_RESAMPLE_LENGTH: {
      const Field<float> length = params.extract_input<Field<float>>("Length"_ustr);
      geometry::foreach_real_geometry(geometry_set, [&](GeometrySet &geometry) {
        if (const Curves *src_curves_id = geometry.get_curves()) {
          bke::CurvesGeometry dst_curves = geometry::resample_to_length(
              src_curves_id->geometry.wrap(),
              bke::CurvesFieldContext(*src_curves_id, AttrDomain::Curve),
              fn::Field<bool>(true),
              length,
              resample_attributes);
          PointCloud *pointcloud = curves_to_points(
              dst_curves, attribute_filter, resample_attributes, rotation_anonymous_id);
          geometry.replace_pointcloud(pointcloud);
        }
        if (const GreasePencil *grease_pencil = geometry.get_grease_pencil()) {
          Array<PointCloud *> pointcloud_by_layer(grease_pencil->layers().size(), nullptr);
          for (const int layer_index : grease_pencil->layers().index_range()) {
            const bke::greasepencil::Drawing *drawing = grease_pencil->get_eval_drawing(
                grease_pencil->layer(layer_index));
            if (drawing == nullptr) {
              continue;
            }
            bke::CurvesGeometry dst_curves = geometry::resample_to_length(
                drawing->strokes(),
                bke::GreasePencilLayerFieldContext(*grease_pencil, AttrDomain::Curve, layer_index),
                fn::Field<bool>(true),
                length,
                resample_attributes);
            pointcloud_by_layer[layer_index] = curves_to_points(
                dst_curves, attribute_filter, resample_attributes, rotation_anonymous_id);
          }
          layer_pointclouds_to_instances(pointcloud_by_layer, attribute_filter, geometry);
        }
        geometry.keep_only({bke::GeometryComponent::Type::PointCloud,
                            bke::GeometryComponent::Type::Instance,
                            bke::GeometryComponent::Type::Edit});
      });
      break;
    }
    case GEO_NODE_CURVE_RESAMPLE_EVALUATED: {
      geometry::foreach_real_geometry(geometry_set, [&](GeometrySet &geometry) {
        if (const Curves *src_curves_id = geometry.get_curves()) {
          bke::CurvesGeometry dst_curves = geometry::resample_to_evaluated(
              src_curves_id->geometry.wrap(),
              bke::CurvesFieldContext(*src_curves_id, AttrDomain::Curve),
              fn::Field<bool>(true),
              resample_attributes);
          PointCloud *pointcloud = curves_to_points(
              dst_curves, attribute_filter, resample_attributes, rotation_anonymous_id);
          geometry.replace_pointcloud(pointcloud);
          geometry.replace_curves(nullptr);
        }
        if (const GreasePencil *grease_pencil = geometry.get_grease_pencil()) {
          Array<PointCloud *> pointcloud_by_layer(grease_pencil->layers().size(), nullptr);
          for (const int layer_index : grease_pencil->layers().index_range()) {
            const bke::greasepencil::Drawing *drawing = grease_pencil->get_eval_drawing(
                grease_pencil->layer(layer_index));
            if (drawing == nullptr) {
              continue;
            }
            bke::CurvesGeometry dst_curves = geometry::resample_to_evaluated(
                drawing->strokes(),
                bke::GreasePencilLayerFieldContext(*grease_pencil, AttrDomain::Curve, layer_index),
                fn::Field<bool>(true),
                resample_attributes);
            pointcloud_by_layer[layer_index] = curves_to_points(
                dst_curves, attribute_filter, resample_attributes, rotation_anonymous_id);
          }
          layer_pointclouds_to_instances(pointcloud_by_layer, attribute_filter, geometry);
        }
        geometry.keep_only({bke::GeometryComponent::Type::PointCloud,
                            bke::GeometryComponent::Type::Instance,
                            bke::GeometryComponent::Type::Edit});
      });
      break;
    }
  }

  params.set_output("Points"_ustr, std::move(geometry_set));
}

static void node_rna(StructRNA *srna)
{
  static EnumPropertyItem mode_items[] = {
      {GEO_NODE_CURVE_RESAMPLE_EVALUATED,
       "EVALUATED",
       0,
       "Evaluated",
       "Create points from the curve's evaluated points, based on the resolution attribute for "
       "NURBS and Bézier splines"},
      {GEO_NODE_CURVE_RESAMPLE_COUNT,
       "COUNT",
       0,
       "Count",
       "Sample each spline by evenly distributing the specified number of points"},
      {GEO_NODE_CURVE_RESAMPLE_LENGTH,
       "LENGTH",
       0,
       "Length",
       "Sample each spline by splitting it into segments with the specified length"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  RNA_def_node_enum(srna,
                    "mode",
                    "Mode",
                    "How to generate points from the input curve",
                    mode_items,
                    NOD_storage_enum_accessors(mode),
                    GEO_NODE_CURVE_RESAMPLE_COUNT);
}

static void node_register()
{
  static bke::bNodeType ntype;

  geo_node_type_base(&ntype, "GeometryNodeCurveToPoints"_ustr, GEO_NODE_CURVE_TO_POINTS);
  ntype.ui_name = "Curve to Points";
  ntype.ui_description = "Generate a point cloud by sampling positions along curves";
  ntype.enum_name_legacy = "CURVE_TO_POINTS";
  ntype.nclass = NODE_CLASS_GEOMETRY;
  ntype.declare = node_declare;
  ntype.geometry_node_execute = node_geo_exec;
  ntype.draw_buttons = node_layout;
  bke::node_type_storage(ntype,
                         "NodeGeometryCurveToPoints",
                         node_free_standard_storage<NodeGeometryCurveToPoints>,
                         node_copy_standard_storage<NodeGeometryCurveToPoints>);
  ntype.initfunc = node_init;
  bke::node_register_type(ntype);

  node_rna(ntype.rna_ext.srna);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_curve_to_points_cc
