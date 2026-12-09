/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "node_geometry_util.hh"

#include "BLI_math_matrix.hh"

#include "BKE_instances.hh"

namespace blender::nodes::node_geo_input_instance_rotation_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_output<decl::Rotation>("Rotation"_ustr).structure_type(StructureType::Field);
}

class InstanceRotationFieldInput final : public bke::InstancesFieldInput {
 public:
  InstanceRotationFieldInput()
      : bke::InstancesFieldInput(CPPType::get<math::Quaternion>(), "Rotation")
  {
  }

  fn::FieldInputValues get_values_for_context(const bke::Instances &instances,
                                              const IndexMask & /*mask*/) const final
  {
    const Span<float4x4> transforms = instances.transforms();
    return VArray<math::Quaternion>::from_func(
        instances.instances_num(),
        [transforms](const int i) { return math::to_quaternion(math::normalize(transforms[i])); });
  }

  void hash_unique(UniqueHashBytes &hash, fn::FieldHashDeep & /*deep_hash_cache*/) const override
  {
    static constexpr int8_t id = 0;
    hash.add(&id);
  }
};

static void node_geo_exec(GeoNodeExecParams params)
{
  params.set_output("Rotation"_ustr,
                    Field<math::Quaternion>::from_input<InstanceRotationFieldInput>());
}

static void node_register()
{
  static bke::bNodeType ntype;
  geo_node_type_base(
      &ntype, "GeometryNodeInputInstanceRotation"_ustr, GEO_NODE_INPUT_INSTANCE_ROTATION);
  ntype.ui_name = "Instance Rotation";
  ntype.ui_description = "Retrieve the rotation of each instance in the geometry";
  ntype.enum_name_legacy = "INPUT_INSTANCE_ROTATION";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.geometry_node_execute = node_geo_exec;
  ntype.declare = node_declare;
  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_input_instance_rotation_cc
