/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_math_quaternion_types.hh"

#include "node_function_util.hh"
#include "node_shader_util.hh"

namespace blender::nodes::node_fn_rotation_to_quaternion_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.is_function_node();
  b.add_input<decl::Rotation>("Rotation"_ustr);
  b.add_output<decl::Float>("W"_ustr);
  b.add_output<decl::Float>("X"_ustr);
  b.add_output<decl::Float>("Y"_ustr);
  b.add_output<decl::Float>("Z"_ustr);
};

class SeparateQuaternionFunction : public mf::MultiFunction {
 public:
  SeparateQuaternionFunction()
  {
    static mf::Signature signature_;
    mf::SignatureBuilder builder{"Rotation to Quaternion", signature_};
    builder.single_input<math::Quaternion>("Quaternion");
    builder.single_output<float>("W");
    builder.single_output<float>("X");
    builder.single_output<float>("Y");
    builder.single_output<float>("Z");
    this->set_signature(&signature_);
  }

  void call(const IndexMask &mask, mf::Params params, mf::Context /*context*/) const override
  {
    const VArraySpan<math::Quaternion> quats = params.readonly_single_input<math::Quaternion>(
        0, "Quaternion");
    MutableSpan<float> w = params.uninitialized_single_output<float>(1, "W");
    MutableSpan<float> x = params.uninitialized_single_output<float>(2, "X");
    MutableSpan<float> y = params.uninitialized_single_output<float>(3, "Y");
    MutableSpan<float> z = params.uninitialized_single_output<float>(4, "Z");
    if (const std::optional<IndexRange> range = mask.to_range()) {
      aos_to_soa(range->size(),
                 quats.slice(*range).data(),
                 w.slice(*range).data(),
                 x.slice(*range).data(),
                 y.slice(*range).data(),
                 z.slice(*range).data());
    }
    else {
      mask.foreach_index([&](const int64_t i) {
        const math::Quaternion quat = quats[i];
        w[i] = quat.w;
        x[i] = quat.x;
        y[i] = quat.y;
        z[i] = quat.z;
      });
    }
  }
};

static void node_build_multi_function(NodeMultiFunctionBuilder &builder)
{
  static SeparateQuaternionFunction fn;
  builder.set_matching_fn(fn);
}

static int node_gpu_material(GPUMaterial *mat,
                             bNode *node,
                             bNodeExecData * /*execdata*/,
                             GPUNodeStack *in,
                             GPUNodeStack *out)
{
  return GPU_node_graph_stack_link(
      GPU_material_node_graph(*mat), node, "rotation_to_quaternion", in, out);
}

static void node_register()
{
  static bke::bNodeType ntype;
  fn_cmp_node_type_base(
      &ntype, "FunctionNodeRotationToQuaternion"_ustr, FN_NODE_ROTATION_TO_QUATERNION);
  ntype.ui_name = "Rotation to Quaternion";
  ntype.ui_description = "Retrieve the quaternion components representing a rotation";
  ntype.enum_name_legacy = "ROTATION_TO_QUATERNION";
  ntype.nclass = NODE_CLASS_CONVERTER;
  ntype.declare = node_declare;
  ntype.gpu_fn = node_gpu_material;
  ntype.build_multi_function = node_build_multi_function;
  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_fn_rotation_to_quaternion_cc
