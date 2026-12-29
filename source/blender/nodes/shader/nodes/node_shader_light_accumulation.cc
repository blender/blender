/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shdnodes
 */

#include "node_shader_util.hh"

namespace blender {

namespace nodes::node_shader_light_accumulation_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  const bNodeTree *ntree = b.tree_or_null();
  const bool is_gpu_internal = ntree && (ntree->flag & NTREE_IS_GPU_SHADER_INTERNAL);

  /* WATCH: If you add more Color sockets, ensure `node_tree_update.cc`
   * `shader_tree_tag_by_ancestor` and `shader_tree_link_error` are updated accordingly.  */
  b.add_input<decl::Color>("Diffuse Light"_ustr)
      .default_value({0.0f, 0.0f, 0.0f, 1.0f})
      .hide_value();
  b.add_input<decl::Color>("Diffuse Color"_ustr)
      .default_value({1.0f, 1.0f, 1.0f, 1.0f})
      .hide_value();
  b.add_input<decl::Color>("Glossy Light"_ustr)
      .default_value({0.0f, 0.0f, 0.0f, 1.0f})
      .hide_value();
  b.add_input<decl::Color>("Glossy Color"_ustr)
      .default_value({1.0f, 1.0f, 1.0f, 1.0f})
      .hide_value();
  b.add_input<decl::Color>("Transmission Light"_ustr)
      .default_value({0.0f, 0.0f, 0.0f, 1.0f})
      .hide_value();
  b.add_input<decl::Color>("Transmission Color"_ustr)
      .default_value({1.0f, 1.0f, 1.0f, 1.0f})
      .hide_value();

  b.add_input<decl::Float>("Weight"_ustr).available(is_gpu_internal);
  b.add_input<decl::Int>("LightIndex"_ustr).available(is_gpu_internal);

  b.add_output<decl::Shader>("Shader"_ustr);
}

static int node_shader_gpu_light_accumulation(GPUMaterial *mat,
                                              bNode *node,
                                              bNodeExecData * /*execdata*/,
                                              GPUNodeStack *in,
                                              GPUNodeStack *out)
{
  if (!in[7].link) {
    /* Error: not linked to a light accumulation zone. */
    BLI_assert_unreachable();
    return false;
  }

  return GPU_node_graph_stack_link(GPU_material_node_graph(*mat),
                                   node,
                                   "node_light_accumulation",
                                   in,
                                   out,
                                   {GPU_kernel_globals(), GPU_shading_data()});
}

}  // namespace nodes::node_shader_light_accumulation_cc

/* node type definition */
void register_node_type_sh_light_accumulation()
{
  namespace file_ns = nodes::node_shader_light_accumulation_cc;

  static bke::bNodeType ntype;

  sh_node_type_base(&ntype, "ShaderNodeLightAccumulation"_ustr, SH_NODE_LIGHT_ACCUMULATION);
  ntype.ui_name = "Light Accumulation";
  ntype.ui_description =
      "Adds the result of all the evaluated lights and stores each input into its respective "
      "Compositing Pass.\n"
      "The combined result is computed as (Diffuse Light * Diffuse Color) + (Glossy Light * "
      "Glossy Color)";
  ntype.enum_name_legacy = "LIGHT_ACCUMULATION";
  ntype.nclass = NODE_CLASS_SHADER;
  ntype.declare = file_ns::node_declare;
  ntype.add_ui_poll = object_eevee_shader_nodes_poll;
  ntype.gather_link_search_ops = search_link_ops_for_shader_material_lighting_node;
  ntype.gpu_fn = file_ns::node_shader_gpu_light_accumulation;
  // ntype.materialx_fn = file_ns::node_shader_materialx;

  bke::node_register_type(ntype);
}

}  // namespace blender
