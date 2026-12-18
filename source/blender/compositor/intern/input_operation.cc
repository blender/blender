/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_ustring.hh"

#include "COM_input_operation.hh"
#include "COM_operation.hh"
#include "COM_result.hh"

namespace blender::compositor {

const UString InputOperation::output_identifier_ = "Output"_ustr;

Result &InputOperation::get_result()
{
  return Operation::get_result(output_identifier_);
}

void InputOperation::populate_result(const ResultType type)
{
  Operation::populate_result(output_identifier_, type);
}

}  // namespace blender::compositor
