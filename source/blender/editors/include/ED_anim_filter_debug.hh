/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup editors
 */
#pragma once

#include "ED_anim_filter.hh"

namespace blender::ed::animfilter {

/* Stream operators for debug printing. */
std::ostream &operator<<(std::ostream &stream, ChannelTagType type);
std::ostream &operator<<(std::ostream &stream, const ChannelTag &tag);
std::ostream &operator<<(std::ostream &stream, const ChannelTagSet &tagset);
std::ostream &operator<<(std::ostream &stream, const ChannelTagStack &tagstack);
std::ostream &operator<<(std::ostream &stream, const ParsedSourcePath &rna_path);
std::ostream &operator<<(std::ostream &stream, DataChannelType type);
std::ostream &operator<<(std::ostream &stream, AnimationChannelType type);
std::ostream &operator<<(std::ostream &stream, const CollectionFilters &filters);
std::ostream &operator<<(std::ostream &stream, const GroupingParameters &params);

void debug_stream_hierarchy(std::ostream &stream,
                            const AnimationChannel &channel,
                            StringRef indent);

}  // namespace blender::ed::animfilter
