/* SPDX-FileCopyrightText: 2006 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_bounds.hh"
#include "BLI_bounds_types.hh"
#include "BLI_math_vector_types.hh"

#include "DNA_node_types.h"

#include "BKE_node.hh"

#include "GPU_shader.hh"

#include "COM_node_operation.hh"
#include "COM_utilities.hh"

#include "node_composite_util.hh"

namespace blender::nodes::node_composite_crop_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.use_custom_socket_order();
  b.allow_any_socket_order();
  b.add_input<decl::Color>("Image"_ustr)
      .default_value({1.0f, 1.0f, 1.0f, 1.0f})
      .hide_value()
      .structure_type(StructureType::Dynamic);
  b.add_output<decl::Color>("Image"_ustr)
      .structure_type(StructureType::Dynamic)
      .align_with_previous();

  b.add_input<decl::Int>("X"_ustr)
      .default_value(0)
      .subtype(PROP_PIXEL)
      .min(0)

      .description("The X position of the lower left corner of the crop region");
  b.add_input<decl::Int>("Y"_ustr)
      .default_value(0)
      .subtype(PROP_PIXEL)
      .min(0)

      .description("The Y position of the lower left corner of the crop region");
  b.add_input<decl::Int>("Width"_ustr)
      .default_value(1920)
      .subtype(PROP_PIXEL)
      .min(1)

      .description("The width of the crop region");
  b.add_input<decl::Int>("Height"_ustr)
      .default_value(1080)
      .subtype(PROP_PIXEL)
      .min(1)

      .description("The height of the crop region");
  b.add_input<decl::Bool>("Alpha Crop"_ustr)
      .default_value(false)

      .description(
          "Sets the areas outside of the crop region to be transparent instead of actually "
          "cropping the size of the image");
}

using namespace blender::compositor;

class CropOperation : public NodeOperation {
 public:
  using NodeOperation::NodeOperation;

  void execute() override
  {
    if (!this->compute_cropping_bounds().has_value()) {
      this->allocate_default_remaining_outputs();
      return;
    }

    if (this->is_identity()) {
      const Result &input = this->get_input("Image"_ustr);
      Result &output = this->get_result("Image"_ustr);
      output.share_data(input);
      return;
    }

    if (this->is_alpha_crop()) {
      this->execute_alpha_crop();
    }
    else {
      this->execute_image_crop();
    }
  }

  /* Crop by replacing areas outside of the cropping bounds with zero alpha. The output have the
   * same domain as the input image. */
  void execute_alpha_crop()
  {
    if (this->context().use_gpu()) {
      this->execute_alpha_crop_gpu();
    }
    else {
      this->execute_alpha_crop_cpu();
    }
  }

  void execute_alpha_crop_gpu()
  {
    gpu::Shader *shader = this->context().get_shader("compositor_alpha_crop");
    GPU_shader_bind(shader);

    const Bounds<int2> bounds = this->compute_cropping_bounds().value();
    GPU_shader_uniform_2iv(shader, "lower_bound", bounds.min);
    GPU_shader_uniform_2iv(shader, "upper_bound", bounds.max);

    const Result &input_image = this->get_input("Image"_ustr);
    input_image.bind_as_texture(shader, "input_tx");

    const Domain domain = this->compute_domain();

    Result &output_image = this->get_result("Image"_ustr);
    output_image.allocate_texture(domain);
    output_image.bind_as_image(shader, "output_img");

    compute_dispatch_threads_at_least(shader, domain.data_size);

    input_image.unbind_as_texture();
    output_image.unbind_as_image();
    GPU_shader_unbind();
  }

  void execute_alpha_crop_cpu()
  {
    const Bounds<int2> bounds = this->compute_cropping_bounds().value();

    const Result &input = this->get_input("Image"_ustr);

    const Domain domain = this->compute_domain();
    Result &output = this->get_result("Image"_ustr);
    output.allocate_texture(domain);

    parallel_for(domain.data_size, [&](const int2 texel) {
      /* The lower bound is inclusive and upper bound is exclusive. */
      bool is_inside = texel.x >= bounds.min.x && texel.y >= bounds.min.y &&
                       texel.x < bounds.max.x && texel.y < bounds.max.y;
      /* Write the pixel color if it is inside the cropping region, otherwise, write zero. */
      float4 color = is_inside ? float4(input.load_pixel<Color>(texel)) : float4(0.0f);
      output.store_pixel(texel, Color(color));
    });
  }

  /* Crop the image into a new size that matches the cropping bounds. */
  void execute_image_crop()
  {
    if (this->context().use_gpu()) {
      this->execute_image_crop_gpu();
    }
    else {
      this->execute_image_crop_cpu();
    }
  }

  void execute_image_crop_gpu()
  {
    const Bounds<int2> bounds = this->compute_cropping_bounds().value();

    gpu::Shader *shader = this->context().get_shader("compositor_image_crop_float4");
    GPU_shader_bind(shader);

    GPU_shader_uniform_2iv(shader, "lower_bound", bounds.min);

    const Result &input_image = this->get_input("Image"_ustr);
    input_image.bind_as_texture(shader, "input_tx");

    const int2 size = bounds.size();
    Domain domain = input_image.domain();
    domain.data_size = size;
    domain.display_size = size;
    domain.data_offset = int2(0);

    Result &output_image = this->get_result("Image"_ustr);
    output_image.allocate_texture(domain);
    output_image.bind_as_image(shader, "output_float4_img");

    compute_dispatch_threads_at_least(shader, size);

    input_image.unbind_as_texture();
    output_image.unbind_as_image();
    GPU_shader_unbind();
  }

  void execute_image_crop_cpu()
  {
    const Bounds<int2> bounds = this->compute_cropping_bounds().value();

    const Result &input = this->get_input("Image"_ustr);

    const int2 size = bounds.size();
    Domain domain = input.domain();
    domain.data_size = size;
    domain.display_size = size;
    domain.data_offset = int2(0);

    Result &output = this->get_result("Image"_ustr);
    output.allocate_texture(domain);

    parallel_for(size, [&](const int2 texel) {
      output.store_pixel(texel, input.load_pixel<Color>(texel + bounds.min));
    });
  }

  /* Returns true if the operation does nothing and the input can be passed through. */
  bool is_identity()
  {
    const Result &input = this->get_input("Image"_ustr);
    /* Single value inputs can't be cropped and are returned as is. */
    if (input.is_single_value()) {
      return true;
    }

    const Bounds<int2> bounds = *this->compute_cropping_bounds();
    const int2 input_size = input.domain().data_size;
    /* The cropping bounds cover the whole image, so no cropping happens. */
    if (bounds.min == int2(0) && bounds.max == input_size) {
      return true;
    }

    return false;
  }

  std::optional<Bounds<int2>> compute_cropping_bounds()
  {
    const Result &input = this->get_input("Image"_ustr);
    const int2 input_size = input.domain().data_size;
    const float2 pixel_size = input.domain().pixel_size;

    const int x = this->get_input("X"_ustr).get_single_value_default<int>();
    const int y = this->get_input("Y"_ustr).get_single_value_default<int>();
    const int width = math::max(1, this->get_input("Width"_ustr).get_single_value_default<int>());
    const int height = math::max(1,
                                 this->get_input("Height"_ustr).get_single_value_default<int>());

    const Bounds<int2> input_bounds = Bounds<int2>(int2(0), input_size);

    const Bounds<int2> crop_bounds = Bounds<int2>(
        int2(float2(x, y) * pixel_size), int2(float2(x + width, y + height) * pixel_size));
    return bounds::intersect(crop_bounds, input_bounds);
  }

  /* If true, the region outside of the cropping bounds will be set to a zero alpha value instead
   * of actually cropping the size of the image. */
  bool is_alpha_crop()
  {
    return this->get_input("Alpha Crop"_ustr).get_single_value_default<bool>();
  }
};

static NodeOperation *get_compositor_operation(Context &context, const bNode &node)
{
  return new CropOperation(context, node);
}

static void node_register()
{
  static bke::bNodeType ntype;

  cmp_node_type_base(&ntype, "CompositorNodeCrop"_ustr, CMP_NODE_CROP);
  ntype.ui_name = "Crop";
  ntype.ui_description =
      "Crops image to a smaller region, either making the cropped area transparent or resizing "
      "the image";
  ntype.enum_name_legacy = "CROP";
  ntype.nclass = NODE_CLASS_DISTORT;
  ntype.declare = node_declare;
  ntype.get_compositor_operation = get_compositor_operation;

  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_composite_crop_cc
