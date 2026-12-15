/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "BLI_set.hh"
#include "BLI_vector_set.hh"

namespace blender {
struct bNodeTree;
struct bNode;
struct bNodeSocket;
struct ComputeContextHash;
class ComputeContext;

namespace bke {
class bNodeTreeZone;
}

}  // namespace blender

namespace blender::compositor {

class Context;
class Operation;

struct Schedule {
  /* The node group the schedule is for. */
  const bNodeTree &node_group;
  /* The zone that the schedule is for, if nullptr, the schedule is for the root node tree. */
  const bke::bNodeTreeZone *zone = nullptr;
  /* The node execution schedule. */
  VectorSet<const bNode *> nodes;
  /* Holds the set of all inputs sockets that needn't be computed because the node does not need
   * them, for instance, the unneeded inputs of a Switch node. */
  Set<const bNodeSocket *> unneeded_inputs;
};

/* Computes the execution schedule of the given node group in the given compute context. The
 * operation that the node tree is being scheduled for should be provided, allowing the retrieval
 * of operation inputs and outputs corresponding to group/zone input and output nodes, where the
 * identifiers of the sockets and operation inputs/outputs are assumed to match. Only output types
 * and node group outputs that are needed are computed. If a zone is provided, then only nodes in
 * the zone are scheduled. The execution schedule only includes the zone output node of child
 * zones, the caller will have to recursively schedule zones to fully schedule the node tree.
 *
 * This is essentially a post-order depth first traversal of the node tree from the needed output
 * nodes to the leaf input nodes, with informed order of traversal of dependencies based on a
 * heuristic estimation of the number of needed buffers. */
Schedule compute_schedule(const Context &context,
                          const bNodeTree &node_group,
                          const ComputeContext &compute_context,
                          const Operation &operation,
                          const bke::bNodeTreeZone *zone = nullptr);

/* Computes how many times the given output is referenced in the given schedule, ignoring outgoing
 * links to the given ignored nodes if not nullptr. */
int compute_output_reference_count(const bNodeSocket &output,
                                   const Schedule &schedule,
                                   const VectorSet<const bNode *> *ignored_nodes = nullptr);

}  // namespace blender::compositor
