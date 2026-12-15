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
class ChannelArena;
class ChannelArenaMaybeOwner;
class SummaryChannel;

/* The row_index is the depth first number of the row accounting for child channels. */
using ForEachChannelIndexCallback = FunctionRef<void(AnimationChannel &channel, int row_index)>;
using ForEachChannelCallback = FunctionRef<void(AnimationChannel &channel)>;

/**
 * Iterate all channels in depth-first order. This is the same order as the channels are listed
 * (top to bottom) in the dope sheet channel list (assuming they're all expanded).
 */
void foreach_channel(SummaryChannel &root, ForEachChannelCallback callback);

enum ChannelVisitRule : uint8_t {
  /* Visit all channels. */
  ALL = 0,
  /* Only visit channels that aren't hidden under collapsed parents. */
  VISIBLE = 1 << 0,
  /* The channel has to be selected. */
  SELECTED = 1 << 1,
  /* The channel has to be a datachannel. */
  DATACHANNEL = 1 << 2,
  /** The channel has to be unlocked and the data must be editable in the local file. See
   * ChannelSettingKey::LOCKED. */
  DATA_EDITABLE = 1 << 3,
  /** If set, the iteration will not visit children of a channel on which the callback is called.
   * This is useful for operations that already flush to children. */
  IGNORE_CHILDREN_OF_VISITED = 1 << 4,

};
ENUM_OPERATORS(ChannelVisitRule);

/**
 * Iterate the child channels of `root` in depth-first order.
 *
 * \param visit_rule determines if the callback is called on a channel or not.
 *
 * \warning Do not free source data structs in this loop as the same data may be referenced by
 * multiple channels meaning it will be read in subsequent loops.
 */
void foreach_channel(AnimationChannel &root,
                     ChannelVisitRule visit_rule,
                     ForEachChannelCallback callback);

/**
 * Iterate the child channels of `arena.root()` in depth-first order.
 *
 * \param visit_rule determines if the callback is called on a channel or not.
 *
 * \warning Do not free source data structs in this loop as the same data may be referenced by
 * multiple channels meaning it will be read in subsequent loops.
 */
void foreach_channel(ChannelArena &arena,
                     ChannelVisitRule visit_rule,
                     ForEachChannelCallback callback);

/**
 * Iterate the child channels of `arena->root()` in depth-first order.
 *
 * \param visit_rule determines if the callback is called on a channel or not.
 *
 * \warning Do not free source data structs in this loop as the same data may be referenced by
 * multiple channels meaning it will be read in subsequent loops.
 */
void foreach_channel(ChannelArenaMaybeOwner &arena,
                     ChannelVisitRule visit_rule,
                     ForEachChannelCallback callback);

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
