/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BKE_context.hh"

#include "BLI_math_vector_types.hh"

#include "DNA_node_types.h"
#include "DNA_space_types.h"

#include "COM_node_operation.hh"

#include "NOD_node_extra_info.hh"

#include "UI_resources.hh"

#include "node_composite_util.hh"

namespace blender::nodes::node_composite_strip_info_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_output<decl::Int>("Start Frame"_ustr);
  b.add_output<decl::Int>("End Frame"_ustr);
  b.add_output<decl::Vector>("Location"_ustr).dimensions(2);
  b.add_output<decl::Float>("Rotation"_ustr);
  b.add_output<decl::Vector>("Scale"_ustr).dimensions(2);
}

using namespace blender::compositor;

class StripInfoOperation : public NodeOperation {
 public:
  using NodeOperation::NodeOperation;

  void execute() override
  {
    const Strip *strip = this->context().get_strip();
    if (strip == nullptr) {
      this->allocate_default_remaining_outputs();
      return;
    }

    if (this->is_result_needed("Start Frame"_ustr)) {
      Result &start_frame_result = this->get_result("Start Frame"_ustr);
      start_frame_result.allocate_single_value();
      start_frame_result.set_single_value(strip->left_handle());
    }

    if (this->is_result_needed("End Frame"_ustr)) {
      Result &end_frame_result = this->get_result("End Frame"_ustr);
      end_frame_result.allocate_single_value();
      end_frame_result.set_single_value(strip->right_handle(&context().get_scene()));
    }

    if (this->is_result_needed("Location"_ustr)) {
      Result &location_result = this->get_result("Location"_ustr);
      location_result.allocate_single_value();
      location_result.set_single_value(
          float2(strip->data->transform->xofs, strip->data->transform->yofs));
    }

    if (this->is_result_needed("Rotation"_ustr)) {
      Result &rotation_result = this->get_result("Rotation"_ustr);
      rotation_result.allocate_single_value();
      rotation_result.set_single_value(strip->data->transform->rotation);
    }

    if (this->is_result_needed("Scale"_ustr)) {
      Result &scale_result = this->get_result("Scale"_ustr);
      scale_result.allocate_single_value();
      scale_result.set_single_value(
          float2(strip->data->transform->scale_x, strip->data->transform->scale_y));
    }
  }

  bool uses_asynchronous_execution() const override
  {
    return false;
  }
};

static void node_extra_info(NodeExtraInfoParams &parameters)
{
  SpaceNode *space_node = CTX_wm_space_node(&parameters.C);
  if (space_node->node_tree_sub_type != SNODE_COMPOSITOR_SEQUENCER) {
    NodeExtraInfoRow row;
    row.text = RPT_("Node Unsupported");
    row.tooltip = TIP_("The Strip Info node is only supported for sequencer compositing");
    row.icon = ICON_STATUS_ERROR;
    parameters.rows.append(std::move(row));
  }
}

static NodeOperation *get_compositor_operation(Context &context, const bNode &node)
{
  return new StripInfoOperation(context, node);
}

static void node_register()
{
  static bke::bNodeType ntype;

  cmp_node_type_base(&ntype, "CompositorNodeSequencerStripInfo"_ustr);
  ntype.ui_name = "Sequencer Strip Info";
  ntype.ui_description = "Returns information about the active strip of the modifier";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.declare = node_declare;
  ntype.get_compositor_operation = get_compositor_operation;
  ntype.get_extra_info = node_extra_info;

  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_composite_strip_info_cc
