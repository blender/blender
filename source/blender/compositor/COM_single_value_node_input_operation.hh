/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "COM_input_operation.hh"

namespace blender {
class ComputeContext;
struct bNodeSocket;
}  // namespace blender

namespace blender::compositor {

class Context;

/* ------------------------------------------------------------------------------------------------
 * Single Value Node Input Operation
 *
 * An operation that outputs a single value result whose value is the value of an unlinked input
 * socket. This is typically used to initialize the values of unlinked node input sockets. */
class SingleValueNodeInputOperation : public InputOperation {
 private:
  /* The input socket whose value will be computed as the operation's result. */
  const bNodeSocket &input_socket_;
  /* Compute context where the single value is defined. */
  const ComputeContext &compute_context_;

 public:
  SingleValueNodeInputOperation(Context &context,
                                const bNodeSocket &input_socket,
                                const ComputeContext &compute_context);

  /* Allocate a single value result and set its value to the default value of the input socket. */
  void execute() override;
};

}  // namespace blender::compositor
