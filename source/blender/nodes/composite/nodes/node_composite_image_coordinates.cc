/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "COM_node_operation.hh"

#include "node_composite_util.hh"

namespace blender::nodes::node_composite_image_coordinates_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Color>("Image"_ustr)
      .hide_value()
      .compositor_realization_mode(CompositorInputRealizationMode::None)
      .structure_type(StructureType::Dynamic);

  b.add_output<decl::Vector>("Uniform"_ustr)
      .dimensions(2)
      .structure_type(StructureType::Dynamic)
      .description(
          "Zero centered coordinates normalizes along the larger dimension for uniform scaling");
  b.add_output<decl::Vector>("Normalized"_ustr)
      .dimensions(2)
      .structure_type(StructureType::Dynamic)
      .description("Normalized coordinates with half pixel offsets");
  b.add_output<decl::IntVector>("Pixel"_ustr)
      .dimensions(2)
      .structure_type(StructureType::Dynamic)
      .description("Integer pixel coordinates");
}

using namespace blender::compositor;

class ImageCoordinatesOperation : public NodeOperation {
 public:
  ImageCoordinatesOperation(Context &context, const bNode &node) : NodeOperation(context, node)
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

    Result &uniform_coordinates_result = this->get_result("Uniform"_ustr);
    if (uniform_coordinates_result.should_compute()) {
      const Result &uniform_coordinates = this->context().cache_manager().image_coordinates.get(
          this->context(), domain, CoordinatesType::Uniform);
      uniform_coordinates_result.share_data(uniform_coordinates);
      uniform_coordinates_result.domain().transformation = domain.transformation;
    }

    Result &normalized_coordinates_result = this->get_result("Normalized"_ustr);
    if (normalized_coordinates_result.should_compute()) {
      const Result &normalized_coordinates = this->context().cache_manager().image_coordinates.get(
          this->context(), domain, CoordinatesType::Normalized);
      normalized_coordinates_result.share_data(normalized_coordinates);
      normalized_coordinates_result.domain().transformation = domain.transformation;
    }

    Result &pixel_coordinates_result = this->get_result("Pixel"_ustr);
    if (pixel_coordinates_result.should_compute()) {
      const Result &pixel_coordinates = this->context().cache_manager().image_coordinates.get(
          this->context(), domain, CoordinatesType::Pixel);
      pixel_coordinates_result.share_data(pixel_coordinates);
      pixel_coordinates_result.domain().transformation = domain.transformation;
    }
  }

  bool uses_asynchronous_execution() const override
  {
    return false;
  }
};

static NodeOperation *get_compositor_operation(Context &context, const bNode &node)
{
  return new ImageCoordinatesOperation(context, node);
}

static void node_register()
{
  static bke::bNodeType ntype;

  cmp_node_type_base(&ntype, "CompositorNodeImageCoordinates"_ustr);
  ntype.ui_name = "Image Coordinates";
  ntype.ui_description = "Returns the coordinates of the pixels of an image";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.declare = node_declare;
  ntype.get_compositor_operation = get_compositor_operation;

  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_composite_image_coordinates_cc
