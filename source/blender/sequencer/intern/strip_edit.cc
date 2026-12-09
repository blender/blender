/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2009 Blender Authors
 * SPDX-FileCopyrightText: 2005-2006 Peter Schlaile <peter [at] schlaile [dot] de>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup sequencer
 */

#include "DNA_scene_types.h"
#include "DNA_sequence_types.h"

#include "BLI_listbase.hh"
#include "BLI_math_base_c.hh"
#include "BLI_string.hh"
#include "BLI_string_utf8.hh"

#include "BLT_translation.hh"

#include "BKE_animsys.hh"
#include "BKE_sound.hh"

#include "strip_time.hh"

#include "SEQ_add.hh"
#include "SEQ_animation.hh"
#include "SEQ_channels.hh"
#include "SEQ_connect.hh"

#include "SEQ_edit.hh"
#include "SEQ_effects.hh"
#include "SEQ_iterator.hh"
#include "SEQ_relations.hh"
#include "SEQ_render.hh"
#include "SEQ_sequencer.hh"
#include "SEQ_time.hh"
#include "SEQ_transform.hh"
#include "SEQ_utils.hh"

#include <cstring>

namespace blender::seq {

bool edit_strip_swap(Scene *scene, Strip *strip_a, Strip *strip_b, const char **r_error_str)
{
  char name[sizeof(strip_a->name)];

  if (strip_a->content_duration(scene) != strip_b->content_duration(scene)) {
    *r_error_str = N_("Strips must be the same length");
    return false;
  }

  /* type checking, could be more advanced but disallow sound vs non-sound copy */
  if (strip_a->type != strip_b->type) {
    if (strip_a->type == STRIP_TYPE_SOUND || strip_b->type == STRIP_TYPE_SOUND) {
      *r_error_str = N_("Strips were not compatible");
      return false;
    }

    /* disallow effects to swap with non-effects strips */
    if (strip_a->is_effect() != strip_b->is_effect()) {
      *r_error_str = N_("Strips were not compatible");
      return false;
    }

    if (strip_a->is_effect() && strip_b->is_effect()) {
      if (strip_a->effect_num_inputs_get() != strip_b->effect_num_inputs_get()) {
        *r_error_str = N_("Strips must have the same number of inputs");
        return false;
      }
    }
  }

  dna::shallow_swap(*strip_a, *strip_b);

  /* swap back names so animation fcurves don't get swapped */
  STRNCPY(name, strip_a->name + 2);
  STRNCPY(MutableCStr(strip_a->name).drop_front(2), strip_b->name + 2);
  STRNCPY(MutableCStr(strip_b->name).drop_front(2), name);

  /* swap back opacity, and overlay mode */
  std::swap(strip_a->blend_mode, strip_b->blend_mode);
  std::swap(strip_a->blend_opacity, strip_b->blend_opacity);

  std::swap(strip_a->prev, strip_b->prev);
  std::swap(strip_a->next, strip_b->next);
  std::swap(strip_a->start, strip_b->start);
  std::swap(strip_a->startofs, strip_b->startofs);
  const float tmp_offset = strip_a->end_offset();
  strip_a->end_offset_set(strip_b->end_offset());
  strip_b->end_offset_set(tmp_offset);
  std::swap(strip_a->channel, strip_b->channel);
  strip_time_effect_range_set(scene, strip_a);
  strip_time_effect_range_set(scene, strip_b);

  strip_lookup_invalidate(editing_get(scene));

  return true;
}

static void strip_update_muting_recursive(const Scene *scene,
                                          ListBaseT<SeqTimelineChannel> *channels,
                                          ListBaseT<Strip> *seqbasep,
                                          Strip *strip_meta,
                                          const bool mute)
{
  /* For sound we go over full meta tree to update muted state,
   * since sound is played outside of evaluating the imbufs. */
  for (Strip &strip : *seqbasep) {
    bool strip_mute = (mute || render_is_muted(channels, &strip));

    if (strip.type == STRIP_TYPE_META) {
      /* if this is the current meta-strip, unmute because
       * all strips above this were set to mute */
      if (&strip == strip_meta) {
        strip_mute = false;
      }

      strip_update_muting_recursive(
          scene, &strip.channels, &strip.seqbase, strip_meta, strip_mute);
    }
    else if (ELEM(strip.type, STRIP_TYPE_SOUND, STRIP_TYPE_SCENE)) {
      if (strip.runtime->scene_sound) {
        BKE_sound_mute_scene_sound(scene, strip.runtime->scene_sound, strip_mute);
      }
    }
  }
}

void edit_update_muting(const Scene *scene)
{
  Editing *ed = scene->ed;
  if (ed) {
    /* mute all sounds up to current metastack list */
    MetaStack *ms = ed->metastack.last();

    if (ms) {
      strip_update_muting_recursive(scene, &ed->channels, &ed->seqbase, ms->parent_strip, true);
    }
    else {
      strip_update_muting_recursive(scene, &ed->channels, &ed->seqbase, nullptr, false);
    }
  }
}

void edit_flag_for_removal(Scene *scene, Strip *strip)
{
  Editing *ed = editing_get(scene);
  if (strip == nullptr || ed == nullptr ||
      flag_is_set(strip->runtime->flag, StripRuntimeFlag::MarkForDelete))
  {
    return;
  }

  VectorSet<Strip *> strips_to_delete;
  strips_to_delete.add_new(strip);

  /* Delete effects that use `strip` as an input (either directly or through another effect), and
   * the contents of any meta strip. Effect inputs are always in the same seqbase as the effect. */
  expand_strips(ed, strips_to_delete, StripRelation::Effects | StripRelation::MetaContents);

  for (Strip *strip_to_mark : strips_to_delete) {
    strip_to_mark->runtime->flag |= StripRuntimeFlag::MarkForDelete;
  }

  /* Clear deleted strips from modifiers. The user strip can be in a different seqbase. */
  foreach_strip(&ed->seqbase, [&](Strip *user_strip) {
    for (StripModifierData &smd : user_strip->modifiers) {
      if (strips_to_delete.contains(smd.mask_strip)) {
        smd.mask_strip = nullptr;
      }
    }
    return true;
  });
}

void edit_remove_flagged_strips(Scene *scene, ListBaseT<Strip> *seqbase)
{
  for (Strip &strip : seqbase->items_mutable()) {
    if (flag_is_set(strip.runtime->flag, StripRuntimeFlag::MarkForDelete)) {
      if (strip.type == STRIP_TYPE_META) {
        edit_remove_flagged_strips(scene, &strip.seqbase);
      }
      free_animdata(scene, &strip);
      BLI_remlink(seqbase, &strip);
      strip_free(scene, &strip);
      strip_lookup_invalidate(scene->ed);
    }
  }
}

bool edit_move_strip_to_seqbase(Scene *scene,
                                ListBaseT<Strip> *seqbase,
                                Strip *strip,
                                ListBaseT<Strip> *dst_seqbase)
{
  Strip *old_meta = lookup_meta_by_strip(scene->ed, strip);
  if (old_meta != nullptr) {
    relations_invalidate_cache_raw(scene, old_meta);
  }

  /* Move to meta. */
  BLI_remlink(seqbase, strip);
  BLI_addtail(dst_seqbase, strip);
  strip_lookup_invalidate(scene->ed);

  /* Invalidate the strip, as well as its new parent meta strip (after being moved above). */
  relations_invalidate_cache(scene, strip);

  /* Update meta. */
  transform_shuffle_vertical(dst_seqbase, {strip}, scene);

  return true;
}

bool edit_move_strip_to_meta(Scene *scene,
                             Strip *src_strip,
                             Strip *dst_stripm,
                             const char **r_error_str)
{
  /* Find the appropriate seqbase */
  Editing *ed = editing_get(scene);
  ListBaseT<Strip> *seqbase = get_seqbase_by_strip(scene, src_strip);

  if (dst_stripm->type != STRIP_TYPE_META) {
    *r_error_str = N_("Cannot move strip to non-meta strip");
    return false;
  }

  if (src_strip == dst_stripm) {
    *r_error_str = N_("Strip cannot be moved into itself");
    return false;
  }

  if (seqbase == &dst_stripm->seqbase) {
    *r_error_str = N_("Moved strip is already inside provided meta strip");
    return false;
  }

  if (src_strip->type == STRIP_TYPE_META && exists_in_seqbase(dst_stripm, &src_strip->seqbase)) {
    *r_error_str = N_("Moved strip is parent of provided meta strip");
    return false;
  }

  if (!exists_in_seqbase(dst_stripm, &ed->seqbase)) {
    *r_error_str = N_("Cannot move strip to different scene");
    return false;
  }

  VectorSet<Strip *> strips;
  strips.add(src_strip);
  expand_strips(ed, strips, StripRelation::EffectChain);

  for (const Strip *strip : strips) {
    if (strip == dst_stripm ||
        (strip->type == STRIP_TYPE_META && exists_in_seqbase(dst_stripm, &strip->seqbase)))
    {
      *r_error_str = N_("Effect chain of moved strip includes provided meta strip or its parent");
      return false;
    }
    /* Effect chains in different layers of the metastack is impossible via UI, but might be
     * reachable from Python. Eventually we should make it impossible to do so from Python too. */
    if (BLI_findindex(seqbase, strip) == -1) {
      *r_error_str = N_("Effect chain of moved strip is not in the same meta strip");
      return false;
    }
  }

  for (Strip *strip : strips) {
    /* Move to meta. */
    edit_move_strip_to_seqbase(scene, seqbase, strip, &dst_stripm->seqbase);
  }

  time_update_meta_strip_range(scene, dst_stripm);

  return true;
}

static void seq_split_set_right_hold_offset(Main *bmain,
                                            Scene *scene,
                                            Strip *strip,
                                            int timeline_frame)
{
  const float content_start = strip->content_start();
  const float content_end = strip->content_end(scene);

  /* Adjust within range of extended still-frames before strip. */
  if (timeline_frame < content_start) {
    const float offset = content_start + 1 - timeline_frame;
    strip->start -= offset;
    strip->startofs += offset;
  }
  /* Adjust within range of strip contents. */
  else if ((timeline_frame >= content_start) && (timeline_frame <= content_end)) {
    strip->end_offset_set(0);
    const float scene_fps = float(scene->r.frs_sec) / float(scene->r.frs_sec_base);
    const float speed_factor = strip->source_playback_rate_factor(scene_fps);
    strip->anim_endofs += round_fl_to_int((content_end - timeline_frame) * speed_factor);
  }

  add_update_source_duration(bmain, scene, strip);
  strip->right_handle_set(scene, timeline_frame);
}

static void seq_split_set_left_hold_offset(Main *bmain,
                                           Scene *scene,
                                           Strip *strip,
                                           int timeline_frame)
{
  const float content_start = strip->content_start();
  const float content_end = strip->content_end(scene);

  /* Adjust within range of strip contents. */
  if ((timeline_frame >= content_start) && (timeline_frame <= content_end)) {
    const float scene_fps = float(scene->r.frs_sec) / float(scene->r.frs_sec_base);
    const float speed_factor = strip->source_playback_rate_factor(scene_fps);
    strip->anim_startofs += round_fl_to_int((timeline_frame - content_start) * speed_factor);
    strip->start = timeline_frame;
    strip->startofs = 0;
  }
  /* Adjust within range of extended still-frames after strip. */
  else if (timeline_frame > content_end) {
    const float offset = timeline_frame - content_end + 1;
    strip->start += offset;
    strip->end_offset_set(strip->end_offset() + offset);
  }

  add_update_source_duration(bmain, scene, strip);
  strip->left_handle_set(scene, timeline_frame);
}

bool edit_frame_splits_strip(const Scene *scene, const Strip *strip, const int timeline_frame)
{
  return timeline_frame > strip->left_handle() && timeline_frame < strip->right_handle(scene);
}

Vector<Strip *> edit_split_strips_get(Scene *scene,
                                      const int frame,
                                      const std::optional<int> channel,
                                      const bool only_selected)
{
  Editing *ed = editing_get(scene);
  const ListBaseT<SeqTimelineChannel> *channels = channels_displayed_get(ed);

  Vector<Strip *> strips;
  for (Strip &strip : *ed->current_strips()) {
    if (!edit_frame_splits_strip(scene, &strip, frame)) {
      continue;
    }
    if (only_selected && (strip.flag & SEQ_SELECT) == 0) {
      continue;
    }
    if (channel) {
      if (strip.channel == *channel) {
        return {&strip};
      }
      continue;
    }
    if (!only_selected && transform_is_locked(channels, &strip)) {
      continue;
    }
    strips.append(&strip);
  }
  return strips;
}

static void seq_edit_split_handle_strip_offsets(Main *bmain,
                                                Scene *scene,
                                                Strip *left_strip,
                                                Strip *right_strip,
                                                const int timeline_frame,
                                                const eSplitMethod method)
{
  if (edit_frame_splits_strip(scene, right_strip, timeline_frame)) {
    switch (method) {
      case SPLIT_SOFT:
        right_strip->left_handle_set(scene, timeline_frame);
        break;
      case SPLIT_HARD:
        seq_split_set_left_hold_offset(bmain, scene, right_strip, timeline_frame);
        break;
    }
  }

  if (edit_frame_splits_strip(scene, left_strip, timeline_frame)) {
    switch (method) {
      case SPLIT_SOFT:
        left_strip->right_handle_set(scene, timeline_frame);
        break;
      case SPLIT_HARD:
        seq_split_set_right_hold_offset(bmain, scene, left_strip, timeline_frame);
        break;
    }
  }
}

static bool seq_edit_split_effect_inputs_intersect(const Scene *scene,
                                                   const Strip *strip,
                                                   const int timeline_frame)
{
  bool input_does_intersect = false;
  if (strip->input1) {
    input_does_intersect |= edit_frame_splits_strip(scene, strip->input1, timeline_frame);
    if (strip->input1->is_effect()) {
      input_does_intersect |= seq_edit_split_effect_inputs_intersect(
          scene, strip->input1, timeline_frame);
    }
  }
  if (strip->input2) {
    input_does_intersect |= edit_frame_splits_strip(scene, strip->input2, timeline_frame);
    if (strip->input2->is_effect()) {
      input_does_intersect |= seq_edit_split_effect_inputs_intersect(
          scene, strip->input2, timeline_frame);
    }
  }
  return input_does_intersect;
}

static bool seq_edit_split_operation_permitted_check(const Scene *scene,
                                                     Span<Strip *> strips,
                                                     const int timeline_frame,
                                                     const char **r_error)
{
  for (Strip *strip : strips) {
    const ListBaseT<SeqTimelineChannel> *channels = channels_displayed_get(editing_get(scene));
    if (transform_is_locked(channels, strip)) {
      *r_error = "Strip is locked, cannot split";
      return false;
    }
    if (!strip->is_effect()) {
      continue;
    }
    if (!edit_frame_splits_strip(scene, strip, timeline_frame)) {
      continue;
    }
    if (strip->effect_num_inputs_get() <= 1) {
      continue;
    }
    if (effect_is_transition(strip->type)) {
      *r_error = "Splitting transition effect is not permitted.";
      return false;
    }
    if (!seq_edit_split_effect_inputs_intersect(scene, strip, timeline_frame)) {
      *r_error = "Effect inputs don't overlap. Can not split such effect.";
      return false;
    }
  }
  return true;
}

Vector<Strip *> edit_strips_split(Main *bmain,
                                  Scene *scene,
                                  ListBaseT<Strip> *seqbase,
                                  const Span<Strip *> strips_to_split,
                                  const int timeline_frame,
                                  const eSplitMethod method,
                                  const StripRelation include,
                                  const char **r_error)
{
  /* Whole strip effect chain must be duplicated in order to preserve relationships. */
  VectorSet<Strip *> strips;
  for (Strip *strip : strips_to_split) {
    if (strips.contains(strip) || !edit_frame_splits_strip(scene, strip, timeline_frame)) {
      continue;
    }
    VectorSet<Strip *> chain;
    chain.add(strip);
    expand_strips(editing_get(scene), chain, include);
    if (seq_edit_split_operation_permitted_check(scene, chain, timeline_frame, r_error)) {
      strips.add_multiple(chain.as_span());
    }
  }
  if (strips.is_empty()) {
    return {};
  }

  /* Store `F-Curves`, so original ones aren't renamed. */
  AnimationBackup animation_backup{};
  animation_backup_original(scene, &animation_backup);

  /* This group of strips can keep its connections since they're all split at the same frame,
   * producing copies that match one another. Any outside strips that reference in must be cut. */
  cut_outside_connections(strips);

  ListBaseT<Strip> left_strips = {nullptr, nullptr};
  for (Strip *strip_iter : strips) {
    /* Move strips in collection from seqbase to new ListBase. */
    BLI_remlink(seqbase, strip_iter);
    BLI_addtail(&left_strips, strip_iter);

    /* Duplicate curves from backup, so they can be renamed along with split strips. */
    animation_duplicate_backup_to_scene(scene, strip_iter, &animation_backup);
  }

  /* Duplicate ListBase. */
  ListBaseT<Strip> right_strips = {nullptr, nullptr};
  seqbase_duplicate_recursive(
      bmain, scene, scene, &right_strips, &left_strips, StripDuplicate::All, 0);

  Strip *left_strip = left_strips.first();
  Strip *right_strip = right_strips.first();
  Vector<Strip *> return_strips;

  /* Move strips from detached `ListBase`, otherwise they can't be flagged for removal. */
  BLI_movelisttolist(seqbase, &left_strips);
  BLI_movelisttolist(seqbase, &right_strips);

  /* Rename duplicated strips. This has to be done immediately after adding
   * strips to seqbase, for lookup cache to work correctly. */
  Strip *strip_rename = right_strip;
  for (; strip_rename; strip_rename = strip_rename->next) {
    ensure_unique_name(bmain, strip_rename, scene, true, {});
  }

  /* Split strips. */
  while (left_strip && right_strip) {
    if (left_strip->left_handle() >= timeline_frame) {
      edit_flag_for_removal(scene, left_strip);
    }
    else if (right_strip->right_handle(scene) <= timeline_frame) {
      edit_flag_for_removal(scene, right_strip);
    }
    else {
      return_strips.append(right_strip);
    }

    seq_edit_split_handle_strip_offsets(
        bmain, scene, left_strip, right_strip, timeline_frame, method);
    left_strip = left_strip->next;
    right_strip = right_strip->next;
  }

  edit_remove_flagged_strips(scene, seqbase);
  animation_restore_original(scene, &animation_backup);

  return return_strips;
}

Strip *edit_strip_split(Main *bmain,
                        Scene *scene,
                        ListBaseT<Strip> *seqbase,
                        Strip *strip,
                        const int timeline_frame,
                        const eSplitMethod method,
                        const bool ignore_connections,
                        const char **r_error)
{
  const StripRelation include = ignore_connections ? StripRelation::EffectChain :
                                                     StripRelation::ConnectedEffectChain;
  const Vector<Strip *> right_strips = edit_strips_split(
      bmain, scene, seqbase, {strip}, timeline_frame, method, include, r_error);
  return right_strips.is_empty() ? nullptr : right_strips.first();
}

bool edit_remove_gaps(Scene *scene,
                      ListBaseT<Strip> *seqbase,
                      const int initial_frame,
                      const bool remove_all_gaps)
{
  GapInfo gap_info = {0};
  seq_time_gap_info_get(scene, seqbase, initial_frame, &gap_info);

  if (!gap_info.gap_exists) {
    return false;
  }

  if (remove_all_gaps) {
    while (gap_info.gap_exists) {
      transform_strips_after_frame(scene, seqbase, gap_info.gap_start_frame, -gap_info.gap_length);
      seq_time_gap_info_get(scene, seqbase, initial_frame, &gap_info);
    }
  }
  else {
    transform_strips_after_frame(scene, seqbase, gap_info.gap_start_frame, -gap_info.gap_length);
  }
  return true;
}

void edit_strip_name_set(Scene *scene, Strip *strip, const char *new_name)
{
  BLI_strncpy_utf8(strip->name + 2, new_name, MAX_NAME - 2);
  BLI_str_utf8_invalid_strip(strip->name + 2, strlen(strip->name + 2));
  strip_lookup_invalidate(scene->ed);
}

}  // namespace blender::seq
