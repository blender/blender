/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include <limits>
#include <memory>

#define FMT_USE_RTTI 1
#include <fmt/format.h>
#include <fmt/std.h>

#include "PRF_profile.hh"

#include "BLI_map.hh"

#include "COM_context.hh"
#include "COM_conversion_operation.hh"
#include "COM_domain.hh"
#include "COM_input_descriptor.hh"
#include "COM_operation.hh"
#include "COM_realize_on_domain_operation.hh"
#include "COM_result.hh"
#include "COM_simple_operation.hh"

namespace blender::compositor {

Operation::Operation(Context &context) : context_(context) {}

Operation::~Operation() = default;

void Operation::evaluate()
{
  PRF_scope_with_name("compositor::Operation", ProfileCategory::Default);
  PRF_scope_set_dynamic_name("%s", fmt::format("{}", typeid(*this)).c_str());

  this->evaluate_input_processors();
  this->execute();
  this->log_data();
  input_processors_.clear();
}

const Result &Operation::get_input(const UString identifier) const
{
  return *results_mapped_to_inputs_.lookup(identifier);
}

Result &Operation::get_result(const UString identifier)
{
  return results_.lookup(identifier);
}

const Result &Operation::get_result(const UString identifier) const
{
  return results_.lookup(identifier);
}

bool Operation::is_result_needed(const UString identifier) const
{
  return are_results_needed_.lookup(identifier);
}

void Operation::set_is_result_needed(const UString identifier, const bool is_needed)
{
  are_results_needed_.lookup(identifier) = is_needed;
}

void Operation::map_input_to_result(const UString identifier, const Result *result)
{
  results_mapped_to_inputs_.add_new(identifier, result);
}

Context &Operation::context() const
{
  return context_;
}

Domain Operation::compute_domain()
{
  /* Default to an identity domain in case no domain input was found, most likely because all
   * inputs are single values. */
  Domain operation_domain = Domain::identity();
  int current_domain_priority = std::numeric_limits<int>::max();

  /* Go over the inputs and find the domain of the non single value input with the highest domain
   * priority. */
  for (const UString identifier : input_descriptors_.keys()) {
    const Result &result = this->get_input(identifier);
    const InputDescriptor &descriptor = this->get_input_descriptor(identifier);

    /* A single value input can't be a domain input. */
    if (result.is_single_value() || descriptor.expects_single_value) {
      continue;
    }

    /* An input that skips operation domain realization can't be a domain input. */
    if (descriptor.realization_mode != InputRealizationMode::OperationDomain) {
      continue;
    }

    /* Notice that the lower the domain priority value is, the higher the priority is, hence the
     * less than comparison. */
    if (descriptor.domain_priority < current_domain_priority) {
      operation_domain = result.domain();
      current_domain_priority = descriptor.domain_priority;
    }
  }

  return operation_domain;
}

void Operation::evaluate_input_processors()
{
  /* Each input processor type is added to all inputs entirely before the next type. This is done
   * because the construction of the input processors may depend on the result of previous input
   * processors for all inputs. For instance, the realize on domain input processor considers the
   * value of all inputs, so previous input processors for all inputs needs to be added and
   * evaluated first. */

  for (const UString identifier : results_mapped_to_inputs_.keys()) {
    SimpleOperation *conversion = ConversionOperation::construct_if_needed(
        this->context(), this->get_input(identifier), this->get_input_descriptor(identifier));
    this->add_and_evaluate_input_processor(identifier, conversion);
  }

  for (const UString identifier : results_mapped_to_inputs_.keys()) {
    SimpleOperation *realize_on_domain = RealizeOnDomainOperation::construct_if_needed(
        this->context(),
        this->get_input(identifier),
        this->get_input_descriptor(identifier),
        this->compute_domain());
    this->add_and_evaluate_input_processor(identifier, realize_on_domain);
  }
}

void Operation::log_data() {};

void Operation::populate_result(const UString identifier, const ResultType type)
{
  results_.add_new(identifier, this->context().create_result(type));
  are_results_needed_.add_new(identifier, true);
}

void Operation::declare_input_descriptor(const UString identifier, InputDescriptor descriptor)
{
  input_descriptors_.add_new(identifier, descriptor);
}

InputDescriptor &Operation::get_input_descriptor(const UString identifier)
{
  return input_descriptors_.lookup(identifier);
}

void Operation::allocate_default_remaining_outputs()
{
  for (const auto &item : results_.items()) {
    const UString identifier = item.key;
    Result &result = item.value;
    if (this->is_result_needed(identifier) && !result.is_allocated()) {
      result.allocate_invalid();
    }
  }
}

void Operation::add_and_evaluate_input_processor(const UString identifier,
                                                 SimpleOperation *processor)
{
  /* Allow null inputs to facilitate construct_if_needed pattern of addition. For instance, see the
   * implementation of the evaluate_input_processors method. */
  if (!processor) {
    return;
  }

  ProcessorsVector &processors = input_processors_.lookup_or_add_default(identifier);

  /* Get the result that should serve as the input for the processor. This is either the result
   * mapped to the input or the result of the last processor depending on whether this is the first
   * processor or not. */
  const bool processor_exist_already = !processors.is_empty();
  const Result &result = processor_exist_already ? processors.last()->get_result() :
                                                   this->get_input(identifier);

  /* Map the input result of the processor and add it to the processors vector. */
  processor->map_input_to_result(&result);
  processors.append(std::unique_ptr<SimpleOperation>(processor));

  /* Switch the result mapped to the input to be the output result of the processor. */
  results_mapped_to_inputs_.lookup(identifier) = &processor->get_result();

  processor->evaluate();

  /* The initial processor is no longer needed, so free it. The processors vector should just be
   * refactored into a single value in the future. */
  if (processor_exist_already) {
    processors.remove(0);
  }
}

}  // namespace blender::compositor
