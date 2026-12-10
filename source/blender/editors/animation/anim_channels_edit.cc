/* SPDX-FileCopyrightText: 2009 Blender Authors, Joshua Leung. All rights reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edanimation
 */

#include <algorithm>
#include <cstdio>
#include <functional>

#include "MEM_guardedalloc.h"

#include "BLI_listbase.hh"
#include "BLI_math_base_c.hh"
#include "BLI_span.hh"
#include "BLI_string_utf8.hh"
#include "BLI_utildefines.hh"

#include "DNA_anim_types.h"
#include "DNA_gpencil_legacy_types.h"
#include "DNA_key_types.h"
#include "DNA_mask_types.h"
#include "DNA_object_types.h"
#include "DNA_scene_types.h"

#include "RNA_access.hh"
#include "RNA_define.hh"
#include "RNA_path.hh"

#include "BKE_action.hh"
#include "BKE_anim_data.hh"
#include "BKE_annotations.h"
#include "BKE_context.hh"
#include "BKE_fcurve.hh"
#include "BKE_global.hh"
#include "BKE_grease_pencil.hh"
#include "BKE_layer.hh"
#include "BKE_lib_id.hh"
#include "BKE_library.hh"
#include "BKE_mask.hh"
#include "BKE_nla.hh"
#include "BKE_report.hh"
#include "BKE_scene.hh"
#include "BKE_screen.hh"

#include "ANIM_action.hh"
#include "ANIM_action_legacy.hh"

#include "DEG_depsgraph.hh"
#include "DEG_depsgraph_build.hh"

#include "UI_abstract_view.hh"
#include "UI_interface.hh"
#include "UI_view2d.hh"

#include "ED_anim_filter.hh"
#include "ED_anim_filter_iter.hh"
#include "ED_armature.hh"
#include "ED_keyframes_edit.hh" /* XXX move the select modes out of there! */
#include "ED_markers.hh"
#include "ED_object.hh"
#include "ED_screen.hh"
#include "ED_select_utils.hh"
#include "ED_space_action.hh"
#include "ED_space_graph.hh"

#include "ANIM_animdata.hh"
#include "ANIM_fcurve.hh"

#include "WM_api.hh"
#include "WM_message.hh"
#include "WM_types.hh"

#include "BLT_translation.hh"

#include "anim_filter_collect_intern.hh"

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Channel helper functions
 * \{ */

static bool get_normalized_fcurve_bounds(FCurve *fcu,
                                         SpaceLink *space_link,
                                         Scene *scene,
                                         ID *id,
                                         const bool include_handles,
                                         const float range[2],
                                         rctf *r_bounds)
{
  const bool fcu_selection_only = false;
  const bool found_bounds = BKE_fcurve_calc_bounds(
      fcu, fcu_selection_only, include_handles, range, r_bounds);

  if (!found_bounds) {
    return false;
  }

  const short mapping_flag = ANIM_get_normalization_flags(space_link);

  const UnitMapping unit_mapping = ANIM_unit_mapping_get(scene, id, fcu, mapping_flag);

  r_bounds->ymin = unit_mapping.map(r_bounds->ymin);
  r_bounds->ymax = unit_mapping.map(r_bounds->ymax);

  const float min_height = 0.01f;
  const float height = BLI_rctf_size_y(r_bounds);
  if (height < min_height) {
    r_bounds->ymin -= (min_height - height) / 2;
    r_bounds->ymax += (min_height - height) / 2;
  }

  return true;
}

static bool get_gpencil_bounds(bGPDlayer *gpl, const float range[2], rctf *r_bounds)
{
  bool found_start = false;
  int start_frame = 0;
  int end_frame = 1;
  for (bGPDframe &gpf : gpl->frames) {
    if (gpf.framenum < range[0]) {
      continue;
    }
    if (gpf.framenum > range[1]) {
      break;
    }
    if (!found_start) {
      start_frame = gpf.framenum;
      found_start = true;
    }
    end_frame = gpf.framenum;
  }
  r_bounds->xmin = start_frame;
  r_bounds->xmax = end_frame;
  r_bounds->ymin = 0;
  r_bounds->ymax = 1;

  return found_start;
}

static bool get_grease_pencil_layer_bounds(const GreasePencilLayer *gplayer,
                                           const float range[2],
                                           rctf *r_bounds)
{
  using namespace blender::bke::greasepencil;
  const Layer &layer = gplayer->wrap();

  bool found_start = false;
  int start_frame = 0;
  int end_frame = 1;

  for (const FramesMapKeyT key : layer.sorted_keys()) {
    if (key < range[0]) {
      continue;
    }
    if (key > range[1]) {
      break;
    }

    if (!found_start) {
      start_frame = key;
      found_start = true;
    }
    end_frame = key;
  }
  r_bounds->xmin = start_frame;
  r_bounds->xmax = end_frame;
  r_bounds->ymin = 0;
  r_bounds->ymax = 1;

  return found_start;
}

static bool get_channel_data_bounds(bAnimContext *ac,
                                    bAnimListElem *ale,
                                    const float range[2],
                                    const bool include_handles,
                                    rctf *r_bounds)
{
  bool found_bounds = false;
  switch (ale->datatype) {
    case ALE_GPFRAME: {
      bGPDlayer *gpl = static_cast<bGPDlayer *>(ale->data);
      found_bounds = get_gpencil_bounds(gpl, range, r_bounds);
      break;
    }
    case ALE_GREASE_PENCIL_CEL:
      found_bounds = get_grease_pencil_layer_bounds(
          static_cast<const GreasePencilLayer *>(ale->data), range, r_bounds);
      break;

    case ALE_FCURVE: {
      FCurve *fcu = static_cast<FCurve *>(ale->key_data);
      found_bounds = get_normalized_fcurve_bounds(
          fcu, ac->sl, ac->scene, ale->id, include_handles, range, r_bounds);
      if (found_bounds) {
        r_bounds->xmin = ANIM_nla_tweakedit_remap(ale, r_bounds->xmin, NLATIME_CONVERT_MAP);
        r_bounds->xmax = ANIM_nla_tweakedit_remap(ale, r_bounds->xmax, NLATIME_CONVERT_MAP);
      }
      break;
    }
    case ALE_NONE:
    case ALE_MASKLAY:
    case ALE_NLASTRIP:
    case ALE_ALL:
    case ALE_SCE:
    case ALE_OB:
    case ALE_ACT:
    case ALE_GROUP:
    case ALE_ACTION_LAYERED:
    case ALE_ACTION_SLOT:
    case ALE_GREASE_PENCIL_DATA:
    case ALE_GREASE_PENCIL_GROUP:
      return false;
  }
  return found_bounds;
}

static bool point_less_than(const ed::animfilter::KeyPoint &p, const float frame)
{
  return p.frame < frame;
}

static bool point_greater_than(const float frame, const ed::animfilter::KeyPoint &p)
{
  return frame < p.frame;
}

/**
 * The returned rect is in Scene time on the horizontal axis. The vertical axis is unit mapped and
 * with normalization applied. This is View2D space.
 */
static std::optional<rctf> get_channel_fcurve_bounds(ed::animfilter::FCurveChannel &channel,
                                                     SpaceLink *space_link,
                                                     Scene *scene,
                                                     ID *id,
                                                     std::optional<float2> range = {})
{
  FCurve *fcurve = channel.get_source<FCurve>();
  float *range_ptr = nullptr;
  if (range.has_value()) {
    range_ptr = range.value();
  }
  rctf fcurve_bounds;
  const bool found_bounds = get_normalized_fcurve_bounds(fcurve,
                                                         space_link,
                                                         scene,
                                                         id,
                                                         /* include_handles= */ false,
                                                         range_ptr,
                                                         &fcurve_bounds);
  if (found_bounds) {
    fcurve_bounds.xmin = channel.get_time_mapping().map(fcurve_bounds.xmin);
    fcurve_bounds.xmax = channel.get_time_mapping().map(fcurve_bounds.xmax);
    if (fcurve_bounds.xmax < fcurve_bounds.xmin) {
      std::swap(fcurve_bounds.xmin, fcurve_bounds.xmax);
    }
    return fcurve_bounds;
  }
  return std::nullopt;
}

/**
 * Returns the 2D bounds of the given channel. The y axis is only set for FCurves.
 * If the given channel is a SummaryChannel, all children of the summary channel are visited
 * looking for FCurves.
 * The returned rect is in View2D space.
 */
static std::optional<rctf> get_channel_data_bounds(ed::animfilter::AnimationChannel &channel,
                                                   SpaceLink *space_link,
                                                   Scene *scene,
                                                   ID *id,
                                                   std::optional<float2> range = {})
{
  using namespace ed::animfilter;

  if (channel.type() == AnimationChannelType::DATA) {
    DataChannel &data_channel = static_cast<DataChannel &>(channel);
    if (data_channel.data_type() == DataChannelType::FCURVE) {
      return get_channel_fcurve_bounds(
          static_cast<FCurveChannel &>(data_channel), space_link, scene, id, range);
    }
  }

  rctf bounds;
  Span<KeyPoint> datapoints = channel.datapoints();
  if (datapoints.size() == 0) {
    return std::nullopt;
  }
  bounds.xmin = datapoints.first().frame;
  bounds.xmax = datapoints.last().frame;

  if (range.has_value()) {
    /* Limit bounds to be datapoints in range. */
    const KeyPoint *start = std::lower_bound(
        datapoints.begin(), datapoints.end(), range->x, point_less_than);
    if (start == datapoints.end() || start->frame > range->y) {
      return std::nullopt;
    }
    bounds.xmin = start->frame;
    const KeyPoint *end = std::upper_bound(start, datapoints.end(), range->y, point_greater_than);
    if (end != datapoints.end()) {
      bounds.xmax = end->frame;
    }
  }

  if (channel.type() == AnimationChannelType::SUMMARY) {
    SummaryChannel &summary_channel = static_cast<SummaryChannel &>(channel);
    foreach_channel(summary_channel, [&](AnimationChannel &child) {
      if (child.type() == AnimationChannelType::DATA) {
        DataChannel &data_channel = static_cast<DataChannel &>(child);
        if (data_channel.data_type() == DataChannelType::FCURVE) {
          std::optional<rctf> fcurve_bounds = get_channel_fcurve_bounds(
              static_cast<FCurveChannel &>(data_channel), space_link, scene, id, range);
          if (fcurve_bounds.has_value()) {
            BLI_rctf_union(&bounds, &fcurve_bounds.value());
          }
        }
      }
    });
  }

  return bounds;
}

/* Pad the given rctf with regions that could block the view.
 * For example Markers and Time Scrubbing. */
static void add_region_padding(bContext *C, ARegion *region, rctf *bounds)
{
  BLI_rctf_scale(bounds, 1.1f);

  const float pad_top = UI_TIME_SCRUB_MARGIN_Y;
  const float pad_bottom = BLI_listbase_is_empty(ED_context_get_markers(C)) ?
                               V2D_SCROLL_HANDLE_HEIGHT :
                               UI_MARKER_MARGIN_Y;
  BLI_rctf_pad_y(bounds, region->winy, pad_bottom, pad_top);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Public Channel Selection API
 * \{ */

void ANIM_set_active_channel(bAnimContext *ac,
                             void *data,
                             eAnimCont_Types datatype,
                             eAnimFilter_Flags filter,
                             void *channel_data,
                             eAnim_ChannelType channel_type)
{
  /* TODO: extend for animdata types. */

  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  bAnimListElem *ale;

  /* try to build list of filtered items */
  ANIM_animdata_filter(ac, &anim_data, filter, data, datatype);
  if (anim_data.is_empty()) {
    return;
  }

  /* only clear the 'active' flag for the channels of the same type */
  for (ale = anim_data.first(); ale; ale = ale->next) {
    /* skip if types don't match */
    if (channel_type != ale->type) {
      continue;
    }

    /* flag to set depends on type */
    switch (ale->type) {
      case ANIMTYPE_GROUP: {
        bActionGroup *agrp = static_cast<bActionGroup *>(ale->data);

        ACHANNEL_SET_FLAG(agrp, ACHANNEL_SETFLAG_CLEAR, AGRP_ACTIVE);
        break;
      }
      case ANIMTYPE_FCURVE:
      case ANIMTYPE_NLACURVE: {
        FCurve *fcu = static_cast<FCurve *>(ale->data);

        ACHANNEL_SET_FLAG(fcu, ACHANNEL_SETFLAG_CLEAR, FCURVE_ACTIVE);
        break;
      }
      case ANIMTYPE_NLATRACK: {
        NlaTrack *nlt = static_cast<NlaTrack *>(ale->data);

        ACHANNEL_SET_FLAG(nlt, ACHANNEL_SETFLAG_CLEAR, NLATRACK_ACTIVE);
        break;
      }
      case ANIMTYPE_FILLACTD:        /* Action Expander */
      case ANIMTYPE_FILLACT_LAYERED: /* Animation Expander */
      case ANIMTYPE_DSMAT:           /* Datablock AnimData Expanders */
      case ANIMTYPE_DSLAM:
      case ANIMTYPE_DSCAM:
      case ANIMTYPE_DSCACHEFILE:
      case ANIMTYPE_DSCUR:
      case ANIMTYPE_DSSKEY:
      case ANIMTYPE_DSWOR:
      case ANIMTYPE_DSPART:
      case ANIMTYPE_DSMBALL:
      case ANIMTYPE_DSARM:
      case ANIMTYPE_DSMESH:
      case ANIMTYPE_DSTEX:
      case ANIMTYPE_DSLAT:
      case ANIMTYPE_DSLINESTYLE:
      case ANIMTYPE_DSSPK:
      case ANIMTYPE_DSGPENCIL:
      case ANIMTYPE_DSMCLIP:
      case ANIMTYPE_DSHAIR:
      case ANIMTYPE_DSPOINTCLOUD:
      case ANIMTYPE_DSVOLUME:
      case ANIMTYPE_DSLIGHTPROBE:
      case ANIMTYPE_NLAACTION: {
        /* need to verify that this data is valid for now */
        if (ale->adt) {
          ACHANNEL_SET_FLAG(ale->adt, ACHANNEL_SETFLAG_CLEAR, ADT_UI_ACTIVE);
        }
        break;
      }
      case ANIMTYPE_GPLAYER: {
        bGPDlayer *gpl = static_cast<bGPDlayer *>(ale->data);

        ACHANNEL_SET_FLAG(gpl, ACHANNEL_SETFLAG_CLEAR, GP_LAYER_ACTIVE);
        break;
      }
      case ANIMTYPE_NONE:
      case ANIMTYPE_ANIMDATA:
      case ANIMTYPE_SPECIALDATA__UNUSED:
      case ANIMTYPE_SUMMARY:
      case ANIMTYPE_SCENE:
      case ANIMTYPE_OBJECT:
      case ANIMTYPE_ACTION_SLOT:
      case ANIMTYPE_NLACONTROLS:
      case ANIMTYPE_FILLDRIVERS:
      case ANIMTYPE_DSNTREE:
      case ANIMTYPE_SHAPEKEY:
      case ANIMTYPE_GREASE_PENCIL_DATABLOCK:
      case ANIMTYPE_GREASE_PENCIL_LAYER_GROUP:
      case ANIMTYPE_GREASE_PENCIL_LAYER:
      case ANIMTYPE_MASKDATABLOCK:
      case ANIMTYPE_MASKLAYER:
      case ANIMTYPE_PALETTE:
      case ANIMTYPE_NUM_TYPES:
        break;
    }
  }

  /* set active flag */
  if (channel_data) {
    switch (channel_type) {
      case ANIMTYPE_GROUP: {
        bActionGroup *agrp = static_cast<bActionGroup *>(channel_data);
        agrp->flag |= AGRP_ACTIVE;
        break;
      }
      case ANIMTYPE_FCURVE:
      case ANIMTYPE_NLACURVE: {
        FCurve *fcu = static_cast<FCurve *>(channel_data);
        fcu->flag |= FCURVE_ACTIVE;
        break;
      }
      case ANIMTYPE_NLATRACK: {
        NlaTrack *nlt = static_cast<NlaTrack *>(channel_data);
        nlt->flag |= NLATRACK_ACTIVE;
        break;
      }
      case ANIMTYPE_ACTION_SLOT:
        /* ANIMTYPE_ACTION_SLOT is not supported by this function (because the to-be-activated
         * bAnimListElement is not passed here, only sub-fields of it), just call
         * Action::slot_active_set() directly. */
        break;
      case ANIMTYPE_FILLACTD:        /* Action Expander */
      case ANIMTYPE_FILLACT_LAYERED: /* Animation Expander */
      case ANIMTYPE_DSMAT:           /* Datablock AnimData Expanders */
      case ANIMTYPE_DSLAM:
      case ANIMTYPE_DSCAM:
      case ANIMTYPE_DSCACHEFILE:
      case ANIMTYPE_DSCUR:
      case ANIMTYPE_DSSKEY:
      case ANIMTYPE_DSWOR:
      case ANIMTYPE_DSPART:
      case ANIMTYPE_DSMBALL:
      case ANIMTYPE_DSARM:
      case ANIMTYPE_DSMESH:
      case ANIMTYPE_DSLAT:
      case ANIMTYPE_DSLINESTYLE:
      case ANIMTYPE_DSSPK:
      case ANIMTYPE_DSNTREE:
      case ANIMTYPE_DSTEX:
      case ANIMTYPE_DSGPENCIL:
      case ANIMTYPE_DSMCLIP:
      case ANIMTYPE_DSHAIR:
      case ANIMTYPE_DSPOINTCLOUD:
      case ANIMTYPE_DSVOLUME:
      case ANIMTYPE_DSLIGHTPROBE:
      case ANIMTYPE_NLAACTION: {
        /* need to verify that this data is valid for now */
        if (ale && ale->adt) {
          ale->adt->flag |= ADT_UI_ACTIVE;
        }
        break;
      }

      case ANIMTYPE_GPLAYER: {
        bGPDlayer *gpl = static_cast<bGPDlayer *>(channel_data);
        gpl->flag |= GP_LAYER_ACTIVE;
        break;
      }
      /* unhandled currently, but may be interesting */
      case ANIMTYPE_MASKLAYER:
      case ANIMTYPE_SHAPEKEY:
        break;

      /* other types */
      default:
        break;
    }
  }

  /* clean up */
  ANIM_animdata_freelist(&anim_data);
}

bool ANIM_is_active_channel(bAnimListElem *ale)
{
  switch (ale->type) {
    case ANIMTYPE_FILLACTD:        /* Action Expander */
    case ANIMTYPE_FILLACT_LAYERED: /* Animation Expander */
    case ANIMTYPE_DSMAT:           /* Datablock AnimData Expanders */
    case ANIMTYPE_DSLAM:
    case ANIMTYPE_DSCAM:
    case ANIMTYPE_DSCACHEFILE:
    case ANIMTYPE_DSCUR:
    case ANIMTYPE_DSSKEY:
    case ANIMTYPE_DSWOR:
    case ANIMTYPE_DSPART:
    case ANIMTYPE_DSMBALL:
    case ANIMTYPE_DSARM:
    case ANIMTYPE_DSMESH:
    case ANIMTYPE_DSNTREE:
    case ANIMTYPE_DSTEX:
    case ANIMTYPE_DSLAT:
    case ANIMTYPE_DSLINESTYLE:
    case ANIMTYPE_DSSPK:
    case ANIMTYPE_DSGPENCIL:
    case ANIMTYPE_DSMCLIP:
    case ANIMTYPE_DSHAIR:
    case ANIMTYPE_DSPOINTCLOUD:
    case ANIMTYPE_DSVOLUME:
    case ANIMTYPE_DSLIGHTPROBE:
    case ANIMTYPE_NLAACTION: {
      return ale->adt && (ale->adt->flag & ADT_UI_ACTIVE);
    }
    case ANIMTYPE_GROUP: {
      bActionGroup *argp = static_cast<bActionGroup *>(ale->data);
      return argp->flag & AGRP_ACTIVE;
    }
    case ANIMTYPE_FCURVE:
    case ANIMTYPE_NLACURVE: {
      FCurve *fcu = static_cast<FCurve *>(ale->data);
      return fcu->flag & FCURVE_ACTIVE;
    }
    case ANIMTYPE_GPLAYER: {
      bGPDlayer *gpl = static_cast<bGPDlayer *>(ale->data);
      return gpl->flag & GP_LAYER_ACTIVE;
    }
    case ANIMTYPE_GREASE_PENCIL_LAYER: {
      GreasePencil *grease_pencil = reinterpret_cast<GreasePencil *>(ale->id);
      return grease_pencil->is_layer_active(static_cast<bke::greasepencil::Layer *>(ale->data));
    }
    case ANIMTYPE_ACTION_SLOT: {
      animrig::Slot *slot = reinterpret_cast<animrig::Slot *>(ale->data);
      return slot->is_active();
    }
      /* These channel types do not have active flags. */
    case ANIMTYPE_NONE:
    case ANIMTYPE_ANIMDATA:
    case ANIMTYPE_SPECIALDATA__UNUSED:
    case ANIMTYPE_SUMMARY:
    case ANIMTYPE_SCENE:
    case ANIMTYPE_OBJECT:
    case ANIMTYPE_NLACONTROLS:
    case ANIMTYPE_FILLDRIVERS:
    case ANIMTYPE_SHAPEKEY:
    case ANIMTYPE_GREASE_PENCIL_DATABLOCK:
    case ANIMTYPE_GREASE_PENCIL_LAYER_GROUP:
    case ANIMTYPE_MASKDATABLOCK:
    case ANIMTYPE_MASKLAYER:
    case ANIMTYPE_NLATRACK:
    case ANIMTYPE_PALETTE:
    case ANIMTYPE_NUM_TYPES:
      break;
  }
  return false;
}

/* change_active determines whether to change the active bone of the armature when selecting pose
 * channels. It is false during range selection otherwise true. */
static void select_pchan_for_action_group(bAnimContext *ac,
                                          bActionGroup *agrp,
                                          bAnimListElem *ale,
                                          const bool change_active)
{
  /* Armatures-Specific Feature:
   * See mouse_anim_channels() -> ANIMTYPE_GROUP case for more details (#38737)
   */
  if ((ac->filters.flag & ADS_FILTER_ONLYSEL) == 0) {
    if ((ale->id) && (GS(ale->id->name) == ID_OB)) {
      Object *ob = reinterpret_cast<Object *>(ale->id);
      if (ob->type == OB_ARMATURE) {
        /* Assume for now that any group with corresponding name is what we want
         * (i.e. for an armature whose location is animated, things would break
         * if the user were to add a bone named "Location").
         *
         * TODO: check the first F-Curve or so to be sure...
         */
        bPoseChannel *pchan = BKE_pose_channel_find_name(ob->pose, agrp->name);

        if (agrp->flag & AGRP_SELECTED) {
          ED_pose_bone_select(ob, pchan, true, change_active);
        }
        else {
          ED_pose_bone_select(ob, pchan, false, change_active);
        }
      }
    }
  }
}

static ListBaseT<bAnimListElem> anim_channels_for_selection(bAnimContext *ac)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};

  /* filter data */
  /* NOTE: no list visible, otherwise, we get dangling */
  const int filter = ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_CHANNELS;
  ANIM_animdata_filter(
      ac, &anim_data, eAnimFilter_Flags(filter), ac->data, eAnimCont_Types(ac->datatype));

  return anim_data;
}

static eAnimChannels_SetFlag anim_channels_selection_flag_for_toggle(
    const ListBaseT<bAnimListElem> anim_data)
{
  /* See if we should be selecting or deselecting. */
  for (bAnimListElem &ale : anim_data) {
    switch (ale.type) {
      case ANIMTYPE_SCENE:
        if (ale.flag & SCE_DS_SELECTED) {
          return ACHANNEL_SETFLAG_CLEAR;
        }
        break;
      case ANIMTYPE_OBJECT:
#if 0 /* for now, do not take object selection into account, since it gets too annoying */
        if (ale->flag & SELECT) {
          return ACHANNEL_SETFLAG_CLEAR;
        }
#endif
        break;
      case ANIMTYPE_GROUP:
        if (ale.flag & AGRP_SELECTED) {
          return ACHANNEL_SETFLAG_CLEAR;
        }
        break;
      case ANIMTYPE_FCURVE:
      case ANIMTYPE_NLACURVE:
        if (ale.flag & FCURVE_SELECTED) {
          return ACHANNEL_SETFLAG_CLEAR;
        }
        break;
      case ANIMTYPE_SHAPEKEY:
        if (ale.flag & KEYBLOCK_SEL) {
          return ACHANNEL_SETFLAG_CLEAR;
        }
        break;
      case ANIMTYPE_NLATRACK:
        if (ale.flag & NLATRACK_SELECTED) {
          return ACHANNEL_SETFLAG_CLEAR;
        }
        break;
      case ANIMTYPE_ACTION_SLOT: {
        using namespace blender::animrig;
        if (static_cast<Slot *>(ale.data)->is_selected()) {
          return ACHANNEL_SETFLAG_CLEAR;
        }
        break;
      }
      case ANIMTYPE_FILLACTD:        /* Action Expander */
      case ANIMTYPE_FILLACT_LAYERED: /* Animation Expander */
      case ANIMTYPE_DSMAT:           /* Datablock AnimData Expanders */
      case ANIMTYPE_DSLAM:
      case ANIMTYPE_DSCAM:
      case ANIMTYPE_DSCACHEFILE:
      case ANIMTYPE_DSCUR:
      case ANIMTYPE_DSSKEY:
      case ANIMTYPE_DSWOR:
      case ANIMTYPE_DSPART:
      case ANIMTYPE_DSMBALL:
      case ANIMTYPE_DSARM:
      case ANIMTYPE_DSMESH:
      case ANIMTYPE_DSNTREE:
      case ANIMTYPE_DSTEX:
      case ANIMTYPE_DSLAT:
      case ANIMTYPE_DSLINESTYLE:
      case ANIMTYPE_DSSPK:
      case ANIMTYPE_DSGPENCIL:
      case ANIMTYPE_DSMCLIP:
      case ANIMTYPE_DSHAIR:
      case ANIMTYPE_DSPOINTCLOUD:
      case ANIMTYPE_DSVOLUME:
      case ANIMTYPE_DSLIGHTPROBE:
      case ANIMTYPE_NLAACTION: {
        if ((ale.adt) && (ale.adt->flag & ADT_UI_SELECTED)) {
          return ACHANNEL_SETFLAG_CLEAR;
        }
        break;
      }
      case ANIMTYPE_GPLAYER:
        if (ale.flag & GP_LAYER_SELECT) {
          return ACHANNEL_SETFLAG_CLEAR;
        }
        break;
      case ANIMTYPE_MASKLAYER:
        if (ale.flag & MASK_LAYERFLAG_SELECT) {
          return ACHANNEL_SETFLAG_CLEAR;
        }
        break;
      case ANIMTYPE_NONE:
      case ANIMTYPE_ANIMDATA:
      case ANIMTYPE_SPECIALDATA__UNUSED:
      case ANIMTYPE_SUMMARY:
      case ANIMTYPE_NLACONTROLS:
      case ANIMTYPE_FILLDRIVERS:
      case ANIMTYPE_GREASE_PENCIL_DATABLOCK:
      case ANIMTYPE_GREASE_PENCIL_LAYER_GROUP:
      case ANIMTYPE_GREASE_PENCIL_LAYER:
      case ANIMTYPE_MASKDATABLOCK:
      case ANIMTYPE_PALETTE:
      case ANIMTYPE_NUM_TYPES:
        break;
    }
  }

  return ACHANNEL_SETFLAG_ADD;
}

/**
 * Update the selection state of `selectable_thing` based on `selectmode`.
 *
 * This is basically the C++ variant of the macro `ACHANNEL_SET_FLAG(thing, sel, selection_flag)`,
 * except that this function doesn't require that the selectable thing has a member variable
 * `flag`. Instead, it requires that it has two functions to query & set its selection state.
 *
 * \param selectable_thing: something with functions `set_selected(bool)` and `bool is_selected()`.
 * \param selectmode: the selection operation to perform.
 */
template<typename T>
static void templated_selection_state_update(T &selectable_thing,
                                             const eAnimChannels_SetFlag selectmode)
{
  switch (selectmode) {
    case ACHANNEL_SETFLAG_INVERT:
      selectable_thing.set_selected(!selectable_thing.is_selected());
      break;
    case ACHANNEL_SETFLAG_ADD:
      selectable_thing.set_selected(true);
      break;
    /* You would probably expect "extend range" to select rather than deselect,
     * and "toggle" to behave the same as "invert", because that's what a sane
     * system would do. However, this function is used in the same places as the
     * `ACHANNEL_SET_FLAG` macro, and therefore reproduces its logic. Note that
     * in the "extend range" case this is actually functionally important,
     * because `anim_channels_select_set()` below uses that case to *deselect
     * everything* before `animchannel_select_range()` later does the actual
     * selection of the channels in the range. */
    case ACHANNEL_SETFLAG_CLEAR:
    case ACHANNEL_SETFLAG_EXTEND_RANGE:
    case ACHANNEL_SETFLAG_TOGGLE:
      selectable_thing.set_selected(false);
      break;
  }
}

static void anim_channels_select_set(bAnimContext *ac,
                                     const ListBaseT<bAnimListElem> anim_data,
                                     eAnimChannels_SetFlag sel)
{
  /* Boolean to keep active channel status during range selection. */
  const bool change_active = (sel != ACHANNEL_SETFLAG_EXTEND_RANGE);

  for (bAnimListElem &ale : anim_data) {
    switch (ale.type) {
      case ANIMTYPE_SCENE: {
        if (change_active) {
          break;
        }
        Scene *scene = static_cast<Scene *>(ale.data);

        ACHANNEL_SET_FLAG(scene, sel, SCE_DS_SELECTED);

        if (scene->adt) {
          ACHANNEL_SET_FLAG(scene, sel, ADT_UI_SELECTED);
        }
        break;
      }
      case ANIMTYPE_OBJECT: {
#if 0 /* for now, do not take object selection into account, since it gets too annoying */
        Base *base = (Base *)ale->data;
        Object *ob = base->object;

        ACHANNEL_SET_FLAG(base, sel, SELECT);
        ACHANNEL_SET_FLAG(ob, sel, SELECT);

        if (ob->adt) {
          ACHANNEL_SET_FLAG(ob, sel, ADT_UI_SELECTED);
        }
#endif
        break;
      }
      case ANIMTYPE_GROUP: {
        bActionGroup *agrp = static_cast<bActionGroup *>(ale.data);
        ACHANNEL_SET_FLAG(agrp, sel, AGRP_SELECTED);
        select_pchan_for_action_group(ac, agrp, &ale, change_active);
        if (change_active) {
          agrp->flag &= ~AGRP_ACTIVE;
        }
        break;
      }
      case ANIMTYPE_FCURVE:
      case ANIMTYPE_NLACURVE: {
        FCurve *fcu = static_cast<FCurve *>(ale.data);

        ACHANNEL_SET_FLAG(fcu, sel, FCURVE_SELECTED);
        if (!(fcu->flag & FCURVE_SELECTED) && change_active) {
          /* Only erase the ACTIVE flag when deselecting. This ensures that "select all curves"
           * retains the currently active curve. */
          fcu->flag &= ~FCURVE_ACTIVE;
        }
        break;
      }
      case ANIMTYPE_SHAPEKEY: {
        KeyBlock *kb = static_cast<KeyBlock *>(ale.data);

        ACHANNEL_SET_FLAG(kb, sel, KEYBLOCK_SEL);
        break;
      }
      case ANIMTYPE_NLATRACK: {
        NlaTrack *nlt = static_cast<NlaTrack *>(ale.data);

        ACHANNEL_SET_FLAG(nlt, sel, NLATRACK_SELECTED);
        nlt->flag &= ~NLATRACK_ACTIVE;
        break;
      }
      case ANIMTYPE_ACTION_SLOT: {
        animrig::Slot *slot = static_cast<animrig::Slot *>(ale.data);
        templated_selection_state_update(*slot, sel);
        break;
      }
      case ANIMTYPE_FILLACTD:        /* Action Expander */
      case ANIMTYPE_FILLACT_LAYERED: /* Animation Expander */
      case ANIMTYPE_DSMAT:           /* Datablock AnimData Expanders */
      case ANIMTYPE_DSLAM:
      case ANIMTYPE_DSCAM:
      case ANIMTYPE_DSCACHEFILE:
      case ANIMTYPE_DSCUR:
      case ANIMTYPE_DSSKEY:
      case ANIMTYPE_DSWOR:
      case ANIMTYPE_DSPART:
      case ANIMTYPE_DSMBALL:
      case ANIMTYPE_DSARM:
      case ANIMTYPE_DSMESH:
      case ANIMTYPE_DSNTREE:
      case ANIMTYPE_DSTEX:
      case ANIMTYPE_DSLAT:
      case ANIMTYPE_DSLINESTYLE:
      case ANIMTYPE_DSSPK:
      case ANIMTYPE_DSGPENCIL:
      case ANIMTYPE_DSMCLIP:
      case ANIMTYPE_DSHAIR:
      case ANIMTYPE_DSPOINTCLOUD:
      case ANIMTYPE_DSVOLUME:
      case ANIMTYPE_DSLIGHTPROBE:
      case ANIMTYPE_NLAACTION: {
        /* need to verify that this data is valid for now */
        if (ale.adt) {
          ACHANNEL_SET_FLAG(ale.adt, sel, ADT_UI_SELECTED);
          if (change_active) {
            ale.adt->flag &= ~ADT_UI_ACTIVE;
          }
        }
        break;
      }
      case ANIMTYPE_GREASE_PENCIL_LAYER: {
        using namespace blender::bke::greasepencil;
        Layer *layer = static_cast<Layer *>(ale.data);
        ACHANNEL_SET_FLAG(&(layer->base), sel, GP_LAYER_TREE_NODE_SELECT);
        break;
      }
      case ANIMTYPE_GPLAYER: {
        bGPDlayer *gpl = static_cast<bGPDlayer *>(ale.data);

        ACHANNEL_SET_FLAG(gpl, sel, GP_LAYER_SELECT);
        break;
      }
      case ANIMTYPE_MASKLAYER: {
        MaskLayer *masklay = static_cast<MaskLayer *>(ale.data);

        ACHANNEL_SET_FLAG(masklay, sel, MASK_LAYERFLAG_SELECT);
        break;
      }
      case ANIMTYPE_NONE:
      case ANIMTYPE_ANIMDATA:
      case ANIMTYPE_SPECIALDATA__UNUSED:
      case ANIMTYPE_SUMMARY:
      case ANIMTYPE_NLACONTROLS:
      case ANIMTYPE_FILLDRIVERS:
      case ANIMTYPE_GREASE_PENCIL_DATABLOCK:
      case ANIMTYPE_GREASE_PENCIL_LAYER_GROUP:
      case ANIMTYPE_MASKDATABLOCK:
      case ANIMTYPE_PALETTE:
      case ANIMTYPE_NUM_TYPES:
        break;
    }
  }
}

void ANIM_anim_channels_select_set(bAnimContext *ac, eAnimChannels_SetFlag sel)
{
  ListBaseT<bAnimListElem> anim_data = anim_channels_for_selection(ac);
  anim_channels_select_set(ac, anim_data, sel);
  ANIM_animdata_freelist(&anim_data);
}

void ANIM_anim_channels_select_toggle(bAnimContext *ac)
{
  ListBaseT<bAnimListElem> anim_data = anim_channels_for_selection(ac);
  const eAnimChannels_SetFlag sel = anim_channels_selection_flag_for_toggle(anim_data);
  anim_channels_select_set(ac, anim_data, sel);
  ANIM_animdata_freelist(&anim_data);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Public Graph Editor API
 * \{ */

/* Copy a certain channel setting to parents of the modified channel. */
static void anim_flush_channel_setting_up(bAnimContext *ac,
                                          const eAnimChannel_Settings setting,
                                          const eAnimChannels_SetFlag mode,
                                          bAnimListElem *const match,
                                          const int matchLevel)
{
  /* flush up?
   *
   * For Visibility:
   * - only flush up if the current state is now enabled (positive 'on' state is default)
   *   (otherwise, it's too much work to force the parents to be inactive too)
   *
   * For everything else:
   * - only flush up if the current state is now disabled (negative 'off' state is default)
   *   (otherwise, it's too much work to force the parents to be active too)
   */
  if (setting == ACHANNEL_SETTING_VISIBLE) {
    if (mode == ACHANNEL_SETFLAG_CLEAR) {
      return;
    }
  }
  else {
    if (mode != ACHANNEL_SETFLAG_CLEAR) {
      return;
    }
  }

  /* Go backwards in the list, until the highest-ranking element
   * (by indentation has been covered). */
  int prevLevel = matchLevel;
  for (bAnimListElem *ale = match->prev; ale; ale = ale->prev) {
    const bAnimChannelType *acf = ANIM_channel_get_typeinfo(ale);

    /* if no channel info was found, skip, since this type might not have any useful info */
    if (acf == nullptr) {
      continue;
    }

    /* Get the level of the current channel traversed
     *   - we define the level as simply being the offset for the start of the channel
     */
    const int level = (acf->get_offset) ? acf->get_offset(ac, ale) : 0;

    if (level == prevLevel) {
      /* Don't influence siblings. */
      continue;
    }

    if (level > prevLevel) {
      /* If previous level was a base-level (i.e. 0 offset / root of one hierarchy), stop here. */
      if (prevLevel == 0) {
        return;
      }

      /* Otherwise, this level weaves into another sibling hierarchy to the previous one just
       * finished, so skip until we get to the parent of this level. */
      continue;
    }

    /* The level is 'less than' (i.e. more important) the level we're matching but also 'less
     * than' the level just tried (i.e. only the 1st group above grouped F-Curves, when toggling
     * visibility of F-Curves, gets flushed, which should happen if we don't let prevLevel get
     * updated below once the first 1st group is found). */
    ANIM_channel_setting_set(ac, ale, setting, mode);

    /* store this level as the 'old' level now */
    prevLevel = level;
  }
}

/* Copy a certain channel setting to children of the modified channel. */
static void anim_flush_channel_setting_down(bAnimContext *ac,
                                            const eAnimChannel_Settings setting,
                                            const eAnimChannels_SetFlag mode,
                                            bAnimListElem *const match,
                                            const int matchLevel)
{
  /* go forwards in the list, until the lowest-ranking element (by indentation has been covered) */
  for (bAnimListElem *ale = match->next; ale; ale = ale->next) {
    const bAnimChannelType *acf = ANIM_channel_get_typeinfo(ale);

    /* if no channel info was found, skip, since this type might not have any useful info */
    if (acf == nullptr) {
      continue;
    }

    /* get the level of the current channel traversed
     *   - we define the level as simply being the offset for the start of the channel
     */
    const int level = (acf->get_offset) ? acf->get_offset(ac, ale) : 0;

    /* if the level is 'greater than' (i.e. less important) the channel that was changed,
     * flush the new status...
     */
    if (level > matchLevel) {
      ANIM_channel_setting_set(ac, ale, setting, mode);
      /* however, if the level is 'less than or equal to' the channel that was changed,
       * (i.e. the current channel is as important if not more important than the changed
       * channel) then we should stop, since we've found the last one of the children we should
       * flush
       */
    }
    else {
      break;
    }
  }
}

void ANIM_flush_setting_anim_channels(bAnimContext *ac,
                                      ListBaseT<bAnimListElem> *anim_data,
                                      bAnimListElem *ale_setting,
                                      eAnimChannel_Settings setting,
                                      eAnimChannels_SetFlag mode)
{
  bAnimListElem *match = nullptr;
  int matchLevel = 0;

  /* sanity check */
  if (ELEM(nullptr, anim_data, anim_data->first())) {
    return;
  }

  if (setting == ACHANNEL_SETTING_ALWAYS_VISIBLE) {
    return;
  }

  /* find the channel that got changed */
  for (bAnimListElem &ale : *anim_data) {
    /* compare data, and type as main way of identifying the channel */
    if ((ale.data == ale_setting->data) && (ale.type == ale_setting->type)) {
      /* We also have to check the ID, this is assigned to,
       * since a block may have multiple users. */
      /* TODO: is the owner-data more revealing? */
      if (ale.id == ale_setting->id) {
        match = &ale;
        break;
      }
    }
  }
  if (match == nullptr) {
    printf("ERROR: no channel matching the one changed was found\n");
    return;
  }

  {
    const bAnimChannelType *acf = ANIM_channel_get_typeinfo(ale_setting);
    if (acf == nullptr) {
      printf("ERROR: no channel info for the changed channel\n");
      return;
    }

    /* get the level of the channel that was affected
     *   - we define the level as simply being the offset for the start of the channel
     */
    matchLevel = (acf->get_offset) ? acf->get_offset(ac, ale_setting) : 0;
  }

  anim_flush_channel_setting_up(ac, setting, mode, match, matchLevel);
  anim_flush_channel_setting_down(ac, setting, mode, match, matchLevel);
}

void ANIM_frame_channel_y_extents(bContext *C, bAnimContext *ac)
{

  ARegion *window_region = BKE_area_find_region_type(ac->area, RGN_TYPE_WINDOW);

  if (!window_region) {
    return;
  }

  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  const int filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_NODUPLIS |
                      ANIMFILTER_FCURVESONLY | ANIMFILTER_CURVE_VISIBLE);
  ANIM_animdata_filter(
      ac, &anim_data, eAnimFilter_Flags(filter), ac->data, eAnimCont_Types(ac->datatype));

  rctf bounds{};
  bounds.xmin = FLT_MAX;
  bounds.xmax = -FLT_MAX;
  bounds.ymin = FLT_MAX;
  bounds.ymax = -FLT_MAX;
  const bool include_handles = false;
  float frame_range[2] = {window_region->v2d.cur.xmin, window_region->v2d.cur.xmax};
  if (ac->scene->r.flag & SCER_PRV_RANGE) {
    frame_range[0] = ac->scene->r.psfra;
    frame_range[1] = ac->scene->r.pefra;
  }

  for (bAnimListElem &ale : anim_data) {
    rctf channel_bounds;
    const bool found_bounds = get_channel_data_bounds(
        ac, &ale, frame_range, include_handles, &channel_bounds);
    if (found_bounds) {
      BLI_rctf_union(&bounds, &channel_bounds);
    }
  }

  if (!BLI_rctf_is_valid(&bounds)) {
    ANIM_animdata_freelist(&anim_data);
    return;
  }

  add_region_padding(C, window_region, &bounds);

  window_region->v2d.cur.ymin = bounds.ymin;
  window_region->v2d.cur.ymax = bounds.ymax;

  ANIM_animdata_freelist(&anim_data);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Operator Utilities
 * \{ */

/* poll callback for being in an Animation Editor channels list region */
static bool animedit_poll_channels_active(bContext *C)
{
  ScrArea *area = CTX_wm_area(C);

  /* channels region test */
  /* TODO: could enhance with actually testing if channels region? */
  if (ELEM(nullptr, area, CTX_wm_region(C))) {
    return false;
  }
  /* animation editor test */
  if (ELEM(area->spacetype, SPACE_ACTION, SPACE_GRAPH, SPACE_NLA) == 0) {
    return false;
  }

  return true;
}

/* Poll callback for Animation Editor channels list region + not in NLA-tweak-mode for NLA. */
static bool animedit_poll_channels_nla_tweakmode_off(bContext *C)
{
  ScrArea *area = CTX_wm_area(C);
  Scene *scene = CTX_data_scene(C);

  /* channels region test */
  /* TODO: could enhance with actually testing if channels region? */
  if (ELEM(nullptr, area, CTX_wm_region(C))) {
    return false;
  }
  /* animation editor test */
  if (ELEM(area->spacetype, SPACE_ACTION, SPACE_GRAPH, SPACE_NLA) == 0) {
    return false;
  }

  /* NLA tweak-mode test. */
  if (area->spacetype == SPACE_NLA) {
    if ((scene == nullptr) || (scene->flag & SCE_NLA_EDIT_ON)) {
      return false;
    }
  }

  return true;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Move (Rearrange) Channel Defines
 * \{ */

/* constants for channel rearranging */
/* WARNING: don't change existing ones without modifying rearrange func accordingly */
enum eRearrangeAnimChan_Mode {
  REARRANGE_ANIMCHAN_TOP = -2,
  REARRANGE_ANIMCHAN_UP = -1,
  REARRANGE_ANIMCHAN_DOWN = 1,
  REARRANGE_ANIMCHAN_BOTTOM = 2,
};

/* defines for rearranging channels */
static const EnumPropertyItem prop_animchannel_rearrange_types[] = {
    {REARRANGE_ANIMCHAN_TOP, "TOP", 0, "To Top", ""},
    {REARRANGE_ANIMCHAN_UP, "UP", 0, "Up", ""},
    {REARRANGE_ANIMCHAN_DOWN, "DOWN", 0, "Down", ""},
    {REARRANGE_ANIMCHAN_BOTTOM, "BOTTOM", 0, "To Bottom", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

/** \} */

/* -------------------------------------------------------------------- */
/** \name Reordering "Islands" Defines
 * \{ */

/* Island definition - just a listbase container */
struct tReorderChannelIsland {
  tReorderChannelIsland *next, *prev;

  ListBaseT<bAnimListElem> channels; /* channels within this region with the same state */
  int flag;                          /* eReorderIslandFlag */
};

/* flags for channel reordering islands */
enum eReorderIslandFlag {
  REORDER_ISLAND_SELECTED = (1 << 0),    /* island is selected */
  REORDER_ISLAND_UNTOUCHABLE = (1 << 1), /* island should be ignored */
  REORDER_ISLAND_MOVED = (1 << 2),       /* island has already been moved */
  REORDER_ISLAND_HIDDEN = (1 << 3),      /* island is not visible */
};

/** \} */

/* -------------------------------------------------------------------- */
/** \name Rearrange Methods
 * \{ */

static bool rearrange_island_ok(tReorderChannelIsland *island)
{
  /* island must not be untouchable */
  if (island->flag & REORDER_ISLAND_UNTOUCHABLE) {
    return false;
  }

  /* island should be selected to be moved */
  return (island->flag & REORDER_ISLAND_SELECTED) && !(island->flag & REORDER_ISLAND_MOVED);
}

/* ............................. */

static bool rearrange_island_top(ListBaseT<tReorderChannelIsland> *list,
                                 tReorderChannelIsland *island)
{
  if (rearrange_island_ok(island)) {
    /* remove from current position */
    BLI_remlink(list, island);

    /* make it first element */
    BLI_insertlinkbefore(list, list->first_, island);

    return true;
  }

  return false;
}

static bool rearrange_island_up(ListBaseT<tReorderChannelIsland> *list,
                                tReorderChannelIsland *island)
{
  if (rearrange_island_ok(island)) {
    /* moving up = moving before the previous island, otherwise we're in the same place */
    tReorderChannelIsland *prev = island->prev;

    /* Skip hidden islands! */
    while (prev && prev->flag & REORDER_ISLAND_HIDDEN) {
      prev = prev->prev;
    }

    if (prev) {
      /* remove from current position */
      BLI_remlink(list, island);

      /* push it up */
      BLI_insertlinkbefore(list, prev, island);

      return true;
    }
  }

  return false;
}

static bool rearrange_island_down(ListBaseT<tReorderChannelIsland> *list,
                                  tReorderChannelIsland *island)
{
  if (rearrange_island_ok(island)) {
    /* moving down = moving after the next island, otherwise we're in the same place */
    tReorderChannelIsland *next = island->next;

    /* Skip hidden islands! */
    while (next && next->flag & REORDER_ISLAND_HIDDEN) {
      next = next->next;
    }

    if (next) {
      /* can only move past if next is not untouchable (i.e. nothing can go after it) */
      if ((next->flag & REORDER_ISLAND_UNTOUCHABLE) == 0) {
        /* remove from current position */
        BLI_remlink(list, island);

        /* push it down */
        BLI_insertlinkafter(list, next, island);

        return true;
      }
    }
    /* else: no next channel, so we're at the bottom already, so can't move */
  }

  return false;
}

static bool rearrange_island_bottom(ListBaseT<tReorderChannelIsland> *list,
                                    tReorderChannelIsland *island)
{
  if (rearrange_island_ok(island)) {
    tReorderChannelIsland *last = list->last();

    /* remove island from current position */
    BLI_remlink(list, island);

    /* add before or after the last channel? */
    if ((last->flag & REORDER_ISLAND_UNTOUCHABLE) == 0) {
      /* can add after it */
      BLI_addtail(list, island);
    }
    else {
      /* can at most go just before it, since last cannot be moved */
      BLI_insertlinkbefore(list, last, island);
    }

    return true;
  }

  return false;
}

/* ............................. */

/**
 * typedef for channel rearranging function
 *
 * \param list: List of tReorderChannelIsland's that channels belong to
 * \param island: Island to be moved
 * \return Whether operation was a success
 */
using AnimChanRearrangeFp = bool (*)(ListBaseT<tReorderChannelIsland> *list,
                                     tReorderChannelIsland *island);

/* get rearranging function, given 'rearrange' mode */
static AnimChanRearrangeFp rearrange_get_mode_func(eRearrangeAnimChan_Mode mode)
{
  switch (mode) {
    case REARRANGE_ANIMCHAN_TOP:
      return rearrange_island_top;
    case REARRANGE_ANIMCHAN_UP:
      return rearrange_island_up;
    case REARRANGE_ANIMCHAN_DOWN:
      return rearrange_island_down;
    case REARRANGE_ANIMCHAN_BOTTOM:
      return rearrange_island_bottom;
    default:
      return nullptr;
  }
}

/* get rearranging function, given 'rearrange' mode (grease pencil is inverted) */
static AnimChanRearrangeFp rearrange_gpencil_get_mode_func(eRearrangeAnimChan_Mode mode)
{
  switch (mode) {
    case REARRANGE_ANIMCHAN_TOP:
      return rearrange_island_bottom;
    case REARRANGE_ANIMCHAN_UP:
      return rearrange_island_down;
    case REARRANGE_ANIMCHAN_DOWN:
      return rearrange_island_up;
    case REARRANGE_ANIMCHAN_BOTTOM:
      return rearrange_island_top;
    default:
      return nullptr;
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Rearrange Islands Generics
 * \{ */

/* add channel into list of islands */
template<typename T>
static void rearrange_animchannel_add_to_islands(ListBaseT<tReorderChannelIsland> *islands,
                                                 ListBaseT<T> *srcList,
                                                 Link *channel,
                                                 eAnim_ChannelType type,
                                                 const bool is_hidden)
{
  /* always try to add to last island if possible */
  tReorderChannelIsland *island = islands->last();
  bool is_sel = false, is_untouchable = false;

  /* get flags - selected and untouchable from the channel */
  switch (type) {
    case ANIMTYPE_GROUP: {
      bActionGroup *agrp = reinterpret_cast<bActionGroup *>(channel);

      is_sel = SEL_AGRP(agrp);
      is_untouchable = (agrp->flag & AGRP_TEMP) != 0;
      break;
    }
    case ANIMTYPE_FCURVE:
    case ANIMTYPE_NLACURVE: {
      FCurve *fcu = reinterpret_cast<FCurve *>(channel);

      is_sel = SEL_FCU(fcu);
      break;
    }
    case ANIMTYPE_NLATRACK: {
      NlaTrack *nlt = reinterpret_cast<NlaTrack *>(channel);

      is_sel = SEL_NLT(nlt);
      break;
    }
    case ANIMTYPE_GPLAYER: {
      bGPDlayer *gpl = reinterpret_cast<bGPDlayer *>(channel);

      is_sel = SEL_GPL(gpl);
      break;
    }
    default:
      printf(
          "rearrange_animchannel_add_to_islands(): don't know how to handle channels of type %d\n",
          type);
      return;
  }

  /* do we need to add to a new island? */
  if (/* 1) no islands yet */
      (island == nullptr) ||
      /* 2) unselected islands have single channels only - to allow up/down movement */
      ((island->flag & REORDER_ISLAND_SELECTED) == 0) ||
      /* 3) if channel is unselected, stop existing island
       * (it was either wrong sel status, or full already) */
      (is_sel == 0) ||
      /* 4) hidden status changes */
      (bool(island->flag & REORDER_ISLAND_HIDDEN) != is_hidden))
  {
    /* create a new island now */
    island = MEM_new_zeroed<tReorderChannelIsland>("tReorderChannelIsland");
    BLI_addtail(islands, island);

    if (is_sel) {
      island->flag |= REORDER_ISLAND_SELECTED;
    }
    if (is_untouchable) {
      island->flag |= REORDER_ISLAND_UNTOUCHABLE;
    }
    if (is_hidden) {
      island->flag |= REORDER_ISLAND_HIDDEN;
    }
  }

  /* add channel to island - need to remove it from its existing list first though */
  BLI_remlink(srcList, channel);
  BLI_addtail(&island->channels, channel);
}

/* flatten islands out into a single list again */
template<typename T>
static void rearrange_animchannel_flatten_islands(ListBaseT<tReorderChannelIsland> *islands,
                                                  ListBaseT<T> *srcList)
{
  tReorderChannelIsland *island, *isn = nullptr;

  /* make sure srcList is empty now */
  BLI_assert(srcList->is_empty());

  /* go through merging islands */
  for (island = islands->first(); island; island = isn) {
    isn = island->next;

    /* merge island channels back to main list, then delete the island */
    BLI_movelisttolist(srcList, &island->channels);
    BLI_freelinkN(islands, island);
  }
}

/* ............................. */

/* get a list of all bAnimListElem's of a certain type which are currently visible */
static void rearrange_animchannels_filter_visible(
    ListBaseT<bAnimListElem> *anim_data_visible,
    bAnimContext *ac,
    const eAnim_ChannelType type,
    const eAnimFilter_Flags additional_filters = eAnimFilter_Flags{})
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  eAnimFilter_Flags filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE |
                              ANIMFILTER_LIST_CHANNELS | additional_filters);

  /* get all visible channels */
  ANIM_animdata_filter(ac, &anim_data, filter, ac->data, eAnimCont_Types(ac->datatype));

  /* now, only keep the ones that are of the types we are interested in */
  for (bAnimListElem &ale : anim_data.items_mutable()) {
    if (ale.type != type) {
      BLI_freelinkN(&anim_data, &ale);
      continue;
    }

    if (type == ANIMTYPE_NLATRACK) {
      NlaTrack *nlt = static_cast<NlaTrack *>(ale.data);

      if (BKE_nlatrack_is_nonlocal_in_liboverride(ale.id, nlt)) {
        /* No re-arrangement of non-local tracks of override data. */
        BLI_freelinkN(&anim_data, &ale);
        continue;
      }
    }
  }

  /* return cleaned up list */
  *anim_data_visible = anim_data;
}

/* performing rearranging of channels using islands */
template<typename T>
static bool rearrange_animchannel_islands(ListBaseT<T> *list,
                                          AnimChanRearrangeFp rearrange_func,
                                          eRearrangeAnimChan_Mode mode,
                                          eAnim_ChannelType type,
                                          ListBaseT<bAnimListElem> *anim_data_visible)
{
  ListBaseT<tReorderChannelIsland> islands = {nullptr, nullptr};
  Link *channel, *chanNext = nullptr;
  bool done = false;

  /* don't waste effort on an empty list */
  if (list->is_empty()) {
    return false;
  }

  /* group channels into islands */
  for (channel = list->template first_as<Link>(); channel; channel = chanNext) {
    /* find out whether this channel is present in anim_data_visible or not! */
    const bool is_hidden =
        (BLI_findptr(anim_data_visible, channel, offsetof(bAnimListElem, data)) == nullptr);
    chanNext = channel->next;
    rearrange_animchannel_add_to_islands(&islands, list, channel, type, is_hidden);
  }

  /* Perform moving of selected islands now, but only if there is more than one of them
   * so that something will happen:
   *
   * - Scanning of the list is performed in the opposite direction
   *   to the direction we're moving things,
   *   so that we shouldn't need to encounter items we've moved already.
   */
  if (islands.first() != islands.last()) {
    tReorderChannelIsland *first = static_cast<tReorderChannelIsland *>(
        (mode > 0) ? islands.last() : islands.first());
    tReorderChannelIsland *island, *isn = nullptr;

    for (island = first; island; island = isn) {
      isn = (mode > 0) ? island->prev : island->next;

      /* perform rearranging */
      if (rearrange_func(&islands, island)) {
        island->flag |= REORDER_ISLAND_MOVED;
        done = true;
      }
    }
  }

  /* ungroup islands */
  rearrange_animchannel_flatten_islands(&islands, list);

  /* did we do anything? */
  return done;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Rearrange NLA Tracks
 * \{ */

/* Change the order NLA Tracks within NLA Stack
 * ! NLA tracks are displayed in opposite order, so directions need care
 * mode: REARRANGE_ANIMCHAN_*
 */
static void rearrange_nla_tracks(bAnimContext *ac, AnimData *adt, eRearrangeAnimChan_Mode mode)
{
  AnimChanRearrangeFp rearrange_func;
  ListBaseT<bAnimListElem> anim_data_visible = {nullptr, nullptr};
  const bool is_liboverride = (ac->obact != nullptr) ? ID_IS_OVERRIDE_LIBRARY(ac->obact) : false;

  /* hack: invert mode so that functions will work in right order */
  mode = eRearrangeAnimChan_Mode(int(mode) * -1);

  /* get rearranging function */
  rearrange_func = rearrange_get_mode_func(mode);
  if (rearrange_func == nullptr) {
    return;
  }

  /* In liboverride case, we need to extract non-local NLA tracks from current anim data before we
   * can perform the move, and add then back afterwards. It's the only way to prevent them from
   * being affected by the reordering.
   *
   * Note that both override apply code for NLA tracks collection, and NLA editing code, are
   * responsible to ensure that non-local tracks always remain first in the list. */
  ListBaseT<NlaTrack> extracted_nonlocal_nla_tracks = {nullptr, nullptr};
  if (is_liboverride) {
    NlaTrack *nla_track;
    for (nla_track = adt->nla_tracks.first(); nla_track != nullptr; nla_track = nla_track->next) {
      if (!BKE_nlatrack_is_nonlocal_in_liboverride(&ac->obact->id, nla_track)) {
        break;
      }
    }
    if (nla_track != nullptr && nla_track->prev != nullptr) {
      extracted_nonlocal_nla_tracks.first_ = adt->nla_tracks.first_;
      extracted_nonlocal_nla_tracks.last_ = nla_track->prev;
      adt->nla_tracks.first_ = nla_track;
      nla_track->prev->next = nullptr;
      nla_track->prev = nullptr;
    }
  }

  /* Filter visible data. */
  rearrange_animchannels_filter_visible(&anim_data_visible, ac, ANIMTYPE_NLATRACK);

  /* perform rearranging on tracks list */
  rearrange_animchannel_islands(
      &adt->nla_tracks, rearrange_func, mode, ANIMTYPE_NLATRACK, &anim_data_visible);

  /* Add back non-local NLA tracks at the beginning of the animation data's list. */
  if (!extracted_nonlocal_nla_tracks.is_empty()) {
    BLI_assert(is_liboverride);
    extracted_nonlocal_nla_tracks.last()->next = adt->nla_tracks.first();
    adt->nla_tracks.first()->prev = extracted_nonlocal_nla_tracks.last();
    adt->nla_tracks.first_ = extracted_nonlocal_nla_tracks.first_;
  }

  /* free temp data */
  anim_data_visible.free_no_destruct();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Rearrange Drivers
 * \{ */

/* Change the order drivers within AnimData block
 * mode: REARRANGE_ANIMCHAN_*
 */
static void rearrange_driver_channels(bAnimContext *ac,
                                      AnimData *adt,
                                      eRearrangeAnimChan_Mode mode)
{
  /* get rearranging function */
  AnimChanRearrangeFp rearrange_func = rearrange_get_mode_func(mode);
  ListBaseT<bAnimListElem> anim_data_visible = {nullptr, nullptr};

  if (rearrange_func == nullptr) {
    return;
  }

  /* only consider drivers if they're accessible */
  if (EXPANDED_DRVD(adt) == 0) {
    return;
  }

  /* Filter visible data. */
  rearrange_animchannels_filter_visible(&anim_data_visible, ac, ANIMTYPE_FCURVE);

  /* perform rearranging on drivers list (drivers are really just F-Curves) */
  rearrange_animchannel_islands(
      &adt->drivers, rearrange_func, mode, ANIMTYPE_FCURVE, &anim_data_visible);

  /* free temp data */
  anim_data_visible.free_no_destruct();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Rearrange Action Channels
 * \{ */

/**
 * Move selected, visible action slots in the channel list according to `mode`.
 *
 * Returns true if any rearranging happened, false otherwise.
 */
static bool rearrange_layered_action_slots(bAnimContext *ac, const eRearrangeAnimChan_Mode mode)
{
  /* TODO: the general structure of this function is basically the same as
   * `rearrange_layered_action_channel_groups()` and
   * `rearrange_layered_action_fcurves()`. It would be nice to DRY them at some
   * point if we can. */

  ListBaseT<bAnimListElem> anim_data_selected_visible = {nullptr, nullptr};
  rearrange_animchannels_filter_visible(
      &anim_data_selected_visible, ac, ANIMTYPE_ACTION_SLOT, ANIMFILTER_SEL);

  int total_moved = 0;

  switch (mode) {
    case REARRANGE_ANIMCHAN_UP: {
      for (bAnimListElem &ale : anim_data_selected_visible) {
        BLI_assert(ale.type == ANIMTYPE_ACTION_SLOT);
        animrig::Slot &slot = static_cast<ActionSlot *>(ale.data)->wrap();
        animrig::Action &action = reinterpret_cast<bAction *>(ale.fcurve_owner_id)->wrap();

        const int current_index = action.slots().first_index_try(&slot);
        const int to_index = current_index - 1;
        BLI_assert(current_index >= 0);

        /* We skip moving when the destination is also selected because that
         * would swap two selected slots rather than moving them all in the
         * same direction. This happens when multiple selected slots are
         * already packed together at the top. */
        if (to_index < 0 || action.slot(to_index)->is_selected()) {
          continue;
        }

        action.slot_move_to_index(slot, to_index);
        total_moved++;
      }
      break;
    }

    case REARRANGE_ANIMCHAN_TOP: {
      for (bAnimListElem &ale : anim_data_selected_visible.items_reversed()) {
        BLI_assert(ale.type == ANIMTYPE_ACTION_SLOT);
        animrig::Slot &slot = static_cast<ActionSlot *>(ale.data)->wrap();
        animrig::Action &action = reinterpret_cast<bAction *>(ale.fcurve_owner_id)->wrap();

        const int current_index = action.slots().first_index_try(&slot);
        const int to_index = 0;
        if (current_index != to_index) {
          action.slot_move_to_index(slot, to_index);
          total_moved++;
        }
      }
      break;
    }

    case REARRANGE_ANIMCHAN_DOWN: {
      for (bAnimListElem &ale : anim_data_selected_visible.items_reversed()) {
        BLI_assert(ale.type == ANIMTYPE_ACTION_SLOT);
        animrig::Slot &slot = static_cast<ActionSlot *>(ale.data)->wrap();
        animrig::Action &action = reinterpret_cast<bAction *>(ale.fcurve_owner_id)->wrap();

        const int current_index = action.slots().first_index_try(&slot);
        const int to_index = current_index + 1;
        BLI_assert(current_index >= 0);

        /* We skip moving when the destination is also selected because that
         * would swap two selected slots rather than moving them all in the
         * same direction. This happens when multiple selected slots are
         * already packed together at the bottom. */
        if (to_index >= action.slots().size() || action.slot(to_index)->is_selected()) {
          continue;
        }

        action.slot_move_to_index(slot, to_index);
        total_moved++;
      }
      break;
    }

    case REARRANGE_ANIMCHAN_BOTTOM: {
      for (bAnimListElem &ale : anim_data_selected_visible) {
        BLI_assert(ale.type == ANIMTYPE_ACTION_SLOT);
        animrig::Slot &slot = static_cast<ActionSlot *>(ale.data)->wrap();
        animrig::Action &action = reinterpret_cast<bAction *>(ale.fcurve_owner_id)->wrap();

        const int current_index = action.slots().first_index_try(&slot);
        const int to_index = action.slots().size() - 1;
        if (current_index != to_index) {
          action.slot_move_to_index(slot, to_index);
          total_moved++;
        }
      }
      break;
    }
  }

  anim_data_selected_visible.free_no_destruct();

  return total_moved > 0;
}

/**
 * Move selected, visible channel groups in the channel list according to
 * `mode`.
 *
 * NOTE: the current implementation has quadratic performance with respect to
 * the number of groups in a `Channelbag`, due to both `Span::first_index_try()`
 * and `Channelbag::channel_group_move_to_index()` having linear performance. If
 * this becomes a performance bottleneck in practice, we can create a dedicated
 * method on `Channelbag` for collectively moving a non-contiguous set of
 * channel groups that works in linear time.
 *
 * TODO: there's a fair amount of apparent repetition in this code and the code
 * in `rearrange_layered_action_fcurves()`. In the time available when writing
 * this, I (Nathan) wasn't able to figure out a satisfactory way to DRY that
 * which didn't make the code significantly harder to follow. I suspect there is
 * a good way to DRY this, and therefore this is probably worth revisiting when
 * we have more time.
 */
static void rearrange_layered_action_channel_groups(bAnimContext *ac,
                                                    animrig::Action &action,
                                                    const eRearrangeAnimChan_Mode mode)
{
  ListBaseT<bAnimListElem> anim_data_visible = {nullptr, nullptr};

  /* We don't use `ANIMFILTER_SEL` here, and instead individually check on each
   * element whether it's selected or not in the code further below. This is
   * because it's what the legacy code does (see for example
   * `rearrange_animchannel_add_to_islands()`), and we're avoiding diverging
   * unnecessarily from that in case there was a reason for it. */
  rearrange_animchannels_filter_visible(&anim_data_visible, ac, ANIMTYPE_GROUP);

  switch (mode) {
    case REARRANGE_ANIMCHAN_UP: {
      for (bAnimListElem &ale : anim_data_visible) {
        if (ale.adt && &ale.adt->action->wrap() != &action) {
          continue;
        }
        BLI_assert(ale.type == ANIMTYPE_GROUP);
        bActionGroup *group = static_cast<bActionGroup *>(ale.data);
        if (!SEL_AGRP(group)) {
          continue;
        }
        animrig::Channelbag &bag = group->channelbag->wrap();
        const int group_index = bag.channel_groups().first_index_try(group);
        const int to_index = group_index - 1;
        BLI_assert(group_index >= 0);

        /* We skip moving when the destination is also selected because that
         * would swap two selected groups rather than moving them all in the
         * same direction. This happens when multiple selected groups are
         * already packed together at the top. */
        if (to_index < 0 || SEL_AGRP(bag.channel_group(to_index))) {
          continue;
        }

        bag.channel_group_move_to_index(*group, to_index);
      }
      break;
    }

    case REARRANGE_ANIMCHAN_TOP: {
      for (bAnimListElem &ale : anim_data_visible.items_reversed()) {
        if (ale.adt && &ale.adt->action->wrap() != &action) {
          continue;
        }
        BLI_assert(ale.type == ANIMTYPE_GROUP);
        bActionGroup *group = static_cast<bActionGroup *>(ale.data);
        if (!SEL_AGRP(group)) {
          continue;
        }
        animrig::Channelbag &bag = group->channelbag->wrap();
        bag.channel_group_move_to_index(*group, 0);
      }
      break;
    }

    case REARRANGE_ANIMCHAN_DOWN: {
      for (bAnimListElem &ale : anim_data_visible.items_reversed()) {
        if (ale.adt && &ale.adt->action->wrap() != &action) {
          continue;
        }
        BLI_assert(ale.type == ANIMTYPE_GROUP);
        bActionGroup *group = static_cast<bActionGroup *>(ale.data);
        if (!SEL_AGRP(group)) {
          continue;
        }
        animrig::Channelbag &bag = group->channelbag->wrap();
        const int group_index = bag.channel_groups().first_index_try(group);
        const int to_index = group_index + 1;
        BLI_assert(group_index >= 0);

        /* We skip moving when the destination is also selected because that
         * would swap two selected groups rather than moving them all in the
         * same direction. This happens when multiple selected groups are
         * already packed together at the bottom. */
        if (to_index >= bag.channel_groups().size() || SEL_AGRP(bag.channel_group(to_index))) {
          continue;
        }

        bag.channel_group_move_to_index(*group, to_index);
      }
      break;
    }

    case REARRANGE_ANIMCHAN_BOTTOM: {
      for (bAnimListElem &ale : anim_data_visible) {
        if (ale.adt && &ale.adt->action->wrap() != &action) {
          continue;
        }
        BLI_assert(ale.type == ANIMTYPE_GROUP);
        bActionGroup *group = static_cast<bActionGroup *>(ale.data);
        if (!SEL_AGRP(group)) {
          continue;
        }
        animrig::Channelbag &bag = group->channelbag->wrap();
        bag.channel_group_move_to_index(*group, bag.channel_groups().size() - 1);
      }
      break;
    }
  }

  anim_data_visible.free_no_destruct();
}

/**
 * Move selected, visible fcurves in the channel list according to `mode`.
 *
 * NOTE: the current implementation has quadratic performance with respect to
 * the number of fcurves in a `Channelbag`, due to both
 * `Span::first_index_try()` and `Channelbag::fcurve_move_to_index()` having
 * linear performance. If this becomes a performance bottleneck in practice, we
 * can create a dedicated method on `Channelbag` for collectively moving a
 * non-contiguous set of fcurves that works in linear time.
 *
 * TODO: there's a fair amount of apparent repetition in this code and the code
 * in `rearrange_layered_action_channel_groups()`. In the time available when
 * writing this, I (Nathan) wasn't able to figure out a satisfactory way to DRY
 * that which didn't make the code significantly harder to follow. I suspect
 * there is a good way to DRY this, and therefore this is probably worth
 * revisiting when we have more time.
 */
static void rearrange_layered_action_fcurves(bAnimContext *ac,
                                             animrig::Action &action,
                                             const eRearrangeAnimChan_Mode mode)
{
  ListBaseT<bAnimListElem> anim_data_visible = {nullptr, nullptr};

  /* We don't use `ANIMFILTER_SEL` here, and instead individually check on each
   * element whether it's selected or not in the code further below. This is
   * because it's what the legacy code does (see for example
   * `rearrange_animchannel_add_to_islands()`), and we're avoiding diverging
   * unnecessarily from that in case there was a reason for it. */
  rearrange_animchannels_filter_visible(&anim_data_visible, ac, ANIMTYPE_FCURVE);

  /* Lambda to either fetch an fcurve's group if it has one, or otherwise
   * construct a fake one representing the ungrouped range at the end of the
   * fcurve array. This lets the code further below be much less of a special-case,
   * in exchange for a little data copying.
   *
   * NOTE: this returns a *copy* of the group, rather a pointer or reference, to
   * make it possible to return a fake group when needed. */
  auto get_group_or_make_fake = [&action](bAnimListElem *fcurve_ale) -> bActionGroup {
    FCurve *fcurve = static_cast<FCurve *>(fcurve_ale->data);
    if (fcurve->grp) {
      return *fcurve->grp;
    }

    animrig::Channelbag *bag = channelbag_for_action_slot(action, fcurve_ale->slot_handle);
    BLI_assert(bag != nullptr);

    bActionGroup group = {};
    group.channelbag = bag;
    group.fcurve_range_start = 0;
    if (!bag->channel_groups().is_empty()) {
      bActionGroup *last_group = bag->channel_groups().last();
      group.fcurve_range_start = last_group->fcurve_range_start + last_group->fcurve_range_length;
    }
    group.fcurve_range_length = bag->fcurves().size() - group.fcurve_range_start;

    return group;
  };

  /* Lambda to determine whether an fcurve should be skipped, given both the
   * fcurve and the group it belongs to. */
  auto should_skip = [](FCurve &fcurve, bActionGroup &group) {
    /* If the curve itself isn't selected, then it shouldn't be operated on.  If
     * its group is selected then the group was moved so we don't move the
     * fcurve individually. */
    return !SEL_FCU(&fcurve) || SEL_AGRP(&group);
  };

  switch (mode) {
    case REARRANGE_ANIMCHAN_UP: {
      for (bAnimListElem &ale : anim_data_visible) {
        if (ale.adt && &ale.adt->action->wrap() != &action) {
          continue;
        }
        BLI_assert(ale.type == ANIMTYPE_FCURVE);
        FCurve *fcurve = static_cast<FCurve *>(ale.data);
        bActionGroup group = get_group_or_make_fake(&ale);

        if (should_skip(*fcurve, group)) {
          continue;
        }

        animrig::Channelbag &bag = group.channelbag->wrap();
        const int fcurve_index = bag.fcurves().first_index_try(fcurve);
        const int to_index = fcurve_index - 1;

        /* We skip moving when the destination is also selected because that
         * would swap two selected fcurves rather than moving them all in the
         * same direction. This happens when multiple selected fcurves are
         * already packed together at the top. */
        if (to_index < group.fcurve_range_start || SEL_FCU(bag.fcurve(to_index))) {
          continue;
        }

        bag.fcurve_move_to_index(*fcurve, to_index);
      }
      break;
    }

    case REARRANGE_ANIMCHAN_TOP: {
      for (bAnimListElem &ale : anim_data_visible.items_reversed()) {
        if (ale.adt && &ale.adt->action->wrap() != &action) {
          continue;
        }
        BLI_assert(ale.type == ANIMTYPE_FCURVE);
        FCurve *fcurve = static_cast<FCurve *>(ale.data);
        bActionGroup group = get_group_or_make_fake(&ale);

        if (should_skip(*fcurve, group)) {
          continue;
        }

        animrig::Channelbag &bag = group.channelbag->wrap();
        bag.fcurve_move_to_index(*fcurve, group.fcurve_range_start);
      }
      break;
    }

    case REARRANGE_ANIMCHAN_DOWN: {
      for (bAnimListElem &ale : anim_data_visible.items_reversed()) {
        if (ale.adt && &ale.adt->action->wrap() != &action) {
          continue;
        }
        BLI_assert(ale.type == ANIMTYPE_FCURVE);
        FCurve *fcurve = static_cast<FCurve *>(ale.data);
        bActionGroup group = get_group_or_make_fake(&ale);

        if (should_skip(*fcurve, group)) {
          continue;
        }

        animrig::Channelbag &bag = group.channelbag->wrap();
        const int fcurve_index = bag.fcurves().first_index_try(fcurve);
        const int to_index = fcurve_index + 1;

        /* We skip moving when the destination is also selected because that
         * would swap two selected fcurves rather than moving them all in the
         * same direction. This happens when multiple selected fcurves are
         * already packed together at the bottom. */
        if (to_index >= group.fcurve_range_start + group.fcurve_range_length ||
            SEL_FCU(bag.fcurve(to_index)))
        {
          continue;
        }

        bag.fcurve_move_to_index(*fcurve, to_index);
      }
      break;
    }

    case REARRANGE_ANIMCHAN_BOTTOM: {
      for (bAnimListElem &ale : anim_data_visible) {
        if (ale.adt && &ale.adt->action->wrap() != &action) {
          continue;
        }
        BLI_assert(ale.type == ANIMTYPE_FCURVE);
        FCurve *fcurve = static_cast<FCurve *>(ale.data);
        bActionGroup group = get_group_or_make_fake(&ale);

        if (should_skip(*fcurve, group)) {
          continue;
        }

        animrig::Channelbag &bag = group.channelbag->wrap();
        bag.fcurve_move_to_index(*fcurve,
                                 group.fcurve_range_start + group.fcurve_range_length - 1);
      }
      break;
    }
  }
  anim_data_visible.free_no_destruct();
}

/* Change the order of anim-channels within action
 * mode: REARRANGE_ANIMCHAN_*
 */
static void rearrange_action_channels(bAnimContext *ac, bAction *act, eRearrangeAnimChan_Mode mode)
{
  BLI_assert(act != nullptr);

  if (rearrange_layered_action_slots(ac, mode)) {
    /* Only rearrange other channels if no slot rearranging happened. */
    return;
  }
  rearrange_layered_action_channel_groups(ac, act->wrap(), mode);
  rearrange_layered_action_fcurves(ac, act->wrap(), mode);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Rearrange NLA Control Channels
 * \{ */

static void rearrange_nla_control_channels(bAnimContext *ac,
                                           AnimData *adt,
                                           eRearrangeAnimChan_Mode mode)
{
  ListBaseT<bAnimListElem> anim_data_visible = {nullptr, nullptr};

  /* get rearranging function */
  AnimChanRearrangeFp rearrange_func = rearrange_get_mode_func(mode);

  if (rearrange_func == nullptr) {
    return;
  }

  /* skip if these curves aren't being shown */
  if (adt->flag & ADT_NLA_SKEYS_COLLAPSED) {
    return;
  }

  /* Filter visible data. */
  rearrange_animchannels_filter_visible(&anim_data_visible, ac, ANIMTYPE_NLACURVE);

  /* we cannot rearrange between strips, but within each strip, we can rearrange those curves */
  for (NlaTrack &nlt : adt->nla_tracks) {
    for (NlaStrip &strip : nlt.strips) {
      rearrange_animchannel_islands(
          &strip.fcurves, rearrange_func, mode, ANIMTYPE_NLACURVE, &anim_data_visible);
    }
  }

  /* free temp data */
  anim_data_visible.free_no_destruct();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Rearrange Grease Pencil Channels
 * \{ */

static void rearrange_grease_pencil_channels(bAnimContext *ac, eRearrangeAnimChan_Mode mode)
{
  using namespace blender::bke::greasepencil;
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  Vector<Layer *> layer_list;
  int filter = ANIMFILTER_DATA_VISIBLE;

  ANIM_animdata_filter(
      ac, &anim_data, eAnimFilter_Flags(filter), ac->data, eAnimCont_Types(ac->datatype));

  if (mode == REARRANGE_ANIMCHAN_TOP) {
    for (bAnimListElem &ale : anim_data.items_reversed()) {
      GreasePencil &grease_pencil = *reinterpret_cast<GreasePencil *>(ale.id);
      Layer *layer = static_cast<Layer *>(ale.data);
      if (layer->is_selected()) {
        grease_pencil.move_node_top(layer->as_node());
        DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
      }
    }
  }
  else {
    for (bAnimListElem &ale : anim_data) {
      GreasePencil &grease_pencil = *reinterpret_cast<GreasePencil *>(ale.id);
      Layer *layer = static_cast<Layer *>(ale.data);

      switch (mode) {
        case REARRANGE_ANIMCHAN_UP: {
          if (layer->is_selected()) {
            grease_pencil.move_node_up(layer->as_node());
          }
          break;
        }
        case REARRANGE_ANIMCHAN_DOWN: {
          if (layer->is_selected()) {
            grease_pencil.move_node_down(layer->as_node());
          }
          break;
        }
        case REARRANGE_ANIMCHAN_BOTTOM: {
          if (layer->is_selected()) {
            grease_pencil.move_node_bottom(layer->as_node());
          }
          break;
        }
        case REARRANGE_ANIMCHAN_TOP:
          /* Handled separately before the switch case. */
          break;
      }
      DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
    }
  }

  anim_data.free_no_destruct();
}

static void rearrange_gpencil_channels(bAnimContext *ac, eRearrangeAnimChan_Mode mode)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  int filter;

  /* get rearranging function */
  AnimChanRearrangeFp rearrange_func = rearrange_gpencil_get_mode_func(mode);

  if (rearrange_func == nullptr) {
    return;
  }

  /* get Grease Pencil datablocks */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_ANIMDATA |
            ANIMFILTER_LIST_CHANNELS);
  ANIM_animdata_filter(
      ac, &anim_data, eAnimFilter_Flags(filter), ac->data, eAnimCont_Types(ac->datatype));

  for (bAnimListElem &ale : anim_data) {
    /* only consider grease pencil container channels */
    if (ale.type != ANIMTYPE_DSGPENCIL) {
      continue;
    }

    ListBaseT<bAnimListElem> anim_data_visible = {nullptr, nullptr};
    bGPdata *gpd = static_cast<bGPdata *>(ale.data);

    /* only consider layers if this datablock is open */
    if ((gpd->flag & GP_DATA_EXPAND) == 0) {
      continue;
    }

    /* Filter visible data. */
    rearrange_animchannels_filter_visible(&anim_data_visible, ac, ANIMTYPE_GPLAYER);

    /* Rearrange data-block's layers. */
    rearrange_animchannel_islands(
        &gpd->layers, rearrange_func, mode, ANIMTYPE_GPLAYER, &anim_data_visible);

    /* free visible layers data */
    anim_data_visible.free_no_destruct();

    /* Tag to recalc geometry */
    DEG_id_tag_update(&gpd->id, ID_RECALC_TRANSFORM | ID_RECALC_GEOMETRY);
  }

  /* free GPD channel data */
  ANIM_animdata_freelist(&anim_data);

  WM_main_add_notifier(NC_GPENCIL | ND_DATA | NA_EDITED, nullptr);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Move (Rearrange) Channels Operator
 * \{ */

static wmOperatorStatus animchannels_rearrange_exec(bContext *C, wmOperator *op)
{
  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    /* Channel order cannot be controlled by the user anymore. */
    return OPERATOR_CANCELLED;
  }
  bAnimContext ac;
  eRearrangeAnimChan_Mode mode;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  /* get mode */
  mode = RNA_enum_get<eRearrangeAnimChan_Mode>(op->ptr, "direction");

  /* method to move channels depends on the editor */
  if (ac.datatype == ANIMCONT_GPENCIL) {
    /* Grease Pencil channels */
    rearrange_grease_pencil_channels(&ac, mode);
  }
  else if (ac.datatype == ANIMCONT_MASK) {
    /* Grease Pencil channels */
    printf("Mask does not supported for moving yet\n");
  }
  else if (ac.datatype == ANIMCONT_ACTION) {
    /* Directly rearrange action's channels */
    rearrange_action_channels(&ac, static_cast<bAction *>(ac.data), mode);
  }
  else {
    ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
    int filter;

    if (ELEM(ac.datatype, ANIMCONT_DOPESHEET, ANIMCONT_TIMELINE)) {
      rearrange_gpencil_channels(&ac, mode);
    }

    /* get animdata blocks */
    filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_ANIMDATA |
              ANIMFILTER_FCURVESONLY);
    ANIM_animdata_filter(
        &ac, &anim_data, eAnimFilter_Flags(filter), ac.data, eAnimCont_Types(ac.datatype));

    /* Rearranging an Action should only happen once, as that inspects all the
     * selected & visible channels of that Action anyway. */
    Set<bAction *> visited_actions;

    for (bAnimListElem &ale : anim_data) {
      AnimData *adt = static_cast<AnimData *>(ale.data);

      switch (ac.datatype) {
        case ANIMCONT_NLA: /* NLA-tracks only */
          rearrange_nla_tracks(&ac, adt, mode);
          DEG_id_tag_update(ale.id, ID_RECALC_ANIMATION);
          break;

        case ANIMCONT_DRIVERS: /* Drivers list only */
          rearrange_driver_channels(&ac, adt, mode);
          break;

        case ANIMCONT_ACTION:   /* Single Action only... */
        case ANIMCONT_SHAPEKEY: /* DOUBLE CHECK ME... */
        {
          if (adt->action) {
            if (visited_actions.add(adt->action)) {
              rearrange_action_channels(&ac, adt->action, mode);
            }
          }
          else if (G.debug & G_DEBUG) {
            printf("Animdata has no action\n");
          }
          break;
        }

        default: /* DopeSheet/Graph Editor - Some Actions + NLA Control Curves */
        {
          /* NLA Control Curves */
          if (adt->nla_tracks.first_) {
            rearrange_nla_control_channels(&ac, adt, mode);
          }

          /* Action */
          if (adt->action) {
            if (visited_actions.add(adt->action)) {
              rearrange_action_channels(&ac, adt->action, mode);
            }
          }
          else if (G.debug & G_DEBUG) {
            printf("Animdata has no action\n");
          }
          break;
        }
      }
    }

    /* free temp data */
    ANIM_animdata_freelist(&anim_data);
  }

  /* send notifier that things have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, nullptr);
  WM_event_add_notifier(C, NC_ANIMATION | ND_NLA_ORDER, nullptr);

  return OPERATOR_FINISHED;
}

static void ANIM_OT_channels_move(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Move Channels";
  ot->idname = "ANIM_OT_channels_move";
  ot->description = "Rearrange selected animation channels";

  /* API callbacks. */
  ot->exec = animchannels_rearrange_exec;
  ot->poll = animedit_poll_channels_nla_tweakmode_off;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* props */
  ot->prop = RNA_def_enum(ot->srna,
                          "direction",
                          prop_animchannel_rearrange_types,
                          REARRANGE_ANIMCHAN_DOWN,
                          "Direction",
                          "");
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Group Channel Operator
 * \{ */

static bool animchannels_grouping_poll(bContext *C)
{
  ScrArea *area = CTX_wm_area(C);
  SpaceLink *sl;

  /* channels region test */
  /* TODO: could enhance with actually testing if channels region? */
  if (ELEM(nullptr, area, CTX_wm_region(C))) {
    return false;
  }

  /* animation editor test - must be suitable modes only */
  sl = CTX_wm_space_data(C);

  switch (area->spacetype) {
    /* supported... */
    case SPACE_ACTION: {
      SpaceAction *saction = reinterpret_cast<SpaceAction *>(sl);

      /* Dope-sheet and action only - all others are for other data-types or have no groups. */
      if (ELEM(saction->mode, SACTCONT_ACTION, SACTCONT_DOPESHEET) == 0) {
        return false;
      }

      break;
    }
    case SPACE_GRAPH: {
      SpaceGraph *sipo = reinterpret_cast<SpaceGraph *>(sl);

      /* drivers can't have groups... */
      if (sipo->mode != SIPO_MODE_ANIMATION) {
        return false;
      }

      break;
    }
    /* unsupported... */
    default:
      return false;
  }

  return true;
}

static void animchannels_group_channels(bAnimContext *ac,
                                        bAnimListElem *adt_ref,
                                        const char name[])
{
  AnimData *adt = adt_ref->adt;
  bAction *act = adt->action;

  if (act == nullptr) {
    return;
  }

  /* Get list of selected F-Curves to re-group. */
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  const eAnimFilter_Flags filter = ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE |
                                   ANIMFILTER_SEL | ANIMFILTER_FCURVESONLY;
  ANIM_animdata_filter(ac, &anim_data, filter, adt_ref, ANIMCONT_CHANNEL);

  if (anim_data.first_ == nullptr) {
    return;
  }

  /* Layered action.
   *
   * The anim-list doesn't explicitly group the channels by channel bag, so we
   * have to get a little clever here. We take advantage of the fact that the
   * fcurves are at least listed in order, and so all fcurves in the same
   * channel bag will be next to each other. So we keep track of the channel bag
   * from the last fcurve, and check it against the current fcurve to see if
   * we've progressed into a new channel bag, and then we create the new group
   * for that channel bag.
   *
   * It's a little messy, and also has quadratic performance due to handling
   * each fcurve individually (each of which is an O(N) operation), but it's
   * also the simplest thing we can do given the data we have. In the future we
   * can do something smarter, particularly if it becomes a performance issue. */
  animrig::Channelbag *last_channelbag = nullptr;
  bActionGroup *group = nullptr;
  for (bAnimListElem &ale : anim_data) {
    FCurve *fcu = static_cast<FCurve *>(ale.data);
    animrig::Channelbag *channelbag = channelbag_for_action_slot(act->wrap(), ale.slot_handle);

    if (channelbag != last_channelbag) {
      last_channelbag = channelbag;
      group = &channelbag->channel_group_create(name);
    }

    channelbag->fcurve_assign_to_channel_group(*fcu, *group);
  }

  /* Cleanup. */
  ANIM_animdata_freelist(&anim_data);
}

static wmOperatorStatus animchannels_group_invoke(bContext *C,
                                                  wmOperator *op,
                                                  const wmEvent *event)
{
  /* Choose default name for new group. */
  RNA_string_set(op->ptr, "name", DATA_("New Group"));
  return WM_operator_props_popup(C, op, event);
}

static wmOperatorStatus animchannels_group_exec(bContext *C, wmOperator *op)
{
  bAnimContext ac;
  char name[MAX_NAME];
  /* get name for new group */
  RNA_string_get(op->ptr, "name", name);

  if (!name[0]) {
    return OPERATOR_CANCELLED;
  }

  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
    if (!arena.has_value()) {
      return OPERATOR_CANCELLED;
    }
    animrig::Channelbag *last_channelbag = nullptr;
    bActionGroup *group = nullptr;
    for (DataChannel *data_channel : arena->data_channels) {
      if (data_channel->data_type() != DataChannelType::FCURVE) {
        continue;
      }
      if (!data_channel->is_selected()) {
        continue;
      }
      FCurve *fcu = data_channel->get_source<FCurve>();
      ChannelTag *action_tag = data_channel->tags().first_by_type(ChannelTagType::ACTION);
      ChannelTag *slot_tag = data_channel->tags().first_by_type(ChannelTagType::ACTION_SLOT);
      if (!action_tag || !slot_tag) {
        /* Could be an FCurve of the NLA. */
        continue;
      }
      bAction *act = action_tag->source_data().data_as<bAction>();
      ActionSlot *slot = slot_tag->source_data().data_as<ActionSlot>();
      animrig::Channelbag *channelbag = channelbag_for_action_slot(act->wrap(), slot->handle);

      if (channelbag != last_channelbag) {
        last_channelbag = channelbag;
        group = &channelbag->channel_group_create(name);
      }

      channelbag->fcurve_assign_to_channel_group(*fcu, *group);
    }
    WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, nullptr);

    return OPERATOR_FINISHED;
  }

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  /* XXX: name for group should never be empty... */
  if (name[0]) {
    ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
    int filter;

    /* Handle each animdata block separately, so that the regrouping doesn't flow into blocks. */
    filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_ANIMDATA |
              ANIMFILTER_NODUPLIS | ANIMFILTER_FCURVESONLY);
    ANIM_animdata_filter(
        &ac, &anim_data, eAnimFilter_Flags(filter), ac.data, eAnimCont_Types(ac.datatype));

    for (bAnimListElem &ale : anim_data) {
      animchannels_group_channels(&ac, &ale, name);
    }

    /* free temp data */
    ANIM_animdata_freelist(&anim_data);

    /* Updates. */
    WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, nullptr);
  }

  return OPERATOR_FINISHED;
}

static void ANIM_OT_channels_group(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Group Channels";
  ot->idname = "ANIM_OT_channels_group";
  ot->description = "Add selected F-Curves to a new group";

  /* callbacks */
  ot->invoke = animchannels_group_invoke;
  ot->exec = animchannels_group_exec;
  ot->poll = animchannels_grouping_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* props */
  ot->prop = RNA_def_string(ot->srna,
                            "name",
                            nullptr,
                            sizeof(bActionGroup::name),
                            "Name",
                            "Name of newly created group");
  /* XXX: still not too sure about this - keeping same text is confusing... */
  // RNA_def_property_flag(ot->prop, PROP_SKIP_SAVE);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Ungroup Channels Operator
 * \{ */

static wmOperatorStatus animchannels_ungroup_exec(bContext *C, wmOperator * /*op*/)
{
  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
    if (!arena.has_value()) {
      return OPERATOR_CANCELLED;
    }

    const ChannelVisitRule visit_rule = ChannelVisitRule::VISIBLE | ChannelVisitRule::SELECTED |
                                        ChannelVisitRule::DATACHANNEL;
    /* Collecting FCurves first, since ungrouping can free ActionGroups which would be a use after
     * free in the iterator. */
    Set<FCurve *> fcurves_to_ungroup;
    foreach_channel(*arena->root(), visit_rule, [&fcurves_to_ungroup](AnimationChannel &channel) {
      BLI_assert(channel.type() == AnimationChannelType::DATA);
      DataChannel &data_channel = static_cast<DataChannel &>(channel);
      if (data_channel.data_type() != DataChannelType::FCURVE) {
        return;
      }
      FCurve *fcurve = data_channel.get_source<FCurve>();
      if (fcurve->grp == nullptr || fcurve->grp->channelbag == nullptr) {
        return;
      }
      fcurves_to_ungroup.add(fcurve);
    });

    for (FCurve *fcurve : fcurves_to_ungroup) {
      fcurve->grp->channelbag->wrap().fcurve_ungroup(*fcurve);
    }
  }
  else {
    bAnimContext ac;

    ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
    int filter;

    /* get editor data */
    if (ANIM_animdata_get_context(C, &ac) == 0) {
      return OPERATOR_CANCELLED;
    }

    /* just selected F-Curves... */
    filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_SEL |
              ANIMFILTER_NODUPLIS | ANIMFILTER_FCURVESONLY);
    ANIM_animdata_filter(
        &ac, &anim_data, eAnimFilter_Flags(filter), ac.data, eAnimCont_Types(ac.datatype));

    for (bAnimListElem &ale : anim_data) {

      FCurve *fcu = static_cast<FCurve *>(ale.data);

      /* Already ungrouped, so skip. */
      if (fcu->grp == nullptr) {
        continue;
      }

      /* find action for this F-Curve... */
      if (!ale.adt || !ale.adt->action) {
        continue;
      }
      fcu->grp->channelbag->wrap().fcurve_ungroup(*fcu);
    }

    /* cleanup */
    ANIM_animdata_freelist(&anim_data);
  }

  /* updates */
  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, nullptr);

  return OPERATOR_FINISHED;
}

static void ANIM_OT_channels_ungroup(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Ungroup Channels";
  ot->idname = "ANIM_OT_channels_ungroup";
  ot->description = "Remove selected F-Curves from their current groups";

  /* callbacks */
  ot->exec = animchannels_ungroup_exec;
  ot->poll = animchannels_grouping_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Delete Channel Operator
 * \{ */

static void tag_update_animation_element(bAnimListElem *ale)
{
  ID *id = ale->id;
  AnimData *adt = BKE_animdata_from_id(id);
  /* TODO(sergey): Technically, if the animation element is being deleted
   * from a driver we don't have to tag action. This is something we can check
   * for in the future. For now just do most reliable tag which was always happening. */
  if (adt != nullptr) {
    DEG_id_tag_update(id, ID_RECALC_ANIMATION);
    if (adt->action != nullptr) {
      DEG_id_tag_update(&adt->action->id, ID_RECALC_ANIMATION);
    }
  }
  /* Deals with NLA and drivers.
   * Doesn't cause overhead for action updates, since object will receive
   * animation update after dependency graph flushes update from action to
   * all its users. */
  DEG_id_tag_update(id, ID_RECALC_ANIMATION);
}

/**
 * Delete container-like channels.
 *
 * This function may not delete everything in one run. Once an action slot has been deleted, it
 * will refuse to delete any groups; because deleting a slot deletes its channelbags, which in turn
 * contain the groups, any previously-selected group may be deleted along with the slot.
 *
 * \return true when another run is necessary after this one.
 */
static bool animchannels_delete_containers(const bContext *C, bAnimContext *ac)
{
  const eAnimFilter_Flags filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE |
                                    ANIMFILTER_SEL | ANIMFILTER_LIST_CHANNELS |
                                    ANIMFILTER_FOREDIT | ANIMFILTER_NODUPLIS);
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  ANIM_animdata_filter(ac, &anim_data, filter, ac->data, ac->datatype);

  bool must_skip_groups = false;
  bool has_skipped_group = false;

  /* Delete selected container-like channels and their underlying data. */
  for (bAnimListElem &ale : anim_data) {
    switch (ale.type) {
      case ANIMTYPE_ACTION_SLOT: {
        BLI_assert(ale.fcurve_owner_id);
        BLI_assert(ale.data);
        BLI_assert_msg(GS(ale.fcurve_owner_id->name) == ID_AC,
                       "fcurve_owner_id should be an Action");

        animrig::Action &action = reinterpret_cast<bAction *>(ale.fcurve_owner_id)->wrap();
        animrig::Slot &slot_to_remove = static_cast<ActionSlot *>(ale.data)->wrap();

        action.slot_remove(slot_to_remove);

        tag_update_animation_element(&ale);

        /* Subsequent groups should be skipped, and their deletion kept for
         * another run (if they even exist after this slot was deleted). */
        must_skip_groups = true;
        break;
      }

      case ANIMTYPE_GROUP: {
        if (must_skip_groups) {
          /* Another run of this function is needed to see if this group still
           * exists, and thus still needs deleting. */
          has_skipped_group = true;
          break;
        }

        bActionGroup *agrp = static_cast<bActionGroup *>(ale.data);
        AnimData *adt = ale.adt;

        /* Groups should always be part of an action. */
        if (adt == nullptr || adt->action == nullptr) {
          BLI_assert_unreachable();
          continue;
        }

        /* Layered actions.
         *
         * Note that the behavior here is different from deleting groups via
         * the Python API: in the Python API the fcurves that belonged to the
         * group remain, and just get ungrouped, whereas here they are deleted
         * along with the group. This difference in behavior is replicated
         * from legacy actions. */

        animrig::Channelbag &channelbag = agrp->channelbag->wrap();

        /* Remove all the fcurves in the group, which also automatically
         * deletes the group when the last fcurve is deleted. Since the group
         * is automatically deleted, we store the fcurve range ahead of time
         * so we don't have to worry about the memory disappearing out from
         * under us. */
        const int fcurve_range_start = agrp->fcurve_range_start;
        const int fcurve_range_length = agrp->fcurve_range_length;
        for (int i = 0; i < fcurve_range_length; i++) {
          channelbag.fcurve_remove(*channelbag.fcurve(fcurve_range_start));
        }

        DEG_id_tag_update_ex(CTX_data_main(C), &adt->action->id, ID_RECALC_ANIMATION);

        break;
      }

      case ANIMTYPE_NONE:
      case ANIMTYPE_ANIMDATA:
      case ANIMTYPE_SPECIALDATA__UNUSED:
      case ANIMTYPE_SUMMARY:
      case ANIMTYPE_SCENE:
      case ANIMTYPE_OBJECT:
      case ANIMTYPE_FCURVE:
      case ANIMTYPE_NLACONTROLS:
      case ANIMTYPE_NLACURVE:
      case ANIMTYPE_FILLACT_LAYERED:
      case ANIMTYPE_FILLACTD:
      case ANIMTYPE_FILLDRIVERS:
      case ANIMTYPE_DSMAT:
      case ANIMTYPE_DSLAM:
      case ANIMTYPE_DSCAM:
      case ANIMTYPE_DSCACHEFILE:
      case ANIMTYPE_DSCUR:
      case ANIMTYPE_DSSKEY:
      case ANIMTYPE_DSWOR:
      case ANIMTYPE_DSNTREE:
      case ANIMTYPE_DSPART:
      case ANIMTYPE_DSMBALL:
      case ANIMTYPE_DSARM:
      case ANIMTYPE_DSMESH:
      case ANIMTYPE_DSTEX:
      case ANIMTYPE_DSLAT:
      case ANIMTYPE_DSLINESTYLE:
      case ANIMTYPE_DSSPK:
      case ANIMTYPE_DSGPENCIL:
      case ANIMTYPE_DSMCLIP:
      case ANIMTYPE_DSHAIR:
      case ANIMTYPE_DSPOINTCLOUD:
      case ANIMTYPE_DSVOLUME:
      case ANIMTYPE_DSLIGHTPROBE:
      case ANIMTYPE_SHAPEKEY:
      case ANIMTYPE_GPLAYER:
      case ANIMTYPE_GREASE_PENCIL_DATABLOCK:
      case ANIMTYPE_GREASE_PENCIL_LAYER_GROUP:
      case ANIMTYPE_GREASE_PENCIL_LAYER:
      case ANIMTYPE_MASKDATABLOCK:
      case ANIMTYPE_MASKLAYER:
      case ANIMTYPE_NLATRACK:
      case ANIMTYPE_NLAACTION:
      case ANIMTYPE_PALETTE:
      case ANIMTYPE_NUM_TYPES:
        break;
    }
  }

  ANIM_animdata_freelist(&anim_data);

  return has_skipped_group;
}

void ED_anim_ale_fcurve_delete(bAnimContext &ac, bAnimListElem &ale)
{
  UNUSED_VARS_NDEBUG(ac);
  BLI_assert(ELEM(ale.type, ANIMTYPE_FCURVE, ANIMTYPE_NLACURVE));

  switch (ale.type) {
    case ANIMTYPE_FCURVE: {
      AnimData *adt = ale.adt;
      FCurve *fcu = static_cast<FCurve *>(ale.data);

      BLI_assert_msg((fcu->driver != nullptr) == (ac.datatype == ANIMCONT_DRIVERS),
                     "Expecting only driver F-Curves in the drivers editor");

      if (ale.fcurve_owner_id && GS(ale.fcurve_owner_id->name) == ID_AC) {
        /* F-Curves can be owned by Actions assigned to NLA strips, which
         * `animrig::animdata_fcurve_delete()` (below) cannot handle. */
        BLI_assert_msg(!fcu->driver, "Drivers are not expected to be owned by Actions");
        animrig::Action &action = reinterpret_cast<bAction *>(ale.fcurve_owner_id)->wrap();
        action_fcurve_remove(action, *fcu);
      }
      else if (fcu->driver || adt->action) {
        /* This function only works for drivers & directly-assigned Actions: */
        animrig::animdata_fcurve_delete(adt, fcu);
      }
      else {
        BLI_assert_unreachable();
      }
      break;
    }
    case ANIMTYPE_NLACURVE: {
      /* NLA Control Curve. */
      NlaStrip *strip = static_cast<NlaStrip *>(ale.owner);
      FCurve *fcu = static_cast<FCurve *>(ale.data);
      if (!BKE_nlastrip_controlcurve_remove(strip, fcu)) {
        printf("ERROR: Trying to delete NLA Control Curve for unknown property '%s'\n",
               fcu->rna_path().c_str());
      }
      break;
    }

    default:
      BLI_assert_unreachable();
  }

  tag_update_animation_element(&ale);
}

static wmOperatorStatus animchannels_delete_exec(bContext *C, wmOperator * /*op*/)
{
  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;

    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
    if (!arena.has_value()) {
      return OPERATOR_CANCELLED;
    }

    Vector<DataChannel *> datachannels_to_delete;
    const ChannelVisitRule visit_rule = ChannelVisitRule::SELECTED | ChannelVisitRule::VISIBLE |
                                        ChannelVisitRule::IGNORE_CHILDREN_OF_VISITED;
    foreach_channel(
        *arena->root(), visit_rule, [&datachannels_to_delete](AnimationChannel &channel) {
          /* We visit all children since deleting a summary channel should delete all child
           * channels. */
          const ChannelVisitRule data_visit_rule = ChannelVisitRule::DATACHANNEL |
                                                   ChannelVisitRule::DATA_EDITABLE;
          foreach_channel(channel, data_visit_rule, [&](AnimationChannel &child_channel) {
            BLI_assert(child_channel.type() == AnimationChannelType::DATA);
            datachannels_to_delete.append(static_cast<DataChannel *>(&child_channel));
          });
        });

    /* We have to track which data was freed because the same data may be present in different
     * channels.*/
    Set<void *> deleted_data;
    for (DataChannel *data_channel : datachannels_to_delete) {
      delete_datachannel_source(*data_channel, deleted_data);
    }
  }
  else {
    bAnimContext ac;
    ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
    int filter;

    /* get editor data */
    if (ANIM_animdata_get_context(C, &ac) == 0) {
      return OPERATOR_CANCELLED;
    }

    /* cannot delete in shapekey */
    if (ac.datatype == ANIMCONT_SHAPEKEY) {
      return OPERATOR_CANCELLED;
    }

    /* Do groups and other "summary/expander" types first (unless in Drivers mode, where there are
     * none), because the following loop will not find those channels. Also deleting an entire
     * group or slot will delete the channels they contain as well, so better avoid looping over
     * those in the same loop. */
    if (ac.datatype != ANIMCONT_DRIVERS) {
      /* Keep deleting container-like channels until there are no more to delete. */
      while (animchannels_delete_containers(C, &ac)) {
        /* Pass. */
      }
    }

    /* filter data */
    filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_SEL |
              ANIMFILTER_FOREDIT | ANIMFILTER_NODUPLIS);
    ANIM_animdata_filter(
        &ac, &anim_data, eAnimFilter_Flags(filter), ac.data, eAnimCont_Types(ac.datatype));

    /* delete selected data channels */
    for (bAnimListElem &ale : anim_data) {
      switch (ale.type) {
        case ANIMTYPE_FCURVE:
        case ANIMTYPE_NLACURVE:
          ED_anim_ale_fcurve_delete(ac, ale);
          break;

        case ANIMTYPE_GPLAYER: {
          /* Grease Pencil layer */
          bGPdata *gpd = reinterpret_cast<bGPdata *>(ale.id);
          bGPDlayer *gpl = static_cast<bGPDlayer *>(ale.data);

          /* try to delete the layer's data and the layer itself */
          BKE_annotations_layer_delete(gpd, gpl);
          ale.update = ANIM_UPDATE_DEPS;

          /* Free Grease Pencil data block when last annotation layer is removed, see: #112683. */
          if (gpd->flag & GP_DATA_ANNOTATIONS && gpd->layers.first_ == nullptr) {
            BKE_annotations_free_data(gpd, true);

            Scene *scene = CTX_data_scene(C);
            scene->gpd = nullptr;

            Main *bmain = CTX_data_main(C);
            BKE_id_free_us(bmain, gpd);
          }
          break;
        }
        case ANIMTYPE_GREASE_PENCIL_LAYER: {
          using namespace blender::bke::greasepencil;
          GreasePencil *grease_pencil = reinterpret_cast<GreasePencil *>(ale.id);
          Layer *layer = static_cast<Layer *>(ale.data);
          grease_pencil->remove_layer(*layer);
          DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
          break;
        }
        case ANIMTYPE_MASKLAYER: {
          /* Mask layer */
          Mask *mask = reinterpret_cast<Mask *>(ale.id);
          MaskLayer *masklay = static_cast<MaskLayer *>(ale.data);

          /* try to delete the layer's data and the layer itself */
          BKE_mask_layer_remove(mask, masklay);
          break;
        }
        case ANIMTYPE_NONE:
        case ANIMTYPE_ANIMDATA:
        case ANIMTYPE_SPECIALDATA__UNUSED:
        case ANIMTYPE_SUMMARY:
        case ANIMTYPE_SCENE:
        case ANIMTYPE_OBJECT:
        case ANIMTYPE_GROUP:
        case ANIMTYPE_NLACONTROLS:
        case ANIMTYPE_FILLACT_LAYERED:
        case ANIMTYPE_ACTION_SLOT:
        case ANIMTYPE_FILLACTD:
        case ANIMTYPE_FILLDRIVERS:
        case ANIMTYPE_DSMAT:
        case ANIMTYPE_DSLAM:
        case ANIMTYPE_DSCAM:
        case ANIMTYPE_DSCACHEFILE:
        case ANIMTYPE_DSCUR:
        case ANIMTYPE_DSSKEY:
        case ANIMTYPE_DSWOR:
        case ANIMTYPE_DSNTREE:
        case ANIMTYPE_DSPART:
        case ANIMTYPE_DSMBALL:
        case ANIMTYPE_DSARM:
        case ANIMTYPE_DSMESH:
        case ANIMTYPE_DSTEX:
        case ANIMTYPE_DSLAT:
        case ANIMTYPE_DSLINESTYLE:
        case ANIMTYPE_DSSPK:
        case ANIMTYPE_DSGPENCIL:
        case ANIMTYPE_DSMCLIP:
        case ANIMTYPE_DSHAIR:
        case ANIMTYPE_DSPOINTCLOUD:
        case ANIMTYPE_DSVOLUME:
        case ANIMTYPE_DSLIGHTPROBE:
        case ANIMTYPE_SHAPEKEY:
        case ANIMTYPE_GREASE_PENCIL_DATABLOCK:
        case ANIMTYPE_GREASE_PENCIL_LAYER_GROUP:
        case ANIMTYPE_MASKDATABLOCK:
        case ANIMTYPE_NLATRACK:
        case ANIMTYPE_NLAACTION:
        case ANIMTYPE_PALETTE:
        case ANIMTYPE_NUM_TYPES:
          break;
      }
    }

    ANIM_animdata_update(&ac, &anim_data);
    ANIM_animdata_freelist(&anim_data);
  }

  /* send notifier that things have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, nullptr);
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_REMOVED, nullptr);
  DEG_relations_tag_update(CTX_data_main(C));

  return OPERATOR_FINISHED;
}

static void ANIM_OT_channels_delete(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Delete Channels";
  ot->idname = "ANIM_OT_channels_delete";
  ot->description = "Delete all selected animation channels";

  /* API callbacks. */
  ot->exec = animchannels_delete_exec;
  ot->poll = animedit_poll_channels_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Set/Toggle Channel Flags Operator Utilities
 * \{ */

/* defines for setting animation-channel flags */
static const EnumPropertyItem prop_animchannel_setflag_types[] = {
    {ACHANNEL_SETFLAG_TOGGLE, "TOGGLE", 0, "Toggle", ""},
    {ACHANNEL_SETFLAG_CLEAR, "DISABLE", 0, "Disable", ""},
    {ACHANNEL_SETFLAG_ADD, "ENABLE", 0, "Enable", ""},
    {ACHANNEL_SETFLAG_INVERT, "INVERT", 0, "Invert", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

/* defines for set animation-channel settings */
/* TODO: could add some more types, but those are really quite dependent on the mode... */
static const EnumPropertyItem prop_animchannel_settings_types[] = {
    {ACHANNEL_SETTING_PROTECT, "PROTECT", 0, "Protect", ""},
    {ACHANNEL_SETTING_MUTE, "MUTE", 0, "Mute", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

/**
 * Set/clear a particular flag (setting) for all selected + visible channels
 * \param setting: the setting to modify.
 * \param mode: eAnimChannels_SetFlag.
 * \param onlysel: only selected channels get the flag set.
 *
 * TODO: enable a setting which turns flushing on/off?
 */
static void setflag_anim_channels(bAnimContext *ac,
                                  eAnimChannel_Settings setting,
                                  eAnimChannels_SetFlag mode,
                                  bool onlysel,
                                  bool flush)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  ListBaseT<bAnimListElem> all_data = {nullptr, nullptr};
  int filter;

  /* filter data that we need if flush is on */
  if (flush) {
    /* get list of all channels that selection may need to be flushed to
     * - hierarchy visibility needs to be ignored so that settings can get flushed
     *   "down" inside closed containers
     */
    filter = ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_CHANNELS;
    ANIM_animdata_filter(
        ac, &all_data, eAnimFilter_Flags(filter), ac->data, eAnimCont_Types(ac->datatype));
  }

  /* filter data that we're working on
   * - hierarchy matters if we're doing this from the channels region
   *   since we only want to apply this to channels we can "see",
   *   and have these affect their relatives
   * - but for Graph Editor, this gets used also from main region
   *   where hierarchy doesn't apply #21276.
   */
  if ((ac->spacetype == SPACE_GRAPH) && (ac->regiontype != RGN_TYPE_CHANNELS)) {
    /* graph editor (case 2) */
    filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_CHANNELS | ANIMFILTER_CURVE_VISIBLE |
              ANIMFILTER_FCURVESONLY | ANIMFILTER_NODUPLIS);
  }
  else {
    /* standard case */
    filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_LIST_CHANNELS |
              ANIMFILTER_NODUPLIS);
  }
  if (onlysel) {
    filter |= ANIMFILTER_SEL;
  }
  ANIM_animdata_filter(
      ac, &anim_data, eAnimFilter_Flags(filter), ac->data, eAnimCont_Types(ac->datatype));

  /* if toggling, check if disable or enable */
  if (mode == ACHANNEL_SETFLAG_TOGGLE) {
    /* default to turn all on, unless we encounter one that's on... */
    mode = ACHANNEL_SETFLAG_ADD;

    /* see if we should turn off instead... */
    for (bAnimListElem &ale : anim_data) {
      /* set the setting in the appropriate way (if available) */
      if (ANIM_channel_setting_get(ac, &ale, setting) > 0) {
        mode = ACHANNEL_SETFLAG_CLEAR;
        break;
      }
    }
  }

  /* apply the setting */
  for (bAnimListElem &ale : anim_data) {
    /* skip channel if setting is not available */
    if (ANIM_channel_setting_get(ac, &ale, setting) == -1) {
      continue;
    }

    /* set the setting in the appropriate way */
    ANIM_channel_setting_set(ac, &ale, setting, mode);
    tag_update_animation_element(&ale);

    /* if flush status... */
    if (flush) {
      ANIM_flush_setting_anim_channels(ac, &all_data, &ale, setting, mode);
    }
  }

  ANIM_animdata_freelist(&anim_data);
  all_data.free_no_destruct();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Set/Toggle Channel Flags Operators
 * \{ */

static std::optional<ed::animfilter::ChannelSettingKey> convert_to_new_setting_key(
    const eAnimChannel_Settings setting)
{
  using namespace ed::animfilter;
  switch (setting) {
    case ACHANNEL_SETTING_PROTECT:
      return ChannelSettingKey::LOCKED;
    case ACHANNEL_SETTING_MUTE:
      return ChannelSettingKey::EVALUATE;
    case ACHANNEL_SETTING_VISIBLE:
      return ChannelSettingKey::VISIBLE_ANIM_EDITOR;
    default:
      break;
  }
  return std::nullopt;
}

static void set_setting_anim_channels(ed::animfilter::ChannelArena &arena,
                                      eAnimChannels_SetFlag mode,
                                      const ed::animfilter::ChannelSettingKey key)
{
  using namespace ed::animfilter;
  /* Don't visit children of visited channels since they will already be modified
   * by `set_setting.  */
  const ChannelVisitRule visit_rule = ChannelVisitRule::VISIBLE | ChannelVisitRule::SELECTED |
                                      ChannelVisitRule::IGNORE_CHILDREN_OF_VISITED;
  if (mode == ACHANNEL_SETFLAG_TOGGLE) {
    mode = ACHANNEL_SETFLAG_CLEAR;
    foreach_channel(*arena.root(), visit_rule, [&](AnimationChannel &channel) {
      if (channel.channel_settings().get_state(key).value == ChannelSettingValue::OFF) {
        mode = ACHANNEL_SETFLAG_ADD;
      }
    });
  }

  foreach_channel(*arena.root(), visit_rule, [&](AnimationChannel &channel) {
    if (mode == ACHANNEL_SETFLAG_INVERT) {
      channel.set_setting(
          key, channel.channel_settings().get_state(key).value == ChannelSettingValue::OFF);
      return;
    }
    /* This ignores ACHANNEL_SETFLAG_EXTEND_RANGE on purpose since it has no meaning here. */
    channel.set_setting(key, mode == ACHANNEL_SETFLAG_ADD);
  });
}

static wmOperatorStatus animchannels_setflag_exec(bContext *C, wmOperator *op)
{
  eAnimChannels_SetFlag mode = eAnimChannels_SetFlag(RNA_enum_get(op->ptr, "mode"));
  const eAnimChannel_Settings setting = eAnimChannel_Settings(RNA_enum_get(op->ptr, "type"));

  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
    if (!arena.has_value()) {
      return OPERATOR_CANCELLED;
    }
    std::optional<ChannelSettingKey> key = convert_to_new_setting_key(setting);
    if (!key) {
      return OPERATOR_CANCELLED;
    }
    const ScrArea *area = CTX_wm_area(C);
    const ARegion *region = CTX_wm_region(C);
    const bool is_graph_main_region = area && region && area->spacetype == SPACE_GRAPH &&
                                      region->regiontype != RGN_TYPE_CHANNELS;
    if (is_graph_main_region) {
      /* The operator also runs in the graph editor main region for which the channel expansion
       * states don't matter, but we have to check editor visibility. */
      if (mode == ACHANNEL_SETFLAG_TOGGLE) {
        mode = ACHANNEL_SETFLAG_CLEAR;
        for (DataChannel *data_channel : arena->data_channels) {
          if (!data_channel->is_selected()) {
            continue;
          }
          if (!data_channel->is_setting_on(ChannelSettingKey::VISIBLE_ANIM_EDITOR)) {
            continue;
          }
          if (data_channel->channel_settings().get_state(*key).value == ChannelSettingValue::OFF) {
            mode = ACHANNEL_SETFLAG_ADD;
          }
        }
      }
      for (DataChannel *data_channel : arena->data_channels) {
        if (!data_channel->is_selected()) {
          continue;
        }
        if (!data_channel->is_setting_on(ChannelSettingKey::VISIBLE_ANIM_EDITOR)) {
          continue;
        }
        data_channel->set_setting(*key, mode == ACHANNEL_SETFLAG_ADD);
      }
    }
    else {
      set_setting_anim_channels(*arena, mode, *key);
    }
  }
  else {
    bAnimContext ac;
    /* get editor data */
    if (ANIM_animdata_get_context(C, &ac) == 0) {
      return OPERATOR_CANCELLED;
    }
    bool flush = true;
    /* check if setting is flushable */
    if (setting == ACHANNEL_SETTING_EXPAND) {
      flush = false;
    }
    setflag_anim_channels(&ac, setting, mode, true, flush);
  }

  /* send notifier that things have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, nullptr);

  return OPERATOR_FINISHED;
}

/* Duplicate of `ANIM_OT_channels_setting_toggle` for menu title only, weak! */
static void ANIM_OT_channels_setting_enable(wmOperatorType *ot)
{
  PropertyRNA *prop;

  /* identifiers */
  ot->name = "Enable Channel Setting";
  ot->idname = "ANIM_OT_channels_setting_enable";
  ot->description = "Enable specified setting on all selected animation channels";

  /* API callbacks. */
  ot->invoke = WM_menu_invoke;
  ot->exec = animchannels_setflag_exec;
  ot->poll = animedit_poll_channels_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* props */
  /* flag-setting mode */
  prop = RNA_def_enum(
      ot->srna, "mode", prop_animchannel_setflag_types, ACHANNEL_SETFLAG_ADD, "Mode", "");
  RNA_def_property_flag(prop, PROP_HIDDEN);
  /* setting to set */
  ot->prop = RNA_def_enum(ot->srna, "type", prop_animchannel_settings_types, 0, "Type", "");
}
/* Duplicate of `ANIM_OT_channels_setting_toggle` for menu title only, weak! */
static void ANIM_OT_channels_setting_disable(wmOperatorType *ot)
{
  PropertyRNA *prop;

  /* identifiers */
  ot->name = "Disable Channel Setting";
  ot->idname = "ANIM_OT_channels_setting_disable";
  ot->description = "Disable specified setting on all selected animation channels";

  /* API callbacks. */
  ot->invoke = WM_menu_invoke;
  ot->exec = animchannels_setflag_exec;
  ot->poll = animedit_poll_channels_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* props */
  /* flag-setting mode */
  prop = RNA_def_enum(
      ot->srna, "mode", prop_animchannel_setflag_types, ACHANNEL_SETFLAG_CLEAR, "Mode", "");
  RNA_def_property_flag(prop, PROP_HIDDEN); /* internal hack - don't expose */
  /* setting to set */
  ot->prop = RNA_def_enum(ot->srna, "type", prop_animchannel_settings_types, 0, "Type", "");
}

static void ANIM_OT_channels_setting_toggle(wmOperatorType *ot)
{
  PropertyRNA *prop;

  /* identifiers */
  ot->name = "Toggle Channel Setting";
  ot->idname = "ANIM_OT_channels_setting_toggle";
  ot->description = "Toggle specified setting on all selected animation channels";

  /* API callbacks. */
  ot->invoke = WM_menu_invoke;
  ot->exec = animchannels_setflag_exec;
  ot->poll = animedit_poll_channels_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* props */
  /* flag-setting mode */
  prop = RNA_def_enum(
      ot->srna, "mode", prop_animchannel_setflag_types, ACHANNEL_SETFLAG_TOGGLE, "Mode", "");
  RNA_def_property_flag(prop, PROP_HIDDEN); /* internal hack - don't expose */
  /* setting to set */
  ot->prop = RNA_def_enum(ot->srna, "type", prop_animchannel_settings_types, 0, "Type", "");
}

static void ANIM_OT_channels_editable_toggle(wmOperatorType *ot)
{
  PropertyRNA *prop;

  /* identifiers */
  ot->name = "Toggle Channel Editability";
  ot->idname = "ANIM_OT_channels_editable_toggle";
  ot->description = "Toggle editability of selected channels";

  /* API callbacks. */
  ot->exec = animchannels_setflag_exec;
  ot->poll = animedit_poll_channels_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* props */
  /* flag-setting mode */
  RNA_def_enum(
      ot->srna, "mode", prop_animchannel_setflag_types, ACHANNEL_SETFLAG_TOGGLE, "Mode", "");
  /* setting to set */
  prop = RNA_def_enum(
      ot->srna, "type", prop_animchannel_settings_types, ACHANNEL_SETTING_PROTECT, "Type", "");
  RNA_def_property_flag(prop, PROP_HIDDEN); /* internal hack - don't expose */
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Expand Channels Operator
 * \{ */

static wmOperatorStatus animchannels_expand_exec(bContext *C, wmOperator *op)
{
  bAnimContext ac;
  bool onlysel = true;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  /* only affect selected channels? */
  if (RNA_boolean_get(op->ptr, "all")) {
    onlysel = false;
  }

  /* modify setting */
  setflag_anim_channels(&ac, ACHANNEL_SETTING_EXPAND, ACHANNEL_SETFLAG_ADD, onlysel, false);

  /* send notifier that things have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, nullptr);

  return OPERATOR_FINISHED;
}

static void ANIM_OT_channels_expand(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Expand Channels";
  ot->idname = "ANIM_OT_channels_expand";
  ot->description = "Expand (open) all selected expandable animation channels";

  /* API callbacks. */
  ot->exec = animchannels_expand_exec;
  ot->poll = animedit_poll_channels_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* props */
  ot->prop = RNA_def_boolean(
      ot->srna, "all", true, "All", "Expand all channels (not just selected ones)");
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Collapse Channels Operator
 * \{ */

static wmOperatorStatus animchannels_collapse_exec(bContext *C, wmOperator *op)
{
  bAnimContext ac;
  bool onlysel = true;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  /* only affect selected channels? */
  if (RNA_boolean_get(op->ptr, "all")) {
    onlysel = false;
  }

  /* modify setting */
  setflag_anim_channels(&ac, ACHANNEL_SETTING_EXPAND, ACHANNEL_SETFLAG_CLEAR, onlysel, false);

  /* send notifier that things have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, nullptr);

  return OPERATOR_FINISHED;
}

static void ANIM_OT_channels_collapse(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Collapse Channels";
  ot->idname = "ANIM_OT_channels_collapse";
  ot->description = "Collapse (close) all selected expandable animation channels";

  /* API callbacks. */
  ot->exec = animchannels_collapse_exec;
  ot->poll = animedit_poll_channels_active;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* props */
  ot->prop = RNA_def_boolean(
      ot->srna, "all", true, "All", "Collapse all channels (not just selected ones)");
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Remove All "Empty" AnimData Blocks Operator
 *
 * We define "empty" AnimData blocks here as those which have all 3 of criteria:
 *
 * 1) No active action OR that active actions are empty
 *    Assuming that all legitimate entries will have an action,
 *    and that empty actions
 * 2) No NLA Tracks + NLA Strips
 *    Assuming that users haven't set up any of these as "placeholders"
 *    for convenience sake, and that most that exist were either unintentional
 *    or are no longer wanted
 * 3) No drivers
 * \{ */

static wmOperatorStatus animchannels_clean_empty_exec(bContext *C, wmOperator * /*op*/)
{
  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    /* In the new animfilter system this is guaranteed to be a no-op. Since the grouping is built
     * from existing datachannels, for any channels to be shown there has to be data. The
     * operator works on visible channels in order to delete the `AnimData`, however when there is
     * no data there also won't be any channels. If we figure out the usefulness of this operator,
     * we could re-introduce it by working on selected objects, otherwise it's probably best to
     * remove it. */
    return OPERATOR_CANCELLED;
  }
  bAnimContext ac;

  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  int filter;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  /* get animdata blocks */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_ANIMDATA |
            ANIMFILTER_NODUPLIS);
  ANIM_animdata_filter(
      &ac, &anim_data, eAnimFilter_Flags(filter), ac.data, eAnimCont_Types(ac.datatype));

  for (bAnimListElem &ale : anim_data) {
    ID *id = ale.id;
    AnimData *adt = static_cast<AnimData *>(ale.data);

    bool action_empty;
    bool nla_empty = false;
    bool drivers_empty = false;

    /* sanity checks */
    BLI_assert((id != nullptr) && (adt != nullptr));

    /* check if this is "empty" and can be deleted */
    /* (For now, there are only these 3 criteria) */

    /* 1) Assigned Action is empty, at least when it comes to this data-block. */
    if (adt->action) {
      using namespace blender::animrig;
      const Action &action = adt->action->wrap();
      /* This should not be using action.is_empty(), as this operator is not about cleaning up the
       * Action itself, but rather disassociating it from the animated ID when that ID is not being
       * animated by it. */
      action_empty = fcurves_for_action_slot(action, adt->slot_handle).is_empty();
    }
    else {
      action_empty = true;
    }

    /* 2) No NLA Tracks and/or NLA Strips */
    if (adt->nla_tracks.first_ == nullptr) {
      nla_empty = true;
    }
    else {
      /* empty tracks? */
      for (NlaTrack &nlt : adt->nla_tracks) {
        if (nlt.strips.first_) {
          /* stop searching, as we found one that actually had stuff we don't want lost
           * NOTE: nla_empty gets reset to false, as a previous track may have been empty
           */
          nla_empty = false;
          break;
        }
        if (nlt.strips.first_ == nullptr) {
          /* this track is empty, but another one may still have stuff in it, so can't break yet */
          nla_empty = true;
        }
      }
    }

    /* 3) Drivers */
    drivers_empty = (adt->drivers.first_ == nullptr);

    /* remove AnimData? */
    if (action_empty && nla_empty && drivers_empty) {
      BKE_animdata_free(id, true);
    }
  }

  /* free temp data */
  ANIM_animdata_freelist(&anim_data);

  /* send notifier that things have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, nullptr);
  WM_event_add_notifier(C, NC_ANIMATION | ND_NLA | NA_REMOVED, nullptr);

  return OPERATOR_FINISHED;
}

static void ANIM_OT_channels_clean_empty(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Remove Empty Animation Data";
  ot->idname = "ANIM_OT_channels_clean_empty";
  ot->description = "Delete all empty animation data containers from visible data-blocks";

  /* API callbacks. */
  ot->exec = animchannels_clean_empty_exec;
  ot->poll = animedit_poll_channels_nla_tweakmode_off;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Re-enable Disabled Operator
 * \{ */

static bool animchannels_enable_poll(bContext *C)
{
  ScrArea *area = CTX_wm_area(C);

  /* channels region test */
  /* TODO: could enhance with actually testing if channels region? */
  if (ELEM(nullptr, area, CTX_wm_region(C))) {
    return false;
  }

  /* animation editor test - Action/Dope-sheet/etc. and Graph only */
  if (ELEM(area->spacetype, SPACE_ACTION, SPACE_GRAPH) == 0) {
    return false;
  }

  return true;
}

static wmOperatorStatus animchannels_enable_exec(bContext *C, wmOperator * /*op*/)
{
  bAnimContext ac;

  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  int filter;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  /* filter data */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_NODUPLIS | ANIMFILTER_FCURVESONLY);
  ANIM_animdata_filter(
      &ac, &anim_data, eAnimFilter_Flags(filter), ac.data, eAnimCont_Types(ac.datatype));

  /* loop through filtered data and clean curves */
  for (bAnimListElem &ale : anim_data) {
    FCurve *fcu = static_cast<FCurve *>(ale.data);

    /* for drivers, let's do the same too */
    if (fcu->driver) {
      fcu->driver->flag &= ~DRIVER_FLAG_INVALID;
    }

    /* tag everything for updates - in particular, this is needed to get drivers working again */
    ale.update |= ANIM_UPDATE_DEPS;
  }

  ANIM_animdata_update(&ac, &anim_data);
  ANIM_animdata_freelist(&anim_data);

  /* send notifier that things have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, nullptr);

  return OPERATOR_FINISHED;
}

static void ANIM_OT_channels_fcurves_enable(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Revive Disabled F-Curves";
  ot->idname = "ANIM_OT_channels_fcurves_enable";
  ot->description = "Clear 'disabled' tag from all F-Curves to get broken F-Curves working again";

  /* API callbacks. */
  ot->exec = animchannels_enable_exec;
  ot->poll = animchannels_enable_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Select Filter Text-box Operator
 * \{ */

/* XXX: make this generic? */
static bool animchannels_select_filter_poll(bContext *C)
{
  ScrArea *area = CTX_wm_area(C);

  if (area == nullptr) {
    return false;
  }

  /* animation editor with dope-sheet */
  return ELEM(area->spacetype, SPACE_ACTION, SPACE_GRAPH, SPACE_NLA);
}

static wmOperatorStatus animchannels_select_filter_invoke(bContext *C,
                                                          wmOperator * /*op*/,
                                                          const wmEvent * /*event*/)
{
  ScrArea *area = CTX_wm_area(C);
  ARegion *region_channels = BKE_area_find_region_type(area, RGN_TYPE_CHANNELS);

  /* Show the channel region if it's hidden. This means that direct activation of the input field
   * is impossible, as it may not exist yet. For that reason, the actual activation is deferred to
   * the modal callback function; by the time it runs, the screen has been redrawn and the UI
   * element is there to activate. */
  if (region_channels->flag & RGN_FLAG_HIDDEN) {
    ED_region_toggle_hidden(C, area, region_channels);
    ED_region_tag_redraw(region_channels);
  }
  bAnimContext ac;
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  ED_region_activate_rna_prop(C, area, region_channels, ac.ads, "filter_text");

  return OPERATOR_FINISHED;
}

static void ANIM_OT_channels_select_filter(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Filter Channels";
  ot->idname = "ANIM_OT_channels_select_filter";
  ot->description =
      "Start entering text which filters the set of channels shown to only include those with "
      "matching names";

  /* callbacks */
  ot->invoke = animchannels_select_filter_invoke;
  ot->poll = animchannels_select_filter_poll;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Select All Operator
 * \{ */

/**
 * Get the space's #bDopeSheet struct. Contrary to the name, this struct is also used by the
 * graph editor.
 */
static bDopeSheet *get_dopesheet_data_from_space(bContext &C)
{
  ScrArea *area = CTX_wm_area(&C);
  switch (area->spacetype) {
    case SPACE_ACTION: {
      SpaceAction *space = CTX_wm_space_action(&C);
      return &space->ads;
    }
    case SPACE_GRAPH: {
      SpaceGraph *space = CTX_wm_space_graph(&C);
      return space->ads;
    }
  }
  return nullptr;
}

static void select_all_channels(const bContext &C,
                                ed::animfilter::ChannelArena &channels,
                                const bool select)
{
  using namespace ed::animfilter;
  if (!channels.root()) {
    return;
  }

  const bool do_sync_to_secondary = do_sync_channel_selection_to_secondary(channels.filters);
  /* When the summary is shown, its collapsed state hides the other channels. Selecting the summary
   * itself is a no-op. */
  const SpaceAction *saction = CTX_wm_space_action(&C);
  const bool show_summary = saction && (saction->ads.filterflag & ADS_FILTER_SUMMARY);

  foreach_expanded(
      *channels.root(), show_summary, [&](AnimationChannel &channel, int /* row_index */) {
        channel.set_selected(C, select, do_sync_to_secondary);
      });
}

static wmOperatorStatus animchannels_selectall_exec(bContext *C, wmOperator *op)
{
  bAnimContext ac;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
    if (!arena.has_value()) {
      return OPERATOR_CANCELLED;
    }
    const int action = RNA_enum_get(op->ptr, "action");
    switch (action) {
      case SEL_TOGGLE: {
        bool select = true;
        for (DataChannel *data_channel : arena->data_channels) {
          if (data_channel->is_selected()) {
            select = false;
            break;
          }
        }
        if (select) {
          for (SummaryChannel *summary_channel : arena->summary_channels) {
            if (summary_channel->is_selected()) {
              select = false;
              break;
            }
          }
        }
        select_all_channels(*C, *arena, select);
        break;
      }
      case SEL_SELECT: {
        select_all_channels(*C, *arena, true);
        break;
      }
      case SEL_DESELECT: {
        select_all_channels(*C, *arena, false);
        break;
      }
      case SEL_INVERT: {
        const bool do_selection_syncing = do_sync_channel_selection_to_secondary(arena->filters);
        for (DataChannel *data_channel : arena->data_channels) {
          data_channel->set_selected(*C, !data_channel->is_selected(), do_selection_syncing);
        }
        for (SummaryChannel *summary_channel : arena->summary_channels) {
          summary_channel->set_selected(*C, !summary_channel->is_selected(), do_selection_syncing);
        }
        break;
      }
      default:
        BLI_assert_unreachable();
        break;
    }
  }
  else {
    /* 'standard' behavior - check if selected, then apply relevant selection */
    const int action = RNA_enum_get(op->ptr, "action");
    switch (action) {
      case SEL_TOGGLE:
        ANIM_anim_channels_select_toggle(&ac);
        break;
      case SEL_SELECT:
        ANIM_anim_channels_select_set(&ac, ACHANNEL_SETFLAG_ADD);
        break;
      case SEL_DESELECT:
        ANIM_anim_channels_select_set(&ac, ACHANNEL_SETFLAG_CLEAR);
        break;
      case SEL_INVERT:
        ANIM_anim_channels_select_set(&ac, ACHANNEL_SETFLAG_INVERT);
        break;
      default:
        BLI_assert(0);
        break;
    }
  }

  /* send notifier that things have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN | NA_SELECTED, nullptr);

  return OPERATOR_FINISHED;
}

static void ANIM_OT_channels_select_all(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Select All";
  ot->idname = "ANIM_OT_channels_select_all";
  ot->description = "Toggle selection of all animation channels";

  /* API callbacks. */
  ot->exec = animchannels_selectall_exec;
  ot->poll = animedit_poll_channels_nla_tweakmode_off;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* properties */
  WM_operator_properties_select_all(ot);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Box Select Operator
 * \{ */

static void box_select_anim_channels(bAnimContext *ac, const rcti &rect, short selectmode)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  int filter;

  SpaceNla *snla = reinterpret_cast<SpaceNla *>(ac->sl);
  View2D *v2d = &ac->region->v2d;
  rctf rectf;

  /* convert border-region to view coordinates */
  ui::view2d_region_to_view(v2d, rect.xmin, rect.ymin + 2, &rectf.xmin, &rectf.ymin);
  ui::view2d_region_to_view(v2d, rect.xmax, rect.ymax - 2, &rectf.xmax, &rectf.ymax);

  /* filter data */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_LIST_CHANNELS);

  ANIM_animdata_filter(
      ac, &anim_data, eAnimFilter_Flags(filter), ac->data, eAnimCont_Types(ac->datatype));

  float ymax;
  if (ac->datatype == ANIMCONT_NLA) {
    ymax = NLATRACK_FIRST_TOP(ac);
  }
  else {
    ymax = ANIM_UI_get_first_channel_top(v2d);
  }

  /* loop over data, doing box select */
  for (bAnimListElem &ale : anim_data) {
    float ymin;

    if (ac->datatype == ANIMCONT_NLA) {
      ymin = ymax - NLATRACK_STEP(snla);
    }
    else {
      ymin = ymax - ANIM_UI_get_channel_step();
    }

    /* if channel is within border-select region, alter it */
    if (ymax >= rectf.ymin && ymin <= rectf.ymax) {
      /* set selection flags only */
      ANIM_channel_setting_set(
          ac, &ale, ACHANNEL_SETTING_SELECT, eAnimChannels_SetFlag(selectmode));

      /* type specific actions */
      switch (ale.type) {
        case ANIMTYPE_GROUP: {
          bActionGroup *agrp = static_cast<bActionGroup *>(ale.data);
          select_pchan_for_action_group(ac, agrp, &ale, true);
          /* always clear active flag after doing this */
          agrp->flag &= ~AGRP_ACTIVE;
          break;
        }
        case ANIMTYPE_NLATRACK: {
          NlaTrack *nlt = static_cast<NlaTrack *>(ale.data);

          /* for now, it's easier just to do this here manually, as defining a new type
           * currently adds complications when doing other stuff
           */
          ACHANNEL_SET_FLAG(nlt, selectmode, NLATRACK_SELECTED);
          break;
        }
        case ANIMTYPE_ACTION_SLOT: {
          using namespace blender::animrig;
          Slot *slot = static_cast<Slot *>(ale.data);
          templated_selection_state_update(*slot, eAnimChannels_SetFlag(selectmode));
          break;
        }
        case ANIMTYPE_NONE:
        case ANIMTYPE_ANIMDATA:
        case ANIMTYPE_SPECIALDATA__UNUSED:
        case ANIMTYPE_SUMMARY:
        case ANIMTYPE_SCENE:
        case ANIMTYPE_OBJECT:
        case ANIMTYPE_FCURVE:
        case ANIMTYPE_NLACONTROLS:
        case ANIMTYPE_NLACURVE:
        case ANIMTYPE_FILLACT_LAYERED:
        case ANIMTYPE_FILLACTD:
        case ANIMTYPE_FILLDRIVERS:
        case ANIMTYPE_DSMAT:
        case ANIMTYPE_DSLAM:
        case ANIMTYPE_DSCAM:
        case ANIMTYPE_DSCACHEFILE:
        case ANIMTYPE_DSCUR:
        case ANIMTYPE_DSSKEY:
        case ANIMTYPE_DSWOR:
        case ANIMTYPE_DSNTREE:
        case ANIMTYPE_DSPART:
        case ANIMTYPE_DSMBALL:
        case ANIMTYPE_DSARM:
        case ANIMTYPE_DSMESH:
        case ANIMTYPE_DSTEX:
        case ANIMTYPE_DSLAT:
        case ANIMTYPE_DSLINESTYLE:
        case ANIMTYPE_DSSPK:
        case ANIMTYPE_DSGPENCIL:
        case ANIMTYPE_DSMCLIP:
        case ANIMTYPE_DSHAIR:
        case ANIMTYPE_DSPOINTCLOUD:
        case ANIMTYPE_DSVOLUME:
        case ANIMTYPE_DSLIGHTPROBE:
        case ANIMTYPE_SHAPEKEY:
        case ANIMTYPE_GPLAYER:
        case ANIMTYPE_GREASE_PENCIL_DATABLOCK:
        case ANIMTYPE_GREASE_PENCIL_LAYER_GROUP:
        case ANIMTYPE_GREASE_PENCIL_LAYER:
        case ANIMTYPE_MASKDATABLOCK:
        case ANIMTYPE_MASKLAYER:
        case ANIMTYPE_NLAACTION:
        case ANIMTYPE_PALETTE:
        case ANIMTYPE_NUM_TYPES:
          break;
      }
    }

    /* set minimum extent to be the maximum of the next channel */
    ymax = ymin;
  }

  /* cleanup */
  ANIM_animdata_freelist(&anim_data);
}

static wmOperatorStatus animchannels_box_select_exec(bContext *C, wmOperator *op)
{
  bAnimContext ac;
  rcti rect;
  short selectmode = 0;
  const bool select = !RNA_boolean_get(op->ptr, "deselect");
  const bool extend = RNA_boolean_get(op->ptr, "extend");

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  /* get settings from operator */
  WM_operator_properties_border_to_rcti(op, &rect);

  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
    if (!arena.has_value()) {
      return OPERATOR_CANCELLED;
    }
    if (!arena->root()) {
      return OPERATOR_CANCELLED;
    }
    if (!extend) {
      select_all_channels(*C, *arena, false);
    }
    ARegion *region = CTX_wm_region(C);
    const float channel_step = ANIM_UI_get_channel_step();
    const float first_channel = ANIM_UI_get_first_channel_top(&region->v2d);

    const float v2d_y_start = ui::view2d_region_to_view_y(&region->v2d, rect.ymin);
    const float v2d_y_end = ui::view2d_region_to_view_y(&region->v2d, rect.ymax);

    const bool do_selection_syncing = do_sync_channel_selection_to_secondary(arena->filters);
    bDopeSheet *dope_sheet = get_dopesheet_data_from_space(*C);
    if (!dope_sheet) {
      BLI_assert_unreachable();
      return OPERATOR_CANCELLED;
    }
    bool show_summary = false;
    if (CTX_wm_area(C)->spacetype == SPACE_ACTION) {
      show_summary = dope_sheet->filterflag & ADS_FILTER_SUMMARY;
    }
    foreach_expanded(*arena->root(), show_summary, [&](AnimationChannel &channel, int row_index) {
      const float row_top = first_channel - row_index * channel_step;
      if (v2d_y_start < row_top && v2d_y_end > row_top - channel_step) {
        channel.set_selected(*C, select, do_selection_syncing);
      }
    });
  }
  else {
    if (!extend) {
      ANIM_anim_channels_select_set(&ac, ACHANNEL_SETFLAG_CLEAR);
    }

    if (select) {
      selectmode = ACHANNEL_SETFLAG_ADD;
    }
    else {
      selectmode = ACHANNEL_SETFLAG_CLEAR;
    }

    /* apply box_select animation channels */
    box_select_anim_channels(&ac, rect, selectmode);
  }

  /* send notifier that things have changed */
  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN | NA_SELECTED, nullptr);

  return OPERATOR_FINISHED;
}

static void ANIM_OT_channels_select_box(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Box Select";
  ot->idname = "ANIM_OT_channels_select_box";
  ot->description = "Select all animation channels within the specified region";

  /* API callbacks. */
  ot->invoke = WM_gesture_box_invoke;
  ot->exec = animchannels_box_select_exec;
  ot->modal = WM_gesture_box_modal;
  ot->cancel = WM_gesture_box_cancel;

  ot->poll = animedit_poll_channels_nla_tweakmode_off;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* rna */
  WM_operator_properties_gesture_box_select(ot);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Rename Channel Operator
 *
 * Allow renaming some channels by clicking on them.
 * \{ */

static bool rename_anim_channels(bAnimContext *ac, int channel_index)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  const bAnimChannelType *acf;
  bAnimListElem *ale;
  int filter;
  bool success = false;

  /* Filter relevant channels (note that grease-pencil/annotations are not displayed in Graph
   * Editor). */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_LIST_CHANNELS);
  if (ELEM(ac->datatype, ANIMCONT_FCURVES, ANIMCONT_NLA)) {
    filter |= ANIMFILTER_FCURVESONLY;
  }
  ANIM_animdata_filter(
      ac, &anim_data, eAnimFilter_Flags(filter), ac->data, eAnimCont_Types(ac->datatype));

  /* Get channel that was clicked on from index. */
  ale = static_cast<bAnimListElem *>(BLI_findlink(&anim_data, channel_index));
  if (ale == nullptr) {
    /* channel not found */
    if (G.debug & G_DEBUG) {
      printf("Error: animation channel (index = %d) not found in rename_anim_channels()\n",
             channel_index);
    }

    ANIM_animdata_freelist(&anim_data);
    return false;
  }

  /* Don't allow renaming linked/liboverride channels. */
  if (ale->fcurve_owner_id != nullptr &&
      (!ID_IS_EDITABLE(ale->fcurve_owner_id) || ID_IS_OVERRIDE_LIBRARY(ale->fcurve_owner_id)))
  {
    ANIM_animdata_freelist(&anim_data);
    return false;
  }
  if (ale->id != nullptr) {
    if (!ID_IS_EDITABLE(ale->id)) {
      ANIM_animdata_freelist(&anim_data);
      return false;
    }
    /* There is one exception to not allowing renaming on liboverride channels: locally-inserted
     * NLA tracks. */
    if (ID_IS_OVERRIDE_LIBRARY(ale->id)) {
      switch (ale->type) {
        case ANIMTYPE_NLATRACK: {
          NlaTrack *nlt = static_cast<NlaTrack *>(ale->data);
          if ((nlt->flag & NLATRACK_OVERRIDELIBRARY_LOCAL) == 0) {
            ANIM_animdata_freelist(&anim_data);
            return false;
          }
          break;
        }
        default:
          ANIM_animdata_freelist(&anim_data);
          return false;
      }
    }
  }

  /* check that channel can be renamed */
  acf = ANIM_channel_get_typeinfo(ale);
  if (acf && acf->name_prop) {
    PointerRNA ptr;
    PropertyRNA *prop;

    /* ok if we can get name property to edit from this channel */
    if (acf->name_prop(ale, &ptr, &prop)) {
      /* Actually showing the rename text-field is done on redraw,
       * so here we just store the index of this channel in the
       * dope-sheet data, which will get utilized when drawing the channel.
       *
       * +1 factor is for backwards compatibility issues. */
      if (ac->ads) {
        ac->ads->renameIndex = channel_index + 1;
        success = true;
      }
    }
  }

  /* free temp data and tag for refresh */
  ANIM_animdata_freelist(&anim_data);
  ED_region_tag_redraw(ac->region);
  return success;
}

static int animchannels_channel_get(bAnimContext *ac, const int mval[2])
{
  ARegion *region;
  View2D *v2d;
  int channel_index;
  float x, y;

  /* get useful pointers from animation context data */
  region = ac->region;
  v2d = &region->v2d;

  /* Figure out which channel user clicked in. */
  ui::view2d_region_to_view(v2d, mval[0], mval[1], &x, &y);

  if (ac->datatype == ANIMCONT_NLA) {
    SpaceNla *snla = reinterpret_cast<SpaceNla *>(ac->sl);
    ui::view2d_listview_view_to_cell(NLATRACK_NAMEWIDTH,
                                     NLATRACK_STEP(snla),
                                     0,
                                     NLATRACK_FIRST_TOP(ac),
                                     x,
                                     y,
                                     nullptr,
                                     &channel_index);
  }
  else {
    ui::view2d_listview_view_to_cell(ANIM_UI_get_channel_name_width(),
                                     ANIM_UI_get_channel_step(),
                                     0,
                                     ANIM_UI_get_first_channel_top(v2d),
                                     x,
                                     y,
                                     nullptr,
                                     &channel_index);
  }

  return channel_index;
}

static wmOperatorStatus animchannels_rename_invoke(bContext *C,
                                                   wmOperator * /*op*/,
                                                   const wmEvent *event)
{
  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    /* This is handled by the tree view. */
    return OPERATOR_CANCELLED;
  }
  bAnimContext ac;
  int channel_index;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  channel_index = animchannels_channel_get(&ac, event->mval);

  /* handle click */
  if (rename_anim_channels(&ac, channel_index)) {
    WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN | NA_RENAME, nullptr);
    return OPERATOR_FINISHED;
  }

  /* allow event to be handled by selectall operator */
  return OPERATOR_PASS_THROUGH;
}

static void ANIM_OT_channels_rename(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Rename Channel";
  ot->idname = "ANIM_OT_channels_rename";
  ot->description = "Rename animation channel under mouse";

  /* API callbacks. */
  ot->invoke = animchannels_rename_invoke;
  ot->poll = animedit_poll_channels_active;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Select Channel Keyframes Operator (Internal Logic)
 * \{ */

/* Handle selection changes due to clicking on channels. Settings will get caught by UI code... */

static int click_select_channel_scene(bAnimListElem *ale, const eEditKeyframes_Select selectmode)
{
  Scene *sce = static_cast<Scene *>(ale->data);
  AnimData *adt = sce->adt;

  /* set selection status */
  if (selectmode == SELECT_INVERT) {
    /* swap select */
    sce->flag ^= SCE_DS_SELECTED;
    if (adt) {
      adt->flag ^= ADT_UI_SELECTED;
    }
  }
  else {
    sce->flag |= SCE_DS_SELECTED;
    if (adt) {
      adt->flag |= ADT_UI_SELECTED;
    }
  }
  return (ND_ANIMCHAN | NA_SELECTED);
}

/* Return whether active channel of given type is present. */
static bool animchannel_has_active_of_type(bAnimContext *ac, const eAnim_ChannelType type)
{
  ListBaseT<bAnimListElem> anim_data = anim_channels_for_selection(ac);
  bool is_active_found = false;

  for (bAnimListElem &ale : anim_data) {
    if (ale.type != type) {
      continue;
    }
    is_active_found = ANIM_is_active_channel(&ale);
    if (is_active_found) {
      break;
    }
  }

  ANIM_animdata_freelist(&anim_data);
  return is_active_found;
}

/* Select channels that lies between active channel and cursor_elem. */
static void animchannel_select_range(bAnimContext *ac, bAnimListElem *cursor_elem)
{
  ListBaseT<bAnimListElem> anim_data = anim_channels_for_selection(ac);
  bool in_selection_range = false;

  for (bAnimListElem &ale : anim_data) {

    /* Allow selection when active channel and `cursor_elem` are of same type. */
    if (ale.type != cursor_elem->type) {
      continue;
    }

    const bool is_cursor_elem = (ale.data == cursor_elem->data);
    const bool is_active_elem = ANIM_is_active_channel(&ale);

    /* Restrict selection when active element is not found and group-channels are excluded from the
     * selection. */
    if (is_active_elem || is_cursor_elem) {
      /* Select first and last element from the range. Reverse selection status on extremes. */
      ANIM_channel_setting_set(ac, &ale, ACHANNEL_SETTING_SELECT, ACHANNEL_SETFLAG_ADD);
      in_selection_range = !in_selection_range;
      if (ale.type == ANIMTYPE_GROUP) {
        select_pchan_for_action_group(ac, static_cast<bActionGroup *>(ale.data), &ale, false);
      }
    }
    else if (in_selection_range) {
      /* Select elements between the range. */
      ANIM_channel_setting_set(ac, &ale, ACHANNEL_SETTING_SELECT, ACHANNEL_SETFLAG_ADD);
      if (ale.type == ANIMTYPE_GROUP) {
        select_pchan_for_action_group(ac, static_cast<bActionGroup *>(ale.data), &ale, false);
      }
    }

    if (is_active_elem && is_cursor_elem) {
      /* Selection range is only one element when active channel and clicked channel are same. So
       * exit out of the loop when this condition is hit. */
      break;
    }
  }

  ANIM_animdata_freelist(&anim_data);
}

static int click_select_channel_object(bContext *C,
                                       bAnimContext *ac,
                                       bAnimListElem *ale,
                                       const eEditKeyframes_Select selectmode)
{
  using namespace blender::ed;
  const Main *bmain = CTX_data_main(C);
  Scene *scene = ac->scene;
  ViewLayer *view_layer = ac->view_layer;
  Base *base = static_cast<Base *>(ale->data);
  Object *ob = base->object;
  AnimData *adt = ob->adt;

  if ((base->flag & BASE_SELECTABLE) == 0) {
    return 0;
  }

  if (selectmode == SELECT_INVERT) {
    /* swap select */
    object::base_select(base, object::BA_INVERT);

    if (adt) {
      adt->flag ^= ADT_UI_SELECTED;
    }
  }
  else if (selectmode == SELECT_EXTEND_RANGE) {
    ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_EXTEND_RANGE);
    animchannel_select_range(ac, ale);
  }
  else {
    /* deselect all */
    ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_CLEAR);
    BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
    /* TODO: should this deselect all other types of channels too? */
    for (Base &b : *BKE_view_layer_object_bases_get(view_layer)) {
      object::base_select(&b, object::BA_DESELECT);
      if (b.object->adt) {
        b.object->adt->flag &= ~(ADT_UI_SELECTED | ADT_UI_ACTIVE);
      }
    }

    /* select object now */
    object::base_select(base, object::BA_SELECT);
    if (adt) {
      adt->flag |= ADT_UI_SELECTED;
    }
  }

  /* Change active object - regardless of whether it is now selected, see: #37883.
   *
   * Ensure we exit edit-mode on whatever object was active before
   * to avoid getting stuck there, see: #48747. */
  object::base_activate_with_mode_exit_if_needed(C, base); /* adds notifier */

  /* Similar to outliner, do not change active element when selecting elements in range. */
  if ((adt) && (adt->flag & ADT_UI_SELECTED) && (selectmode != SELECT_EXTEND_RANGE)) {
    adt->flag |= ADT_UI_ACTIVE;
  }

  return (ND_ANIMCHAN | NA_SELECTED);
}

static int click_select_channel_dummy(bAnimContext *ac,
                                      bAnimListElem *ale,
                                      const eEditKeyframes_Select selectmode)
{
  if (ale->adt == nullptr) {
    return 0;
  }

  /* select/deselect */
  if (selectmode == SELECT_INVERT) {
    /* inverse selection status of this AnimData block only */
    ale->adt->flag ^= ADT_UI_SELECTED;
  }
  else if (selectmode == SELECT_EXTEND_RANGE) {
    ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_EXTEND_RANGE);
    animchannel_select_range(ac, ale);
  }
  else {
    /* select AnimData block by itself */
    ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_CLEAR);
    ale->adt->flag |= ADT_UI_SELECTED;
  }

  /* Similar to outliner, do not change active element when selecting elements in range. */
  if ((ale->adt->flag & ADT_UI_SELECTED) && (selectmode != SELECT_EXTEND_RANGE)) {
    ale->adt->flag |= ADT_UI_ACTIVE;
  }

  return (ND_ANIMCHAN | NA_SELECTED);
}

static int click_select_channel_group(bAnimContext *ac,
                                      bAnimListElem *ale,
                                      const eEditKeyframes_Select selectmode,
                                      const int filter)
{
  bActionGroup *agrp = static_cast<bActionGroup *>(ale->data);
  Object *ob = nullptr;
  bPoseChannel *pchan = nullptr;

  /* Armatures-Specific Feature:
   * Since groups are used to collect F-Curves of the same Bone by default
   * (via Keying Sets) so that they can be managed better, we try to make
   * things here easier for animators by mapping group selection to bone
   * selection.
   *
   * Only do this if "Only Selected" dope-sheet filter is not active, or else it
   * becomes too unpredictable/tricky to manage
   */
  if ((ac->filters.flag & ADS_FILTER_ONLYSEL) == 0) {
    if ((ale->id) && (GS(ale->id->name) == ID_OB)) {
      ob = reinterpret_cast<Object *>(ale->id);

      if (ob->type == OB_ARMATURE) {
        /* Assume for now that any group with corresponding name is what we want
         * (i.e. for an armature whose location is animated, things would break
         * if the user were to add a bone named "Location").
         *
         * TODO: check the first F-Curve or so to be sure...
         */
        pchan = BKE_pose_channel_find_name(ob->pose, agrp->name);
      }
    }
  }

  /* select/deselect group */
  if (selectmode == SELECT_INVERT) {
    /* inverse selection status of this group only */
    agrp->flag ^= AGRP_SELECTED;
  }
  else if (selectmode == SELECT_EXTEND_RANGE) {
    ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_EXTEND_RANGE);
    animchannel_select_range(ac, ale);
  }
  else if (selectmode == SELECT_CHILDREN) {
    /* select all in group (and deselect everything else) */
    FCurve *fcu;

    /* deselect all other channels */
    ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_CLEAR);
    if (pchan) {
      ED_pose_deselect_all(ob, SEL_DESELECT, false);
    }

    /* only select channels in group and group itself */
    for (fcu = agrp->channels.first(); fcu && fcu->grp == agrp; fcu = fcu->next) {
      fcu->flag |= FCURVE_SELECTED;
    }
    agrp->flag |= AGRP_SELECTED;
  }
  else {
    /* select group by itself */
    ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_CLEAR);
    if (pchan) {
      ED_pose_deselect_all(ob, SEL_DESELECT, false);
    }

    agrp->flag |= AGRP_SELECTED;
  }

  /* if group is selected now, make group the 'active' one in the visible list.
   * Similar to outliner, do not change active element when selecting elements in range. */
  if (agrp->flag & AGRP_SELECTED) {
    if (selectmode != SELECT_EXTEND_RANGE) {
      ANIM_set_active_channel(ac,
                              ac->data,
                              eAnimCont_Types(ac->datatype),
                              eAnimFilter_Flags(filter),
                              agrp,
                              ANIMTYPE_GROUP);
      if (pchan) {
        ED_pose_bone_select(ob, pchan, true, true);
      }
    }
  }
  else {
    if (selectmode != SELECT_EXTEND_RANGE) {
      ANIM_set_active_channel(ac,
                              ac->data,
                              eAnimCont_Types(ac->datatype),
                              eAnimFilter_Flags(filter),
                              nullptr,
                              ANIMTYPE_GROUP);
      if (pchan) {
        ED_pose_bone_select(ob, pchan, false, true);
      }
    }
  }

  return (ND_ANIMCHAN | NA_SELECTED);
}

static int click_select_channel_fcurve(bAnimContext *ac,
                                       bAnimListElem *ale,
                                       const eEditKeyframes_Select selectmode,
                                       const int filter)
{
  FCurve *fcu = static_cast<FCurve *>(ale->data);

  /* select/deselect */
  if (selectmode == SELECT_INVERT) {
    /* inverse selection status of this F-Curve only */
    fcu->flag ^= FCURVE_SELECTED;
  }
  else if (selectmode == SELECT_EXTEND_RANGE) {
    ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_EXTEND_RANGE);
    animchannel_select_range(ac, ale);
  }
  else {
    /* select F-Curve by itself */
    ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_CLEAR);
    fcu->flag |= FCURVE_SELECTED;
  }

  /* if F-Curve is selected now, make F-Curve the 'active' one in the visible list.
   * Similar to outliner, do not change active element when selecting elements in range. */
  if ((fcu->flag & FCURVE_SELECTED) && (selectmode != SELECT_EXTEND_RANGE)) {
    ANIM_set_active_channel(ac,
                            ac->data,
                            eAnimCont_Types(ac->datatype),
                            eAnimFilter_Flags(filter),
                            fcu,
                            eAnim_ChannelType(ale->type));
  }

  return (ND_ANIMCHAN | NA_SELECTED);
}
static int click_select_channel_action_slot(bAnimContext *ac,
                                            bAnimListElem *ale,
                                            eEditKeyframes_Select selectmode)
{
  BLI_assert_msg(GS(ale->fcurve_owner_id->name) == ID_AC,
                 "fcurve_owner_id of an Action Slot should be an Action");
  animrig::Action *action = reinterpret_cast<animrig::Action *>(ale->fcurve_owner_id);
  animrig::Slot *slot = static_cast<animrig::Slot *>(ale->data);

  if (selectmode == SELECT_INVERT) {
    selectmode = slot->is_selected() ? SELECT_SUBTRACT : SELECT_ADD;
  }

  switch (selectmode) {
    case SELECT_REPLACE:
      ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_CLEAR);
      ATTR_FALLTHROUGH;
    case SELECT_ADD:
      slot->set_selected(true);
      action->slot_active_set(slot->handle);
      break;
    case SELECT_SUBTRACT:
      slot->set_selected(false);
      break;
    case SELECT_EXTEND_RANGE:
      ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_EXTEND_RANGE);
      animchannel_select_range(ac, ale);
      break;
    case SELECT_INVERT:
    case SELECT_CHILDREN:
      BLI_assert_unreachable();
      break;
  }

  return (ND_ANIMCHAN | NA_SELECTED);
}

static int click_select_channel_shapekey(bContext *C,
                                         bAnimContext *ac,
                                         bAnimListElem *ale,
                                         const eEditKeyframes_Select selectmode)
{
  KeyBlock *kb = static_cast<KeyBlock *>(ale->data);
  Key *key = reinterpret_cast<Key *>(ale->id);
  Object &ob = *ac->obact;

  ob.shapenr = BLI_findindex(&key->block, kb) + 1;

  /* select/deselect */
  if (selectmode == SELECT_INVERT) {
    /* inverse selection status of this ShapeKey only */
    kb->flag ^= KEYBLOCK_SEL;
  }
  else {
    /* select ShapeKey by itself */
    ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_CLEAR);
    kb->flag |= KEYBLOCK_SEL;
  }

  PointerRNA object_ptr = RNA_pointer_create_discrete(&ob.id, RNA_Object, &ob);
  PropertyRNA *prop = RNA_struct_find_property(&object_ptr, "active_shape_key_index");
  RNA_property_update(C, &object_ptr, prop);

  return (ND_ANIMCHAN | NA_SELECTED);
}

static int click_select_channel_nlacontrols(bAnimListElem *ale)
{
  AnimData *adt = static_cast<AnimData *>(ale->data);

  /* Toggle expand:
   * - Although the triangle widget already allows this,
   *   since there's nothing else that can be done here now,
   *   let's just use it for easier expand/collapse for now.
   */
  adt->flag ^= ADT_NLA_SKEYS_COLLAPSED;

  return (ND_ANIMCHAN | NA_EDITED);
}

static int click_select_channel_gplayer(bContext *C,
                                        bAnimContext *ac,
                                        bAnimListElem *ale,
                                        const eEditKeyframes_Select selectmode,
                                        const int filter)
{
  bGPdata *gpd = reinterpret_cast<bGPdata *>(ale->id);
  bGPDlayer *gpl = static_cast<bGPDlayer *>(ale->data);

  /* select/deselect */
  if (selectmode == SELECT_INVERT) {
    /* invert selection status of this layer only */
    gpl->flag ^= GP_LAYER_SELECT;
  }
  else if (selectmode == SELECT_EXTEND_RANGE) {
    ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_EXTEND_RANGE);
    animchannel_select_range(ac, ale);
  }
  else {
    /* select layer by itself */
    ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_CLEAR);
    gpl->flag |= GP_LAYER_SELECT;
  }

  /* change active layer, if this is selected (since we must always have an active layer).
   * Similar to outliner, do not change active element when selecting elements in range. */
  if ((gpl->flag & GP_LAYER_SELECT) && (selectmode != SELECT_EXTEND_RANGE)) {
    ANIM_set_active_channel(ac,
                            ac->data,
                            eAnimCont_Types(ac->datatype),
                            eAnimFilter_Flags(filter),
                            gpl,
                            ANIMTYPE_GPLAYER);
    /* update other layer status */
    BKE_annotations_layer_active_set(gpd, gpl);
    DEG_id_tag_update(&gpd->id, ID_RECALC_GEOMETRY);
  }

  /* Grease Pencil updates */
  WM_event_add_notifier(C, NC_GPENCIL | ND_DATA | NA_EDITED | ND_SPACE_PROPERTIES, nullptr);
  return (ND_ANIMCHAN | NA_EDITED); /* Animation Editors updates */
}

static int click_select_channel_grease_pencil_datablock(bAnimListElem *ale)
{
  GreasePencil *grease_pencil = static_cast<GreasePencil *>(ale->data);

  /* Toggle expand:
   * - Although the triangle widget already allows this,
   *   the whole channel can also be used for this purpose.
   */
  grease_pencil->flag ^= GREASE_PENCIL_ANIM_CHANNEL_EXPANDED;

  return (ND_ANIMCHAN | NA_EDITED);
}

static int click_select_channel_grease_pencil_layer_group(bContext *C, bAnimListElem *ale)
{
  using namespace blender::bke::greasepencil;
  LayerGroup &layer_group = static_cast<GreasePencilLayerTreeGroup *>(ale->data)->wrap();

  /* Toggle expand:
   * - Although the triangle widget already allows this,
   *   the whole channel can also be used for this purpose.
   */
  layer_group.set_expanded(!layer_group.is_expanded());
  WM_event_add_notifier(C, NC_SPACE | ND_SPACE_PROPERTIES | NA_EDITED, nullptr);
  WM_event_add_notifier(C, NC_GPENCIL | ND_DATA | NA_EDITED, nullptr);
  return (ND_ANIMCHAN | NA_EDITED);
}

static int click_select_channel_grease_pencil_layer(bContext *C,
                                                    bAnimContext *ac,
                                                    bAnimListElem *ale,
                                                    const eEditKeyframes_Select selectmode,
                                                    const int /*filter*/)
{
  using namespace blender::bke::greasepencil;
  Layer *layer = static_cast<Layer *>(ale->data);
  GreasePencil *grease_pencil = reinterpret_cast<GreasePencil *>(ale->id);

  if (selectmode == SELECT_INVERT) {
    layer->set_selected(!layer->is_selected());
  }
  else if (selectmode == SELECT_EXTEND_RANGE) {
    ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_EXTEND_RANGE);
    animchannel_select_range(ac, ale);
  }
  else {
    ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_CLEAR);
    layer->set_selected(true);
  }

  /* Active channel is not changed during range select. */
  if (layer->is_selected() && (selectmode != SELECT_EXTEND_RANGE)) {
    grease_pencil->set_active_layer(layer);
    WM_msg_publish_rna_prop(
        CTX_wm_message_bus(C), &grease_pencil->id, grease_pencil, GreasePencilv3Layers, active);
    DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
  }

  WM_event_add_notifier(C, NC_GPENCIL | ND_DATA | NA_EDITED, nullptr);
  return (ND_ANIMCHAN | NA_EDITED);
}

static int click_select_channel_maskdatablock(bAnimListElem *ale)
{
  Mask *mask = static_cast<Mask *>(ale->data);

  /* Toggle expand
   * - Although the triangle widget already allows this,
   *   the whole channel can also be used for this purpose.
   */
  mask->flag ^= MASK_ANIMF_EXPAND;

  return (ND_ANIMCHAN | NA_EDITED);
}

static int click_select_channel_masklayer(bAnimContext *ac,
                                          bAnimListElem *ale,
                                          const eEditKeyframes_Select selectmode)
{
  MaskLayer *masklay = static_cast<MaskLayer *>(ale->data);

  /* select/deselect */
  if (selectmode == SELECT_INVERT) {
    /* invert selection status of this layer only */
    masklay->flag ^= MASK_LAYERFLAG_SELECT;
  }
  else {
    /* select layer by itself */
    ANIM_anim_channels_select_set(ac, ACHANNEL_SETFLAG_CLEAR);
    masklay->flag |= MASK_LAYERFLAG_SELECT;
  }

  return (ND_ANIMCHAN | NA_EDITED);
}

static int mouse_anim_channels(bContext *C,
                               bAnimContext *ac,
                               const int channel_index,
                               eEditKeyframes_Select selectmode)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  bAnimListElem *ale;
  int filter;
  int notifierFlags = 0;
  ScrArea *area = CTX_wm_area(C);

  /* get the channel that was clicked on */
  /* filter channels */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_LIST_CHANNELS);
  if (ELEM(area->spacetype, SPACE_NLA, SPACE_GRAPH)) {
    filter |= ANIMFILTER_FCURVESONLY;
  }
  ANIM_animdata_filter(
      ac, &anim_data, eAnimFilter_Flags(filter), ac->data, eAnimCont_Types(ac->datatype));

  /* get channel from index */
  ale = static_cast<bAnimListElem *>(BLI_findlink(&anim_data, channel_index));
  if (ale == nullptr) {
    /* channel not found */
    if (G.debug & G_DEBUG) {
      printf("Error: animation channel (index = %d) not found in mouse_anim_channels()\n",
             channel_index);
    }

    ANIM_animdata_freelist(&anim_data);
    return 0;
  }

  /* SELECT_CHILDREN is a special case for ActionGroups only,
   * which selects all of the channels underneath it only. */
  if ((selectmode == SELECT_CHILDREN) && (ale->type != ANIMTYPE_GROUP)) {
    /* normal channels should not behave normally in this case */
    ANIM_animdata_freelist(&anim_data);
    return 0;
  }

  /* Change selection mode to single when no active element is found. */
  if ((selectmode == SELECT_EXTEND_RANGE) &&
      !animchannel_has_active_of_type(ac, eAnim_ChannelType(ale->type)))
  {
    selectmode = SELECT_INVERT;
  }

  /* action to take depends on what channel we've got */
  /* WARNING: must keep this in sync with the equivalent function in `nla_tracks.cc`. */
  switch (ale->type) {
    case ANIMTYPE_SCENE:
      notifierFlags |= click_select_channel_scene(ale, selectmode);
      break;
    case ANIMTYPE_OBJECT:
      notifierFlags |= click_select_channel_object(C, ac, ale, selectmode);
      break;
    case ANIMTYPE_FILLACTD:        /* Action Expander */
    case ANIMTYPE_FILLACT_LAYERED: /* Animation Expander */
    case ANIMTYPE_DSMAT:           /* Datablock AnimData Expanders */
    case ANIMTYPE_DSLAM:
    case ANIMTYPE_DSCAM:
    case ANIMTYPE_DSCACHEFILE:
    case ANIMTYPE_DSCUR:
    case ANIMTYPE_DSSKEY:
    case ANIMTYPE_DSWOR:
    case ANIMTYPE_DSPART:
    case ANIMTYPE_DSMBALL:
    case ANIMTYPE_DSARM:
    case ANIMTYPE_DSMESH:
    case ANIMTYPE_DSNTREE:
    case ANIMTYPE_DSTEX:
    case ANIMTYPE_DSLAT:
    case ANIMTYPE_DSLINESTYLE:
    case ANIMTYPE_DSSPK:
    case ANIMTYPE_DSGPENCIL:
    case ANIMTYPE_DSMCLIP:
    case ANIMTYPE_DSHAIR:
    case ANIMTYPE_DSPOINTCLOUD:
    case ANIMTYPE_DSVOLUME:
    case ANIMTYPE_DSLIGHTPROBE:
      notifierFlags |= click_select_channel_dummy(ac, ale, selectmode);
      break;
    case ANIMTYPE_GROUP:
      notifierFlags |= click_select_channel_group(ac, ale, selectmode, filter);
      break;
    case ANIMTYPE_FCURVE:
    case ANIMTYPE_NLACURVE:
      notifierFlags |= click_select_channel_fcurve(ac, ale, selectmode, filter);
      break;
    case ANIMTYPE_ACTION_SLOT:
      notifierFlags |= click_select_channel_action_slot(ac, ale, selectmode);
      break;
    case ANIMTYPE_SHAPEKEY:
      notifierFlags |= click_select_channel_shapekey(C, ac, ale, selectmode);
      break;
    case ANIMTYPE_NLACONTROLS:
      notifierFlags |= click_select_channel_nlacontrols(ale);
      break;
    case ANIMTYPE_GPLAYER:
      notifierFlags |= click_select_channel_gplayer(C, ac, ale, selectmode, filter);
      break;
    case ANIMTYPE_GREASE_PENCIL_DATABLOCK:
      notifierFlags |= click_select_channel_grease_pencil_datablock(ale);
      break;
    case ANIMTYPE_GREASE_PENCIL_LAYER_GROUP:
      notifierFlags |= click_select_channel_grease_pencil_layer_group(C, ale);
      break;
    case ANIMTYPE_GREASE_PENCIL_LAYER:
      notifierFlags |= click_select_channel_grease_pencil_layer(C, ac, ale, selectmode, filter);
      break;
    case ANIMTYPE_MASKDATABLOCK:
      notifierFlags |= click_select_channel_maskdatablock(ale);
      break;
    case ANIMTYPE_MASKLAYER:
      notifierFlags |= click_select_channel_masklayer(ac, ale, selectmode);
      break;
    default:
      if (G.debug & G_DEBUG) {
        printf("Error: Invalid channel type in mouse_anim_channels()\n");
      }
      break;
  }

  /* free channels */
  ANIM_animdata_freelist(&anim_data);

  /* return notifier flags */
  return notifierFlags;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Select Channel Keyframes Operator
 * \{ */

/** Handle picking logic. */
static wmOperatorStatus animchannels_mouseclick_invoke(bContext *C,
                                                       wmOperator *op,
                                                       const wmEvent *event)
{
  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    /* This is handled by the tree view. */
    return OPERATOR_CANCELLED;
  }
  bAnimContext ac;
  ARegion *region;
  View2D *v2d;
  int channel_index;
  int notifierFlags = 0;
  eEditKeyframes_Select selectmode;
  float x, y;

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  /* get useful pointers from animation context data */
  region = ac.region;
  v2d = &region->v2d;

  /* select mode is either replace (deselect all, then add) or add/extend */
  if (RNA_boolean_get(op->ptr, "extend")) {
    selectmode = SELECT_INVERT;
  }
  else if (RNA_boolean_get(op->ptr, "extend_range")) {
    selectmode = SELECT_EXTEND_RANGE;
  }
  else if (RNA_boolean_get(op->ptr, "children_only")) {
    /* this is a bit of a special case for ActionGroups only...
     * should it be removed or extended to all instead? */
    selectmode = SELECT_CHILDREN;
  }
  else {
    selectmode = SELECT_REPLACE;
  }

  /* figure out which channel user clicked in */
  ui::view2d_region_to_view(v2d, event->mval[0], event->mval[1], &x, &y);
  ui::view2d_listview_view_to_cell(ANIM_UI_get_channel_name_width(),
                                   ANIM_UI_get_channel_step(),
                                   0,
                                   ANIM_UI_get_first_channel_top(v2d),
                                   x,
                                   y,
                                   nullptr,
                                   &channel_index);

  /* handle mouse-click in the relevant channel then */
  notifierFlags = mouse_anim_channels(C, &ac, channel_index, selectmode);

  /* set notifier that things have changed */
  WM_event_add_notifier(C, NC_ANIMATION | notifierFlags, nullptr);

  return WM_operator_flag_only_pass_through_on_press(OPERATOR_FINISHED | OPERATOR_PASS_THROUGH,
                                                     event);
}

static void ANIM_OT_channels_click(wmOperatorType *ot)
{
  PropertyRNA *prop;

  /* identifiers */
  ot->name = "Mouse Click on Channels";
  ot->idname = "ANIM_OT_channels_click";
  ot->description = "Handle mouse clicks over animation channels";

  /* API callbacks. */
  ot->invoke = animchannels_mouseclick_invoke;
  ot->poll = animedit_poll_channels_active;

  /* flags */
  ot->flag = OPTYPE_UNDO;

  /* properties */
  /* NOTE: don't save settings, otherwise, can end up with some weird behavior (sticky extend)
   *
   * Key-map: Enable with `Shift`. */
  prop = RNA_def_boolean(ot->srna, "extend", false, "Extend Select", "");
  RNA_def_property_flag(prop, PROP_SKIP_SAVE);

  prop = RNA_def_boolean(ot->srna,
                         "extend_range",
                         false,
                         "Extend Range",
                         "Selection of active channel to clicked channel");
  RNA_def_property_flag(prop, PROP_SKIP_SAVE);

  /* Key-map: Enable with `Ctrl-Shift`. */
  prop = RNA_def_boolean(ot->srna, "children_only", false, "Select Children Only", "");
  RNA_def_property_flag(prop, PROP_SKIP_SAVE);
}

static bool select_anim_channel_keys(bAnimContext *ac, int channel_index, bool extend)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  bAnimListElem *ale;
  int filter;
  bool success = false;
  FCurve *fcu;
  int i;

  /* get the channel that was clicked on */
  /* filter channels */
  filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_LIST_CHANNELS |
            ANIMFILTER_FCURVESONLY);
  ANIM_animdata_filter(
      ac, &anim_data, eAnimFilter_Flags(filter), ac->data, eAnimCont_Types(ac->datatype));

  /* get channel from index */
  ale = static_cast<bAnimListElem *>(BLI_findlink(&anim_data, channel_index));
  if (ale == nullptr) {
    /* channel not found */
    if (G.debug & G_DEBUG) {
      printf("Error: animation channel (index = %d) not found in rename_anim_channels()\n",
             channel_index);
    }

    ANIM_animdata_freelist(&anim_data);
    return false;
  }

  /* Only FCurves can have their keys selected. */
  if (ale->datatype != ALE_FCURVE) {
    ANIM_animdata_freelist(&anim_data);
    return false;
  }

  fcu = static_cast<FCurve *>(ale->key_data);
  success = (fcu != nullptr);

  ANIM_animdata_freelist(&anim_data);

  /* F-Curve may not have any keyframes */
  if (fcu && fcu->bezt) {
    BezTriple *bezt;

    if (!extend) {
      filter = (ANIMFILTER_DATA_VISIBLE);
      ANIM_animdata_filter(
          ac, &anim_data, eAnimFilter_Flags(filter), ac->data, eAnimCont_Types(ac->datatype));
      for (bAnimListElem &ale : anim_data) {
        FCurve *fcu_inner = static_cast<FCurve *>(ale.key_data);

        if (fcu_inner != nullptr && fcu_inner->bezt != nullptr) {
          for (i = 0, bezt = fcu_inner->bezt; i < fcu_inner->totvert; i++, bezt++) {
            bezt->f2 = bezt->f1 = bezt->f3 = eBezTriple_Flag{};
          }
        }
      }

      ANIM_animdata_freelist(&anim_data);
    }

    for (i = 0, bezt = fcu->bezt; i < fcu->totvert; i++, bezt++) {
      bezt->f2 = bezt->f1 = bezt->f3 = BEZT_FLAG_SELECT;
    }
  }

  /* free temp data and tag for refresh */
  ED_region_tag_redraw(ac->region);
  return success;
}

static wmOperatorStatus animchannels_channel_select_keys_invoke(bContext *C,
                                                                wmOperator *op,
                                                                const wmEvent *event)
{
  bAnimContext ac;
  int channel_index;
  bool extend = RNA_boolean_get(op->ptr, "extend");

  /* get editor data */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  channel_index = animchannels_channel_get(&ac, event->mval);
  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    /* TODO: This is never reached because the tree view eats the double click event even for
     * channels that cannot be renamed. This will be tackled after the main animfilter replacemend
     * PR lands. */
  }
  else {
    /* handle click */
    if (select_anim_channel_keys(&ac, channel_index, extend)) {
      WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_SELECTED, nullptr);
      return OPERATOR_FINISHED;
    }
  }

  /* allow event to be handled by selectall operator */
  return OPERATOR_PASS_THROUGH;
}

static void ANIM_OT_channel_select_keys(wmOperatorType *ot)
{
  PropertyRNA *prop;

  /* identifiers */
  ot->name = "Select Channel Keyframes";
  ot->idname = "ANIM_OT_channel_select_keys";
  ot->description = "Select all keyframes of channel under mouse";

  /* API callbacks. */
  ot->invoke = animchannels_channel_select_keys_invoke;
  ot->poll = animedit_poll_channels_active;

  ot->flag = OPTYPE_UNDO;

  prop = RNA_def_boolean(ot->srna, "extend", false, "Extend", "Extend selection");
  RNA_def_property_flag(prop, PROP_SKIP_SAVE);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name View Channel Operator
 * \{ */

static void get_view_range(Scene *scene, const bool use_preview_range, float r_range[2])
{
  if (use_preview_range && scene->r.flag & SCER_PRV_RANGE) {
    r_range[0] = scene->r.psfra;
    r_range[1] = scene->r.pefra;
  }
  else {
    r_range[0] = scene->r.sfra;
    r_range[1] = scene->r.efra;
  }
}

static wmOperatorStatus graphkeys_view_selected_channels_exec(bContext *C, wmOperator *op)
{
  bAnimContext ac;

  /* Get editor data. */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }
  ARegion *window_region = BKE_area_find_region_type(ac.area, RGN_TYPE_WINDOW);

  if (!window_region) {
    return OPERATOR_CANCELLED;
  }

  float range[2];
  const bool use_preview_range = RNA_boolean_get(op->ptr, "use_preview_range");
  get_view_range(ac.scene, use_preview_range, range);

  rctf bounds{};
  bounds.xmin = FLT_MAX;
  bounds.xmax = -FLT_MAX;
  bounds.ymin = FLT_MAX;
  bounds.ymax = -FLT_MAX;

  const bool include_handles = RNA_boolean_get(op->ptr, "include_handles");
  bool valid_bounds = false;

  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
    if (!arena.has_value()) {
      return OPERATOR_CANCELLED;
    }
    if (!arena->root()) {
      return OPERATOR_CANCELLED;
    }
    bDopeSheet *dope_sheet = get_dopesheet_data_from_space(*C);
    if (!dope_sheet) {
      BLI_assert_unreachable();
      return OPERATOR_CANCELLED;
    }
    const ChannelVisitRule visit_rule = ChannelVisitRule::VISIBLE | ChannelVisitRule::SELECTED |
                                        ChannelVisitRule::IGNORE_CHILDREN_OF_VISITED;
    Set<AnimationChannel *> visited_channels;
    ScrArea *area = CTX_wm_area(C);
    foreach_channel(*arena->root(), visit_rule, [&](AnimationChannel &channel) {
      ChannelTag *id_tag = channel.tags().first_by_type(ChannelTagType::ANIMATED_ID);
      ID *id = id_tag ? id_tag->source_data().owner_id : nullptr;
      std::optional<rctf> channel_data_bounds = get_channel_data_bounds(
          channel, area->spacedata.first(), CTX_data_scene(C), id);
      if (channel_data_bounds) {
        BLI_rctf_union(&bounds, &channel_data_bounds.value());
        valid_bounds = true;
      }
    });
  }
  else {
    ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
    const eAnimFilter_Flags filter = (ANIMFILTER_SEL | ANIMFILTER_NODUPLIS |
                                      ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE |
                                      ANIMFILTER_LIST_CHANNELS);
    size_t anim_data_length = ANIM_animdata_filter(
        &ac, &anim_data, filter, ac.data, eAnimCont_Types(ac.datatype));

    if (anim_data_length == 0) {
      BKE_report(op->reports, RPT_WARNING, "No channels to operate on");
      return OPERATOR_CANCELLED;
    }

    for (bAnimListElem &ale : anim_data) {
      rctf channel_bounds;
      const bool found_bounds = get_channel_data_bounds(
          &ac, &ale, range, include_handles, &channel_bounds);
      if (found_bounds) {
        BLI_rctf_union(&bounds, &channel_bounds);
        valid_bounds = true;
      }
    }
    ANIM_animdata_freelist(&anim_data);
  }

  if (!valid_bounds) {
    BKE_report(op->reports, RPT_WARNING, "No keyframes to focus on");
    return OPERATOR_CANCELLED;
  }

  add_region_padding(C, window_region, &bounds);

  if (ac.spacetype == SPACE_ACTION) {
    bounds.ymin = window_region->v2d.cur.ymin;
    bounds.ymax = window_region->v2d.cur.ymax;
  }

  const int smooth_viewtx = WM_operator_smooth_viewtx_get(op);
  ui::view2d_smooth_view(C, window_region, &bounds, smooth_viewtx);

  return OPERATOR_FINISHED;
}

static bool channel_view_poll(bContext *C)
{
  return ED_operator_action_active(C) || ED_operator_graphedit_active(C);
}

static void ANIM_OT_channels_view_selected(wmOperatorType *ot)
{
  /* Identifiers */
  ot->name = "Frame Selected Channels";
  ot->idname = "ANIM_OT_channels_view_selected";
  ot->description = "Reset viewable area to show the selected channels";

  /* API callbacks */
  ot->exec = graphkeys_view_selected_channels_exec;
  ot->poll = channel_view_poll;

  ot->flag = 0;

  ot->prop = RNA_def_boolean(ot->srna,
                             "include_handles",
                             true,
                             "Include Handles",
                             "Include handles of keyframes when calculating extents");

  ot->prop = RNA_def_boolean(ot->srna,
                             "use_preview_range",
                             true,
                             "Use Preview Range",
                             "Ignore frames outside of the preview range");
}

static wmOperatorStatus graphkeys_channel_view_pick_invoke(bContext *C,
                                                           wmOperator *op,
                                                           const wmEvent *event)
{
  bAnimContext ac;

  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  ARegion *window_region = BKE_area_find_region_type(ac.area, RGN_TYPE_WINDOW);

  if (!window_region) {
    return OPERATOR_CANCELLED;
  }

  rctf bounds;
  float range[2];
  const bool use_preview_range = RNA_boolean_get(op->ptr, "use_preview_range");
  get_view_range(ac.scene, use_preview_range, range);
  const bool include_handles = RNA_boolean_get(op->ptr, "include_handles");

  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
    if (!arena.has_value()) {
      return OPERATOR_CANCELLED;
    }
    if (!arena->root()) {
      return OPERATOR_CANCELLED;
    }
    ARegion *region = CTX_wm_region(C);
    bDopeSheet *dope_sheet = get_dopesheet_data_from_space(*C);
    if (!dope_sheet) {
      BLI_assert_unreachable();
      return OPERATOR_CANCELLED;
    }
    bool show_summary = false;
    if (CTX_wm_area(C)->spacetype == SPACE_ACTION) {
      show_summary = dope_sheet->filterflag & ADS_FILTER_SUMMARY;
    }
    const int channel_index = ANIM_UI_get_channel_index(
        region->v2d, ui::view2d_region_to_view_y(&region->v2d, event->mval[1]));
    AnimationChannel *channel_under_cursor = get_channel_by_index(
        arena->root(), show_summary, channel_index);
    if (!channel_under_cursor) {
      return OPERATOR_CANCELLED;
    }
    ScrArea *area = CTX_wm_area(C);
    ChannelTag *id_tag = channel_under_cursor->tags().first_by_type(ChannelTagType::ANIMATED_ID);
    ID *id = id_tag ? id_tag->source_data().owner_id : nullptr;
    std::optional<rctf> channel_bounds = get_channel_data_bounds(
        *channel_under_cursor, area->spacedata.first(), CTX_data_scene(C), id, range);
    if (!channel_bounds) {
      return OPERATOR_CANCELLED;
    }
    bounds = *channel_bounds;
  }
  else {
    ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
    const int filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE | ANIMFILTER_NODUPLIS |
                        ANIMFILTER_LIST_CHANNELS);
    ANIM_animdata_filter(
        &ac, &anim_data, eAnimFilter_Flags(filter), ac.data, eAnimCont_Types(ac.datatype));

    bAnimListElem *ale;
    const int channel_index = animchannels_channel_get(&ac, event->mval);
    ale = static_cast<bAnimListElem *>(BLI_findlink(&anim_data, channel_index));
    if (ale == nullptr) {
      ANIM_animdata_freelist(&anim_data);
      return OPERATOR_CANCELLED;
    }

    const bool found_bounds = get_channel_data_bounds(&ac, ale, range, include_handles, &bounds);

    ANIM_animdata_freelist(&anim_data);
    if (!found_bounds) {
      BKE_report(op->reports, RPT_WARNING, "No keyframes to focus on");
      return OPERATOR_CANCELLED;
    }
  }

  add_region_padding(C, window_region, &bounds);

  if (ac.spacetype == SPACE_ACTION) {
    bounds.ymin = window_region->v2d.cur.ymin;
    bounds.ymax = window_region->v2d.cur.ymax;
  }

  const int smooth_viewtx = WM_operator_smooth_viewtx_get(op);
  ui::view2d_smooth_view(C, window_region, &bounds, smooth_viewtx);

  return OPERATOR_FINISHED;
}

static void ANIM_OT_channel_view_pick(wmOperatorType *ot)
{
  /* Identifiers */
  ot->name = "Frame Channel Under Cursor";
  ot->idname = "ANIM_OT_channel_view_pick";
  ot->description = "Reset viewable area to show the channel under the cursor";

  /* API callbacks */
  ot->invoke = graphkeys_channel_view_pick_invoke;
  ot->poll = channel_view_poll;

  ot->flag = 0;

  ot->prop = RNA_def_boolean(ot->srna,
                             "include_handles",
                             true,
                             "Include Handles",
                             "Include handles of keyframes when calculating extents");

  ot->prop = RNA_def_boolean(ot->srna,
                             "use_preview_range",
                             true,
                             "Use Preview Range",
                             "Ignore frames outside of the preview range");
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Bake Channels Operator
 * \{ */

static const EnumPropertyItem channel_bake_key_options[] = {
    {BEZT_IPO_BEZ, "BEZIER", 0, "Bézier", "New keys will be Bézier"},
    {BEZT_IPO_LIN, "LIN", 0, "Linear", "New keys will be linear"},
    {BEZT_IPO_CONST, "CONST", 0, "Constant", "New keys will be constant"},
    {0, nullptr, 0, nullptr, nullptr},
};

static void bake_fcurve(FCurve *fcu,
                        const int2 fcurve_range,
                        const float step,
                        const bool bake_modifiers,
                        const animrig::BakeCurveRemove remove_existing,
                        const eBezTriple_Interpolation interpolation_type)
{
  if (!fcu->bezt) {
    return;
  }

  /* Save current state of modifier flags so they can be reapplied after baking. */
  Vector<eFModifier_Flags> modifier_flags;
  if (!bake_modifiers) {
    for (FModifier &modifier : fcu->modifiers) {
      modifier_flags.append(modifier.flag);
      modifier.flag |= FMODIFIER_FLAG_MUTED;
    }
  }

  bool replace;
  const int last_index = BKE_fcurve_bezt_binarysearch_index(
      fcu->bezt, fcurve_range[1], fcu->totvert, &replace);

  /* Since the interpolation of a key defines the curve following it, the last key in the baked
   * segment needs to keep the interpolation mode that existed previously so the curve isn't
   * changed. */
  const eBezTriple_Interpolation segment_end_interpolation =
      fcu->bezt[min_ii(last_index, fcu->totvert - 1)].ipo;

  animrig::bake_fcurve(fcu, fcurve_range, step, remove_existing);

  if (bake_modifiers) {
    free_fmodifiers(&fcu->modifiers);
  }
  else {
    int modifier_index = 0;
    for (FModifier &modifier : fcu->modifiers) {
      modifier.flag = modifier_flags[modifier_index];
      modifier_index++;
    }
  }

  for (int i = 0; i < fcu->totvert; i++) {
    BezTriple *key = &fcu->bezt[i];
    if (key->vec[1][0] < fcurve_range[0]) {
      continue;
    }
    if (key->vec[1][0] > fcurve_range[1]) {
      fcu->bezt[max_ii(i - 1, 0)].ipo = segment_end_interpolation;
      break;
    }
    key->ipo = interpolation_type;
  }
}

static wmOperatorStatus channels_bake_exec(bContext *C, wmOperator *op)
{
  using namespace blender::animrig;

  bAnimContext ac;

  /* Get editor data. */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }

  Scene *scene = CTX_data_scene(C);

  int2 frame_range;
  if (scene->r.flag & SCER_PRV_RANGE) {
    frame_range = {scene->r.psfra, scene->r.pefra};
  }
  else {
    frame_range = {scene->r.sfra, scene->r.efra};
  }

  /* The range property will default to the scene or preview range, but only if it hasn't been set
   * before. */
  int2 rna_range;
  RNA_int_get_array(op->ptr, "range", rna_range);
  if (rna_range[0] == 0 && rna_range[1] == 0) {
    RNA_int_set_array(op->ptr, "range", frame_range);
  }

  if (!RNA_boolean_get(op->ptr, "use_scene_range")) {
    frame_range = rna_range;
  }

  frame_range[1] = std::max(frame_range[1], frame_range[0]);

  const bool remove_outside_range = RNA_boolean_get(op->ptr, "remove_outside_range");
  const BakeCurveRemove remove_existing = remove_outside_range ? BakeCurveRemove::ALL :
                                                                 BakeCurveRemove::IN_RANGE;
  const eBezTriple_Interpolation interpolation_type = RNA_enum_get<eBezTriple_Interpolation>(
      op->ptr, "interpolation_type");
  const bool bake_modifiers = RNA_boolean_get(op->ptr, "bake_modifiers");
  const float step = RNA_float_get(op->ptr, "step");

  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
    if (!arena.has_value()) {
      return OPERATOR_CANCELLED;
    }
    const ChannelVisitRule visit_rule = ChannelVisitRule::VISIBLE | ChannelVisitRule::SELECTED |
                                        ChannelVisitRule::IGNORE_CHILDREN_OF_VISITED;
    foreach_channel(*arena->root(), visit_rule, [&](AnimationChannel &channel) {
      /* Iterate all datachannels that are children of selected channels and bake them. This means
       * that any selected summary channel will bake all child data channels. */
      foreach_channel(
          channel,
          ChannelVisitRule::DATACHANNEL | ChannelVisitRule::DATA_EDITABLE,
          [&](AnimationChannel &child_channel) {
            BLI_assert(child_channel.type() == AnimationChannelType::DATA);
            DataChannel &data_channel = static_cast<DataChannel &>(child_channel);
            if (data_channel.data_type() != DataChannelType::FCURVE) {
              return;
            }
            FCurveChannel &fcurve_channel = static_cast<FCurveChannel &>(data_channel);
            FCurve *fcurve = data_channel.get_source<FCurve>();
            const TimeMapping fcurve_to_scene_time = fcurve_channel.get_time_mapping();
            const int2 fcurve_range(fcurve_to_scene_time.unmap(frame_range[0]),
                                    fcurve_to_scene_time.unmap(frame_range[1]));
            bake_fcurve(
                fcurve, fcurve_range, step, bake_modifiers, remove_existing, interpolation_type);
          });
    });
  }
  else {
    ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
    const int filter = (ANIMFILTER_SEL | ANIMFILTER_NODUPLIS | ANIMFILTER_DATA_VISIBLE |
                        ANIMFILTER_LIST_VISIBLE | ANIMFILTER_FCURVESONLY);
    size_t anim_data_length = ANIM_animdata_filter(
        &ac, &anim_data, eAnimFilter_Flags(filter), ac.data, eAnimCont_Types(ac.datatype));

    if (anim_data_length == 0) {
      BKE_report(op->reports, RPT_WARNING, "No channels to operate on");
      return OPERATOR_CANCELLED;
    }
    for (bAnimListElem &ale : anim_data) {
      FCurve *fcu = static_cast<FCurve *>(ale.data);
      int2 nla_mapped_range = {
          int(ANIM_nla_tweakedit_remap(&ale, frame_range[0], NLATIME_CONVERT_UNMAP)),
          int(ANIM_nla_tweakedit_remap(&ale, frame_range[1], NLATIME_CONVERT_UNMAP)),
      };
      bake_fcurve(
          fcu, nla_mapped_range, step, bake_modifiers, remove_existing, interpolation_type);
    }
    ANIM_animdata_freelist(&anim_data);
  }

  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_SELECTED, nullptr);

  return OPERATOR_FINISHED;
}

static bool channels_bake_poll_property(const bContext * /* C */,
                                        wmOperator *op,
                                        const PropertyRNA *prop)
{
  const char *prop_id = RNA_property_identifier(prop);
  if (STREQ(prop_id, "range")) {
    return !RNA_boolean_get(op->ptr, "use_scene_range");
  }
  return true;
}

static void ANIM_OT_channels_bake(wmOperatorType *ot)
{
  /* Identifiers */
  ot->name = "Bake Channels";
  ot->idname = "ANIM_OT_channels_bake";
  ot->description =
      "Create keyframes following the current shape of F-Curves of selected channels";

  /* API callbacks */
  ot->exec = channels_bake_exec;
  ot->poll = channel_view_poll;
  ot->poll_property = channels_bake_poll_property;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
  RNA_def_boolean(
      ot->srna,
      "use_scene_range",
      true,
      "Use Scene Range",
      "If enabled, the scene start and end frame will be used to determine the bake range");

  RNA_def_int_array(
      ot->srna,
      "range",
      2,
      nullptr,
      INT_MIN,
      INT_MAX,
      "Frame Range",
      "The custom range in which to create new keys. Only used when not using the scene range",
      0,
      INT_MAX);

  RNA_def_float(ot->srna,
                "step",
                1.0f,
                0.01f,
                FLT_MAX,
                "Frame Step",
                "At which interval to add keys",
                1.0f,
                16.0f);

  RNA_def_boolean(ot->srna,
                  "remove_outside_range",
                  false,
                  "Remove Outside Range",
                  "Removes keys outside the given range, leaving only the newly baked");

  RNA_def_enum(ot->srna,
               "interpolation_type",
               channel_bake_key_options,
               BEZT_IPO_BEZ,
               "Interpolation Type",
               "Choose the interpolation type with which new keys will be added");

  RNA_def_boolean(ot->srna,
                  "bake_modifiers",
                  true,
                  "Bake Modifiers",
                  "Bake Modifiers into keyframes and delete them after");
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Move Slot Channels to New Action Operator
 * \{ */

static wmOperatorStatus slot_channels_move_to_new_action_exec(bContext *C, wmOperator *op)
{
  using namespace blender::animrig;
  using animrig::Strip;
  bAnimContext ac;

  /* Get editor data. */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return OPERATOR_CANCELLED;
  }
  Vector<std::pair<Slot *, bAction *>> slots;
  if (USER_EXPERIMENTAL_TEST(&U, use_new_animfilter)) {
    using namespace ed::animfilter;
    ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
    if (!arena.has_value()) {
      return OPERATOR_CANCELLED;
    }
    const ChannelVisitRule visit_rule = ChannelVisitRule::SELECTED | ChannelVisitRule::VISIBLE;
    foreach_channel(*arena->root(), visit_rule, [&](AnimationChannel &channel) {
      if (!channel.source_is_type(RNA_ActionSlot)) {
        return;
      }
      Slot *slot = static_cast<Slot *>(channel.source().data);
      ChannelTag *action_tag = channel.tags().first_by_type(ChannelTagType::ACTION);
      if (!action_tag) {
        /* The slot should always have an action tag. */
        BLI_assert_unreachable();
        return;
      }
      bAction *action = reinterpret_cast<bAction *>(action_tag->source_data().data);
      slots.append({slot, action});
    });
  }
  else {
    ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
    const eAnimFilter_Flags filter = (ANIMFILTER_SEL | ANIMFILTER_NODUPLIS |
                                      ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_CHANNELS);

    size_t anim_data_length = ANIM_animdata_filter(&ac, &anim_data, filter, ac.data, ac.datatype);

    if (anim_data_length == 0) {
      BKE_report(op->reports, RPT_WARNING, "No channels to operate on");
      return OPERATOR_CANCELLED;
    }

    for (bAnimListElem &ale : anim_data) {
      if (ale.type != ANIMTYPE_ACTION_SLOT) {
        continue;
      }
      BLI_assert(GS(ale.fcurve_owner_id->name) == ID_AC);
      bAction *owning_action = reinterpret_cast<bAction *>(ale.fcurve_owner_id);
      slots.append({reinterpret_cast<Slot *>(ale.data), owning_action});
    }
    ANIM_animdata_freelist(&anim_data);
  }

  if (slots.size() == 0) {
    BKE_report(op->reports, RPT_WARNING, "None of the selected channels is an Action Slot");
    return OPERATOR_CANCELLED;
  }

  /* If multiple slots are selected they are moved to the new action together. In that case it is
   * hard to determine a name, so a constant default is used. */
  Action *target_action;
  Main *bmain = CTX_data_main(C);
  if (slots.size() == 1) {
    char actname[MAX_ID_NAME - 2];
    SNPRINTF_UTF8(actname, DATA_("%sAction"), slots[0].first->identifier + 2);
    target_action = &action_add(*bmain, actname);
  }
  else {
    target_action = &action_add(*bmain, DATA_("CombinedAction"));
  }

  Layer &layer = target_action->layer_add(std::nullopt);
  layer.strip_add(*target_action, Strip::Type::Keyframe);

  for (std::pair<Slot *, bAction *> &slot_data : slots) {
    Action &source_action = slot_data.second->wrap();
    move_slot(*bmain, *slot_data.first, source_action, *target_action);
    DEG_id_tag_update(&source_action.id, ID_RECALC_ANIMATION_NO_FLUSH);
  }

  DEG_id_tag_update(&target_action->id, ID_RECALC_ANIMATION_NO_FLUSH);
  DEG_relations_tag_update(bmain);
  WM_event_add_notifier(C, NC_ANIMATION | ND_NLA_ACTCHANGE | NA_EDITED, nullptr);

  return OPERATOR_FINISHED;
}

static bool slot_channels_move_to_new_action_poll(bContext *C)
{
  const Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  ScrArea *area = CTX_wm_area(C);
  bAction *action = ANIM_active_action_from_area(*bmain, scene, view_layer, area);

  if (!action) {
    CTX_wm_operator_poll_msg_set(C, "No active action to operate on");
    return false;
  }
  return true;
}

static void ANIM_OT_slot_channels_move_to_new_action(wmOperatorType *ot)
{
  ot->name = "Move Slots to new Action";
  ot->idname = "ANIM_OT_slot_channels_move_to_new_action";
  ot->description = "Move the selected slots into a newly created action";

  ot->exec = slot_channels_move_to_new_action_exec;
  ot->poll = slot_channels_move_to_new_action_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Separate Slots Operator
 * \{ */

static wmOperatorStatus separate_slots_exec(bContext *C, wmOperator *op)
{
  using namespace blender::animrig;
  using animrig::Strip;
  Object *active_object = CTX_data_active_object(C);
  /* Checked by the poll function. */
  BLI_assert(active_object != nullptr);

  Action *action = get_action(active_object->id);
  /* Also checked by the poll function. */
  BLI_assert(action != nullptr);

  Main *bmain = CTX_data_main(C);
  int created_actions = 0;
  while (action->slot_array_num) {
    Slot *slot = action->slot(action->slot_array_num - 1);
    char actname[MAX_ID_NAME - 2];
    SNPRINTF_UTF8(actname, DATA_("%sAction"), slot->identifier + 2);
    Action &target_action = action_add(*bmain, actname);
    created_actions++;
    Layer &layer = target_action.layer_add(std::nullopt);
    layer.strip_add(target_action, Strip::Type::Keyframe);
    move_slot(*bmain, *slot, *action, target_action);
    DEG_id_tag_update(&target_action.id, ID_RECALC_ANIMATION_NO_FLUSH);
  }

  BKE_reportf(op->reports,
              RPT_INFO,
              "Separated %s into %i new actions",
              action->id.name + 2,
              created_actions);

  DEG_id_tag_update(&action->id, ID_RECALC_ANIMATION_NO_FLUSH);
  DEG_relations_tag_update(CTX_data_main(C));
  WM_event_add_notifier(C, NC_ANIMATION | ND_NLA_ACTCHANGE | NA_EDITED, nullptr);

  return OPERATOR_FINISHED;
}

static bool separate_slots_poll(bContext *C)
{
  Object *active_object = CTX_data_active_object(C);
  if (!active_object) {
    CTX_wm_operator_poll_msg_set(C, "No active object");
    return false;
  }

  animrig::Action *action = animrig::get_action(active_object->id);
  if (!action) {
    CTX_wm_operator_poll_msg_set(C, "Active object isn't animated");
    return false;
  }
  return true;
}

static void ANIM_OT_separate_slots(wmOperatorType *ot)
{
  ot->name = "Separate Slots";
  ot->idname = "ANIM_OT_separate_slots";
  ot->description =
      "Move all slots of the action on the active object into newly created, separate actions. "
      "All users of those slots will be reassigned to the new actions. The current action won't "
      "be deleted but will be empty and might end up having zero users";

  ot->exec = separate_slots_exec;
  ot->poll = separate_slots_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name View Curve in Graph Editor Operator
 * \{ */

/**
 *  Find a Graph Editor area and set the context arguments accordingly.
 */
static bool context_find_graph_editor(bContext *C,
                                      wmWindow **r_win,
                                      ScrArea **r_area,
                                      ARegion **r_region)
{
  for (wmWindow &win : CTX_wm_manager(C)->windows) {
    bScreen *screen = WM_window_get_active_screen(&win);

    for (ScrArea &area : screen->areabase) {
      if (area.spacetype != SPACE_GRAPH) {
        continue;
      }
      ARegion *region = BKE_area_find_region_type(&area, RGN_TYPE_WINDOW);
      if (!region) {
        continue;
      }

      *r_win = &win;
      *r_area = &area;
      *r_region = region;
      return true;
    }
  }
  return false;
}

static void deselect_all_fcurves(bAnimContext *ac, const bool hide)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  const eAnimFilter_Flags filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_CURVE_VISIBLE |
                                    ANIMFILTER_FCURVESONLY | ANIMFILTER_NODUPLIS);
  ANIM_animdata_filter(ac, &anim_data, filter, ac->data, eAnimCont_Types(ac->datatype));

  for (bAnimListElem &ale : anim_data) {
    FCurve *fcu = static_cast<FCurve *>(ale.key_data);
    fcu->flag &= ~FCURVE_SELECTED;
    fcu->flag &= ~FCURVE_ACTIVE;
    if (hide) {
      fcu->flag &= ~FCURVE_VISIBLE;
    }
  }

  ANIM_animdata_freelist(&anim_data);
}

static int count_fcurves_hidden_by_filter(bAnimContext *ac, const Span<FCurve *> fcurves)
{
  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  if (ac->sl->spacetype != SPACE_GRAPH) {
    return 0;
  }
  SpaceGraph *sipo = reinterpret_cast<SpaceGraph *>(ac->sl);
  const eAnimFilter_Flags filter = eAnimFilter_Flags(sipo->ads->filterflag);
  ANIM_animdata_filter(ac, &anim_data, filter, ac->data, eAnimCont_Types(ac->datatype));

  /* Adding FCurves to a map for quicker lookup times. */
  Map<FCurve *, bool> filtered_fcurves;
  for (bAnimListElem &ale : anim_data) {
    FCurve *fcu = static_cast<FCurve *>(ale.key_data);
    filtered_fcurves.add(fcu, true);
  }

  int hidden_fcurve_count = fcurves.size();
  for (FCurve *fcu : fcurves) {
    if (filtered_fcurves.contains(fcu)) {
      hidden_fcurve_count--;
    }
  }
  ANIM_animdata_freelist(&anim_data);
  return hidden_fcurve_count;
}

static Vector<FCurve *> get_fcurves_of_property(
    ID *id, PointerRNA *ptr, PropertyRNA *prop, const bool whole_array, const int index)
{
  AnimData *anim_data = BKE_animdata_from_id(id);
  if (anim_data == nullptr) {
    return Vector<FCurve *>();
  }

  const std::optional<std::string> path = RNA_path_from_ID_to_property(ptr, prop);

  Vector<FCurve *> fcurves;
  if (RNA_property_array_check(prop) && whole_array) {
    const int length = RNA_property_array_length(ptr, prop);
    for (int i = 0; i < length; i++) {
      FCurve *fcurve = BKE_animadata_fcurve_find_by_rna_path(
          anim_data, path->c_str(), i, nullptr, nullptr);
      if (fcurve != nullptr) {
        fcurves.append(fcurve);
      }
    }
  }
  else {
    FCurve *fcurve = BKE_animadata_fcurve_find_by_rna_path(
        anim_data, path->c_str(), index, nullptr, nullptr);
    if (fcurve != nullptr) {
      fcurves.append(fcurve);
    }
  }
  return fcurves;
}

static rctf calculate_fcurve_bounds_and_unhide(SpaceLink *space_link,
                                               Scene *scene,
                                               ID *id,
                                               const Span<FCurve *> fcurves)
{
  rctf bounds;
  bounds.xmin = INFINITY;
  bounds.xmax = -INFINITY;
  bounds.ymin = INFINITY;
  bounds.ymax = -INFINITY;

  if (space_link->spacetype != SPACE_GRAPH) {
    return bounds;
  }

  AnimData *anim_data = BKE_animdata_from_id(id);
  if (anim_data == nullptr) {
    return bounds;
  }

  float frame_range[2];
  get_view_range(scene, true, frame_range);
  float mapped_frame_range[2];
  mapped_frame_range[0] = BKE_nla_tweakedit_remap(
      anim_data, frame_range[0], NLATIME_CONVERT_UNMAP);
  mapped_frame_range[1] = BKE_nla_tweakedit_remap(
      anim_data, frame_range[1], NLATIME_CONVERT_UNMAP);

  const bool include_handles = false;

  for (FCurve *fcurve : fcurves) {
    fcurve->flag |= (FCURVE_SELECTED | FCURVE_VISIBLE);
    rctf fcu_bounds;
    get_normalized_fcurve_bounds(
        fcurve, space_link, scene, id, include_handles, mapped_frame_range, &fcu_bounds);

    if (BLI_rctf_is_valid(&fcu_bounds)) {
      BLI_rctf_union(&bounds, &fcu_bounds);
    }
  }

  return bounds;
}

static rctf calculate_selection_fcurve_bounds(bAnimContext *ac,
                                              Span<PointerRNA> selection,
                                              PropertyRNA *prop,
                                              const StringRefNull id_to_prop_path,
                                              const int index,
                                              const bool whole_array,
                                              int *r_filtered_fcurve_count)
{
  rctf bounds;
  bounds.xmin = INFINITY;
  bounds.xmax = -INFINITY;
  bounds.ymin = INFINITY;
  bounds.ymax = -INFINITY;

  for (const PointerRNA &selected : selection) {
    ID *selected_id = selected.owner_id;
    if (!BKE_animdata_id_is_animated(selected_id)) {
      continue;
    }
    PointerRNA resolved_ptr;
    PropertyRNA *resolved_prop;
    if (!id_to_prop_path.is_empty()) {
      const bool resolved = RNA_path_resolve_property(
          &selected, id_to_prop_path.c_str(), &resolved_ptr, &resolved_prop);
      if (!resolved) {
        continue;
      }
    }
    else {
      resolved_ptr = selected;
      resolved_prop = prop;
    }
    Vector<FCurve *> fcurves = get_fcurves_of_property(
        selected_id, &resolved_ptr, resolved_prop, whole_array, index);
    *r_filtered_fcurve_count += count_fcurves_hidden_by_filter(ac, fcurves);
    rctf fcu_bounds = calculate_fcurve_bounds_and_unhide(ac->sl, ac->scene, selected_id, fcurves);
    if (BLI_rctf_is_valid(&fcu_bounds)) {
      BLI_rctf_union(&bounds, &fcu_bounds);
    }
  }

  return bounds;
}

static wmOperatorStatus view_curve_in_graph_editor_exec(bContext *C, wmOperator *op)
{
  PointerRNA button_ptr = {};
  PropertyRNA *button_prop = nullptr;
  ui::Button *but;
  int index;

  if (!(but = ui::context_active_but_prop_get(C, &button_ptr, &button_prop, &index))) {
    /* Pass event on if no active button found. */
    return (OPERATOR_CANCELLED | OPERATOR_PASS_THROUGH);
  }

  wmOperatorStatus retval = OPERATOR_FINISHED;

  Vector<PointerRNA> selection;

  struct {
    wmWindow *win;
    ScrArea *area;
    ARegion *region;
  } wm_context_prev = {nullptr}, wm_context_temp = {nullptr};

  bool path_from_id;
  std::optional<std::string> id_to_prop_path;
  const bool selected_list_success = ui::context_copy_to_selected_list(
      C, &button_ptr, button_prop, &selection, &path_from_id, &id_to_prop_path);

  if (!context_find_graph_editor(
          C, &wm_context_temp.win, &wm_context_temp.area, &wm_context_temp.region))
  {
    BKE_report(op->reports, RPT_WARNING, "No open Graph Editor window found");
    retval = OPERATOR_CANCELLED;
  }
  else {
    wm_context_prev.win = CTX_wm_window(C);
    wm_context_prev.area = CTX_wm_area(C);
    wm_context_prev.region = CTX_wm_region(C);

    CTX_wm_window_set(C, wm_context_temp.win);
    CTX_wm_area_set(C, wm_context_temp.area);
    CTX_wm_region_set(C, wm_context_temp.region);

    bAnimContext ac;
    if (!ANIM_animdata_get_context(C, &ac)) {
      /* This might never be called since we are manually setting the Graph Editor just before. */
      BKE_report(op->reports, RPT_ERROR, "Cannot create the Animation Context");
      retval = OPERATOR_CANCELLED;
    }
    else {
      const bool isolate = RNA_boolean_get(op->ptr, "isolate");
      /* The index can be less than 0 e.g. on color properties. */
      const bool whole_array = RNA_boolean_get(op->ptr, "all") || index < 0;

      deselect_all_fcurves(&ac, isolate);

      rctf bounds;
      bounds.xmin = INFINITY;
      bounds.xmax = -INFINITY;
      bounds.ymin = INFINITY;
      bounds.ymax = -INFINITY;
      int filtered_fcurve_count = 0;
      if (selected_list_success && !selection.is_empty()) {
        rctf selection_bounds = calculate_selection_fcurve_bounds(&ac,
                                                                  selection,
                                                                  button_prop,
                                                                  id_to_prop_path.value_or(""),
                                                                  index,
                                                                  whole_array,
                                                                  &filtered_fcurve_count);
        if (BLI_rctf_is_valid(&selection_bounds)) {
          BLI_rctf_union(&bounds, &selection_bounds);
        }
      }

      /* The object to which the button belongs might not be selected, or selectable. */
      Vector<FCurve *> button_fcurves = get_fcurves_of_property(
          button_ptr.owner_id, &button_ptr, button_prop, whole_array, index);
      filtered_fcurve_count += count_fcurves_hidden_by_filter(&ac, button_fcurves);
      rctf button_bounds = calculate_fcurve_bounds_and_unhide(
          ac.sl, ac.scene, button_ptr.owner_id, button_fcurves);
      if (BLI_rctf_is_valid(&button_bounds)) {
        BLI_rctf_union(&bounds, &button_bounds);
      }

      if (filtered_fcurve_count > 0) {
        BKE_report(op->reports,
                   RPT_WARNING,
                   "One or more F-Curves are not visible due to filter settings");
      }

      if (!BLI_rctf_is_valid(&bounds)) {
        BKE_report(op->reports, RPT_ERROR, "F-Curves have no valid size");
        retval = OPERATOR_CANCELLED;
      }
      else {
        ARegion *region = wm_context_temp.region;
        ScrArea *area = wm_context_temp.area;
        add_region_padding(C, region, &bounds);

        const int smooth_viewtx = WM_operator_smooth_viewtx_get(op);
        ui::view2d_smooth_view(C, region, &bounds, smooth_viewtx);

        /* This ensures the channel list updates. */
        ED_area_tag_redraw(area);
      }
    }

    CTX_wm_window_set(C, wm_context_prev.win);
    CTX_wm_area_set(C, wm_context_prev.area);
    CTX_wm_region_set(C, wm_context_prev.region);
  }

  return retval;
}

static void ANIM_OT_view_curve_in_graph_editor(wmOperatorType *ot)
{
  /* Identifiers */
  ot->name = "View In Graph Editor";
  ot->idname = "ANIM_OT_view_curve_in_graph_editor";
  ot->description = "Frame the property under the cursor in the Graph Editor";

  /* API callbacks */
  ot->exec = view_curve_in_graph_editor_exec;

  RNA_def_boolean(ot->srna,
                  "all",
                  false,
                  "Show All",
                  "Frame the whole array property instead of only the index under the cursor");

  RNA_def_boolean(ot->srna,
                  "isolate",
                  false,
                  "Isolate",
                  "Hides all F-Curves other than the ones being framed");
}

/** \} */
namespace ed::animfilter {

void setting_button_pushed(bContext *C, void *setting_key, void * /*arg2*/)
{
  using namespace ed::animfilter;
  ChannelArenaMaybeOwner arena = get_summary_tree_for_context(*C);
  if (!arena.has_value()) {
    return;
  }
  if (!arena->root()) {
    return;
  }
  ScrArea *area = CTX_wm_area(C);
  /* In the graph editor we don't get the correct region from `bContext`. */
  ARegion *channels_region = BKE_area_find_region_type(area, RGN_TYPE_CHANNELS);
  BLI_assert(channels_region);
  bDopeSheet *dope_sheet = get_dopesheet_data_from_space(*C);
  if (!dope_sheet) {
    BLI_assert_unreachable();
    return;
  }
  bool show_summary = false;
  if (area->spacetype == SPACE_ACTION) {
    show_summary = dope_sheet->filterflag & ADS_FILTER_SUMMARY;
  }
  const wmWindow *win = CTX_wm_window(C);
  float2 cursor(win->runtime->eventstate->xy);
  cursor -= float2(channels_region->winrct.xmin, channels_region->winrct.ymin);
  const int channel_index = ANIM_UI_get_channel_index(
      channels_region->v2d, ui::view2d_region_to_view_y(&channels_region->v2d, cursor.y));
  AnimationChannel *channel_under_cursor = get_channel_by_index(
      arena->root(), show_summary, channel_index);
  if (!channel_under_cursor) {
    return;
  }

  /* A bit dirty but we just pass the enum value as the pointer. */
  const ChannelSettingKey key = ChannelSettingKey(reinterpret_cast<intptr_t>(setting_key));
  const ChannelSettings &channel_settings = channel_under_cursor->channel_settings();
  const ChannelSettingState state = channel_settings.get_state(key);
  BLI_assert_msg(state.is_defined(), "Non existent states shouldn't be drawn for a channel");
  /* Turns on OFF and MIXED, turns off ON. */
  channel_under_cursor->set_setting(key, state.value != ChannelSettingValue::ON);

  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, nullptr);
}

void delete_datachannel_source(DataChannel &data_channel, Set<void *> &deleted_data)
{
  switch (data_channel.data_type()) {
    case DataChannelType::DRIVER: {
      FCurve *fcurve = data_channel.get_source<FCurve>();
      ID *id = data_channel.tags().data_of_first_tag<ID>(ChannelTagType::ANIMATED_ID);
      if (!id) {
        BLI_assert_unreachable();
        return;
      }
      if (!deleted_data.add(fcurve)) {
        return;
      }
      animrig::animdata_fcurve_delete(BKE_animdata_from_id(id), fcurve);
      DEG_id_tag_update(id, ID_RECALC_ANIMATION);
      break;
    }

    case DataChannelType::FCURVE: {
      FCurve *fcurve = data_channel.get_source<FCurve>();
      const ChannelTag *action_tag = data_channel.tags().first_by_type(ChannelTagType::ACTION);
      if (!action_tag) {
        /* This can happen for NLA curves since they are not part of an action. */
        return;
      }
      animrig::Action &action = action_tag->source_data().data_as<bAction>()->wrap();
      if (!deleted_data.add(fcurve)) {
        return;
      }
      action_fcurve_remove(action, *fcurve);
      DEG_id_tag_update(&action.id, ID_RECALC_ANIMATION);
      break;
    }

    case DataChannelType::GREASE_PENCIL: {
      using namespace blender::bke::greasepencil;
      const ChannelTag *id_tag = data_channel.tags().first_by_type(ChannelTagType::ANIMATED_ID);
      if (!id_tag) {
        BLI_assert_unreachable();
        return;
      }
      GreasePencil *grease_pencil = id_cast<GreasePencil *>(id_tag->source_data().owner_id);
      Layer &layer = data_channel.get_source<GreasePencilLayer>()->wrap();
      if (!deleted_data.add(&layer)) {
        return;
      }
      grease_pencil->remove_layer(layer);
      DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
      break;
    }

    case DataChannelType::SENTINEL:
      break;
  }
}

void tag_id_for_update(AnimationChannel &channel)
{
  const ChannelTagSet &tags = channel.tags();
  /* We check for the ACTION tag first which exists on FCurve channels. That will also update any
   * ID using that action. */
  ID *owner_id = tags.data_of_first_tag<ID>(ChannelTagType::ACTION);
  if (!owner_id) {
    owner_id = tags.data_of_first_tag<ID>(ChannelTagType::ANIMATED_ID);
  }
  if (owner_id) {
    DEG_id_tag_update(owner_id, ID_RECALC_ANIMATION);
  }
}

}  // namespace ed::animfilter

/* -------------------------------------------------------------------- */
/** \name Operator Registration
 * \{ */

void ED_operatortypes_animchannels()
{
  WM_operatortype_append(ANIM_OT_channels_select_all);
  WM_operatortype_append(ANIM_OT_channels_select_box);

  WM_operatortype_append(ANIM_OT_channels_click);
  WM_operatortype_append(ANIM_OT_channel_select_keys);
  WM_operatortype_append(ANIM_OT_channels_rename);

  WM_operatortype_append(ANIM_OT_channels_select_filter);

  WM_operatortype_append(ANIM_OT_channels_setting_enable);
  WM_operatortype_append(ANIM_OT_channels_setting_disable);
  WM_operatortype_append(ANIM_OT_channels_setting_toggle);

  WM_operatortype_append(ANIM_OT_channel_view_pick);
  WM_operatortype_append(ANIM_OT_channels_view_selected);
  WM_operatortype_append(ANIM_OT_view_curve_in_graph_editor);

  WM_operatortype_append(ANIM_OT_channels_delete);

  /* XXX does this need to be a separate operator? */
  WM_operatortype_append(ANIM_OT_channels_editable_toggle);

  WM_operatortype_append(ANIM_OT_channels_move);

  WM_operatortype_append(ANIM_OT_channels_expand);
  WM_operatortype_append(ANIM_OT_channels_collapse);

  WM_operatortype_append(ANIM_OT_channels_fcurves_enable);

  WM_operatortype_append(ANIM_OT_channels_clean_empty);

  WM_operatortype_append(ANIM_OT_channels_group);
  WM_operatortype_append(ANIM_OT_channels_ungroup);

  WM_operatortype_append(ANIM_OT_channels_bake);

  WM_operatortype_append(ANIM_OT_slot_channels_move_to_new_action);
  WM_operatortype_append(ANIM_OT_separate_slots);
}

void ED_keymap_animchannels(wmKeyConfig *keyconf)
{
  /* TODO: check on a poll callback for this, to get hotkeys into menus. */

  WM_keymap_ensure(keyconf, "Animation Channels", SPACE_EMPTY, RGN_TYPE_WINDOW);
}

/** \} */

}  // namespace blender
