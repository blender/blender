/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_math_color_c.hh"

#include "FN_multi_function_builder.hh"

#include "NOD_multi_function.hh"

#include "GPU_material.hh"

#include "COM_result.hh"

#include "node_composite_util.hh"

namespace blender::nodes::node_composite_separate_color_cc {

NODE_STORAGE_FUNCS(NodeCMPCombSepColor)

static void node_init(bNodeTree * /*ntree*/, bNode *node)
{
  NodeCMPCombSepColor *data = MEM_new<NodeCMPCombSepColor>(__func__);
  data->mode = CMP_NODE_COMBSEP_COLOR_RGB;
  data->ycc_mode = BLI_YCC_ITU_BT709;
  node->storage = data;
}

static void node_declare(NodeDeclarationBuilder &b)
{
  b.is_function_node();
  b.add_input<decl::Color>("Image"_ustr).default_value({1.0f, 1.0f, 1.0f, 1.0f});
  b.add_output<decl::Float>("Red"_ustr).label_fn([](const bNode &node) {
    switch (node_storage(node).mode) {
      case CMP_NODE_COMBSEP_COLOR_RGB:
      default:
        return IFACE_("Red");
      case CMP_NODE_COMBSEP_COLOR_HSV:
      case CMP_NODE_COMBSEP_COLOR_HSL:
        return IFACE_("Hue");
      case CMP_NODE_COMBSEP_COLOR_YCC:
      case CMP_NODE_COMBSEP_COLOR_YUV:
        return IFACE_("Y");
    }
  });
  b.add_output<decl::Float>("Green"_ustr).label_fn([](const bNode &node) {
    switch (node_storage(node).mode) {
      case CMP_NODE_COMBSEP_COLOR_RGB:
      default:
        return IFACE_("Green");
      case CMP_NODE_COMBSEP_COLOR_HSV:
      case CMP_NODE_COMBSEP_COLOR_HSL:
        return IFACE_("Saturation");
      case CMP_NODE_COMBSEP_COLOR_YCC:
        return IFACE_("Cb");
      case CMP_NODE_COMBSEP_COLOR_YUV:
        return IFACE_("U");
    }
  });
  b.add_output<decl::Float>("Blue"_ustr).label_fn([](const bNode &node) {
    switch (node_storage(node).mode) {
      case CMP_NODE_COMBSEP_COLOR_RGB:
      default:
        return IFACE_("Blue");
      case CMP_NODE_COMBSEP_COLOR_HSV:
        return CTX_IFACE_(BLT_I18NCONTEXT_COLOR, "Value");
      case CMP_NODE_COMBSEP_COLOR_HSL:
        return IFACE_("Lightness");
      case CMP_NODE_COMBSEP_COLOR_YCC:
        return IFACE_("Cr");
      case CMP_NODE_COMBSEP_COLOR_YUV:
        return IFACE_("V");
    }
  });
  b.add_output<decl::Float>("Alpha"_ustr);
}

static int node_gpu_material(GPUMaterial *material,
                             bNode *node,
                             bNodeExecData * /*execdata*/,
                             GPUNodeStack *inputs,
                             GPUNodeStack *outputs)
{
  switch (node_storage(*node).mode) {
    case CMP_NODE_COMBSEP_COLOR_RGB:
      return GPU_node_graph_stack_link(GPU_material_node_graph(*material),
                                       node,
                                       "node_composite_separate_rgba",
                                       inputs,
                                       outputs);
    case CMP_NODE_COMBSEP_COLOR_HSV:
      return GPU_node_graph_stack_link(GPU_material_node_graph(*material),
                                       node,
                                       "node_composite_separate_hsva",
                                       inputs,
                                       outputs);
    case CMP_NODE_COMBSEP_COLOR_HSL:
      return GPU_node_graph_stack_link(GPU_material_node_graph(*material),
                                       node,
                                       "node_composite_separate_hsla",
                                       inputs,
                                       outputs);
    case CMP_NODE_COMBSEP_COLOR_YUV:
      return GPU_node_graph_stack_link(GPU_material_node_graph(*material),
                                       node,
                                       "node_composite_separate_yuva_itu_709",
                                       inputs,
                                       outputs);
    case CMP_NODE_COMBSEP_COLOR_YCC:
      switch (node_storage(*node).ycc_mode) {
        case BLI_YCC_ITU_BT601:
          return GPU_node_graph_stack_link(GPU_material_node_graph(*material),
                                           node,
                                           "node_composite_separate_ycca_itu_601",
                                           inputs,
                                           outputs);
        case BLI_YCC_ITU_BT709:
          return GPU_node_graph_stack_link(GPU_material_node_graph(*material),
                                           node,
                                           "node_composite_separate_ycca_itu_709",
                                           inputs,
                                           outputs);
        case BLI_YCC_JFIF_0_255:
          return GPU_node_graph_stack_link(GPU_material_node_graph(*material),
                                           node,
                                           "node_composite_separate_ycca_jpeg",
                                           inputs,
                                           outputs);
      }
  }

  return false;
}

using compositor::Color;

static void node_build_multi_function(nodes::NodeMultiFunctionBuilder &builder)
{
  static auto rgba_function = mf::build::SI1_SO4<Color, float, float, float, float>(
      "Separate Color RGBA",
      [](const Color &color, float &r, float &g, float &b, float &a) -> void {
        r = color.r;
        g = color.g;
        b = color.b;
        a = color.a;
      },
      mf::build::exec_presets::AllSpanOrSingle());

  static auto hsva_function = mf::build::SI1_SO4<Color, float, float, float, float>(
      "Separate Color HSVA",
      [](const Color &color, float &h, float &s, float &v, float &a) -> void {
        rgb_to_hsv(color.r, color.g, color.b, &h, &s, &v);
        a = color.a;
      },
      mf::build::exec_presets::AllSpanOrSingle());

  static auto hsla_function = mf::build::SI1_SO4<Color, float, float, float, float>(
      "Separate Color HSLA",
      [](const Color &color, float &h, float &s, float &l, float &a) -> void {
        rgb_to_hsl(color.r, color.g, color.b, &h, &s, &l);
        a = color.a;
      },
      mf::build::exec_presets::AllSpanOrSingle());

  static auto yuva_function = mf::build::SI1_SO4<Color, float, float, float, float>(
      "Separate Color YUVA",
      [](const Color &color, float &y, float &u, float &v, float &a) -> void {
        rgb_to_yuv(color.r, color.g, color.b, &y, &u, &v, BLI_YUV_ITU_BT709);
        a = color.a;
      },
      mf::build::exec_presets::AllSpanOrSingle());

  static auto ycca_itu_601_function = mf::build::SI1_SO4<Color, float, float, float, float>(
      "Separate Color YCCA ITU 601",
      [](const Color &color, float &y, float &cb, float &cr, float &a) -> void {
        rgb_to_ycc(color.r, color.g, color.b, &y, &cb, &cr, BLI_YCC_ITU_BT601);
        y /= 255.0f;
        cb /= 255.0f;
        cr /= 255.0f;
        a = color.a;
      },
      mf::build::exec_presets::AllSpanOrSingle());

  static auto ycca_itu_709_function = mf::build::SI1_SO4<Color, float, float, float, float>(
      "Separate Color YCCA ITU 709",
      [](const Color &color, float &y, float &cb, float &cr, float &a) -> void {
        rgb_to_ycc(color.r, color.g, color.b, &y, &cb, &cr, BLI_YCC_ITU_BT709);
        y /= 255.0f;
        cb /= 255.0f;
        cr /= 255.0f;
        a = color.a;
      },
      mf::build::exec_presets::AllSpanOrSingle());

  static auto ycca_jpeg_function = mf::build::SI1_SO4<Color, float, float, float, float>(
      "Separate Color YCCA JPEG",
      [](const Color &color, float &y, float &cb, float &cr, float &a) -> void {
        rgb_to_ycc(color.r, color.g, color.b, &y, &cb, &cr, BLI_YCC_JFIF_0_255);
        y /= 255.0f;
        cb /= 255.0f;
        cr /= 255.0f;
        a = color.a;
      },
      mf::build::exec_presets::AllSpanOrSingle());

  switch (node_storage(builder.node()).mode) {
    case CMP_NODE_COMBSEP_COLOR_RGB:
      builder.set_matching_fn(rgba_function);
      break;
    case CMP_NODE_COMBSEP_COLOR_HSV:
      builder.set_matching_fn(hsva_function);
      break;
    case CMP_NODE_COMBSEP_COLOR_HSL:
      builder.set_matching_fn(hsla_function);
      break;
    case CMP_NODE_COMBSEP_COLOR_YUV:
      builder.set_matching_fn(yuva_function);
      break;
    case CMP_NODE_COMBSEP_COLOR_YCC:
      switch (node_storage(builder.node()).ycc_mode) {
        case BLI_YCC_ITU_BT601:
          builder.set_matching_fn(ycca_itu_601_function);
          break;
        case BLI_YCC_ITU_BT709:
          builder.set_matching_fn(ycca_itu_709_function);
          break;
        case BLI_YCC_JFIF_0_255:
          builder.set_matching_fn(ycca_jpeg_function);
          break;
      }
  }
}

static void node_register()
{
  static bke::bNodeType ntype;

  cmp_node_type_base(&ntype, "CompositorNodeSeparateColor"_ustr, CMP_NODE_SEPARATE_COLOR);
  ntype.ui_name = "Separate Color";
  ntype.ui_description = "Split an image into its composite color channels";
  ntype.enum_name_legacy = "SEPARATE_COLOR";
  ntype.nclass = NODE_CLASS_CONVERTER;
  ntype.declare = node_declare;
  ntype.initfunc = node_init;
  bke::node_type_storage(ntype,
                         "NodeCMPCombSepColor",
                         node_free_standard_storage<NodeCMPCombSepColor>,
                         node_copy_standard_storage<NodeCMPCombSepColor>);
  ntype.gpu_fn = node_gpu_material;
  ntype.build_multi_function = node_build_multi_function;

  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_composite_separate_color_cc
