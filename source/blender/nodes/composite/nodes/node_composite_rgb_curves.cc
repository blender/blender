/* SPDX-FileCopyrightText: 2006 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_math_base.hh"
#include "BLI_math_vector.hh"
#include "BLI_math_vector_types.hh"

#include "FN_multi_function_builder.hh"

#include "NOD_multi_function.hh"

#include "DNA_color_types.h"

#include "BKE_colortools.hh"
#include "BKE_node.hh"

#include "GPU_material.hh"

#include "COM_result.hh"

#include "node_composite_util.hh"

namespace blender::nodes::node_composite_rgb_curves_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.is_function_node();
  b.add_input<decl::Color>("Image"_ustr)
      .default_value({1.0f, 1.0f, 1.0f, 1.0f})
      .description("Image/Color input on which RGB color transformation will be applied");
  b.add_input<decl::Float>("Factor"_ustr, "Fac"_ustr)
      .default_value(1.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description("Amount of influence the node exerts on the image");
  b.add_input<decl::Color>("Black Level"_ustr)
      .default_value({0.0f, 0.0f, 0.0f, 1.0f})
      .description("Input color that should be mapped to black");
  b.add_input<decl::Color>("White Level"_ustr)
      .default_value({1.0f, 1.0f, 1.0f, 1.0f})
      .description("Input color that should be mapped to white");
  b.add_output<decl::Color>("Image"_ustr);
}

static void node_init(bNodeTree * /*ntree*/, bNode *node)
{
  node->storage = BKE_curvemapping_add(4, 0.0f, 0.0f, 1.0f, 1.0f);
}

using namespace blender::compositor;

static CurveMapping *get_curve_mapping(const bNode &node)
{
  return static_cast<CurveMapping *>(node.storage);
}

static int node_gpu_material(GPUMaterial *material,
                             bNode *node,
                             bNodeExecData * /*execdata*/,
                             GPUNodeStack *inputs,
                             GPUNodeStack *outputs)
{
  CurveMapping *curve_mapping = get_curve_mapping(*node);

  BKE_curvemapping_init(curve_mapping);
  BKE_curvemapping_premultiply(curve_mapping, true);
  float *band_values;
  int band_size;
  BKE_curvemapping_table_RGBA(curve_mapping, &band_values, &band_size);
  float band_layer;
  GPUNodeLink *band_texture = GPU_color_band(material, band_size, band_values, &band_layer);

  float start_slopes[CM_TOT];
  float end_slopes[CM_TOT];
  BKE_curvemapping_compute_slopes(curve_mapping, start_slopes, end_slopes);
  float range_minimums[CM_TOT];
  BKE_curvemapping_get_range_minimums(curve_mapping, range_minimums);
  float range_dividers[CM_TOT];
  BKE_curvemapping_compute_range_dividers(curve_mapping, range_dividers);

  if (curve_mapping->tone == CURVE_TONE_FILMLIKE) {
    return GPU_node_graph_stack_link(GPU_material_node_graph(*material),
                                     node,
                                     "curves_film_like_compositor",
                                     inputs,
                                     outputs,
                                     {band_texture,
                                      GPU_constant(band_layer),
                                      GPU_uniform(range_minimums[3]),
                                      GPU_uniform(range_dividers[3]),
                                      GPU_uniform(start_slopes[3]),
                                      GPU_uniform(end_slopes[3])});
  }

  GPU_node_graph_link(
      GPU_material_node_graph(*material),
      "clamp_value",
      {GPU_node_get_input_link(*node, inputs, "Fac"), GPU_constant(0.0f), GPU_constant(1.0f)},
      {&GPU_node_get_input(*node, inputs, "Fac").link});

  /* If the RGB curves do nothing, use a function that skips RGB computations. */
  if (BKE_curvemapping_is_map_identity(curve_mapping, 0) &&
      BKE_curvemapping_is_map_identity(curve_mapping, 1) &&
      BKE_curvemapping_is_map_identity(curve_mapping, 2))
  {
    return GPU_node_graph_stack_link(GPU_material_node_graph(*material),
                                     node,
                                     "curves_combined_only_compositor",
                                     inputs,
                                     outputs,
                                     {band_texture,
                                      GPU_constant(band_layer),
                                      GPU_uniform(range_minimums[3]),
                                      GPU_uniform(range_dividers[3]),
                                      GPU_uniform(start_slopes[3]),
                                      GPU_uniform(end_slopes[3])});
  }

  return GPU_node_graph_stack_link(GPU_material_node_graph(*material),
                                   node,
                                   "curves_combined_rgb_compositor",
                                   inputs,
                                   outputs,
                                   {band_texture,
                                    GPU_constant(band_layer),
                                    GPU_uniform(float4(range_minimums)),
                                    GPU_uniform(float4(range_dividers)),
                                    GPU_uniform(float4(start_slopes)),
                                    GPU_uniform(float4(end_slopes))});
}

static float4 curves_rgba(const CurveMapping *curve_mapping,
                          const float4 &color,
                          const float factor,
                          const float4 &black,
                          const float4 &white)
{
  float3 black_white_scale;
  BKE_curvemapping_set_black_white_ex(black, white, black_white_scale);

  float3 result;
  BKE_curvemapping_evaluateRGBF_ex(curve_mapping, result, color, black, black_white_scale);
  return float4(math::interpolate(color.xyz(), result, math::clamp(factor, 0.0f, 1.0f)), color.w);
}

using compositor::Color;

static void node_build_multi_function(nodes::NodeMultiFunctionBuilder &builder)
{
  CurveMapping *curve_mapping = get_curve_mapping(builder.node());
  BKE_curvemapping_init(curve_mapping);
  BKE_curvemapping_premultiply(curve_mapping, true);

  builder.construct_and_set_matching_fn_cb([&]() {
    return mf::build::SI4_SO<Color, float, Color, Color, Color>(
        "RGB Curves",
        /* Take ownership of the tree because it contains the curve mapping. */
        [curve_mapping, tree = builder.shared_tree()](const Color &color,
                                                      const float factor,
                                                      const Color &black,
                                                      const Color &white) -> Color {
          return Color(
              curves_rgba(curve_mapping, float4(color), factor, float4(black), float4(white)));
        },
        mf::build::exec_presets::SomeSpanOrSingle<0>());
  });
}

static void node_register()
{
  static bke::bNodeType ntype;

  cmp_node_type_base(&ntype, "CompositorNodeCurveRGB"_ustr, CMP_NODE_CURVE_RGB);
  ntype.ui_name = "RGB Curves";
  ntype.ui_description = "Perform level adjustments on each color channel of an image";
  ntype.enum_name_legacy = "CURVE_RGB";
  ntype.nclass = NODE_CLASS_OP_COLOR;
  ntype.declare = node_declare;
  ntype.default_width = bke::NodeWidth::_200;
  ntype.initfunc = node_init;
  bke::node_type_storage(ntype, "CurveMapping", node_free_curves, node_copy_curves);
  ntype.gpu_fn = node_gpu_material;
  ntype.build_multi_function = node_build_multi_function;

  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_composite_rgb_curves_cc
