/* SPDX-FileCopyrightText: 2005 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shdnodes
 */

#include "node_shader_util.hh"

namespace blender {

namespace nodes::node_shader_emission_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  const bNodeTree *ntree = b.tree_or_null();
  const bool is_gpu_internal = ntree && (ntree->flag & NTREE_IS_GPU_SHADER_INTERNAL);

  b.add_input<decl::Color>("Color"_ustr).default_value({1.0f, 1.0f, 1.0f, 1.0f});
  b.add_input<decl::Float>("Strength"_ustr)
      .default_value(1.0f)
      .min(0.0f)
      .max(1000000.0f)
      .translation_context(BLT_I18NCONTEXT_AMOUNT);
  b.add_input<decl::Float>("Weight"_ustr).available(is_gpu_internal);
  b.add_output<decl::Shader>("Emission"_ustr);
}

static int node_shader_gpu_emission(GPUMaterial *mat,
                                    bNode *node,
                                    bNodeExecData * /*execdata*/,
                                    GPUNodeStack *in,
                                    GPUNodeStack *out)
{
  GPU_material_flag_set(mat, GPU_MATFLAG_EMISSION);
  return GPU_node_graph_stack_link(GPU_material_node_graph(*mat),
                                   node,
                                   "node_emission",
                                   in,
                                   out,
                                   {GPU_kernel_globals(), GPU_shading_data()});
}

NODE_SHADER_MATERIALX_BEGIN
#ifdef WITH_MATERIALX
{
  if (to_type_ != NodeItem::Type::EDF) {
    return empty();
  }

  NodeItem color = get_input_value("Color", NodeItem::Type::Color3);
  NodeItem strength = get_input_value("Strength", NodeItem::Type::Float);

  return create_node("uniform_edf", NodeItem::Type::EDF, {{"color", color * strength}});
}
#endif
NODE_SHADER_MATERIALX_END

}  // namespace nodes::node_shader_emission_cc

/* node type definition */
void register_node_type_sh_emission()
{
  namespace file_ns = nodes::node_shader_emission_cc;

  static bke::bNodeType ntype;

  sh_node_type_base(&ntype, "ShaderNodeEmission"_ustr, SH_NODE_EMISSION);
  ntype.ui_name = "Emission";
  ntype.ui_description = "Lambertian emission shader";
  ntype.enum_name_legacy = "EMISSION";
  ntype.nclass = NODE_CLASS_SHADER;
  ntype.declare = file_ns::node_declare;
  ntype.gather_link_search_ops = search_link_ops_for_shader_bsdf_node;
  ntype.gpu_fn = file_ns::node_shader_gpu_emission;
  ntype.materialx_fn = file_ns::node_shader_materialx;
  ntype.deduplicate_equal = bke::node_equal_common;
  ntype.deduplicate_hash = bke::node_hash_common;

  bke::node_register_type(ntype);
}

}  // namespace blender
