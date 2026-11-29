/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup io
 */

#pragma once

#include "BLI_vector.hh"

namespace blender {

struct Depsgraph;
struct ModifierData;
struct Object;
struct Scene;

namespace io {

/**
 * This code is shared between the Alembic and USD exporters.
 * Temporarily disable the subdiv modifier on mesh objects,
 * if the subdiv modifier is last on the modifier stack.
 *
 * The destructor restores all disabled modifiers.
 *
 * It is done in a separate step before the exporter starts iterating over all
 * the frames, so that it only has to happen once per export.
 */
class SubdivModifierDisabler final {
 private:
  Depsgraph *depsgraph_;

  /* TODO: Track the object and its disabled modifier in a single struct and use just 1 Vector. */
  Vector<ModifierData *> disabled_modifiers_;
  Vector<Object *> modified_objects_;

 public:
  explicit SubdivModifierDisabler(Depsgraph *depsgraph);
  ~SubdivModifierDisabler();

  /**
   * Disable subdiv modifiers on all mesh objects.
   * \param include_simple: Also disable Simple subdiv modifiers.
   */
  void disable_modifiers(bool include_simple = false);

  /* Disallow copying. */
  SubdivModifierDisabler(const SubdivModifierDisabler &) = delete;
  SubdivModifierDisabler &operator=(const SubdivModifierDisabler &) = delete;

 private:
  /**
   * Disable the given modifier and add it to the disabled
   * modifiers list.
   */
  void disable_modifier(ModifierData *mod);
};

}  // namespace io
}  // namespace blender
