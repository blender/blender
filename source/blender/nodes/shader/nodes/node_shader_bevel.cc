/* SPDX-FileCopyrightText: 2005 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shdnodes
 */

#include "node_shader_util.hh"

#include "UI_interface_layout.hh"
#include "UI_resources.hh"

namespace blender {

namespace nodes::node_shader_bevel_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Float>("Radius"_ustr).default_value(0.05f).min(0.0f).max(1000.0f);
  b.add_input<decl::Vector>("Normal"_ustr).default_input_type(NODE_DEFAULT_INPUT_NORMAL_FIELD);
  b.add_output<decl::Vector>("Normal"_ustr);
}

static void node_shader_buts_bevel(ui::Layout &layout, bContext * /*C*/, PointerRNA *ptr)
{
  layout.prop(ptr, "samples", ui::ITEM_R_SPLIT_EMPTY_NAME, std::nullopt, ICON_NONE);
}

static void node_shader_init_bevel(bNodeTree * /*ntree*/, bNode *node)
{
  node->custom1 = 4; /* samples */
}

static int gpu_shader_bevel(GPUMaterial *mat,
                            bNode *node,
                            bNodeExecData * /*execdata*/,
                            GPUNodeStack *in,
                            GPUNodeStack *out)
{
  if (!in[1].link) {
    GPU_node_graph_link(
        GPU_material_node_graph(*mat), "world_normals_get", {GPU_shading_data()}, {&in[1].link});
  }

  return GPU_node_graph_stack_link(GPU_material_node_graph(*mat), node, "node_bevel", in, out);
}

NODE_SHADER_MATERIALX_BEGIN
#ifdef WITH_MATERIALX
{
  /* NOTE: This node isn't supported by MaterialX. */
  return get_input_link("Normal", NodeItem::Type::Vector3);
}
#endif
NODE_SHADER_MATERIALX_END

}  // namespace nodes::node_shader_bevel_cc

/* node type definition */
void register_node_type_sh_bevel()
{
  namespace file_ns = nodes::node_shader_bevel_cc;

  static bke::bNodeType ntype;

  sh_node_type_base(&ntype, "ShaderNodeBevel"_ustr, SH_NODE_BEVEL);
  ntype.ui_name = "Bevel";
  ntype.ui_description =
      "Generates normals with round corners.\nNote: only supported in Cycles, and may slow down "
      "renders";
  ntype.enum_name_legacy = "BEVEL";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.declare = file_ns::node_declare;
  ntype.draw_buttons = file_ns::node_shader_buts_bevel;
  ntype.initfunc = file_ns::node_shader_init_bevel;
  ntype.gpu_fn = file_ns::gpu_shader_bevel;
  ntype.materialx_fn = file_ns::node_shader_materialx;
  ntype.deduplicate_equal = bke::node_equal_common;
  ntype.deduplicate_hash = bke::node_hash_common;

  bke::node_register_type(ntype);
}

}  // namespace blender
