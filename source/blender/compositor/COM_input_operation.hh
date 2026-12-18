/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "BLI_ustring.hh"

#include "COM_operation.hh"
#include "COM_result.hh"

namespace blender::compositor {

/* ------------------------------------------------------------------------------------------------
 * Input Operation
 *
 * An input operation is an operation that takes no inputs and computes exactly one output. Such
 * operations are typically used as inputs to other nodes. */
class InputOperation : public Operation {
 private:
  /* The identifier of the output. This is constant for all operations. */
  static const UString output_identifier_;

 public:
  using Operation::Operation;

  /* Get a reference to the output result of the operation, this essentially calls the super
   * get_result method with the output identifier of the operation. */
  Result &get_result();

 protected:
  /* Populate the result of the operation, this essentially calls the super populate_result method
   * with the output identifier of the operation. */
  void populate_result(ResultType type);
};

}  // namespace blender::compositor
