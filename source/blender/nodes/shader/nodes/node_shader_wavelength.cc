/* SPDX-FileCopyrightText: 2005 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shdnodes
 */

#include "node_shader_util.hh"

#include "IMB_colormanagement.hh"

namespace blender {

namespace nodes::node_shader_wavelength_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Float>("Wavelength"_ustr)
      .default_value(500.0f)
      .min(380.0f)
      .max(780.0f)
      .subtype(PROP_WAVELENGTH);
  b.add_output<decl::Color>("Color"_ustr);
}

static int node_shader_gpu_wavelength(GPUMaterial *mat,
                                      bNode *node,
                                      bNodeExecData * /*execdata*/,
                                      GPUNodeStack *in,
                                      GPUNodeStack *out)
{
  const int size = CM_TABLE + 1;
  float *data = MEM_new_array_uninitialized<float>(size * 4, "cie_xyz texture");

  IMB_colormanagement_wavelength_to_rgb_table(data, size);

  float layer;
  GPUNodeLink *ramp_texture = GPU_color_band(mat, size, data, &layer);
  return GPU_node_graph_stack_link(GPU_material_node_graph(*mat),
                                   node,
                                   "node_wavelength",
                                   in,
                                   out,
                                   {ramp_texture, GPU_constant(layer)});
}

}  // namespace nodes::node_shader_wavelength_cc

/* node type definition */
void register_node_type_sh_wavelength()
{
  namespace file_ns = nodes::node_shader_wavelength_cc;

  static bke::bNodeType ntype;

  sh_node_type_base(&ntype, "ShaderNodeWavelength"_ustr, SH_NODE_WAVELENGTH);
  ntype.ui_name = "Wavelength";
  ntype.ui_description = "Convert a wavelength value to an RGB value";
  ntype.enum_name_legacy = "WAVELENGTH";
  ntype.nclass = NODE_CLASS_CONVERTER;
  ntype.declare = file_ns::node_declare;
  ntype.default_width = bke::NodeWidth::_160;
  ntype.gpu_fn = file_ns::node_shader_gpu_wavelength;
  ntype.deduplicate_equal = bke::node_equal_common;
  ntype.deduplicate_hash = bke::node_hash_common;

  bke::node_register_type(ntype);
}

}  // namespace blender
