/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup spaction
 */

#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "BLI_listbase.hh"
#include "BLI_map.hh"
#include "BLI_math_base_c.hh"
#include "BLI_string.hh"
#include "BLI_utildefines.hh"

#include "BLT_translation.hh"

#include "DEG_depsgraph.hh"

#include "DNA_anim_types.h"
#include "DNA_gpencil_legacy_types.h"
#include "DNA_mask_types.h"
#include "DNA_scene_types.h"

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "RNA_prototypes.hh"

#include "BKE_animsys.hh"
#include "BKE_annotations.h"
#include "BKE_context.hh"
#include "BKE_fcurve.hh"
#include "BKE_global.hh"
#include "BKE_grease_pencil.hh"
#include "BKE_nla.hh"
#include "BKE_report.hh"
#include "BKE_scene.hh"

#include "UI_interface_icons.hh"
#include "UI_view2d.hh"

#include "ANIM_action.hh"
#include "ANIM_animdata.hh"
#include "ANIM_fcurve.hh"
#include "ANIM_keyframing.hh"
#include "ED_anim_api.hh"
#include "ED_anim_filter.hh"
#include "ED_anim_filter_iter.hh"
#include "ED_gpencil_legacy.hh"
#include "ED_grease_pencil.hh"
#include "ED_keyframes_edit.hh"
#include "ED_keyframing.hh"
#include "ED_markers.hh"
#include "ED_mask.hh"
#include "ED_screen.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#include "action_intern.hh"

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Pose Markers: Localize Markers
 * \{ */

/* ensure that there is:
 * 1) an active action editor
 * 2) that the set of markers being shown are the scene markers, not the list we're merging
 * 3) that the mode will have an active action available
 * 4) that there are some selected markers
 * 5) that the markers are not locked
 */
static bool act_markers_make_local_poll(bContext *C)
{
  SpaceAction *sact = CTX_wm_space_action(C);

  /* 1) */
  if (sact == nullptr) {
    return false;
  }

  /* 2) */
  if (sact->flag & SACTION_POSEMARKERS_SHOW) {
    return false;
  }

  /* 3) */
  const Main *bmain = CTX_data_main(C);
  bAction *active_action = ANIM_active_action_from_area(
      *bmain, CTX_data_scene(C), CTX_data_view_layer(C), CTX_wm_area(C));
  if (!active_action) {
    return false;
  }

  /* 4) */
  if (ED_markers_get_first_selected(ED_context_get_markers(C)) == nullptr) {
    return false;
  }

  /* 5) */
  ToolSettings *ts = CTX_data_tool_settings(C);
  return !ts->lock_markers;
}

static wmOperatorStatus act_markers_make_local_exec(bContext *C, wmOperator * /*op*/)
{
  ListBaseT<TimeMarker> *markers = ED_context_get_markers(C);
  const Main *bmain = CTX_data_main(C);
  bAction *act = ANIM_active_action_from_area(
      *bmain, CTX_data_scene(C), CTX_data_view_layer(C), CTX_wm_area(C));

  TimeMarker *marker, *markern = nullptr;

  /* sanity checks */
  if (ELEM(nullptr, markers, act)) {
    return OPERATOR_CANCELLED;
  }

  /* migrate markers */
  for (marker = markers->first(); marker; marker = markern) {
    markern = marker->next;

    /* move if marker is selected */
    if (marker->flag & SELECT) {
      BLI_remlink(markers, marker);
      BLI_addtail(&act->markers, marker);
    }
  }

  /* Now enable the "show pose-markers only" setting,
   * so that we can see that something did happen. */
  SpaceAction *sact = CTX_wm_space_action(C);
  sact->flag |= SACTION_POSEMARKERS_SHOW;

  /* notifiers - both sets, as this change affects both */
  WM_event_add_notifier(C, NC_SCENE | ND_MARKERS, nullptr);
  WM_event_add_notifier(C, NC_ANIMATION | ND_MARKERS, nullptr);

  return OPERATOR_FINISHED;
}

void ACTION_OT_markers_make_local(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Convert to Pose Markers";
  ot->idname = "ACTION_OT_markers_make_local";
  ot->description = "Move selected scene markers to the active action as pose markers";

  /* callbacks */
  ot->exec = act_markers_make_local_exec;
  ot->poll = act_markers_make_local_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Calculate Range
 * \{ */

/**
 * Compute min/max frames of the animation data in `arena`, in scene time.
 *
 * \parama only_selected_keys: only include selected keys in the computation.
 *
 * \returns Whether a min/max was found. False only when there is no relevant
 * animation data to compute a min/max from (or if nothing is selected when
 * `only_selected_keys` is true).
 */
static bool get_keyframe_extents(ed::animfilter::ChannelArena &arena,
                                 float *r_min,
                                 float *r_max,
                                 bool only_selected_keys)
{
  using namespace ed::animfilter;

  SummaryChannel *root = arena.root();
  if (root == nullptr) {
    return false;
  };

  bool found_range = false;

  *r_min = std::numeric_limits<float>::infinity();
  *r_max = -std::numeric_limits<float>::infinity();
  for (const KeyPoint &key_point : root->datapoints()) {
    if (only_selected_keys && !key_point.is_selected) {
      continue;
    }

    *r_min = min_ff(*r_min, key_point.frame);
    *r_max = max_ff(*r_max, key_point.frame);
    found_range = true;
  }

  return found_range;
}

/**
 * Legacy animfilter system. Compute min/max keyframes of the animation data in `ac`,
 * in scene time.
 *
 * \parama onlySel: only include selected keys in the computation.
 *
 * \returns Whether a min/max was found. False only when there is no relevant
 * animation data to compute a min/max from (or if nothing is selected when
 * `onlySel` is true).
 */
static bool get_keyframe_extents(bAnimContext *ac, float *min, float *max, const short onlySel)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  eAnimFilter_Flags filter;
  bool found = false;

  /* Get data to filter, from Action or Dope-sheet. */
  /* XXX: what is sel doing here?!
   *      Commented it, was breaking things (eg. the "auto preview range" tool). */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE /* | ANIMFILTER_SEL */ |
            ANIMFILTER_NODUPLIS);
  ANIM_animdata_filter(ac, &anim_data, filter, ac->data, eAnimCont_Types(ac->datatype));

  /* set large values to try to override */
  *min = 999999999.0f;
  *max = -999999999.0f;

  /* check if any channels to set range with */
  if (anim_data.first_) {
    /* go through channels, finding max extents */
    for (bAnimListElem &ale : anim_data) {
      if (ale.datatype == ALE_GPFRAME) {
        bGPDlayer *gpl = static_cast<bGPDlayer *>(ale.data);

        /* Find GP-frame which is less than or equal to current-frame. */
        for (bGPDframe &gpf : gpl->frames) {
          if (!onlySel || (gpf.flag & GP_FRAME_SELECT)) {
            const float framenum = float(gpf.framenum);
            *min = min_ff(*min, framenum);
            *max = max_ff(*max, framenum);
            found = true;
          }
        }
      }
      else if (ale.datatype == ALE_MASKLAY) {
        MaskLayer *masklay = static_cast<MaskLayer *>(ale.data);
        /* Find mask layer which is less than or equal to current-frame. */
        for (MaskLayerShape &masklay_shape : masklay->splines_shapes) {
          const float framenum = float(masklay_shape.frame);
          *min = min_ff(*min, framenum);
          *max = max_ff(*max, framenum);
          found = true;
        }
      }
      else if (ale.datatype == ALE_GREASE_PENCIL_CEL) {
        const bke::greasepencil::Layer &layer = static_cast<GreasePencilLayer *>(ale.data)->wrap();

        for (const auto [key, frame] : layer.frames().items()) {
          if (onlySel && !frame.is_selected()) {
            continue;
          }
          *min = min_ff(*min, float(key));
          *max = max_ff(*max, float(key));
          found = true;
        }
      }
      else {
        FCurve *fcu = static_cast<FCurve *>(ale.key_data);
        float tmin, tmax;

        /* get range and apply necessary scaling before processing */
        if (BKE_fcurve_calc_range(fcu, &tmin, &tmax, onlySel)) {
          tmin = ANIM_nla_tweakedit_remap(&ale, tmin, NLATIME_CONVERT_MAP);
          tmax = ANIM_nla_tweakedit_remap(&ale, tmax, NLATIME_CONVERT_MAP);

          /* Try to set cur using these values,
           * if they're more extreme than previously set values. */
          *min = min_ff(*min, tmin);
          *max = max_ff(*max, tmax);
          found = true;
        }
      }
    }

    if (fabsf(*max - *min) < 0.001f) {
      *min -= 0.0005f;
      *max += 0.0005f;
    }

    /* free memory */
    ANIM_animdata_freelist(&anim_data);
  }
  else {
    /* set default range */
    if (ac->scene) {
      *min = float(ac->scene->r.sfra);
      *max = float(ac->scene->r.efra);
    }
    else {
      *min = -5;
      *max = 100;
    }
  }

  return found;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name View: Automatic Preview-Range Operator
 * \{ */

static wmOperatorStatus actkeys_previewrange_exec(bContext *C, wmOperator * /*op*/)
{
  Scene *scene;
  float min, max;

  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;

    scene = CTX_data_scene(C);
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);

    if (scene == nullptr || !arena.has_value()) {
      return OPERATOR_CANCELLED;
    }

    if (!get_keyframe_extents(*arena, &min, &max, true)) {
      return OPERATOR_CANCELLED;
    }
  }
  else {
    bAnimContext ac;

    /* get editor data */
    if (ANIM_animdata_get_context(C, &ac) == 0) {
      return OPERATOR_CANCELLED;
    }
    if (ac.scene == nullptr) {
      return OPERATOR_CANCELLED;
    }

    /* set the range directly */
    if (!get_keyframe_extents(&ac, &min, &max, true)) {
      return OPERATOR_CANCELLED;
    }
    scene = ac.scene;
  }

  scene->r.flag |= SCER_PRV_RANGE;
  scene->r.psfra = floorf(min);
  scene->r.pefra = ceilf(max);

  if (scene->r.psfra == scene->r.pefra) {
    scene->r.pefra = scene->r.psfra + 1;
  }

  /* set notifier that things have changed */
  /* XXX err... there's nothing for frame ranges yet, but this should do fine too */
  WM_event_add_notifier(C, NC_SCENE | ND_FRAME, scene);

  return OPERATOR_FINISHED;
}

void ACTION_OT_previewrange_set(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Set Preview Range to Selected";
  ot->idname = "ACTION_OT_previewrange_set";
  ot->description = "Set Preview Range based on extents of selected Keyframes";

  /* API callbacks. */
  ot->exec = actkeys_previewrange_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name View: All Operator
 * \{ */

/**
 * Legacy animfilter system. Find the vertical extents of the first selected channel, prioritizing
 * "real" channels in the hierarchy in what's considered "first".
 *
 * \param r_min: Bottom y-extent of channel.
 * \param r_max: Top y-extent of channel.
 * \return Success of finding a selected channel.
 */
static bool actkeys_channels_get_selected_extents(bAnimContext *ac, float *r_min, float *r_max)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  bAnimListElem *ale;
  eAnimFilter_Flags filter;

  /* NOTE: not bool, since we want prioritize individual channels over expanders. */
  short found = 0;

  /* get all items - we need to do it this way */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_LIST_CHANNELS);
  ANIM_animdata_filter(ac, &anim_data, filter, ac->data, eAnimCont_Types(ac->datatype));

  /* loop through all channels, finding the first one that's selected */
  float ymax = ANIM_UI_get_first_channel_top(&ac->region->v2d);
  const float channel_step = ANIM_UI_get_channel_step();
  for (ale = anim_data.first(); ale; ale = ale->next, ymax -= channel_step) {
    const bAnimChannelType *acf = ANIM_channel_get_typeinfo(ale);

    /* must be selected... */
    if (acf && acf->has_setting(ac, ale, ACHANNEL_SETTING_SELECT) &&
        ANIM_channel_setting_get(ac, ale, ACHANNEL_SETTING_SELECT))
    {
      /* update best estimate */
      *r_min = ymax - ANIM_UI_get_channel_height();
      *r_max = ymax;

      /* is this high enough priority yet? */
      found = acf->channel_role;

      /* only stop our search when we've found an actual channel
       * - data-block expanders get less priority so that we don't abort prematurely
       */
      if (found == ACHANNEL_ROLE_CHANNEL) {
        break;
      }
    }
  }

  /* free all temp data */
  ANIM_animdata_freelist(&anim_data);

  return (found != 0);
}

static wmOperatorStatus actkeys_viewall(bContext *C, const bool only_sel)
{
  ARegion *region = CTX_wm_region(C);
  if (region == nullptr) {
    return OPERATOR_CANCELLED;
  }

  View2D &v2d = region->v2d;
  float xmin, xmax;
  float sel_ymin = v2d.cur.ymin;
  float sel_ymax = v2d.cur.ymax;
  bool found_x = false;
  bool found_sel_y = false;

  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;

    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);

    found_x = get_keyframe_extents(*arena, &xmin, &xmax, only_sel);
    if (!found_x) {
      return OPERATOR_CANCELLED;
    }

    /* We intentionally don't reproduce the legacy system's vertical framing,
     * because it was based on selected channels rather than selected keys, which
     * was not only not useful but usually a *hindrance*. */
  }
  else {
    bAnimContext ac;

    /* get editor data */
    if (ANIM_animdata_get_context(C, &ac) == 0) {
      return OPERATOR_CANCELLED;
    }

    /* set the horizontal range, with an extra offset so that the extreme keys will be in view */
    found_x = get_keyframe_extents(&ac, &xmin, &xmax, only_sel);

    if (only_sel) {
      found_sel_y = actkeys_channels_get_selected_extents(&ac, &sel_ymin, &sel_ymax);
    }
  }

  if (only_sel && (found_x == false)) {
    return OPERATOR_CANCELLED;
  }

  if (fabsf(xmax - xmin) < 1.0f) {
    /* Exception - center the single keyframe. */
    float xwidth = BLI_rctf_size_x(&v2d.cur);

    v2d.cur.xmin = xmin - xwidth / 2.0f;
    v2d.cur.xmax = xmax + xwidth / 2.0f;
  }
  else {
    /* Normal case - stretch the two keyframes out to fill the space, with extra spacing */
    v2d.cur.xmin = xmin;
    v2d.cur.xmax = xmax;

    v2d.cur = ANIM_frame_range_view2d_add_xmargin(v2d, v2d.cur);
  }

  /* set vertical range */
  if (only_sel == false) {
    /* view all -> the summary channel is usually the shows everything,
     * and resides right at the top... */
    v2d.cur.ymax = 0.0f;
    v2d.cur.ymin = float(-BLI_rcti_size_y(&v2d.mask));
  }
  else if (found_sel_y) {
    /* recenter the view so that this range is in the middle */
    float ymid = (sel_ymax - sel_ymin) / 2.0f + sel_ymin;
    float x_center;

    ui::view2d_center_get(&v2d, &x_center, nullptr);
    ui::view2d_center_set(&v2d, x_center, ymid);
  }

  /* do View2D syncing */
  ui::view2d_sync(CTX_wm_screen(C), CTX_wm_area(C), &v2d, V2D_LOCK_COPY);

  /* just redraw this view */
  ED_area_tag_redraw(CTX_wm_area(C));

  return OPERATOR_FINISHED;
}

/* ......... */

static wmOperatorStatus actkeys_viewall_exec(bContext *C, wmOperator * /*op*/)
{
  /* whole range */
  return actkeys_viewall(C, false);
}

static wmOperatorStatus actkeys_viewsel_exec(bContext *C, wmOperator * /*op*/)
{
  /* only selected */
  return actkeys_viewall(C, true);
}

/* ......... */

void ACTION_OT_view_all(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Frame All";
  ot->idname = "ACTION_OT_view_all";
  ot->description = "Reset viewable area to show full keyframe range";

  /* API callbacks. */
  ot->exec = actkeys_viewall_exec;
  ot->poll = ED_operator_region_action_active;

  /* flags */
  ot->flag = 0;
}

void ACTION_OT_view_selected(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Frame Selected";
  ot->idname = "ACTION_OT_view_selected";
  ot->description = "Reset viewable area to show selected keyframes range";

  /* API callbacks. */
  ot->exec = actkeys_viewsel_exec;
  ot->poll = ED_operator_region_action_active;

  /* flags */
  ot->flag = 0;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name View: Frame Operator
 * \{ */

static wmOperatorStatus actkeys_view_frame_exec(bContext *C, wmOperator *op)
{
  const int smooth_viewtx = WM_operator_smooth_viewtx_get(op);
  ANIM_center_frame(C, smooth_viewtx);

  return OPERATOR_FINISHED;
}

void ACTION_OT_view_frame(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Go to Current Frame";
  ot->idname = "ACTION_OT_view_frame";
  ot->description = "Move the view to the current frame";

  /* API callbacks. */
  ot->exec = actkeys_view_frame_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = 0;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Keyframes: Copy/Paste Operator
 * \{ */

/* NOTE: this is a stupid function that just wraps another equivalent function.
 * It worked out that way when porting from the legacy animfilter system.
 *
 * When the legacy `copy_action_keys()` function below is ripped out along with
 * the legacy animfilter system, remove this function and just call
 * `copy_animedit_keys()` directly. */
static bool copy_action_keys(ed::animfilter::ChannelArena &arena, const float current_frame)
{
  using namespace ed::animfilter;
  return copy_animedit_keys(arena, current_frame, ChannelVisitRule(0));
}

/* NOTE: the backend code for this is shared with the graph editor */
/* XXX-OLD-ANIMFILTER-XXX */
static bool copy_action_keys(bAnimContext *ac)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  eAnimFilter_Flags filter;

  /* filter data */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_FCURVESONLY |
            ANIMFILTER_NODUPLIS);
  ANIM_animdata_filter(ac, &anim_data, filter, ac->data, eAnimCont_Types(ac->datatype));

  /* copy keyframes */
  const bool ok = copy_animedit_keys(ac, &anim_data);

  /* clean up */
  ANIM_animdata_freelist(&anim_data);

  return ok;
}

static eKeyPasteError paste_action_keys(ed::animfilter::ChannelArena &arena,
                                        const float current_frame,
                                        const eKeyPasteOffset offset_mode,
                                        const eKeyMergeMode merge_mode,
                                        bool flip)
{
  using namespace animrig;
  using namespace ed::animfilter;

  /* TODO: deduplicate this function and `paste_graph_keys()` in `graph_edit.cc`, */

  SummaryChannel *root = arena.root();
  if (root == nullptr) {
    return eKeyPasteError::KEYFRAME_PASTE_NOWHERE_TO_PASTE;
  }

  /* Determine paste context. */
  KeyframePasteContext paste_context{};
  paste_context.offset_mode = offset_mode;
  /* Value offset is always None because the user cannot see the effect of it. */
  paste_context.value_offset_mode = KEYFRAME_PASTE_VALUE_OFFSET_NONE;
  paste_context.merge_mode = merge_mode;
  paste_context.flip = flip;

  /* See how many slots are selected to paste into. This determines how slot matching is done:
   * - Copied from one slot, paste into multiple: duplicate into each slot.
   * - Otherwise: match slots by name. */
  {
    Set<Slot *> unique_selected_slots;
    const ChannelVisitRule visit_rule = ChannelVisitRule::VISIBLE | ChannelVisitRule::SELECTED |
                                        ChannelVisitRule::SUMMARYCHANNEL;
    foreach_channel(*root, visit_rule, [&](AnimationChannel &channel) {
      const SummaryChannel &summary_channel = static_cast<SummaryChannel &>(channel);
      if (summary_channel.tag_type() == ChannelTagType::ACTION_SLOT) {
        Slot *slot = summary_channel.tags().data_of_first_tag<Slot>(ChannelTagType::ACTION_SLOT);
        BLI_assert(slot != nullptr);
        unique_selected_slots.add(slot);
      }
    });
    paste_context.num_slots_selected += unique_selected_slots.size();
  }

  /* Find F-Curves to paste into, in two stages.
   * - First time we try to filter more strictly, allowing only selected channels
   *   to allow copying animation between channels
   * - Second time, we loosen things up if nothing was found the first time, allowing
   *   users to just paste keyframes back into the original curve again #31670.
   */
  Set<FCurveChannel *> target_fcurve_channels;
  {
    const ChannelVisitRule visit_rule = ChannelVisitRule::VISIBLE | ChannelVisitRule::SELECTED |
                                        ChannelVisitRule::DATACHANNEL;
    foreach_channel(*root, visit_rule, [&](AnimationChannel &channel) {
      DataChannel &data_channel = static_cast<DataChannel &>(channel);
      if (data_channel.data_type() == DataChannelType::FCURVE) {
        FCurveChannel &fcurve_channel = static_cast<FCurveChannel &>(data_channel);
        target_fcurve_channels.add(&fcurve_channel);
      }
    });
    paste_context.num_fcurves_selected = target_fcurve_channels.size();

    if (target_fcurve_channels.size() == 0) {
      target_fcurve_channels.clear();
      const ChannelVisitRule visit_rule_2 = ChannelVisitRule::DATACHANNEL;
      foreach_channel(*root, visit_rule_2, [&](AnimationChannel &channel) {
        DataChannel &data_channel = static_cast<DataChannel &>(channel);
        if (data_channel.data_type() == DataChannelType::FCURVE) {
          FCurveChannel &fcurve_channel = static_cast<FCurveChannel &>(data_channel);
          target_fcurve_channels.add(&fcurve_channel);
        }
      });
    }
  }

  const eKeyPasteError ok = paste_animedit_keys(
      target_fcurve_channels, paste_context, current_frame, std::nullopt);

  return ok;
}

static eKeyPasteError paste_action_keys(bAnimContext *ac,
                                        const eKeyPasteOffset offset_mode,
                                        const eKeyMergeMode merge_mode,
                                        bool flip)
{
  /* TODO: deduplicate this function and `paste_graph_keys()` in `graph_edit.cc`, */

  /* Determine paste context. */
  KeyframePasteContext paste_context{};
  paste_context.offset_mode = offset_mode;
  /* Value offset is always None because the user cannot see the effect of it. */
  paste_context.value_offset_mode = KEYFRAME_PASTE_VALUE_OFFSET_NONE;
  paste_context.merge_mode = merge_mode;
  paste_context.flip = flip;

  /* See how many slots are selected to paste into. This determines how slot matching is done:
   * - Copied from one slot, paste into multiple: duplicate into each slot.
   * - Otherwise: match slots by name. */
  {
    ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
    const eAnimFilter_Flags filter = ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE |
                                     ANIMFILTER_LIST_CHANNELS | ANIMFILTER_NODUPLIS |
                                     ANIMFILTER_SEL;
    ANIM_animdata_filter(ac, &anim_data, filter, ac->data, ac->datatype);
    for (const bAnimListElem &ale : anim_data) {
      if (ale.datatype == ALE_ACTION_SLOT) {
        paste_context.num_slots_selected++;
      }
    }
    ANIM_animdata_freelist(&anim_data);
  }

  /* Find F-Curves to paste into, in two stages.
   * - First time we try to filter more strictly, allowing only selected channels
   *   to allow copying animation between channels
   * - Second time, we loosen things up if nothing was found the first time, allowing
   *   users to just paste keyframes back into the original curve again #31670.
   */
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  {
    const eAnimFilter_Flags filter = ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE |
                                     ANIMFILTER_FOREDIT | ANIMFILTER_FCURVESONLY |
                                     ANIMFILTER_NODUPLIS;
    paste_context.num_fcurves_selected = ANIM_animdata_filter(
        ac, &anim_data, filter | ANIMFILTER_SEL, ac->data, ac->datatype);
    if (paste_context.num_fcurves_selected == 0) {
      ANIM_animdata_filter(ac, &anim_data, filter, ac->data, ac->datatype);
    }
  }

  const eKeyPasteError ok = paste_animedit_keys(ac, &anim_data, paste_context);

  /* clean up */
  ANIM_animdata_freelist(&anim_data);

  return ok;
}

/* ------------------- */

static ed::greasepencil::KeyframeClipboard &get_grease_pencil_keyframe_clipboard()
{
  return ed::greasepencil::keyframe_clipboard();
}

static wmOperatorStatus actkeys_copy_exec(bContext *C, wmOperator *op)
{
  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
    if (!arena.has_value()) {
      return OPERATOR_CANCELLED;
    }

    const Scene *scene = CTX_data_scene(C);
    float current_frame = 0.0;
    if (scene != nullptr) {
      current_frame = scene->r.cfra;
    }

    /* Unlike the old animfilter system, we don't care about editor mode and
     * just handle all key types in one place. */
    const bool kf_ok = copy_action_keys(*arena, current_frame);

    /* TODO: grease pencil. */
    const bool gpf_ok = false;
    /* Old animfilter code:
     * const bool gpf_ok = ED_gpencil_anim_copybuf_copy(&ac) ||
     *                     ed::greasepencil::grease_pencil_copy_keyframes(
     *                         &ac, get_grease_pencil_keyframe_clipboard());
     */

    if (!kf_ok && !gpf_ok) {
      BKE_report(op->reports, RPT_ERROR, "No keyframes copied to the internal clipboard");
      return OPERATOR_CANCELLED;
    }

    return OPERATOR_FINISHED;
  }

  bAnimContext ac;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  /* copy keyframes */
  if (ac.datatype == ANIMCONT_GPENCIL) {
    if (ED_gpencil_anim_copybuf_copy(&ac) == false &&
        ed::greasepencil::grease_pencil_copy_keyframes(
            &ac, get_grease_pencil_keyframe_clipboard()) == false)
    {
      /* check if anything ended up in the buffer */
      BKE_report(op->reports, RPT_ERROR, "No keyframes copied to the internal clipboard");
      return OPERATOR_CANCELLED;
    }
  }
  else if (ac.datatype == ANIMCONT_MASK) {
    /* FIXME: support this case. */
    BKE_report(op->reports, RPT_ERROR, "Keyframe pasting is not available for mask mode");
    return OPERATOR_CANCELLED;
  }
  else {
    /* Both copy function needs to be evaluated to account for mixed selection */
    const bool kf_ok = copy_action_keys(&ac);
    const bool gpf_ok = ED_gpencil_anim_copybuf_copy(&ac) ||
                        ed::greasepencil::grease_pencil_copy_keyframes(
                            &ac, get_grease_pencil_keyframe_clipboard());

    if (!kf_ok && !gpf_ok) {
      BKE_report(op->reports, RPT_ERROR, "No keyframes copied to the internal clipboard");
      return OPERATOR_CANCELLED;
    }
  }

  return OPERATOR_FINISHED;
}

void ACTION_OT_copy(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Copy Keyframes";
  ot->idname = "ACTION_OT_copy";
  ot->description = "Copy selected keyframes to the internal clipboard";

  /* API callbacks. */
  ot->exec = actkeys_copy_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

static wmOperatorStatus actkeys_paste_exec(bContext *C, wmOperator *op)
{
  const eKeyPasteOffset offset_mode = RNA_enum_get<eKeyPasteOffset>(op->ptr, "offset");
  const eKeyMergeMode merge_mode = RNA_enum_get<eKeyMergeMode>(op->ptr, "merge");
  const bool flipped = RNA_boolean_get(op->ptr, "flipped");

  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;

    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
    if (!arena.has_value()) {
      return OPERATOR_CANCELLED;
    }

    const Scene *scene = CTX_data_scene(C);
    float current_frame = 0.0;
    if (scene != nullptr) {
      current_frame = scene->r.cfra;
    }

    /* Unlike the old animfilter system, we don't care about editor mode and
     * just handle all key types in one place. */
    eKeyPasteError kf_empty = paste_action_keys(
        *arena, current_frame, offset_mode, merge_mode, flipped);

    /* TODO: grease pencil. */
    const bool gpframes_inbuf = false;
    /* Old animfilter code:
     * gpframes_inbuf = ED_gpencil_anim_copybuf_paste(&ac, offset_mode) ||
     *                  ed::greasepencil::grease_pencil_paste_keyframes(
     *                  &ac, offset_mode, merge_mode, get_grease_pencil_keyframe_clipboard());
     */

    /* Only report an error if nothing was pasted, i.e. when both FCurve and GPencil failed. */
    if (!gpframes_inbuf) {
      switch (kf_empty) {
        case KEYFRAME_PASTE_OK:
          /* FCurve paste was ok, so it's all good. */
          break;

        case KEYFRAME_PASTE_NOWHERE_TO_PASTE:
          BKE_report(op->reports, RPT_ERROR, "No selected F-Curves to paste into");
          return OPERATOR_CANCELLED;

        case KEYFRAME_PASTE_NOTHING_TO_PASTE:
          BKE_report(op->reports, RPT_ERROR, "No data in the internal clipboard to paste");
          return OPERATOR_CANCELLED;
      }
    }

    /* Grease Pencil needs extra update to refresh the added keyframes. */
    WM_event_add_notifier(C, NC_GPENCIL | ND_DATA, nullptr);

    /* set notifier that keyframes have changed */
    WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_EDITED, nullptr);

    return OPERATOR_FINISHED;
  }

  bAnimContext ac;

  bool gpframes_inbuf = false;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  /* ac.reports by default will be the global reports list, which won't show warnings */
  ac.reports = op->reports;

  /* paste keyframes */
  if (ac.datatype == ANIMCONT_GPENCIL) {
    if (ED_gpencil_anim_copybuf_paste(&ac, offset_mode) == false &&
        ed::greasepencil::grease_pencil_paste_keyframes(
            &ac, offset_mode, merge_mode, get_grease_pencil_keyframe_clipboard()) == false)
    {
      BKE_report(op->reports, RPT_ERROR, "No data in the internal clipboard to paste");
      return OPERATOR_CANCELLED;
    }
  }
  else if (ac.datatype == ANIMCONT_MASK) {
    /* FIXME: support this case. */
    BKE_report(op->reports,
               RPT_ERROR,
               "Keyframe pasting is not available for Grease Pencil or mask mode");
    return OPERATOR_CANCELLED;
  }
  else {
    /* Both paste function needs to be evaluated to account for mixed selection */
    const eKeyPasteError kf_empty = paste_action_keys(&ac, offset_mode, merge_mode, flipped);
    /* non-zero return means an error occurred while trying to paste */
    gpframes_inbuf = ED_gpencil_anim_copybuf_paste(&ac, offset_mode) ||
                     ed::greasepencil::grease_pencil_paste_keyframes(
                         &ac, offset_mode, merge_mode, get_grease_pencil_keyframe_clipboard());

    /* Only report an error if nothing was pasted, i.e. when both FCurve and GPencil failed. */
    if (!gpframes_inbuf) {
      switch (kf_empty) {
        case KEYFRAME_PASTE_OK:
          /* FCurve paste was ok, so it's all good. */
          break;

        case KEYFRAME_PASTE_NOWHERE_TO_PASTE:
          BKE_report(op->reports, RPT_ERROR, "No selected F-Curves to paste into");
          return OPERATOR_CANCELLED;

        case KEYFRAME_PASTE_NOTHING_TO_PASTE:
          BKE_report(op->reports, RPT_ERROR, "No data in the internal clipboard to paste");
          return OPERATOR_CANCELLED;
      }
    }
  }

  /* Grease Pencil needs extra update to refresh the added keyframes. */
  if (ac.datatype == ANIMCONT_GPENCIL || gpframes_inbuf) {
    WM_event_add_notifier(C, NC_GPENCIL | ND_DATA, nullptr);
  }
  /* set notifier that keyframes have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_EDITED, nullptr);

  return OPERATOR_FINISHED;
}

static std::string actkeys_paste_get_description(bContext * /*C*/,
                                                 wmOperatorType * /*ot*/,
                                                 PointerRNA *ptr)
{
  /* Custom description if the 'flipped' option is used. */
  if (RNA_boolean_get(ptr, "flipped")) {
    return BLI_strdup(TIP_("Paste keyframes from mirrored bones if they exist"));
  }

  /* Use the default description in the other cases. */
  return "";
}

void ACTION_OT_paste(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Paste Keyframes";
  ot->idname = "ACTION_OT_paste";
  ot->description =
      "Paste keyframes from the internal clipboard for the selected channels, starting on the "
      "current "
      "frame";

  /* API callbacks. */
  //  ot->invoke = WM_operator_props_popup; /* Better wait for action redo panel. */
  ot->get_description = actkeys_paste_get_description;
  ot->exec = actkeys_paste_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* props */
  rna::StructBuilder srna = ot->srna;
  srna.add_enum("offset")
      .label("Offset")
      .description("Paste time offset of keys")
      .items(rna_enum_keyframe_paste_offset_items)
      .default_value(KEYFRAME_PASTE_OFFSET_CFRA_START);
  srna.add_enum("merge")
      .label("Type")
      .description("Method of merging pasted keys and existing")
      .items(rna_enum_keyframe_paste_merge_items)
      .default_value(KEYFRAME_PASTE_MERGE_MIX);
  srna.add_bool("flipped")
      .label("Flipped")
      .description("Paste keyframes from mirrored bones if they exist")
      .skip_save();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Keyframes: Insert Operator
 * \{ */

/* 1 based to match the previously existing enum values. */
enum class KeyInsertMode : uint8_t {
  /* Insert keys in all channels. */
  ALL = 1,
  /* Only insert keys in selected channels. */
  SELECTED,
  /** Only insert keys when an F-Curve group channel is active into FCurves of that group. This is
   * a bandaid fix for quickly inserting keys to a bone in the dope sheet. In the new animfilter
   * system this can easily be handled by just selecting any summary channel. Remove with the old
   * system. */
  GROUP,
};

/* defines for insert keyframes tool */
static const EnumPropertyItem prop_actkeys_insertkey_types[] = {
    {int(KeyInsertMode::ALL), "ALL", 0, "All Channels", ""},
    {int(KeyInsertMode::SELECTED), "SEL", 0, "Only Selected Channels", ""},
    /* XXX not in all cases. */
    {int(KeyInsertMode::GROUP), "GROUP", 0, "In Active Group", ""},
};

static void insert_gpencil_key(bAnimContext *ac,
                               bAnimListElem *ale,
                               const eGP_GetFrame_Mode add_frame_mode,
                               bGPdata **gpd_old)
{
  Scene *scene = ac->scene;
  bGPdata *gpd = id_cast<bGPdata *>(ale->id);
  bGPDlayer *gpl = static_cast<bGPDlayer *>(ale->data);
  BKE_annotations_layer_frame_get(gpl, scene->r.cfra, add_frame_mode);
  /* Check if the gpd changes to tag only once. */
  if (gpd != *gpd_old) {
    BKE_annotations_tag(gpd);
    *gpd_old = gpd;
  }
}

static void insert_grease_pencil_key(bAnimContext *ac,
                                     bAnimListElem *ale,
                                     const bool hold_previous)
{
  using namespace blender::bke::greasepencil;
  Layer *layer = static_cast<Layer *>(ale->data);
  GreasePencil *grease_pencil = reinterpret_cast<GreasePencil *>(ale->id);
  const int current_frame_number = ac->scene->r.cfra;

  if (layer->frames().contains(current_frame_number)) {
    return;
  }

  bool changed = false;
  if (hold_previous) {
    const std::optional<int> active_frame_number = layer->start_frame_at(current_frame_number);
    if (!active_frame_number) {
      /* There is no active frame to hold to, or it's an end frame. Therefore just insert a blank
       * frame. */
      changed |= grease_pencil->insert_frame(*layer, current_frame_number) != nullptr;
    }
    else {
      /* Duplicate the active frame. */
      changed = grease_pencil->insert_duplicate_frame(
          *layer, *active_frame_number, current_frame_number, false);
    }
  }
  else {
    /* Insert a blank frame. */
    changed |= grease_pencil->insert_frame(*layer, current_frame_number) != nullptr;
  }

  if (changed) {
    DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
  }
}

static void insert_fcurve_key(bAnimContext *ac,
                              bAnimListElem *ale,
                              const AnimationEvalContext anim_eval_context,
                              eInsertKeyFlags flag)
{
  using namespace blender::animrig;
  FCurve *fcu = static_cast<FCurve *>(ale->key_data);

  ReportList *reports = ac->reports;
  Scene *scene = ac->scene;
  ToolSettings *ts = scene->toolsettings;

  /* These asserts are ensuring that the fcurve we're keying lives on an Action,
   * rather than being e.g. an fcurve a driver or NLA Strip. This should
   * always hold true for this function, since all the other cases take
   * different code paths before getting here. */
  BLI_assert(ale->owner == nullptr);
  BLI_assert(ale->fcurve_owner_id != nullptr);
  BLI_assert(GS(ale->fcurve_owner_id->name) == ID_AC);

  bAction *action = reinterpret_cast<bAction *>(ale->fcurve_owner_id);
  ID *id = action_slot_get_id_for_keying(*ale->bmain, action->wrap(), ale->slot_handle, ale->id);

  /* If we found an unambiguous ID to use for keying the channel, go through the
   * normal keyframing code path.  Otherwise, just directly key the fcurve
   * itself. */
  if (id) {
    const std::optional<StringRefNull> channel_group = fcu->grp ? std::optional(fcu->grp->name) :
                                                                  std::nullopt;
    PointerRNA id_rna_pointer = RNA_id_pointer_create(id);
    CombinedKeyingResult result = insert_keyframes(ac->bmain,
                                                   &id_rna_pointer,
                                                   channel_group,
                                                   {{fcu->rna_path(), {}, fcu->array_index}},
                                                   std::nullopt,
                                                   anim_eval_context,
                                                   eBezTriple_KeyframeType(ts->keyframe_type),
                                                   flag);
    if (result.get_count(SingleKeyingResult::SUCCESS) == 0) {
      result.generate_reports(reports);
    }
  }
  else {
    /* TODO: when layered action strips are allowed to have time offsets, that
     * mapping will need to be handled here. */
    assert_baklava_phase_1_invariants(action->wrap());

    /* Adjust current frame for NLA-scaling. */
    const float cfra = ANIM_nla_tweakedit_remap(
        ale, anim_eval_context.eval_time, NLATIME_CONVERT_UNMAP);

    const float curval = evaluate_fcurve(fcu, cfra);
    KeyframeSettings settings = get_keyframe_settings(true);
    settings.keyframe_type = eBezTriple_KeyframeType(ts->keyframe_type);
    insert_vert_fcurve(fcu, {cfra, curval}, settings, eInsertKeyFlags{});
  }

  ale->update |= ANIM_UPDATE_DEFAULT;
}

static void insert_nla_curve_key(bAnimListElem &ale,
                                 const AnimationEvalContext &anim_eval_context,
                                 const eInsertKeyFlags flag)
{
  using namespace blender::animrig;
  NlaStrip *strip = static_cast<NlaStrip *>(ale.owner);
  FCurve *fcu = static_cast<FCurve *>(ale.data);
  PointerRNA ptr = RNA_pointer_create_discrete(ale.id, RNA_NlaStrip, strip);
  PropertyRNA *prop = RNA_struct_find_property(&ptr, fcu->rna_path().c_str());
  if (!prop) {
    return;
  }

  const KeyframeSettings key_settings = get_keyframe_settings((flag & INSERTKEY_NO_USERPREF) == 0);
  const Vector<float> rna_values = get_property_values(&ptr, prop, /* visual_keyframing= */ false);
  if (fcu->array_index >= rna_values.size()) {
    return;
  }

  const SingleKeyingResult result = insert_vert_fcurve(
      fcu, {anim_eval_context.eval_time, rna_values[fcu->array_index]}, key_settings, flag);

  if (result == SingleKeyingResult::SUCCESS) {
    ale.update |= ANIM_UPDATE_DEFAULT;
  }
}

static void insert_fcurve_key(FCurve &fcu,
                              const ToolSettings &ts,
                              const float fcurve_frame,
                              const eInsertKeyFlags flag)
{
  const float curval = evaluate_fcurve(&fcu, fcurve_frame);
  animrig::KeyframeSettings settings = animrig::get_keyframe_settings(true);
  settings.keyframe_type = eBezTriple_KeyframeType(ts.keyframe_type);
  insert_vert_fcurve(&fcu, {fcurve_frame, curval}, settings, flag);
}

/**
 * Insert keys into all datachannels starting at and including the given `root`.
 */
static void insert_keys_to_channel_tree(Main &bmain,
                                        const AnimationEvalContext anim_eval_context,
                                        ed::animfilter::AnimationChannel &root,
                                        const Scene &scene)
{
  using namespace ed::animfilter;

  const float scene_frame = BKE_scene_frame_get(&scene);
  const ToolSettings *ts = scene.toolsettings;
  /* We only use the cycle aware flag here because this is only used when directly inserting to a
   * single FCurve in which case INSERTKEY_MATRIX and INSERTKEY_NEEDED are not useful.*/
  const eInsertKeyFlags flag = animrig::get_keyframing_flags(&scene) & INSERTKEY_CYCLE_AWARE;
  const bool grease_pencil_hold_previous = ((ts->gpencil_flags & GP_TOOL_FLAG_RETAIN_LAST) != 0);

  const ChannelVisitRule visit_rule = ChannelVisitRule::DATA_EDITABLE |
                                      ChannelVisitRule::DATACHANNEL;
  foreach_channel(root, visit_rule, [&](AnimationChannel &channel) {
    BLI_assert(channel.type() == AnimationChannelType::DATA);
    DataChannel &data_channel = static_cast<DataChannel &>(channel);
    switch (data_channel.data_type()) {
      case DataChannelType::DRIVER: {
        FCurve *fcu = data_channel.source().data_as<FCurve>();
        insert_fcurve_key(*fcu, *ts, scene_frame, flag);
        break;
      }

      case DataChannelType::FCURVE: {
        FCurveChannel &fcurve_channel = static_cast<FCurveChannel &>(data_channel);
        FCurve *fcu = data_channel.source().data_as<FCurve>();
        ID *id = data_channel.tags().data_of_first_tag<ID>(ChannelTagType::ANIMATED_ID);
        /* If an ID exists in the tags, go through the full key insertion codepath so unkeyed
         * changes on the data are recorded into keys. */
        if (id) {
          const std::optional<StringRefNull> channel_group = fcu->grp ?
                                                                 std::optional(fcu->grp->name) :
                                                                 std::nullopt;
          PointerRNA id_rna_pointer = RNA_id_pointer_create(id);
          bAction *action = data_channel.tags().data_of_first_tag<bAction>(ChannelTagType::ACTION);
          if (action) {
            /* Once layered actions are added, `animrig::insert_keyframes` is the wrong function to
             * call. The main key insertion function has to decide where keys go, which could put
             * them into a different channel than the one currently selected. What we need here is
             * to answer the question of "What value should the key have for the channel given the
             * layer stack" and insert that. */
            animrig::assert_baklava_phase_1_invariants(action->wrap());
          }
          animrig::insert_keyframes(&bmain,
                                    &id_rna_pointer,
                                    channel_group,
                                    {{fcu->rna_path(), {}, fcu->array_index}},
                                    std::nullopt,
                                    anim_eval_context,
                                    eBezTriple_KeyframeType(ts->keyframe_type),
                                    flag);
        }
        else {
          const TimeMapping fcurve_to_scene_time = fcurve_channel.get_time_mapping();
          const float fcurve_frame = fcurve_to_scene_time.unmap(scene_frame);
          insert_fcurve_key(*fcu, *ts, fcurve_frame, flag);
        }
        break;
      }

      case DataChannelType::GREASE_PENCIL: {
        using namespace blender::bke::greasepencil;
        ID *owner_id = data_channel.source().owner_id;
        GreasePencil *grease_pencil = id_cast<GreasePencil *>(owner_id);
        Layer &layer = data_channel.source().data_as<GreasePencilLayer>()->wrap();
        bool changed = false;
        if (grease_pencil_hold_previous) {
          const std::optional<int> active_frame_number = layer.start_frame_at(scene_frame);
          if (active_frame_number) {
            /* Duplicate the active frame. */
            changed = grease_pencil->insert_duplicate_frame(
                layer, *active_frame_number, scene_frame, /*do_instance=*/false);
          }
          else {
            /* There is no active frame to hold to, or it's an end frame. Therefore just insert a
             * blank frame. */
            changed |= grease_pencil->insert_frame(layer, scene_frame) != nullptr;
          }
        }
        else {
          /* Insert a blank frame. */
          changed |= grease_pencil->insert_frame(layer, scene_frame) != nullptr;
        }

        if (changed) {
          DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
        }
        break;
      }

      case DataChannelType::SENTINEL:
        /* Don't do anything for Sentinel channels. They don't represent animation data. */
        break;
    }
  });
}

static void insert_action_keys(Main &bmain,
                               const AnimationEvalContext anim_eval_context,
                               ed::animfilter::ChannelArena &arena,
                               const KeyInsertMode mode,
                               const Scene &scene)
{
  using namespace ed::animfilter;
  if (!arena.root()) {
    return;
  }
  switch (mode) {
    case KeyInsertMode::SELECTED:
    case KeyInsertMode::GROUP: {
      ChannelVisitRule visit_rule = ChannelVisitRule::IGNORE_CHILDREN_OF_VISITED |
                                    ChannelVisitRule::SELECTED | ChannelVisitRule::VISIBLE;
      /* For every selected channel, goes through all child datachannels and inserts keys. This
       * effectively allows keying summary channels. */
      foreach_channel(*arena.root(), visit_rule, [&](AnimationChannel &channel) {
        insert_keys_to_channel_tree(bmain, anim_eval_context, channel, scene);
      });
      break;
    }

    case KeyInsertMode::ALL: {
      insert_keys_to_channel_tree(bmain, anim_eval_context, *arena.root(), scene);
      break;
    }
  }
}

/* this function is responsible for inserting new keyframes */
static void insert_action_keys(bAnimContext *ac, const KeyInsertMode mode)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  eAnimFilter_Flags filter;

  Scene *scene = ac->scene;
  ToolSettings *ts = scene->toolsettings;
  eInsertKeyFlags flag;

  eGP_GetFrame_Mode add_frame_mode;
  bGPdata *gpd_old = nullptr;

  /* filter data */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_FOREDIT |
            ANIMFILTER_NODUPLIS);
  if (mode == KeyInsertMode::SELECTED) {
    filter |= ANIMFILTER_SEL;
  }
  else if (mode == KeyInsertMode::GROUP) {
    filter |= ANIMFILTER_ACTGROUPED;
  }

  ANIM_animdata_filter(ac, &anim_data, filter, ac->data, eAnimCont_Types(ac->datatype));

  /* Init keyframing flag. */
  flag = animrig::get_keyframing_flags(scene);

  /* GPLayers specific flags */
  if (ts->gpencil_flags & GP_TOOL_FLAG_RETAIN_LAST) {
    add_frame_mode = GP_GETFRAME_ADD_COPY;
  }
  else {
    add_frame_mode = GP_GETFRAME_ADD_NEW;
  }
  const bool grease_pencil_hold_previous = ((ts->gpencil_flags & GP_TOOL_FLAG_RETAIN_LAST) != 0);

  /* insert keyframes */
  const AnimationEvalContext anim_eval_context = BKE_animsys_eval_context_construct(
      ac->depsgraph, float(scene->r.cfra));
  for (bAnimListElem &ale : anim_data) {
    switch (ale.type) {
      case ANIMTYPE_GPLAYER:
        insert_gpencil_key(ac, &ale, add_frame_mode, &gpd_old);
        break;

      case ANIMTYPE_GREASE_PENCIL_LAYER:
        insert_grease_pencil_key(ac, &ale, grease_pencil_hold_previous);
        break;

      case ANIMTYPE_FCURVE:
        insert_fcurve_key(ac, &ale, anim_eval_context, flag);
        break;

      case ANIMTYPE_NLACURVE:
        insert_nla_curve_key(ale, anim_eval_context, flag);
        break;

      default:
        BLI_assert_msg(false, "Keys cannot be inserted into this animation type.");
    }
  }

  ANIM_animdata_update(ac, &anim_data);
  ANIM_animdata_freelist(&anim_data);
}

/* ------------------- */

static wmOperatorStatus actkeys_insertkey_exec(bContext *C, wmOperator *op)
{
  bAnimContext ac;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  if (ac.datatype == ANIMCONT_MASK) {
    BKE_report(op->reports, RPT_ERROR, "Insert Keyframes is not yet implemented for this mode");
    return OPERATOR_CANCELLED;
  }

  /* what channels to affect? */
  const KeyInsertMode mode = RNA_enum_get<KeyInsertMode>(op->ptr, "type");

  ANIM_deselect_keys_in_animation_editors(C);

  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    Scene *scene = CTX_data_scene(C);
    const AnimationEvalContext anim_eval_context = BKE_animsys_eval_context_construct(
        CTX_data_depsgraph_pointer(C), float(scene->r.cfra));
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
    if (!arena.has_value()) {
      return OPERATOR_CANCELLED;
    }
    insert_action_keys(*CTX_data_main(C), anim_eval_context, *arena, mode, *CTX_data_scene(C));
  }
  else {
    /* insert keyframes */
    insert_action_keys(&ac, mode);
  }

  /* set notifier that keyframes have changed */
  if (ac.datatype == ANIMCONT_GPENCIL) {
    WM_event_add_notifier(C, NC_GPENCIL | ND_DATA | NA_EDITED, nullptr);
  }
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_ADDED, nullptr);

  return OPERATOR_FINISHED;
}

void ACTION_OT_keyframe_insert(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Insert Keyframes";
  ot->idname = "ACTION_OT_keyframe_insert";
  ot->description = "Insert keyframes for the specified channels";

  /* API callbacks. */
  ot->invoke = WM_menu_invoke;
  ot->exec = actkeys_insertkey_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* id-props */
  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_enum("type").label("Type").items(prop_actkeys_insertkey_types);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Keyframes: Duplicate Operator
 * \{ */

static bool duplicate_action_keys(bContext &C)
{
  bool changed = false;

  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(C);
    if (!arena.has_value() || !arena->root()) {
      return false;
    }
    Set<void *> visited_data;
    /* Not passing VISIBLE here. Any key selection will be shown on summary channels. */
    const ChannelVisitRule visit_rule = ChannelVisitRule::DATA_EDITABLE |
                                        ChannelVisitRule::DATACHANNEL;
    foreach_channel(*arena->root(), visit_rule, [&](AnimationChannel &channel) {
      BLI_assert(channel.type() == AnimationChannelType::DATA);
      DataChannel &data_channel = static_cast<DataChannel &>(channel);
      if (!visited_data.add(data_channel.source().data)) {
        return;
      }
      switch (data_channel.data_type()) {
        case DataChannelType::FCURVE:
        case DataChannelType::DRIVER: {
          FCurve *fcurve = data_channel.source().data_as<FCurve>();
          changed |= duplicate_fcurve_keys(fcurve);
          break;
        }
        case DataChannelType::GREASE_PENCIL: {
          using namespace blender::bke::greasepencil;
          const PointerRNA gp_layer_ptr = data_channel.source();
          Layer &layer = gp_layer_ptr.data_as<GreasePencilLayer>()->wrap();
          GreasePencil *grease_pencil = id_cast<GreasePencil *>(gp_layer_ptr.owner_id);
          changed |= ed::greasepencil::duplicate_selected_frames(*grease_pencil, layer);
          break;
        }
        case DataChannelType::SENTINEL:
          break;
      }
    });
    return changed;
  }

  bAnimContext ac;

  /* get editor data */
  if (ANIM_animdata_get_context(&C, &ac) == 0) {
    return false;
  }
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  eAnimFilter_Flags filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE |
                              ANIMFILTER_FOREDIT | ANIMFILTER_NODUPLIS);
  ANIM_animdata_filter(&ac, &anim_data, filter, ac.data, eAnimCont_Types(ac.datatype));

  /* loop through filtered data and delete selected keys */
  for (bAnimListElem &ale : anim_data) {
    if (ELEM(ale.type, ANIMTYPE_FCURVE, ANIMTYPE_NLACURVE)) {
      changed |= duplicate_fcurve_keys(static_cast<FCurve *>(ale.key_data));
    }
    else if (ale.type == ANIMTYPE_GPLAYER) {
      ED_gpencil_layer_frames_duplicate(static_cast<bGPDlayer *>(ale.data));
      changed |= ED_gpencil_layer_frame_select_check(static_cast<bGPDlayer *>(ale.data));
    }
    else if (ale.type == ANIMTYPE_GREASE_PENCIL_LAYER) {
      changed |= ed::greasepencil::duplicate_selected_frames(
          *reinterpret_cast<GreasePencil *>(ale.id),
          static_cast<GreasePencilLayer *>(ale.data)->wrap());
    }
    else if (ale.type == ANIMTYPE_MASKLAYER) {
      changed |= ED_masklayer_frames_duplicate(ac.bmain, static_cast<MaskLayer *>(ale.data));
    }
    else {
      BLI_assert(0);
    }

    ale.update |= ANIM_UPDATE_DEFAULT;
  }

  ANIM_animdata_update(&ac, &anim_data);
  ANIM_animdata_freelist(&anim_data);

  return changed;
}

/* ------------------- */

static wmOperatorStatus actkeys_duplicate_exec(bContext *C, wmOperator * /*op*/)
{

  /* duplicate keyframes */
  if (!duplicate_action_keys(*C)) {
    return OPERATOR_CANCELLED;
  }

  /* set notifier that keyframes have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_ADDED, nullptr);

  return OPERATOR_FINISHED;
}

void ACTION_OT_duplicate(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Duplicate Keyframes";
  ot->idname = "ACTION_OT_duplicate";
  ot->description = "Make a copy of all selected keyframes";

  /* API callbacks. */
  ot->exec = actkeys_duplicate_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Keyframes: Delete Operator
 * \{ */

static bool delete_selected_keys(ed::animfilter::DataChannel &data_channel)
{
  using namespace ed::animfilter;
  bool changed = false;
  switch (data_channel.data_type()) {
    case DataChannelType::DRIVER:
    case DataChannelType::FCURVE: {
      FCurve *fcurve = data_channel.source().data_as<FCurve>();
      changed = BKE_fcurve_delete_keys_selected(*fcurve);
      if (changed) {
        BKE_fcurve_handles_recalc(*fcurve);
      }
      break;
    }
    case DataChannelType::GREASE_PENCIL: {
      using namespace blender::bke::greasepencil;
      const ChannelTag *id_tag = data_channel.tags().first_by_type(ChannelTagType::ANIMATED_ID);
      if (!id_tag) {
        BLI_assert_unreachable();
        break;
      }
      Layer &layer = data_channel.source().data_as<GreasePencilLayer>()->wrap();
      GreasePencil *grease_pencil = id_cast<GreasePencil *>(id_tag->source_data().owner_id);
      changed = ed::greasepencil::remove_all_selected_frames(*grease_pencil, layer);
      if (changed) {
        DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
      }
      break;
    }
    case DataChannelType::SENTINEL:
      break;
  }
  return changed;
}

static bool delete_action_keys(bContext &C)
{
  bool changed_final = false;
  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(C);

    /* We want to visit all data channels here even if collapsed. Any channel selection will bubble
     * up to the summary so it will be visible to the user. */
    const ChannelVisitRule visit_rule = ChannelVisitRule::DATACHANNEL |
                                        ChannelVisitRule::DATA_EDITABLE;
    Vector<DataChannel *> modified_channels;
    foreach_channel(arena, visit_rule, [&](AnimationChannel &channel) {
      BLI_assert(channel.type() == AnimationChannelType::DATA);
      DataChannel &data_channel = static_cast<DataChannel &>(channel);
      if (!delete_selected_keys(data_channel)) {
        return;
      }
      modified_channels.append(&data_channel);
      changed_final = true;
      tag_id_for_update(channel);
    });

    /* Cleanup stage for empty FCurves. */
    Set<void *> deleted_data;
    for (DataChannel *data_channel : modified_channels) {
      switch (data_channel->data_type()) {
        case DataChannelType::DRIVER:
        case DataChannelType::FCURVE: {
          FCurve *fcurve = data_channel->source().data_as<FCurve>();
          if (deleted_data.contains(fcurve)) {
            break;
          }
          if (BKE_fcurve_is_empty(fcurve)) {
            ed::animfilter::delete_datachannel_source(*data_channel, deleted_data);
          }
          break;
        }

        case DataChannelType::GREASE_PENCIL:
        case DataChannelType::SENTINEL:
          break;
      }
    }
  }
  else {
    bAnimContext ac;

    /* get editor data */
    if (ANIM_animdata_get_context(&C, &ac) == 0) {
      return false;
    }
    ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
    eAnimFilter_Flags filter;

    /* filter data */
    filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_FOREDIT |
              ANIMFILTER_NODUPLIS);
    ANIM_animdata_filter(&ac, &anim_data, filter, ac.data, eAnimCont_Types(ac.datatype));

    /* loop through filtered data and delete selected keys */
    for (bAnimListElem &ale : anim_data) {
      bool changed = false;

      if (ale.type == ANIMTYPE_GPLAYER) {
        changed = ED_gpencil_layer_frames_delete(static_cast<bGPDlayer *>(ale.data));
      }
      else if (ale.type == ANIMTYPE_GREASE_PENCIL_LAYER) {
        GreasePencil *grease_pencil = reinterpret_cast<GreasePencil *>(ale.id);
        changed = ed::greasepencil::remove_all_selected_frames(
            *grease_pencil, static_cast<GreasePencilLayer *>(ale.data)->wrap());

        if (changed) {
          DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
        }
      }
      else if (ale.type == ANIMTYPE_MASKLAYER) {
        changed = ED_masklayer_frames_delete(ac.bmain, static_cast<MaskLayer *>(ale.data));
      }
      else {
        FCurve *fcu = static_cast<FCurve *>(ale.key_data);
        if (fcu) {
          changed = BKE_fcurve_delete_keys_selected(*fcu);
        }

        if (changed && BKE_fcurve_is_empty(fcu)) {
          ED_anim_ale_fcurve_delete(ac, ale);
          ale.key_data = nullptr;
        }
      }

      if (changed) {
        ale.update |= ANIM_UPDATE_DEFAULT;
        changed_final = true;
      }
    }

    ANIM_animdata_update(&ac, &anim_data);
    ANIM_animdata_freelist(&anim_data);
  }

  return changed_final;
}

/* ------------------- */

static wmOperatorStatus actkeys_delete_exec(bContext *C, wmOperator * /*op*/)
{

  /* delete keyframes */
  if (!delete_action_keys(*C)) {
    return OPERATOR_CANCELLED;
  }

  /* set notifier that keyframes have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_REMOVED, nullptr);

  return OPERATOR_FINISHED;
}

static wmOperatorStatus actkeys_delete_invoke(bContext *C,
                                              wmOperator *op,
                                              const wmEvent * /*event*/)
{
  if (RNA_boolean_get(op->ptr, "confirm")) {
    return WM_operator_confirm_ex(C,
                                  op,
                                  IFACE_("Delete selected keyframes?"),
                                  nullptr,
                                  IFACE_("Delete"),
                                  ui::AlertIcon::None,
                                  false);
  }
  return actkeys_delete_exec(C, op);
}

void ACTION_OT_delete(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Delete Keyframes";
  ot->idname = "ACTION_OT_delete";
  ot->description = "Remove all selected keyframes";

  /* API callbacks. */
  ot->invoke = actkeys_delete_invoke;
  ot->exec = actkeys_delete_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
  WM_operator_properties_confirm_or_exec(ot);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Keyframes: Clean Operator
 * \{ */

static void clean_action_keys(bContext &C, const float thresh, const bool clean_chan)
{
  const bool only_selected_keys = !clean_chan;
  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(C);
    if (!arena.has_value() || !arena->root()) {
      return;
    }
    ChannelVisitRule visit_rule = ChannelVisitRule::DATA_EDITABLE | ChannelVisitRule::DATACHANNEL;
    if (clean_chan) {
      visit_rule |= ChannelVisitRule::SELECTED | ChannelVisitRule::VISIBLE;
    }
    Vector<std::pair<ID *, FCurve *>> fcurves_to_remove;
    foreach_channel(*arena->root(), visit_rule, [&](AnimationChannel &channel) {
      BLI_assert(channel.type() == AnimationChannelType::DATA);
      DataChannel &data_channel = static_cast<DataChannel &>(channel);
      if (!ELEM(data_channel.data_type(), DataChannelType::FCURVE, DataChannelType::DRIVER)) {
        return;
      }
      FCurve *fcurve = data_channel.source().data_as<FCurve>();
      clean_fcurve(fcurve, thresh, clean_chan, only_selected_keys);
      tag_id_for_update(channel);
      BKE_fcurve_handles_recalc(*fcurve);
      ID *id = data_channel.tags().data_of_first_tag<ID>(ChannelTagType::ANIMATED_ID);
      if (clean_chan && id) {
        fcurves_to_remove.append({id, fcurve});
      }
    });
    Set<FCurve *> visited_fcurves;
    for (std::pair<ID *, FCurve *> fcurve_data : fcurves_to_remove) {
      if (visited_fcurves.add(fcurve_data.second)) {
        delete_non_contributing_fcurves(*fcurve_data.first, *fcurve_data.second);
      }
    }
    return;
  }

  bAnimContext ac;
  /* get editor data */
  if (ANIM_animdata_get_context(&C, &ac) == 0) {
    return;
  }

  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  eAnimFilter_Flags filter;

  /* filter data */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_FOREDIT |
            ANIMFILTER_FCURVESONLY | ANIMFILTER_NODUPLIS);

  if (clean_chan) {
    filter |= ANIMFILTER_SEL;
  }

  ANIM_animdata_filter(&ac, &anim_data, filter, ac.data, eAnimCont_Types(ac.datatype));

  /* loop through filtered data and clean curves */
  for (bAnimListElem &ale : anim_data) {
    FCurve *fcu = static_cast<FCurve *>(ale.key_data);
    clean_fcurve(fcu, thresh, clean_chan, only_selected_keys);
    if (clean_chan && ale.id) {
      if (delete_non_contributing_fcurves(*ale.id, *fcu)) {
        ale.key_data = nullptr;
      }
    }

    ale.update |= ANIM_UPDATE_DEFAULT;
  }

  ANIM_animdata_update(&ac, &anim_data);
  ANIM_animdata_freelist(&anim_data);
}

/* ------------------- */

static wmOperatorStatus actkeys_clean_exec(bContext *C, wmOperator *op)
{
  SpaceAction *space_action = CTX_wm_space_action(C);
  if (space_action && ELEM(space_action->mode, SACTCONT_GPENCIL, SACTCONT_MASK)) {
    BKE_report(op->reports, RPT_ERROR, "Not implemented");
    return OPERATOR_PASS_THROUGH;
  }

  /* get cleaning threshold */
  const float thresh = RNA_float_get(op->ptr, "threshold");
  const bool clean_chan = RNA_boolean_get(op->ptr, "channels");

  /* clean keyframes */
  clean_action_keys(*C, thresh, clean_chan);

  /* set notifier that keyframes have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_EDITED, nullptr);

  return OPERATOR_FINISHED;
}

static std::string actkeys_clean_get_description(bContext * /*C*/,
                                                 wmOperatorType * /*ot*/,
                                                 PointerRNA *ptr)
{
  /* Custom description based on the 'channels' property */
  if (RNA_boolean_get(ptr, "channels")) {
    return TIP_("Simplify F-Curves and remove empty or redundant channels.");
  }

  /* Use the default description in the other case. */
  return "";
}

void ACTION_OT_clean(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Clean Keyframes";
  ot->idname = "ACTION_OT_clean";
  ot->description = "Simplify F-Curves by removing closely spaced keyframes";

  /* API callbacks. */
  // ot->invoke =  /* XXX we need that number popup for this! */
  ot->get_description = actkeys_clean_get_description;
  ot->exec = actkeys_clean_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* properties */
  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_float("threshold")
                 .label("Threshold")
                 .default_value(0.001f)
                 .range(0.0f, FLT_MAX)
                 .soft_range(0.0f, 1000.0f)
                 .step(1);
  srna.add_bool("channels").label("Channels");
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Keyframes: Bake Keys Operator
 * \{ */

/* Evaluates the curves between each selected keyframe on each frame, and keys the value. */
static void bake_action_keys(bAnimContext *ac)
{
  /* XXX-OLD-ANIMFILTER-XXX */
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  eAnimFilter_Flags filter;

  /* filter data */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_FOREDIT |
            ANIMFILTER_FCURVESONLY | ANIMFILTER_NODUPLIS);
  ANIM_animdata_filter(ac, &anim_data, filter, ac->data, eAnimCont_Types(ac->datatype));

  /* Loop through filtered data and add keys between selected keyframes on every frame. */
  for (bAnimListElem &ale : anim_data) {
    animrig::bake_fcurve_segments(static_cast<FCurve *>(ale.key_data));

    ale.update |= ANIM_UPDATE_DEPS;
  }

  ANIM_animdata_update(ac, &anim_data);
  ANIM_animdata_freelist(&anim_data);
}

/* ------------------- */

static wmOperatorStatus actkeys_bake_exec(bContext *C, wmOperator *op)
{
  SpaceAction *space_action = CTX_wm_space_action(C);
  if (space_action && ELEM(space_action->mode, SACTCONT_GPENCIL, SACTCONT_MASK)) {
    BKE_report(op->reports, RPT_ERROR, "Not implemented");
    return OPERATOR_PASS_THROUGH;
  }

  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
    if (!arena.has_value() || !arena->root()) {
      return OPERATOR_CANCELLED;
    }
    ChannelVisitRule visit_rule = ChannelVisitRule::DATA_EDITABLE | ChannelVisitRule::DATACHANNEL;
    foreach_channel(arena, visit_rule, [](AnimationChannel &channel) {
      BLI_assert(channel.type() == AnimationChannelType::DATA);
      DataChannel &data_channel = static_cast<DataChannel &>(channel);
      if (!ELEM(data_channel.data_type(), DataChannelType::FCURVE, DataChannelType::DRIVER)) {
        return;
      }
      FCurve *fcurve = data_channel.source().data_as<FCurve>();
      animrig::bake_fcurve_segments(fcurve);
      tag_id_for_update(channel);
      BKE_fcurve_handles_recalc(*fcurve);
    });
  }
  else {
    bAnimContext ac;

    /* get editor data */
    if (ANIM_animdata_get_context(C, &ac) == 0) {
      return OPERATOR_CANCELLED;
    }
    /* sample keyframes */
    bake_action_keys(&ac);
  }

  /* set notifier that keyframes have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_EDITED, nullptr);

  return OPERATOR_FINISHED;
}

void ACTION_OT_bake_keys(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Bake Keyframes";
  ot->idname = "ACTION_OT_bake_keys";
  ot->description = "Add keyframes on every frame between the selected keyframes";

  /* API callbacks. */
  ot->exec = actkeys_bake_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Settings: Set Extrapolation-Type Operator
 * \{ */

/* defines for make/clear cyclic extrapolation tools */
#define MAKE_CYCLIC_EXPO -1
#define CLEAR_CYCLIC_EXPO -2

/* defines for set extrapolation-type for selected keyframes tool */
static const EnumPropertyItem prop_actkeys_expo_types[] = {
    {FCURVE_EXTRAPOLATE_CONSTANT,
     "CONSTANT",
     0,
     "Constant Extrapolation",
     "Values on endpoint keyframes are held"},
    {FCURVE_EXTRAPOLATE_LINEAR,
     "LINEAR",
     0,
     "Linear Extrapolation",
     "Straight-line slope of end segments are extended past the endpoint keyframes"},

    {MAKE_CYCLIC_EXPO,
     "MAKE_CYCLIC",
     0,
     "Make Cyclic (F-Modifier)",
     "Add Cycles F-Modifier if one does not exist already"},
    {CLEAR_CYCLIC_EXPO,
     "CLEAR_CYCLIC",
     0,
     "Clear Cyclic (F-Modifier)",
     "Remove Cycles F-Modifier if not needed anymore"},
};

/* this function is responsible for setting extrapolation mode for keyframes */
static void setexpo_action_keys(bAnimContext *ac, short mode)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  eAnimFilter_Flags filter;

  /* filter data */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_FOREDIT |
            ANIMFILTER_SEL | ANIMFILTER_FCURVESONLY | ANIMFILTER_NODUPLIS);
  ANIM_animdata_filter(ac, &anim_data, filter, ac->data, eAnimCont_Types(ac->datatype));

  /* loop through setting mode per F-Curve */
  for (bAnimListElem &ale : anim_data) {
    FCurve *fcu = static_cast<FCurve *>(ale.data);

    if (mode >= 0) {
      /* just set mode setting */
      fcu->extend = eFCurve_Extend(mode);
    }
    else {
      /* shortcuts for managing Cycles F-Modifiers to make it easier to toggle cyclic animation
       * without having to go through FModifier UI in Graph Editor to do so
       */
      if (mode == MAKE_CYCLIC_EXPO) {
        /* only add if one doesn't exist */
        if (list_has_suitable_fmodifier(&fcu->modifiers, FMODIFIER_TYPE_CYCLES, -1) == 0) {
          /* TODO: add some more preset versions which set different extrapolation options? */
          add_fmodifier(&fcu->modifiers, FMODIFIER_TYPE_CYCLES, fcu);
        }
      }
      else if (mode == CLEAR_CYCLIC_EXPO) {
        /* remove all the modifiers fitting this description */
        FModifier *fcm, *fcn = nullptr;

        for (fcm = fcu->modifiers.first(); fcm; fcm = fcn) {
          fcn = fcm->next;

          if (fcm->type == FMODIFIER_TYPE_CYCLES) {
            remove_fmodifier(&fcu->modifiers, fcm);
          }
        }
      }
    }

    ale.update |= ANIM_UPDATE_DEFAULT;
  }

  ANIM_animdata_update(ac, &anim_data);
  ANIM_animdata_freelist(&anim_data);
}

/* ------------------- */

static wmOperatorStatus actkeys_expo_exec(bContext *C, wmOperator *op)
{
  bAnimContext ac;
  short mode;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  if (ELEM(ac.datatype, ANIMCONT_GPENCIL, ANIMCONT_MASK)) {
    BKE_report(op->reports, RPT_ERROR, "Not implemented");
    return OPERATOR_PASS_THROUGH;
  }

  /* get handle setting mode */
  mode = RNA_enum_get(op->ptr, "type");

  /* set handle type */
  setexpo_action_keys(&ac, mode);

  /* set notifier that keyframe properties have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME_PROP, nullptr);

  return OPERATOR_FINISHED;
}

void ACTION_OT_extrapolation_type(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Set F-Curve Extrapolation";
  ot->idname = "ACTION_OT_extrapolation_type";
  ot->description = "Set extrapolation mode for selected F-Curves";

  /* API callbacks. */
  ot->invoke = WM_menu_invoke;
  ot->exec = actkeys_expo_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* id-props */
  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_enum("type").label("Type").items(prop_actkeys_expo_types);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Settings: Set Interpolation-Type Operator
 * \{ */

static wmOperatorStatus actkeys_ipo_exec(bContext *C, wmOperator *op)
{
  bAnimContext ac;
  short mode;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  if (ELEM(ac.datatype, ANIMCONT_GPENCIL, ANIMCONT_MASK)) {
    BKE_report(op->reports, RPT_ERROR, "Not implemented");
    return OPERATOR_PASS_THROUGH;
  }

  /* get handle setting mode */
  mode = RNA_enum_get(op->ptr, "type");

  /* set handle type */
  ANIM_animdata_keyframe_callback(&ac,
                                  (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE |
                                   ANIMFILTER_FOREDIT | ANIMFILTER_NODUPLIS |
                                   ANIMFILTER_FCURVESONLY),
                                  ANIM_editkeyframes_ipo(mode));

  /* set notifier that keyframe properties have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME_PROP, nullptr);

  return OPERATOR_FINISHED;
}

void ACTION_OT_interpolation_type(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Set Keyframe Interpolation";
  ot->idname = "ACTION_OT_interpolation_type";
  ot->description =
      "Set interpolation mode for the F-Curve segments starting from the selected keyframes";

  /* API callbacks. */
  ot->invoke = WM_menu_invoke;
  ot->exec = actkeys_ipo_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* id-props */
  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_enum("type")
                 .label("Type")
                 .items(rna_enum_beztriple_interpolation_mode_items)
                 .translation_context(BLT_I18NCONTEXT_ID_ACTION);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Settings: Set Easing Operator
 * \{ */

static wmOperatorStatus actkeys_easing_exec(bContext *C, wmOperator *op)
{
  bAnimContext ac;
  short mode;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  /* get handle setting mode */
  mode = RNA_enum_get(op->ptr, "type");

  /* set handle type */
  ANIM_animdata_keyframe_callback(&ac,
                                  (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE |
                                   ANIMFILTER_FOREDIT | ANIMFILTER_NODUPLIS |
                                   ANIMFILTER_FCURVESONLY),
                                  ANIM_editkeyframes_easing(mode));

  /* set notifier that keyframe properties have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME_PROP, nullptr);

  return OPERATOR_FINISHED;
}

void ACTION_OT_easing_type(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Set Keyframe Easing Type";
  ot->idname = "ACTION_OT_easing_type";
  ot->description =
      "Set easing type for the F-Curve segments starting from the selected keyframes";

  /* API callbacks. */
  ot->invoke = WM_menu_invoke;
  ot->exec = actkeys_easing_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* id-props */
  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_enum("type").label("Type").items(
      rna_enum_beztriple_interpolation_easing_items);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Settings: Set Handle-Type Operator
 * \{ */

/* this function is responsible for setting handle-type of selected keyframes */
static void sethandles_action_keys(bAnimContext *ac, short mode)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  eAnimFilter_Flags filter;

  KeyframeEditFunc edit_cb = ANIM_editkeyframes_handles(mode);
  KeyframeEditFunc sel_cb = ANIM_editkeyframes_ok(BEZT_OK_SELECTED);

  /* filter data */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_FOREDIT |
            ANIMFILTER_FCURVESONLY | ANIMFILTER_NODUPLIS);
  ANIM_animdata_filter(ac, &anim_data, filter, ac->data, eAnimCont_Types(ac->datatype));

  /* Loop through setting flags for handles
   * NOTE: we do not supply KeyframeEditData to the looper yet.
   * Currently that's not necessary here.
   */
  for (bAnimListElem &ale : anim_data) {
    FCurve *fcu = static_cast<FCurve *>(ale.key_data);

    /* any selected keyframes for editing? */
    if (ANIM_fcurve_keyframes_loop(nullptr, fcu, nullptr, sel_cb, nullptr)) {
      /* change type of selected handles */
      ANIM_fcurve_keyframes_loop(nullptr, fcu, nullptr, edit_cb, BKE_fcurve_handles_recalc);

      ale.update |= ANIM_UPDATE_DEFAULT;
    }
  }

  ANIM_animdata_update(ac, &anim_data);
  ANIM_animdata_freelist(&anim_data);
}

/* ------------------- */

static wmOperatorStatus actkeys_handletype_exec(bContext *C, wmOperator *op)
{
  bAnimContext ac;
  short mode;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  if (ELEM(ac.datatype, ANIMCONT_GPENCIL, ANIMCONT_MASK)) {
    BKE_report(op->reports, RPT_ERROR, "Not implemented");
    return OPERATOR_PASS_THROUGH;
  }

  /* get handle setting mode */
  mode = RNA_enum_get(op->ptr, "type");

  /* set handle type */
  sethandles_action_keys(&ac, mode);

  /* set notifier that keyframe properties have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME_PROP, nullptr);

  return OPERATOR_FINISHED;
}

void ACTION_OT_handle_type(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Set Keyframe Handle Type";
  ot->idname = "ACTION_OT_handle_type";
  ot->description = "Set type of handle for selected keyframes";

  /* API callbacks. */
  ot->invoke = WM_menu_invoke;
  ot->exec = actkeys_handletype_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* id-props */
  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_enum("type").label("Type").items(rna_enum_keyframe_handle_type_items);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Settings: Set Keyframe-Type Operator
 * \{ */

/* this function is responsible for setting keyframe type for keyframes */
static void setkeytype_action_keys(bAnimContext *ac, eBezTriple_KeyframeType mode)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  eAnimFilter_Flags filter;
  KeyframeEditFunc set_cb = ANIM_editkeyframes_keytype(mode);

  /* filter data */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_FOREDIT |
            ANIMFILTER_NODUPLIS);
  ANIM_animdata_filter(ac, &anim_data, filter, ac->data, eAnimCont_Types(ac->datatype));

  /* Loop through setting BezTriple interpolation
   * NOTE: we do not supply KeyframeEditData to the looper yet.
   * Currently that's not necessary here.
   */
  for (bAnimListElem &ale : anim_data) {
    switch (ale.type) {
      case ANIMTYPE_GPLAYER:
        ED_gpencil_layer_frames_keytype_set(static_cast<bGPDlayer *>(ale.data), mode);
        ale.update |= ANIM_UPDATE_DEPS;
        break;

      case ANIMTYPE_GREASE_PENCIL_LAYER:
        ed::greasepencil::set_selected_frames_type(
            static_cast<GreasePencilLayer *>(ale.data)->wrap(), mode);
        ale.update |= ANIM_UPDATE_DEPS;
        break;

      case ANIMTYPE_FCURVE:
      case ANIMTYPE_NLACURVE:
        ANIM_fcurve_keyframes_loop(
            nullptr, static_cast<FCurve *>(ale.key_data), nullptr, set_cb, nullptr);
        ale.update |= ANIM_UPDATE_DEPS | ANIM_UPDATE_HANDLES;
        break;

      default:
        BLI_assert_msg(false, "Keytype cannot be set into this animation type.");
    }
  }

  ANIM_animdata_update(ac, &anim_data);
  ANIM_animdata_freelist(&anim_data);
}

/* ------------------- */

static wmOperatorStatus actkeys_keytype_exec(bContext *C, wmOperator *op)
{
  bAnimContext ac;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  if (ac.datatype == ANIMCONT_MASK) {
    BKE_report(op->reports, RPT_ERROR, "Not implemented for Masks");
    return OPERATOR_PASS_THROUGH;
  }

  const int mode = RNA_enum_get(op->ptr, "type");
  setkeytype_action_keys(&ac, eBezTriple_KeyframeType(mode));

  /* set notifier that keyframe properties have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME_PROP, nullptr);

  return OPERATOR_FINISHED;
}

void ACTION_OT_keyframe_type(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Set Keyframe Type";
  ot->idname = "ACTION_OT_keyframe_type";
  ot->description = "Set type of keyframe for the selected keyframes";

  /* API callbacks. */
  ot->invoke = WM_menu_invoke;
  ot->exec = actkeys_keytype_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* id-props */
  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_enum("type").label("Type").items(rna_enum_beztriple_keyframe_type_items);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Transform: Jump to Selected Frames Operator
 * \{ */

static bool actkeys_framejump_poll(bContext *C)
{
  /* prevent changes during render */
  if (G.is_rendering) {
    return false;
  }

  return ED_operator_action_active(C);
}

/* snap current-frame indicator to 'average time' of selected keyframe */
static wmOperatorStatus actkeys_framejump_exec(bContext *C, wmOperator * /*op*/)
{
  bAnimContext ac;
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  eAnimFilter_Flags filter;
  KeyframeEditData ked{};

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  /* init edit data */
  /* loop over action data, averaging values */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_NODUPLIS);
  ANIM_animdata_filter(&ac, &anim_data, filter, ac.data, eAnimCont_Types(ac.datatype));

  for (bAnimListElem &ale : anim_data) {
    switch (ale.datatype) {
      case ALE_GPFRAME: {
        bGPDlayer *gpl = static_cast<bGPDlayer *>(ale.data);

        for (bGPDframe &gpf : gpl->frames) {
          /* only if selected */
          if (!(gpf.flag & GP_FRAME_SELECT)) {
            continue;
          }
          /* store average time in float 1 (only do rounding at last step) */
          ked.f1 += gpf.framenum;

          /* increment number of items */
          ked.i1++;
        }
        break;
      }

      case ALE_GREASE_PENCIL_CEL: {
        using namespace blender::bke::greasepencil;
        const Layer &layer = *static_cast<Layer *>(ale.data);
        for (auto [frame_number, frame] : layer.frames().items()) {
          if (!frame.is_selected()) {
            continue;
          }
          ked.f1 += frame_number;
          ked.i1++;
        }
        break;
      }

      case ALE_FCURVE: {
        FCurve *fcurve = static_cast<FCurve *>(ale.key_data);
        ANIM_nla_mapping_apply_if_needed_fcurve(&ale, fcurve, false, true);
        ANIM_fcurve_keyframes_loop(&ked, fcurve, nullptr, bezt_calc_average, nullptr);
        ANIM_nla_mapping_apply_if_needed_fcurve(&ale, fcurve, true, true);
        break;
      }

      default:
        BLI_assert_msg(false, "Cannot jump to keyframe into this animation type.");
    }
  }

  ANIM_animdata_freelist(&anim_data);

  /* set the new current frame value, based on the average time */
  if (ked.i1) {
    Scene *scene = ac.scene;
    scene->r.cfra = round_fl_to_int(ked.f1 / ked.i1);
    scene->r.subframe = 0.0f;
  }

  /* set notifier that things have changed */
  WM_event_add_notifier(C, NC_SCENE | ND_FRAME, ac.scene);

  return OPERATOR_FINISHED;
}

void ACTION_OT_frame_jump(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Jump to Keyframes";
  ot->idname = "ACTION_OT_frame_jump";
  ot->description = "Set the current frame to the average frame value of selected keyframes";

  /* API callbacks. */
  ot->exec = actkeys_framejump_exec;
  ot->poll = actkeys_framejump_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Transform: Snap Keyframes Operator
 * \{ */

/* defines for snap keyframes tool */
static const EnumPropertyItem prop_actkeys_snap_types[] = {
    {ACTKEYS_SNAP_CFRA,
     "CFRA",
     0,
     "Selection to Current Frame",
     "Snap selected keyframes to the current frame"},
    {ACTKEYS_SNAP_NEAREST_FRAME,
     "NEAREST_FRAME",
     0,
     "Selection to Nearest Frame",
     "Snap selected keyframes to the nearest (whole) frame "
     "(use to fix accidental subframe offsets)"},
    {ACTKEYS_SNAP_NEAREST_SECOND,
     "NEAREST_SECOND",
     0,
     "Selection to Nearest Second",
     "Snap selected keyframes to the nearest second"},
    {ACTKEYS_SNAP_NEAREST_MARKER,
     "NEAREST_MARKER",
     0,
     "Selection to Nearest Marker",
     "Snap selected keyframes to the nearest marker"},
};

/* this function is responsible for snapping keyframes to frame-times */
static void snap_action_keys(bAnimContext *ac, short mode)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  eAnimFilter_Flags filter;

  KeyframeEditData ked{};
  KeyframeEditFunc edit_cb;

  /* filter data */
  if (ELEM(ac->datatype, ANIMCONT_GPENCIL, ANIMCONT_MASK)) {
    filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_FOREDIT);
  }
  else {
    filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_FOREDIT |
              ANIMFILTER_NODUPLIS);
  }
  ANIM_animdata_filter(ac, &anim_data, filter, ac->data, eAnimCont_Types(ac->datatype));

  /* get beztriple editing callbacks */
  edit_cb = ANIM_editkeyframes_snap(mode);

  ked.scene = ac->scene;
  if (mode == ACTKEYS_SNAP_NEAREST_MARKER) {
    ked.time_marker_list.first_ = (ac->markers) ? ac->markers->first_ : nullptr;
    ked.time_marker_list.last_ = (ac->markers) ? ac->markers->last() : nullptr;
  }

  /* snap keyframes */
  for (bAnimListElem &ale : anim_data) {
    if (ale.type == ANIMTYPE_GPLAYER) {
      ED_gpencil_layer_snap_frames(static_cast<bGPDlayer *>(ale.data), ac->scene, mode);
    }
    else if (ale.type == ANIMTYPE_GREASE_PENCIL_LAYER) {
      GreasePencil *grease_pencil = reinterpret_cast<GreasePencil *>(ale.id);
      GreasePencilLayer *layer = static_cast<GreasePencilLayer *>(ale.data);

      const bool changed = ed::greasepencil::snap_selected_frames(
          *grease_pencil, layer->wrap(), *(ac->scene), static_cast<eEditKeyframes_Snap>(mode));

      if (changed) {
        DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
      }
    }
    else if (ale.type == ANIMTYPE_MASKLAYER) {
      ED_masklayer_snap_frames(static_cast<MaskLayer *>(ale.data), ac->scene, mode);
    }
    else {
      FCurve *fcurve = static_cast<FCurve *>(ale.key_data);
      ANIM_nla_mapping_apply_if_needed_fcurve(&ale, fcurve, false, false);
      ANIM_fcurve_keyframes_loop(&ked, fcurve, nullptr, edit_cb, BKE_fcurve_handles_recalc);
      BKE_fcurve_merge_duplicate_keys(
          fcurve, SELECT, false); /* only use handles in graph editor */
      ANIM_nla_mapping_apply_if_needed_fcurve(&ale, fcurve, true, false);
    }

    ale.update |= ANIM_UPDATE_DEFAULT;
  }

  ANIM_animdata_update(ac, &anim_data);
  ANIM_animdata_freelist(&anim_data);
}

/* ------------------- */

static wmOperatorStatus actkeys_snap_exec(bContext *C, wmOperator *op)
{
  /* This could be refactored to just be eEditKeyframes_Snap. */
  const eActKeys_Snap_Mode mode = RNA_enum_get<eActKeys_Snap_Mode>(op->ptr, "type");

  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
    if (!arena.has_value() || !arena->root()) {
      return OPERATOR_CANCELLED;
    }
    KeyframeEditData ked{};
    KeyframeEditFunc edit_cb = ANIM_editkeyframes_snap(mode);
    ked.scene = CTX_data_scene(C);
    if (mode == ACTKEYS_SNAP_NEAREST_MARKER) {
      ListBaseT<TimeMarker> *markers = ANIM_marker_list_from_context(*C);
      ked.time_marker_list.first_ = (markers) ? markers->first_ : nullptr;
      ked.time_marker_list.last_ = (markers) ? markers->last() : nullptr;
    }
    ChannelVisitRule visit_rule = ChannelVisitRule::DATA_EDITABLE | ChannelVisitRule::DATACHANNEL;
    foreach_channel(arena, visit_rule, [&](AnimationChannel &channel) {
      BLI_assert(channel.type() == AnimationChannelType::DATA);
      DataChannel &data_channel = static_cast<DataChannel &>(channel);
      switch (data_channel.data_type()) {
        case DataChannelType::FCURVE: {
          FCurveChannel &fcurve_channel = static_cast<FCurveChannel &>(data_channel);
          ked.fcurve_to_scene_time = fcurve_channel.get_time_mapping();
          FCurve *fcurve = data_channel.source().data_as<FCurve>();
          ANIM_fcurve_keyframes_loop(&ked, fcurve, nullptr, edit_cb, BKE_fcurve_handles_recalc);
          BKE_fcurve_merge_duplicate_keys(fcurve, SELECT, /*use_handle=*/false);
          ked.fcurve_to_scene_time = {};
          break;
        }
        case DataChannelType::DRIVER: {
          FCurve *fcurve = data_channel.source().data_as<FCurve>();
          ANIM_fcurve_keyframes_loop(&ked, fcurve, nullptr, edit_cb, BKE_fcurve_handles_recalc);
          BKE_fcurve_merge_duplicate_keys(fcurve, SELECT, /*use_handle=*/false);
          break;
        }

        case DataChannelType::GREASE_PENCIL: {
          using namespace blender::bke::greasepencil;
          const PointerRNA gp_layer_ptr = data_channel.source();
          Layer &layer = gp_layer_ptr.data_as<GreasePencilLayer>()->wrap();
          GreasePencil *grease_pencil = id_cast<GreasePencil *>(gp_layer_ptr.owner_id);
          const bool changed = ed::greasepencil::snap_selected_frames(
              *grease_pencil, layer, *ked.scene, eEditKeyframes_Snap(mode));

          if (changed) {
            DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
          }
          break;
        }

        case DataChannelType::SENTINEL:
          break;
      }
    });

    WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_EDITED, nullptr);
    return OPERATOR_FINISHED;
  }

  bAnimContext ac;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  /* snap keyframes */
  snap_action_keys(&ac, mode);

  /* set notifier that keyframes have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_EDITED, nullptr);

  return OPERATOR_FINISHED;
}

void ACTION_OT_snap(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Snap Keys";
  ot->idname = "ACTION_OT_snap";
  ot->description = "Snap selected keyframes to the times specified";

  /* API callbacks. */
  ot->invoke = WM_menu_invoke;
  ot->exec = actkeys_snap_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* id-props */
  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_enum("type").label("Type").items(prop_actkeys_snap_types);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Transform: Mirror Keyframes Operator
 * \{ */

/* defines for mirror keyframes tool */
static const EnumPropertyItem prop_actkeys_mirror_types[] = {
    {ACTKEYS_MIRROR_CFRA,
     "CFRA",
     0,
     "By Times Over Current Frame",
     "Flip times of selected keyframes using the current frame as the mirror line"},
    {ACTKEYS_MIRROR_MARKER,
     "MARKER",
     0,
     "By Times Over First Selected Marker",
     "Flip times of selected keyframes using the first selected marker as the reference point"},
    RNA_ENUM_ITEM_SEPR,
    {ACTKEYS_MIRROR_XAXIS,
     "XAXIS",
     0,
     "By Values Over Zero Value",
     "Flip values of selected keyframes (i.e. negative values become positive, and vice versa)"},
};

/* this function is responsible for mirroring keyframes */
static void mirror_action_keys(bAnimContext *ac, short mode)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  eAnimFilter_Flags filter;

  KeyframeEditData ked{};
  KeyframeEditFunc edit_cb;

  /* get beztriple editing callbacks */
  edit_cb = ANIM_editkeyframes_mirror(mode);

  ked.scene = ac->scene;

  /* for 'first selected marker' mode, need to find first selected marker first! */
  /* XXX should this be made into a helper func in the API? */
  if (mode == ACTKEYS_MIRROR_MARKER) {
    TimeMarker *marker = ED_markers_get_first_selected(ac->markers);

    if (marker) {
      ked.f1 = float(marker->frame);
    }
    else {
      return;
    }
  }

  /* filter data */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_FOREDIT |
            ANIMFILTER_NODUPLIS);
  ANIM_animdata_filter(ac, &anim_data, filter, ac->data, eAnimCont_Types(ac->datatype));

  /* mirror keyframes */
  for (bAnimListElem &ale : anim_data) {
    if (ale.type == ANIMTYPE_GPLAYER) {
      ED_gpencil_layer_mirror_frames(static_cast<bGPDlayer *>(ale.data), ac->scene, mode);
    }
    else if (ale.type == ANIMTYPE_GREASE_PENCIL_LAYER) {
      GreasePencil *grease_pencil = reinterpret_cast<GreasePencil *>(ale.id);
      GreasePencilLayer *layer = static_cast<GreasePencilLayer *>(ale.data);

      const bool changed = ed::greasepencil::mirror_selected_frames(
          *grease_pencil, layer->wrap(), *(ac->scene), static_cast<eEditKeyframes_Mirror>(mode));

      if (changed) {
        DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
      }
    }
    else if (ale.type == ANIMTYPE_MASKLAYER) {
      /* TODO */
    }
    else {
      FCurve *fcurve = static_cast<FCurve *>(ale.key_data);
      ANIM_nla_mapping_apply_if_needed_fcurve(&ale, fcurve, false, false);
      ANIM_fcurve_keyframes_loop(&ked, fcurve, nullptr, edit_cb, BKE_fcurve_handles_recalc);
      ANIM_nla_mapping_apply_if_needed_fcurve(&ale, fcurve, true, false);
    }

    ale.update |= ANIM_UPDATE_DEFAULT;
  }

  ANIM_animdata_update(ac, &anim_data);
  ANIM_animdata_freelist(&anim_data);
}

/* ------------------- */

static wmOperatorStatus actkeys_mirror_exec(bContext *C, wmOperator *op)
{
  bAnimContext ac;
  short mode;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  /* get mirroring mode */
  mode = RNA_enum_get(op->ptr, "type");

  /* mirror keyframes */
  mirror_action_keys(&ac, mode);

  /* set notifier that keyframes have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_EDITED, nullptr);

  return OPERATOR_FINISHED;
}

void ACTION_OT_mirror(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Mirror Keys";
  ot->idname = "ACTION_OT_mirror";
  ot->description = "Flip selected keyframes over the selected mirror line";

  /* API callbacks. */
  ot->invoke = WM_menu_invoke;
  ot->exec = actkeys_mirror_exec;
  ot->poll = ED_operator_action_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* id-props */
  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_enum("type").label("Type").items(prop_actkeys_mirror_types);
}

/** \} */

}  // namespace blender
