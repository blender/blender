/* SPDX-FileCopyrightText: 2026 Blender Authors. All rights reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "DNA_ID.h"

#include "BKE_library.hh"

#include "ED_anim_filter.hh"
#include "ED_anim_filter_iter.hh"

namespace blender::ed::animfilter {

static int foreach_expanded_recursive(AnimationChannel &channel,
                                      int row_index,
                                      ForEachChannelIndexCallback callback)
{
  callback(channel, row_index);
  row_index++;
  if (channel.type() != AnimationChannelType::SUMMARY) {
    return row_index;
  }

  SummaryChannel &summary = static_cast<SummaryChannel &>(channel);
  if (summary.is_collapsed()) {
    return row_index;
  }
  for (AnimationChannel *child : summary.children()) {
    row_index = foreach_expanded_recursive(*child, row_index, callback);
  }
  return row_index;
}

int foreach_expanded(AnimationChannel &root,
                     const bool visit_root,
                     const ForEachChannelIndexCallback callback)
{
  if (visit_root) {
    return foreach_expanded_recursive(root, 0, callback);
  }
  if (root.type() != AnimationChannelType::SUMMARY) {
    return 0;
  }
  SummaryChannel &summary = static_cast<SummaryChannel &>(root);
  int row_index = 0;
  for (AnimationChannel *child : summary.children()) {
    row_index = foreach_expanded_recursive(*child, row_index, callback);
  }
  return row_index;
}

static void foreach_channel_recursive(AnimationChannel &channel,
                                      const ForEachChannelCallback callback)
{
  callback(channel);
  if (channel.type() != AnimationChannelType::SUMMARY) {
    return;
  }

  SummaryChannel &summary = static_cast<SummaryChannel &>(channel);
  for (AnimationChannel *child : summary.children()) {
    foreach_channel_recursive(*child, callback);
  }
}

void foreach_channel(SummaryChannel &root, const ForEachChannelCallback callback)
{
  foreach_channel_recursive(root, callback);
}

void foreach_channel(AnimationChannel &channel,
                     const ChannelVisitRule visit_rule,
                     const ForEachChannelCallback callback)
{
  bool execute_callback = true;
  bool visit_children = true;

  if (visit_rule & ChannelVisitRule::SELECTED) {
    execute_callback &= channel.is_selected();
  }
  if (visit_rule & ChannelVisitRule::DATACHANNEL) {
    execute_callback &= channel.type() == AnimationChannelType::DATA;
  }
  if (visit_rule & ChannelVisitRule::DATA_EDITABLE) {
    execute_callback &= !channel.is_setting_on(ChannelSettingKey::LOCKED);
    execute_callback &= channel.is_source_editable();
  }

  if (execute_callback) {
    callback(channel);
    if (visit_rule & ChannelVisitRule::IGNORE_CHILDREN_OF_VISITED) {
      visit_children = false;
    }
  }

  if (channel.type() != AnimationChannelType::SUMMARY || !visit_children) {
    return;
  }

  SummaryChannel &summary_channel = static_cast<SummaryChannel &>(channel);
  if ((visit_rule & ChannelVisitRule::VISIBLE) && summary_channel.is_collapsed()) {
    /* Child channels are not visible. */
    return;
  }
  for (AnimationChannel *child : summary_channel.children()) {
    foreach_channel(*child, visit_rule, callback);
  }
}

void foreach_channel(ChannelArena &arena,
                     const ChannelVisitRule visit_rule,
                     const ForEachChannelCallback callback)
{
  SummaryChannel *root = arena.root();
  if (!root) {
    return;
  }
  foreach_channel(*root, visit_rule, callback);
}

void foreach_channel(ChannelArenaMaybeOwner &arena,
                     const ChannelVisitRule visit_rule,
                     const ForEachChannelCallback callback)
{
  if (!arena.has_value()) {
    return;
  }
  SummaryChannel *root = arena->root();
  if (!root) {
    return;
  }
  foreach_channel(*root, visit_rule, callback);
}

}  // namespace blender::ed::animfilter
