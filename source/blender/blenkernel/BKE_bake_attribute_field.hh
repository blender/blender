/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#pragma once

#include "FN_field.hh"

namespace blender::bke::bake {

/**
 * When reading an attribute field from a bake, the type of the field may not be known immediately
 * because it used to not be stored. However, it can be derived later when all actually existing
 * attributes are known.
 */
class DeferredTypeAttributeFieldInput : public fn::FieldInput {
 public:
  std::string attribute_name;
  using DummyT = float;

  DeferredTypeAttributeFieldInput(std::string attribute_name)
      : fn::FieldInput(CPPType::get<DummyT>()), attribute_name(std::move(attribute_name))
  {
  }

  fn::FieldInputValues get_values_for_context(
      const fn::FieldInput::GetValuesParams &params) const override
  {
    return VArray<DummyT>::from_single({}, params.mask.min_array_size());
  }
};

}  // namespace blender::bke::bake
