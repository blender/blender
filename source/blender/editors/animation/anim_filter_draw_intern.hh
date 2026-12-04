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
 */
uchar4 channel_color_from_rna_pointer(const PointerRNA &ptr);

}  // namespace blender::ed::animfilter
