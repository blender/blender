/* SPDX-FileCopyrightText: 2026 Blender Authors. All rights reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edanimation
 */

#include "ED_anim_filter.hh"

namespace blender::ed::animfilter {

/*
 * A summary channel and the data channels it owns. Used as a performance improvement during
 * grouping.
 */
struct SummaryContainer {
  SummaryChannel *summary = nullptr;
  /* The datachannels belonging to this summary. References a section of the sorted datachannels
   * array. */
  MutableSpan<DataChannel *> datachannels = {};

  bool operator==(const SummaryContainer &other) const
  {
    return other.summary == summary;
  }
};

struct NewGroupInfo {
  const ChannelTag *tag;
  MutableSpan<DataChannel *> channels;
  bool can_be_split;
};

/**
 * Split the given group into subgroups for the given tag type.
 * This changes the order of `datachannels` in summary_data. Any groups created will reduce the
 * length of `datachannels` in `summary_data`.
 *
 * This will run recursively in the case of multiple tags of the same type.
 *
 * \note This assumes that a datachannel will only ever exist under a single group. This is a hard
 * limitation of this algorithm as it cannot change the length of the DataChannel Vector.
 *
 * \returns groups with datachannels that can be split further using another tag.
 */
static Vector<SummaryContainer> split_group_for_tag(ChannelArena &arena,
                                                    SummaryContainer &summary_data,
                                                    const ChannelTagType tag_type,
                                                    const int tag_index,
                                                    const bool use_minimal_grouping)
{
  MutableSpan<DataChannel *> data_channels = summary_data.datachannels;
  if (summary_data.datachannels.size() == 0) {
    /* Can happen on empty files. */
    return {};
  }

  /* Grouping really is a data sorting problem. We need to get the DataChannels that belong
   * to the same group in sequence. Using a lambda here is the simplest solution since it
   * knows which tag we are searching for.
   *
   * Doing alphabetical sorting is not ideal since it could result in many sorting operations. This
   * could be improved with a custom sorting algorithm that uses the existing order of
   * `DataChannel`s and tries to modify it as little as possible for the given tag. Given how we
   * collect the channels they should be pretty sorted already. With that we could also figure out
   * the group borders in one go. */
  std::ranges::sort(data_channels, [&](const DataChannel *a, const DataChannel *b) {
    const ChannelTag *tag_a = a->tags().nth_by_type(tag_type, tag_index);
    const ChannelTag *tag_b = b->tags().nth_by_type(tag_type, tag_index);
    if (!tag_a && !tag_b) {
      /* Neither have the tag, no need to sort. */
      return false;
    }
    if (!tag_a) {
      return false;
    }
    if (!tag_b) {
      /* `tag_a` exists but not `tag_b`. So `a` should be before `b`. */
      return true;
    }
    return *tag_a < *tag_b;
  });

  /* After sorting, step through the `DataChannel`s and find the group borders. */
  const ChannelTag *group_tag = data_channels[0]->tags().nth_by_type(tag_type, tag_index);
  if (!group_tag) {
    /* This summary cannot be split with the given tag. */
    return {};
  }

  int group_start = 0;
  int group_length = 0;
  /* Set to true if any channel has more tags of the same type. */
  bool has_more_tags = false;
  Vector<NewGroupInfo> new_groups;
  for (const DataChannel *data_channel : data_channels) {
    const ChannelTag *tag = data_channel->tags().nth_by_type(tag_type, tag_index);
    if (!tag) {
      /* Channels without that tag are sorted to be at the end. They should not be grouped. */
      break;
    }
    if (*tag != *group_tag) {
      /* Move the already-visited channels into their group, and then start a new one for this
       * channel. */
      BLI_assert(group_length > 0);
      new_groups.append(
          {group_tag, summary_data.datachannels.slice(group_start, group_length), has_more_tags});
      group_start += group_length;
      has_more_tags = false;
      group_length = 0;
      group_tag = tag;
    }

    /* Store this tag in the current group. */
    group_length++;
    has_more_tags |= data_channel->tags().has_another_of_type(tag);
  }

  if (group_length > 0) {
    new_groups.append(
        {group_tag, summary_data.datachannels.slice(group_start, group_length), has_more_tags});
    group_start += group_length;
  }

  if (use_minimal_grouping && new_groups.size() == 1) {
    if (has_more_tags) {
      Vector<SummaryContainer> sub_splits = split_group_for_tag(
          arena, summary_data, tag_type, tag_index + 1, use_minimal_grouping);
      return sub_splits;
    }
    return {};
  }

  /* Shrink the span to only those data channels that did not get a new group. Those can be split
   * with another tag.*/
  summary_data.datachannels = summary_data.datachannels.drop_front(group_start);

  Vector<SummaryContainer> splitable_summaries;
  for (const NewGroupInfo &group_data : new_groups) {
    const ChannelTag *tag = group_data.tag;
    SummaryChannel *summary = arena.allocate_summary_channel(tag);
    summary_data.summary->add_child(*summary);
    SummaryContainer summary_container = {summary, group_data.channels};
    if (group_data.can_be_split) {
      /* Recursive call in case the group can be split further using the same tag. */
      Vector<SummaryContainer> sub_splits = split_group_for_tag(
          arena, summary_container, tag_type, tag_index + 1, use_minimal_grouping);
      splitable_summaries.extend(sub_splits);
    }
    if (summary_container.datachannels.size() > 0) {
      /* Given the recursive call above, the summary container may already be completely split. */
      splitable_summaries.append(summary_container);
    }
  }

  return splitable_summaries;
}

static void gather_tags(SummaryChannel &channel)
{
  bool has_seen_child = false;
  ChannelTagSet &channel_tag_set = channel.tags();

  /* Take the intersection of the tags of all children. */
  for (AnimationChannel *child : channel.children()) {
    if (child->type() == AnimationChannelType::SUMMARY) {
      gather_tags(*dynamic_cast<SummaryChannel *>(child));
    }

    if (has_seen_child) {
      channel_tag_set.update_intersect(child->tags());
    }
    else {
      channel_tag_set = child->tags();
      has_seen_child = true;
    }
  }
}

void group_channels(ChannelArena &arena)
{
  PRF_scope_with_name("ed::animfilter::group_channels", ProfileCategory::Editor);

  SummaryChannel *root = arena.allocate_summary_channel("Summary");

  /* All Summary Channels with at least 1 data channel. */
  Vector<SummaryContainer> splitable_summaries = {{root, arena.data_channels}};
  Vector<SummaryContainer *> completely_split;
  Vector<SummaryContainer> new_summaries;

  /* Stored as a separate variable so that it's clear which parts of the code depend on it. */
  const bool use_minimal_grouping = arena.grouping_params.use_minimal_grouping;

  for (const ChannelTagType tag_type : arena.grouping_params.tag_order) {
    for (SummaryContainer &to_split : splitable_summaries) {
      Vector<SummaryContainer> split_off_summaries = split_group_for_tag(
          arena, to_split, tag_type, /* tag_index= */ 0, use_minimal_grouping);
      new_summaries.extend(split_off_summaries);
      if (to_split.datachannels.size() == 0) {
        completely_split.append(&to_split);
      }
    }

    for (SummaryContainer *split : completely_split) {
      /* We don't care in which order the summaries are processed since they don't influence each
       * other. */
      splitable_summaries.remove_first_occurrence_and_reorder(*split);
    }
    completely_split.clear();

    splitable_summaries.extend(new_summaries);
    new_summaries.clear();
  }

  /* The summaries that remain will get their datachannels as children. */
  for (SummaryContainer &split : splitable_summaries) {
    for (DataChannel *channel : split.datachannels) {
      split.summary->add_child(*channel);
    }
  }

  /* Note: we gather tags *prior* to removing sentinel channels, so the
   * sentinel's tags get properly propagated to their parents. */
  gather_tags(*root);

  for (SummaryChannel *channel : arena.summary_channels) {
    channel->remove_sentinel_children();
    channel->sort_children();
  }

  root->finalize_after_grouping(arena.grouping_params.collapse_leaf_summaries);
}

}  // namespace blender::ed::animfilter
