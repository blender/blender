/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_array_utils.hh"
#include "BLI_math_matrix.hh"
#include "BLI_math_matrix_c.hh"
#include "BLI_multi_eval_varray.hh"
#include "BLI_task.hh"

#include "BKE_curves.hh"
#include "BKE_grease_pencil.hh"
#include "BKE_instances.hh"

#include "GEO_foreach_geometry.hh"
#include "GEO_join_geometries.hh"

#include "node_geometry_util.hh"

namespace blender::nodes::node_geo_instance_on_points_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Geometry>("Points"_ustr).description("Points to instance on");
  b.add_input<decl::Bool>("Selection"_ustr)
      .default_value(true)
      .evaluated_geometry_field({0})
      .hide_value();
  b.add_input<decl::Geometry>("Instance"_ustr)
      .description("Geometry that is instanced on the points");
  b.add_input<decl::Bool>("Pick Instance"_ustr)
      .evaluated_geometry_field({0})
      .description(
          "Choose instances from the \"Instance\" input at each point instead of instancing the "
          "entire geometry");
  b.add_input<decl::Int>("Instance Index"_ustr)
      .evaluated_geometry_field({0})
      .default_input_type(NODE_DEFAULT_INPUT_ID_INDEX_FIELD)
      .description(
          "Index of the instance used for each point. This is only used when Pick Instances "
          "is on. By default the point index is used");
  b.add_input<decl::Rotation>("Rotation"_ustr)
      .evaluated_geometry_field({0})
      .description("Rotation of the instances");
  b.add_input<decl::Vector>("Scale"_ustr)
      .default_value({1.0f, 1.0f, 1.0f})
      .subtype(PROP_XYZ)
      .evaluated_geometry_field({0})
      .description("Scale of the instances");

  b.add_output<decl::Geometry>("Instances"_ustr).propagate_all_geometry();
}

static std::unique_ptr<bke::Instances> add_instances_from_component(
    const AttributeAccessor &src_attributes,
    const GeometrySet &instance,
    const fn::FieldContext &field_context,
    const GeoNodeExecParams &params,
    const bke::AttributeFilter &attribute_filter)
{
  const AttrDomain domain = AttrDomain::Point;
  const int domain_num = src_attributes.domain_size(domain);

  VArray<bool> pick_instance;
  VArray<int> indices;

  const Field<bool> selection_field = params.get_input<Field<bool>>("Selection"_ustr);
  fn::FieldEvaluator evaluator{field_context, domain_num};
  evaluator.set_selection(selection_field);
  /* The evaluator could use the component's stable IDs as a destination directly, but only the
   * selected indices should be copied. */
  evaluator.add(params.get_input<Field<bool>>("Pick Instance"_ustr), &pick_instance);
  evaluator.add(params.get_input<Field<int>>("Instance Index"_ustr), &indices);
  evaluator.add(params.get_input<Field<math::Quaternion>>("Rotation"_ustr));
  evaluator.add(params.get_input<Field<float3>>("Scale"_ustr));
  evaluator.evaluate();

  const IndexMask selection = evaluator.get_evaluated_selection_as_mask();
  if (selection.is_empty()) {
    return {};
  }

  auto dst_component = std::make_unique<bke::Instances>(selection.size());

  MutableSpan<int> dst_handles = dst_component->reference_handles_for_write();
  MutableSpan<float4x4> dst_transforms = dst_component->transforms_for_write();

  const bke::Instances *src_instances = instance.get_instances();

  const bool use_pick_instance = !pick_instance.is_single() || pick_instance.get_internal_single();

  /* Maps handles from the source instances to handles on the new instance. */
  Array<int> handle_mapping;
  /* Only fill #handle_mapping when it may be used below. */
  if (src_instances != nullptr && use_pick_instance) {
    Span<bke::InstanceReference> src_references = src_instances->references();
    handle_mapping.reinitialize(src_references.size());
    for (const int src_instance_handle : src_references.index_range()) {
      const bke::InstanceReference &reference = src_references[src_instance_handle];
      const int dst_instance_handle = dst_component->add_reference(reference);
      handle_mapping[src_instance_handle] = dst_instance_handle;
    }
  }

  const int full_instance_handle = dst_component->add_reference(instance);
  /* Add this reference last, because it is the most likely one to be removed later on. */
  const int empty_reference_handle = dst_component->add_reference(bke::InstanceReference());

  const Span<float4x4> src_transforms = src_instances ? src_instances->transforms() :
                                                        Span<float4x4>();
  const Span<int> src_handles = src_instances ? src_instances->reference_handles() : Span<int>();

  const VArray positions = *src_attributes.lookup<float3>("position");
  const VArray rotations = evaluator.get_evaluated<math::Quaternion>(2);
  const VArray scales = evaluator.get_evaluated<float3>(3);

  /* Process transforms and handles in the same parallel loop so that the transforms are still in
   * the CPU cache when they are combined with the transforms of picked instances. */
  threading::parallel_for(selection.index_range(), 1024, [&](const IndexRange range) {
    const IndexMask mask = selection.slice(range);
    MutableSpan<float4x4> transforms = dst_transforms.slice(range);
    MutableSpan<int> handles = dst_handles.slice(range);

    /* Compute base transform for every instance. */
    int64_t transform_i = 0;
    multi_eval::evaluate_element_wise_varray<"iii">(
        [&](const float3 &position, const math::Quaternion &rotation, const float3 &scale) {
          transforms[transform_i] = math::from_loc_rot_scale<float4x4>(position, rotation, scale);
          transform_i++;
        },
        multi_eval::exec_presets::Materialized(),
        mask,
        positions,
        rotations,
        scales);

    if (!use_pick_instance) {
      /* Use entire source geometry as instance. */
      handles.fill(full_instance_handle);
      return;
    }

    int64_t handle_i = 0;
    multi_eval::evaluate_element_wise_varray<"ii">(
        [&](const bool use_individual_instance, const int original_index) {
          const int64_t dst_i = handle_i++;
          if (!use_individual_instance) {
            /* Use entire source geometry as instance. */
            handles[dst_i] = full_instance_handle;
            return;
          }
          if (src_transforms.is_empty()) {
            handles[dst_i] = empty_reference_handle;
            return;
          }
          /* Use #mod_i instead of `%` to get the desirable wrap around behavior where -1
           * refers to the last element. */
          const int index = mod_i(original_index, int(src_transforms.size()));
          /* Get the reference to the source instance. */
          handles[dst_i] = handle_mapping[src_handles[index]];
          /* Take transforms of the source instance into account. */
          mul_m4_m4_post(transforms[dst_i].ptr(), src_transforms[index].ptr());
        },
        multi_eval::exec_presets::Materialized(),
        mask,
        pick_instance,
        indices);
  });

  if (pick_instance.is_single()) {
    if (pick_instance.get_internal_single()) {
      if (instance.has_realized_data()) {
        params.error_message_add(
            NodeWarningType::Info,
            TIP_("Realized geometry is not used when pick instances is true"));
      }
    }
  }

  bke::MutableAttributeAccessor dst_attributes = dst_component->attributes_for_write();
  src_attributes.foreach_attribute([&](const bke::AttributeIter &iter) {
    if (ELEM(iter.name, "position", ".reference_index")) {
      return;
    }
    if (attribute_filter.allow_skip(iter.name)) {
      return;
    }
    if (iter.is_builtin) {
      if (!dst_attributes.is_builtin(iter.name)) {
        return;
      }
    }
    const bke::GAttributeReader src = iter.get(bke::AttrDomain::Point);
    if (!src) {
      /* Domain interpolation can fail if the source domain is empty. */
      return;
    }
    const CommonVArrayInfo info = src.varray.common_info();
    if (info.type == CommonVArrayInfo::Type::Single) {
      const bke::AttributeInitValue init(GPointer(src.varray.type(), info.data));
      dst_attributes.add(iter.name, bke::AttrDomain::Instance, iter.data_type, init);
      return;
    }
    if (info.type == CommonVArrayInfo::Type::Span) {
      if (src.sharing_info && selection.size() == domain_num) {
        const bke::AttributeInitShared init(info.data, *src.sharing_info);
        dst_attributes.add(iter.name, AttrDomain::Instance, iter.data_type, init);
        return;
      }
    }
    if (GSpanAttributeWriter dst = dst_attributes.lookup_or_add_for_write_only_span(
            iter.name, bke::AttrDomain::Instance, iter.data_type))
    {
      array_utils::gather(src.varray, selection, dst.span);
      dst.finish();
    }
  });

  return dst_component;
}

static void node_geo_exec(GeoNodeExecParams params)
{
  GeometrySet geometry_set = params.extract_input<GeometrySet>("Points"_ustr);
  GeometrySet instance = params.get_input<GeometrySet>("Instance"_ustr);
  instance.ensure_owns_direct_data();
  const NodeAttributeFilter &attribute_filter = params.get_attribute_filter("Instances"_ustr);

  geometry::foreach_real_geometry(geometry_set, [&](GeometrySet &geometry_set) {
    Vector<bke::GeometrySet> component_instances;
    for (const GeometryComponent::Type type : {GeometryComponent::Type::Mesh,
                                               GeometryComponent::Type::PointCloud,
                                               GeometryComponent::Type::Curve})
    {
      if (geometry_set.has(type)) {
        const GeometryComponent &component = *geometry_set.get_component(type);
        const bke::GeometryFieldContext field_context{component, AttrDomain::Point};
        if (std::unique_ptr<bke::Instances> instances = add_instances_from_component(
                *component.attributes(), instance, field_context, params, attribute_filter))
        {
          component_instances.append(GeometrySet::from_instances(std::move(instances)));
        }
      }
    }
    if (geometry_set.has_grease_pencil()) {
      using namespace bke::greasepencil;
      const GreasePencil &grease_pencil = *geometry_set.get_grease_pencil();
      auto instances_per_layer = std::make_unique<bke::Instances>();

      Vector<int> handles;
      Vector<float4x4> transforms;
      for (const int layer_index : grease_pencil.layers().index_range()) {
        const Layer &layer = grease_pencil.layer(layer_index);
        const Drawing *drawing = grease_pencil.get_eval_drawing(layer);
        if (drawing == nullptr) {
          continue;
        }
        const float4x4 &layer_transform = layer.local_transform();
        const bke::CurvesGeometry &src_curves = drawing->strokes();
        if (src_curves.is_empty()) {
          /* Add an empty reference so the number of layers and instances match.
           * This makes it easy to reconstruct the layers afterwards and keep their attributes.
           * Although in this particular case we don't propagate the attributes. */
          handles.append(instances_per_layer->add_reference(bke::InstanceReference()));
          transforms.append(layer_transform);
          continue;
        }
        /* TODO: Attributes are not propagating from the curves or the points. */
        const bke::GreasePencilLayerFieldContext field_context(
            grease_pencil, AttrDomain::Point, layer_index);
        if (std::unique_ptr<bke::Instances> layer_instances = add_instances_from_component(
                src_curves.attributes(), instance, field_context, params, attribute_filter))
        {
          GeometrySet temp_set = GeometrySet::from_instances(std::move(layer_instances));
          handles.append(instances_per_layer->add_reference(bke::InstanceReference{temp_set}));
          transforms.append(layer_transform);
        }
      }

      instances_per_layer->resize(handles.size());
      instances_per_layer->reference_handles_for_write().copy_from(handles);
      instances_per_layer->transforms_for_write().copy_from(transforms);

      bke::copy_attributes(geometry_set.get_grease_pencil()->attributes(),
                           bke::AttrDomain::Layer,
                           bke::AttrDomain::Instance,
                           attribute_filter,
                           instances_per_layer->attributes_for_write());

      component_instances.append(GeometrySet::from_instances(std::move(instances_per_layer)));
    }

    GeometrySet dst_instances = geometry::join_geometries(component_instances, attribute_filter);

    geometry_set.keep_only({GeometryComponent::Type::Edit});
    geometry_set.replace_instances(
        dst_instances.get_component_for_write<InstancesComponent>().release());
  });

  /* Unused references may have been added above. Remove those now so that other nodes don't
   * process them needlessly.
   * This should eventually be moved into the loop above, but currently this is quite tricky
   * because it might remove references that the loop still wants to iterate over. */
  if (bke::Instances *instances = geometry_set.get_instances_for_write()) {
    instances->remove_unused_references();
  }

  params.set_output("Instances"_ustr, std::move(geometry_set));
}

static void node_register()
{
  static bke::bNodeType ntype;

  geo_node_type_base(&ntype, "GeometryNodeInstanceOnPoints"_ustr, GEO_NODE_INSTANCE_ON_POINTS);
  ntype.ui_name = "Instance on Points";
  ntype.ui_description =
      "Generate a reference to geometry at each of the input points, without duplicating its "
      "underlying data";
  ntype.enum_name_legacy = "INSTANCE_ON_POINTS";
  ntype.nclass = NODE_CLASS_GEOMETRY;
  ntype.declare = node_declare;
  ntype.geometry_node_execute = node_geo_exec;
  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_instance_on_points_cc
