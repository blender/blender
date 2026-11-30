/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "DNA_mesh_types.h"

#include "BKE_bvh.hh"
#include "BKE_bvhutils.hh"
#include "BKE_geometry_fields.hh"
#include "BKE_mesh_sample.hh"

#include "NOD_rna_define.hh"
#include "NOD_socket_search_link.hh"

#include "UI_interface_layout.hh"
#include "UI_resources.hh"

#include "RNA_enum_types.hh"

#include "FN_multi_function_registry.hh"

#include "node_geometry_util.hh"

namespace blender::nodes::node_geo_raycast_cc {

using namespace blender::bke::mesh_surface_sample;

NODE_STORAGE_FUNCS(NodeGeometryRaycast)

static EnumPropertyItem interpolation_items[] = {
    {GEO_NODE_RAYCAST_INTERPOLATED,
     "INTERPOLATED",
     0,
     N_("Interpolated"),
     N_("Interpolate the attribute from the corners of the hit face")},
    {GEO_NODE_RAYCAST_NEAREST,
     "NEAREST",
     0,
     N_("Nearest"),
     N_("Use the attribute value of the closest mesh element")},
    {0, nullptr, 0, nullptr, nullptr},
};

static void node_declare(NodeDeclarationBuilder &b)
{
  const bNode *node = b.node_or_null();

  b.add_input<decl::Geometry>("Target Geometry"_ustr)
      .only_realized_data()
      .supported_type(GeometryComponent::Type::Mesh)
      .description("Geometry to cast rays onto");
  if (node != nullptr) {
    const eCustomDataType data_type = eCustomDataType(node_storage(*node).data_type);
    /* TODO: Field interfacing depends on the offset of the next declarations! */
    b.add_input(data_type, "Attribute"_ustr).hide_value().evaluated_geometry_field();
  }
  b.add_input<decl::Menu>("Interpolation"_ustr)
      .static_items(interpolation_items)
      .optional_label()
      .description("Mapping from the target geometry to hit points");

  const int source_position = b.add_input<decl::Vector>("Source Position"_ustr)
                                  .default_input_type(NODE_DEFAULT_INPUT_POSITION_FIELD)
                                  .structure_type(StructureType::Dynamic)
                                  .index();
  const int ray_direction = b.add_input<decl::Vector>("Ray Direction"_ustr)
                                .default_value({0.0f, 0.0f, -1.0f})
                                .structure_type(StructureType::Dynamic)
                                .index();
  const int ray_length = b.add_input<decl::Float>("Ray Length"_ustr)
                             .default_value(100.0f)
                             .min(0.0f)
                             .subtype(PROP_DISTANCE)
                             .structure_type(StructureType::Dynamic)
                             .index();

  const Vector<int> dynamic_inputs({source_position, ray_direction, ray_length});

  b.add_output<decl::Bool>("Is Hit"_ustr)
      .inferred_structure_type(dynamic_inputs)
      .propagate_references(dynamic_inputs);
  b.add_output<decl::Vector>("Hit Position"_ustr)
      .inferred_structure_type(dynamic_inputs)
      .propagate_references(dynamic_inputs);
  b.add_output<decl::Vector>("Hit Normal"_ustr)
      .inferred_structure_type(dynamic_inputs)
      .propagate_references(dynamic_inputs);
  b.add_output<decl::Float>("Hit Distance"_ustr)
      .inferred_structure_type(dynamic_inputs)
      .propagate_references(dynamic_inputs);

  if (node != nullptr) {
    const eCustomDataType data_type = eCustomDataType(node_storage(*node).data_type);
    b.add_output(data_type, "Attribute"_ustr)
        .inferred_structure_type(dynamic_inputs)
        .propagate_references(dynamic_inputs);
  }
}

static void node_layout(ui::Layout &layout, bContext * /*C*/, PointerRNA *ptr)
{
  layout.prop(ptr, "data_type", UI_ITEM_NONE, "", ICON_NONE);
}

static void node_init(bNodeTree * /*tree*/, bNode *node)
{
  NodeGeometryRaycast *data = MEM_new<NodeGeometryRaycast>(__func__);
  data->data_type = CD_PROP_FLOAT;
  node->storage = data;
}

static void node_gather_link_searches(GatherLinkSearchOpParams &params)
{
  const NodeDeclaration &declaration = *params.node_type().static_declaration;
  search_link_ops_for_declarations(params, declaration.inputs);
  search_link_ops_for_declarations(params, declaration.outputs);

  const std::optional<eCustomDataType> type = bke::socket_type_to_custom_data_type(
      params.other_socket().type);
  if (type && *type != CD_PROP_STRING) {
    /* The input and output sockets have the same name. */
    params.add_item(IFACE_("Attribute"), [type](LinkSearchOpParams &params) {
      bNode &node = params.add_node("GeometryNodeRaycast"_ustr);
      node_storage(node).data_type = *type;
      params.update_and_connect_available_socket(node, "Attribute"_ustr);
    });
  }
}

static void raycast_to_mesh(const IndexMask &mask,
                            const Mesh &mesh,
                            const VArray<float3> &ray_origins,
                            const VArray<float3> &ray_directions,
                            const VArray<float> &ray_lengths,
                            const MutableSpan<bool> r_hit,
                            const MutableSpan<int> r_hit_indices,
                            const MutableSpan<float3> r_hit_positions,
                            const MutableSpan<float3> r_hit_normals,
                            const MutableSpan<float> r_hit_distances,
                            const MutableSpan<float3> r_bary_weights)
{
  const bke::bvh::Tree &tree_data = mesh.bvh_tris();
  mask.foreach_index([&](const int i) {
    bke::bvh::Ray ray{};
    ray.origin = ray_origins[i];
    ray.direction = ray_directions[i];
    ray.dist_max = ray_lengths[i];

    if (const std::optional<bke::bvh::RayHit> hit = tree_data.ray_intersect(ray)) {
      if (!r_hit.is_empty()) {
        r_hit[i] = true;
      }
      if (!r_hit_indices.is_empty()) {
        /* The caller must be able to handle invalid indices anyway, so don't clamp this value. */
        r_hit_indices[i] = hit->index;
      }
      if (!r_hit_positions.is_empty()) {
        r_hit_positions[i] = hit->position(ray);
      }
      if (!r_hit_normals.is_empty()) {
        r_hit_normals[i] = math::normalize(hit->normal);
      }
      if (!r_hit_distances.is_empty()) {
        r_hit_distances[i] = hit->distance;
      }
      if (!r_bary_weights.is_empty()) {
        r_bary_weights[i] = hit->bary_coord;
      }
    }
    else {
      if (!r_hit.is_empty()) {
        r_hit[i] = false;
      }
      if (!r_hit_indices.is_empty()) {
        r_hit_indices[i] = -1;
      }
      if (!r_hit_positions.is_empty()) {
        r_hit_positions[i] = float3(0.0f, 0.0f, 0.0f);
      }
      if (!r_hit_normals.is_empty()) {
        r_hit_normals[i] = float3(0.0f, 0.0f, 0.0f);
      }
      if (!r_hit_distances.is_empty()) {
        r_hit_distances[i] = ray_lengths[i];
      }
      if (!r_bary_weights.is_empty()) {
        r_bary_weights[i] = float3(0);
      }
    }
  });
}

class RaycastFunction : public mf::MultiFunction {
 private:
  GeometrySet target_;

 public:
  RaycastFunction(GeometrySet target) : target_(std::move(target))
  {
    target_.ensure_owns_direct_data();
    static const mf::Signature signature = []() {
      mf::Signature signature;
      mf::SignatureBuilder builder{"Raycast", signature};
      builder.single_input<float3>("Source Position");
      builder.single_input<float3>("Ray Direction");
      builder.single_input<float>("Ray Length");
      builder.single_output<bool>("Is Hit", mf::ParamFlag::SupportsUnusedOutput);
      builder.single_output<float3>("Hit Position", mf::ParamFlag::SupportsUnusedOutput);
      builder.single_output<float3>("Hit Normal", mf::ParamFlag::SupportsUnusedOutput);
      builder.single_output<float>("Distance", mf::ParamFlag::SupportsUnusedOutput);
      builder.single_output<int>("Triangle Index", mf::ParamFlag::SupportsUnusedOutput);
      builder.single_output<float3>("Barycentric Weight", mf::ParamFlag::SupportsUnusedOutput);
      return signature;
    }();
    this->set_signature(&signature);
  }

  void call(const IndexMask &mask, mf::Params params, mf::Context /*context*/) const override
  {
    BLI_assert(target_.has_mesh());
    const Mesh &mesh = *target_.get_mesh();

    raycast_to_mesh(
        mask,
        mesh,
        params.readonly_single_input<float3>(0, "Source Position"),
        params.readonly_single_input<float3>(1, "Ray Direction"),
        params.readonly_single_input<float>(2, "Ray Length"),
        params.uninitialized_single_output_if_required<bool>(3, "Is Hit"),
        params.uninitialized_single_output_if_required<int>(7, "Triangle Index"),
        params.uninitialized_single_output_if_required<float3>(4, "Hit Position"),
        params.uninitialized_single_output_if_required<float3>(5, "Hit Normal"),
        params.uninitialized_single_output_if_required<float>(6, "Distance"),
        params.uninitialized_single_output_if_required<float3>(8, "Barycentric Weight"));
  }

  void hash_unique(UniqueHashBytes &hash) const override
  {
    static constexpr int8_t id = 0;
    hash.add(&id);
    hash.add(target_.get_mesh());
  }
};

static void node_geo_exec(GeoNodeExecParams params)
{
  GeometrySet target = params.extract_input<GeometrySet>("Target Geometry"_ustr);
  const auto mapping = params.get_input<GeometryNodeRaycastMapMode>("Interpolation"_ustr);

  if (target.is_empty()) {
    params.set_default_remaining_outputs();
    return;
  }

  if (!target.has_mesh()) {
    params.set_default_remaining_outputs();
    return;
  }

  if (target.get_mesh()->faces_num == 0) {
    params.error_message_add(NodeWarningType::Error, TIP_("The target mesh must have faces"));
    params.set_default_remaining_outputs();
    return;
  }

  std::string error_message;

  bke::SocketValueVariant normalized_direction;
  {
    auto ray_direction = params.extract_input<bke::SocketValueVariant>("Ray Direction"_ustr);

    static const mf::MultiFunction &normalize_fn = fn::multi_function::registry::lookup(
        "normalize(float3)"_ustr);
    if (!execute_multi_function_on_value_variant(normalize_fn,
                                                 {&ray_direction},
                                                 {&normalized_direction},
                                                 params.user_data(),
                                                 error_message))
    {
      params.set_default_remaining_outputs();
      params.error_message_add(NodeWarningType::Error, std::move(error_message));
      return;
    }
  }

  auto position = params.extract_input<bke::SocketValueVariant>("Source Position"_ustr);
  auto ray_length = params.extract_input<bke::SocketValueVariant>("Ray Length"_ustr);

  const bool attribute_required = params.output_is_required("Attribute"_ustr);
  const bool bary_weight_required = attribute_required && mapping == GEO_NODE_RAYCAST_INTERPOLATED;

  bke::SocketValueVariant is_hit;
  bke::SocketValueVariant hit_position;
  bke::SocketValueVariant hit_normal;
  bke::SocketValueVariant hit_distance;
  bke::SocketValueVariant triangle_index;
  bke::SocketValueVariant bary_weights;
  if (!execute_multi_function_on_value_variant(std::make_unique<RaycastFunction>(target),
                                               {&position, &normalized_direction, &ray_length},
                                               {&is_hit,
                                                &hit_position,
                                                &hit_normal,
                                                &hit_distance,
                                                &triangle_index,
                                                bary_weight_required ? &bary_weights : nullptr},
                                               params.user_data(),
                                               error_message))
  {
    params.set_default_remaining_outputs();
    params.error_message_add(NodeWarningType::Error, std::move(error_message));
    return;
  }

  params.set_output("Is Hit"_ustr, std::move(is_hit));
  params.set_output("Hit Position"_ustr, hit_position);
  params.set_output("Hit Normal"_ustr, std::move(hit_normal));
  params.set_output("Hit Distance"_ustr, std::move(hit_distance));

  if (!attribute_required) {
    return;
  }

  GField field = params.extract_input<GField>("Attribute"_ustr);
  bke::SocketValueVariant triangle_index_copy = triangle_index;
  switch (mapping) {
    case GEO_NODE_RAYCAST_INTERPOLATED: {
      bke::SocketValueVariant sampled_atribute;
      if (!execute_multi_function_on_value_variant(
              std::make_shared<bke::mesh_surface_sample::BaryWeightSampleFn>(std::move(target),
                                                                             std::move(field)),
              {&triangle_index, &bary_weights},
              {&sampled_atribute},
              params.user_data(),
              error_message))
      {
        params.set_default_remaining_outputs();
        params.error_message_add(NodeWarningType::Error, std::move(error_message));
        return;
      }
      params.set_output("Attribute"_ustr, std::move(sampled_atribute));
      break;
    }
    case GEO_NODE_RAYCAST_NEAREST: {
      bke::SocketValueVariant nearest_corner;
      if (!execute_multi_function_on_value_variant(
              std::make_shared<bke::mesh_surface_sample::NearestCornerFromPositionFn>(target),
              {&hit_position, &triangle_index_copy},
              {&nearest_corner},
              params.user_data(),
              error_message))
      {
        params.set_default_remaining_outputs();
        params.error_message_add(NodeWarningType::Error, std::move(error_message));
        return;
      }
      bke::SocketValueVariant sampled_atribute;
      if (!execute_multi_function_on_value_variant(
              std::make_shared<bke::SampleIndexFunction>(
                  std::move(target), std::move(field), bke::AttrDomain::Corner),
              {&nearest_corner},
              {&sampled_atribute},
              params.user_data(),
              error_message))
      {
        params.set_default_remaining_outputs();
        params.error_message_add(NodeWarningType::Error, std::move(error_message));
        return;
      }
      params.set_output("Attribute"_ustr, std::move(sampled_atribute));
      break;
    }
  }
}

static void node_rna(StructRNA *srna)
{
  RNA_def_node_enum(srna,
                    "data_type",
                    "Data Type",
                    "Type of data stored in attribute",
                    rna_enum_attribute_type_items,
                    NOD_storage_enum_accessors(data_type),
                    CD_PROP_FLOAT,
                    enums::attribute_type_type_with_socket_fn);
}

static void node_register()
{
  static bke::bNodeType ntype;

  geo_node_type_base(&ntype, "GeometryNodeRaycast"_ustr, GEO_NODE_RAYCAST);
  ntype.ui_name = "Raycast";
  ntype.ui_description =
      "Cast rays from the context geometry onto a target geometry, and retrieve information from "
      "each hit point";
  ntype.enum_name_legacy = "RAYCAST";
  ntype.nclass = NODE_CLASS_GEOMETRY;
  ntype.default_width = bke::NodeWidth::_160;
  ntype.initfunc = node_init;
  bke::node_type_storage(ntype,
                         "NodeGeometryRaycast",
                         node_free_standard_storage<NodeGeometryRaycast>,
                         node_copy_standard_storage<NodeGeometryRaycast>);
  ntype.declare = node_declare;
  ntype.geometry_node_execute = node_geo_exec;
  ntype.draw_buttons = node_layout;
  ntype.gather_link_search_ops = node_gather_link_searches;
  bke::node_register_type(ntype);

  node_rna(ntype.rna_ext.srna);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_raycast_cc
