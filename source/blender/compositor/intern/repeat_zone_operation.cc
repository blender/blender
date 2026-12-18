/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "DNA_node_types.h"

#include "BKE_compute_context_cache.hh"
#include "BKE_compute_contexts.hh"
#include "BKE_node.hh"
#include "BKE_node_runtime.hh"
#include "BKE_node_tree_zones.hh"

#include "COM_node_tree_evaluator.hh"
#include "COM_repeat_zone_operation.hh"
#include "COM_result.hh"
#include "COM_scheduler.hh"
#include "COM_utilities.hh"
#include "COM_zone_tree_operation.hh"

namespace blender::compositor {

void RepeatZoneOperation::execute()
{
  const int iterations_count = this->get_input("Iterations"_ustr).get_single_value_default<int>();
  if (iterations_count <= 0) {
    /* Pass the inputs to the outputs directly. */
    for (const bNodeSocket *output : this->zone().output_node()->output_sockets()) {
      if (!is_socket_available(output)) {
        continue;
      }

      if (this->is_result_needed(output->identifier_ustr())) {
        const Result &input = this->get_input(output->identifier_ustr());
        Result &result = this->get_result(output->identifier_ustr());
        result.share_data(input);
      }
    }
    return;
  }

  std::unique_ptr<ZoneTreeOperation> last_operation;
  const IndexRange iterations_range = IndexRange(iterations_count);
  for (const int64_t i : iterations_range) {
    const bke::RepeatZoneComputeContext &compute_context =
        this->context().compute_context_cache().for_repeat_zone(
            &compute_context_, *this->zone().output_node(), i);
    ZoneTreeOperation *zone_tree_operation = new ZoneTreeOperation(
        this->context(), this->zone(), compute_context);

    Result iteration_input = this->context().create_result(ResultType::Int);
    iteration_input.allocate_single_value();
    iteration_input.set_single_value(int(i));
    zone_tree_operation->map_input_to_result("Iteration"_ustr, &iteration_input);

    if (i == iterations_range.last()) {
      this->set_needed_outputs(*zone_tree_operation);
    }
    this->map_inputs(*zone_tree_operation, last_operation.get());
    this->map_external_inputs(*zone_tree_operation);
    zone_tree_operation->evaluate();

    last_operation.reset(zone_tree_operation);

    if (this->context().is_canceled()) {
      this->allocate_default_remaining_outputs();
      return;
    }
  }

  this->write_outputs(*last_operation);
}

void RepeatZoneOperation::set_needed_outputs(ZoneTreeOperation &zone_tree_operation)
{
  for (const bNodeSocket *output : this->zone().output_node()->output_sockets()) {
    if (!is_socket_available(output)) {
      continue;
    }

    zone_tree_operation.set_is_result_needed(output->identifier_ustr(),
                                             this->is_result_needed(output->identifier_ustr()));
  }
}

void RepeatZoneOperation::map_inputs(ZoneTreeOperation &zone_tree_operation,
                                     ZoneTreeOperation *last_zone_tree_operation)
{
  /* If a last operation exist, map inputs to the outputs of the last iteration instead. */
  if (last_zone_tree_operation) {
    for (const bNodeSocket *output : this->zone().output_node()->output_sockets()) {
      if (!is_socket_available(output)) {
        continue;
      }

      Result &last_result = last_zone_tree_operation->get_result(output->identifier_ustr());
      zone_tree_operation.map_input_to_result(output->identifier_ustr(), &last_result);
    }
    return;
  }

  /* Otherwise, map the initial inputs of the operation. */
  for (const bNodeSocket *output : this->zone().output_node()->output_sockets()) {
    if (!is_socket_available(output)) {
      continue;
    }

    const Result &input_result = this->get_input(output->identifier_ustr());
    zone_tree_operation.map_input_to_result(output->identifier_ustr(), &input_result);
  }
}

void RepeatZoneOperation::map_external_inputs(ZoneTreeOperation &zone_tree_operation)
{
  Set<const bNodeSocket *> outputs_already_considered;
  for (const bNodeLink *link : this->zone().border_links) {
    const bNodeSocket *output = get_output_linked_to_input(*link->tosock);
    if (!output) {
      continue;
    }

    if (outputs_already_considered.contains(output)) {
      continue;
    }
    outputs_already_considered.add_new(output);

    const UString input_identifier = ZoneTreeOperation::get_external_input_identifier(*output);
    const Result &input_result = this->get_input(input_identifier);
    zone_tree_operation.map_input_to_result(input_identifier, &input_result);
  }
}

void RepeatZoneOperation::write_outputs(ZoneTreeOperation &zone_tree_operation)
{
  for (const bNodeSocket *output : this->zone().output_node()->output_sockets()) {
    if (!is_socket_available(output)) {
      continue;
    }

    if (this->is_result_needed(output->identifier_ustr())) {
      Result &repeat_zone_result = this->get_result(output->identifier_ustr());
      repeat_zone_result.share_data(zone_tree_operation.get_result(output->identifier_ustr()));
    }
  }
}

}  // namespace blender::compositor
