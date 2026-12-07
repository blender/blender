/* SPDX-FileCopyrightText: 2008 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edanimation
 */

#include <cmath>

#include "MEM_guardedalloc.h"

#include "DNA_object_types.h"
#include "DNA_scene_types.h"

#include "BLI_listbase.hh"
#include "BLI_math_vector_c.hh"
#include "BLI_string.hh"
#include "BLI_string_utf8.hh"
#include "BLI_utildefines.hh"

#include "BLT_translation.hh"

#include "BKE_animsys.hh"
#include "BKE_context.hh"
#include "BKE_idprop.hh"
#include "BKE_layer.hh"
#include "BKE_main.hh"
#include "BKE_report.hh"
#include "BKE_scene.hh"
#include "BKE_scene_context.hh"
#include "BKE_screen.hh"
#include "BKE_unit.hh"

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#include "GPU_immediate.hh"
#include "GPU_matrix.hh"
#include "GPU_state.hh"

#include "UI_interface.hh"
#include "UI_interface_icons.hh"
#include "UI_resources.hh"
#include "UI_view2d.hh"

#include "ED_anim_api.hh"
#include "ED_keyframes_edit.hh"
#include "ED_markers.hh"
#include "ED_numinput.hh"
#include "ED_object.hh"
#include "ED_screen.hh"
#include "ED_select_utils.hh"
#include "ED_transform.hh"
#include "ED_util.hh"

#include "DEG_depsgraph.hh"
#include "DEG_depsgraph_build.hh"

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Marker API
 * \{ */

ListBaseT<TimeMarker> *ED_scene_markers_get(const bContext *C, Scene *scene)
{
  if (!scene) {
    return nullptr;
  }

  bAnimContext ac;
  if (!ANIM_animdata_get_context(C, &ac)) {
    return &scene->markers;
  }
  return ac.markers;
}

ID *ED_markers_get_owner_id(const bContext *C, Scene *scene)
{
  if (!scene) {
    return nullptr;
  }

  bAnimContext ac;
  if (!ANIM_animdata_get_context(C, &ac)) {
    return &scene->id;
  }

  if (ac.active_action && ac.spacetype == SPACE_ACTION &&
      ELEM(ac.datatype, ANIMCONT_ACTION, ANIMCONT_SHAPEKEY))
  {
    const SpaceAction *saction = ac.area->spacedata.first_as<SpaceAction>();
    if (saction->flag & SACTION_POSEMARKERS_SHOW) {
      return &ac.active_action->id;
    }
  }
  return &scene->id;
}

ListBaseT<TimeMarker> *ED_scene_markers_get_from_area(const Main &bmain,
                                                      Scene *scene,
                                                      ViewLayer *view_layer,
                                                      const ScrArea *area)
{
  if (!scene) {
    return nullptr;
  }

  /* If the area is the dopesheet, AND it is configured to show scene markers (instead of
   * pose/action markers), directly go for the scene markers. */
  if (area->spacetype == SPACE_ACTION) {
    const SpaceAction *saction = area->spacedata.first_as<SpaceAction>();
    if (!(saction->flag & SACTION_POSEMARKERS_SHOW)) {
      return &scene->markers;
    }
  }

  bAction *active_action = ANIM_active_action_from_area(bmain, scene, view_layer, area);
  if (active_action) {
    return &active_action->markers;
  }
  return &scene->markers;
}

/* ............. */

ListBaseT<TimeMarker> *ED_context_get_markers(const bContext *C)
{
  return ED_scene_markers_get(C, CTX_data_scene(C));
}

ListBaseT<TimeMarker> *ED_sequencer_context_get_markers(const bContext *C)
{
  return ED_scene_markers_get(C, CTX_data_sequencer_scene(C));
}

/* --------------------------------- */

int ED_markers_post_apply_transform(
    ListBaseT<TimeMarker> *markers, Scene *scene, int mode, float value, char side)
{
  float cfra = float(scene->r.cfra);
  int changed_tot = 0;

  /* sanity check - no markers, or locked markers */
  if ((scene->toolsettings->lock_markers) || (markers == nullptr)) {
    return changed_tot;
  }

  /* affect selected markers - it's unlikely that we will want to affect all in this way? */
  for (TimeMarker &marker : *markers) {
    if (marker.flag & SELECT) {
      switch (mode) {
        case ed::transform::TFM_TIME_TRANSLATE:
        case ed::transform::TFM_TIME_EXTEND: {
          /* apply delta if marker is on the right side of the current frame */
          if ((side == 'B') || (side == 'L' && marker.frame < cfra) ||
              (side == 'R' && marker.frame >= cfra))
          {
            marker.frame += round_fl_to_int(value);
            changed_tot++;
          }
          break;
        }
        case ed::transform::TFM_TIME_SCALE: {
          /* rescale the distance between the marker and the current frame */
          marker.frame = cfra + round_fl_to_int(float(marker.frame - cfra) * value);
          changed_tot++;
          break;
        }
      }
    }
  }

  return changed_tot;
}

/* --------------------------------- */

TimeMarker *ED_markers_find_nearest_marker(ListBaseT<TimeMarker> *markers, const float frame)
{
  if (markers == nullptr || markers->is_empty()) {
    return nullptr;
  }

  /* Always initialize the first so it's guaranteed to return a marker
   * even if `frame` is NAN or the deltas are not finite. see: #136059. */
  TimeMarker *marker = markers->first();
  TimeMarker *nearest = marker;
  float min_dist = fabsf(float(marker->frame) - frame);
  for (marker = marker->next; marker; marker = marker->next) {
    const float dist = fabsf(float(marker->frame) - frame);
    if (dist < min_dist) {
      min_dist = dist;
      nearest = marker;
    }
  }

  return nearest;
}

int ED_markers_find_nearest_marker_time(ListBaseT<TimeMarker> *markers, float x)
{
  TimeMarker *nearest = ED_markers_find_nearest_marker(markers, x);
  return (nearest) ? (nearest->frame) : round_fl_to_int(x);
}

void ED_markers_get_minmax(ListBaseT<TimeMarker> *markers,
                           short sel,
                           float *r_first,
                           float *r_last)
{
  float min, max;

  /* sanity check */
  // printf("markers = %p -  %p, %p\n", markers, markers->first, markers->last);
  if (ELEM(nullptr, markers, markers->first(), markers->last())) {
    *r_first = 0.0f;
    *r_last = 0.0f;
    return;
  }

  min = FLT_MAX;
  max = -FLT_MAX;
  for (TimeMarker &marker : *markers) {
    if (!sel || (marker.flag & SELECT)) {
      if (marker.frame < min) {
        min = float(marker.frame);
      }
      if (marker.frame > max) {
        max = float(marker.frame);
      }
    }
  }

  /* set the min/max values */
  *r_first = min;
  *r_last = max;
}

/**
 * Function used in operator polls, checks whether the markers region is currently drawn in the
 * editor in which the operator is called.
 */
static bool operator_markers_region_active(bContext *C)
{
  ScrArea *area = CTX_wm_area(C);
  if (area == nullptr) {
    return false;
  }

  if (ui::view2d_fromcontext(C) == nullptr) {
    return false;
  }

  switch (area->spacetype) {
    case SPACE_ACTION: {
      SpaceAction *saction = area->spacedata.first_as<SpaceAction>();
      if (saction->flag & SACTION_SHOW_MARKERS) {
        return true;
      }
      break;
    }
    case SPACE_GRAPH: {
      SpaceGraph *sipo = area->spacedata.first_as<SpaceGraph>();
      if (sipo->mode != SIPO_MODE_DRIVERS && sipo->flag & SIPO_SHOW_MARKERS) {
        return true;
      }
      break;
    }
    case SPACE_NLA: {
      SpaceNla *snla = area->spacedata.first_as<SpaceNla>();
      if (snla->flag & SNLA_SHOW_MARKERS) {
        return true;
      }
      break;
    }
    case SPACE_SEQ: {
      SpaceSeq *seq = area->spacedata.first_as<SpaceSeq>();
      if (seq->flag & SEQ_SHOW_MARKERS) {
        return true;
      }
      break;
    }
  }
  return false;
}

static TimeMarker *region_position_is_over_marker(const View2D *v2d,
                                                  ListBaseT<TimeMarker> *markers,
                                                  float region_x)
{
  if (markers == nullptr || markers->is_empty()) {
    return nullptr;
  }

  float frame_at_position = ui::view2d_region_to_view_x(v2d, region_x);
  TimeMarker *nearest_marker = ED_markers_find_nearest_marker(markers, frame_at_position);
  float pixel_distance = ui::view2d_scale_get_x(v2d) *
                         fabsf(nearest_marker->frame - frame_at_position);

  if (pixel_distance <= UI_ICON_SIZE) {
    return nearest_marker;
  }
  return nullptr;
}

/* --------------------------------- */

/** Adds a marker to list of `cfra` elements. */
static void add_marker_to_cfra_elem(ListBaseT<CfraElem> *lb,
                                    TimeMarker *marker,
                                    const bool only_selected)
{
  CfraElem *ce, *cen;

  /* should this one only be considered if it is selected? */
  if (only_selected && ((marker->flag & SELECT) == 0)) {
    return;
  }

  /* insertion sort - try to find a previous cfra elem */
  for (ce = lb->first(); ce; ce = ce->next) {
    if (ce->cfra == marker->frame) {
      /* do because of double keys */
      if (marker->flag & SELECT) {
        ce->sel = marker->flag;
      }
      return;
    }
    if (ce->cfra > marker->frame) {
      break;
    }
  }

  cen = MEM_new_zeroed<CfraElem>("add_to_cfra_elem");
  if (ce) {
    BLI_insertlinkbefore(lb, ce, cen);
  }
  else {
    BLI_addtail(lb, cen);
  }

  cen->cfra = marker->frame;
  cen->sel = marker->flag;
}

void ED_markers_make_cfra_list(ListBaseT<TimeMarker> *markers,
                               ListBaseT<CfraElem> *lb,
                               const bool only_selected)
{
  if (lb) {
    /* Clear the list first, since callers have no way of knowing
     * whether this terminated early otherwise. This may lead
     * to crashes if the user didn't clear the memory first.
     */
    lb->first_ = lb->last_ = nullptr;
  }
  else {
    return;
  }

  if (markers == nullptr) {
    return;
  }

  for (TimeMarker &marker : *markers) {
    add_marker_to_cfra_elem(lb, &marker, only_selected);
  }
}

void ED_markers_select_all(ListBaseT<TimeMarker> *markers, int action)
{
  if (action == SEL_TOGGLE) {
    action = ED_markers_get_first_selected(markers) ? SEL_DESELECT : SEL_SELECT;
  }

  for (TimeMarker &marker : *markers) {
    if (action == SEL_SELECT) {
      marker.flag |= SELECT;
    }
    else if (action == SEL_DESELECT) {
      marker.flag &= ~SELECT;
    }
    else if (action == SEL_INVERT) {
      marker.flag ^= SELECT;
    }
    else {
      BLI_assert(0);
    }
  }
}

/* --------------------------------- */

TimeMarker *ED_markers_get_first_selected(ListBaseT<TimeMarker> *markers)
{
  if (markers) {
    for (TimeMarker &marker : *markers) {
      if (marker.flag & SELECT) {
        return &marker;
      }
    }
  }

  return nullptr;
}

bool ED_markers_region_visible(const ScrArea *area, const ARegion *region)
{
  if (region->winy <= (UI_ANIM_MINY + UI_MARKER_MARGIN_Y)) {
    return false;
  }

  switch (area->spacetype) {
    case SPACE_ACTION: {
      const SpaceAction *saction = area->spacedata.first_as<SpaceAction>();
      if ((saction->flag & SACTION_SHOW_MARKERS) == 0) {
        return false;
      }
      break;
    }
    case SPACE_GRAPH: {
      const SpaceGraph *sgraph = area->spacedata.first_as<SpaceGraph>();
      if (sgraph->mode == SIPO_MODE_DRIVERS) {
        return false;
      }
      if ((sgraph->flag & SIPO_SHOW_MARKERS) == 0) {
        return false;
      }
      break;
    }
    case SPACE_NLA: {
      const SpaceNla *snla = area->spacedata.first_as<SpaceNla>();
      if ((snla->flag & SNLA_SHOW_MARKERS) == 0) {
        return false;
      }
      break;
    }
    case SPACE_SEQ: {
      const SpaceSeq *seq = area->spacedata.first_as<SpaceSeq>();
      if ((seq->flag & SEQ_SHOW_MARKERS) == 0) {
        return false;
      }
      break;
    }
    default:
      /* Unexpected editor type that shows no markers. */
      BLI_assert_unreachable();
      return false;
  }

  return true;
}

/* --------------------------------- */

void debug_markers_print_list(ListBaseT<TimeMarker> *markers)
{
  /* NOTE: do NOT make static or use `ifdef`'s as "unused code".
   * That's too much trouble when we need to use for quick debugging! */
  if (markers == nullptr) {
    printf("No markers list to print debug for\n");
    return;
  }

  printf("List of markers follows: -----\n");

  for (TimeMarker &marker : *markers) {
    printf("\t'%s' on %d at %p with %u\n",
           marker.name,
           marker.frame,
           static_cast<void *>(&marker),
           marker.flag);
  }

  printf("End of list ------------------\n");
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Marker Drawing
 * \{ */

static void marker_color_get(const TimeMarker *marker, uchar *r_color)
{
  if (marker->flag & SELECT) {
    ui::theme::get_color_4ubv(TH_TIME_MARKER_LINE_SELECTED, r_color);
  }
  else {
    ui::theme::get_color_4ubv(TH_TIME_MARKER_LINE, r_color);
  }
}

static void draw_marker_name(const uchar *text_color,
                             const uiFontStyle *fstyle,
                             TimeMarker *marker,
                             float marker_x,
                             float xmax,
                             float text_y)
{
  const char *name = marker->name;
  uchar final_text_color[4];

  copy_v4_v4_uchar(final_text_color, text_color);

  if (marker->camera) {
    Object *camera = marker->camera;
    name = camera->id.name + 2;
    if (camera->visibility_flag & OB_HIDE_RENDER) {
      final_text_color[3] = 100;
    }
  }

  const int icon_half_width = UI_ICON_SIZE * 0.6;
  ui::FontStyleDrawParams fs_params{};
  fs_params.align = ui::UI_STYLE_TEXT_LEFT;
  fs_params.word_wrap = 0;

  rcti rect{};
  rect.xmin = marker_x + icon_half_width;
  rect.xmax = xmax - icon_half_width;
  rect.ymin = text_y;
  rect.ymax = text_y;

  fontstyle_draw(fstyle, &rect, name, strlen(name), final_text_color, &fs_params);
}

static void draw_marker_line(const uchar *color, int xpos, int ymin, int ymax)
{
  GPUVertFormat *format = immVertexFormat();
  uint pos = GPU_vertformat_attr_add(format, "pos", gpu::VertAttrType::SFLOAT_32_32);

  immBindBuiltinProgram(GPU_SHADER_3D_LINE_DASHED_UNIFORM_COLOR);

  float viewport_size[4];
  GPU_viewport_size_get_f(viewport_size);
  immUniform2f("viewport_size", viewport_size[2] / UI_SCALE_FAC, viewport_size[3] / UI_SCALE_FAC);

  immUniformColor4ubv(color);
  immUniform1i("colors_len", 0); /* "simple" mode */
  immUniform1f("dash_width", 6.0f);
  immUniform1f("udash_factor", 0.5f);

  immBegin(GPU_PRIM_LINES, 2);
  immVertex2f(pos, xpos, ymin);
  immVertex2f(pos, xpos, ymax);
  immEnd();

  immUnbindProgram();
}

static int marker_get_icon_id(TimeMarker *marker, int flag)
{
  if (flag & DRAW_MARKERS_LOCAL) {
    return (marker->flag & SELECT) ? ICON_PMARKER_SEL : ICON_PMARKER;
  }
  if (marker->camera) {
    return (marker->flag & SELECT) ? ICON_OUTLINER_OB_CAMERA : ICON_CAMERA_DATA;
  }
  return (marker->flag & SELECT) ? ICON_MARKER_HLT : ICON_MARKER;
}

static void draw_marker(
    const uiFontStyle *fstyle, TimeMarker *marker, int xpos, int xmax, int flag, int region_height)
{
  uchar marker_color[4];

  marker_color_get(marker, marker_color);

  GPU_blend(GPU_BLEND_ALPHA);

  draw_marker_line(marker_color, xpos, UI_SCALE_FAC * 22, region_height);

  int icon_id = marker_get_icon_id(marker, flag);

  constexpr int marker_y = 10;

  ui::icon_draw_ex(xpos - (0.5f * UI_ICON_SIZE) - (0.5f * U.pixelsize),
                   UI_SCALE_FAC * marker_y,
                   icon_id,
                   UI_INV_SCALE_FAC,
                   1.0f,
                   0.0f,
                   marker_color,
                   false,
                   UI_NO_ICON_OVERLAY_TEXT);

  GPU_blend(GPU_BLEND_NONE);

  /* Adding an offset because the text is drawn downwards, but the icon is drawn upwards. */
  float name_y = UI_SCALE_FAC * (marker_y + 5);
  /* Give an offset to the marker that is elevated. */
  if (marker->flag & TIME_MARKER_ELEVATED_TEMP) {
    name_y += UI_SCALE_FAC * 6;
  }
  draw_marker_name(marker_color, fstyle, marker, xpos, xmax, name_y);
}

static void draw_markers_background(const rctf *rect)
{
  uint pos = GPU_vertformat_attr_add(immVertexFormat(), "pos", gpu::VertAttrType::SFLOAT_32_32);
  immBindBuiltinProgram(GPU_SHADER_3D_UNIFORM_COLOR);

  uchar shade[4];
  ui::theme::get_color_4ubv(TH_TIME_SCRUB_BACKGROUND, shade);

  immUniformColor4ubv(shade);

  GPU_blend(GPU_BLEND_ALPHA);

  immRectf(pos, rect->xmin, rect->ymin, rect->xmax, rect->ymax);

  GPU_blend(GPU_BLEND_NONE);

  immUnbindProgram();
}

static bool marker_is_in_frame_range(TimeMarker *marker, const int frame_range[2])
{
  if (marker->frame < frame_range[0]) {
    return false;
  }
  if (marker->frame > frame_range[1]) {
    return false;
  }
  return true;
}

static void get_marker_region_rect(View2D *v2d, rctf *r_rect)
{
  r_rect->xmin = v2d->cur.xmin;
  r_rect->xmax = v2d->cur.xmax;
  r_rect->ymin = 0;
  r_rect->ymax = UI_MARKER_MARGIN_Y;
}

static void get_marker_clip_frame_range(View2D *v2d, float xscale, int r_range[2])
{
  float font_width_max = (10 * UI_SCALE_FAC) / xscale;
  r_range[0] = v2d->cur.xmin - sizeof(TimeMarker::name) * font_width_max;
  r_range[1] = v2d->cur.xmax + font_width_max;
}

static int markers_frame_sort(const void *a, const void *b)
{
  const TimeMarker *marker_a = static_cast<const TimeMarker *>(a);
  const TimeMarker *marker_b = static_cast<const TimeMarker *>(b);

  return marker_a->frame > marker_b->frame;
}

void ED_markers_draw(const bContext *C, int flag)
{
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  if (markers == nullptr || markers->is_empty()) {
    return;
  }

  ARegion *region = CTX_wm_region(C);
  View2D *v2d = ui::view2d_fromcontext(C);
  int cfra = CTX_data_scene(C)->r.cfra;

  GPU_line_width(1.0f);

  rctf markers_region_rect;
  get_marker_region_rect(v2d, &markers_region_rect);

  draw_markers_background(&markers_region_rect);

  /* no time correction for framelen! space is drawn with old values */
  float xscale, dummy;
  ui::view2d_scale_get(v2d, &xscale, &dummy);
  GPU_matrix_push();
  GPU_matrix_scale_2f(1.0f / xscale, 1.0f);

  int clip_frame_range[2];
  get_marker_clip_frame_range(v2d, xscale, clip_frame_range);

  const uiFontStyle *fstyle = UI_FSTYLE_WIDGET;

  /* Markers are not stored by frame order, so we need to sort it here. */
  ListBaseT<TimeMarker> sorted_markers;

  BLI_duplicatelist(&sorted_markers, markers);
  BLI_listbase_sort(&sorted_markers, markers_frame_sort);

  /**
   * Set a temporary bit in the marker's flag to indicate that it should be elevated.
   * This bit will be flipped back at the end of this function.
   */
  for (TimeMarker &marker : sorted_markers) {
    const bool is_elevated = (marker.flag & SELECT) ||
                             (cfra >= marker.frame &&
                              (marker.next == nullptr || cfra < marker.next->frame));
    SET_FLAG_FROM_TEST(marker.flag, is_elevated, TIME_MARKER_ELEVATED_TEMP);
  }

  /* Separate loops in order to draw selected markers on top. */

  /**
   * Draw non-elevated markers first.
   * Note that unlike the elevated markers, these marker names will always be clipped by the
   * proceeding marker. This is done because otherwise, the text overlaps with the icon of the
   * marker itself.
   */
  for (TimeMarker &marker : sorted_markers) {
    if ((marker.flag & TIME_MARKER_ELEVATED_TEMP) == 0 &&
        marker_is_in_frame_range(&marker, clip_frame_range))
    {
      const int xmax = marker.next ? marker.next->frame : clip_frame_range[1] + 1;
      draw_marker(fstyle, &marker, marker.frame * xscale, xmax * xscale, flag, region->winy);
    }
  }

  /* Now draw the elevated markers */
  for (TimeMarker *marker = sorted_markers.first(); marker != nullptr;) {

    /* Skip this marker if it is elevated or out of the frame range. */
    if ((marker->flag & TIME_MARKER_ELEVATED_TEMP) == 0 ||
        !marker_is_in_frame_range(marker, clip_frame_range))
    {
      marker = marker->next;
      continue;
    }

    /* Find the next elevated marker. */
    /* We use the next marker to determine how wide our text should be */
    TimeMarker *next_marker = marker->next;
    while (next_marker != nullptr && (next_marker->flag & TIME_MARKER_ELEVATED_TEMP) == 0) {
      next_marker = next_marker->next;
    }

    const int xmax = next_marker ? next_marker->frame : clip_frame_range[1] + 1;
    draw_marker(fstyle, marker, marker->frame * xscale, xmax * xscale, flag, region->winy);

    marker = next_marker;
  }

  /* Reset the elevated flag. */
  for (TimeMarker &marker : sorted_markers) {
    marker.flag &= ~TIME_MARKER_ELEVATED_TEMP;
  }

  sorted_markers.free_no_destruct();

  GPU_matrix_pop();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Marker Wrappers API
 *
 * These wrappers allow marker operators to function within the confines
 * of standard animation editors, such that they can coexist with the
 * primary operations of those editors.
 * \{ */

/* ------------------------ */

/* special poll() which checks if there are selected markers first */
static bool ed_markers_poll_selected_markers(bContext *C)
{
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);

  if (!operator_markers_region_active(C)) {
    return false;
  }

  /* check if some marker is selected */
  if (ED_markers_get_first_selected(markers) == nullptr) {
    CTX_wm_operator_poll_msg_set(C, "No markers are selected");
    return false;
  }

  return true;
}

static bool ed_markers_poll_selected_no_locked_markers(bContext *C)
{
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  ToolSettings *ts = CTX_data_tool_settings(C);

  if (!operator_markers_region_active(C)) {
    return false;
  }

  if (ts->lock_markers) {
    CTX_wm_operator_poll_msg_set(C, "Markers are locked");
    return false;
  }

  /* check if some marker is selected */
  if (ED_markers_get_first_selected(markers) == nullptr) {
    CTX_wm_operator_poll_msg_set(C, "No markers are selected");
    return false;
  }

  return true;
}

/* special poll() which checks if there are any markers at all first */
static bool ed_markers_poll_markers_exist(bContext *C)
{
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  ToolSettings *ts = CTX_data_tool_settings(C);

  if (ts->lock_markers || !operator_markers_region_active(C)) {
    return false;
  }

  /* list of markers must exist, as well as some markers in it! */
  return (markers && markers->first());
}

static bool ed_markers_poll_markers_exist_visible(bContext *C)
{
  ScrArea *area = CTX_wm_area(C);
  if (area == nullptr) {
    return false;
  }

  /* Minimum vertical size to select markers, while still scrubbing frames. */
  ARegion *region = BKE_area_find_region_type(area, RGN_TYPE_WINDOW);
  if (region && region->winy < UI_MARKERS_MINY) {
    return false;
  }

  return ed_markers_poll_markers_exist(C);
}

static bool ed_markers_poll_no_locked_markers(bContext *C)
{
  if (!operator_markers_region_active(C)) {
    return false;
  }

  ToolSettings *ts = CTX_data_tool_settings(C);
  if (ts->lock_markers) {
    CTX_wm_operator_poll_msg_set(C, "Markers are locked");
    return false;
  }

  return true;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Add Markers
 * \{ */

/* add TimeMarker at current frame */
static wmOperatorStatus ed_marker_add_exec(bContext *C, wmOperator * /*op*/)
{
  Scene *scene = bke::scene_or_sequencer_scene_from_context(*C);
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);

  if (markers == nullptr || scene == nullptr) {
    return OPERATOR_CANCELLED;
  }

  const int frame = scene->r.cfra;

  /* prefer not having 2 markers at the same place,
   * though the user can move them to overlap once added */
  for (TimeMarker &marker : *markers) {
    if (marker.frame == frame) {
      return OPERATOR_CANCELLED;
    }
  }

  ED_markers_select_all(markers, SEL_DESELECT);

  TimeMarker *marker = MEM_new<TimeMarker>("TimeMarker");
  marker->flag = SELECT;
  marker->frame = frame;
  SNPRINTF_UTF8(marker->name, "F_%02d", frame);
  BLI_addtail(markers, marker);

  WM_event_add_notifier(C, NC_SCENE | ND_MARKERS, nullptr);
  WM_event_add_notifier(C, NC_ANIMATION | ND_MARKERS, nullptr);

  return OPERATOR_FINISHED;
}

static void MARKER_OT_add(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Add Time Marker";
  ot->description = "Add a new time marker";
  ot->idname = "MARKER_OT_add";

  /* API callbacks. */
  ot->exec = ed_marker_add_exec;
  ot->poll = ed_markers_poll_no_locked_markers;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Transform Markers
 * \{ */

/* operator state vars used:
 *    frames: delta movement
 *
 * functions:
 *
 *     init()   check selection, add customdata with old values and some lookups
 *
 *     apply()  do the actual movement
 *
 *     exit()    cleanup, send notifier
 *
 *     cancel() to escape from modal
 *
 * callbacks:
 *
 *     exec()    calls init, apply, exit
 *
 *     invoke() calls init, adds modal handler
 *
 *     modal()    accept modal events while doing it, ends with apply and exit, or cancel
 */

struct MarkerMove {
  SpaceLink *slink;
  ListBaseT<TimeMarker> *markers;
  short event_type, event_val; /* store invoke-event, to verify */
  int *oldframe, evtx, firstx;
  NumInput num;
};

static bool ed_marker_move_use_time(MarkerMove *mm)
{
  if (((mm->slink->spacetype == SPACE_SEQ) &&
       !(reinterpret_cast<SpaceSeq *>(mm->slink)->flag & SEQ_DRAWFRAMES)) ||
      ((mm->slink->spacetype == SPACE_ACTION) &&
       (reinterpret_cast<SpaceAction *>(mm->slink)->flag & SACTION_DRAWTIME)) ||
      ((mm->slink->spacetype == SPACE_GRAPH) &&
       (reinterpret_cast<SpaceGraph *>(mm->slink)->flag & SIPO_DRAWTIME)) ||
      ((mm->slink->spacetype == SPACE_NLA) &&
       (reinterpret_cast<SpaceNla *>(mm->slink)->flag & SNLA_DRAWTIME)))
  {
    return true;
  }

  return false;
}

static void ed_marker_move_update_header(bContext *C, wmOperator *op)
{
  Scene *scene = bke::scene_or_sequencer_scene_from_context(*C);
  MarkerMove *mm = static_cast<MarkerMove *>(op->customdata);
  TimeMarker *marker, *selmarker = nullptr;
  const int ofs = RNA_int_get(op->ptr, "frames");
  char str[UI_MAX_DRAW_STR];
  char str_ofs[NUM_STR_REP_LEN];
  int totmark;
  const bool use_time = ed_marker_move_use_time(mm);

  for (totmark = 0, marker = mm->markers->first(); marker; marker = marker->next) {
    if (marker->flag & SELECT) {
      selmarker = marker;
      totmark++;
    }
  }

  if (hasNumInput(&mm->num)) {
    outputNumInput(&mm->num, str_ofs, scene->unit);
  }
  else if (use_time) {
    SNPRINTF_UTF8(str_ofs, "%.2f", FRA2TIME(ofs));
  }
  else {
    SNPRINTF_UTF8(str_ofs, "%d", ofs);
  }

  if (totmark == 1 && selmarker) {
    /* we print current marker value */
    if (use_time) {
      SNPRINTF_UTF8(str, IFACE_("Marker %.2f offset %s"), FRA2TIME(selmarker->frame), str_ofs);
    }
    else {
      SNPRINTF_UTF8(str, IFACE_("Marker %d offset %s"), selmarker->frame, str_ofs);
    }
  }
  else {
    SNPRINTF_UTF8(str, IFACE_("Marker offset %s"), str_ofs);
  }

  ED_area_status_text(CTX_wm_area(C), str);
}

/* copy selection to temp buffer */
/* return 0 if not OK */
static bool ed_marker_move_init(bContext *C, wmOperator *op)
{
  Scene *scene = bke::scene_or_sequencer_scene_from_context(*C);
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  MarkerMove *mm;
  TimeMarker *marker;
  int a, totmark;

  if (markers == nullptr) {
    return false;
  }

  for (totmark = 0, marker = markers->first(); marker; marker = marker->next) {
    if (marker->flag & SELECT) {
      totmark++;
    }
  }

  if (totmark == 0) {
    return false;
  }

  op->customdata = mm = MEM_new_zeroed<MarkerMove>("Markermove");
  mm->slink = CTX_wm_space_data(C);
  mm->markers = markers;
  mm->oldframe = MEM_new_array_zeroed<int>(totmark, "MarkerMove oldframe");

  initNumInput(&mm->num);
  mm->num.idx_max = 0; /* one axis */
  mm->num.val_flag[0] |= NUM_NO_FRACTION;
  mm->num.unit_sys = scene->unit.system;
  /* No time unit supporting frames currently... */
  mm->num.unit_type[0] = ed_marker_move_use_time(mm) ? B_UNIT_TIME : B_UNIT_NONE;

  for (a = 0, marker = markers->first(); marker; marker = marker->next) {
    if (marker->flag & SELECT) {
      mm->oldframe[a] = marker->frame;
      a++;
    }
  }

  return true;
}

/* free stuff */
static void ed_marker_move_exit(bContext *C, wmOperator *op)
{
  MarkerMove *mm = static_cast<MarkerMove *>(op->customdata);

  /* free data */
  MEM_delete(mm->oldframe);
  MEM_delete(mm);
  op->customdata = nullptr;

  /* clear custom header prints */
  ED_area_status_text(CTX_wm_area(C), nullptr);
}

static wmOperatorStatus ed_marker_move_invoke(bContext *C, wmOperator *op, const wmEvent *event)
{
  const bool tweak = RNA_struct_find_property(op->ptr, "tweak") &&
                     RNA_boolean_get(op->ptr, "tweak");

  if (tweak) {
    ARegion *region = CTX_wm_region(C);
    View2D *v2d = &region->v2d;
    const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
    ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                    ED_context_get_markers(C);
    if (!region_position_is_over_marker(v2d, markers, event->xy[0] - region->winrct.xmin)) {
      return OPERATOR_CANCELLED | OPERATOR_PASS_THROUGH;
    }
  }

  if (ed_marker_move_init(C, op)) {
    MarkerMove *mm = static_cast<MarkerMove *>(op->customdata);

    mm->evtx = event->xy[0];
    mm->firstx = event->xy[0];
    mm->event_type = event->type;
    mm->event_val = event->val;

    /* add temp handler */
    WM_event_add_modal_handler(C, op);

    /* Reset frames delta. */
    RNA_int_set(op->ptr, "frames", 0);

    ed_marker_move_update_header(C, op);

    return OPERATOR_RUNNING_MODAL;
  }

  return OPERATOR_CANCELLED;
}

/* NOTE: init has to be called successfully. */
static void ed_marker_move_apply(bContext *C, wmOperator *op)
{
  bScreen *screen = CTX_wm_screen(C);
  Scene *scene = bke::scene_or_sequencer_scene_from_context(*C);
  Object *camera = scene->camera;
  MarkerMove *mm = static_cast<MarkerMove *>(op->customdata);
  TimeMarker *marker;
  int a, ofs;
  bool camera_marker_moved = false;

  ofs = RNA_int_get(op->ptr, "frames");
  for (a = 0, marker = mm->markers->first(); marker; marker = marker->next) {
    if (marker->flag & SELECT) {
      marker->frame = mm->oldframe[a] + ofs;
      camera_marker_moved |= marker->camera != nullptr;
      a++;
    }
  }

  if (camera_marker_moved) {
    DEG_id_tag_update(&scene->id, ID_RECALC_AUDIO_LISTENER);
  }

  WM_event_add_notifier(C, NC_SCENE | ND_MARKERS, nullptr);
  WM_event_add_notifier(C, NC_ANIMATION | ND_MARKERS, nullptr);

  /* so we get view3d redraws */
  BKE_scene_camera_switch_update(scene);

  if (camera != scene->camera) {
    BKE_screen_view3d_scene_sync(screen, scene);
    WM_event_add_notifier(C, NC_SCENE | NA_EDITED, scene);
  }
}

/* only for modal */
static void ed_marker_move_cancel(bContext *C, wmOperator *op)
{
  RNA_int_set(op->ptr, "frames", 0);
  ed_marker_move_apply(C, op);
  ed_marker_move_exit(C, op);
}

static wmOperatorStatus ed_marker_move_modal(bContext *C, wmOperator *op, const wmEvent *event)
{
  Scene *scene = bke::scene_or_sequencer_scene_from_context(*C);
  MarkerMove *mm = static_cast<MarkerMove *>(op->customdata);
  View2D *v2d = ui::view2d_fromcontext(C);
  const bool has_numinput = hasNumInput(&mm->num);
  const bool use_time = ed_marker_move_use_time(mm);

  /* Modal numinput active, try to handle numeric inputs first... */
  if (event->val == KM_PRESS && has_numinput && handleNumInput(C, &mm->num, event)) {
    float value = float(RNA_int_get(op->ptr, "frames"));

    applyNumInput(&mm->num, &value);
    if (use_time) {
      value = TIME2FRA(value);
    }

    RNA_int_set(op->ptr, "frames", int(value));
    ed_marker_move_apply(C, op);
    ed_marker_move_update_header(C, op);
  }
  else {
    bool handled = false;
    switch (event->type) {
      case EVT_ESCKEY:
        ed_marker_move_cancel(C, op);
        return OPERATOR_CANCELLED;
      case RIGHTMOUSE:
        /* press = user manually demands transform to be canceled */
        if (event->val == KM_PRESS) {
          ed_marker_move_cancel(C, op);
          return OPERATOR_CANCELLED;
        }
        /* else continue; <--- see if release event should be caught for tweak-end */
        ATTR_FALLTHROUGH;

      case EVT_RETKEY:
      case EVT_PADENTER:
      case LEFTMOUSE:
      case MIDDLEMOUSE:
        if (WM_event_is_modal_drag_exit(event, mm->event_type, mm->event_val)) {
          ed_marker_move_exit(C, op);
          WM_event_add_notifier(C, NC_SCENE | ND_MARKERS, nullptr);
          WM_event_add_notifier(C, NC_ANIMATION | ND_MARKERS, nullptr);
          return OPERATOR_FINISHED;
        }
        break;
      case MOUSEMOVE:
        if (!has_numinput) {
          float dx;

          dx = BLI_rctf_size_x(&v2d->cur) / BLI_rcti_size_x(&v2d->mask);

          if (event->xy[0] != mm->evtx) { /* XXX maybe init for first time */
            float fac;

            mm->evtx = event->xy[0];
            fac = (float(event->xy[0] - mm->firstx) * dx);

            apply_keyb_grid((event->modifier & KM_SHIFT) != 0,
                            (event->modifier & KM_CTRL) != 0,
                            &fac,
                            0.0,
                            scene->frames_per_second(),
                            0.1 * scene->frames_per_second(),
                            0);

            RNA_int_set(op->ptr, "frames", int(fac));
            ed_marker_move_apply(C, op);
            ed_marker_move_update_header(C, op);
          }
        }
        break;
      default: {
        break;
      }
    }

    if (!handled && event->val == KM_PRESS && handleNumInput(C, &mm->num, event)) {
      float value = float(RNA_int_get(op->ptr, "frames"));

      applyNumInput(&mm->num, &value);
      if (use_time) {
        value = TIME2FRA(value);
      }

      RNA_int_set(op->ptr, "frames", int(value));
      ed_marker_move_apply(C, op);
      ed_marker_move_update_header(C, op);
    }
  }

  return OPERATOR_RUNNING_MODAL;
}

static wmOperatorStatus ed_marker_move_exec(bContext *C, wmOperator *op)
{
  if (ed_marker_move_init(C, op)) {
    ed_marker_move_apply(C, op);
    ed_marker_move_exit(C, op);
    return OPERATOR_FINISHED;
  }
  return OPERATOR_PASS_THROUGH;
}

static void MARKER_OT_move(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Move Time Marker";
  ot->description = "Move selected time marker(s)";
  ot->idname = "MARKER_OT_move";

  /* API callbacks. */
  ot->exec = ed_marker_move_exec;
  ot->invoke = ed_marker_move_invoke;
  ot->modal = ed_marker_move_modal;
  ot->poll = ed_markers_poll_selected_no_locked_markers;
  ot->cancel = ed_marker_move_cancel;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO | OPTYPE_BLOCKING | OPTYPE_GRAB_CURSOR_X;

  /* rna storage */
  rna::StructBuilder srna = ot->srna;
  srna.add_int("frames").label("Frames").range(INT_MIN, INT_MAX);
  srna.add_bool("tweak")
      .label("Tweak")
      .description("Operator has been activated using a click-drag event")
      .hidden()
      .skip_save();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Duplicate Markers
 * \{ */

/* operator state vars used:
 *    frames: delta movement
 *
 * functions:
 *
 *     apply()  do the actual duplicate
 *
 * callbacks:
 *
 *     exec()    calls apply, move_exec
 *
 *     invoke() calls apply, move_invoke
 *
 *     modal()    uses move_modal
 */

/* duplicate selected TimeMarkers */
static void ed_marker_duplicate_apply(bContext *C)
{
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  if (markers == nullptr) {
    return;
  }

  /* go through the list of markers, duplicate selected markers and add duplicated copies
   * to the beginning of the list (unselect original markers)
   */
  for (TimeMarker &marker : *markers) {
    if (marker.flag & SELECT) {
      /* unselect selected marker */
      marker.flag &= ~SELECT;

      /* create and set up new marker */
      TimeMarker *newmarker = MEM_new<TimeMarker>("TimeMarker");
      newmarker->flag = SELECT;
      newmarker->frame = marker.frame;
      STRNCPY_UTF8(newmarker->name, marker.name);
      newmarker->camera = marker.camera;

      if (marker.prop != nullptr) {
        newmarker->prop = IDP_CopyProperty(marker.prop);
      }

      /* new marker is added to the beginning of list */
      /* FIXME: bad ordering! */
      BLI_addhead(markers, newmarker);
    }
  }
}

static wmOperatorStatus ed_marker_duplicate_exec(bContext *C, wmOperator *op)
{
  ed_marker_duplicate_apply(C);
  ed_marker_move_exec(C, op); /* Assumes frame delta set. */

  return OPERATOR_FINISHED;
}

static wmOperatorStatus ed_marker_duplicate_invoke(bContext *C,
                                                   wmOperator *op,
                                                   const wmEvent *event)
{
  ed_marker_duplicate_apply(C);
  return ed_marker_move_invoke(C, op, event);
}

static void MARKER_OT_duplicate(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Duplicate Time Marker";
  ot->description = "Duplicate selected time marker(s)";
  ot->idname = "MARKER_OT_duplicate";

  /* API callbacks. */
  ot->exec = ed_marker_duplicate_exec;
  ot->invoke = ed_marker_duplicate_invoke;
  ot->modal = ed_marker_move_modal;
  ot->poll = ed_markers_poll_selected_no_locked_markers;
  ot->cancel = ed_marker_move_cancel;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* rna storage */
  rna::StructBuilder srna = ot->srna;
  srna.add_int("frames").label("Frames").range(INT_MIN, INT_MAX);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Pick Select Markers
 *
 * Select/de-select time-marker at the current frame.
 * \{ */

static void select_marker_camera_switch(
    bContext *C, bool camera, bool extend, ListBaseT<TimeMarker> *markers, int cfra)
{
  using namespace blender::ed;
  if (camera && CTX_data_mode_enum(C) == CTX_MODE_OBJECT) {
    const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
    const Main *bmain = CTX_data_main(C);
    Scene *scene = is_sequencer ? CTX_data_sequencer_scene(C) : CTX_data_scene(C);

    ViewLayer *view_layer = CTX_data_view_layer(C);
    Base *base;
    int sel = 0;

    if (!extend) {
      BKE_view_layer_base_deselect_all(*bmain, scene, view_layer);
    }

    for (TimeMarker &marker : *markers) {
      if (marker.frame == cfra && marker.camera) {
        sel = (marker.flag & SELECT);
        break;
      }
    }

    BKE_view_layer_synced_ensure(*bmain, scene, view_layer);

    for (TimeMarker &marker : *markers) {
      if (marker.camera) {
        if (marker.frame == cfra) {
          base = BKE_view_layer_base_find(view_layer, marker.camera);
          if (base) {
            object::base_select(base, object::eObjectSelect_Mode(sel));
            if (!extend) {
              object::base_activate(C, base);
            }
          }
        }
      }
    }

    DEG_id_tag_update(&scene->id, ID_RECALC_SELECT);
    WM_event_add_notifier(C, NC_SCENE | ND_OB_SELECT, scene);
  }
}

static wmOperatorStatus ed_marker_select(bContext *C,
                                         const int mval[2],
                                         bool extend,
                                         bool deselect_all,
                                         bool camera,
                                         bool wait_to_deselect_others)
{
  /* NOTE: keep this functionality in sync with #ACTION_OT_clickselect.
   * The logic here closely matches its internals.
   * From a user perspective the functions should also behave in much the same way.
   * The main difference with marker selection is support for selecting the camera.
   *
   * The variables (`sel_op` & `deselect_all`) have been included so marker
   * selection can use identical checks to dope-sheet selection. */

  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);

  const View2D *v2d = ui::view2d_fromcontext(C);
  wmOperatorStatus ret_val = OPERATOR_FINISHED;
  TimeMarker *nearest_marker = region_position_is_over_marker(v2d, markers, mval[0]);
  const float frame_at_mouse_position = ui::view2d_region_to_view_x(v2d, mval[0]);
  const int cfra = ED_markers_find_nearest_marker_time(markers, frame_at_mouse_position);
  const bool found = (nearest_marker != nullptr);
  const bool is_selected = (nearest_marker && nearest_marker->flag & SELECT);

  eSelectOp sel_op = (extend) ? (is_selected ? SEL_OP_SUB : SEL_OP_ADD) : SEL_OP_SET;

  if ((sel_op == SEL_OP_SET && found) || (!found && deselect_all)) {
    sel_op = SEL_OP_ADD;

    /* Rather than deselecting others, users may want to drag to box-select (drag from empty space)
     * or tweak-translate an already selected item. If these cases may apply, delay deselection. */
    if (wait_to_deselect_others && (!found || is_selected)) {
      ret_val = OPERATOR_RUNNING_MODAL;
    }
    else {
      ED_markers_select_all(markers, SEL_DESELECT);
    }
  }

  if (found) {
    TimeMarker *marker, *marker_cycle_selected = nullptr;
    TimeMarker *marker_found = nullptr;

    /* Support for selection cycling. */
    for (TimeMarker &marker : *markers) {
      if (marker.frame == cfra) {
        if (marker.flag & SELECT) {
          marker_cycle_selected = static_cast<TimeMarker *>(marker.next ? marker.next :
                                                                          markers->first());
          break;
        }
      }
    }

    /* If extend is not set, then deselect markers. */
    LISTBASE_CIRCULAR_FORWARD_BEGIN (TimeMarker *, markers, marker, marker_cycle_selected) {
      /* This way a not-extend select will always give 1 selected marker. */
      if (marker->frame == cfra) {
        marker_found = marker;
        break;
      }
    }
    LISTBASE_CIRCULAR_FORWARD_END(TimeMarker *, markers, marker, marker_cycle_selected);

    if (marker_found) {
      if (sel_op == SEL_OP_SUB) {
        marker_found->flag &= ~SELECT;
      }
      else {
        marker_found->flag |= SELECT;
      }
    }
  }
  /* If extend is set (by holding Shift), then add the camera to the selection too. */
  if (found && camera) {
    select_marker_camera_switch(C, true, extend, markers, nearest_marker->frame);
  }

  WM_event_add_notifier(C, NC_SCENE | ND_MARKERS, nullptr);
  WM_event_add_notifier(C, NC_ANIMATION | ND_MARKERS, nullptr);

  /* Allowing tweaks, but needs OPERATOR_FINISHED, otherwise renaming fails, see #25987. */
  return ret_val;
}

static wmOperatorStatus ed_marker_select_exec(bContext *C, wmOperator *op)
{
  const bool extend = RNA_boolean_get(op->ptr, "extend");
  const bool wait_to_deselect_others = RNA_boolean_get(op->ptr, "wait_to_deselect_others");

  int mval[2];
  mval[0] = RNA_int_get(op->ptr, "mouse_x");
  mval[1] = RNA_int_get(op->ptr, "mouse_y");
  const View2D *v2d = ui::view2d_fromcontext(C);

  const float marker_frame = ui::view2d_region_to_view_x(v2d, mval[0]);
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  const TimeMarker *marker = ED_markers_find_nearest_marker(markers, marker_frame);
  const bool is_over_marker = region_position_is_over_marker(v2d, markers, mval[0]);

  const bool camera = RNA_boolean_get(op->ptr, "camera");

  if (camera && marker && marker->camera && CTX_data_mode_enum(C) != CTX_MODE_OBJECT) {
    /* Supporting mode switching from this operator doesn't seem so useful.
     * So only select the camera in object-mode. */
    BKE_report(op->reports,
               RPT_WARNING,
               "Automatic selection of the camera bound to this marker is only supported in "
               "object mode");
  }

  if (camera && !is_over_marker) {
    /* Activating a camera can only work if the marker is clicked. Exit early if not on a marker to
     * let the MARKER_OT_select_leftright operator work. */
    return OPERATOR_PASS_THROUGH;
  }

  const bool deselect_all = true;
  const wmOperatorStatus result = ed_marker_select(
      C, mval, extend, deselect_all, camera, wait_to_deselect_others);

  return result | OPERATOR_PASS_THROUGH;
}

static void MARKER_OT_select(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Select Time Marker";
  ot->description = "Select time marker(s)";
  ot->idname = "MARKER_OT_select";

  /* API callbacks. */
  ot->poll = ed_markers_poll_markers_exist_visible;
  ot->exec = ed_marker_select_exec;
  ot->invoke = WM_generic_select_invoke;
  ot->modal = WM_generic_select_modal;

  /* flags */
  ot->flag = OPTYPE_UNDO;

  WM_operator_properties_generic_select(ot);
  rna::StructBuilder srna = ot->srna;
  srna.add_bool("extend").label("Extend").description("Extend the selection").skip_save();
  srna.add_bool("camera").label("Camera").description("Select the camera").skip_save();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Box Select Markers
 * \{ */

/* operator state vars used: (added by default WM callbacks)
 * xmin, ymin
 * xmax, ymax
 *
 * customdata: the wmGesture pointer, with sub-window.
 *
 * callbacks:
 *
 *  exec()  has to be filled in by user
 *
 *  invoke() default WM function
 *          adds modal handler
 *
 *  modal() default WM function
 *          accept modal events while doing it, calls exec(), handles ESC and border drawing
 *
 *  poll()  has to be filled in by user for context
 */

static wmOperatorStatus ed_marker_box_select_invoke(bContext *C,
                                                    wmOperator *op,
                                                    const wmEvent *event)
{
  ARegion *region = CTX_wm_region(C);
  View2D *v2d = &region->v2d;

  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  bool over_marker = region_position_is_over_marker(
                         v2d, markers, event->xy[0] - region->winrct.xmin) != nullptr;

  bool tweak = RNA_boolean_get(op->ptr, "tweak");
  if (tweak && over_marker) {
    return OPERATOR_CANCELLED | OPERATOR_PASS_THROUGH;
  }

  return WM_gesture_box_invoke(C, op, event);
}

static wmOperatorStatus ed_marker_box_select_exec(bContext *C, wmOperator *op)
{
  View2D *v2d = ui::view2d_fromcontext(C);
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  rctf rect;

  WM_operator_properties_border_to_rctf(op, &rect);
  ui::view2d_region_to_view_rctf(v2d, &rect, &rect);

  if (markers == nullptr) {
    return OPERATOR_CANCELLED;
  }

  const eSelectOp sel_op = RNA_enum_get<eSelectOp>(op->ptr, "mode");
  const bool select = (sel_op != SEL_OP_SUB);
  if (SEL_OP_USE_PRE_DESELECT(sel_op)) {
    ED_markers_select_all(markers, SEL_DESELECT);
  }

  for (TimeMarker &marker : *markers) {
    if (BLI_rctf_isect_x(&rect, marker.frame)) {
      SET_FLAG_FROM_TEST(marker.flag, select, SELECT);
    }
  }

  WM_event_add_notifier(C, NC_SCENE | ND_MARKERS, nullptr);
  WM_event_add_notifier(C, NC_ANIMATION | ND_MARKERS, nullptr);

  return OPERATOR_FINISHED;
}

static void MARKER_OT_select_box(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Marker Box Select";
  ot->description = "Select all time markers using box selection";
  ot->idname = "MARKER_OT_select_box";

  /* API callbacks. */
  ot->exec = ed_marker_box_select_exec;
  ot->invoke = ed_marker_box_select_invoke;
  ot->modal = WM_gesture_box_modal;
  ot->cancel = WM_gesture_box_cancel;

  ot->poll = ed_markers_poll_markers_exist;

  /* flags */
  ot->flag = OPTYPE_UNDO;

  /* properties */
  WM_operator_properties_gesture_box(ot);
  WM_operator_properties_select_operation_simple(ot);

  rna::StructBuilder srna = ot->srna;
  srna.add_bool("tweak")
      .label("Tweak")
      .description("Operator has been activated using a click-drag event")
      .skip_save();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name (de)select all
 * \{ */

static wmOperatorStatus ed_marker_select_all_exec(bContext *C, wmOperator *op)
{
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  if (markers == nullptr) {
    return OPERATOR_CANCELLED;
  }

  int action = RNA_enum_get(op->ptr, "action");
  ED_markers_select_all(markers, action);

  WM_event_add_notifier(C, NC_SCENE | ND_MARKERS, nullptr);
  WM_event_add_notifier(C, NC_ANIMATION | ND_MARKERS, nullptr);

  return OPERATOR_FINISHED;
}

static void MARKER_OT_select_all(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "(De)select all Markers";
  ot->description = "Change selection of all time markers";
  ot->idname = "MARKER_OT_select_all";

  /* API callbacks. */
  ot->exec = ed_marker_select_all_exec;
  ot->poll = ed_markers_poll_markers_exist;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* rna */
  WM_operator_properties_select_all(ot);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Select Left/Right of Frame
 * \{ */

enum eMarkers_LeftRightSelect_Mode {
  MARKERS_LRSEL_LEFT = 0,
  MARKERS_LRSEL_RIGHT,
  MARKERS_LRSEL_CLICK_SIDE,
};

static const EnumPropertyItem prop_markers_select_leftright_modes[] = {
    {MARKERS_LRSEL_LEFT, "LEFT", 0, "Before Current Frame", ""},
    {MARKERS_LRSEL_RIGHT, "RIGHT", 0, "After Current Frame", ""},
    {MARKERS_LRSEL_CLICK_SIDE, "CLICK_SIDE", 0, "Mouse Click Side", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static wmOperatorStatus ed_marker_select_leftright_exec(bContext *C, wmOperator *op)
{
  const eMarkers_LeftRightSelect_Mode mode = RNA_enum_get<eMarkers_LeftRightSelect_Mode>(op->ptr,
                                                                                         "mode");
  const bool extend = RNA_boolean_get(op->ptr, "extend");
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  Scene *scene = is_sequencer ? CTX_data_sequencer_scene(C) : CTX_data_scene(C);

  if (!markers || !scene) {
    return OPERATOR_CANCELLED;
  }

  if (!extend) {
    ED_markers_select_all(markers, SEL_DESELECT);
  }

  const float cfra = BKE_scene_frame_get(scene);
  for (TimeMarker &marker : *markers) {
    if ((mode == MARKERS_LRSEL_LEFT && marker.frame <= cfra) ||
        (mode == MARKERS_LRSEL_RIGHT && marker.frame >= cfra))
    {
      marker.flag |= SELECT;
    }
  }

  if (is_sequencer) {
    WM_event_add_notifier(C, NC_ANIMATION | ND_MARKERS, nullptr);
    WM_event_add_notifier(C, NC_SCENE | ND_MARKERS, nullptr);
  }
  else {
    WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_SELECTED, nullptr);
  }

  return OPERATOR_FINISHED;
}

static wmOperatorStatus ed_marker_select_leftright_invoke(bContext *C,
                                                          wmOperator *op,
                                                          const wmEvent *event)
{
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  Scene *scene = is_sequencer ? CTX_data_sequencer_scene(C) : CTX_data_scene(C);
  const View2D *v2d = ui::view2d_fromcontext(C);

  if (!markers || !v2d || !scene) {
    return OPERATOR_PASS_THROUGH;
  }

  /* Check if the user clicked on a marker or empty space. */
  if (region_position_is_over_marker(v2d, markers, event->mval[0])) {
    /* User clicked a marker so let 'select_marker_camera_switch' take care of it. */
    return OPERATOR_PASS_THROUGH;
  }

  eMarkers_LeftRightSelect_Mode mode = RNA_enum_get<eMarkers_LeftRightSelect_Mode>(op->ptr,
                                                                                   "mode");

  if (mode == MARKERS_LRSEL_CLICK_SIDE) {
    const float mouse_frame = ui::view2d_region_to_view_x(v2d, event->mval[0]);
    const float scene_frame = BKE_scene_frame_get(scene);
    mode = mouse_frame < scene_frame ? MARKERS_LRSEL_LEFT : MARKERS_LRSEL_RIGHT;
  }
  RNA_enum_set(op->ptr, "mode", mode);

  return ed_marker_select_leftright_exec(C, op);
}

static void MARKER_OT_select_leftright(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Select Markers Before/After Current Frame";
  ot->description = "Select markers on and left/right of the current frame";
  ot->idname = "MARKER_OT_select_leftright";

  /* API callbacks. */
  ot->invoke = ed_marker_select_leftright_invoke;
  ot->exec = ed_marker_select_leftright_exec;
  ot->poll = ed_markers_poll_markers_exist;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* rna storage */
  rna::StructBuilder srna = ot->srna;
  srna.add_enum("mode")
      .label("Mode")
      .items(prop_markers_select_leftright_modes)
      .default_value(MARKERS_LRSEL_LEFT);
  srna.add_bool("extend").label("Extend Select");
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Remove Marker
 *
 * Remove selected time-markers.
 * \{ */

static wmOperatorStatus ed_marker_delete_exec(bContext *C, wmOperator * /*op*/)

{
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  Scene *scene = is_sequencer ? CTX_data_sequencer_scene(C) : CTX_data_scene(C);
  TimeMarker *marker, *nmarker;
  bool changed = false;
  bool camera_marker_deleted = false;

  if (markers == nullptr) {
    return OPERATOR_CANCELLED;
  }

  for (marker = markers->first(); marker; marker = nmarker) {
    nmarker = marker->next;
    if (marker->flag & SELECT) {
      camera_marker_deleted |= marker->camera != nullptr;
      if (marker->prop != nullptr) {
        IDP_FreeProperty(marker->prop);
      }
      BLI_freelinkN(markers, marker);
      changed = true;
    }
  }

  if (changed) {
    if (camera_marker_deleted) {
      DEG_id_tag_update(&scene->id, ID_RECALC_AUDIO_LISTENER);
    }
    WM_event_add_notifier(C, NC_SCENE | ND_MARKERS, nullptr);
    WM_event_add_notifier(C, NC_ANIMATION | ND_MARKERS, nullptr);
  }

  return OPERATOR_FINISHED;
}

static wmOperatorStatus ed_marker_delete_invoke(bContext *C,
                                                wmOperator *op,
                                                const wmEvent * /*event*/)
{
  if (RNA_boolean_get(op->ptr, "confirm")) {
    return WM_operator_confirm_ex(C,
                                  op,
                                  IFACE_("Delete selected markers?"),
                                  nullptr,
                                  IFACE_("Delete"),
                                  ui::AlertIcon::None,
                                  false);
  }
  return ed_marker_delete_exec(C, op);
}

static void MARKER_OT_delete(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Delete Markers";
  ot->description = "Delete selected time marker(s)";
  ot->idname = "MARKER_OT_delete";

  /* API callbacks. */
  ot->invoke = ed_marker_delete_invoke;
  ot->exec = ed_marker_delete_exec;
  ot->poll = ed_markers_poll_selected_no_locked_markers;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
  WM_operator_properties_confirm_or_exec(ot);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Rename Marker
 *
 * Rename first selected time-marker.
 * \{ */

static wmOperatorStatus ed_marker_rename_exec(bContext *C, wmOperator *op)
{
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  TimeMarker *marker = ED_markers_get_first_selected(markers);

  if (marker) {
    RNA_string_get(op->ptr, "name", marker->name);

    WM_event_add_notifier(C, NC_SCENE | ND_MARKERS, nullptr);
    WM_event_add_notifier(C, NC_ANIMATION | ND_MARKERS, nullptr);

    return OPERATOR_FINISHED;
  }

  return OPERATOR_CANCELLED;
}

static wmOperatorStatus ed_marker_rename_invoke(bContext *C, wmOperator *op, const wmEvent *event)
{
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  /* must initialize the marker name first if there is a marker selected */
  TimeMarker *marker = ED_markers_get_first_selected(markers);
  if (marker) {
    RNA_string_set(op->ptr, "name", marker->name);
  }

  return WM_operator_props_popup_confirm_ex(
      C, op, event, IFACE_("Rename Selected Time Marker"), IFACE_("Rename"));
}

static void MARKER_OT_rename(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Rename Marker";
  ot->description = "Rename first selected time marker";
  ot->idname = "MARKER_OT_rename";

  /* API callbacks. */
  ot->invoke = ed_marker_rename_invoke;
  ot->exec = ed_marker_rename_exec;
  ot->poll = ed_markers_poll_selected_no_locked_markers;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* properties */
  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_string("name")
                 .label("Name")
                 .description("New name for marker")
                 .maxlength(sizeof(TimeMarker::name))
                 .default_value("RenamedMarker");
#if 0
  rna::StructBuilder(ot->srna)
      .add_bool("ensure_unique")
      .label("Ensure Unique")
      .description("Ensure that new name is unique within collection of markers");
#endif
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Make Links to Scene
 * \{ */

static wmOperatorStatus ed_marker_make_links_scene_exec(bContext *C, wmOperator *op)
{
  Main *bmain = CTX_data_main(C);
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  Scene *scene_to = static_cast<Scene *>(
      BLI_findlink(&bmain->scenes, RNA_enum_get(op->ptr, "scene")));
  TimeMarker *marker_new;

  if (scene_to == nullptr) {
    BKE_report(op->reports, RPT_ERROR, "Scene not found");
    return OPERATOR_CANCELLED;
  }

  if (scene_to == CTX_data_scene(C)) {
    BKE_report(op->reports, RPT_ERROR, "Cannot re-link markers into the same scene");
    return OPERATOR_CANCELLED;
  }

  if (scene_to->toolsettings->lock_markers) {
    BKE_report(op->reports, RPT_ERROR, "Target scene has locked markers");
    return OPERATOR_CANCELLED;
  }

  /* copy markers */
  for (TimeMarker &marker : *markers) {
    if (marker.flag & SELECT) {
      marker_new = BKE_copy_time_marker(marker, 0);
      BLI_addtail(&scene_to->markers, marker_new);
    }
  }

  return OPERATOR_FINISHED;
}

static void MARKER_OT_make_links_scene(wmOperatorType *ot)
{
  PropertyRNA *prop;

  /* identifiers */
  ot->name = "Copy Markers to Scene";
  ot->description = "Copy selected markers to another scene";
  ot->idname = "MARKER_OT_make_links_scene";

  /* API callbacks. */
  ot->exec = ed_marker_make_links_scene_exec;
  ot->invoke = WM_menu_invoke;
  ot->poll = ed_markers_poll_selected_markers;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* properties */
  rna::StructBuilder srna = ot->srna;
  prop = srna.add_enum("scene")
             .label("Scene")
             .items(rna_enum_dummy_NULL_items)
             .items_func(RNA_scene_itemf)
             .enum_no_translate();
  ot->prop = prop;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Camera Bind Marker
 * \{ */

static wmOperatorStatus ed_marker_camera_bind_exec(bContext *C, wmOperator *op)
{
  bScreen *screen = CTX_wm_screen(C);
  Scene *scene = bke::scene_or_sequencer_scene_from_context(*C);
  if (!scene) {
    return OPERATOR_CANCELLED;
  }
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  ListBaseT<TimeMarker> *markers = is_sequencer ? ED_sequencer_context_get_markers(C) :
                                                  ED_context_get_markers(C);
  Object *ob = CTX_data_active_object(C);
  TimeMarker *marker;

  /* Don't do anything if we don't have a camera selected */
  if (ob == nullptr) {
    BKE_report(op->reports, RPT_ERROR, "Select a camera to bind to a marker on this frame");
    return OPERATOR_CANCELLED;
  }

  /* add new marker, unless we already have one on this frame, in which case, replace it */
  if (markers == nullptr) {
    return OPERATOR_CANCELLED;
  }

  marker = ED_markers_find_nearest_marker(markers, scene->r.cfra);
  if ((marker == nullptr) || (marker->frame != scene->r.cfra)) {
    /* Deselect other markers, so that the user can move the camera marker more easily. */
    ED_markers_select_all(markers, SEL_DESELECT);

    marker = MEM_new<TimeMarker>("Camera TimeMarker");
    /* This marker's name is only displayed in the viewport statistics, animation editors use the
     * camera's name when bound to a marker. */
    SNPRINTF_UTF8(marker->name, "F_%02d", scene->r.cfra);
    marker->flag = SELECT;
    marker->frame = scene->r.cfra;
    BLI_addtail(markers, marker);
  }

  /* bind to the nominated camera (as set in operator props) */
  marker->camera = ob;

  /* camera may have changes */
  BKE_scene_camera_switch_update(scene);
  BKE_screen_view3d_scene_sync(screen, scene);
  DEG_relations_tag_update(CTX_data_main(C));
  /* Need to sync to all windows so cameras are updated in viewports there. */
  wmWindowManager *wm = CTX_wm_manager(C);
  WM_windows_scene_data_sync(&wm->windows, scene);

  WM_event_add_notifier(C, NC_SCENE | ND_MARKERS, nullptr);
  WM_event_add_notifier(C, NC_ANIMATION | ND_MARKERS, nullptr);
  WM_event_add_notifier(C, NC_SCENE | NA_EDITED, scene); /* so we get view3d redraws */

  return OPERATOR_FINISHED;
}

static void MARKER_OT_camera_bind(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Bind Camera to Markers";
  ot->description = "Bind the selected camera to a marker on the current frame";
  ot->idname = "MARKER_OT_camera_bind";

  /* API callbacks. */
  ot->exec = ed_marker_camera_bind_exec;
  ot->poll = ed_markers_poll_no_locked_markers;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Registration
 * \{ */

void ED_operatortypes_marker()
{
  WM_operatortype_append(MARKER_OT_add);
  WM_operatortype_append(MARKER_OT_move);
  WM_operatortype_append(MARKER_OT_duplicate);
  WM_operatortype_append(MARKER_OT_select);
  WM_operatortype_append(MARKER_OT_select_box);
  WM_operatortype_append(MARKER_OT_select_all);
  WM_operatortype_append(MARKER_OT_select_leftright);
  WM_operatortype_append(MARKER_OT_delete);
  WM_operatortype_append(MARKER_OT_rename);
  WM_operatortype_append(MARKER_OT_make_links_scene);
  WM_operatortype_append(MARKER_OT_camera_bind);
}

void ED_keymap_marker(wmKeyConfig *keyconf)
{
  WM_keymap_ensure(keyconf, "Markers", SPACE_EMPTY, RGN_TYPE_WINDOW);
}

/** \} */

}  // namespace blender
