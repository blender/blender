/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup spseq
 */

#include <cmath>
#include <fmt/format.h>

#include "BLI_listbase.hh"
#include "BLI_math_color_c.hh"
#include "BLI_math_vector_c.hh"
#include "BLI_path_utils.hh"
#include "BLI_string_utf8.hh"
#include "BLI_string_utils.hh"
#include "BLI_task.hh"
#include "BLI_threads.hh"
#include "BLI_utildefines.hh"

#include "DNA_scene_types.h"
#include "DNA_screen_types.h"
#include "DNA_sequence_types.h"
#include "DNA_sound_types.h"
#include "DNA_space_types.h"
#include "DNA_userdef_types.h"
#include "DNA_workspace_types.h"

#include "BKE_context.hh"
#include "BKE_fcurve.hh"
#include "BKE_global.hh"
#include "BKE_layer.hh"
#include "BKE_main.hh"
#include "BKE_screen.hh"
#include "BKE_sound.hh"

#include "ED_anim_api.hh"
#include "ED_gizmo_utils.hh"
#include "ED_markers.hh"
#include "ED_mask.hh"
#include "ED_sequencer.hh"
#include "ED_space_api.hh"
#include "ED_time_scrub_ui.hh"

#include "GPU_immediate.hh"
#include "GPU_matrix.hh"
#include "GPU_state.hh"

#include "PRF_profile.hh"

#include "RNA_prototypes.hh"

#include "SEQ_channels.hh"
#include "SEQ_connect.hh"
#include "SEQ_edit.hh"
#include "SEQ_effects.hh"
#include "SEQ_iterator.hh"
#include "SEQ_prefetch.hh"
#include "SEQ_relations.hh"
#include "SEQ_render.hh"
#include "SEQ_retiming.hh"
#include "SEQ_select.hh"
#include "SEQ_sequencer.hh"
#include "SEQ_thumbnail_cache.hh"
#include "SEQ_time.hh"
#include "SEQ_transform.hh"
#include "SEQ_utils.hh"

#include "UI_interface_c.hh"
#include "UI_interface_icons.hh"
#include "UI_resources.hh"
#include "UI_view2d.hh"

#include "WM_api.hh"
#include "WM_toolsystem.hh"
#include "WM_types.hh"

#include "BLF_api.hh"

#include "sequencer_intern.hh"
#include "sequencer_quads_batch.hh"
#include "sequencer_strips_batch.hh"

namespace blender::ed::vse {

constexpr int MUTE_ALPHA = 120;

constexpr float ICON_SIZE = 12.0f;
constexpr float ICON_SIZE_THUMBNAIL = 20.0f;

Vector<Strip *> sequencer_visible_strips_get(const bContext *C)
{
  return sequencer_visible_strips_get(CTX_data_sequencer_scene(C), ui::view2d_fromcontext(C));
}

Vector<Strip *> sequencer_visible_strips_get(const Scene *scene, const View2D *v2d)
{
  const Editing *ed = seq::editing_get(scene);
  Vector<Strip *> strips;

  for (Strip &strip : *ed->current_strips()) {
    if (min_ii(strip.left_handle(), strip.content_start()) > v2d->cur.xmax) {
      continue;
    }
    if (max_ii(strip.right_handle(scene), strip.content_end(scene)) < v2d->cur.xmin) {
      continue;
    }
    if (strip.channel + 1.0f < v2d->cur.ymin) {
      continue;
    }
    if (strip.channel > v2d->cur.ymax) {
      continue;
    }
    strips.append(&strip);
  }
  return strips;
}

static TimelineDrawContext timeline_draw_context_get(const bContext *C, SeqQuadsBatch *quads_batch)
{
  TimelineDrawContext ctx;

  ctx.C = C;
  ctx.region = CTX_wm_region(C);
  ctx.scene = CTX_data_sequencer_scene(C);
  ctx.sseq = CTX_wm_space_seq(C);
  ctx.v2d = ui::view2d_fromcontext(C);

  ctx.ed = ctx.scene ? seq::editing_get(ctx.scene) : nullptr;
  ctx.channels = ctx.ed ? seq::channels_displayed_get(ctx.ed) : nullptr;

  ctx.viewport = WM_draw_region_get_viewport(ctx.region);
  ctx.framebuffer_overlay = GPU_viewport_framebuffer_overlay_get(ctx.viewport);

  ctx.pixelx = ui::view2d_pixel_size_get_x(ctx.v2d);
  ctx.pixely = ui::view2d_pixel_size_get_y(ctx.v2d);

  ctx.retiming_selection = seq::retiming_selection_get(ctx.ed);

  ctx.quads = quads_batch;

  return ctx;
}

static bool seq_draw_waveforms_poll(const SpaceSeq *sseq, const Strip *strip)
{
  const bool strip_is_valid = strip->type == STRIP_TYPE_SOUND && strip->sound != nullptr;
  const bool overlays_enabled = (sseq->flag & SEQ_SHOW_OVERLAY) != 0;
  const bool overlay_option = ((sseq->timeline_overlay.flag & SEQ_TIMELINE_ALL_WAVEFORMS) != 0 ||
                               (strip->flag & SEQ_AUDIO_DRAW_WAVEFORM));

  if ((sseq->timeline_overlay.flag & SEQ_TIMELINE_NO_WAVEFORMS) != 0) {
    return false;
  }

  if (strip_is_valid && overlays_enabled && overlay_option) {
    return true;
  }

  return false;
}

static bool strip_hides_text_overlay_first(const TimelineDrawContext &ctx,
                                           const StripDrawContext &strip_ctx)
{
  return seq_draw_waveforms_poll(ctx.sseq, strip_ctx.strip) ||
         ELEM(strip_ctx.strip->type, STRIP_TYPE_COLOR, STRIP_TYPE_TEXT);
}

static void strip_draw_context_set_text_overlay_visibility(const TimelineDrawContext &ctx,
                                                           StripDrawContext &strip_ctx)
{
  float threshold = 8 * UI_SCALE_FAC;
  if (strip_hides_text_overlay_first(ctx, strip_ctx)) {
    threshold = 20 * UI_SCALE_FAC;
  }

  const bool overlays_enabled = (ctx.sseq->timeline_overlay.flag &
                                 (SEQ_TIMELINE_SHOW_STRIP_NAME | SEQ_TIMELINE_SHOW_STRIP_SOURCE |
                                  SEQ_TIMELINE_SHOW_STRIP_DURATION)) != 0;

  strip_ctx.can_draw_text_overlay = (strip_ctx.top - strip_ctx.bottom) / ctx.pixely >= threshold;
  strip_ctx.can_draw_text_overlay &= overlays_enabled;
}

static void strip_draw_context_set_strip_content_visibility(const TimelineDrawContext &ctx,
                                                            StripDrawContext &strip_ctx)
{
  float threshold = 20 * UI_SCALE_FAC;
  if (strip_hides_text_overlay_first(ctx, strip_ctx)) {
    threshold = 8 * UI_SCALE_FAC;
  }

  strip_ctx.can_draw_strip_content = ((strip_ctx.top - strip_ctx.bottom) / ctx.pixely) > threshold;
}

bool strip_is_too_small_for_retiming(const Scene *scene, const View2D *v2d, const Strip *strip)
{
  float2 threshold{15 * UI_SCALE_FAC, 25 * UI_SCALE_FAC};
  const float height = (STRIP_OFSTOP - STRIP_OFSBOTTOM) / ui::view2d_pixel_size_get_y(v2d);
  const float length = (strip->right_handle(scene) - strip->left_handle()) /
                       ui::view2d_pixel_size_get_x(v2d);
  return height < threshold.y || length < threshold.x;
}

static void strip_draw_context_set_retiming_overlay_visibility(const TimelineDrawContext &ctx,
                                                               StripDrawContext &strip_ctx)
{
  strip_ctx.can_draw_retiming_overlay = !strip_is_too_small_for_retiming(
      ctx.scene, ctx.v2d, strip_ctx.strip);
  strip_ctx.can_draw_retiming_overlay &= retiming_overlay_enabled(ctx.sseq);
}

static float strip_header_size_get(const TimelineDrawContext &ctx)
{
  return min_ff(0.40f, 20 * UI_SCALE_FAC * ctx.pixely);
}

static StripDrawContext strip_draw_context_get(const TimelineDrawContext &ctx, Strip *strip)
{
  using namespace seq;
  StripDrawContext strip_ctx;
  Scene *scene = ctx.scene;

  strip_ctx.strip = strip;
  strip_ctx.bottom = strip->channel + STRIP_OFSBOTTOM;
  strip_ctx.top = strip->channel + STRIP_OFSTOP;
  strip_ctx.left_handle = strip->left_handle();
  strip_ctx.right_handle = strip->right_handle(scene);
  strip_ctx.content_start = strip->content_start();
  strip_ctx.content_end = strip->content_end(scene);

  if (strip->type == STRIP_TYPE_SOUND && strip->sound != nullptr) {
    /* Visualize sub-frame sound offsets. */
    const double sound_offset = (strip->sound->offset_time + strip->sound_offset) *
                                scene->frames_per_second();
    strip_ctx.content_start += sound_offset;
    strip_ctx.content_end += sound_offset;
  }

  /* Limit body to strip bounds. */
  strip_ctx.content_start = min_ff(strip_ctx.content_start, strip_ctx.right_handle);
  strip_ctx.content_end = max_ff(strip_ctx.content_end, strip_ctx.left_handle);

  strip_ctx.strip_length = strip_ctx.right_handle - strip_ctx.left_handle;

  strip_draw_context_set_text_overlay_visibility(ctx, strip_ctx);
  strip_draw_context_set_strip_content_visibility(ctx, strip_ctx);
  strip_draw_context_set_retiming_overlay_visibility(ctx, strip_ctx);
  strip_ctx.strip_is_too_small = (!strip_ctx.can_draw_text_overlay &&
                                  !strip_ctx.can_draw_strip_content);
  strip_ctx.is_active_strip = strip == select_active_get(scene);
  strip_ctx.is_single_image = transform_single_image_check(strip);
  strip_ctx.handle_width = strip_handle_draw_size_get(ctx.scene, strip, ctx.pixelx);
  strip_ctx.show_strip_color_tag = (ctx.sseq->timeline_overlay.flag &
                                    SEQ_TIMELINE_SHOW_STRIP_COLOR_TAG);

  /* Determine if strip (or contents of meta strip) has missing data/media. */
  strip_ctx.missing_data_block = !strip_has_valid_data(strip);
  strip_ctx.missing_media = media_presence_is_missing(scene, strip);
  strip_ctx.is_connected = is_strip_connected(strip);
  strip_ctx.has_retiming = retiming_has_keys(strip);
  if (strip->type == STRIP_TYPE_META) {
    const ListBaseT<Strip> *seqbase = &strip->seqbase;
    for (const Strip &sub : *seqbase) {
      if (!strip_has_valid_data(&sub)) {
        strip_ctx.missing_data_block = true;
      }
      if (media_presence_is_missing(scene, &sub)) {
        strip_ctx.missing_media = true;
      }
    }
  }

  if (strip_ctx.can_draw_text_overlay) {
    strip_ctx.strip_content_top = strip_ctx.top - strip_header_size_get(ctx);
  }
  else {
    strip_ctx.strip_content_top = strip_ctx.top;
  }

  strip_ctx.is_muted = render_is_muted(ctx.channels, strip);
  strip_ctx.curve = nullptr;
  return strip_ctx;
}

static void strip_draw_context_curve_get(const TimelineDrawContext &ctx,
                                         StripDrawContext &strip_ctx)
{
  strip_ctx.curve = nullptr;
  const bool showing_curve_overlay = strip_ctx.can_draw_strip_content &&
                                     (ctx.sseq->flag & SEQ_SHOW_OVERLAY) != 0 &&
                                     (ctx.sseq->timeline_overlay.flag &
                                      SEQ_TIMELINE_SHOW_FCURVES) != 0;
  const bool showing_volume_scaled_waveform = (strip_ctx.strip->type == STRIP_TYPE_SOUND) &&
                                              !strip_ctx.strip_is_too_small &&
                                              ((ctx.sseq->timeline_overlay.flag &
                                                SEQ_TIMELINE_SHOW_FCURVES) != 0) &&
                                              seq_draw_waveforms_poll(ctx.sseq, strip_ctx.strip);
  if (showing_curve_overlay || showing_volume_scaled_waveform) {
    const char *prop_name = strip_ctx.strip->type == STRIP_TYPE_SOUND ? "volume" : "blend_alpha";
    strip_ctx.curve = id_data_find_fcurve(
        &ctx.scene->id, strip_ctx.strip, RNA_Strip, prop_name, 0, nullptr);
    if (strip_ctx.curve && BKE_fcurve_is_empty(strip_ctx.curve)) {
      strip_ctx.curve = nullptr;
    }
  }
}

static void color3ubv_from_seq(const Scene *curscene,
                               const Strip *strip,
                               const bool show_strip_color_tag,
                               const bool is_muted,
                               uchar r_col[3])
{
  if (show_strip_color_tag && uint(strip->color_tag) < STRIP_COLOR_TOT &&
      strip->color_tag != STRIP_COLOR_NONE)
  {
    const bTheme *btheme = ui::theme::theme_get();
    const ThemeStripColor *strip_color = &btheme->strip_color[strip->color_tag];
    copy_v3_v3_uchar(r_col, strip_color->color);
    return;
  }

  uchar blendcol[3];

  /* Sometimes the active theme is not the sequencer theme, e.g. when an operator invokes the file
   * browser. This makes sure we get the right color values for the theme. */
  ui::theme::bThemeState theme_state;
  ui::theme::theme_store(&theme_state);
  ui::theme::theme_set(SPACE_SEQ, RGN_TYPE_WINDOW);

  switch (strip->type) {
    case STRIP_TYPE_IMAGE:
      ui::theme::get_color_3ubv(TH_SEQ_IMAGE, r_col);
      break;

    case STRIP_TYPE_META:
      ui::theme::get_color_3ubv(TH_SEQ_META, r_col);
      break;

    case STRIP_TYPE_MOVIE:
      ui::theme::get_color_3ubv(TH_SEQ_MOVIE, r_col);
      break;

    case STRIP_TYPE_MOVIECLIP:
      ui::theme::get_color_3ubv(TH_SEQ_MOVIECLIP, r_col);
      break;

    case STRIP_TYPE_MASK:
      ui::theme::get_color_3ubv(TH_SEQ_MASK, r_col);
      break;

    case STRIP_TYPE_SCENE:
      ui::theme::get_color_3ubv(TH_SEQ_SCENE, r_col);

      if (strip->scene == curscene) {
        ui::theme::get_color_shade_3ubv(r_col, 20, r_col);
      }
      break;

    /* Transitions use input colors, fallback for when the input is a transition itself. */
    case STRIP_TYPE_CROSS:
    case STRIP_TYPE_GAMCROSS:
    case STRIP_TYPE_WIPE:
    case STRIP_TYPE_COMPOSITOR:
      ui::theme::get_color_3ubv(TH_SEQ_TRANSITION, r_col);

      /* Slightly offset hue to distinguish different transition types. */
      if (strip->type == STRIP_TYPE_GAMCROSS) {
        rgb_byte_set_hue_float_offset(r_col, 0.03);
      }
      else if (strip->type == STRIP_TYPE_WIPE) {
        rgb_byte_set_hue_float_offset(r_col, 0.06);
      }
      else if (strip->type == STRIP_TYPE_COMPOSITOR) {
        rgb_byte_set_hue_float_offset(r_col, -0.03f);
      }
      break;

    /* Effects. */
    case STRIP_TYPE_SPEED:
    case STRIP_TYPE_ADD:
    case STRIP_TYPE_SUB:
    case STRIP_TYPE_MUL:
    case STRIP_TYPE_ALPHAOVER:
    case STRIP_TYPE_ALPHAUNDER:
    case STRIP_TYPE_GLOW:
    case STRIP_TYPE_MULTICAM:
    case STRIP_TYPE_ADJUSTMENT:
    case STRIP_TYPE_GAUSSIAN_BLUR:
    case STRIP_TYPE_COLORMIX:
      ui::theme::get_color_3ubv(TH_SEQ_EFFECT, r_col);

      /* Slightly offset hue to distinguish different effects. */
      if (strip->type == STRIP_TYPE_ADD) {
        rgb_byte_set_hue_float_offset(r_col, 0.09);
      }
      else if (strip->type == STRIP_TYPE_SUB) {
        rgb_byte_set_hue_float_offset(r_col, 0.03);
      }
      else if (strip->type == STRIP_TYPE_MUL) {
        rgb_byte_set_hue_float_offset(r_col, 0.06);
      }
      else if (strip->type == STRIP_TYPE_ALPHAOVER) {
        rgb_byte_set_hue_float_offset(r_col, 0.16);
      }
      else if (strip->type == STRIP_TYPE_ALPHAUNDER) {
        rgb_byte_set_hue_float_offset(r_col, 0.19);
      }
      else if (strip->type == STRIP_TYPE_COLORMIX) {
        rgb_byte_set_hue_float_offset(r_col, 0.25);
      }
      else if (strip->type == STRIP_TYPE_GAUSSIAN_BLUR) {
        rgb_byte_set_hue_float_offset(r_col, 0.31);
      }
      else if (strip->type == STRIP_TYPE_GLOW) {
        rgb_byte_set_hue_float_offset(r_col, 0.34);
      }
      else if (strip->type == STRIP_TYPE_ADJUSTMENT) {
        rgb_byte_set_hue_float_offset(r_col, 0.89);
      }
      else if (strip->type == STRIP_TYPE_SPEED) {
        rgb_byte_set_hue_float_offset(r_col, 0.72);
      }
      else if (strip->type == STRIP_TYPE_MULTICAM) {
        rgb_byte_set_hue_float_offset(r_col, 0.85);
      }
      break;

    case STRIP_TYPE_COLOR:
      ui::theme::get_color_3ubv(TH_SEQ_COLOR, r_col);
      break;

    case STRIP_TYPE_SOUND:
      ui::theme::get_color_3ubv(TH_SEQ_AUDIO, r_col);
      blendcol[0] = blendcol[1] = blendcol[2] = 128;
      if (is_muted) {
        ui::theme::get_color_blend_shade_3ubv(r_col, blendcol, 0.5, 20, r_col);
      }
      break;

    case STRIP_TYPE_TEXT:
      ui::theme::get_color_3ubv(TH_SEQ_TEXT, r_col);
      break;

    default:
      r_col[0] = 10;
      r_col[1] = 255;
      r_col[2] = 40;
      break;
  }

  ui::theme::theme_restore(&theme_state);
}

static void waveform_job_start_if_needed(const bContext *C, const Strip *strip)
{
  if (BKE_sound_runtime_start_waveform_loading(strip->sound)) {
    sequencer_preview_add_sound(C, strip);
  }
}

static float align_frame_with_pixel(float frame_coord, float frames_per_pixel)
{
  return round_fl_to_int(frame_coord / frames_per_pixel) * frames_per_pixel;
}

static void draw_seq_waveform_overlay(const TimelineDrawContext &ctx,
                                      const StripDrawContext &strip_ctx)
{
  if (!seq_draw_waveforms_poll(ctx.sseq, strip_ctx.strip) || strip_ctx.strip_is_too_small) {
    return;
  }

  PRF_scope_with_name("SeqTimelineWaveform", ProfileCategory::Draw);

  const View2D *v2d = ctx.v2d;
  Scene *scene = ctx.scene;
  Strip *strip = strip_ctx.strip;

  const bool half_style = (ctx.sseq->timeline_overlay.flag & SEQ_TIMELINE_WAVEFORMS_HALF) != 0;

  const float frames_per_pixel = BLI_rctf_size_x(&v2d->cur) / ctx.region->winx;
  const float samples_per_frame = SOUND_WAVE_SAMPLES_PER_SECOND / scene->frames_per_second();
  const float samples_per_pixel = samples_per_frame * frames_per_pixel;
  const float bottom = strip_ctx.bottom + ctx.pixely * 2.0f;
  const float top = strip_ctx.strip_content_top;
  /* The y coordinate of signal level zero. */
  const float y_zero = half_style ? bottom : (bottom + top) / 2.0f;
  /* The y range of unit signal level. */
  const float y_scale = half_style ? top - bottom : (top - bottom) / 2.0f;

  /* Align strip start with nearest pixel to prevent waveform flickering. */
  const float strip_start_aligned = align_frame_with_pixel(
      strip_ctx.left_handle + ctx.pixelx * 3.0f, frames_per_pixel);
  /* Offset x1 and x2 values, to match view min/max, if strip is out of bounds. */
  const float draw_start_frame = max_ff(v2d->cur.xmin, strip_start_aligned);
  const float draw_end_frame = min_ff(v2d->cur.xmax, strip_ctx.right_handle - ctx.pixelx * 3.0f);
  /* Offset must be also aligned, otherwise waveform flickers when moving left handle. */
  float sample_start_frame = draw_start_frame - (strip->sound->offset_time + strip->sound_offset) *
                                                    scene->frames_per_second();

  const int pixels_to_draw = round_fl_to_int((draw_end_frame - draw_start_frame) /
                                             frames_per_pixel);

  if (pixels_to_draw < 2) {
    return; /* Not much to draw, exit before running job. */
  }

  waveform_job_start_if_needed(ctx.C, strip);

  const Vector<float> *waveform = BKE_sound_runtime_get_waveform(strip->sound);
  if (waveform == nullptr || waveform->is_empty()) {
    return; /* Waveform was not built. */
  }

  /* Draw zero line (when actual samples close to zero are drawn, they might not cover a pixel). */
  uchar color[4] = {255, 255, 255, 127};
  uchar color_clip[4] = {255, 0, 0, 127};
  uchar color_rms[4] = {255, 255, 255, 204};
  ctx.quads->add_line(draw_start_frame, y_zero, draw_end_frame, y_zero, color);

  const int waveform_sample_count = waveform->size() / 3;
  float prev_y_mid = y_zero;
  for (int i = 0; i < pixels_to_draw; i++) {
    float timeline_frame = sample_start_frame + i * frames_per_pixel;
    float frame_index = seq::give_frame_index(scene, strip, timeline_frame) + strip->anim_startofs;
    float sample = frame_index * samples_per_frame;
    int sample_index = round_fl_to_int(sample);

    if (sample_index < 0) {
      continue;
    }

    if (sample_index >= waveform_sample_count) {
      break;
    }

    float value_min = (*waveform)[sample_index * 3];
    float value_max = (*waveform)[sample_index * 3 + 1];
    float rms = (*waveform)[sample_index * 3 + 2];

    if (samples_per_pixel > 1.0f) {
      /* We need to sum up the values we skip over until the next step. */
      float next_pos = sample + samples_per_pixel;
      int end_idx = round_fl_to_int(next_pos);

      for (int j = sample_index + 1; (j < waveform_sample_count) && (j < end_idx); j++) {
        value_min = min_ff(value_min, (*waveform)[j * 3]);
        value_max = max_ff(value_max, (*waveform)[j * 3 + 1]);
        rms = max_ff(rms, (*waveform)[j * 3 + 2]);
      }
    }

    float volume = 1.0f;
    if ((ctx.sseq->timeline_overlay.flag & SEQ_TIMELINE_SHOW_FCURVES) != 0) {
      volume = strip->volume;
      if (strip_ctx.curve != nullptr) {
        float evaltime = draw_start_frame + (i * frames_per_pixel);
        volume = evaluate_fcurve(strip_ctx.curve, evaltime);
        CLAMP_MIN(volume, 0.0f);
      }
    }

    value_min *= volume;
    value_max *= volume;
    rms *= volume;

    bool is_clipping = false;
    float clamped_min = clamp_f(value_min, -1.0f, 1.0f);
    float clamped_max = clamp_f(value_max, -1.0f, 1.0f);
    if (clamped_min != value_min || clamped_max != value_max) {
      is_clipping = true;
    }
    value_min = clamped_min;
    value_max = clamped_max;

    /* We are drawing only half to the waveform, mirroring the lower part upwards.
     * If both min and max are on the same side of zero line, we want to draw a bar
     * between them. If min and max cross zero, we want to fill bar from zero to max
     * of those. */
    if (half_style) {
      bool pos_min = value_min > 0.0f;
      bool pos_max = value_max > 0.0f;
      float abs_min = std::abs(value_min);
      float abs_max = std::abs(value_max);
      if (pos_min == pos_max) {
        value_min = std::min(abs_min, abs_max);
        value_max = std::max(abs_min, abs_max);
      }
      else {
        value_min = 0;
        value_max = std::max(abs_min, abs_max);
      }
    }

    float x1 = draw_start_frame + i * frames_per_pixel;
    float x2 = draw_start_frame + (i + 1) * frames_per_pixel;
    float y_min = y_zero + value_min * y_scale;
    float y_max = y_zero + value_max * y_scale;
    float y_mid = (y_max + y_min) * 0.5f;

    /* If a bar would be below 2px, make it a line. */
    if (y_max - y_min < ctx.pixely * 2) {
      /* If previous segment was also a line of different enough
       * height, join them. */
      if (std::abs(y_mid - prev_y_mid) > ctx.pixely) {
        float x0 = draw_start_frame + (i - 1) * frames_per_pixel;
        ctx.quads->add_line(x0, prev_y_mid, x1, y_mid, is_clipping ? color_clip : color);
      }
      ctx.quads->add_line(x1, y_mid, x2, y_mid, is_clipping ? color_clip : color);
    }
    else {
      float rms_min = y_zero + max_ff(-rms, value_min) * y_scale;
      float rms_max = y_zero + min_ff(rms, value_max) * y_scale;
      /* RMS */
      ctx.quads->add_quad(x1, rms_min, x2, rms_max, is_clipping ? color_clip : color_rms);
      /* Sample */
      ctx.quads->add_quad(x1, y_min, x2, y_max, is_clipping ? color_clip : color);
    }

    prev_y_mid = y_mid;
  }
}

static void drawmeta_contents(const TimelineDrawContext &ctx,
                              const StripDrawContext &strip_ctx,
                              float corner_radius)
{
  using namespace seq;
  Strip *strip_meta = strip_ctx.strip;
  if (!strip_ctx.can_draw_strip_content || (ctx.sseq->flag & SEQ_SHOW_OVERLAY) == 0) {
    return;
  }
  if ((strip_meta->type != STRIP_TYPE_META) &&
      ((strip_meta->type != STRIP_TYPE_SCENE) || (strip_meta->flag & SEQ_SCENE_STRIPS) == 0))
  {
    return;
  }

  Scene *scene = ctx.scene;

  uchar col[4];

  int chan_min = MAX_CHANNELS;
  int chan_max = 0;
  int chan_range = 0;
  /* Some vertical margin to account for rounded corners, so that contents do
   * not draw outside them. Can be removed when meta contents are drawn with
   * full rounded corners masking shader. */
  const float bottom = strip_ctx.bottom + corner_radius * 0.8f * ctx.pixely;
  const float top = strip_ctx.strip_content_top - corner_radius * 0.8f * ctx.pixely;
  const float draw_range = top - bottom;
  if (draw_range < ctx.pixely) {
    return;
  }

  ListBaseT<SeqTimelineChannel> *meta_channels;
  int offset;

  ListBaseT<Strip> *meta_seqbase = get_seqbase_from_strip(strip_meta, &meta_channels, &offset);

  if (!meta_seqbase || meta_seqbase->is_empty()) {
    return;
  }

  if (strip_meta->type == STRIP_TYPE_SCENE) {
    offset = strip_meta->start - offset;
  }
  else {
    offset = 0;
  }

  for (Strip &strip : *meta_seqbase) {
    chan_min = min_ii(chan_min, strip.channel);
    chan_max = max_ii(chan_max, strip.channel);
  }

  chan_range = (chan_max - chan_min) + 1;
  float draw_height = draw_range / chan_range;

  col[3] = 196; /* Alpha, used for all meta children. */

  const float meta_x1 = strip_ctx.left_handle;
  const float meta_x2 = strip_ctx.right_handle;

  /* Draw only immediate children (1 level depth). */
  for (Strip &strip : *meta_seqbase) {
    float x1_chan = strip.left_handle() + offset;
    float x2_chan = strip.right_handle(scene) + offset;
    if (x1_chan <= meta_x2 && x2_chan >= meta_x1) {
      float y_chan = (strip.channel - chan_min) / float(chan_range) * draw_range;

      if (strip.type == STRIP_TYPE_COLOR) {
        SolidColorVars *colvars = static_cast<SolidColorVars *>(strip.effectdata);
        rgb_float_to_uchar(col, colvars->col);
      }
      else {
        color3ubv_from_seq(scene, &strip, strip_ctx.show_strip_color_tag, strip_ctx.is_muted, col);
      }

      if (strip_ctx.is_muted || render_is_muted(meta_channels, &strip)) {
        col[3] = 64;
      }
      else {
        col[3] = 196;
      }

      const bool missing_data = !strip_has_valid_data(&strip);
      const bool missing_media = media_presence_is_missing(scene, &strip);
      if (missing_data || missing_media) {
        col[0] = 112;
        col[1] = 0;
        col[2] = 0;
      }

      /* Clamp within parent sequence strip bounds. */
      x1_chan = max_ff(x1_chan, meta_x1);
      x2_chan = min_ff(x2_chan, meta_x2);

      float y1_chan = bottom + y_chan + (draw_height * STRIP_OFSBOTTOM);
      float y2_chan = bottom + y_chan + (draw_height * STRIP_OFSTOP);

      ctx.quads->add_quad(x1_chan, y1_chan, x2_chan, y2_chan, col);
    }
  }
}

static void draw_handle_transform_text(const TimelineDrawContext &ctx,
                                       const StripDrawContext &strip_ctx,
                                       eStripHandle handle)
{
  /* Draw numbers for start and end of the strip next to its handles. */
  if (strip_ctx.strip_is_too_small || (strip_ctx.strip->flag & SEQ_SELECT) == 0) {
    return;
  }

  if (handle_is_selected(strip_ctx.strip, handle) == 0 && (G.moving & G_TRANSFORM_SEQ) == 0) {
    return;
  }

  char numstr[64];
  const BLFStyle font_style = BLF_default_style();

  /* Calculate if strip is wide enough for showing the labels. */
  size_t numstr_len = SNPRINTF_UTF8_RLEN(
      numstr, "%d%d", int(strip_ctx.left_handle), int(strip_ctx.right_handle));
  const float tot_width = BLF_width(font_style, StringRef(numstr, numstr_len));

  if (strip_ctx.strip_length / ctx.pixelx < 20 + tot_width) {
    return;
  }

  constexpr uchar col[4] = {255, 255, 255, 255};
  const float text_margin = 1.2f * strip_ctx.handle_width;
  const float text_y = strip_ctx.bottom + 0.09f;
  float text_x = strip_ctx.left_handle;

  if (handle == STRIP_HANDLE_LEFT) {
    numstr_len = SNPRINTF_UTF8_RLEN(numstr, "%d", int(strip_ctx.left_handle));
    text_x += text_margin;
  }
  else {
    numstr_len = SNPRINTF_UTF8_RLEN(numstr, "%d", int(strip_ctx.right_handle - 1));
    text_x = strip_ctx.right_handle -
             (text_margin + ctx.pixelx * BLF_width(font_style, StringRef(numstr, numstr_len)));
  }
  ui::view2d_text_cache_add(ctx.v2d, text_x, text_y, numstr, numstr_len, col);
}

float strip_handle_draw_size_get(const Scene *scene, const Strip *strip, const float pixelx)
{
  const float handle_size = pixelx * (5.0f * U.pixelsize);

  /* Ensure that the handle is not wider than a quarter of the strip. */
  return min_ff(handle_size, (float(strip->right_handle(scene) - strip->left_handle()) / 4.0f));
}

static const char *draw_seq_text_get_name(const Strip *strip)
{
  const char *name = strip->name + 2;
  if (name[0] == '\0') {
    name = seq::strip_give_name(strip);
  }
  return name;
}

static void draw_seq_text_get_source(const Strip *strip, MutableCStr r_source)
{
  r_source[0] = '\0';

  /* Set source for the most common types. */
  switch (strip->type) {
    case STRIP_TYPE_IMAGE:
    case STRIP_TYPE_MOVIE: {
      BLI_path_join(r_source, strip->data->dirpath, strip->data->stripdata->filename);
      break;
    }
    case STRIP_TYPE_SOUND: {
      if (strip->sound != nullptr) {
        if (strip->sound->packedfile != nullptr) {
          /* The sound data has been packed, don't display the path. */
          STRNCPY_UTF8(r_source, "<Packed File>");
        }
        else {
          STRNCPY_UTF8(r_source, strip->sound->filepath);
        }
      }
      break;
    }
    case STRIP_TYPE_MULTICAM: {
      SNPRINTF_UTF8(r_source, "Channel: %d", strip->multicam_source);
      break;
    }
    case STRIP_TYPE_TEXT: {
      const TextVars *textdata = static_cast<TextVars *>(strip->effectdata);
      STRNCPY_UTF8(r_source, textdata->text_ptr);
      break;
    }
    case STRIP_TYPE_SCENE: {
      if (strip->scene != nullptr) {
        if (strip->scene_camera != nullptr) {
          SNPRINTF_UTF8(
              r_source, "%s (%s)", strip->scene->id.name + 2, strip->scene_camera->id.name + 2);
        }
        else {
          STRNCPY_UTF8(r_source, strip->scene->id.name + 2);
        }
      }
      break;
    }
    case STRIP_TYPE_MOVIECLIP: {
      if (strip->clip != nullptr) {
        STRNCPY_UTF8(r_source, strip->clip->id.name + 2);
      }
      break;
    }
    case STRIP_TYPE_MASK: {
      if (strip->mask != nullptr) {
        STRNCPY_UTF8(r_source, strip->mask->id.name + 2);
      }
      break;
    }
    default:
      break;
  }
}

static size_t draw_seq_text_get_overlay_string(const StripDrawContext &strip_ctx,
                                               const eSpaceSeq_SequencerTimelineOverlay_Flag flag,
                                               MutableCStr r_overlay_string)
{
  const Strip *strip = strip_ctx.strip;

  const char *text_sep = " | ";
  const char *text_array[7];
  int i = 0;

  if (flag & SEQ_TIMELINE_SHOW_STRIP_NAME) {
    text_array[i++] = draw_seq_text_get_name(strip);
  }

  char source[FILE_MAX];
  if (flag & SEQ_TIMELINE_SHOW_STRIP_SOURCE) {
    draw_seq_text_get_source(strip, source);
    if (source[0] != '\0') {
      if (i != 0) {
        text_array[i++] = text_sep;
      }
      text_array[i++] = source;
    }

    if (strip->type == STRIP_TYPE_SCENE && strip->scene != nullptr &&
        (strip->flag & SEQ_SCENE_STRIPS) == 0)
    {
      BLI_assert(strip->scene_view_layer_name != nullptr);
      const ViewLayer *view_layer = BKE_view_layer_find(strip->scene,
                                                        strip->scene_view_layer_name);
      if (view_layer == nullptr) {
        view_layer = BKE_view_layer_default_render(strip->scene);
      }
      if (i != 0) {
        text_array[i++] = text_sep;
      }
      text_array[i++] = view_layer->name;
    }
  }

  char strip_duration_text[16];
  if (flag & SEQ_TIMELINE_SHOW_STRIP_DURATION) {
    SNPRINTF_UTF8(strip_duration_text, "%d", int(strip_ctx.strip_length));
    if (i != 0) {
      text_array[i++] = text_sep;
    }
    text_array[i++] = strip_duration_text;
  }

  BLI_assert(i <= ARRAY_SIZE(text_array));

  return BLI_string_join_array(r_overlay_string, text_array, i);
}

static void get_strip_text_color(const StripDrawContext &strip_ctx, uchar r_col[4])
{
  const Strip *strip = strip_ctx.strip;
  const bool active_or_selected = (strip->flag & SEQ_SELECT) || strip_ctx.is_active_strip;

  /* Text: white when selected/active, black otherwise. */
  r_col[0] = r_col[1] = r_col[2] = r_col[3] = 255;

  /* If not active or selected, draw text black. */
  if (!active_or_selected) {
    r_col[0] = r_col[1] = r_col[2] = 0;

    /* On missing media/data-block strips: a blend between alert and text color. */
    if (strip_ctx.missing_data_block || strip_ctx.missing_media) {
      uchar col_alert[4];
      ui::theme::get_color_4ubv(TH_REDALERT, col_alert);
      ui::theme::get_color_blend_3ubv(TH_REDALERT, TH_TEXT_HI, col_alert[3] / 255.0f, r_col);
    }

    /* On muted strips: gray color, reduce opacity. */
    if (strip_ctx.is_muted) {
      r_col[0] = r_col[1] = r_col[2] = 192;
      r_col[3] *= 0.66f;
    }
  }
}

static int get_icon_id_from_strip_type(const Strip *strip)
{
  switch (strip->type) {
    case STRIP_TYPE_SCENE:
      return ICON_SCENE_DATA;
    case STRIP_TYPE_MOVIECLIP:
      return ICON_TRACKER;
    case STRIP_TYPE_MASK:
      return ICON_MOD_MASK;
    case STRIP_TYPE_MOVIE:
      return ICON_FILE_MOVIE;
    case STRIP_TYPE_SOUND:
      return ICON_FILE_SOUND;
    case STRIP_TYPE_IMAGE:
      return ICON_FILE_IMAGE;
    case STRIP_TYPE_COLOR:
    case STRIP_TYPE_ADJUSTMENT:
      return ICON_COLOR;
    case STRIP_TYPE_TEXT:
      return ICON_FONT_DATA;
    case STRIP_TYPE_COMPOSITOR:
      return ICON_NODE_COMPOSITING;
    case STRIP_TYPE_CROSS:
    case STRIP_TYPE_ADD:
    case STRIP_TYPE_SUB:
    case STRIP_TYPE_ALPHAOVER:
    case STRIP_TYPE_ALPHAUNDER:
    case STRIP_TYPE_GAMCROSS:
    case STRIP_TYPE_MUL:
    case STRIP_TYPE_WIPE:
    case STRIP_TYPE_GLOW:
    case STRIP_TYPE_SPEED:
    case STRIP_TYPE_MULTICAM:
    case STRIP_TYPE_GAUSSIAN_BLUR:
    case STRIP_TYPE_COLORMIX:
      return ICON_SHADERFX;
    default:
      return ICON_SEQ_STRIP;
  }
}

static void draw_icon_centered(const TimelineDrawContext &ctx,
                               const rctf &rect,
                               int icon_id,
                               const uchar color[4],
                               const float size = ICON_SIZE)
{
  ui::view2d_view_ortho(ctx.v2d);
  wmOrtho2_region_pixelspace(ctx.region);

  const float icon_size = size * UI_SCALE_FAC;
  if (BLI_rctf_size_x(&rect) * 1.1f < icon_size * ctx.pixelx ||
      BLI_rctf_size_y(&rect) * 1.1f < icon_size * ctx.pixely)
  {
    ui::view2d_view_restore(ctx.C);
    return;
  }

  const float left = ((rect.xmin - ctx.v2d->cur.xmin) / ctx.pixelx);
  const float right = ((rect.xmax - ctx.v2d->cur.xmin) / ctx.pixelx);
  const float bottom = ((rect.ymin - ctx.v2d->cur.ymin) / ctx.pixely);
  const float top = ((rect.ymax - ctx.v2d->cur.ymin) / ctx.pixely);
  const float x_offset = (right - left - icon_size) * 0.5f;
  const float y_offset = (top - bottom - icon_size) * 0.5f;

  const float inv_scale_fac = (ICON_DEFAULT_HEIGHT / size) * UI_INV_SCALE_FAC;

  ui::icon_draw_ex(left + x_offset,
                   bottom + y_offset,
                   icon_id,
                   inv_scale_fac,
                   1.0f,
                   0.0f,
                   color,
                   false,
                   UI_NO_ICON_OVERLAY_TEXT);

  /* Restore view matrix. */
  ui::view2d_view_restore(ctx.C);
}

static void draw_strip_icons(const TimelineDrawContext &ctx,
                             const Vector<StripDrawContext> &strips)
{
  for (const StripDrawContext &strip : strips) {
    const bool missing_data = strip.missing_data_block;
    const bool missing_media = strip.missing_media;
    const bool is_connected = strip.is_connected;
    const bool has_retiming = strip.has_retiming;
    if (!missing_data && !missing_media && !is_connected && !has_retiming) {
      continue;
    }

    /* Draw icon in the title bar area. */
    if ((ctx.sseq->flag & SEQ_SHOW_OVERLAY) != 0 && !strip.strip_is_too_small) {
      uchar col[4];
      get_strip_text_color(strip, col);

      const float icon_size_x = ICON_SIZE * ctx.pixelx * UI_SCALE_FAC;
      const float icon_indent = 2.0f * strip.handle_width - 4 * ctx.pixelx * UI_SCALE_FAC;
      const float icon_spacing = 3.0f * ctx.pixelx * UI_SCALE_FAC;
      rctf rect;
      rect.ymin = strip.top - strip_header_size_get(ctx);
      rect.ymax = strip.top;
      rect.xmin = max_ff(strip.left_handle, ctx.v2d->cur.xmin) + icon_indent;
      if (missing_data) {
        rect.xmax = min_ff(strip.right_handle - strip.handle_width,
                           rect.xmin + icon_size_x + icon_spacing);
        draw_icon_centered(ctx, rect, ICON_LIBRARY_DATA_BROKEN, col);
        rect.xmin = rect.xmax;
      }
      if (missing_media) {
        rect.xmax = min_ff(strip.right_handle - strip.handle_width,
                           rect.xmin + icon_size_x + icon_spacing);
        draw_icon_centered(ctx, rect, ICON_STATUS_ERROR_FILLED, col);
        rect.xmin = rect.xmax;
      }
      if (is_connected) {
        rect.xmax = min_ff(strip.right_handle - strip.handle_width,
                           rect.xmin + icon_size_x + icon_spacing);
        draw_icon_centered(ctx, rect, ICON_LINKED, col);
        rect.xmin = rect.xmax;
      }
      if (has_retiming) {
        rect.xmax = min_ff(strip.right_handle - strip.handle_width,
                           rect.xmin + icon_size_x + icon_spacing);
        draw_icon_centered(ctx, rect, ICON_MOD_TIME, col);
      }
    }

    /* Draw icon in center of content. */
    if (strip.can_draw_strip_content && strip.strip->type != STRIP_TYPE_META) {
      rctf rect;
      rect.xmin = strip.left_handle + strip.handle_width;
      rect.xmax = strip.right_handle - strip.handle_width;

      const float pad_y = 5.0f * UI_SCALE_FAC * ctx.pixely;
      rect.ymin = strip.bottom + pad_y;
      rect.ymax = strip.strip_content_top - pad_y;

      const int icon_id = get_icon_id_from_strip_type(strip.strip);

      const float avail_size = BLI_rctf_size_y(&rect) / ctx.pixely * UI_INV_SCALE_FAC;
      const float icon_size = min_ff(ICON_SIZE_THUMBNAIL, avail_size);

      uchar col[4];
      ui::theme::get_color_4ubv(TH_REDALERT, col);

      if (icon_size >= ICON_SIZE) {
        if (missing_data) {
          draw_icon_centered(ctx, rect, icon_id, col, icon_size);
        }
        if (missing_media) {
          draw_icon_centered(ctx, rect, icon_id, col, icon_size);
        }
      }
    }
  }
}

/* Draw info text on a sequence strip. */
static void draw_seq_text_overlay(const TimelineDrawContext &ctx,
                                  const StripDrawContext &strip_ctx)
{
  if ((ctx.sseq->flag & SEQ_SHOW_OVERLAY) == 0) {
    return;
  }
  /* Draw text only if there is enough horizontal or vertical space. */
  if ((strip_ctx.strip_length <= 32 * ctx.pixelx * UI_SCALE_FAC) || strip_ctx.strip_is_too_small ||
      !strip_ctx.can_draw_text_overlay)
  {
    return;
  }

  uchar col[4];
  get_strip_text_color(strip_ctx, col);

  /* Note that the subtracted portion is half of `icon_indent`'s  in `draw_strip_icons`. */
  float text_margin = 2.0f * strip_ctx.handle_width - 2 * ctx.pixelx * UI_SCALE_FAC;
  rctf rect;
  rect.xmin = strip_ctx.left_handle + text_margin;
  rect.xmax = strip_ctx.right_handle - text_margin;
  rect.ymax = strip_ctx.top;
  /* Depending on the vertical space, draw text on top or in the center of strip. */
  rect.ymin = !strip_ctx.can_draw_strip_content ? strip_ctx.bottom : strip_ctx.strip_content_top;
  rect.xmin = max_ff(rect.xmin, ctx.v2d->cur.xmin + text_margin);
  int num_icons = 0;
  if (strip_ctx.missing_data_block) {
    num_icons++;
  }
  if (strip_ctx.missing_media) {
    num_icons++;
  }
  if (strip_ctx.is_connected) {
    num_icons++;
  }
  if (strip_ctx.has_retiming) {
    num_icons++;
  }
  rect.xmin += num_icons * ICON_SIZE * ctx.pixelx * UI_SCALE_FAC; /* Icon widths. */
  rect.xmin += num_icons * 3.0f * ctx.pixelx * UI_SCALE_FAC;      /* Icon spacings. */
  rect.xmin = min_ff(rect.xmin, ctx.v2d->cur.xmax);

  CLAMP(rect.xmax, ctx.v2d->cur.xmin + text_margin, ctx.v2d->cur.xmax);
  if (rect.xmin >= rect.xmax) { /* No space for label left. */
    return;
  }

  /* Get text string and its length. */
  const eSpaceSeq_SequencerTimelineOverlay_Flag flag = ctx.sseq->timeline_overlay.flag;
  char overlay_string[FILE_MAX];
  size_t overlay_string_len = draw_seq_text_get_overlay_string(strip_ctx, flag, overlay_string);

  /* Check to see if some duration digits would be partially cut off. If so, hide the number
   * entirely to avoid appearing like the wrong value at a glance. */
  float overlay_string_width = BLF_width(BLF_default_style(),
                                         StringRef(overlay_string, overlay_string_len));
  if ((flag & SEQ_TIMELINE_SHOW_STRIP_DURATION) &&
      ctx.pixelx * overlay_string_width > BLI_rctf_size_x(&rect))
  {
    overlay_string_len = draw_seq_text_get_overlay_string(
        strip_ctx, flag & ~SEQ_TIMELINE_SHOW_STRIP_DURATION, overlay_string);
  }

  if (overlay_string_len == 0) {
    return;
  }

  ui::view2d_text_cache_add_rectf(ctx.v2d, &rect, overlay_string, overlay_string_len, col);
}

static void draw_strip_offsets(const TimelineDrawContext &ctx, const StripDrawContext &strip_ctx)
{
  const Strip *strip = strip_ctx.strip;
  if ((ctx.sseq->flag & SEQ_SHOW_OVERLAY) == 0) {
    return;
  }
  if (strip_ctx.is_single_image || ctx.pixely <= 0) {
    return;
  }
  if ((ctx.sseq->timeline_overlay.flag & SEQ_TIMELINE_SHOW_STRIP_OFFSETS) == 0 &&
      (strip_ctx.strip != special_preview_get()) &&
      !flag_is_set(strip_ctx.strip->runtime->flag, seq::StripRuntimeFlag::ShowOffsets))
  {
    return;
  }

  const Scene *scene = ctx.scene;

  uchar col[4], blend_col[4];
  color3ubv_from_seq(scene, strip, strip_ctx.show_strip_color_tag, strip_ctx.is_muted, col);
  if (strip->flag & SEQ_SELECT) {
    ui::theme::get_color_shade_3ubv(col, 50, col);
  }
  col[3] = strip_ctx.is_muted ? MUTE_ALPHA : 200;
  ui::theme::get_color_shade_3ubv(col, 10, blend_col);
  blend_col[3] = 255;

  if (strip_ctx.left_handle > strip_ctx.content_start) {
    ctx.quads->add_quad(strip_ctx.left_handle,
                        strip_ctx.bottom - ctx.pixely,
                        strip_ctx.content_start,
                        strip_ctx.bottom - STRIP_OFSBOTTOM,
                        col);
    ctx.quads->add_wire_quad(strip_ctx.left_handle,
                             strip_ctx.bottom - ctx.pixely,
                             strip_ctx.content_start,
                             strip_ctx.bottom - STRIP_OFSBOTTOM,
                             blend_col);
  }
  if (strip_ctx.right_handle < strip_ctx.content_end) {
    ctx.quads->add_quad(strip_ctx.right_handle,
                        strip_ctx.top + ctx.pixely,
                        strip_ctx.content_end,
                        strip_ctx.top + STRIP_OFSBOTTOM,
                        col);
    ctx.quads->add_wire_quad(strip_ctx.right_handle,
                             strip_ctx.top + ctx.pixely,
                             strip_ctx.content_end,
                             strip_ctx.top + STRIP_OFSBOTTOM,
                             blend_col);
  }
}

/**
 * Draw f-curves as darkened regions of the strip:
 * - Volume for sound strips.
 * - Opacity for the other types.
 */
static void draw_seq_fcurve_overlay(const TimelineDrawContext &ctx,
                                    const StripDrawContext &strip_ctx)
{
  if (!strip_ctx.can_draw_strip_content || (ctx.sseq->flag & SEQ_SHOW_OVERLAY) == 0 ||
      (ctx.sseq->timeline_overlay.flag & SEQ_TIMELINE_SHOW_FCURVES) == 0)
  {
    return;
  }
  if (strip_ctx.curve == nullptr) {
    return;
  }

  PRF_scope_with_name("SeqTimelineFCurve", ProfileCategory::Draw);

  const int eval_step = max_ii(1, floor(ctx.pixelx));
  uchar color[4] = {0, 0, 0, 38};

  /* Clamp curve evaluation to the editor's borders. */
  int eval_start = max_ff(strip_ctx.left_handle, ctx.v2d->cur.xmin);
  int eval_end = min_ff(strip_ctx.right_handle, ctx.v2d->cur.xmax + 1);
  if (eval_start >= eval_end) {
    return;
  }

  const float y_height = strip_ctx.top - strip_ctx.bottom;
  float prev_x = eval_start;
  float prev_val = evaluate_fcurve(strip_ctx.curve, eval_start);
  CLAMP(prev_val, 0.0f, 1.0f);
  bool skip = false;

  for (int timeline_frame = eval_start + eval_step; timeline_frame <= eval_end;
       timeline_frame += eval_step)
  {
    float curve_val = evaluate_fcurve(strip_ctx.curve, timeline_frame);
    CLAMP(curve_val, 0.0f, 1.0f);

    /* Avoid adding adjacent verts that have the same value. */
    if (curve_val == prev_val && timeline_frame < eval_end - eval_step) {
      skip = true;
      continue;
    }

    /* If some frames were skipped above, we need to close the shape. */
    if (skip) {
      ctx.quads->add_quad(prev_x,
                          (prev_val * y_height) + strip_ctx.bottom,
                          prev_x,
                          strip_ctx.top,
                          timeline_frame - eval_step,
                          (prev_val * y_height) + strip_ctx.bottom,
                          timeline_frame - eval_step,
                          strip_ctx.top,
                          color);
      skip = false;
      prev_x = timeline_frame - eval_step;
    }

    ctx.quads->add_quad(prev_x,
                        (prev_val * y_height) + strip_ctx.bottom,
                        prev_x,
                        strip_ctx.top,
                        timeline_frame,
                        (curve_val * y_height) + strip_ctx.bottom,
                        timeline_frame,
                        strip_ctx.top,
                        color);
    prev_x = timeline_frame;
    prev_val = curve_val;
  }
}

/* When active strip is a Multi-cam strip, highlight its source channel. */
static void draw_multicam_highlight(const TimelineDrawContext &ctx,
                                    const StripDrawContext &strip_ctx)
{
  Strip *act_strip = seq::select_active_get(ctx.scene);

  if (strip_ctx.strip != act_strip || act_strip == nullptr) {
    return;
  }
  if ((act_strip->flag & SEQ_SELECT) == 0 || act_strip->type != STRIP_TYPE_MULTICAM) {
    return;
  }

  int channel = act_strip->multicam_source;

  if (channel == 0) {
    return;
  }

  View2D *v2d = ctx.v2d;
  uchar color[4] = {255, 255, 255, 48};
  ctx.quads->add_quad(v2d->cur.xmin, channel, v2d->cur.xmax, channel + 1, color);
}

/* Force redraw, when prefetching and using cache view. */
static void seq_prefetch_wm_notify(const bContext *C, Scene *scene)
{
  if (seq::prefetch_need_redraw(C, scene)) {
    WM_event_add_notifier(C, NC_SCENE | ND_SEQUENCER_PREFETCH, nullptr);
  }
}

static void draw_seq_timeline_channels(const TimelineDrawContext &ctx)
{
  View2D *v2d = ctx.v2d;

  GPU_blend(GPU_BLEND_ALPHA);
  uchar4 color;
  ui::theme::get_color_4ubv(TH_ROW_ALTERNATE, color);

  /* Alternating horizontal stripes. */
  int i = max_ii(1, int(v2d->cur.ymin) - 1);
  while (i < v2d->cur.ymax) {
    if (i & 1) {
      ctx.quads->add_quad(v2d->cur.xmin, i, v2d->cur.xmax, i + 1, color);
    }
    i++;
  }

  ctx.quads->draw();
  GPU_blend(GPU_BLEND_NONE);
}

/* Get visible strips into two sets: regular strips, and strips
 * that are dragged over other strips right now (e.g. dragging
 * selection in the timeline). This is to make the dragged strips
 * always render "on top" of others. */
static void visible_strips_ordered_get(const TimelineDrawContext &ctx,
                                       Vector<StripDrawContext> &r_bottom_layer,
                                       Vector<StripDrawContext> &r_top_layer)
{
  r_bottom_layer.clear();
  r_top_layer.clear();

  Vector<Strip *> strips = sequencer_visible_strips_get(ctx.C);
  r_bottom_layer.reserve(strips.size());

  for (Strip *strip : strips) {
    StripDrawContext strip_ctx = strip_draw_context_get(ctx, strip);
    if (!flag_is_set(strip->runtime->flag, seq::StripRuntimeFlag::Overlap)) {
      r_bottom_layer.append(strip_ctx);
    }
    else {
      r_top_layer.append(strip_ctx);
    }
  }

  /* Finding which curves (if any) drive a strip is expensive, do these lookups
   * in parallel. */
  threading::parallel_for(IndexRange(r_bottom_layer.size()), 64, [&](IndexRange range) {
    for (int64_t index : range) {
      strip_draw_context_curve_get(ctx, r_bottom_layer[index]);
    }
  });
  threading::parallel_for(IndexRange(r_top_layer.size()), 64, [&](IndexRange range) {
    for (int64_t index : range) {
      strip_draw_context_curve_get(ctx, r_top_layer[index]);
    }
  });
}

static void draw_strips_background(const TimelineDrawContext &ctx,
                                   StripsDrawBatch &strips_batch,
                                   const Vector<StripDrawContext> &strips)
{
  GPU_matrix_push_projection();
  wmOrtho2_region_pixelspace(ctx.region);

  GPU_blend(GPU_BLEND_ALPHA_PREMULT);

  const bool show_overlay = (ctx.sseq->flag & SEQ_SHOW_OVERLAY) != 0;
  const Scene *scene = ctx.scene;
  for (const StripDrawContext &strip : strips) {
    SeqStripDrawData &data = strips_batch.add_strip(strip.content_start,
                                                    strip.content_end,
                                                    strip.top,
                                                    strip.bottom,
                                                    strip.strip_content_top,
                                                    strip.left_handle,
                                                    strip.right_handle,
                                                    strip.handle_width,
                                                    strip.is_single_image);

    /* Background color. */
    uchar col[4];
    data.flags |= GPU_SEQ_FLAG_BACKGROUND;
    color3ubv_from_seq(scene, strip.strip, strip.show_strip_color_tag, strip.is_muted, col);
    col[3] = strip.is_muted ? MUTE_ALPHA : 255;
    /* Muted strips: turn almost gray. */
    if (strip.is_muted) {
      uchar muted_color[3] = {128, 128, 128};
      ui::theme::get_color_blend_shade_3ubv(col, muted_color, 0.5f, 0, col);
    }

    /* Missing media. */
    if (strip.missing_data_block || strip.missing_media) {
      uchar alert_color[4];
      ui::theme::get_color_4ubv(TH_REDALERT, alert_color);
      ui::theme::get_color_blend_shade_3ubv(col, alert_color, alert_color[3] / 255.0f, -20, col);
    }

    data.col_background = color_pack(col);

    const bool show_thumbnails = (ctx.sseq->timeline_overlay.flag & SEQ_TIMELINE_SHOW_THUMBNAILS);
    /* Darker color band for thumbnail strips. */
    if (show_overlay && seq::strip_can_have_thumbnail(scene, strip.strip) && show_thumbnails) {
      /* The more negative the offset, darker the color. */
      const int color_offset = -15;
      uchar col_in[3] = {col[0], col[1], col[2]};
      uchar col_out[3];

      ui::theme::get_color_shade_3ubv(col_in, color_offset, col_out);

      col[0] = col_out[0];
      col[1] = col_out[1];
      col[2] = col_out[2];

      data.flags |= GPU_SEQ_FLAG_THUMBNAILS_BACKGROUND;
      data.col_color_band = color_pack(col);
    }

    /* Color band state. */
    if (show_overlay && (strip.strip->type == STRIP_TYPE_COLOR)) {
      data.flags |= GPU_SEQ_FLAG_COLOR_BAND;
      SolidColorVars *colvars = static_cast<SolidColorVars *>(strip.strip->effectdata);
      rgb_float_to_uchar(col, colvars->col);
      data.col_color_band = color_pack(col);
    }

    /* Transition state. */
    if (show_overlay && strip.can_draw_strip_content &&
        seq::effect_is_transition(strip.strip->type) && strip.strip->input1 && strip.strip->input2)
    {
      data.flags |= GPU_SEQ_FLAG_TRANSITION;

      const Strip *input1 = strip.strip->input1;
      const Strip *input2 = strip.strip->input2;

      /* Left side. */
      if (input1->type == STRIP_TYPE_COLOR) {
        rgb_float_to_uchar(col, (static_cast<const SolidColorVars *>(input1->effectdata))->col);
      }
      else {
        color3ubv_from_seq(scene, input1, strip.show_strip_color_tag, strip.is_muted, col);
      }
      data.col_transition_in = color_pack(col);

      /* Right side. */
      if (input2->type == STRIP_TYPE_COLOR) {
        rgb_float_to_uchar(col, (static_cast<const SolidColorVars *>(input2->effectdata))->col);
      }
      else {
        color3ubv_from_seq(scene, input2, strip.show_strip_color_tag, strip.is_muted, col);
        /* If the transition inputs are of the same type, draw the right side slightly darker. */
        if (input1->type == input2->type) {
          ui::theme::get_color_shade_3ubv(col, -15, col);
        }
      }
      data.col_transition_out = color_pack(col);
    }
  }
  strips_batch.flush_batch();
  GPU_blend(GPU_BLEND_ALPHA);
  GPU_matrix_pop_projection();
}

static void strip_data_missing_media_flags_set(const StripDrawContext &strip,
                                               SeqStripDrawData &data)
{
  if (strip.missing_data_block || strip.missing_media) {
    /* Do not tint title area for muted strips; we want to see gray for them. */
    if (!strip.is_muted) {
      data.flags |= GPU_SEQ_FLAG_MISSING_TITLE;
    }
    /* Do not tint content area for meta strips; we want to display children. */
    if (strip.strip->type != STRIP_TYPE_META) {
      data.flags |= GPU_SEQ_FLAG_MISSING_CONTENT;
    }
  }
}

static void strip_data_lock_flags_set(const StripDrawContext &strip,
                                      const TimelineDrawContext &ctx,
                                      SeqStripDrawData &data)
{
  if (seq::transform_is_locked(ctx.channels, strip.strip)) {
    data.flags |= GPU_SEQ_FLAG_LOCKED;
  }
}

static void strip_data_outline_params_set(const StripDrawContext &strip,
                                          const TimelineDrawContext &ctx,
                                          SeqStripDrawData &data)
{
  const bool active = strip.is_active_strip;
  const bool selected = strip.strip->flag & SEQ_SELECT;
  uchar4 col{0, 0, 0, 255};

  if (selected) {
    ui::theme::get_color_3ubv(TH_SEQ_SELECTED, col);
    data.flags |= GPU_SEQ_FLAG_SELECTED;
  }
  if (active) {
    if (selected) {
      ui::theme::get_color_3ubv(TH_SEQ_ACTIVE, col);
    }
    else {
      ui::theme::get_color_shade_3ubv(TH_SEQ_ACTIVE, -40, col);
    }
    data.flags |= GPU_SEQ_FLAG_ACTIVE;
  }
  if (!selected && !active) {
    /* Color for unselected strips is a bit darker than the background. */
    ui::theme::get_color_shade_3ubv(TH_BACK, -40, col);
  }

  const bool translating = (G.moving & G_TRANSFORM_SEQ);

  const eSeqOverlapMode overlap_mode = seq::tool_settings_overlap_mode_get(ctx.scene);
  const bool use_overwrite = overlap_mode == SEQ_OVERLAP_OVERWRITE;
  const bool overlaps = flag_is_set(strip.strip->runtime->flag, seq::StripRuntimeFlag::Overlap) &&
                        translating;

  const bool clamped_l = flag_is_set(strip.strip->runtime->flag, seq::StripRuntimeFlag::ClampedLH);
  const bool clamped_r = flag_is_set(strip.strip->runtime->flag, seq::StripRuntimeFlag::ClampedRH);

  /* Strip outline is:
   *  - Red when overlapping with other strips or handles are clamped.
   *  - Slightly lighter while translating strips. */
  if ((translating && overlaps && !use_overwrite) || clamped_l || clamped_r) {
    col[0] = 255;
    col[1] = col[2] = 33;
    data.flags |= GPU_SEQ_FLAG_OVERLAP;
  }
  else if (translating && selected) {
    ui::theme::get_color_shade_3ubv(col, 70, col);
  }

  data.col_outline = color_pack(col);
}

static void strip_data_highlight_flags_set(const StripDrawContext &strip,
                                           const TimelineDrawContext &ctx,
                                           SeqStripDrawData &data)
{
  const Strip *act_strip = seq::select_active_get(ctx.scene);
  const Strip *special_preview = special_preview_get();
  /* Highlight if strip is an input of an active strip, or if the strip is solo preview. */
  if (act_strip != nullptr && (act_strip->flag & SEQ_SELECT) != 0) {
    if (act_strip->input1 == strip.strip || act_strip->input2 == strip.strip) {
      data.flags |= GPU_SEQ_FLAG_HIGHLIGHT;
    }
  }
  if (special_preview == strip.strip) {
    data.flags |= GPU_SEQ_FLAG_HIGHLIGHT;
  }
}

static void strip_data_handle_flags_set(const StripDrawContext &strip,
                                        const TimelineDrawContext &ctx,
                                        SeqStripDrawData &data)
{
  const Scene *scene = ctx.scene;
  const bool selected = strip.strip->flag & SEQ_SELECT;
  /* Handles on left/right side. */
  if (!seq::transform_is_locked(ctx.channels, strip.strip) &&
      can_select_handle(scene, strip.strip))
  {
    const bool selected_l = selected && handle_is_selected(strip.strip, STRIP_HANDLE_LEFT);
    const bool selected_r = selected && handle_is_selected(strip.strip, STRIP_HANDLE_RIGHT);
    if (selected_l) {
      data.flags |= GPU_SEQ_FLAG_SELECTED_LH;
    }
    if (selected_r) {
      data.flags |= GPU_SEQ_FLAG_SELECTED_RH;
    }
  }
}

static void draw_strips_foreground(const TimelineDrawContext &ctx,
                                   StripsDrawBatch &strips_batch,
                                   const Vector<StripDrawContext> &strips)
{
  GPU_matrix_push_projection();
  wmOrtho2_region_pixelspace(ctx.region);
  GPU_blend(GPU_BLEND_ALPHA_PREMULT);

  for (const StripDrawContext &strip : strips) {
    SeqStripDrawData &data = strips_batch.add_strip(strip.content_start,
                                                    strip.content_end,
                                                    strip.top,
                                                    strip.bottom,
                                                    strip.strip_content_top,
                                                    strip.left_handle,
                                                    strip.right_handle,
                                                    strip.handle_width,
                                                    strip.is_single_image);
    data.flags |= GPU_SEQ_FLAG_BORDER;
    strip_data_missing_media_flags_set(strip, data);
    strip_data_lock_flags_set(strip, ctx, data);
    strip_data_handle_flags_set(strip, ctx, data);
    strip_data_outline_params_set(strip, ctx, data);
    strip_data_highlight_flags_set(strip, ctx, data);
  }

  strips_batch.flush_batch();
  GPU_blend(GPU_BLEND_ALPHA);
  GPU_matrix_pop_projection();
}

static void draw_retiming_segments(const TimelineDrawContext &ctx,
                                   const Vector<StripDrawContext> &strips)
{
  GPU_matrix_push_projection();
  wmOrtho2_region_pixelspace(ctx.region);

  for (const StripDrawContext &strip_ctx : strips) {
    sequencer_retiming_draw_segments(ctx, strip_ctx);
  }
  ctx.quads->draw();

  GPU_matrix_pop_projection();
}

static void draw_strip_texts(const TimelineDrawContext &ctx,
                             const StripsDrawBatch &batch,
                             const Vector<StripDrawContext> &strips)
{
  /* Nothing to do if we're not showing thumbnails overall. */
  const bool show_thumbnails = (ctx.sseq->timeline_overlay.flag & SEQ_TIMELINE_SHOW_THUMBNAILS);
  if ((ctx.sseq->flag & SEQ_SHOW_OVERLAY) == 0 || !show_thumbnails) {
    return;
  }

  GPU_matrix_push_projection();
  wmOrtho2_region_pixelspace(ctx.region);

  std::lock_guard lock(seq::text_runtime_mutex_get());

  for (const StripDrawContext &strip : strips) {
    if (!strip.can_draw_strip_content || strip.strip->type != STRIP_TYPE_TEXT) {
      continue;
    }

    TextVars *data = static_cast<TextVars *>(strip.strip->effectdata);
    if (data == nullptr || data->text_len_bytes < 1 || data->color[3] < 0.01f) {
      continue;
    }

    const float content_height_px = (strip.strip_content_top - strip.bottom) / ctx.pixely;
    if (content_height_px <= 10 * UI_SCALE_FAC) {
      continue;
    }

    const FontFlags font_flags = ((data->flag & SEQ_TEXT_BOLD) ? BLF_BOLD : BLF_NONE) |
                                 ((data->flag & SEQ_TEXT_ITALIC) ? BLF_ITALIC : BLF_NONE);

    const int font = seq::text_effect_font_get(*data);
    float font_size = std::min(data->text_size, content_height_px * 0.5f);
    const float lightness = srgb_to_grayscale(data->color);
    const bool outline_is_dark = lightness > 0.37f;
    const float4 outline_dark_color = {0, 0, 0, 0.8f * data->color[3]};
    const float4 outline_light_color = {1, 1, 1, 0.8f * data->color[3]};

    BLFStyle font_style;
    font_style.fontid = font;
    font_style.size = font_size;
    font_style.flags = font_flags;

    BLFDrawParams params;
    params.shadow = FontShadowType::Sharp;
    params.shadow_color = outline_is_dark ? outline_dark_color : outline_light_color;
    params.shadow_offset = int2(1, -1);

    params.color = float4(data->color);

    constexpr float margin = 2.0f;
    const float x1 = batch.pos_to_pixel_space_x(strip.left_handle) + margin;
    const float x2 = batch.pos_to_pixel_space_x(strip.right_handle) - margin;
    const float y1 = batch.pos_to_pixel_space_y(strip.bottom) + margin;
    const float y2 = batch.pos_to_pixel_space_y(strip.strip_content_top) - margin;

    params.clip_rect = rcti{int(x1), int(x2), int(y1), int(y2)};
    params.position = float3(x1 + margin, (y1 + y2) * 0.5f - font_size * 0.25f, 0.0f);
    BLF_draw(font_style, params, StringRef(data->text_ptr, data->text_len_bytes));
  }

  GPU_matrix_pop_projection();
}

static void draw_seq_strips(const TimelineDrawContext &ctx,
                            StripsDrawBatch &strips_batch,
                            const Vector<StripDrawContext> &strips)
{
  if (strips.is_empty()) {
    return;
  }

  PRF_scope_with_name("SeqTimelineStrips", ProfileCategory::Draw);

  ui::view2d_view_ortho(ctx.v2d);

  /* Draw parts of strips below thumbnails. */
  draw_strips_background(ctx, strips_batch, strips);

  GPU_blend(GPU_BLEND_ALPHA);
  const float round_radius = calc_strip_round_radius(ctx.pixely);
  for (const StripDrawContext &strip_ctx : strips) {
    draw_strip_offsets(ctx, strip_ctx);
    drawmeta_contents(ctx, strip_ctx, round_radius);
  }
  ctx.quads->draw();

  /* Draw thumbnails and text strip content. */
  draw_strip_thumbnails(ctx, strips_batch, strips);
  draw_strip_texts(ctx, strips_batch, strips);

  /* Draw parts of strips above thumbnails. */
  GPU_blend(GPU_BLEND_ALPHA);
  for (const StripDrawContext &strip_ctx : strips) {
    draw_seq_fcurve_overlay(ctx, strip_ctx);
    draw_seq_waveform_overlay(ctx, strip_ctx);
    draw_multicam_highlight(ctx, strip_ctx);
    draw_handle_transform_text(ctx, strip_ctx, STRIP_HANDLE_LEFT);
    draw_handle_transform_text(ctx, strip_ctx, STRIP_HANDLE_RIGHT);
    draw_seq_text_overlay(ctx, strip_ctx);
    sequencer_retiming_speed_labels_draw(ctx, strip_ctx);
  }
  ctx.quads->draw();

  draw_retiming_segments(ctx, strips);
  sequencer_retiming_keys_draw(ctx, strips);

  draw_strips_foreground(ctx, strips_batch, strips);

  /* Draw icons. */
  draw_strip_icons(ctx, strips);

  /* Draw text labels. */
  ui::view2d_text_cache_draw(ctx.region);
  GPU_blend(GPU_BLEND_NONE);
}

static void draw_seq_strips(const TimelineDrawContext &ctx, StripsDrawBatch &strips_batch)
{
  if (ctx.ed == nullptr) {
    return;
  }

  /* Discard thumbnail requests that are far enough from viewing area:
   * by +- 30 frames and +-2 channels outside of current view. */
  rctf rect = ctx.v2d->cur;
  rect.xmin -= 30;
  rect.xmax += 30;
  rect.ymin -= 2;
  rect.ymax += 2;
  seq::thumbnail_cache_discard_requests_outside(ctx.scene, rect);
  seq::thumbnail_cache_maintain_capacity(ctx.scene);

  Vector<StripDrawContext> bottom_layer, top_layer;
  visible_strips_ordered_get(ctx, bottom_layer, top_layer);
  draw_seq_strips(ctx, strips_batch, bottom_layer);
  draw_seq_strips(ctx, strips_batch, top_layer);
}

static void draw_timeline_sfra_efra(const TimelineDrawContext &ctx)
{
  const Scene *scene = ctx.scene;
  if (!scene) {
    return;
  }
  const View2D *v2d = ctx.v2d;
  const Editing *ed = seq::editing_get(scene);
  const int frame_sta = scene->r.sfra;
  /* The VSE timeline uses a different convention of displaying frame ranges, since the VSE has to
   * display the duration the frame. This is why there is the + 1 for the end frame. */
  const int frame_end = scene->r.efra + 1;

  GPU_blend(GPU_BLEND_ALPHA);

  /* Draw overlay outside of frame range. */
  uchar4 color;
  ui::theme::get_color_shade_alpha_4ubv(TH_BACK, -10, -100, color);

  if (frame_sta < frame_end) {
    ctx.quads->add_quad(v2d->cur.xmin, v2d->cur.ymin, float(frame_sta), v2d->cur.ymax, color);
    ctx.quads->add_quad(float(frame_end), v2d->cur.ymin, v2d->cur.xmax, v2d->cur.ymax, color);
  }
  else {
    ctx.quads->add_quad(v2d->cur.xmin, v2d->cur.ymin, v2d->cur.xmax, v2d->cur.ymax, color);
  }

  /* Draw frame range boundary. */
  ui::theme::get_color_shade_4ubv(TH_BACK, -60, color);

  ctx.quads->add_line(frame_end, v2d->cur.ymin, frame_end, v2d->cur.ymax, color);
  ctx.quads->add_line(frame_end, v2d->cur.ymin, frame_end, v2d->cur.ymax, color);

  ctx.quads->draw();

  /* While in meta strip, draw a checkerboard overlay outside of frame range. */
  if (ed && !ed->metastack.is_empty()) {
    const MetaStack *ms = ed->metastack.last();

    uint pos = GPU_vertformat_attr_add(immVertexFormat(), "pos", gpu::VertAttrType::SFLOAT_32_32);
    immBindBuiltinProgram(GPU_SHADER_2D_CHECKER);

    immUniform4f("color1", 0.0f, 0.0f, 0.0f, 0.22f);
    immUniform4f("color2", 1.0f, 1.0f, 1.0f, 0.0f);
    immUniform1i("size", 8);

    immRectf(pos, v2d->cur.xmin, v2d->cur.ymin, ms->disp_range[0], v2d->cur.ymax);
    immRectf(pos, ms->disp_range[1], v2d->cur.ymin, v2d->cur.xmax, v2d->cur.ymax);

    immUnbindProgram();

    ui::theme::get_color_shade_4ubv(TH_BACK, -40, color);
    ctx.quads->add_line(ms->disp_range[0], v2d->cur.ymin, ms->disp_range[0], v2d->cur.ymax, color);
    ctx.quads->add_line(ms->disp_range[1], v2d->cur.ymin, ms->disp_range[1], v2d->cur.ymax, color);
    ctx.quads->draw();
  }

  GPU_blend(GPU_BLEND_NONE);
}

struct CacheDrawData {
  const Scene *scene;
  const View2D *v2d;
  float stripe_ofs_y;
  float stripe_ht;
  SeqQuadsBatch *quads;
};

/* Draw final cache entries on top of the timeline. */
static void draw_cache_final_iter_fn(void *userdata, int timeline_frame)
{
  CacheDrawData *drawdata = static_cast<CacheDrawData *>(userdata);

  /* Same as movie clip cache color, see ED_region_cache_draw_cached_segments. */
  const uchar4 col{108, 108, 210, 255};

  const View2D *v2d = drawdata->v2d;
  float stripe_top = v2d->cur.ymax - (UI_TIME_SCRUB_MARGIN_Y / ui::view2d_scale_get_y(v2d));
  float stripe_bot = stripe_top - (UI_TIME_CACHE_MARGIN_Y / ui::view2d_scale_get_y(v2d));
  drawdata->quads->add_quad(timeline_frame, stripe_bot, timeline_frame + 1, stripe_top, col);
}

/* Draw source cache entries at bottom of the strips. */
static void draw_cache_source_iter_fn(void *userdata, const Strip *strip, int timeline_frame)
{
  CacheDrawData *drawdata = static_cast<CacheDrawData *>(userdata);

  const uchar4 col{255, 25, 5, 100};
  float stripe_bot = strip->channel + STRIP_OFSBOTTOM + drawdata->stripe_ofs_y;
  float stripe_top = stripe_bot + drawdata->stripe_ht;
  if (strip->type == STRIP_TYPE_IMAGE && seq::transform_single_image_check(strip)) {
    drawdata->quads->add_quad(
        strip->left_handle(), stripe_bot, strip->right_handle(drawdata->scene), stripe_top, col);
    return;
  }
  drawdata->quads->add_quad(timeline_frame, stripe_bot, timeline_frame + 1, stripe_top, col);
}

static void draw_cache_stripe(const Scene *scene,
                              const Strip *strip,
                              SeqQuadsBatch &quads,
                              const float stripe_bot,
                              const float stripe_ht,
                              const uchar color[4])
{
  quads.add_quad(
      strip->left_handle(), stripe_bot, strip->right_handle(scene), stripe_bot + stripe_ht, color);
}

static void draw_cache_background(const bContext *C, const CacheDrawData *draw_data)
{
  const Scene *scene = CTX_data_sequencer_scene(C);
  const View2D *v2d = ui::view2d_fromcontext(C);
  const SpaceSeq *sseq = CTX_wm_space_seq(C);

  /* NOTE: Final bg color is the same as the movie clip cache color.
   * See ED_region_cache_draw_background.
   */
  const uchar4 bg_final{78, 78, 145, 255};
  const uchar4 bg_raw{255, 25, 5, 25};

  float stripe_bot;
  bool dev_ui = (U.flag & USER_DEVELOPER_UI);

  if (sseq->cache_overlay.flag & SEQ_CACHE_SHOW_FINAL_OUT) {
    /* Draw the final cache on top of the timeline */
    float stripe_top = v2d->cur.ymax - (UI_TIME_SCRUB_MARGIN_Y / ui::view2d_scale_get_y(v2d));
    stripe_bot = stripe_top - (UI_TIME_CACHE_MARGIN_Y / ui::view2d_scale_get_y(v2d));

    draw_data->quads->add_quad(scene->r.sfra, stripe_bot, scene->r.efra, stripe_top, bg_final);
  }

  if (!dev_ui) {
    /* Don't show these cache types below unless developer extras is on. */
    return;
  }

  Vector<Strip *> strips = sequencer_visible_strips_get(C);
  strips.remove_if([&](const Strip *strip) { return strip->type == STRIP_TYPE_SOUND; });

  for (const Strip *strip : strips) {
    stripe_bot = strip->channel + STRIP_OFSBOTTOM + draw_data->stripe_ofs_y;
    if (sseq->cache_overlay.flag & SEQ_CACHE_SHOW_RAW) {
      draw_cache_stripe(scene, strip, *draw_data->quads, stripe_bot, draw_data->stripe_ht, bg_raw);
    }
  }
}

static void draw_cache_view(const bContext *C)
{
  Scene *scene = CTX_data_sequencer_scene(C);
  const View2D *v2d = ui::view2d_fromcontext(C);
  const SpaceSeq *sseq = CTX_wm_space_seq(C);

  if ((sseq->flag & SEQ_SHOW_OVERLAY) == 0 || (sseq->cache_overlay.flag & SEQ_CACHE_SHOW) == 0) {
    return;
  }

  float stripe_ofs_y = ui::view2d_region_to_view_y(v2d, 1.0f) - v2d->cur.ymin;
  float stripe_ht = ui::view2d_region_to_view_y(v2d, 4.0f * UI_SCALE_FAC * U.pixelsize) -
                    v2d->cur.ymin;

  CLAMP_MAX(stripe_ht, 0.2f);
  CLAMP_MIN(stripe_ofs_y, stripe_ht / 2);

  SeqQuadsBatch quads;
  CacheDrawData userdata;
  userdata.scene = scene;
  userdata.v2d = v2d;
  userdata.stripe_ofs_y = stripe_ofs_y;
  userdata.stripe_ht = stripe_ht;
  userdata.quads = &quads;

  GPU_blend(GPU_BLEND_ALPHA);

  draw_cache_background(C, &userdata);
  if (sseq->cache_overlay.flag & SEQ_CACHE_SHOW_FINAL_OUT) {
    seq::final_image_cache_iterate(scene, &userdata, draw_cache_final_iter_fn);
  }
  if ((U.flag & USER_DEVELOPER_UI) && (sseq->cache_overlay.flag & SEQ_CACHE_SHOW_RAW)) {
    seq::source_image_cache_iterate(scene, &userdata, draw_cache_source_iter_fn);
  }

  quads.draw();
  GPU_blend(GPU_BLEND_NONE);
}

static void draw_overlay_frame_indicator(const Scene *scene, const View2D *v2d)
{
  int overlay_frame = (scene->ed->overlay_frame_flag & SEQ_EDIT_OVERLAY_FRAME_ABS) ?
                          scene->ed->overlay_frame_abs :
                          scene->r.cfra + scene->ed->overlay_frame_ofs;

  uint pos = GPU_vertformat_attr_add(immVertexFormat(), "pos", gpu::VertAttrType::SFLOAT_32_32);
  immBindBuiltinProgram(GPU_SHADER_3D_LINE_DASHED_UNIFORM_COLOR);
  float viewport_size[4];
  GPU_viewport_size_get_f(viewport_size);
  immUniform2f("viewport_size", viewport_size[2], viewport_size[3]);
  /* Shader may have color set from past usage - reset it. */
  immUniform1i("colors_len", 0);
  immUniform1f("dash_width", 20.0f * U.pixelsize);
  immUniform1f("udash_factor", 0.5f);
  immUniformThemeColor(TH_CFRAME);

  immBegin(GPU_PRIM_LINES, 2);
  immVertex2f(pos, overlay_frame, v2d->cur.ymin);
  immVertex2f(pos, overlay_frame, v2d->cur.ymax);
  immEnd();

  immUnbindProgram();
}

static void draw_timeline_grid(const TimelineDrawContext &ctx)
{
  if ((ctx.sseq->flag & SEQ_SHOW_OVERLAY) == 0 ||
      (ctx.sseq->timeline_overlay.flag & SEQ_TIMELINE_SHOW_GRID) == 0)
  {
    return;
  }

  if (ctx.scene == nullptr) {
    /* If we don't have a scene available, pick what we defined as default for frame-rate to show
     * *something*. */
    Scene scene = {};
    ui::view2d_draw_lines_x_frames(
        ctx.v2d, &scene, (ctx.sseq->flag & SEQ_DRAWFRAMES) == 0, false, false);
  }
  else {
    ui::view2d_draw_lines_x_frames(
        ctx.v2d, ctx.scene, (ctx.sseq->flag & SEQ_DRAWFRAMES) == 0, false, false);
  }
}

static void draw_timeline_markers(const TimelineDrawContext &ctx)
{
  if (!ED_markers_region_visible(CTX_wm_area(ctx.C), ctx.region)) {
    return;
  }
  if (ctx.scene == nullptr) {
    return;
  }

  ui::view2d_view_orthoSpecial(ctx.region, ctx.v2d, true);
  ED_markers_draw(ctx.C, DRAW_MARKERS_MARGIN);
  ui::view2d_view_ortho(ctx.v2d);
}

static void draw_timeline_gizmos(const TimelineDrawContext &ctx)
{
  if ((ctx.sseq->gizmo_flag & SEQ_GIZMO_HIDE) != 0) {
    return;
  }

  WM_gizmomap_draw(ctx.region->runtime->gizmo_map, ctx.C, WM_GIZMOMAP_DRAWSTEP_2D);
}

static void draw_timeline_pre_view_callbacks(const TimelineDrawContext &ctx)
{
  GPU_framebuffer_bind_no_srgb(ctx.framebuffer_overlay);
  GPU_depth_test(GPU_DEPTH_NONE);
  GPU_framebuffer_bind(ctx.framebuffer_overlay);
  ED_region_draw_cb_draw(ctx.C, ctx.region, REGION_DRAW_PRE_VIEW);
  GPU_framebuffer_bind_no_srgb(ctx.framebuffer_overlay);
}

static void draw_timeline_post_view_callbacks(const TimelineDrawContext &ctx)
{
  GPU_framebuffer_bind(ctx.framebuffer_overlay);
  ED_region_draw_cb_draw(ctx.C, ctx.region, REGION_DRAW_POST_VIEW);
  GPU_framebuffer_bind_no_srgb(ctx.framebuffer_overlay);
}

void draw_timeline_seq(const bContext *C, const ARegion *region)
{
  PRF_scope_with_name("SeqTimelineDraw", ProfileCategory::Draw);

  SeqQuadsBatch quads_batch;
  TimelineDrawContext ctx = timeline_draw_context_get(C, &quads_batch);
  StripsDrawBatch strips_batch(ctx.v2d);

  draw_timeline_pre_view_callbacks(ctx);
  ui::theme::frame_buffer_clear(TH_BACK);

  ui::view2d_view_ortho(ctx.v2d);
  draw_seq_timeline_channels(ctx);
  draw_timeline_grid(ctx);
  draw_timeline_sfra_efra(ctx);
  draw_seq_strips(ctx, strips_batch);
  draw_timeline_markers(ctx);
  if (ctx.scene) {
    ANIM_draw_previewrange(ctx.scene, ctx.v2d, 1);
  }
  draw_timeline_post_view_callbacks(ctx);
  ui::view2d_view_restore(C);

  draw_timeline_gizmos(ctx);

  ui::view2d_view_ortho(ctx.v2d);
  if (ctx.scene) {
    const int fps = round_db_to_int(ctx.scene->frames_per_second());
    ED_time_scrub_draw(region, ctx.scene, !(ctx.sseq->flag & SEQ_DRAWFRAMES), true, fps);
  }

  if (ctx.scene) {
    seq_prefetch_wm_notify(C, ctx.scene);
  }
}

void draw_timeline_seq_display(const bContext *C, ARegion *region)
{
  const Scene *scene = CTX_data_sequencer_scene(C);
  if (!scene) {
    return;
  }
  const SpaceSeq *sseq = CTX_wm_space_seq(C);
  View2D *v2d = &region->v2d;

  if (scene->ed != nullptr) {
    ui::view2d_view_ortho(v2d);
    draw_cache_view(C);
    if (scene->ed->overlay_frame_flag & SEQ_EDIT_OVERLAY_FRAME_SHOW) {
      draw_overlay_frame_indicator(scene, v2d);
    }
    ui::view2d_view_restore(C);
  }

  ED_time_scrub_draw_current_frame(
      region, scene, !(sseq->flag & SEQ_DRAWFRAMES), region->winy >= UI_ANIM_MINY);

  if (region->winy > UI_ANIM_MINY) {
    if (const Editing *ed = seq::editing_get(scene)) {
      const ListBaseT<Strip> *seqbase = seq::active_seqbase_get(ed);
      seq::timeline_boundbox(scene, seqbase, &v2d->tot);
      const rcti scroller_mask = ED_time_scrub_clamp_scroller_mask(v2d->mask);
      region->v2d.scroll |= V2D_SCROLL_BOTTOM;
      ui::view2d_scrollers_draw(v2d, &scroller_mask);
    }
  }
  else {
    region->v2d.scroll &= ~V2D_SCROLL_BOTTOM;
  }
}

static bool blade_paint_cursor_poll(bContext *C)
{
  ScrArea *area = CTX_wm_area(C);
  const bToolRef *tref = area->runtime.tool;
  if (tref == nullptr || !STREQ(tref->idname, "builtin.blade")) {
    return false;
  }
  Scene *scene = CTX_data_sequencer_scene(C);
  return scene != nullptr && seq::editing_get(scene) != nullptr;
}

static wmOperator *box_blade_op_get(wmWindow *win)
{
  return WM_operator_find_modal_by_type(win,
                                        WM_operatortype_find("SEQUENCER_OT_box_blade", false));
}

/* Expand to the strips each split propagates to, skip chains that fail to split. */
static void split_expand_strips(Editing *ed,
                                Strip *strip,
                                const seq::StripRelation include,
                                VectorSet<Strip *> &targets)
{
  if (targets.contains(strip)) {
    return;
  }
  VectorSet<Strip *> chain;
  chain.add(strip);
  seq::expand_strips(ed, chain, include);
  const ListBaseT<SeqTimelineChannel> *channels = seq::channels_displayed_get(ed);
  for (Strip *strip_chain : chain) {
    if (seq::transform_is_locked(channels, strip_chain)) {
      return;
    }
  }
  targets.add_multiple(chain.as_span());
}

static void box_blade_draw(Scene *scene, const ARegion *region, wmOperator *op)
{
  Editing *ed = seq::editing_get(scene);
  const View2D *v2d = &region->v2d;

  const rctf box_rect = box_blade_rect_get(op, v2d);
  const bool remove_gaps = RNA_boolean_get(op->ptr, "remove_gaps");
  const bool only_selected = split_only_selected_get(op);
  const bool ignore_connections = RNA_boolean_get(op->ptr, "ignore_connections");
  seq::StripRelation include = seq::StripRelation::EffectChain;
  if (!ignore_connections) {
    include |= only_selected ? seq::StripRelation::SelectedConnected :
                               seq::StripRelation::Connected;
  }
  const int2 rect_frames = {round_fl_to_int(box_rect.xmin), round_fl_to_int(box_rect.xmax)};

  /* Gather the strips the cut propagates to, like the split preview does. */
  VectorSet<Strip *> targets;
  for (Strip &candidate : *ed->current_strips()) {
    if (only_selected && (candidate.flag & SEQ_SELECT) == 0) {
      continue;
    }
    rctf strip_rect = strip_bounds_get(scene, &candidate);
    if (!BLI_rctf_isect(&strip_rect, &box_rect, nullptr)) {
      continue;
    }
    split_expand_strips(ed, &candidate, include, targets);
  }

  uint pos = GPU_vertformat_attr_add(immVertexFormat(), "pos", gpu::VertAttrType::SFLOAT_32_32);
  GPU_blend(GPU_BLEND_ALPHA);
  immBindBuiltinProgram(GPU_SHADER_3D_UNIFORM_COLOR);

  /* Paint cursors draw in window space, not region space. */
  auto draw_view_rect = [&](const rctf &rect) {
    rcti rect_region;
    ui::view2d_view_to_region_rcti(v2d, &rect, &rect_region);
    BLI_rcti_translate(&rect_region, region->winrct.xmin, region->winrct.ymin);
    immRectf(pos, rect_region.xmin, rect_region.ymin, rect_region.xmax, rect_region.ymax);
  };

  if (remove_gaps) {
    const int channel_min = max_ii(int(box_rect.ymin), 1);
    const int channel_max = min_ii(int(box_rect.ymax) - 1, seq::MAX_CHANNELS);
    /* Slightly brighten all channels that the box touches. */
    immUniformColor4ub(255, 255, 255, 15);
    for (int channel = channel_min; channel <= channel_max; channel++) {
      draw_view_rect({v2d->cur.xmin, v2d->cur.xmax, float(channel), float(channel + 1)});
    }
  }

  immUniformThemeColorAlpha(TH_REDALERT, 0.4f);
  for (const Strip *strip : targets) {
    rctf cut_rect = strip_bounds_get(scene, strip);
    cut_rect.xmin = max_ff(cut_rect.xmin, rect_frames[0]);
    cut_rect.xmax = min_ff(cut_rect.xmax, rect_frames[1]);
    if (cut_rect.xmin < cut_rect.xmax) {
      draw_view_rect(cut_rect);
    }
  }

  immUnbindProgram();
  GPU_blend(GPU_BLEND_NONE);
}

static bool split_tool_prop_from_toolsettings(bToolRef *tref,
                                              const char *identifier,
                                              const bool default_value)
{
  if (tref == nullptr) {
    return default_value;
  }

  wmOperatorType *ot_split = WM_operatortype_find("SEQUENCER_OT_split", false);
  if (ot_split == nullptr) {
    return default_value;
  }

  PointerRNA tool_props;
  if (!WM_toolsystem_ref_properties_get_from_operator(tref, ot_split, &tool_props)) {
    return default_value;
  }

  return RNA_boolean_get(&tool_props, identifier);
}

struct BladeSplit {
  int frame;
  bool all_channels;
  VectorSet<Strip *> strips;
};

static std::optional<BladeSplit> blade_split_get(
    Scene *scene, const ARegion *region, const wmWindow *win, bToolRef *tref, const int2 &xy)
{
  const View2D *v2d = &region->v2d;
  Editing *ed = seq::editing_get(scene);

  const int2 mval = xy - int2(region->winrct.xmin, region->winrct.ymin);
  float2 mouse_co;
  ui::view2d_region_to_view(v2d, mval.x, mval.y, &mouse_co.x, &mouse_co.y);
  const int split_frame = round_fl_to_int(mouse_co.x);

  const wmEvent *event = win->runtime->eventstate;
  const bool all_channels = (event->modifier & KM_SHIFT) != 0 ||
                            split_tool_prop_from_toolsettings(tref, "all_channels", false);
  const bool only_selected = split_tool_prop_from_toolsettings(tref, "only_selected", false);
  const bool ignore_connections = !all_channels && ((event->modifier & KM_ALT) != 0 ||
                                                    split_tool_prop_from_toolsettings(
                                                        tref, "ignore_connections", false));
  seq::StripRelation include = seq::StripRelation::EffectChain;
  if (!ignore_connections) {
    include |= only_selected ? seq::StripRelation::SelectedConnected :
                               seq::StripRelation::Connected;
  }

  const std::optional<int> channel = all_channels ? std::nullopt :
                                                    std::optional<int>(int(mouse_co.y));
  BladeSplit split = {split_frame, all_channels, {}};
  for (Strip *strip : seq::edit_split_strips_get(scene, split_frame, channel, only_selected)) {
    split_expand_strips(ed, strip, include, split.strips);
  }

  if (!split.strips.is_empty() || all_channels) {
    return split;
  }

  /* Check to see if we are at a split point (where two strips directly neighbor one another).
   * If so, then show the tooltip and preview frame even though it's technically not splittable. */
  bool left_neighbor = false, right_neighbor = false;
  for (Strip &strip : *ed->current_strips()) {
    if (strip.channel == *channel && (!only_selected || (strip.flag & SEQ_SELECT))) {
      left_neighbor |= strip.right_handle(scene) == split_frame;
      right_neighbor |= strip.left_handle() == split_frame;
    }
  }
  if (left_neighbor && right_neighbor) {
    return split;
  }

  return std::nullopt;
}

static void blade_split_draw(Scene *scene, const ARegion *region, const BladeSplit &split)
{
  const View2D *v2d = &region->v2d;
  const int split_frame = split.frame;

  /* Paint cursors draw in window space, not region space. */
  const float2 region_offset = {float(region->winrct.xmin), float(region->winrct.ymin)};

  uint pos = GPU_vertformat_attr_add(immVertexFormat(), "pos", gpu::VertAttrType::SFLOAT_32_32);
  immBindBuiltinProgram(GPU_SHADER_3D_UNIFORM_COLOR);
  GPU_blend(GPU_BLEND_ALPHA);

  if (split.all_channels) {
    const float x = ui::view2d_view_to_region_x(v2d, split_frame) + region_offset.x;
    immUniformThemeColorAlpha(TH_GIZMO_PRIMARY, 0.3f);
    immRectf(pos, x - 1.5f, region_offset.y, x + 1.5f, region_offset.y + region->winy);
  }

  auto draw_lines = [&](const float expand) {
    for (const Strip *strip : split.strips) {
      if (!seq::edit_frame_splits_strip(scene, strip, split_frame)) {
        continue;
      }
      const rctf bounds = strip_bounds_get(scene, strip);
      float x, y_bottom, y_top;
      ui::view2d_view_to_region_fl(v2d, split_frame, bounds.ymin, &x, &y_bottom);
      ui::view2d_view_to_region_fl(v2d, split_frame, bounds.ymax, &x, &y_top);
      immRectf(pos,
               x + region_offset.x - expand,
               y_bottom + region_offset.y - (expand - 1.0f),
               x + region_offset.x + expand,
               y_top + region_offset.y + (expand - 1.0f));
    }
  };

  /* Draw dark outline underneath so the line is visible on light strips too. */
  immUniformColor4f(0.0f, 0.0f, 0.0f, 0.8f);
  draw_lines(2.5f);
  immUniformThemeColor(TH_GIZMO_PRIMARY);
  draw_lines(1.5f);
  GPU_blend(GPU_BLEND_NONE);

  immUnbindProgram();
}

static void blade_paint_cursor_draw(bContext *C,
                                    const int2 &xy,
                                    const float2 & /*tilt*/,
                                    void *customdata)
{
  wmWindow *win = CTX_wm_window(C);
  ScrArea *area = CTX_wm_area(C);
  ARegion *region = CTX_wm_region(C);
  Scene *scene = CTX_data_sequencer_scene(C);

  if (region != customdata) {
    return;
  }

  if (wmOperator *box_blade_op = box_blade_op_get(win)) {
    box_blade_draw(scene, region, box_blade_op);
  }
  else if (const std::optional<BladeSplit> split = blade_split_get(
               scene, region, win, area->runtime.tool, xy))
  {
    blade_split_draw(scene, region, *split);
  }
}

static void blade_paint_cursor_free_fn(void *customdata)
{
  if (G_MAIN->wm.first()) {
    WM_cursor_overlay_end(static_cast<wmCursorOverlay *>(customdata));
  }
}

static void WIDGETGROUP_blade_setup(const bContext *C, wmGizmoGroup *gzgroup)
{
  ARegion *region = CTX_wm_region(C);
  gzgroup->customdata = WM_cursor_overlay_activate(
      SPACE_SEQ, RGN_TYPE_WINDOW, blade_paint_cursor_poll, blade_paint_cursor_draw, region);
  gzgroup->customdata_free = blade_paint_cursor_free_fn;
}

void SEQUENCER_GGT_blade(wmGizmoGroupType *gzgt)
{
  gzgt->name = "Blade Widget";
  gzgt->idname = "SEQUENCER_GGT_blade";

  gzgt->gzmap_params.spaceid = SPACE_SEQ;
  gzgt->gzmap_params.regionid = RGN_TYPE_WINDOW;

  gzgt->poll = ED_gizmo_poll_or_unlink_delayed_from_tool;
  gzgt->setup = WIDGETGROUP_blade_setup;
}

static std::string blade_frame_str_get(const Scene *scene, const int frame, const bool timecode)
{
  char str[64];
  ED_time_scrub_frame_str_get(scene, timecode, frame, str);
  return str;
}

/* Shown without delay & re-created on every cursor move, unlike regular tooltips. */
static ARegion *blade_tooltip_init(
    bContext *C, ARegion *region, int * /*pass*/, double * /*pass_delay*/, bool *r_exit_on_event)
{
  wmWindow *win = CTX_wm_window(C);
  ScrArea *area = CTX_wm_area(C);
  Scene *scene = CTX_data_sequencer_scene(C);
  const wmEvent *event = win->runtime->eventstate;

  *r_exit_on_event = false;

  std::string frames_str, timecode_str;
  /* Box blade. */
  if (wmOperator *box_blade_op = box_blade_op_get(win)) {
    const rctf box_rect = box_blade_rect_get(box_blade_op, &region->v2d);
    const int2 rect_frames = {round_fl_to_int(box_rect.xmin), round_fl_to_int(box_rect.xmax)};
    auto range_str_get = [&](const bool timecode) {
      return fmt::format("{} " BLI_STR_UTF8_RIGHTWARDS_ARROW " {}  ({})",
                         blade_frame_str_get(scene, rect_frames[0], timecode),
                         blade_frame_str_get(scene, rect_frames[1], timecode),
                         blade_frame_str_get(scene, rect_frames[1] - rect_frames[0], timecode));
    };
    frames_str = range_str_get(false);
    timecode_str = range_str_get(true);
  }
  /* Regular blade. */
  else if (const std::optional<BladeSplit> split = blade_split_get(
               scene, region, win, area->runtime.tool, int2(event->xy)))
  {
    frames_str = blade_frame_str_get(scene, split->frame, false);
    timecode_str = blade_frame_str_get(scene, split->frame, true);
  }
  else {
    return nullptr;
  }

  /* Offset the tooltip to the right to avoid covering the split line. */
  const float right_offset = UI_SCALE_FAC * 55.0f;
  const float init_position[2] = {float(event->xy[0]) + right_offset, float(event->xy[1])};

  return ui::tooltip_create_from_func(
      C,
      [&](ui::TooltipData &data) {
        ui::tooltip_text_field_add(data, frames_str, {}, ui::TIP_STYLE_NORMAL, ui::TIP_LC_MAIN);
        ui::tooltip_text_field_add(data, timecode_str, {}, ui::TIP_STYLE_NORMAL, ui::TIP_LC_VALUE);
      },
      init_position);
}

void sequencer_blade_tooltip_show(bContext *C)
{
  WM_tooltip_immediate_init(
      C, CTX_wm_window(C), CTX_wm_area(C), CTX_wm_region(C), blade_tooltip_init);
}

static void blade_edit_point_update(bContext *C)
{
  wmWindow *win = CTX_wm_window(C);
  ScrArea *area = CTX_wm_area(C);
  ARegion *region = CTX_wm_region(C);
  Scene *scene = CTX_data_sequencer_scene(C);
  if (scene == nullptr || scene->ed == nullptr) {
    return;
  }

  std::optional<int> frame;
  if (blade_paint_cursor_poll(C)) {
    if (const std::optional<BladeSplit> split = blade_split_get(
            scene, region, win, area->runtime.tool, int2(win->runtime->eventstate->xy)))
    {
      frame = split->frame;
    }
  }
  scene->ed->edit_point_set(scene, frame);
}

static int blade_handler(bContext *C, const wmEvent *event, void * /*user_data*/)
{
  if (event->type == MOUSEMOVE || ISKEYMODIFIER(event->type)) {
    blade_edit_point_update(C);
  }
  if (blade_paint_cursor_poll(C)) {
    if (event->type == MOUSEMOVE || ISKEYMODIFIER(event->type)) {
      sequencer_blade_tooltip_show(C);
    }
  }
  return WM_UI_HANDLER_CONTINUE;
}

void sequencer_blade_handlers_add(ARegion *region)
{
  /* Region init can run more than once, keep a single instance of the handler. */
  WM_event_remove_ui_handler(&region->runtime->handlers, blade_handler, nullptr, nullptr, false);
  WM_event_add_ui_handler(nullptr,
                          &region->runtime->handlers,
                          blade_handler,
                          nullptr,
                          nullptr,
                          eWM_EventHandlerFlag(0));
}

}  // namespace blender::ed::vse
