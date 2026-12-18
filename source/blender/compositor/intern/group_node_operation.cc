/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_assert.hh"

#include "BLT_translation.hh"

#include "DNA_node_types.h"
#include "DNA_userdef_types.h"

#include "BKE_compute_context_cache.hh"
#include "BKE_compute_contexts.hh"
#include "BKE_node.hh"
#include "BKE_node_runtime.hh"

#include "DEG_depsgraph_query.hh"

#include "COM_group_node_operation.hh"
#include "COM_node_group_operation.hh"
#include "COM_node_operation.hh"
#include "COM_result.hh"
#include "COM_utilities.hh"

namespace blender::compositor {

/* A node operation representing a group node. This is a thin wrapper around a NodeGroupOperation
 * mapping its own inputs to the inputs of the node group operation and sharing its results with
 * the results of the node group operation. */
class GroupNodeOperation : public NodeOperation {
 public:
  GroupNodeOperation(Context &context, const bNode &node) : NodeOperation(context, node)
  {
    for (const bNodeSocket *input : node.input_sockets()) {
      if (!is_socket_available(input)) {
        continue;
      }

      InputDescriptor &descriptor = this->get_input_descriptor(input->identifier_ustr());
      /* The structure type of the inputs of Group nodes are inferred, so we need to make sure this
       * is not wrongly expecting single values. */
      descriptor.expects_single_value = false;
      /* Groups nodes should not force realization since it is defined by the user, and there is
       * currently no way for the user to define that through the UI. */
      descriptor.realization_mode = InputRealizationMode::None;
    }
  }

  void execute() override
  {
    BLI_assert(this->node().is_group());
    const bNodeTree *node_group = reinterpret_cast<const bNodeTree *>(this->node().id);
    const bNodeTree *original_node_group = DEG_get_original(node_group);
    if (!original_node_group || ID_MISSING(original_node_group)) {
      this->allocate_default_remaining_outputs();
      return;
    }

    if (this->get_compute_context().parents_num() >= U.nodes_stack_limit) {
      this->add_warning(nodes::NodeWarningType::Error,
                        TIP_("Stack limit reached. Group node is ignored."));
      this->allocate_default_remaining_outputs();
      return;
    }

    const bke::GroupNodeComputeContext &compute_context =
        this->context().compute_context_cache().for_group_node(
            &this->get_compute_context(), this->node().identifier, &this->node().owner_tree());
    NodeGroupOperation operation(this->context(), *node_group, compute_context);

    node_group->ensure_interface_cache();
    for (const bNodeTreeInterfaceSocket *output_socket : node_group->interface_outputs()) {
      const UString identifier = UString(output_socket->identifier);
      operation.set_is_result_needed(identifier, this->is_result_needed(identifier));
    }

    for (const bNodeTreeInterfaceSocket *input_socket : node_group->interface_inputs()) {
      const UString identifier = UString(input_socket->identifier);
      operation.map_input_to_result(identifier, &this->get_input(identifier));
    }

    operation.evaluate();

    for (const bNodeTreeInterfaceSocket *output_socket : node_group->interface_outputs()) {
      const UString identifier = UString(output_socket->identifier);
      if (this->is_result_needed(identifier)) {
        this->get_result(identifier).share_data(operation.get_result(identifier));
      }
    }
  }
};

NodeOperation *get_group_node_operation(Context &context, const bNode &node)
{
  return new GroupNodeOperation(context, node);
}

}  // namespace blender::compositor
