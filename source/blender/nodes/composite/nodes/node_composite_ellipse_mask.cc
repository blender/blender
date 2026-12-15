/* SPDX-FileCopyrightText: 2006 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include <cmath>

#include "BLI_math_base.hh"
#include "BLI_math_matrix_types.hh"
#include "BLI_math_vector_types.hh"

#include "GPU_shader.hh"

#include "COM_node_operation.hh"
#include "COM_utilities.hh"

#include "node_composite_util.hh"

namespace blender::nodes::node_composite_ellipse_mask_cc {

static const EnumPropertyItem operation_items[] = {
    {CMP_NODE_MASKTYPE_ADD, "ADD", 0, N_("Add"), ""},
    {CMP_NODE_MASKTYPE_SUBTRACT, "SUBTRACT", 0, N_("Subtract"), ""},
    {CMP_NODE_MASKTYPE_MULTIPLY, "MULTIPLY", 0, N_("Multiply"), ""},
    {CMP_NODE_MASKTYPE_NOT, "NOT", 0, N_("Not"), ""},
};

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Menu>("Operation"_ustr)
      .default_value(CMP_NODE_MASKTYPE_ADD)
      .static_items(operation_items)
      .optional_label();
  b.add_input<decl::Float>("Mask"_ustr)
      .subtype(PROP_FACTOR)
      .default_value(0.0f)
      .min(0.0f)
      .max(1.0f)
      .is_default_link_socket()
      .structure_type(StructureType::Dynamic);
  b.add_input<decl::Float>("Value"_ustr)
      .subtype(PROP_FACTOR)
      .default_value(1.0f)
      .min(0.0f)
      .max(1.0f)
      .structure_type(StructureType::Dynamic);
  b.add_input<decl::Vector>("Position"_ustr)
      .subtype(PROP_FACTOR)
      .dimensions(2)
      .default_value({0.5f, 0.5f})
      .min(-0.5f)
      .max(1.5f);
  b.add_input<decl::Vector>("Size"_ustr)
      .subtype(PROP_FACTOR)
      .dimensions(2)
      .default_value({0.2f, 0.1f})
      .min(0.0f)
      .max(1.0f);
  b.add_input<decl::Float>("Rotation"_ustr).subtype(PROP_ANGLE);

  b.add_output<decl::Float>("Mask"_ustr).structure_type(StructureType::Dynamic);
}

using namespace blender::compositor;

template<CMPNodeMaskType MaskType>
static void ellipse_mask(const Result &base_mask,
                         const Result &value_mask,
                         Result &output_mask,
                         const Domain &domain,
                         const float2 &location,
                         const float2 &radius,
                         const float cos_angle,
                         const float sin_angle)
{
  parallel_for(domain.data_size, [&](const int2 texel) {
    float2 uv = float2(texel + domain.data_offset) / float2(domain.display_size - int2(1));
    uv -= location;
    uv.y *= float(domain.display_size.y) / float(domain.display_size.x);
    uv = float2x2(float2(cos_angle, -sin_angle), float2(sin_angle, cos_angle)) * uv;
    bool is_inside = math::length(uv / radius) < 1.0f;

    float base_mask_value = base_mask.load_pixel<float, true>(texel);
    float value = value_mask.load_pixel<float, true>(texel);

    float output_mask_value = 0.0f;
    if constexpr (MaskType == CMP_NODE_MASKTYPE_ADD) {
      output_mask_value = is_inside ? math::max(base_mask_value, value) : base_mask_value;
    }
    else if constexpr (MaskType == CMP_NODE_MASKTYPE_SUBTRACT) {
      output_mask_value = is_inside ? math::clamp(base_mask_value - value, 0.0f, 1.0f) :
                                      base_mask_value;
    }
    else if constexpr (MaskType == CMP_NODE_MASKTYPE_MULTIPLY) {
      output_mask_value = is_inside ? base_mask_value * value : 0.0f;
    }
    else if constexpr (MaskType == CMP_NODE_MASKTYPE_NOT) {
      output_mask_value = is_inside ? (base_mask_value > 0.0f ? 0.0f : value) : base_mask_value;
    }

    output_mask.store_pixel(texel, output_mask_value);
  });
}

class EllipseMaskOperation : public NodeOperation {
 public:
  using NodeOperation::NodeOperation;

  void execute() override
  {
    const Result &input_mask = get_input("Mask"_ustr);
    Result &output_mask = get_result("Mask"_ustr);
    const float2 size = this->get_size();
    if (math::is_any_zero(size)) {
      output_mask.share_data(input_mask);
      return;
    }

    if (this->context().use_gpu()) {
      this->execute_gpu();
    }
    else {
      this->execute_cpu();
    }
  }

  void execute_gpu()
  {
    gpu::Shader *shader = context().get_shader(get_shader_name());
    GPU_shader_bind(shader);

    const Domain domain = compute_domain();

    GPU_shader_uniform_2iv(shader, "display_size", domain.display_size);
    GPU_shader_uniform_2iv(shader, "data_offset", domain.data_offset);

    GPU_shader_uniform_2fv(shader, "location", get_location());
    GPU_shader_uniform_2fv(shader, "radius", get_size() / 2.0f);
    GPU_shader_uniform_1f(shader, "cos_angle", std::cos(get_angle()));
    GPU_shader_uniform_1f(shader, "sin_angle", std::sin(get_angle()));

    const Result &input_mask = get_input("Mask"_ustr);
    gpu::Texture *base_mask_texture = input_mask.bind_as_texture_or_single_value(shader,
                                                                                 "base_mask_tx");

    const Result &value = get_input("Value"_ustr);
    gpu::Texture *value_mask_texture = value.bind_as_texture_or_single_value(shader,
                                                                             "mask_value_tx");

    Result &output_mask = get_result("Mask"_ustr);
    output_mask.allocate_texture(domain);
    output_mask.bind_as_image(shader, "output_mask_img");

    compute_dispatch_threads_at_least(shader, domain.data_size);

    input_mask.unbind_as_texture_or_single_value(base_mask_texture);
    value.unbind_as_texture_or_single_value(value_mask_texture);
    output_mask.unbind_as_image();
    GPU_shader_unbind();
  }

  const char *get_shader_name()
  {
    switch (this->get_operation()) {
      case CMP_NODE_MASKTYPE_ADD:
        return "compositor_ellipse_mask_add";
      case CMP_NODE_MASKTYPE_SUBTRACT:
        return "compositor_ellipse_mask_subtract";
      case CMP_NODE_MASKTYPE_MULTIPLY:
        return "compositor_ellipse_mask_multiply";
      case CMP_NODE_MASKTYPE_NOT:
        return "compositor_ellipse_mask_not";
    }

    return "compositor_ellipse_mask_add";
  }

  void execute_cpu()
  {
    const Result &base_mask = this->get_input("Mask"_ustr);
    const Result &value_mask = this->get_input("Value"_ustr);

    Result &output_mask = this->get_result("Mask"_ustr);
    const Domain domain = this->compute_domain();
    output_mask.allocate_texture(domain);

    const float2 location = this->get_location();
    const float2 radius = this->get_size() / 2.0f;
    const float cos_angle = math::cos(this->get_angle());
    const float sin_angle = math::sin(this->get_angle());

    switch (this->get_operation()) {
      case CMP_NODE_MASKTYPE_ADD:
        ellipse_mask<CMP_NODE_MASKTYPE_ADD>(
            base_mask, value_mask, output_mask, domain, location, radius, cos_angle, sin_angle);
        return;
      case CMP_NODE_MASKTYPE_SUBTRACT:
        ellipse_mask<CMP_NODE_MASKTYPE_SUBTRACT>(
            base_mask, value_mask, output_mask, domain, location, radius, cos_angle, sin_angle);
        return;
      case CMP_NODE_MASKTYPE_MULTIPLY:
        ellipse_mask<CMP_NODE_MASKTYPE_MULTIPLY>(
            base_mask, value_mask, output_mask, domain, location, radius, cos_angle, sin_angle);
        return;
      case CMP_NODE_MASKTYPE_NOT:
        ellipse_mask<CMP_NODE_MASKTYPE_NOT>(
            base_mask, value_mask, output_mask, domain, location, radius, cos_angle, sin_angle);
        return;
    }

    ellipse_mask<CMP_NODE_MASKTYPE_ADD>(
        base_mask, value_mask, output_mask, domain, location, radius, cos_angle, sin_angle);
  }

  Domain compute_domain() override
  {
    if (get_input("Mask"_ustr).is_single_value()) {
      return this->context().get_compositing_domain().realize_transformation();
    }
    return get_input("Mask"_ustr).domain();
  }

  float2 get_location()
  {
    return this->get_input("Position"_ustr).get_single_value_default<float2>();
  }

  float2 get_size()
  {
    return math::max(float2(0.0f),
                     this->get_input("Size"_ustr).get_single_value_default<float2>());
  }

  float get_angle()
  {
    return this->get_input("Rotation"_ustr).get_single_value_default<float>();
  }

  CMPNodeMaskType get_operation()
  {
    return CMPNodeMaskType(
        this->get_input("Operation"_ustr).get_single_value_default<MenuValue>().value);
  }
};

static NodeOperation *get_compositor_operation(Context &context, const bNode &node)
{
  return new EllipseMaskOperation(context, node);
}

static void node_register()
{
  static bke::bNodeType ntype;

  cmp_node_type_base(&ntype, "CompositorNodeEllipseMask"_ustr, CMP_NODE_MASK_ELLIPSE);
  ntype.ui_name = "Ellipse Mask";
  ntype.ui_description =
      "Create elliptical mask suitable for use as a simple matte or vignette mask";
  ntype.enum_name_legacy = "ELLIPSEMASK";
  ntype.nclass = NODE_CLASS_MATTE;
  ntype.declare = node_declare;
  ntype.get_compositor_operation = get_compositor_operation;

  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_composite_ellipse_mask_cc
