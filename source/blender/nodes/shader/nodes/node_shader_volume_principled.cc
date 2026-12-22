/* SPDX-FileCopyrightText: 2005 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shdnodes
 */

#include "node_shader_util.hh"

#include "IMB_colormanagement.hh"

namespace blender {

namespace nodes::node_shader_volume_principled_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  const bNodeTree *ntree = b.tree_or_null();
  const bool is_gpu_internal = ntree && (ntree->flag & NTREE_IS_GPU_SHADER_INTERNAL);

  b.add_input<decl::Color>("Color"_ustr).default_value({0.5f, 0.5f, 0.5f, 1.0f});
#define SOCK_COLOR_ID 0
  b.add_input<decl::String>("Color Attribute"_ustr);
#define SOCK_COLOR_ATTR_ID 1
  b.add_input<decl::Float>("Density"_ustr).default_value(1.0f).min(0.0f).max(1000.0f);
#define SOCK_DENSITY_ID 2
  b.add_input<decl::String>("Density Attribute"_ustr).default_value("density");
#define SOCK_DENSITY_ATTR_ID 3
  b.add_input<decl::Float>("Anisotropy"_ustr)
      .default_value(0.0f)
      .min(-1.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR);
#define SOCK_ANISOTROPY_ID 4
  b.add_input<decl::Color>("Absorption Color"_ustr).default_value({0.0f, 0.0f, 0.0f, 1.0f});
#define SOCK_ABSORPTION_COLOR_ID 5
  b.add_input<decl::Float>("Emission Strength"_ustr).default_value(0.0f).min(0.0f).max(1000.0f);
#define SOCK_EMISSION_ID 6
  b.add_input<decl::Color>("Emission Color"_ustr).default_value({1.0f, 1.0f, 1.0f, 1.0f});
#define SOCK_EMISSION_COLOR_ID 7
  b.add_input<decl::Float>("Blackbody Intensity"_ustr)
      .default_value(0.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR);
#define SOCK_BLACKBODY_INTENSITY_ID 8
  b.add_input<decl::Color>("Blackbody Tint"_ustr).default_value({1.0f, 1.0f, 1.0f, 1.0f});
#define SOCK_BLACKBODY_TINT_ID 8
  b.add_input<decl::Float>("Temperature"_ustr)
      .default_value(1000.0f)
      .min(0.0f)
      .max(6500.0f)
      .subtype(PROP_COLOR_TEMPERATURE);
  b.add_input<decl::String>("Temperature Attribute"_ustr).default_value("temperature");
  b.add_input<decl::Float>("Weight"_ustr).available(is_gpu_internal);
  b.add_output<decl::Shader>("Volume"_ustr).translation_context(BLT_I18NCONTEXT_ID_ID);
}

static void attribute_post_process(GPUMaterial *mat,
                                   const char *attribute_name,
                                   GPUNodeLink **attribute_link)
{
  if (STREQ(attribute_name, "color")) {
    GPU_node_graph_link(GPU_material_node_graph(*mat),
                        "node_attribute_color",
                        {GPU_kernel_globals(), *attribute_link},
                        {attribute_link});
  }
  else if (STREQ(attribute_name, "temperature")) {
    GPU_node_graph_link(GPU_material_node_graph(*mat),
                        "node_attribute_temperature",
                        {GPU_kernel_globals(), *attribute_link},
                        {attribute_link});
  }
}

static int node_shader_gpu_volume_principled(GPUMaterial *mat,
                                             bNode *node,
                                             bNodeExecData * /*execdata*/,
                                             GPUNodeStack *in,
                                             GPUNodeStack *out)
{
  /* Test if blackbody intensity is enabled. */
  bool use_blackbody = in[SOCK_BLACKBODY_INTENSITY_ID].socket_not_zero();

  if (in[SOCK_DENSITY_ID].socket_not_zero() && in[SOCK_COLOR_ID].socket_not_black()) {
    /* Consider there is absorption phenomenon when there is scattering since
     * `extinction = scattering + absorption`. */
    GPU_material_flag_set(mat, GPU_MATFLAG_VOLUME_SCATTER | GPU_MATFLAG_VOLUME_ABSORPTION);
  }
  if (in[SOCK_DENSITY_ID].socket_not_zero() && in[SOCK_ABSORPTION_COLOR_ID].socket_not_white()) {
    GPU_material_flag_set(mat, GPU_MATFLAG_VOLUME_ABSORPTION);
  }

  /* Get volume attributes. */
  GPUNodeLink *density = nullptr, *color = nullptr, *temperature = nullptr;

  for (bNodeSocket &sock : node->inputs) {
    if (sock.typeinfo->type != SOCK_STRING) {
      continue;
    }

    bNodeSocketValueString *value = (bNodeSocketValueString *)sock.default_value;
    const char *attribute_name = value->value;
    if (attribute_name[0] == '\0') {
      continue;
    }

    if (STREQ(sock.name, "Density Attribute")) {
      density = GPU_attribute_with_default(mat, CD_AUTO_FROM_NAME, attribute_name, GPU_DEFAULT_1);
      attribute_post_process(mat, attribute_name, &density);
    }
    else if (STREQ(sock.name, "Color Attribute")) {
      color = GPU_attribute_with_default(mat, CD_AUTO_FROM_NAME, attribute_name, GPU_DEFAULT_1);
      attribute_post_process(mat, attribute_name, &color);
    }
    else if (use_blackbody && STREQ(sock.name, "Temperature Attribute")) {
      temperature = GPU_attribute(mat, CD_AUTO_FROM_NAME, attribute_name);
      attribute_post_process(mat, attribute_name, &temperature);
    }
  }

  /* Default values if attributes not found. */
  if (!density) {
    density = GPU_constant(float4(1.0f));
  }
  if (!color) {
    color = GPU_constant(float4(1.0f));
  }
  if (!temperature) {
    temperature = GPU_constant(float4(1.0f));
  }

  /* Create blackbody spectrum. */
  const int size = CM_TABLE + 1;
  float *data, layer;
  if (use_blackbody) {
    data = MEM_new_array_uninitialized<float>(size * 4, "blackbody texture");
    IMB_colormanagement_blackbody_temperature_to_rgb_table(data, size, 800.0f, 12000.0f);
  }
  else {
    data = MEM_new_array_zeroed<float>(size * 4, "blackbody black");
  }
  GPUNodeLink *spectrummap = GPU_color_band(mat, size, data, &layer);

  return GPU_node_graph_stack_link(GPU_material_node_graph(*mat),
                                   node,
                                   "node_volume_principled",
                                   in,
                                   out,
                                   {density,
                                    color,
                                    temperature,
                                    spectrummap,
                                    GPU_constant(layer),
                                    GPU_kernel_globals(),
                                    GPU_shading_data()});
}

#undef SOCK_COLOR_ID
#undef SOCK_COLOR_ATTR_ID
#undef SOCK_DENSITY_ID
#undef SOCK_DENSITY_ATTR_ID
#undef SOCK_ANISOTROPY_ID
#undef SOCK_ABSORPTION_COLOR_ID
#undef SOCK_EMISSION_ID
#undef SOCK_EMISSION_COLOR_ID
#undef SOCK_BLACKBODY_INTENSITY_ID
#undef SOCK_BLACKBODY_TINT_ID

}  // namespace nodes::node_shader_volume_principled_cc

/* node type definition */
void register_node_type_sh_volume_principled()
{
  namespace file_ns = nodes::node_shader_volume_principled_cc;

  static bke::bNodeType ntype;

  sh_node_type_base(&ntype, "ShaderNodeVolumePrincipled"_ustr, SH_NODE_VOLUME_PRINCIPLED);
  ntype.ui_name = "Principled Volume";
  ntype.ui_description = "Combine all volume shading components into a single easy to use node";
  ntype.enum_name_legacy = "PRINCIPLED_VOLUME";
  ntype.nclass = NODE_CLASS_SHADER;
  ntype.declare = file_ns::node_declare;
  ntype.gather_link_search_ops = search_link_ops_for_shader_bsdf_node;
  ntype.default_width = bke::NodeWidth::_240;
  ntype.gpu_fn = file_ns::node_shader_gpu_volume_principled;

  bke::node_register_type(ntype);
}

}  // namespace blender
