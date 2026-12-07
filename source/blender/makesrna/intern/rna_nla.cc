/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_action_types.h"
#include "DNA_anim_types.h"

#include "ANIM_action.hh"
#include "ANIM_nla.hh"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_action_tools.hh"
#include "rna_internal.hh"

#include "WM_api.hh"
#include "WM_types.hh"

namespace blender {

/* Enum defines exported for `rna_animation.cc`. */

static const EnumPropertyItem rna_enum_nla_mode_blend_items_data[] = {
    {NLASTRIP_MODE_REPLACE,
     "REPLACE",
     0,
     "Replace",
     "The strip values replace the accumulated results by amount specified by influence"},
    {NLASTRIP_MODE_COMBINE,
     "COMBINE",
     0,
     "Combine",
     "The strip values are combined with accumulated results by appropriately using addition, "
     "multiplication, or quaternion math, based on channel type"},
    RNA_ENUM_ITEM_SEPR,
    {NLASTRIP_MODE_ADD,
     "ADD",
     0,
     "Add",
     "Weighted result of strip is added to the accumulated results"},
    {NLASTRIP_MODE_SUBTRACT,
     "SUBTRACT",
     0,
     "Subtract",
     "Weighted result of strip is removed from the accumulated results"},
    {NLASTRIP_MODE_MULTIPLY,
     "MULTIPLY",
     0,
     "Multiply",
     "Weighted result of strip is multiplied with the accumulated results"},
};

const Span<EnumPropertyItem> rna_enum_nla_mode_blend_items = rna_enum_nla_mode_blend_items_data;

static const EnumPropertyItem rna_enum_nla_mode_extend_items_data[] = {
    {NLASTRIP_EXTEND_NOTHING, "NOTHING", 0, "Nothing", "Strip has no influence past its extents"},
    {NLASTRIP_EXTEND_HOLD,
     "HOLD",
     0,
     "Hold",
     "Hold the first frame if no previous strips in track, and always hold last frame"},
    {NLASTRIP_EXTEND_HOLD_FORWARD, "HOLD_FORWARD", 0, "Hold Forward", "Only hold last frame"},
};

const Span<EnumPropertyItem> rna_enum_nla_mode_extend_items = rna_enum_nla_mode_extend_items_data;

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <fmt/format.h>
#  include <math.h>
#  include <stdio.h>

#  include "BLI_listbase.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

/* needed for some of the validation stuff... */
#  include "BKE_anim_data.hh"
#  include "BKE_fcurve.hh"
#  include "BKE_nla.hh"

#  include "DNA_object_types.h"
#  include "DNA_speaker_types.h"

#  include "ED_anim_api.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "rna_action_tools.hh"

namespace blender {

static void rna_NlaStrip_name_set(PointerRNA *ptr, const char *value)
{
  NlaStrip *data = static_cast<NlaStrip *>(ptr->data);

  /* copy the name first */
  STRNCPY_UTF8(data->name, value);

  /* validate if there's enough info to do so */
  if (ptr->owner_id) {
    AnimData *adt = BKE_animdata_from_id(ptr->owner_id);
    BKE_nlastrip_validate_name(adt, data);
  }
}

static std::optional<std::string> rna_NlaStrip_path(const PointerRNA *ptr)
{
  NlaStrip *strip = static_cast<NlaStrip *>(ptr->data);
  AnimData *adt = BKE_animdata_from_id(ptr->owner_id);

  /* if we're attached to AnimData, try to resolve path back to AnimData */
  if (adt) {
    NlaTrack *nlt;
    NlaStrip *nls;

    for (nlt = adt->nla_tracks.first(); nlt; nlt = nlt->next) {
      for (nls = nlt->strips.first(); nls; nls = nls->next) {
        if (nls == strip) {
          /* XXX but if we animate like this, the control will never work... */
          char name_esc_nlt[sizeof(nlt->name) * 2];
          char name_esc_strip[sizeof(strip->name) * 2];

          BLI_str_escape(name_esc_nlt, nlt->name);
          BLI_str_escape(name_esc_strip, strip->name);
          return fmt::format(
              "animation_data.nla_tracks[\"{}\"].strips[\"{}\"]", name_esc_nlt, name_esc_strip);
        }
      }
    }
  }

  /* no path */
  return "";
}

static void rna_NlaStrip_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  ANIM_id_update(bmain, id);
}

static void rna_NlaStrip_dependency_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  DEG_relations_tag_update(bmain);

  rna_NlaStrip_update(bmain, scene, ptr);
}

static void rna_NlaStrip_transform_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  NlaStrip *strip = static_cast<NlaStrip *>(ptr->data);

  BKE_nlameta_flush_transforms(strip);

  /* set the flag */
  if ((strip->flag & NLASTRIP_FLAG_AUTO_BLENDS) && ptr->owner_id) {
    /* validate state to ensure that auto-blend gets applied immediately */
    IdAdtTemplate *iat = (IdAdtTemplate *)ptr->owner_id;

    if (iat->adt) {
      BKE_nla_validate_state(iat->adt);
    }
  }

  BKE_nlastrip_recalculate_blend(strip);

  rna_NlaStrip_update(bmain, scene, ptr);
}

static void rna_NlaStrip_start_frame_set(PointerRNA *ptr, float value)
{
  /* Simply set the frame start in a valid range : if there are any NLA strips before/after, clamp
   * the start value. If the new start value is past-the-end, clamp it. Otherwise, set it.
   *
   * NOTE: Unless neighboring strips are transitions, NLASTRIP_MIN_LEN_THRESH is not needed, as
   * strips can be 'glued' to one another. If they are however, ensure transitions have a bit of
   * time allotted in order to be performed.
   */
  NlaStrip *data = static_cast<NlaStrip *>(ptr->data);

  const float limit_prev = BKE_nlastrip_compute_frame_from_previous_strip(data);
  const float limit_next = BKE_nlastrip_compute_frame_to_next_strip(data);
  CLAMP(value, limit_prev, limit_next);

  data->start = value;

  /* The ONLY case where we actively modify the value set by the user, is in case the start value
   * value is past the old end frame (here delta = NLASTRIP_MIN_LEN_THRESH) :
   * - if there's no "room" for the end frame to be placed at (new_start + delta), move old_end to
   *     the limit, and new_start to (limit - delta)
   * - otherwise, do _not_ change the end frame. This property is not accessible from the UI, and
   *     can only be set via scripts. The script should be responsible of setting the end frame.
   */
  if (data->start > (data->end - NLASTRIP_MIN_LEN_THRESH)) {
    /* If past-the-allowed-end : */
    if ((data->start + NLASTRIP_MIN_LEN_THRESH) > limit_next) {
      data->end = limit_next;
      data->start = data->end - NLASTRIP_MIN_LEN_THRESH;
    }
  }

  /* Ensure transitions are kept 'glued' to the strip : */
  if (data->prev && data->prev->type == NLASTRIP_TYPE_TRANSITION) {
    data->prev->end = data->start;
  }
}

static void rna_NlaStrip_frame_start_ui_set(PointerRNA *ptr, float value)
{
  NlaStrip *data = static_cast<NlaStrip *>(ptr->data);

  /* Changing the NLA strip's start frame is exactly the same as translating it in the NLA editor.
   * When 'translating' the clip, the length of it should stay identical. Se we also need to set
   * this strip's end frame after modifying its start (to `start + (old_end - old_start)`).
   * Of course, we might have a few other strips on this NLA track, so we have to respect the
   * previous strip's end frame.
   *
   * Also, different types of NLA strips (*_CLIP, *_TRANSITION, *_META, *_SOUND) have their own
   * properties to respect. Needs testing on a real-world use case for the transition, meta, and
   * sound types.
   */

  /* The strip's total length before modifying it & also how long we'd like it to be afterwards. */
  const float striplen = data->end - data->start;

  /* We're only modifying one strip at a time. The start and end times of its neighbors should not
   * change. As such, here are the 'bookends' (frame limits) for the start position to respect :
   * - if a next strip exists, don't allow the strip to start after (next->end - striplen - delta),
   *   (delta being the min length of a Nla Strip : the NLASTRIP_MIN_THRESH macro)
   * - if a previous strip exists, don't allow this strip to start before it (data->prev) ends
   * - otherwise, limit to the program limit macros defined in DNA_scene_types.h : {MINA|MAX}FRAMEF
   */
  const float limit_prev = BKE_nlastrip_compute_frame_from_previous_strip(data);
  const float limit_next = BKE_nlastrip_compute_frame_to_next_strip(data) - striplen;
  /* For above : we want to be able to fit the entire strip before the next frame limit, so shift
   * the next limit by 'striplen' no matter the context. */

  CLAMP(value, limit_prev, limit_next);
  data->start = value;

  if (data->type != NLASTRIP_TYPE_TRANSITION) {
    data->end = data->start + striplen;
  }

  /* Update properties of the prev/next strips if they are transitions to ensure consistency : */
  if (data->prev && data->prev->type == NLASTRIP_TYPE_TRANSITION) {
    data->prev->end = data->start;
  }
  if (data->next && data->next->type == NLASTRIP_TYPE_TRANSITION) {
    data->next->start = data->end;
  }
}

static void rna_NlaStrip_end_frame_set(PointerRNA *ptr, float value)
{
  NlaStrip *data = static_cast<NlaStrip *>(ptr->data);

  const float limit_prev = BKE_nlastrip_compute_frame_from_previous_strip(data);
  const float limit_next = BKE_nlastrip_compute_frame_to_next_strip(data);
  CLAMP(value, limit_prev, limit_next);

  data->end = value;

  /* The ONLY case where we actively modify the value set by the user, is in case the start value
   * value is past the old end frame (here delta = NLASTRIP_MIN_LEN_THRESH):
   * - if there's no "room" for the end frame to be placed at (new_start + delta), move old_end to
   *   the limit, and new_start to (limit - delta)
   * - otherwise, do _not_ change the end frame. This property is not accessible from the UI, and
   *   can only be set via scripts. The script should be responsible for setting the end frame.
   */
  if (data->end < (data->start + NLASTRIP_MIN_LEN_THRESH)) {
    /* If before-the-allowed-start : */
    if ((data->end - NLASTRIP_MIN_LEN_THRESH) < limit_prev) {
      data->start = limit_prev;
      data->end = data->start + NLASTRIP_MIN_LEN_THRESH;
    }
  }

  /* Ensure transitions are kept "glued" to the strip: */
  if (data->next && data->next->type == NLASTRIP_TYPE_TRANSITION) {
    data->next->start = data->end;
  }
}

static void rna_NlaStrip_frame_end_ui_set(PointerRNA *ptr, float value)
{
  NlaStrip *data = static_cast<NlaStrip *>(ptr->data);

  /* Changing the strip's end frame will update its action 'range' (defined by actstart->actend) to
   * accommodate the extra length of the strip. No other parameters of the strip will change. But
   * this means we have to get the current strip's end frame right now :
   */
  const float old_strip_end = data->end;

  /* clamp value to lie within valid limits
   * - must not have zero or negative length strip, so cannot start before the first frame
   *   + some minimum-strip-length threshold
   * - cannot end later than the start of the next strip (if present)
   *   -> relies on the BKE_nlastrip_compute_frame_to_next_strip() function
   */
  const float limit_prev = data->start + NLASTRIP_MIN_LEN_THRESH;
  const float limit_next = BKE_nlastrip_compute_frame_to_next_strip(data);

  CLAMP(value, limit_prev, limit_next);
  data->end = value;

  /* Only adjust transitions at this stage : */
  if (data->next && data->next->type == NLASTRIP_TYPE_TRANSITION) {
    data->next->start = value;
  }

  /* calculate the lengths the strip and its action : *
   * (Meta and transitions shouldn't be updated, but clip and sound should) */
  if (data->type == NLASTRIP_TYPE_CLIP || data->type == NLASTRIP_TYPE_SOUND) {
    const float actlen = BKE_nla_clip_length_get_nonzero(data);

    /* Modify the strip's action end frame, or repeat based on :
     * - if data->repeat == 1.0f, modify the action end frame :
     *   - if the number of frames to subtract is the number of frames, set the action end frame
     *     to the action start + 1 and modify the end of the strip to add that frame
     *   - if the number of frames
     * - otherwise, modify the repeat property to accommodate for the new length
     */
    float action_length_delta = (old_strip_end - data->end) / data->scale;
    /* If no repeats are used, then modify the action end frame : */
    if (IS_EQF(data->repeat, 1.0f)) {
      /* If they're equal, strip has been reduced by the same amount as the whole strip length,
       * so clamp the action clip length to 1 frame, and add a frame to end so that
       * `len(strip) != 0`. */
      if (IS_EQF(action_length_delta, actlen)) {
        data->actend = data->actstart + 1.0f;
        data->end += 1.0f;
      }
      else if (action_length_delta < actlen) {
        /* Now, adjust the new strip's actend to the value it's supposed to have : */
        data->actend = data->actend - action_length_delta;
      }
      /* The case where the delta is bigger than the action length should not be possible, since
       * data->end is guaranteed to be clamped to data->start + threshold above.
       */
    }
    else {
      data->repeat -= (action_length_delta / actlen);
    }
  }
}

static void rna_NlaStrip_scale_set(PointerRNA *ptr, float value)
{
  NlaStrip *data = static_cast<NlaStrip *>(ptr->data);

  /* set scale value */
  /* NOTE: these need to be synced with the values in the
   * property definition in rna_def_nlastrip() */
  CLAMP(value, 0.0001f, 1000.0f);
  data->scale = value;

  /* adjust the strip extents in response to this */
  BKE_nlastrip_recalculate_bounds(data);
}

static void rna_NlaStrip_repeat_set(PointerRNA *ptr, float value)
{
  NlaStrip *data = static_cast<NlaStrip *>(ptr->data);

  /* set repeat value */
  /* NOTE: these need to be synced with the values in the
   * property definition in rna_def_nlastrip() */
  CLAMP(value, 0.01f, 1000.0f);
  data->repeat = value;

  /* adjust the strip extents in response to this */
  BKE_nlastrip_recalculate_bounds(data);
}

static void rna_NlaStrip_blend_in_set(PointerRNA *ptr, float value)
{
  NlaStrip *data = static_cast<NlaStrip *>(ptr->data);
  float len;

  /* blend-in is limited to the length of the strip, and also cannot overlap with blendout */
  len = (data->end - data->start) - data->blendout;
  CLAMP(value, 0, len);

  data->blendin = value;
}

static void rna_NlaStrip_blend_out_set(PointerRNA *ptr, float value)
{
  NlaStrip *data = static_cast<NlaStrip *>(ptr->data);
  float len;

  /* blend-out is limited to the length of the strip */
  len = (data->end - data->start);
  CLAMP(value, 0, len);

  /* it also cannot overlap with blendin */
  if ((len - value) < data->blendin) {
    value = len - data->blendin;
  }

  data->blendout = value;
}

static void rna_NlaStrip_use_auto_blend_set(PointerRNA *ptr, bool value)
{
  NlaStrip *data = static_cast<NlaStrip *>(ptr->data);

  if (value) {
    /* set the flag */
    data->flag |= NLASTRIP_FLAG_AUTO_BLENDS;

    /* validate state to ensure that auto-blend gets applied immediately */
    if (ptr->owner_id) {
      IdAdtTemplate *iat = (IdAdtTemplate *)ptr->owner_id;

      if (iat->adt) {
        BKE_nla_validate_state(iat->adt);
      }
    }
  }
  else {
    /* clear the flag */
    data->flag &= ~NLASTRIP_FLAG_AUTO_BLENDS;

    /* clear the values too, so that it's clear that there has been an effect */
    /* TODO: it's somewhat debatable whether it's better to leave these in instead... */
    data->blendin = 0.0f;
    data->blendout = 0.0f;
  }
}

static void rna_NlaStrip_action_set(PointerRNA *ptr, PointerRNA value, ReportList *reports)
{
  using namespace animrig;
  BLI_assert(ptr->owner_id);
  BLI_assert(*ptr);

  ID &animated_id = *ptr->owner_id;
  NlaStrip &strip = *static_cast<NlaStrip *>(ptr->data);
  Action *action = static_cast<Action *>(value.data);

  if (!action) {
    nla::unassign_action(strip, animated_id);
    return;
  }

  if (!nla::assign_action(strip, *action, animated_id)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Could not assign action %s to NLA strip %s",
                action->id.name + 2,
                strip.name);
  }
}

static int rna_NlaStrip_action_editable(const PointerRNA *ptr, const char ** /*r_info*/)
{
  NlaStrip *strip = static_cast<NlaStrip *>(ptr->data);

  /* Strip actions shouldn't be editable if NLA tweak-mode is on. */
  if (ptr->owner_id) {
    AnimData *adt = BKE_animdata_from_id(ptr->owner_id);

    if (adt) {
      /* active action is only editable when it is not a tweaking strip */
      if ((adt->flag & ADT_NLA_EDIT_ON) || (adt->actstrip) || (adt->tmpact)) {
        return 0;
      }
    }
  }

  /* check for clues that strip probably shouldn't be used... */
  if (strip->flag & NLASTRIP_FLAG_TWEAKUSER) {
    return 0;
  }

  /* should be ok, though we may still miss some cases */
  return PROP_EDITABLE;
}

static void rna_NlaStrip_action_slot_handle_set(PointerRNA *ptr,
                                                const animrig::slot_handle_t new_slot_handle)
{
  NlaStrip *strip = static_cast<NlaStrip *>(ptr->data);
  rna_generic_action_slot_handle_set(new_slot_handle,
                                     *ptr->owner_id,
                                     strip->act,
                                     strip->action_slot_handle,
                                     strip->last_slot_identifier);
}

/**
 * Emit a 'diff' for the .action_slot_handle property whenever the .action property differs.
 *
 * \see rna_generic_action_slot_handle_override_diff()
 */
static void rna_NlaStrip_action_slot_handle_override_diff(
    Main *bmain, RNAPropertyOverrideDiffContext &rnadiff_ctx)
{
  const NlaStrip *strip_a = static_cast<NlaStrip *>(rnadiff_ctx.prop_a->ptr->data);
  const NlaStrip *strip_b = static_cast<NlaStrip *>(rnadiff_ctx.prop_b->ptr->data);

  rna_generic_action_slot_handle_override_diff(bmain, rnadiff_ctx, strip_a->act, strip_b->act);
}

static PointerRNA rna_NlaStrip_action_slot_get(PointerRNA *ptr)
{
  NlaStrip *strip = static_cast<NlaStrip *>(ptr->data);
  return rna_generic_action_slot_get(strip->act, strip->action_slot_handle);
}

static void rna_NlaStrip_action_slot_set(PointerRNA *ptr, PointerRNA value, ReportList *reports)
{
  NlaStrip *strip = static_cast<NlaStrip *>(ptr->data);
  rna_generic_action_slot_set(value,
                              *ptr->owner_id,
                              strip->act,
                              strip->action_slot_handle,
                              strip->last_slot_identifier,
                              reports);
}

static void rna_iterator_nlastrip_action_suitable_slots_begin(CollectionPropertyIterator *iter,
                                                              PointerRNA *ptr)
{
  NlaStrip *strip = static_cast<NlaStrip *>(ptr->data);
  rna_iterator_generic_action_suitable_slots_begin(iter, ptr, strip->act);
}

static void rna_NlaStrip_action_start_frame_set(PointerRNA *ptr, float value)
{
  NlaStrip *data = static_cast<NlaStrip *>(ptr->data);

  /* prevent start frame from occurring after end of action */
  CLAMP(value, MINAFRAME, data->actend);
  data->actstart = value;

  /* adjust the strip extents in response to this */
  /* TODO: should the strip be moved backwards instead as a special case? */
  BKE_nlastrip_recalculate_bounds(data);
}

static void rna_NlaStrip_action_end_frame_set(PointerRNA *ptr, float value)
{
  NlaStrip *data = static_cast<NlaStrip *>(ptr->data);

  /* prevent end frame from starting before start of action */
  CLAMP(value, data->actstart, MAXFRAME);
  data->actend = value;

  /* adjust the strip extents in response to this */
  BKE_nlastrip_recalculate_bounds(data);
}

static void rna_NlaStrip_animated_influence_set(PointerRNA *ptr, bool value)
{
  NlaStrip *data = static_cast<NlaStrip *>(ptr->data);

  if (value) {
    /* set the flag, then make sure a curve for this exists */
    data->flag |= NLASTRIP_FLAG_USR_INFLUENCE;
    BKE_nlastrip_validate_fcurves(data);
  }
  else {
    data->flag &= ~NLASTRIP_FLAG_USR_INFLUENCE;
  }
}

static void rna_NlaStrip_animated_time_set(PointerRNA *ptr, bool value)
{
  NlaStrip *data = static_cast<NlaStrip *>(ptr->data);

  if (value) {
    /* set the flag, then make sure a curve for this exists */
    data->flag |= NLASTRIP_FLAG_USR_TIME;
    BKE_nlastrip_validate_fcurves(data);
  }
  else {
    data->flag &= ~NLASTRIP_FLAG_USR_TIME;
  }
}

static FCurve *rna_NlaStrip_fcurve_find(NlaStrip *strip,
                                        ReportList *reports,
                                        const char *data_path,
                                        int index)
{
  if (data_path[0] == '\0') {
    BKE_report(reports, RPT_ERROR, "F-Curve data path empty, invalid argument");
    return nullptr;
  }

  /* Returns nullptr if not found. */
  return BKE_fcurve_find(&strip->fcurves, data_path, index);
}

static NlaStrip *generic_NlaStrip_new_post(ID *id,
                                           NlaTrack *track,
                                           NlaStrip *strip,
                                           Main *bmain,
                                           bContext *C,
                                           ReportList *reports,
                                           const char *name,
                                           const int start)
{
  if (strip == nullptr) {
    BKE_report(reports, RPT_ERROR, "Unable to create new strip");
    return nullptr;
  }

  strip->end += (start - strip->start);
  strip->start = start;

  if (!BKE_nlastrips_add_strip(&track->strips, strip)) {
    BKE_report(
        reports,
        RPT_ERROR,
        "Unable to add strip (the track does not have any space to accommodate this new strip)");
    BKE_nlastrip_free(strip, true);
    return nullptr;
  }

  /* create dummy AnimData block so that BKE_nlastrip_validate_name()
   * can be used to ensure a valid name, as we don't have one here...
   * - only the nla_tracks list is needed there, which we aim to reverse engineer here...
   */
  {
    AnimData adt = {nullptr};
    NlaTrack *nlt, *nlt_p;

    /* 'first' NLA track is found by going back up chain of given
     * track's parents until we fall off. */
    nlt_p = track;
    nlt = track;
    while ((nlt = nlt->prev) != nullptr) {
      nlt_p = nlt;
    }
    adt.nla_tracks.first_ = nlt_p;

    /* do the same thing to find the last track */
    nlt_p = track;
    nlt = track;
    while ((nlt = nlt->next) != nullptr) {
      nlt_p = nlt;
    }
    adt.nla_tracks.last_ = nlt_p;

    STRNCPY(strip->name, name);
    BKE_nlastrip_validate_name(&adt, strip);
  }

  WM_event_add_notifier(C, NC_ANIMATION | ND_NLA | NA_ADDED, nullptr);

  DEG_relations_tag_update(bmain);
  DEG_id_tag_update_ex(bmain, id, ID_RECALC_ANIMATION | ID_RECALC_SYNC_TO_EVAL);

  return strip;
}

static NlaStrip *rna_NlaStrip_new_clip(ID *id,
                                       NlaTrack *track,
                                       Main *bmain,
                                       bContext *C,
                                       ReportList *reports,
                                       const char *name,
                                       const int start,
                                       bAction *action)
{
  BLI_assert(id);
  NlaStrip *strip = BKE_nlastrip_new(action, *id);
  return generic_NlaStrip_new_post(id, track, strip, bmain, C, reports, name, start);
}

static NlaStrip *rna_NlaStrip_new_sound(ID *id,
                                        NlaTrack *track,
                                        Main *bmain,
                                        bContext *C,
                                        ReportList *reports,
                                        const char *name,
                                        const int start)
{
  BLI_assert(id);

  Object *const ob = blender::id_cast<Object *>(id);
  if (ob->type != OB_SPEAKER) {
    BKE_report(reports, RPT_ERROR, "Only Speaker objects support Sound NLA strips");
    return nullptr;
  }

  NlaStrip *strip = BKE_nla_add_soundstrip(
      bmain, CTX_data_scene(C), blender::id_cast<Speaker *>(ob->data));

  return generic_NlaStrip_new_post(id, track, strip, bmain, C, reports, name, start);
}

static void rna_NlaStrip_remove(
    ID *id, NlaTrack *track, Main *bmain, bContext *C, ReportList *reports, PointerRNA *strip_ptr)
{
  NlaStrip *strip = static_cast<NlaStrip *>(strip_ptr->data);
  if (BLI_findindex(&track->strips, strip) == -1) {
    BKE_reportf(
        reports, RPT_ERROR, "NLA strip '%s' not found in track '%s'", strip->name, track->name);
    return;
  }

  BKE_nlastrip_remove_and_free(&track->strips, strip, true);
  strip_ptr->invalidate();

  WM_event_add_notifier(C, NC_ANIMATION | ND_NLA | NA_REMOVED, nullptr);

  DEG_relations_tag_update(bmain);
  DEG_id_tag_update_ex(bmain, id, ID_RECALC_ANIMATION | ID_RECALC_SYNC_TO_EVAL);
}

static std::optional<std::string> rna_NlaTrack_path(const PointerRNA *ptr)
{
  const NlaTrack *nlt = static_cast<const NlaTrack *>(ptr->data);
  const AnimData *adt = BKE_animdata_from_id(ptr->owner_id);

  if (!adt) {
    return "";
  }

  char name_esc[sizeof(nlt->name) * 2];
  BLI_str_escape(name_esc, nlt->name);
  return fmt::format("animation_data.nla_tracks[\"{}\"]", name_esc);
}

/* Set the 'solo' setting for the given NLA-track, making sure that it is the only one
 * that has this status in its AnimData block.
 */
static void rna_NlaTrack_solo_set(PointerRNA *ptr, bool value)
{
  NlaTrack *data = static_cast<NlaTrack *>(ptr->data);
  AnimData *adt = BKE_animdata_from_id(ptr->owner_id);
  NlaTrack *nt;

  if (data == nullptr) {
    return;
  }

  /* firstly, make sure 'solo' flag for all tracks is disabled */
  for (nt = data; nt; nt = nt->next) {
    nt->flag &= ~NLATRACK_SOLO;
  }
  for (nt = data; nt; nt = nt->prev) {
    nt->flag &= ~NLATRACK_SOLO;
  }

  /* now, enable 'solo' for the given track if appropriate */
  if (value) {
    /* set solo status */
    data->flag |= NLATRACK_SOLO;

    /* set solo-status on AnimData */
    adt->flag |= ADT_NLA_SOLO_TRACK;
  }
  else {
    /* solo status was already cleared on track */

    /* clear solo-status on AnimData */
    adt->flag &= ~ADT_NLA_SOLO_TRACK;
  }
}

}  // namespace blender

#else

namespace blender {

static void rna_def_strip_fcurves(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("NlaStripFCurves");
  rna::StructBuilder srna = rna::add_struct(brna, "NlaStripFCurves");
  srna.sdna("NlaStrip")
      .label("NLA-Strip F-Curves")
      .description("Collection of NLA strip F-Curves");

  /* `Strip.fcurves.find(...)`. */
  rna::FunctionBuilder func = srna.add_function("find", "rna_NlaStrip_fcurve_find");
  func.description(
          "Find an F-Curve. Note that this function performs a linear scan "
          "of all F-Curves in the NLA strip.")
      .use_reports();
  func.add_string("data_path").label("Data Path").description("F-Curve data path").required();
  func.add_int("index").label("Index").description("Array index").range(0, INT_MAX);

  func.add_pointer("fcurve")
      .struct_type("FCurve")
      .label("")
      .description("The found F-Curve, or None if it doesn't exist")
      .function_return();
}

static void rna_def_nlastrip(BlenderRNA *brna)
{
  PropertyRNA *prop;

  /* Enum definitions. */
  static const EnumPropertyItem prop_type_items[] = {
      {NLASTRIP_TYPE_CLIP, "CLIP", 0, "Action Clip", "NLA Strip references some Action"},
      {NLASTRIP_TYPE_TRANSITION,
       "TRANSITION",
       0,
       "Transition",
       "NLA Strip 'transitions' between adjacent strips"},
      {NLASTRIP_TYPE_META, "META", 0, "Meta", "NLA Strip acts as a container for adjacent strips"},
      {NLASTRIP_TYPE_SOUND,
       "SOUND",
       0,
       "Sound Clip",
       "NLA Strip representing a sound event for speakers"},
  };

  /* struct definition */
  rna::StructBuilder srna = rna::add_struct(brna, "NlaStrip");
  srna.label("NLA Strip")
      .description("A container referencing an existing Action")
      .path_func("rna_NlaStrip_path")
      .icon(ICON_NLA); /* XXX */

  RNA_define_lib_overridable(true);

  /* name property */
  srna.add_string("name")
      .label("Name")
      .funcs(nullptr, nullptr, "rna_NlaStrip_name_set")
      .name_property()
      .update(NC_ANIMATION | ND_NLA); /* this will do? */

  /* Enums */
  srna.add_enum("type")
      .sdna("type")
      .editable(false) /* XXX for now, not editable, since this is dangerous */
      .items(prop_type_items)
      .translation_context(BLT_I18NCONTEXT_ID_ACTION)
      .label("Type")
      .description("Type of NLA Strip")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_update");

  srna.add_enum("extrapolation")
      .sdna("extendmode")
      .items(rna_enum_nla_mode_extend_items)
      .label("Extrapolation")
      .description("Action to take for gaps past the strip extents")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_update");

  srna.add_enum("blend_type")
      .sdna("blendmode")
      .items(rna_enum_nla_mode_blend_items)
      .label("Blending")
      .description("Method used for combining strip's result with accumulated result")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_update");

  /* Strip extents */
  srna.add_float("frame_start", PROP_TIME)
      .sdna("start")
      .funcs(nullptr, "rna_NlaStrip_start_frame_set")
      .label("Start Frame")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_transform_update")
      /* The `frame_start` and `frame_end` properties should NOT be considered for library
       * overrides, as their setters always enforce a valid state. While library overrides are
       * applied, the intermediate state may be invalid, even when the end state is valid. */
      .override_no_comparison();

  srna.add_float("frame_end", PROP_TIME)
      .sdna("end")
      .funcs(nullptr, "rna_NlaStrip_end_frame_set")
      .label("End Frame")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_transform_update")
      /* The `frame_start` and `frame_end` properties should NOT be considered for library
       * overrides, as their setters always enforce a valid state. While library overrides are
       * applied, the intermediate state may be invalid, even when the end state is valid. */
      .override_no_comparison();

  /* Strip extents without enforcing a valid state. */
  srna.add_float("frame_start_raw", PROP_TIME)
      .sdna("start")
      .label("Start Frame (raw value)")
      .description(
          "Same as frame_start, except that any value can be set, including ones "
          "that create an invalid state")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_transform_update");

  srna.add_float("frame_end_raw", PROP_TIME)
      .sdna("end")
      .label("End Frame (raw value)")
      .description(
          "Same as frame_end, except that any value can be set, including ones "
          "that create an invalid state")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_transform_update");

  /* Strip extents, when called from UI elements : */
  srna.add_float("frame_start_ui", PROP_TIME)
      .sdna("start")
      .funcs(nullptr, "rna_NlaStrip_frame_start_ui_set")
      .label("Start Frame (manipulated from UI)")
      .description(
          "Start frame of the NLA strip. Note: changing this value also updates the value of "
          "the strip's end frame. If only the start frame should be changed, see the "
          "\"frame_start\" "
          "property instead.")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_transform_update")
      /* The `..._ui` properties should NOT be considered for library overrides. But they should
       * *act* as if they are a overridable property since from a user perspective they are. */
      .override_ignore();

  srna.add_float("frame_end_ui", PROP_TIME)
      .sdna("end")
      .funcs(nullptr, "rna_NlaStrip_frame_end_ui_set")
      .label("End Frame (manipulated from UI)")
      .description(
          "End frame of the NLA strip. Note: changing this value also updates the value of "
          "the strip's repeats or its action's end frame. If only the end frame should be "
          "changed, see the \"frame_end\" property instead.")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_transform_update")
      /* The `..._ui` properties should NOT be considered for library overrides. But they should
       * *act* as if they are a overridable property since from a user perspective they are. */
      .override_ignore();

  /* Blending */
  srna.add_float("blend_in")
      .sdna("blendin")
      .funcs(nullptr, "rna_NlaStrip_blend_in_set")
      .label("Blend In")
      .description("Number of frames at start of strip to fade in influence")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_update");

  srna.add_float("blend_out")
      .sdna("blendout")
      .funcs(nullptr, "rna_NlaStrip_blend_out_set")
      .label("Blend Out")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_update");

  srna.add_bool("use_auto_blend")
      .sdna("flag", NLASTRIP_FLAG_AUTO_BLENDS)
      .funcs(nullptr, "rna_NlaStrip_use_auto_blend_set")
      .label("Auto Blend In/Out")
      .description(
          "Number of frames for Blending In/Out is automatically determined from "
          "overlapping strips")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_update");

  /* Action */
  srna.add_pointer("action")
      .sdna("act")
      .funcs(nullptr, "rna_NlaStrip_action_set", nullptr, "rna_Action_id_poll")
      .editable()
      .editable_func("rna_NlaStrip_action_editable")
      .label("Action")
      .description("Action referenced by this strip")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_dependency_update");

  /* This property is not necessary for the Python API (that is better off using
   * slot references/pointers directly), but it is needed for library overrides
   * to work. */
  srna.add_int("action_slot_handle")
      .sdna("action_slot_handle")
      .funcs(nullptr, "rna_NlaStrip_action_slot_handle_set")
      .label("Action Slot Handle")
      .description(
          "A number that identifies which sub-set of the Action is considered "
          "to be for this NLA strip")
      .overridable_library()
      .override_funcs("rna_NlaStrip_action_slot_handle_override_diff", nullptr, nullptr)
      .update(NC_ANIMATION | ND_NLA_ACTCHANGE, "rna_NlaStrip_dependency_update");

  srna.add_string("last_slot_identifier")
      .sdna("last_slot_identifier")
      .label("Last Action Slot Identifier")
      .description(
          "The identifier of the most recently assigned action slot. The slot identifies which "
          "sub-set of the Action is considered to be for this strip, and its identifier is used "
          "to "
          "find the right slot when assigning an Action.");

  srna.add_pointer("action_slot")
      .struct_type("ActionSlot")
      .editable()
      .animatable(false)
      .label("Action Slot")
      .description(
          "The slot identifies which sub-set of the Action is considered to be for this "
          "strip, and its name is used to find the right slot when assigning another Action")
      .funcs("rna_NlaStrip_action_slot_get", "rna_NlaStrip_action_slot_set")
      .update(NC_ANIMATION | ND_NLA_ACTCHANGE, "rna_NlaStrip_dependency_update")
      /* `strip.action_slot` is exposed to RNA as a pointer for things like the action slot
       * selector in the GUI. The ground truth of the assigned slot, however, is
       * `action_slot_handle` declared above. That property is used for library override
       * operations, and this pointer property should just be ignored.
       *
       * This needs PROPOVERRIDE_IGNORE; PROPOVERRIDE_NO_COMPARISON is not suitable here. This
       * property should act as if it is an overridable property (as from the user's perspective,
       * it is), but an override operation should not be created for it. It will be created for
       * `action_slot_handle`, and that's enough. */
      .override_ignore();

  srna.add_collection("action_suitable_slots")
      .struct_type("ActionSlot")
      .funcs("rna_iterator_nlastrip_action_suitable_slots_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_dereference_get")
      .label("Action Slots")
      .description("The list of action slots suitable for this NLA strip");

  /* Action extents */
  srna.add_float("action_frame_start", PROP_TIME)
      .sdna("actstart")
      .funcs(nullptr, "rna_NlaStrip_action_start_frame_set")
      .label("Action Start Frame")
      .description("First frame from action to use")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_transform_update");

  srna.add_float("action_frame_end", PROP_TIME)
      .sdna("actend")
      .funcs(nullptr, "rna_NlaStrip_action_end_frame_set")
      .label("Action End Frame")
      .description("Last frame from action to use")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_transform_update");

  /* Action Reuse */
  srna.add_float("repeat")
      .sdna("repeat")
      .funcs(nullptr, "rna_NlaStrip_repeat_set")
      /* these limits have currently be chosen arbitrarily, but could be extended
       * (minimum should still be > 0 though) if needed... */
      .default_value(1.0f)
      .range(0.1f, 1000.0f)
      .label("Repeat")
      .description("Number of times to repeat the action range")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_transform_update");

  srna.add_float("scale")
      .sdna("scale")
      .funcs(nullptr, "rna_NlaStrip_scale_set")
      /* these limits can be extended, but beyond this, we can get some crazy+annoying bugs
       * due to numeric errors */
      .default_value(1.0f)
      .range(0.0001f, 1000.0f)
      .label("Scale")
      .description("Scaling factor for action")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_transform_update");

  /* Strip's F-Curves */
  prop = srna.add_collection("fcurves")
             .sdna("fcurves")
             .struct_type("FCurve")
             .label("F-Curves")
             .description("F-Curves for controlling the strip's influence and timing");
  rna_def_strip_fcurves(brna, prop);

  /* Strip's F-Modifiers */
  srna.add_collection("modifiers")
      .struct_type("FModifier")
      .label("Modifiers")
      .description("Modifiers affecting all the F-Curves in the referenced Action");

  /* Strip's Sub-Strips (for Meta-Strips) */
  srna.add_collection("strips")
      .struct_type("NlaStrip")
      .label("NLA Strips")
      .description("NLA Strips that this strip acts as a container for (if it is of type Meta)");

  /* Settings - Values necessary for evaluation */
  prop = srna.add_float("influence", PROP_FACTOR)
             .range(0.0f, 1.0f)
             .label("Influence")
             .description("Amount the strip contributes to the current result");
  /* XXX: Update temporarily disabled so that the property can be edited at all!
   * Even auto-key only applies after the curves have been re-evaluated,
   * causing the unkeyed values to be lost. */
  rna::PropertyBuilder(prop).update(NC_ANIMATION | ND_NLA | NA_EDITED
                                    /*"rna_NlaStrip_update"*/);

  prop = srna.add_float("strip_time", PROP_TIME)
             .label("Strip Time")
             .description("Frame of referenced Action to evaluate");
  /* XXX: Update temporarily disabled so that the property can be edited at all!
   * Even auto-key only applies after the curves have been re-evaluated,
   * causing the unkeyed values to be lost. */
  rna::PropertyBuilder(prop).update(NC_ANIMATION | ND_NLA | NA_EDITED
                                    /*"rna_NlaStrip_update"*/);

  /* TODO: should the animated_influence/time settings be animatable themselves? */
  srna.add_bool("use_animated_influence")
      .sdna("flag", NLASTRIP_FLAG_USR_INFLUENCE)
      .funcs(nullptr, "rna_NlaStrip_animated_influence_set")
      .label("Animated Influence")
      .description(
          "Influence setting is controlled by an F-Curve rather than automatically determined")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_update");

  srna.add_bool("use_animated_time")
      .sdna("flag", NLASTRIP_FLAG_USR_TIME)
      .funcs(nullptr, "rna_NlaStrip_animated_time_set")
      .label("Animated Strip Time")
      .description("Strip time is controlled by an F-Curve rather than automatically determined")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_update");

  srna.add_bool("use_animated_time_cyclic")
      .sdna("flag", NLASTRIP_FLAG_USR_TIME_CYCLIC)
      .label("Cyclic Strip Time")
      .description("Cycle the animated time within the action start and end")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_transform_update");

  /* settings */
  srna.add_bool("active")
      /* can be made editable by hooking it up to the necessary NLA API methods */
      .editable(false)
      .sdna("flag", NLASTRIP_FLAG_ACTIVE)
      .label("Active")
      .description("NLA Strip is active")
      .update(NC_ANIMATION | ND_NLA); /* this will do? */

  srna.add_bool("select")
      .sdna("flag", NLASTRIP_FLAG_SELECT)
      .label("Select")
      .description("NLA Strip is selected")
      .update(NC_ANIMATION | ND_NLA); /* this will do? */

  srna.add_bool("mute")
      .sdna("flag", NLASTRIP_FLAG_MUTED)
      .icon(ICON_CHECKBOX_HLT, -1)
      .label("Mute")
      .description("Disable NLA Strip evaluation")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_update");

  srna.add_bool("use_reverse")
      .sdna("flag", NLASTRIP_FLAG_REVERSE)
      .label("Reversed")
      .description(
          "NLA Strip is played back in reverse order (only when timing is "
          "automatically determined)")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_update");

  srna.add_bool("use_sync_length")
      .sdna("flag", NLASTRIP_FLAG_SYNC_LENGTH)
      .label("Sync Action Length")
      .description(
          "Update range of frames referenced from action "
          "after tweaking strip and its keyframes")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_update");

  RNA_define_lib_overridable(false);
}

static void rna_api_nlatrack_strips(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("NlaStrips");
  rna::StructBuilder srna = rna::add_struct(brna, "NlaStrips");
  srna.sdna("NlaTrack").label("NLA Strips").description("Collection of NLA Strips");

  rna::FunctionBuilder func = srna.add_function("new", "rna_NlaStrip_new_clip");
  func.use_self_id().use_main().use_context().use_reports().description(
      "Add a new Action-Clip strip to the track");
  func.add_string("name")
      .label("")
      .description("Name for the NLA Strip")
      .default_value("NlaStrip")
      .required();
  func.add_int("start")
      .label("Start Frame")
      .description("Start frame for this strip")
      .range(INT_MIN, INT_MAX)
      .required();
  func.add_pointer("action")
      .struct_type("Action")
      .label("")
      .description("Action to assign to this strip")
      .never_null()
      .required();
  // Return type.
  func.add_pointer("strip")
      .struct_type("NlaStrip")
      .label("")
      .description("New NLA Strip")
      .never_null()
      .function_return();

  func = srna.add_function("new_sound", "rna_NlaStrip_new_sound");
  func.use_self_id().use_main().use_context().use_reports().description(
      "Add a new Sound strip to the track");
  func.add_string("name")
      .label("")
      .description("Name for the NLA Strip")
      .default_value("NlaStrip")
      .required();
  func.add_int("start")
      .label("Start Frame")
      .description("Start frame for this strip")
      .range(INT_MIN, INT_MAX)
      .required();
  // Return type.
  func.add_pointer("strip")
      .struct_type("NlaStrip")
      .label("")
      .description("New NLA Strip")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_NlaStrip_remove");
  func.use_self_id().use_main().use_context().use_reports().description("Remove a NLA Strip");
  func.add_pointer("strip")
      .struct_type("NlaStrip")
      .label("")
      .description("NLA Strip to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_nlatrack(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "NlaTrack");
  srna.label("NLA Track")
      .description("An animation layer containing Actions referenced as NLA strips")
      .path_func("rna_NlaTrack_path")
      .icon(ICON_NLA);

  /* strips collection */
  prop = srna.add_collection("strips")
             .struct_type("NlaStrip")
             /* We do not support inserting or removing strips in overrides of tracks for now. */
             .overridable_library()
             .label("NLA Strips")
             .description("NLA Strips on this NLA-track");

  rna_api_nlatrack_strips(brna, prop);

  srna.add_bool("is_override_data")
      .label("Override Track")
      .description(
          "In a local override data, whether this NLA track comes from the linked "
          "reference data, or is local to the override")
      .editable(false)
      .sdna_negative("flag", NLATRACK_OVERRIDELIBRARY_LOCAL);

  RNA_define_lib_overridable(true);

  /* name property */
  srna.add_string("name").label("Name").name_property().update(NC_ANIMATION |
                                                               ND_NLA); /* this will do? */

  /* settings */
  srna.add_bool("active")
      /* can be made editable by hooking it up to the necessary NLA API methods */
      .editable(false)
      .sdna("flag", NLATRACK_ACTIVE)
      .label("Active")
      .description("NLA Track is active")
      .update(NC_ANIMATION | ND_NLA); /* this will do? */

  srna.add_bool("is_solo")
      /* can be made editable by hooking it up to the necessary NLA API methods */
      .sdna("flag", NLATRACK_SOLO)
      .label("Solo")
      .description(
          "NLA Track is evaluated itself (i.e. active Action and all other NLA Tracks in the "
          "same AnimData block are disabled)")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_update")
      .funcs(nullptr, "rna_NlaTrack_solo_set");

  srna.add_bool("select")
      .sdna("flag", NLATRACK_SELECTED)
      .label("Select")
      .description("NLA Track is selected")
      .update(NC_ANIMATION | ND_NLA); /* this will do? */

  srna.add_bool("mute")
      .sdna("flag", NLATRACK_MUTED)
      .label("Muted")
      .description("Disable NLA Track evaluation")
      .update(NC_ANIMATION | ND_NLA | NA_EDITED, "rna_NlaStrip_update");

  srna.add_bool("lock")
      .sdna("flag", NLATRACK_PROTECTED)
      .label("Locked")
      .description("NLA Track is locked")
      .update(NC_ANIMATION | ND_NLA); /* this will do? */

  RNA_define_lib_overridable(false);
}

/* --------- */

void RNA_def_nla(BlenderRNA *brna)
{
  rna_def_nlatrack(brna);
  rna_def_nlastrip(brna);
}

}  // namespace blender

#endif
