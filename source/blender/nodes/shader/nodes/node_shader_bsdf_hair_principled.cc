/* SPDX-FileCopyrightText: 2018 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shdnodes
 */

#include "BLI_string.hh"

#include "node_shader_util.hh"
#include "node_util.hh"

#include "UI_interface_layout.hh"
#include "UI_resources.hh"

namespace blender {

namespace nodes::node_shader_bsdf_hair_principled_cc {

/* Color, melanin and absorption coefficient default to approximately same brownish hair. */
static void node_declare(NodeDeclarationBuilder &b)
{
  auto set_parametrization_reflectance = [](bNode &node) {
    static_cast<NodeShaderHairPrincipled *>(node.storage)->parametrization =
        SHD_PRINCIPLED_HAIR_REFLECTANCE;
  };
  auto set_parametrization_pigment_concentration = [](bNode &node) {
    static_cast<NodeShaderHairPrincipled *>(node.storage)->parametrization =
        SHD_PRINCIPLED_HAIR_PIGMENT_CONCENTRATION;
  };
  auto set_parametrization_direct_absorption = [](bNode &node) {
    static_cast<NodeShaderHairPrincipled *>(node.storage)->parametrization =
        SHD_PRINCIPLED_HAIR_DIRECT_ABSORPTION;
  };
  auto set_model_huang = [](bNode &node) {
    static_cast<NodeShaderHairPrincipled *>(node.storage)->model = SHD_PRINCIPLED_HAIR_HUANG;
  };
  auto set_model_chiang = [](bNode &node) {
    static_cast<NodeShaderHairPrincipled *>(node.storage)->model = SHD_PRINCIPLED_HAIR_CHIANG;
  };

  const bNodeTree *ntree = b.tree_or_null();
  const bool is_gpu_internal = ntree && (ntree->flag & NTREE_IS_GPU_SHADER_INTERNAL);

  b.add_input<decl::Color>("Color"_ustr)
      .default_value({0.017513f, 0.005763f, 0.002059f, 1.0f})
      .description("The RGB color of the strand. Only used in Direct Coloring")
      .make_available(set_parametrization_reflectance);
  b.add_input<decl::Float>("Melanin"_ustr)
      .default_value(0.8f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description("Hair pigment. Specify its absolute quantity between 0 and 1")
      .make_available(set_parametrization_pigment_concentration);
  b.add_input<decl::Float>("Melanin Redness"_ustr)
      .default_value(1.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description(
          "Fraction of pheomelanin in melanin, gives yellowish to reddish color, as opposed to "
          "the brownish to black color of eumelanin")
      .make_available(set_parametrization_pigment_concentration);
  b.add_input<decl::Color>("Tint"_ustr)
      .default_value({1.0f, 1.0f, 1.0f, 1.0f})
      .description("Additional color used for dyeing the hair")
      .make_available(set_parametrization_pigment_concentration);
  b.add_input<decl::Vector>("Absorption Coefficient"_ustr)
      .default_value({0.245531f, 0.52f, 1.365f})
      .min(0.0f)
      .max(1000.0f)
      .description(
          "Specifies energy absorption per unit length as light passes through the hair. A higher "
          "value leads to a darker color")
      .make_available(set_parametrization_direct_absorption);
  b.add_input<decl::Float>("Aspect Ratio"_ustr)
      .default_value(0.85f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description(
          "The ratio of the minor axis to the major axis of an elliptical cross-section. "
          "Recommended values are 0.8~1 for Asian hair, 0.65~0.9 for Caucasian hair, 0.5~0.65 for "
          "African hair. The major axis is aligned with the curve normal, which is not supported "
          "in particle hair")
      .make_available(set_model_huang);
  b.add_input<decl::Float>("Roughness"_ustr)
      .default_value(0.3f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description("Hair roughness. A low value leads to a metallic look");
  b.add_input<decl::Float>("Radial Roughness"_ustr)
      .default_value(0.3f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .make_available(set_model_chiang);
  b.add_input<decl::Float>("Coat"_ustr)
      .default_value(0.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description(
          "Simulate a shiny coat by reducing the roughness to the given factor only for the first "
          "light bounce (diffuse). Range [0, 1] is equivalent to a reduction of [0%, 100%] of the "
          "original roughness")
      .make_available(set_model_chiang);
  b.add_input<decl::Float>("IOR"_ustr)
      .default_value(1.55f)
      .min(0.0f)
      .max(1000.0f)
      .description(
          "Index of refraction determines how much the ray is bent. At 1.0 rays pass straight "
          "through "
          "like in a transparent material; higher values cause larger deflection in angle. "
          "Default "
          "value is 1.55 (the IOR of keratin)");
  b.add_input<decl::Float>("Offset"_ustr)
      .default_value(2.0f * float(M_PI) / 180.0f)
      .min(-M_PI_2)
      .max(M_PI_2)
      .subtype(PROP_ANGLE)
      .description(
          "The tilt angle of the cuticle scales (the outermost part of the hair). They are always "
          "tilted towards the hair root. The value is usually between 2 and 4 for human hair");
  b.add_input<decl::Float>("Random Color"_ustr)
      .default_value(0.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description("Vary the melanin concentration for each strand")
      .make_available(set_parametrization_pigment_concentration);
  b.add_input<decl::Float>("Random Roughness"_ustr)
      .default_value(0.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description("Vary roughness values for each strand");
  b.add_input<decl::Float>("Random"_ustr).default_input_type(NODE_DEFAULT_INPUT_AUTO);
  b.add_input<decl::Float>("Weight"_ustr).available(is_gpu_internal);
  b.add_input<decl::Float>("Reflection"_ustr, "R lobe"_ustr)
      .default_value(1.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description(
          "Optional factor for modulating the first light bounce off the hair surface. The color "
          "of this component is always white. Keep this 1.0 for physical correctness")
      .make_available(set_model_huang);
  b.add_input<decl::Float>("Transmission"_ustr, "TT lobe"_ustr)
      .default_value(1.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description(
          "Optional factor for modulating the transmission component. Picks up the color of the "
          "pigment inside the hair. Keep this 1.0 for physical correctness")
      .make_available(set_model_huang);
  b.add_input<decl::Float>("Secondary Reflection"_ustr, "TRT lobe"_ustr)
      .default_value(1.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description(
          "Optional factor for modulating the component which is transmitted into the hair, "
          "reflected off the backside of the hair and then transmitted out of the hair. This "
          "component is oriented approximately around the incoming direction, and picks up the "
          "color of the pigment inside the hair. Keep this 1.0 for physical correctness")
      .make_available(set_model_huang);
  b.add_output<decl::Shader>("BSDF"_ustr);
}

static void node_shader_buts_principled_hair(ui::Layout &layout, bContext * /*C*/, PointerRNA *ptr)
{
  layout.prop(ptr, "model", ui::ITEM_R_SPLIT_EMPTY_NAME, "", ICON_NONE);
  layout.prop(ptr, "parametrization", ui::ITEM_R_SPLIT_EMPTY_NAME, "", ICON_NONE);
}

/* Initialize custom properties. */
static void node_shader_init_hair_principled(bNodeTree * /*ntree*/, bNode *node)
{
  NodeShaderHairPrincipled *data = MEM_new<NodeShaderHairPrincipled>(__func__);

  data->model = SHD_PRINCIPLED_HAIR_CHIANG;
  data->parametrization = SHD_PRINCIPLED_HAIR_REFLECTANCE;

  node->storage = data;
}

/* Triggers (in)visibility of some sockets when changing the parametrization or the model. */
static void node_shader_update_hair_principled(bNodeTree *ntree, bNode *node)
{
  NodeShaderHairPrincipled *data = static_cast<NodeShaderHairPrincipled *>(node->storage);

  int parametrization = data->parametrization;
  int model = data->model;

  for (bNodeSocket &sock : node->inputs) {
    if (STREQ(sock.name, "Color")) {
      bke::node_set_socket_availability(
          *ntree, sock, parametrization == SHD_PRINCIPLED_HAIR_REFLECTANCE);
    }
    else if (STREQ(sock.name, "Melanin")) {
      bke::node_set_socket_availability(
          *ntree, sock, parametrization == SHD_PRINCIPLED_HAIR_PIGMENT_CONCENTRATION);
    }
    else if (STREQ(sock.name, "Melanin Redness")) {
      bke::node_set_socket_availability(
          *ntree, sock, parametrization == SHD_PRINCIPLED_HAIR_PIGMENT_CONCENTRATION);
    }
    else if (STREQ(sock.name, "Tint")) {
      bke::node_set_socket_availability(
          *ntree, sock, parametrization == SHD_PRINCIPLED_HAIR_PIGMENT_CONCENTRATION);
    }
    else if (STREQ(sock.name, "Absorption Coefficient")) {
      bke::node_set_socket_availability(
          *ntree, sock, parametrization == SHD_PRINCIPLED_HAIR_DIRECT_ABSORPTION);
    }
    else if (STREQ(sock.name, "Random Color")) {
      bke::node_set_socket_availability(
          *ntree, sock, parametrization == SHD_PRINCIPLED_HAIR_PIGMENT_CONCENTRATION);
    }
    else if (STREQ(sock.name, "Radial Roughness")) {
      bke::node_set_socket_availability(*ntree, sock, model == SHD_PRINCIPLED_HAIR_CHIANG);
    }
    else if (STREQ(sock.name, "Coat")) {
      bke::node_set_socket_availability(*ntree, sock, model == SHD_PRINCIPLED_HAIR_CHIANG);
    }
    else if (STREQ(sock.name, "Aspect Ratio")) {
      bke::node_set_socket_availability(*ntree, sock, model == SHD_PRINCIPLED_HAIR_HUANG);
    }
    else if (STR_ELEM(sock.name, "Reflection", "Transmission", "Secondary Reflection")) {
      bke::node_set_socket_availability(*ntree, sock, model == SHD_PRINCIPLED_HAIR_HUANG);
    }
  }
}

static int node_shader_gpu_hair_principled(GPUMaterial *mat,
                                           bNode *node,
                                           bNodeExecData * /*execdata*/,
                                           GPUNodeStack *in,
                                           GPUNodeStack *out)
{
  GPU_material_flag_set(mat, GPU_MATFLAG_DIFFUSE);

  return GPU_node_graph_stack_link(GPU_material_node_graph(*mat),
                                   node,
                                   "node_bsdf_hair_principled",
                                   in,
                                   out,
                                   {GPU_kernel_globals(), GPU_shading_data()});
}

}  // namespace nodes::node_shader_bsdf_hair_principled_cc

/* node type definition */
void register_node_type_sh_bsdf_hair_principled()
{
  namespace file_ns = nodes::node_shader_bsdf_hair_principled_cc;

  static bke::bNodeType ntype;

  sh_node_type_base(&ntype, "ShaderNodeBsdfHairPrincipled"_ustr, SH_NODE_BSDF_HAIR_PRINCIPLED);
  ntype.ui_name = "Principled Hair BSDF";
  ntype.ui_description = "Physically-based, easy-to-use shader for rendering hair and fur";
  ntype.enum_name_legacy = "BSDF_HAIR_PRINCIPLED";
  ntype.nclass = NODE_CLASS_SHADER;
  ntype.declare = file_ns::node_declare;
  ntype.gather_link_search_ops = search_link_ops_for_shader_bsdf_node;
  ntype.add_ui_poll = object_not_eevee_shader_nodes_poll;
  ntype.draw_buttons = file_ns::node_shader_buts_principled_hair;
  ntype.default_width = bke::NodeWidth::_240;
  ntype.initfunc = file_ns::node_shader_init_hair_principled;
  ntype.updatefunc = file_ns::node_shader_update_hair_principled;
  ntype.gpu_fn = file_ns::node_shader_gpu_hair_principled;
  bke::node_type_storage(ntype,
                         "NodeShaderHairPrincipled",
                         node_free_standard_storage<NodeShaderHairPrincipled>,
                         node_copy_standard_storage<NodeShaderHairPrincipled>);

  bke::node_register_type(ntype);
}

}  // namespace blender
