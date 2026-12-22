/* SPDX-FileCopyrightText: 2005 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shdnodes
 */

#include "node_shader_util.hh"

namespace blender {

namespace nodes::node_shader_add_shader_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Shader>("Shader"_ustr);
  b.add_input<decl::Shader>("Shader"_ustr, "Shader_001"_ustr);
  b.add_output<decl::Shader>("Shader"_ustr);
}

static int node_shader_gpu_add_shader(GPUMaterial *mat,
                                      bNode *node,
                                      bNodeExecData * /*execdata*/,
                                      GPUNodeStack *in,
                                      GPUNodeStack *out)
{
  return GPU_node_graph_stack_link(
      GPU_material_node_graph(*mat), node, "node_add_shader", in, out);
}

NODE_SHADER_MATERIALX_BEGIN
#ifdef WITH_MATERIALX
{
  if (!ELEM(to_type_, NodeItem::Type::BSDF, NodeItem::Type::EDF, NodeItem::Type::SurfaceOpacity)) {
    return empty();
  }

  NodeItem shader1 = get_input_link(0, to_type_);
  NodeItem shader2 = get_input_link(1, to_type_);
  if (!shader1 && !shader2) {
    return empty();
  }

  if (shader1 && !shader2) {
    return shader1;
  }
  if (!shader1 && shader2) {
    return shader2;
  }
  if (to_type_ == NodeItem::Type::SurfaceOpacity) {
    return (shader1 + shader2) * val(0.5f);
  }
  return shader1 + shader2;
}
#endif
NODE_SHADER_MATERIALX_END

}  // namespace nodes::node_shader_add_shader_cc

/* node type definition */
void register_node_type_sh_add_shader()
{
  namespace file_ns = nodes::node_shader_add_shader_cc;

  static bke::bNodeType ntype;

  sh_node_type_base(&ntype, "ShaderNodeAddShader"_ustr, SH_NODE_ADD_SHADER);
  ntype.ui_name = "Add Shader";
  ntype.ui_description = "Add two Shaders together";
  ntype.enum_name_legacy = "ADD_SHADER";
  ntype.nclass = NODE_CLASS_SHADER;
  ntype.declare = file_ns::node_declare;
  ntype.gpu_fn = file_ns::node_shader_gpu_add_shader;
  ntype.materialx_fn = file_ns::node_shader_materialx;
  ntype.deduplicate_equal = bke::node_equal_common;
  ntype.deduplicate_hash = bke::node_hash_common;

  bke::node_register_type(ntype);
}

}  // namespace blender
