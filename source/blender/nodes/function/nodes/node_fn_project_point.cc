/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_math_matrix.hh"

#include "GPU_material.hh"

#include "node_function_util.hh"

namespace blender::nodes::node_fn_project_point_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.use_custom_socket_order();
  b.allow_any_socket_order();
  b.is_function_node();
  b.add_input<decl::Vector>("Vector"_ustr).subtype(PROP_XYZ).is_default_link_socket();
  b.add_output<decl::Vector>("Vector"_ustr).subtype(PROP_XYZ).align_with_previous();
  b.add_input<decl::Matrix>("Transform"_ustr);
}

static void node_build_multi_function(NodeMultiFunctionBuilder &builder)
{
  static auto fn = mf::build::SI2_SO<float3, float4x4, float3>(
      "Project Point",
      [](float3 point, float4x4 matrix) { return math::project_point_safe(matrix, point); });
  builder.set_matching_fn(fn);
}

static int node_gpu_material(GPUMaterial *material,
                             bNode *node,
                             bNodeExecData * /*execdata*/,
                             GPUNodeStack *inputs,
                             GPUNodeStack *outputs)
{
  return GPU_node_graph_stack_link(
      GPU_material_node_graph(*material), node, "node_function_project_point", inputs, outputs);
}

static void node_register()
{
  static bke::bNodeType ntype;
  fn_cmp_node_type_base(&ntype, "FunctionNodeProjectPoint"_ustr, FN_NODE_PROJECT_POINT);
  ntype.ui_name = "Project Point";
  ntype.ui_description =
      "Project a point using a matrix, using location, rotation, scale, and perspective divide";
  ntype.enum_name_legacy = "PROJECT_POINT";
  ntype.nclass = NODE_CLASS_CONVERTER;
  ntype.declare = node_declare;
  ntype.build_multi_function = node_build_multi_function;
  ntype.gpu_fn = node_gpu_material;
  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_fn_project_point_cc
