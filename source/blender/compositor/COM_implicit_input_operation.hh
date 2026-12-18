/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include <optional>

#include "COM_domain.hh"
#include "COM_input_descriptor.hh"
#include "COM_input_operation.hh"

namespace blender::compositor {

class Context;

/* ------------------------------------------------------------------------------------------------
 * Implicit Input Operation
 *
 * An operation that outputs a result representing a specific implicit input. */
class ImplicitInputOperation : public InputOperation {
 private:
  /* The type of implicit input needed. */
  ImplicitInputType implicit_input_;

 public:
  ImplicitInputOperation(Context &context, const ImplicitInputType implicit_input);

  void execute() override;

  /* Returns the domain of the implicit input. If the implicit input is a single value,
   * std::nullopt is returned. */
  static std::optional<Domain> get_domain(const Context &context,
                                          const ImplicitInputType implicit_input);
};

}  // namespace blender::compositor
