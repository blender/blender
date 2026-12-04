/* SPDX-FileCopyrightText: 2026 Blender Authors. All rights reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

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
  if (summary.is_collapsed()) {
    return 0;
  }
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

}  // namespace blender::ed::animfilter
