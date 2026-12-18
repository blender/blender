/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "BKE_node.hh"

#include "BLI_map.hh"
#include "BLI_ustring.hh"
#include "BLI_vector.hh"
#include "BLI_vector_set.hh"

#include "COM_context.hh"
#include "COM_operation.hh"

namespace blender {
class ComputeContext;
}

namespace blender::compositor {

class NodeTreeEvaluator;

/* A type representing a contiguous subset of the node execution schedule that will be compiled
 * into a Pixel Operation. */
using PixelCompileUnit = VectorSet<const bNode *>;

/* ------------------------------------------------------------------------------------------------
 * Pixel Operation
 *
 * An operation that is evaluated pixel-wise and is compiled from a contiguous subset of the node
 * execution schedule, whose nodes all represent pixel-wise operations. The subset of the node
 * execution schedule is called a Pixel Compile Unit and contains nodes that are called Pixel
 * nodes, see the discussion in COM_node_tree_evaluator.hh for more information. Since the nodes
 * inside the compile unit are all pixel wise, they can be combined into a single operation that
 * can be evaluated more efficiently. This is an abstract class that should be implemented to
 * compile and evaluate the compile unit as needed.
 *
 * Consider the following node graph with a node execution schedule denoted by the number on each
 * node. The compiler may decide to compile a subset of the execution schedule into a pixel
 * operation if they are all pixel nodes, in this case, the nodes from 3 to 5 were compiled
 * together into a pixel operation. This subset is called the pixel compile unit. See the
 * discussion in COM_node_tree_evaluator.hh for more information on the compilation process. Links
 * that are internal to the pixel operation are established between the input and outputs of the
 * pixel nodes, for instance, the links between nodes 3 and 4 as well as those between nodes 4
 * and 5. However, links that cross the boundary of the pixel operation needs special handling.
 *
 *                                        Pixel Operation
 *                   +------------------------------------------------------+
 * .------------.    |  .------------.  .------------.      .------------.  |  .------------.
 * |   Node 1   |    |  |   Node 3   |  |   Node 4   |      |   Node 5   |  |  |   Node 6   |
 * |            |----|--|            |--|            |------|            |--|--|            |
 * |            |  .-|--|            |  |            |  .---|            |  |  |            |
 * '------------'  | |  '------------'  '------------'  |   '------------'  |  '------------'
 *                 | +----------------------------------|-------------------+
 * .------------.  |                                    |
 * |   Node 2   |  |                                    |
 * |            |--'------------------------------------'
 * |            |
 * '------------'
 *
 * Links from nodes that are not part of the pixel operation to nodes that are part of the pixel
 * operation are considered inputs of the operation itself and are declared as such. For instance,
 * the link from node 1 to node 3 is declared as an input to the operation, and the same applies
 * for the links from node 2 to nodes 3 and 5. Note, however, that only one input is declared for
 * each distinct output socket, so both links from node 2 share the same input of the operation.
 *
 * Links from nodes that are part of the pixel operation to nodes that are not part of the pixel
 * operation are considered outputs of the operation itself and are declared as such. For instance,
 * the link from node 5 to node 6 is declared as an output to the operation. */
class PixelOperation : public Operation {
 protected:
  /* The node tree evaluator which currently contains a pixel compile unit that needs to be
   * compiled into this pixel operation. */
  NodeTreeEvaluator &node_tree_evaluator_;
  /* The compute context where this pixel operation is executing. */
  const ComputeContext &compute_context_;
  /* A map that associates the identifier of each input of the operation with the output socket it
   * is linked to. This is needed to help the compiler establish links between operations. */
  Map<UString, const bNodeSocket *> inputs_to_linked_outputs_map_;
  /* The list of output sockets outside of the pixel operation that provide a single value as an
   * input to a node inside the pixel operation. No inputs are declared for single values, they are
   * folded into the pixel operation by value, so we track them to free their values after
   * evaluation. */
  Vector<const bNodeSocket *> single_value_source_outputs_;
  /* A map that associates the output socket of a node that is not part of the pixel operation to
   * the identifier of the input of the operation that was declared for it. */
  Map<const bNodeSocket *, UString> outputs_to_declared_inputs_map_;
  /* A map that associates each of the needed implicit inputs with the identifiers of the inputs of
   * the operation that were declared for them. */
  Map<ImplicitInputType, UString> implicit_inputs_to_input_identifiers_map_;
  /* A map that associates the identifier of each input of the operation with the number of node
   * inputs that use it, that is, its reference count. This is needed to correct the reference
   * counts of outputs linked to the inputs of the operation, since the outputs that provide the
   * inputs aren't aware that multiple of their outgoing links are now part of a single pixel
   * operation. For instance, if an output is linked to both inputs of a Math node, its computed
   * reference count would be 2, but the pixel operation of the Math node would only create a
   * single shared input for it, so from the point of view of the evaluator, the reference count
   * should actually be 1. So the output's reference count should be corrected by decrementing it
   * by the internal reference count computed in this map minus 1. */
  Map<UString, int> inputs_to_reference_counts_map_;
  /* A map that associates the output socket that provides the result of an output of the operation
   * with the identifier of that output. This is needed to help the compiler establish links
   * between operations. */
  Map<const bNodeSocket *, UString> output_sockets_to_output_identifiers_map_;
  /* An inverse map of output_sockets_to_output_identifiers_map_. */
  Map<UString, const bNodeSocket *> output_identifiers_to_output_sockets_map_;
  /* A map that associates each node in the pixel operation with its operation domain. */
  Map<const bNode *, Domain> node_domains_;
  /* A vector set that stores all output sockets that are used as previews for nodes inside the
   * pixel operation. */
  VectorSet<const bNodeSocket *> preview_outputs_;
  /* A vector set that stores all output sockets that will be logged to the node evaluator log. */
  VectorSet<const bNodeSocket *> logged_outputs_;
  /* True if the operation operates on single values, that is, all of its inputs and outputs are
   * single values. */
  const bool is_single_value_;

 public:
  PixelOperation(Context &context,
                 NodeTreeEvaluator &node_tree_evaluator,
                 const ComputeContext &compute_context,
                 const bool is_single_value);

  Domain compute_domain() override;

  /* Log the values of all inputs and outputs of nodes inside the pixel operation as well as node
   * previews for all nodes in the pixel operations if the node requires a preview.
   *
   * Previews are computed from results that are populated for outputs that are used to compute
   * previews even if they are internally linked, and those outputs are stored and tracked in the
   * preview_outputs_ vector set, see the populate_results_for_node method for more information. */
  void log_data() override;

  /* Computes the operation domain of the given node given that the domains of its dependencies
   * were already computed. The node_domains_ is updated with the result after computation. */
  void compute_node_domain(const bNode &node);

  /* Get a reference to output_sockets_to_output_identifiers_map_. */
  const Map<const bNodeSocket *, UString> &get_output_sockets_to_output_identifiers_map() const;

  /* Get a reference to inputs_to_linked_outputs_map_. */
  const Map<UString, const bNodeSocket *> &get_inputs_to_linked_outputs_map() const;

  /* Get a reference to single_value_source_outputs_. */
  const Vector<const bNodeSocket *> &get_single_value_source_outputs() const;

  /* Get a reference to implicit_inputs_to_input_identifiers_map_. */
  const Map<ImplicitInputType, UString> &get_implicit_inputs_to_input_identifiers_map() const;

  /* Get a reference to preview_outputs_. */
  const VectorSet<const bNodeSocket *> &get_preview_outputs() const;

  /* Get a reference to logged_outputs_. */
  const VectorSet<const bNodeSocket *> &get_logged_outputs() const;

  /* Returns the internal reference count of the operation input with the given identifier. See the
   * inputs_to_reference_counts_map_ member for more information. */
  int get_internal_input_reference_count(UString identifier) const;
};

}  // namespace blender::compositor
