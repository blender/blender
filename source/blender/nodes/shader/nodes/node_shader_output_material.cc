/* SPDX-FileCopyrightText: 2005 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shdnodes
 */

#include "node_shader_util.hh"

namespace blender {

namespace nodes::node_shader_output_material_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Shader>("Surface"_ustr);
  b.add_input<decl::Shader>("Volume"_ustr).translation_context(BLT_I18NCONTEXT_ID_ID);
  b.add_input<decl::Vector>("Displacement"_ustr).default_input_type(NODE_DEFAULT_INPUT_AUTO);
  b.add_input<decl::Float>("Thickness"_ustr).default_input_type(NODE_DEFAULT_INPUT_AUTO);
}

static int node_shader_gpu_output_material(GPUMaterial *mat,
                                           bNode * /*node*/,
                                           bNodeExecData * /*execdata*/,
                                           GPUNodeStack *in,
                                           GPUNodeStack * /*out*/)
{
  GPUNodeLink *outlink_surface, *outlink_volume, *outlink_displacement, *outlink_thickness;
  /* Passthrough node in order to do the right socket conversions (important for displacement). */
  if (in[0].link) {
    GPU_node_graph_link(GPU_material_node_graph(*mat),
                        "node_output_material_surface",
                        {in[0].link},
                        {&outlink_surface});
    GPU_material_output_surface(mat, outlink_surface);
  }
  if (in[1].link) {
    GPU_node_graph_link(GPU_material_node_graph(*mat),
                        "node_output_material_volume",
                        {in[1].link},
                        {&outlink_volume});
    GPU_material_output_volume(mat, outlink_volume);
  }
  if (in[2].link) {
    GPU_node_graph_link(GPU_material_node_graph(*mat),
                        "node_output_material_displacement",
                        {in[2].link},
                        {&outlink_displacement});
    GPU_material_output_displacement(mat, outlink_displacement);
  }
  if (in[3].link) {
    GPU_node_graph_link(GPU_material_node_graph(*mat),
                        "node_output_material_thickness",
                        {in[3].link, GPU_kernel_globals(), GPU_shading_data()},
                        {&outlink_thickness});
    GPU_material_output_thickness(mat, outlink_thickness);
  }
  return true;
}

NODE_SHADER_MATERIALX_BEGIN
#ifdef WITH_MATERIALX
{
  NodeItem surface = get_input_link("Surface", NodeItem::Type::SurfaceShader);
  if (!surface) {
    NodeItem bsdf = get_input_link("Surface", NodeItem::Type::BSDF);
    NodeItem edf = get_input_link("Surface", NodeItem::Type::EDF);
    if (bsdf || edf) {
      NodeItem opacity = get_input_link("Surface", NodeItem::Type::SurfaceOpacity);
      surface = create_node("surface",
                            NodeItem::Type::SurfaceShader,
                            {{"bsdf", bsdf}, {"edf", edf}, {"opacity", opacity}});
    }
  }

  /* Displacement cannot be enabled just yet.
   * - Verify coordinate system for Tangent Space displacement maps
   * - Wait on fix for scalar displacement (present in USD 2408+)
   */
  // NodeItem displacement = get_input_link("Displacement", NodeItem::Type::DisplacementShader);
  // return create_node("surfacematerial",
  //                    NodeItem::Type::Material,
  //                    {{"surfaceshader", surface}, {"displacementshader", displacement}});
  return create_node("surfacematerial", NodeItem::Type::Material, {{"surfaceshader", surface}});
}
#endif
NODE_SHADER_MATERIALX_END

}  // namespace nodes::node_shader_output_material_cc

/* node type definition */
void register_node_type_sh_output_material()
{
  namespace file_ns = nodes::node_shader_output_material_cc;

  static bke::bNodeType ntype;

  sh_node_type_base(&ntype, "ShaderNodeOutputMaterial"_ustr, SH_NODE_OUTPUT_MATERIAL);
  ntype.ui_name = "Material Output";
  ntype.ui_description = "Output surface material information for use in rendering";
  ntype.enum_name_legacy = "OUTPUT_MATERIAL";
  ntype.nclass = NODE_CLASS_OUTPUT;
  ntype.declare = file_ns::node_declare;
  ntype.add_ui_poll = object_shader_nodes_poll;
  ntype.gpu_fn = file_ns::node_shader_gpu_output_material;
  ntype.materialx_fn = file_ns::node_shader_materialx;

  ntype.no_muting = true;

  bke::node_register_type(ntype);
}

}  // namespace blender
