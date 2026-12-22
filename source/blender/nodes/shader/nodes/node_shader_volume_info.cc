/* SPDX-FileCopyrightText: 2005 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shdnodes
 */

#include "node_shader_util.hh"

namespace blender {

namespace nodes::node_shader_volume_info_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_output<decl::Color>("Color"_ustr);
  b.add_output<decl::Float>("Density"_ustr);
  b.add_output<decl::Float>("Flame"_ustr);
  b.add_output<decl::Float>("Temperature"_ustr);
}

static int node_shader_gpu_volume_info(GPUMaterial *mat,
                                       bNode * /*node*/,
                                       bNodeExecData * /*execdata*/,
                                       GPUNodeStack * /*in*/,
                                       GPUNodeStack *out)
{
  if (out[0].hasoutput) {
    out[0].link = GPU_attribute(mat, CD_AUTO_FROM_NAME, "color");
    GPU_node_graph_link(GPU_material_node_graph(*mat),
                        "node_attribute_color",
                        {GPU_kernel_globals(), out[0].link},
                        {&out[0].link});
  }
  if (out[1].hasoutput) {
    out[1].link = GPU_attribute(mat, CD_AUTO_FROM_NAME, "density");
    GPU_node_graph_link(
        GPU_material_node_graph(*mat), "node_attribute_density", {out[1].link}, {&out[1].link});
  }
  if (out[2].hasoutput) {
    out[2].link = GPU_attribute(mat, CD_AUTO_FROM_NAME, "flame");
    GPU_node_graph_link(
        GPU_material_node_graph(*mat), "node_attribute_flame", {out[2].link}, {&out[2].link});
  }
  if (out[3].hasoutput) {
    out[3].link = GPU_attribute(mat, CD_AUTO_FROM_NAME, "temperature");
    GPU_node_graph_link(GPU_material_node_graph(*mat),
                        "node_attribute_temperature",
                        {GPU_kernel_globals(), out[3].link},
                        {&out[3].link});
  }

  return true;
}

}  // namespace nodes::node_shader_volume_info_cc

void register_node_type_sh_volume_info()
{
  namespace file_ns = nodes::node_shader_volume_info_cc;

  static bke::bNodeType ntype;

  sh_node_type_base(&ntype, "ShaderNodeVolumeInfo"_ustr, SH_NODE_VOLUME_INFO);
  ntype.ui_name = "Volume Info";
  ntype.ui_description = "Read volume data attributes from volume grids";
  ntype.enum_name_legacy = "VOLUME_INFO";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.declare = file_ns::node_declare;
  ntype.gpu_fn = file_ns::node_shader_gpu_volume_info;
  ntype.deduplicate_equal = bke::node_equal_common;
  ntype.deduplicate_hash = bke::node_hash_common;

  bke::node_register_type(ntype);
}

}  // namespace blender
