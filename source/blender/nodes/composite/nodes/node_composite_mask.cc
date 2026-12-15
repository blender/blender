/* SPDX-FileCopyrightText: 2012 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_math_base.hh"
#include "BLI_string_utf8.hh"

#include "DNA_mask_types.h"

#include "UI_interface.hh"
#include "UI_interface_layout.hh"

#include "COM_cached_mask.hh"
#include "COM_node_operation.hh"

#include "node_composite_util.hh"

namespace blender::nodes::node_composite_mask_cc {

static const EnumPropertyItem size_source_items[] = {
    {0, "SCENE", 0, "Scene Size", ""},
    {CMP_NODE_MASK_FLAG_SIZE_FIXED, "FIXED", 0, N_("Fixed"), N_("Use pixel size for the buffer")},
    {CMP_NODE_MASK_FLAG_SIZE_FIXED_SCENE,
     "FIXED_SCENE",
     0,
     N_("Fixed/Scene"),
     N_("Pixel size scaled by scene percentage")},
};

static void node_declare(NodeDeclarationBuilder &b)
{
  b.use_custom_socket_order();

  b.add_output<decl::Float>("Mask"_ustr).structure_type(StructureType::Dynamic);

  b.add_layout([](ui::Layout &layout, bContext *C, PointerRNA *ptr) {
    template_id(&layout, C, ptr, "mask", "mask.new", nullptr, nullptr);
  });

  b.add_input<decl::Menu>("Size Source"_ustr)
      .default_value(MenuValue(0))
      .static_items(size_source_items)
      .optional_label()
      .description("The source where the size of the mask is retrieved");
  b.add_input<decl::Int>("Size X"_ustr)
      .default_value(256)
      .subtype(PROP_PIXEL)
      .min(1)
      .usage_by_menu("Size Source"_ustr,
                     {CMP_NODE_MASK_FLAG_SIZE_FIXED, CMP_NODE_MASK_FLAG_SIZE_FIXED_SCENE})
      .description("The resolution of the mask along the X direction");
  b.add_input<decl::Int>("Size Y"_ustr)
      .default_value(256)
      .subtype(PROP_PIXEL)
      .min(1)
      .usage_by_menu("Size Source"_ustr,
                     {CMP_NODE_MASK_FLAG_SIZE_FIXED, CMP_NODE_MASK_FLAG_SIZE_FIXED_SCENE})
      .description("The resolution of the mask along the Y direction");
  b.add_input<decl::Bool>("Feather"_ustr)
      .default_value(true)
      .description("Use feather information from the mask");

  PanelDeclarationBuilder &motion_blur_panel =
      b.add_panel("Motion Blur"_ustr).default_closed(true);
  motion_blur_panel.add_input<decl::Bool>("Motion Blur"_ustr)
      .default_value(false)
      .panel_toggle()
      .description("Use multi-sampled motion blur of the mask");
  motion_blur_panel.add_input<decl::Int>("Samples"_ustr, "Motion Blur Samples"_ustr)
      .default_value(16)
      .min(1)
      .max(64)
      .description("Number of motion blur samples");
  motion_blur_panel.add_input<decl::Float>("Shutter"_ustr, "Motion Blur Shutter"_ustr)
      .default_value(0.5f)
      .subtype(PROP_FACTOR)
      .min(0.0f)
      .max(1.0f)
      .description("Exposure for motion blur as a factor of FPS");
}

static void node_label(const bNodeTree * /*ntree*/, const bNode *node, MutableCStr label)
{
  STRNCPY_UTF8(label, node->id ? node->id->name + 2 : IFACE_("Mask"));
}

using namespace blender::compositor;

class MaskOperation : public NodeOperation {
 public:
  using NodeOperation::NodeOperation;

  void execute() override
  {
    if (!this->get_mask()) {
      this->allocate_default_remaining_outputs();
      return;
    }

    const Domain domain = compute_domain();
    Result &cached_mask = context().cache_manager().cached_masks.get(
        this->context(),
        this->get_mask(),
        domain,
        this->get_aspect_ratio(),
        this->get_use_feather(),
        this->context().get_frame_number(),
        this->get_motion_blur_samples(),
        this->get_motion_blur_shutter(),
        false);

    Result &output_mask = this->get_result("Mask"_ustr);
    output_mask.share_data(cached_mask);
    /* Cached masks are do not depend on and are not keyed with the domain pixel size, so make sure
     * to override the domain to inherit the correct pixel size. */
    output_mask.domain() = domain;
  }

  Domain compute_domain() override
  {
    if (this->get_flags() & CMP_NODE_MASK_FLAG_SIZE_FIXED) {
      const float2 pixel_size = this->context().get_compositing_domain().pixel_size;
      Domain domain = Domain(int2(float2(this->get_size()) * pixel_size));
      domain.pixel_size = pixel_size;
      return domain;
    }

    if (this->get_flags() & CMP_NODE_MASK_FLAG_SIZE_FIXED_SCENE) {
      const float render_scale = this->context().get_render_percentage();
      Domain domain = Domain(this->get_size() * render_scale);
      domain.pixel_size = float2(render_scale);
      return domain;
    }

    return this->context().get_compositing_domain().realize_transformation();
  }

  int2 get_size()
  {
    return int2(math::max(1, this->get_input("Size X"_ustr).get_single_value_default<int>()),
                math::max(1, this->get_input("Size Y"_ustr).get_single_value_default<int>()));
  }

  float get_aspect_ratio()
  {
    if (this->is_fixed_size()) {
      return 1.0f;
    }

    return this->context().get_render_data().yasp / this->context().get_render_data().xasp;
  }

  bool is_fixed_size()
  {
    return this->get_flags() &
           (CMP_NODE_MASK_FLAG_SIZE_FIXED | CMP_NODE_MASK_FLAG_SIZE_FIXED_SCENE);
  }

  bool get_use_feather()
  {
    return this->get_input("Feather"_ustr).get_single_value_default<bool>();
  }

  int get_motion_blur_samples()
  {
    const int samples = math::clamp(
        this->get_input("Motion Blur Samples"_ustr).get_single_value_default<int>(), 1, 64);
    return this->use_motion_blur() ? samples : 1;
  }

  float get_motion_blur_shutter()
  {
    return math::clamp(
        this->get_input("Motion Blur Shutter"_ustr).get_single_value_default<float>(), 0.0f, 1.0f);
  }

  bool use_motion_blur()
  {
    return this->get_input("Motion Blur"_ustr).get_single_value_default<bool>();
  }

  CMPNodeMaskFlags get_flags()
  {
    return CMPNodeMaskFlags(
        this->get_input("Size Source"_ustr).get_single_value_default<MenuValue>().value);
  }

  Mask *get_mask()
  {
    return reinterpret_cast<Mask *>(this->node().id);
  }

  bool uses_asynchronous_execution() const override
  {
    return false;
  }
};

static NodeOperation *get_compositor_operation(Context &context, const bNode &node)
{
  return new MaskOperation(context, node);
}

static void node_register()
{
  static bke::bNodeType ntype;

  cmp_node_type_base(&ntype, "CompositorNodeMask"_ustr, CMP_NODE_MASK);
  ntype.ui_name = "Mask";
  ntype.ui_description = "Input mask from a mask data-block, created in the image editor";
  ntype.enum_name_legacy = "MASK";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.declare = node_declare;
  ntype.labelfunc = node_label;
  ntype.get_compositor_operation = get_compositor_operation;

  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_composite_mask_cc
