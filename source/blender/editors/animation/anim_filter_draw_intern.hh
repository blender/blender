/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "ED_anim_filter.hh"

namespace blender {
struct PointerRNA;
}  // namespace blender

namespace blender::ed::animfilter {

/**
 * Returns the color for the given PointerRNA type.
 * \param read_custom_group_colors if true and the `ptr` is an `RNA_ActionGroup`, returns the
 * colors from `bActionGroup::customCol`.
 */
uchar4 channel_color_from_rna_pointer(const PointerRNA &ptr, bool read_custom_group_colors);

/**
 * Loads the color specified in `bActioNGroup::customCol` and returns it.
 * If no color is specified for the group std::nullopt is returned.
 */
std::optional<uchar3> get_actiongroup_color(const bActionGroup *agrp);

}  // namespace blender::ed::animfilter
