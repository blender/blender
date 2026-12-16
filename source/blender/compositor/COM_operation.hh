/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include <memory>

#include "BLI_map.hh"
#include "BLI_ustring.hh"
#include "BLI_vector.hh"

#include "COM_context.hh"
#include "COM_domain.hh"
#include "COM_input_descriptor.hh"
#include "COM_result.hh"

namespace blender::compositor {

class SimpleOperation;

/* A type representing a vector of simple operations that store the input processors for a
 * particular input. */
using ProcessorsVector = Vector<std::unique_ptr<SimpleOperation>>;

/* ------------------------------------------------------------------------------------------------
 * Operation
 *
 * The operation is the basic unit of the compositor. The evaluator compiles the compositor node
 * tree into an ordered stream of operations which are then executed in order during evaluation.
 * The operation class can be sub-classed to implement a new operation. Operations have a number of
 * inputs and outputs that are declared during construction and are identified by string
 * identifiers. Inputs are declared by calling declare_input_descriptor providing an appropriate
 * descriptor. Those inputs are mapped to the results computed by other operations whose outputs
 * are linked to the inputs. Such mappings are established by the compiler during compilation by
 * calling the map_input_to_result method. Outputs are populated by calling the populate_result
 * method, providing a result of an appropriate type. Upon execution, the operation allocates a
 * result for each of its outputs and computes their value based on its inputs and options. Some
 * outputs of the operation might not be needed, in that case, its value should not be allocated
 * nor computed, see the are_results_needed_ member, the is_result_needed method, and the
 * set_is_result_needed method for more information.
 *
 * Each input may have one or more input processors, which are simple operations that process the
 * inputs before the operation is executed, see the discussion in COM_simple_operation.hh for more
 * information. And thus the effective input of the operation is the result of the last input
 * processor if one exists. Input processors are added and evaluated by calling the
 * evaluate_input_processors method, which provides a default implementation that does things like
 * implicit conversion, domain realization, and more. This default implementation can, however, be
 * overridden, extended, or removed.
 *
 * The operation is evaluated by calling the evaluate method, which first evaluates the input
 * processors, then it calls the execute method of the operation, and finally it releases the
 * results mapped to the inputs to declare that they are no longer needed. */
class Operation {
 private:
  /* A reference to the compositor context. This member references the same object in all
   * operations but is included in the class for convenience. */
  Context &context_;
  /* A mapping between each output of the operation identified by its identifier and the result for
   * that output. A result for each output of the operation should be constructed and added to the
   * map during operation construction by calling the populate_result method. The results should be
   * allocated and their contents should be computed in the execute method. */
  Map<UString, Result> results_;
  /* A mapping between each output of the operation identified by its identifier and whether it is
   * needed and should be computed. */
  Map<UString, bool> are_results_needed_;
  /* A mapping between each input of the operation identified by its identifier and its input
   * descriptor. Those descriptors should be declared during operation construction by calling the
   * declare_input_descriptor method. */
  Map<UString, InputDescriptor> input_descriptors_;
  /* A mapping between each input of the operation identified by its identifier and a pointer to
   * the computed result providing its data. The mapped result is either one that was computed by
   * another operation or one that was internally computed in the operation by the last input
   * processor for that input. It is the responsibility of the evaluator to map the inputs to their
   * linked results before evaluating the operation by calling the map_input_to_result method. */
  Map<UString, Result *> results_mapped_to_inputs_;
  /* A mapping between each input of the operation identified by its identifier and an ordered list
   * of simple operations to process that input. */
  Map<UString, ProcessorsVector> input_processors_;

 public:
  Operation(Context &context);

  virtual ~Operation();

  virtual void evaluate();

  /* Get a reference to the result connected to the input identified by the given identifier. */
  Result &get_input(UString identifier) const;

  /* Get a reference to the output result identified by the given identifier. */
  Result &get_result(UString identifier);
  const Result &get_result(UString identifier) const;

  /* Returns and sets the needed status of the operation output with the given identifier. It is
   * set to true if the output is needed and should be computed. */
  bool is_result_needed(UString identifier) const;
  void set_is_result_needed(UString identifier, bool is_needed);

  /* Map the input identified by the given identifier to the result providing its data. See
   * results_mapped_to_inputs_ for more details. This should be called by the evaluator to
   * establish links between different operations. */
  void map_input_to_result(UString identifier, Result *result);

  /* Free the results of the operation. Note that normally, operation results aren't freed by the
   * operation itself, but by the operations that consume those results, see the release_inputs
   * method. But this is used to force free results in cases like canceled evaluations where later
   * operations will not get evaluated and thus will not free the results it consumes. */
  void free_results();

  /* Returns a reference to the compositor context. */
  Context &context() const;

 protected:
  /* Compute the operation domain of this operation. By default, this implements a default logic
   * that infers the operation domain from the inputs, which may be overridden for a different
   * logic. See the discussion in COM_domain.hh for the inference logic and more information. */
  virtual Domain compute_domain();

  /* Add and evaluate any needed input processors, which essentially just involves calling the
   * add_and_evaluate_input_processor method with the needed processors. This is called before
   * executing the operation to prepare its inputs. The class defines a default implementation
   * which adds typically needed processors, but derived classes can override the method to have
   * a different implementation, extend the implementation, or remove it entirely. */
  virtual void evaluate_input_processors();

  /* This method should allocate the operation results, execute the operation, and compute the
   * output results. */
  virtual void execute() = 0;

  /* Log the data of the operation into the context logger. */
  virtual void log_data();

  /* Add a new result with the given type to the results_ map identified by the given output
   * identifier. This should be called during operation construction for all outputs. */
  void populate_result(UString identifier, ResultType type);

  /* Declare the descriptor of the input identified by the given identifier to be the given
   * descriptor. Adds the given descriptor to the input_descriptors_ map identified by the given
   * input identifier. This should be called during operation constructor for all inputs. */
  void declare_input_descriptor(UString identifier, InputDescriptor descriptor);

  /* Get a reference to the descriptor of the input identified by the given identified. */
  InputDescriptor &get_input_descriptor(UString identifier);

  /* Allocates all needed outputs that are not yet allocated and default initialize them. */
  void allocate_default_remaining_outputs();

 private:
  /* Given the identifier of an input of the operation and a processor operation:
   * - Add the given processor to the list of input processors for the input.
   * - Map the input of the processor to be the result of the last input processor or the result
   *   mapped to the input if no previous processors exists.
   * - Switch the result mapped to the input to be the output result of the processor.
   * - Evaluate the processor. */
  void add_and_evaluate_input_processor(UString identifier, SimpleOperation *processor);

  /* Release the results that are mapped to the inputs of the operation. This is called after the
   * evaluation of the operation to declare that the results are no longer needed by this
   * operation. */
  void release_inputs();
};

}  // namespace blender::compositor
