/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_math_angle_types.hh"
#include "BLI_math_matrix.hh"
#include "BLI_math_vector_types.hh"

#include "COM_node_operation.hh"
#include "COM_realize_on_domain_operation.hh"

#include "node_composite_util.hh"

namespace blender::nodes::node_composite_image_info_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Color>("Image"_ustr)
      .hide_value()
      .compositor_realization_mode(CompositorInputRealizationMode::None)
      .structure_type(StructureType::Dynamic);

  b.add_output<decl::IntVector>("Dimensions"_ustr)
      .dimensions(2)
      .description("The dimensions of the image in pixels with transformations applied");
  b.add_output<decl::IntVector>("Resolution"_ustr)
      .dimensions(2)
      .description("The original resolution of the image in pixels before any transformations");
  b.add_output<decl::Vector>("Pixel Size"_ustr)
      .dimensions(2)
      .description(
          "The size of the pixel relative to its original size in case the image is a proxy or an "
          "anamorphic image. For instance, a 50% proxy image would have a pixel size of 0.5, "
          "while an anamorphic image could have a pixel size of (0.5,1)");
  b.add_output<decl::Vector>("Location"_ustr).dimensions(2);
  b.add_output<decl::Float>("Rotation"_ustr);
  b.add_output<decl::Vector>("Scale"_ustr).dimensions(2);
}

using namespace blender::compositor;

class ImageInfoOperation : public NodeOperation {
 public:
  ImageInfoOperation(Context &context, const bNode &node) : NodeOperation(context, node)
  {
    InputDescriptor &image_descriptor = this->get_input_descriptor("Image"_ustr);
    image_descriptor.skip_type_conversion = true;
  }

  void execute() override
  {
    const Result &input = this->get_input("Image"_ustr);
    if (input.is_single_value()) {
      this->allocate_default_remaining_outputs();
      return;
    }

    const Domain domain = input.domain();

    if (this->is_result_needed("Dimensions"_ustr)) {
      Result &dimensions_result = this->get_result("Dimensions"_ustr);
      dimensions_result.allocate_single_value();
      const Domain realized_domain = domain.realize_transformation();
      dimensions_result.set_single_value(realized_domain.data_size);
    }

    if (this->is_result_needed("Resolution"_ustr)) {
      Result &resolution_result = this->get_result("Resolution"_ustr);
      resolution_result.allocate_single_value();
      resolution_result.set_single_value(domain.data_size);
    }

    if (this->is_result_needed("Pixel Size"_ustr)) {
      Result &pixel_size_result = this->get_result("Pixel Size"_ustr);
      pixel_size_result.allocate_single_value();
      pixel_size_result.set_single_value(domain.pixel_size);
    }

    math::AngleRadian rotation;
    float2 location, scale;
    math::to_loc_rot_scale(domain.transformation, location, rotation, scale);

    if (this->is_result_needed("Location"_ustr)) {
      Result &location_result = this->get_result("Location"_ustr);
      location_result.allocate_single_value();
      location_result.set_single_value(location);
    }

    if (this->is_result_needed("Rotation"_ustr)) {
      Result &rotation_result = this->get_result("Rotation"_ustr);
      rotation_result.allocate_single_value();
      rotation_result.set_single_value(float(rotation));
    }

    if (this->is_result_needed("Scale"_ustr)) {
      Result &scale_result = this->get_result("Scale"_ustr);
      scale_result.allocate_single_value();
      scale_result.set_single_value(scale);
    }
  }

  bool uses_asynchronous_execution() const override
  {
    return false;
  }
};

static NodeOperation *get_compositor_operation(Context &context, const bNode &node)
{
  return new ImageInfoOperation(context, node);
}

static void node_register()
{
  static bke::bNodeType ntype;

  cmp_node_type_base(&ntype, "CompositorNodeImageInfo"_ustr, CMP_NODE_IMAGE_INFO);
  ntype.ui_name = "Image Info";
  ntype.ui_description = "Returns information about an image";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.declare = node_declare;
  ntype.get_compositor_operation = get_compositor_operation;

  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_composite_image_info_cc
