/* SPDX-FileCopyrightText: 2021 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "UI_interface_layout.hh"
#include "UI_resources.hh"

#include "IMB_colormanagement.hh"

#include "GPU_shader.hh"

#include "COM_meta_data.hh"
#include "COM_node_operation.hh"
#include "COM_ocio_color_space_conversion_shader.hh"
#include "COM_utilities.hh"

#include "node_composite_util.hh"

namespace blender::nodes::node_composite_convert_color_space_cc {

NODE_STORAGE_FUNCS(NodeConvertColorSpace)

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Color>("Image"_ustr)
      .default_value({1.0f, 1.0f, 1.0f, 1.0f})
      .structure_type(StructureType::Dynamic);

  b.add_output<decl::Color>("Image"_ustr).structure_type(StructureType::Dynamic);
}

static void node_init(bNodeTree * /*ntree*/, bNode *node)
{
  NodeConvertColorSpace *ncs = MEM_new<NodeConvertColorSpace>("node colorspace");
  IMB_colormanagement_colorspace_name_set(
      ncs->from_color_space, ncs->from_interop_id, "scene_linear");
  IMB_colormanagement_colorspace_name_set(ncs->to_color_space, ncs->to_interop_id, "scene_linear");
  node->storage = ncs;
}

static void node_draw_buttons(ui::Layout &layout, bContext * /*C*/, PointerRNA *ptr)
{
  layout.prop_with_menu(ptr,
                        "from_color_space",
                        ui::ITEM_R_SPLIT_EMPTY_NAME,
                        std::nullopt,
                        ICON_NONE,
                        "UI_MT_color_space_select");
  layout.prop_with_menu(ptr,
                        "to_color_space",
                        ui::ITEM_R_SPLIT_EMPTY_NAME,
                        std::nullopt,
                        ICON_NONE,
                        "UI_MT_color_space_select");
}

using namespace blender::compositor;

class ConvertColorSpaceOperation : public NodeOperation {
 public:
  using NodeOperation::NodeOperation;

  void execute() override
  {
    BLI_SCOPED_DEFER([&]() { this->populate_meta_data(); });

    const Result &input_image = this->get_input("Image"_ustr);
    if (this->is_identity()) {
      Result &output_image = this->get_result("Image"_ustr);
      output_image.share_data(input_image);
      return;
    }

    if (input_image.is_single_value()) {
      this->execute_single();
      return;
    }

    if (this->context().use_gpu()) {
      this->execute_gpu();
      return;
    }

    this->execute_cpu();
  }

  void execute_gpu()
  {
    const char *source = node_storage(node()).from_color_space;
    const char *target = node_storage(node()).to_color_space;

    OCIOColorSpaceConversionShader &ocio_shader =
        context().cache_manager().ocio_color_space_conversion_shaders.get(
            context(), source, target);

    gpu::Shader *shader = ocio_shader.bind_shader_and_resources();

    /* A null shader indicates that the conversion shader is just a stub implementation since OCIO
     * is disabled at compile time, so pass the input through in that case. */
    const Result &input_image = this->get_input("Image"_ustr);
    Result &output_image = this->get_result("Image"_ustr);
    if (!shader) {
      output_image.share_data(input_image);
      return;
    }

    GPU_shader_uniform_1b(shader, "premultiply_output", false);

    input_image.bind_as_texture(shader, ocio_shader.input_sampler_name());

    const Domain domain = compute_domain();
    output_image.allocate_texture(domain);
    output_image.bind_as_image(shader, ocio_shader.output_image_name());

    compute_dispatch_threads_at_least(shader, domain.data_size);

    input_image.unbind_as_texture();
    output_image.unbind_as_image();
    ocio_shader.unbind_shader_and_resources();
  }

  void execute_cpu()
  {
    const char *source = node_storage(node()).from_color_space;
    const char *target = node_storage(node()).to_color_space;
    ColormanageProcessor color_processor = ColormanageProcessor::colorspace_processor_new(source,
                                                                                          target);

    const Result &input_image = get_input("Image"_ustr);

    const Domain domain = compute_domain();
    Result &output_image = get_result("Image"_ustr);
    output_image.allocate_texture(domain);

    parallel_for(domain.data_size, [&](const int2 texel) {
      output_image.store_pixel(texel, input_image.load_pixel<Color>(texel));
    });

    color_processor.apply(static_cast<float *>(output_image.cpu_data_for_write().data()),
                          domain.data_size.x,
                          domain.data_size.y,
                          input_image.channels_count(),
                          false);
  }

  void execute_single()
  {
    const char *source = node_storage(node()).from_color_space;
    const char *target = node_storage(node()).to_color_space;
    ColormanageProcessor color_processor = ColormanageProcessor::colorspace_processor_new(source,
                                                                                          target);

    const Result &input_image = get_input("Image"_ustr);
    Color color = input_image.get_single_value<Color>();

    color_processor.apply_pixel(color, 3);

    Result &output_image = get_result("Image"_ustr);
    output_image.allocate_single_value();
    output_image.set_single_value(color);
  }

  void populate_meta_data()
  {
    Result &output_image = this->get_result("Image"_ustr);
    if (IMB_colormanagement_space_name_is_data(node_storage(this->node()).to_color_space)) {
      output_image.meta_data_for_write().is_non_color_data = true;
    }
  }

  bool is_identity() const
  {
    const char *source = node_storage(node()).from_color_space;
    const char *target = node_storage(node()).to_color_space;

    if (STREQ(source, target)) {
      return true;
    }

    /* Data color spaces ignore any color transformation that gets applied to them. */
    if (IMB_colormanagement_space_name_is_data(source)) {
      return true;
    }

    return false;
  }

  bool uses_asynchronous_execution() const override
  {
    const Result &input_image = this->get_input("Image"_ustr);
    return !this->is_identity() && !input_image.is_single_value();
  }
};

static NodeOperation *get_compositor_operation(Context &context, const bNode &node)
{
  return new ConvertColorSpaceOperation(context, node);
}

static void node_register()
{
  static bke::bNodeType ntype;

  cmp_node_type_base(&ntype, "CompositorNodeConvertColorSpace"_ustr, CMP_NODE_CONVERT_COLOR_SPACE);
  ntype.ui_name = "Convert Colorspace";
  ntype.ui_description = "Convert between color spaces";
  ntype.enum_name_legacy = "CONVERT_COLORSPACE";
  ntype.nclass = NODE_CLASS_CONVERTER;
  ntype.declare = node_declare;
  ntype.draw_buttons = node_draw_buttons;
  ntype.default_width = bke::NodeWidth::_160;
  ntype.initfunc = node_init;
  bke::node_type_storage(ntype,
                         "NodeConvertColorSpace",
                         node_free_standard_storage<NodeConvertColorSpace>,
                         node_copy_standard_storage<NodeConvertColorSpace>);
  ntype.get_compositor_operation = get_compositor_operation;
  ntype.default_width = bke::NodeWidth::_160;

  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_composite_convert_color_space_cc
