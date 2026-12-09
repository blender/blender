/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BKE_geometry_set_instances.hh"
#include "BKE_instances.hh"

#include "node_geometry_util.hh"

namespace blender::nodes::node_geo_input_instance_bounds_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Bool>("Use Radius"_ustr)
      .default_value(true)
      .description(
          "For curves, point clouds, and Grease Pencil, take the radius attribute into account "
          "when computing the bounds.");
  b.add_output<decl::Vector>("Min"_ustr).structure_type(StructureType::Field);
  b.add_output<decl::Vector>("Max"_ustr).structure_type(StructureType::Field);
}

class InstanceBoundsField final : public bke::InstancesFieldInput {
 private:
  bool use_radius_;
  bool return_max_;

 public:
  InstanceBoundsField(bool use_radius, bool return_max)
      : bke::InstancesFieldInput(CPPType::get<float3>(), return_max ? "Max" : "Min"),
        use_radius_(use_radius),
        return_max_(return_max)
  {
  }

  fn::FieldInputValues get_values_for_context(const bke::Instances &instances,
                                              const IndexMask &mask) const final
  {
    const Span<int> handles = instances.reference_handles();
    const Span<bke::InstanceReference> references = instances.references();

    IndexMaskMemory memory;
    IndexMask reference_mask(references.size());
    Array<bool> reference_in_mask(references.size(), false);

    mask.foreach_index(
        [&](const int i) {
          const int handle = handles[i];
          if (handle < reference_in_mask.size()) {
            reference_in_mask[handle] = true;
          }
        },
        exec_mode::grain_size(2048));

    reference_mask = IndexMask::from_bools(reference_in_mask.as_span(), memory);
    Array<float3> reference_bounds(references.size());

    reference_mask.foreach_index(
        [&](const int reference_index) {
          const bke::InstanceReference &reference = references[reference_index];

          GeometrySet instance_geometry;
          switch (reference.type()) {
            case bke::InstanceReference::Type::GeometrySet:
              instance_geometry = reference.geometry_set();
              break;
            case bke::InstanceReference::Type::Object:
              instance_geometry = bke::object_get_evaluated_geometry_set(reference.object());
              break;
            case bke::InstanceReference::Type::Collection:
              break;
            case bke::InstanceReference::Type::None:
              break;
          }

          std::optional<Bounds<float3>> sub_bounds =
              instance_geometry.compute_boundbox_without_instances(use_radius_);

          if (sub_bounds) {
            reference_bounds[reference_index] = return_max_ ? sub_bounds->max : sub_bounds->min;
          }
          else {
            reference_bounds[reference_index] = float3(0.0f);
          }
        },
        exec_mode::grain_size(128));

    Array<float3> output_bounds(mask.min_array_size());
    mask.foreach_index(
        [&](const int instance_index) {
          output_bounds[instance_index] = reference_bounds[handles[instance_index]];
        },
        exec_mode::grain_size(4096));

    return VArray<float3>::from_container(std::move(output_bounds));
  }

  void hash_unique(UniqueHashBytes &hash, fn::FieldHashDeep & /*deep_hash_cache*/) const override
  {
    static constexpr int8_t id = 0;
    hash.add(&id);
    hash.add(use_radius_);
    hash.add(return_max_);
  }
};

static void node_geo_exec(GeoNodeExecParams params)
{
  const bool use_radius = params.extract_input<bool>("Use Radius"_ustr);
  params.set_output("Min"_ustr, Field<float3>::from_input<InstanceBoundsField>(use_radius, false));
  params.set_output("Max"_ustr, Field<float3>::from_input<InstanceBoundsField>(use_radius, true));
}

static void node_register()
{
  static bke::bNodeType ntype;

  geo_node_type_base(&ntype, "GeometryNodeInputInstanceBounds"_ustr);
  ntype.ui_name = "Instance Bounds";
  ntype.ui_description = "Calculate position bounds of each instance's geometry set";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.geometry_node_execute = node_geo_exec;
  ntype.declare = node_declare;
  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_input_instance_bounds_cc
