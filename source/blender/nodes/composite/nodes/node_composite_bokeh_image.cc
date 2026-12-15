/* SPDX-FileCopyrightText: 2006 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_math_base.hh"
#include "BLI_math_vector_types.hh"

#include "COM_bokeh_kernel.hh"
#include "COM_node_operation.hh"

#include "node_composite_util.hh"

namespace blender::nodes::node_composite_bokeh_image_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Int>("Flaps"_ustr)
      .default_value(5)
      .min(3)
      .max(24)
      .description("The number of flaps in the bokeh");
  b.add_input<decl::Float>("Angle"_ustr)
      .default_value(0.0f)
      .subtype(PROP_ANGLE)
      .description("The angle of the bokeh");
  b.add_input<decl::Float>("Roundness"_ustr)
      .default_value(0.0f)
      .min(0.0f)
      .max(1.0f)
      .subtype(PROP_FACTOR)
      .description(
          "Specifies how round the bokeh is, maximum roundness produces a circular bokeh");
  b.add_input<decl::Float>("Catadioptric Size"_ustr)
      .default_value(0.0f)
      .subtype(PROP_FACTOR)
      .min(0.0f)
      .max(1.0f)
      .description("Specifies the size of the catadioptric iris, zero means no iris");
  b.add_input<decl::Float>("Color Shift"_ustr)
      .default_value(0.0f)
      .subtype(PROP_FACTOR)
      .min(-1.0f)
      .max(1.0f)
      .description(
          "Specifies the amount of color shifting. 1 means maximum shifting towards blue while -1 "
          "means maximum shifting toward red");

  b.add_output<decl::Color>("Image"_ustr).structure_type(StructureType::Dynamic);
}

static void node_init(bNodeTree * /*node_tree*/, bNode *node)
{
  node->flag |= NODE_PREVIEW;
}

using namespace blender::compositor;

class BokehImageOperation : public NodeOperation {
 public:
  using NodeOperation::NodeOperation;

  void execute() override
  {
    const Domain domain = this->compute_domain();

    const Result &bokeh_kernel = this->context().cache_manager().bokeh_kernels.get(
        this->context(),
        domain.data_size,
        this->get_flaps(),
        this->get_angle(),
        this->get_roundness(),
        this->get_catadioptric_size(),
        this->get_color_shift());

    Result &output = this->get_result("Image"_ustr);
    output.share_data(bokeh_kernel);
  }

  Domain compute_domain() override
  {
    return Domain(int2(512));
  }

  int get_flaps()
  {
    return math::clamp(this->get_input("Flaps"_ustr).get_single_value_default<int>(), 3, 24);
  }

  float get_angle()
  {
    return this->get_input("Angle"_ustr).get_single_value_default<float>();
  }

  float get_roundness()
  {
    return math::clamp(
        this->get_input("Roundness"_ustr).get_single_value_default<float>(), 0.0f, 1.0f);
  }

  float get_catadioptric_size()
  {
    return math::clamp(
        this->get_input("Catadioptric Size"_ustr).get_single_value_default<float>(), 0.0f, 1.0f);
  }

  float get_color_shift()
  {
    return math::clamp(
        this->get_input("Color Shift"_ustr).get_single_value_default<float>(), -1.0f, 1.0f);
  }
};

static NodeOperation *get_compositor_operation(Context &context, const bNode &node)
{
  return new BokehImageOperation(context, node);
}

static void node_register()
{
  static bke::bNodeType ntype;

  cmp_node_type_base(&ntype, "CompositorNodeBokehImage"_ustr, CMP_NODE_BOKEHIMAGE);
  ntype.ui_name = "Bokeh Image";
  ntype.ui_description = "Generate image with bokeh shape for use with the Bokeh Blur filter node";
  ntype.enum_name_legacy = "BOKEHIMAGE";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.declare = node_declare;
  ntype.initfunc = node_init;
  ntype.flag |= NODE_PREVIEW;
  ntype.get_compositor_operation = get_compositor_operation;
  ntype.default_width = bke::NodeWidth::_160;

  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_composite_bokeh_image_cc
