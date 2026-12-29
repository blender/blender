/* SPDX-FileCopyrightText: 2005 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shdnodes
 */

#include "node_shader_util.hh"

namespace blender {

namespace nodes::node_shader_output_light_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Shader>("Surface"_ustr);
}

static int node_shader_gpu_output_light(GPUMaterial *mat,
                                        bNode * /*node*/,
                                        bNodeExecData * /*execdata*/,
                                        GPUNodeStack *in,
                                        GPUNodeStack * /*out*/)
{
  GPUNodeLink *outlink_surface;
  /* Passthrough node in order to do the right socket conversions. */
  if (in[0].link) {
    /* Reuse material output. */
    GPU_node_graph_link(GPU_material_node_graph(*mat),
                        "node_output_material_surface",
                        {in[0].link},
                        {&outlink_surface});
    GPU_material_output_surface(mat, outlink_surface);
  }
  return true;
}

}  // namespace nodes::node_shader_output_light_cc

/* node type definition */
void register_node_type_sh_output_light()
{
  namespace file_ns = nodes::node_shader_output_light_cc;

  static bke::bNodeType ntype;

  sh_node_type_base(&ntype, "ShaderNodeOutputLight"_ustr, SH_NODE_OUTPUT_LIGHT);
  ntype.ui_name = "Light Output";
  ntype.ui_description = "Output light information to a light object";
  ntype.enum_name_legacy = "OUTPUT_LIGHT";
  ntype.nclass = NODE_CLASS_OUTPUT;
  ntype.declare = file_ns::node_declare;
  ntype.add_ui_poll = object_not_eevee_shader_nodes_poll;
  ntype.gpu_fn = file_ns::node_shader_gpu_output_light;

  ntype.no_muting = true;

  bke::node_register_type(ntype);
}

}  // namespace blender
