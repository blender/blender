/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_math_matrix.hh"

#include "GPU_material.hh"

#include "node_function_util.hh"

namespace blender::nodes::node_fn_transform_direction_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.use_custom_socket_order();
  b.allow_any_socket_order();
  b.is_function_node();
  b.add_input<decl::Vector>("Direction"_ustr).subtype(PROP_XYZ);
  b.add_output<decl::Vector>("Direction"_ustr).subtype(PROP_XYZ).align_with_previous();
  b.add_input<decl::Matrix>("Transform"_ustr);
}

static void node_build_multi_function(NodeMultiFunctionBuilder &builder)
{
  static auto fn = mf::build::SI2_SO<float3, float4x4, float3>(
      "Transform Direction", [](float3 direction, float4x4 matrix) {
        return math::transform_direction(matrix, direction);
      });
  builder.set_matching_fn(fn);
}

static int node_gpu_material(GPUMaterial *material,
                             bNode *node,
                             bNodeExecData * /*execdata*/,
                             GPUNodeStack *inputs,
                             GPUNodeStack *outputs)
{
  return GPU_node_graph_stack_link(GPU_material_node_graph(*material),
                                   node,
                                   "node_function_transform_direction",
                                   inputs,
                                   outputs);
}

static void node_register()
{
  static bke::bNodeType ntype;
  fn_cmp_node_type_base(
      &ntype, "FunctionNodeTransformDirection"_ustr, FN_NODE_TRANSFORM_DIRECTION);
  ntype.ui_name = "Transform Direction";
  ntype.ui_description =
      "Apply a transformation matrix (excluding translation) to the given vector";
  ntype.enum_name_legacy = "TRANSFORM_DIRECTION";
  ntype.nclass = NODE_CLASS_CONVERTER;
  ntype.declare = node_declare;
  ntype.build_multi_function = node_build_multi_function;
  ntype.gpu_fn = node_gpu_material;
  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_fn_transform_direction_cc
