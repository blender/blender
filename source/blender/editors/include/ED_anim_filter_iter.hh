/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup editors
 */
#pragma once

#include "BLI_function_ref.hh"

namespace blender::ed::animfilter {

class AnimationChannel;
class SummaryChannel;

/* The row_index is the depth first number of the row accounting for child channels. */
using ForEachChannelIndexCallback = FunctionRef<void(AnimationChannel &channel, int row_index)>;
using ForEachChannelCallback = FunctionRef<void(AnimationChannel &channel)>;

/**
 * Iterate all channels in depth-first order. This is the same order as the channels are listed
 * (top to bottom) in the dope sheet channel list (assuming they're all expanded).
 */
void foreach_channel(SummaryChannel &root, ForEachChannelCallback callback);

/**
 * Iterate all expanded channels and their children.
 *
 * \param visit_root determines if the given root channel is visited or if the loop starts at its
 * children.
 *
 * \returns the amount of rows visited
 */
int foreach_expanded(AnimationChannel &root,
                     bool visit_root,
                     ForEachChannelIndexCallback callback);

}  // namespace blender::ed::animfilter
