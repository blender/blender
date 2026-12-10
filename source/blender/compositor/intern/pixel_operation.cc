/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include <limits>
#include <string>

#include "BLI_map.hh"
#include "BLI_string_ref.hh"
#include "BLI_vector_set.hh"

#include "DNA_node_types.h"

#include "BKE_node.hh"
#include "BKE_node_runtime.hh"
#include "BKE_node_tree_zones.hh"

#include "NOD_eval_log.hh"

#include "COM_algorithm_compute_preview.hh"
#include "COM_context.hh"
#include "COM_implicit_input_operation.hh"
#include "COM_node_tree_evaluator.hh"
#include "COM_operation.hh"
#include "COM_pixel_operation.hh"
#include "COM_result.hh"
#include "COM_scheduler.hh"
#include "COM_utilities.hh"

namespace blender::compositor {

PixelOperation::PixelOperation(Context &context,
                               NodeTreeEvaluator &node_tree_evaluator,
                               const ComputeContext &compute_context,
                               const bool is_single_value)
    : Operation(context),
      node_tree_evaluator_(node_tree_evaluator),
      compute_context_(compute_context),
      is_single_value_(is_single_value)
{
}

Domain PixelOperation::compute_domain()
{
  if (is_single_value_) {
    return Domain::identity();
  }

  /* The operation domain of the pixel operation is just the domain of the first node because it is
   * the node that first set the domain of the pixel compile unit during construction as can be
   * seen in NodeTreeEvaluator::add_node_to_pixel_compile_unit. */
  BLI_assert(!node_tree_evaluator_.pixel_compile_unit().is_empty());
  return node_domains_.lookup(node_tree_evaluator_.pixel_compile_unit()[0]);
}

static destruct_ptr<nodes::eval_log::ImageInfoLog> get_image_info_log(
    LinearAllocator<> *allocator, const Domain &domain, const ResultPrecision &precision)
{
  return allocator->construct<nodes::eval_log::ImageInfoLog>(
      domain.data_size,
      domain.display_size,
      domain.data_offset,
      domain.pixel_size,
      domain.transformation,
      to_string(domain.realization_options.interpolation),
      to_string(domain.realization_options.extension_x),
      to_string(domain.realization_options.extension_y),
      to_string(precision));
}

void PixelOperation::log_data()
{
  nodes::eval_log::NodesEvalLog *log = this->context().nodes_evaluation_log();
  if (!log) {
    return;
  }
  nodes::eval_log::NodeTreeLogger &tree_logger = log->get_local_tree_logger(compute_context_);

  if (is_single_value_) {
    for (const bNodeSocket *output_socket : logged_outputs_) {
      Result &result = this->get_result(
          this->get_output_identifier_from_output_socket(*output_socket));
      tree_logger.log_value(output_socket->owner_node(), *output_socket, result.single_value());

      /* Logged results gets as an extra reference in pixel operations as can be seen in the
       * compute_results_reference_counts method, so release it after logging. */
      result.release();
    }

    return;
  }

  for (const bNode *node : node_tree_evaluator_.pixel_compile_unit()) {
    const Domain node_domain = node_domains_.lookup(node);
    /* Log output values. */
    for (const bNodeSocket *output_socket : node->output_sockets()) {
      if (!is_socket_available(output_socket)) {
        continue;
      }

      if (!output_socket->is_logically_linked()) {
        continue;
      }

      tree_logger.output_socket_values.append(
          *tree_logger.allocator,
          {
              node->identifier,
              output_socket->index(),
              get_image_info_log(
                  tree_logger.allocator, node_domain, this->context().get_precision()),
          });
    }

    /* Log input values. */
    for (const bNodeSocket *input_socket : node->input_sockets()) {
      if (!is_socket_available(input_socket)) {
        continue;
      }

      if (node_tree_evaluator_.schedule().unneeded_inputs.contains(input_socket)) {
        continue;
      }

      /* The input has an implicit value. Get the input that corresponds to it, if it is a single
       * value, log that single value, if not, we log the node domain. */
      const InputDescriptor input_descriptor = input_descriptor_from_input_socket(input_socket);
      if (!input_socket->is_logically_linked() && input_descriptor.implicit_input.has_value()) {
        const std::string &input_identifier = implicit_inputs_to_input_identifiers_map_.lookup(
            input_descriptor.implicit_input.value());
        const Result &input = this->get_input(input_identifier);
        if (input.is_single_value()) {
          tree_logger.log_value(*node, *input_socket, input.single_value());
          continue;
        }

        tree_logger.input_socket_values.append(
            *tree_logger.allocator,
            {
                node->identifier,
                input_socket->index(),
                get_image_info_log(
                    tree_logger.allocator, node_domain, this->context().get_precision()),
            });
        continue;
      }

      if (!input_socket->is_logically_linked()) {
        continue;
      }

      /* The input is linked to a node that is inside the pixel operation, so skip it since it will
       * inherit its value from an output that was logged above. */
      const bNodeSocket &linked_output = *input_socket->logically_linked_sockets()[0];
      if (node_tree_evaluator_.pixel_compile_unit().contains(&linked_output.owner_node())) {
        continue;
      }

      /* Otherwise, it is linked to a node that is outside of the compile unit. If it is a single
       * value, skip it since it will inherit its value from an output that was logged before, if
       * not, we log the operation node domain. */
      const Result &input = node_tree_evaluator_.get_result_from_output_socket(linked_output);
      if (input.is_single_value()) {
        continue;
      }

      tree_logger.input_socket_values.append(
          *tree_logger.allocator,
          {
              node->identifier,
              input_socket->index(),
              get_image_info_log(
                  tree_logger.allocator, node_domain, this->context().get_precision()),
          });
    }
  }

  for (const bNodeSocket *output : preview_outputs_) {
    Result &result = this->get_result(get_output_identifier_from_output_socket(*output));
    ImBuf *preview = compositor::compute_preview(context(), result);
    tree_logger.node_image_previews.append(*tree_logger.allocator,
                                           {output->owner_node().identifier, preview});

    /* Preview results gets as an extra reference in pixel operations as can be seen in the
     * compute_results_reference_counts method, so release it after computing preview. */
    result.release();
  }
}

void PixelOperation::compute_node_domain(const bNode &node)
{
  if (is_single_value_) {
    return;
  }

  /* Default to an identity domain in case no domain input was found, most likely because all
   * inputs are single values. */
  Domain node_domain = Domain::identity();
  int current_domain_priority = std::numeric_limits<int>::max();

  /* Go over the inputs and find the domain of the non single value input with the highest domain
   * priority. */
  for (const bNodeSocket *input : node.input_sockets()) {
    if (!is_socket_available(input)) {
      continue;
    }

    const InputDescriptor input_descriptor = input_descriptor_from_input_socket(input);

    const bNodeSocket *output = get_output_linked_to_input(*input);
    if (!output) {
      /* The input does not have an implicit input, so it is a single that can't be a domain input
       * and we skip it. */
      if (!input_descriptor.implicit_input.has_value()) {
        continue;
      }

      const std::optional<Domain> domain = ImplicitInputOperation::get_domain(
          this->context(), input_descriptor.implicit_input.value());
      if (!domain.has_value()) {
        /* The input has an implicit input, but it is a single value that can't be a domain input
         * and we skip it. */
        continue;
      }

      /* Otherwise, the input has the domain of the implicit input. Notice that the lower the
       * domain priority value is, the higher the priority is, hence the less than comparison. */
      if (input_descriptor.domain_priority < current_domain_priority) {
        node_domain = domain.value();
        current_domain_priority = input_descriptor.domain_priority;
      }
      continue;
    }

    /* If the output belongs to a node that is part of the pixel compile unit, then the domain of
     * the input is the domain of the compile unit itself. */
    if (node_tree_evaluator_.pixel_compile_unit().contains(&output->owner_node())) {
      /* Notice that the lower the domain priority value is, the higher the priority is, hence the
       * less than comparison. */
      if (input_descriptor.domain_priority < current_domain_priority) {
        node_domain = node_domains_.lookup(&output->owner_node());
        current_domain_priority = input_descriptor.domain_priority;
      }
      continue;
    }

    const Result &result = node_tree_evaluator_.get_result_from_output_socket(*output);

    /* A single value input can't be a domain input. */
    if (result.is_single_value() || input_descriptor.expects_single_value) {
      continue;
    }

    /* An input that skips operation domain realization can't be a domain input. */
    if (input_descriptor.realization_mode != InputRealizationMode::OperationDomain) {
      continue;
    }

    /* Notice that the lower the domain priority value is, the higher the priority is, hence the
     * less than comparison. */
    if (input_descriptor.domain_priority < current_domain_priority) {
      node_domain = result.domain().realize_transformation();
      current_domain_priority = input_descriptor.domain_priority;
    }
  }

  node_domains_.add_new(&node, node_domain);
}

StringRef PixelOperation::get_output_identifier_from_output_socket(
    const bNodeSocket &output_socket)
{
  return output_sockets_to_output_identifiers_map_.lookup(&output_socket);
}

Map<std::string, const bNodeSocket *> &PixelOperation::get_inputs_to_linked_outputs_map()
{
  return inputs_to_linked_outputs_map_;
}

Map<ImplicitInputType, std::string> &PixelOperation::get_implicit_inputs_to_input_identifiers_map()
{
  return implicit_inputs_to_input_identifiers_map_;
}

int PixelOperation::get_internal_input_reference_count(const StringRef &identifier)
{
  return inputs_to_reference_counts_map_.lookup(identifier);
}

void PixelOperation::compute_results_reference_counts(const Schedule &schedule)
{
  for (const auto item : output_sockets_to_output_identifiers_map_.items()) {
    const bNodeSocket &output = *item.key;
    const std::string identifier = item.value;

    /* We ignore inputs that are part of the pixel compile unit, because they are internal and do
     * not deal with the result directly. */
    int reference_count = compute_output_reference_count(
        output, schedule, &node_tree_evaluator_.pixel_compile_unit());

    if (preview_outputs_.contains(&output)) {
      reference_count++;
    }

    if (logged_outputs_.contains(&output)) {
      reference_count++;
    }

    this->get_result(identifier).set_reference_count(reference_count);
  }
}

}  // namespace blender::compositor
