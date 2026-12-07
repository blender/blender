/* SPDX-FileCopyrightText: 2008 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup spseq
 */

#pragma once

#include "BLI_map.hh"
#include "BLI_span.hh"
#include "BLI_string_ref.hh"
#include "BLI_utility_mixins.hh"
#include "BLI_vector.hh"
#include "BLI_vector_set.hh"

#include "DNA_listBase.h"
#include "DNA_sequence_types.h"
#include "DNA_windowmanager_enums.h"

#include "RNA_access.hh"

#include "GPU_viewport.hh"

#include "sequencer_scopes.hh"

namespace blender {

/* Internal exports only. */

struct ARegion;
struct ARegionType;
struct bContext;
struct ColorManagedDisplaySettings;
struct ColorManagedViewSettings;
struct Editing;
struct MenuType;
struct rctf;
struct Scene;
struct ScrArea;
struct SeqRetimingKey;
struct SeqTimelineChannel;
struct SpaceSeq;
struct Strip;
struct StripElem;
struct View2D;
struct wmEvent;
struct wmKeyConfig;
struct wmOperator;
struct wmOperatorType;
struct wmGizmoGroupType;

namespace ed::asset {
struct AssetItemTree;
}

namespace seq {
enum class Side : int;
}

namespace ed::vse {

class SeqQuadsBatch;
class StripsDrawBatch;

struct SpaceSeq_Runtime : public NonCopyable {
  int rename_channel_index = 0;
  float timeline_clamp_custom_range = 0;

  SeqScopes scopes;

  std::shared_ptr<asset::AssetItemTree> assets_for_menu;

  SpaceSeq_Runtime() = default;
  ~SpaceSeq_Runtime();
};

struct SeqChannelDrawContext {
  const bContext *C;
  ScrArea *area;
  ARegion *region;
  ARegion *timeline_region;
  View2D *v2d;
  View2D *timeline_region_v2d;

  Scene *scene;
  Editing *ed;
  ListBaseT<Strip> *seqbase;               /* Displayed seqbase. */
  ListBaseT<SeqTimelineChannel> *channels; /* Displayed channels. */

  float draw_offset;
  float channel_height;
  float scale;
};

struct StripDrawContext {
  Strip *strip;
  const FCurve *curve = nullptr; /* Curve for overlay, if any (blend factor or volume). */

  /* Strip boundary in timeline space. Content start/end is clamped by left/right handle. */
  float content_start, content_end, bottom, top;
  float left_handle, right_handle; /* Position in frames. */
  float strip_content_top; /* Position in timeline space without content and text overlay. */
  float handle_width;      /* Width of strip handle in frames. */
  float strip_length;

  bool can_draw_text_overlay;
  bool can_draw_retiming_overlay;
  bool can_draw_strip_content;
  bool strip_is_too_small; /* Shorthand for (!can_draw_text_overlay && !can_draw_strip_content). */
  bool is_active_strip;
  bool is_single_image; /* Strip has single frame of content. */
  bool show_strip_color_tag;
  bool missing_data_block;
  bool missing_media;
  bool is_connected;
  bool is_muted;
  bool has_retiming;
};

struct TimelineDrawContext {
  const bContext *C;
  ARegion *region;
  Scene *scene;
  SpaceSeq *sseq;
  View2D *v2d;
  Editing *ed;
  ListBaseT<SeqTimelineChannel> *channels;
  GPUViewport *viewport;
  gpu::FrameBuffer *framebuffer_overlay;
  /** Width and height of pixel in timeline space, calculated from #view2d_pixel_size_get. */
  float pixelx, pixely;
  Map<SeqRetimingKey *, Strip *> retiming_selection;

  SeqQuadsBatch *quads;
};

/* `sequencer_timeline_draw.cc` */

/* Returns value in frames (view-space), 5px for large strips, 1/4 of the strip for smaller. */
float strip_handle_draw_size_get(const Scene *scene, const Strip *strip, float pixelx);
/* Retiming keys are not drawn on strips that are too small, so they can't be used either. */
bool strip_is_too_small_for_retiming(const Scene *scene, const View2D *v2d, const Strip *strip);
void draw_timeline_seq(const bContext *C, const ARegion *region);
void sequencer_scrubbing_region_draw(const bContext *C, ARegion *region);
void draw_timeline_seq_display(const bContext *C, ARegion *region);
void sequencer_blade_handlers_add(ARegion *region);
void sequencer_blade_tooltip_show(bContext *C);

void SEQUENCER_GGT_blade(wmGizmoGroupType *gzgt);

/* `sequencer_preview_draw.cc` */

/**
 * Draw callback for the sequencer preview region.
 *
 * It is supposed to be set as the draw function of the ARegionType corresponding to the preview
 * region.
 */
void sequencer_preview_region_draw(const bContext *C, ARegion *region);
void sequencer_special_update_set(Strip *strip);

/* UNUSED */
/* void seq_reset_imageofs(SpaceSeq *sseq); */

/**
 * Rendering using the GPU will change the current viewport/context.
 * This is why we need the \a region, to set back the render area.
 *
 * TODO: do not rely on such hack and just update the \a ibuf outside of
 * the UI drawing code.
 */
ImBuf *sequencer_ibuf_get(const bContext *C, int timeline_frame, const char *viewname);

/* `sequencer_thumbnails.cc` */

void draw_strip_thumbnails(const TimelineDrawContext &ctx,
                           StripsDrawBatch &strips_batch,
                           const Vector<StripDrawContext> &strips);

/* sequencer_channels_draw.cc */

void draw_channels(const bContext *C, ARegion *region);
void channel_draw_context_init(const bContext *C,
                               ARegion *region,
                               SeqChannelDrawContext *r_context);

/* `sequencer_edit.cc` */

void slip_modal_keymap(wmKeyConfig *keyconf);
VectorSet<Strip *> strip_effect_get_new_inputs(const Scene *scene,
                                               StripType effect_type,
                                               bool ignore_active = false);
bool effect_inputs_validate(int have_inputs, int num_inputs, ReportList *reports);

/* Operator helpers. */
bool sequencer_edit_poll(bContext *C);
bool sequencer_edit_with_channel_region_poll(bContext *C);
bool sequencer_editing_initialized_and_active(bContext *C);
/* UNUSED */
// bool sequencer_strip_poll( bContext *C);
bool sequencer_strip_editable_poll(bContext *C);
bool sequencer_strip_editable_and_selected_poll(bContext *C);
bool sequencer_strip_has_path_poll(bContext *C);
bool sequencer_view_has_preview_poll(bContext *C);
bool sequencer_view_preview_only_poll(const bContext *C);
bool sequencer_view_strips_poll(bContext *C);

/**
 * Returns all strips presented to the user. If the operation is done in preview, this is limited
 * to presented strips that can produce image output.
 */
VectorSet<Strip *> all_strips_from_context(bContext *C);

/** Temporary shim to query split & box blade property, where either the new #only_selected or
 * deprecated #ignore_selection may be used, to be removed in 6.0.  */
bool split_only_selected_get(wmOperator *op);
rctf box_blade_rect_get(wmOperator *op, const View2D *v2d);

/* Externals. */

extern const Span<EnumPropertyItem> sequencer_prop_effect_types;
extern const Span<EnumPropertyItem> prop_snap_side_types;
extern const Span<EnumPropertyItem> prop_split_side_types;

/* Operators. */

void SEQUENCER_OT_split(wmOperatorType *ot);
void SEQUENCER_OT_box_blade(wmOperatorType *ot);
void SEQUENCER_OT_slip(wmOperatorType *ot);
void SEQUENCER_OT_mute(wmOperatorType *ot);
void SEQUENCER_OT_unmute(wmOperatorType *ot);
void SEQUENCER_OT_lock(wmOperatorType *ot);
void SEQUENCER_OT_unlock(wmOperatorType *ot);
void SEQUENCER_OT_connect(wmOperatorType *ot);
void SEQUENCER_OT_disconnect(wmOperatorType *ot);
void SEQUENCER_OT_reload(wmOperatorType *ot);
void SEQUENCER_OT_refresh_all(wmOperatorType *ot);
void SEQUENCER_OT_reassign_inputs(wmOperatorType *ot);
void SEQUENCER_OT_swap_inputs(wmOperatorType *ot);
void SEQUENCER_OT_duplicate(wmOperatorType *ot);
void SEQUENCER_OT_delete(wmOperatorType *ot);
void SEQUENCER_OT_ripple_delete(wmOperatorType *ot);
void SEQUENCER_OT_ripple_trim(wmOperatorType *ot);
void SEQUENCER_OT_offset_clear(wmOperatorType *ot);
void SEQUENCER_OT_images_separate(wmOperatorType *ot);
void SEQUENCER_OT_meta_toggle(wmOperatorType *ot);
void SEQUENCER_OT_meta_make(wmOperatorType *ot);
void SEQUENCER_OT_meta_separate(wmOperatorType *ot);

void SEQUENCER_OT_gap_remove(wmOperatorType *ot);
void SEQUENCER_OT_gap_insert(wmOperatorType *ot);
void SEQUENCER_OT_snap(wmOperatorType *ot);

void SEQUENCER_OT_strip_jump(wmOperatorType *ot);
void SEQUENCER_OT_swap(wmOperatorType *ot);
void SEQUENCER_OT_swap_data(wmOperatorType *ot);
void SEQUENCER_OT_rendersize(wmOperatorType *ot);

void SEQUENCER_OT_change_effect_type(wmOperatorType *ot);
void SEQUENCER_OT_change_path(wmOperatorType *ot);
void SEQUENCER_OT_change_scene(wmOperatorType *ot);

void SEQUENCER_OT_copy(wmOperatorType *ot);
void SEQUENCER_OT_paste(wmOperatorType *ot);

void SEQUENCER_OT_rebuild_proxy(wmOperatorType *ot);
void SEQUENCER_OT_enable_proxies(wmOperatorType *ot);

void SEQUENCER_OT_export_subtitles(wmOperatorType *ot);

void SEQUENCER_OT_set_range_to_strips(wmOperatorType *ot);
void SEQUENCER_OT_strip_transform_clear(wmOperatorType *ot);
void SEQUENCER_OT_strip_transform_fit(wmOperatorType *ot);

void SEQUENCER_OT_strip_color_tag_set(wmOperatorType *ot);
void SEQUENCER_OT_cursor_set(wmOperatorType *ot);
void SEQUENCER_OT_scene_frame_range_update(wmOperatorType *ot);

/* `sequencer_select.cc` */

/**
 *  Returns real-valued box bounds of strip in view-space.
 *
 * \note Strips are slightly shorter than their containing channels:
 * their height starts at `STRIP_OFSBOTTOM` and ends at `STRIP_OFSTOP`.
 * For a strip's channel and frame extents (rather than the size),
 * see #seq::strip_int_bounds_get.
 */
rctf strip_bounds_get(const Scene *scene, const Strip *strip);

Strip *find_neighboring_strip(const Scene *scene, const Strip *test, const seq::Side lr, int sel);

void SEQUENCER_OT_select_all(wmOperatorType *ot);
void SEQUENCER_OT_select(wmOperatorType *ot);
void SEQUENCER_OT_select_handle(wmOperatorType *ot);
void SEQUENCER_OT_select_side_of_frame(wmOperatorType *ot);
void SEQUENCER_OT_select_more(wmOperatorType *ot);
void SEQUENCER_OT_select_less(wmOperatorType *ot);
void SEQUENCER_OT_select_linked(wmOperatorType *ot);
void SEQUENCER_OT_select_linked_pick(wmOperatorType *ot);
void SEQUENCER_OT_select_handles(wmOperatorType *ot);
void SEQUENCER_OT_select_side(wmOperatorType *ot);
void SEQUENCER_OT_select_box(wmOperatorType *ot);
void SEQUENCER_OT_select_lasso(wmOperatorType *ot);
void SEQUENCER_OT_select_circle(wmOperatorType *ot);
void SEQUENCER_OT_select_grouped(wmOperatorType *ot);
void SEQUENCER_OT_select_by_type(wmOperatorType *ot);

bool strip_point_image_isect(const Scene *scene, const Strip *strip, float point_view[2]);
void sequencer_select_do_updates(const bContext *C, Scene *scene);
/**
 * Returns the strip that intersects with the mouse cursor in the timeline, if applicable.
 *
 * This check is more robust than simply comparing the timeline frame and channel, since strips do
 * not take up the full height of their channels (see #STRIP_OFSBOTTOM, #STRIP_OFSTOP).
 * Does not consider padded handles.
 *
 * \param mval: Mouse cursor location in region-space.
 * \return `Strip` that intersects with the cursor, or `nullptr` if not found.
 */
Strip *strip_under_mouse_get(const Scene *scene, const View2D *v2d, const int mval[2]);

/* `sequencer_add.cc` */

void SEQUENCER_OT_scene_strip_add(wmOperatorType *ot);
void SEQUENCER_OT_scene_strip_add_new(wmOperatorType *ot);
void SEQUENCER_OT_movie_strip_add(wmOperatorType *ot);
void SEQUENCER_OT_movieclip_strip_add(wmOperatorType *ot);
void SEQUENCER_OT_mask_strip_add(wmOperatorType *ot);
void SEQUENCER_OT_sound_strip_add(wmOperatorType *ot);
void SEQUENCER_OT_image_strip_add(wmOperatorType *ot);
void SEQUENCER_OT_text_strip_add(wmOperatorType *ot);
void SEQUENCER_OT_effect_strip_add(wmOperatorType *ot);
void SEQUENCER_OT_add_scene_strip_from_scene_asset(wmOperatorType *ot);

void frame_filename_set(MutableCStr dst,
                        const char *filename_stripped,
                        const int frame,
                        const int numdigits,
                        const char *ext);

/* `sequencer_drag_drop.cc` */

void sequencer_dropboxes();

/* `sequencer_ops.cc` */

void sequencer_operatortypes();
void sequencer_keymap(wmKeyConfig *keyconf);

/* `sequencer_buttons.cc` */

void sequencer_buttons_register(ARegionType *art);

/* sequencer_modifier.cc */

void SEQUENCER_OT_strip_modifier_add(wmOperatorType *ot);
void SEQUENCER_OT_strip_modifier_remove(wmOperatorType *ot);
void SEQUENCER_OT_strip_modifier_move(wmOperatorType *ot);
void SEQUENCER_OT_strip_modifier_copy(wmOperatorType *ot);
void SEQUENCER_OT_strip_modifier_duplicate(wmOperatorType *ot);
void SEQUENCER_OT_strip_modifier_move_to_index(wmOperatorType *ot);
void SEQUENCER_OT_strip_modifier_set_active(wmOperatorType *ot);
void SEQUENCER_OT_strip_modifier_equalizer_redefine(wmOperatorType *ot);

/* `sequencer_view.cc` */

void SEQ_get_timeline_region_padding(const bContext *C, float *r_pad_top, float *r_pad_bottom);
void SEQ_add_timeline_region_padding(const bContext *C, rctf *view_box);

rctf SEQ_view_frame_fit(const SpaceSeq *sseq, const ARegion *region, rctf v2d_rect);

void SEQUENCER_OT_sample(wmOperatorType *ot);
void SEQUENCER_OT_view_all(wmOperatorType *ot);
void SEQUENCER_OT_view_frame(wmOperatorType *ot);
void SEQUENCER_OT_view_all_preview(wmOperatorType *ot);
void SEQUENCER_OT_view_zoom_ratio(wmOperatorType *ot);
void SEQUENCER_OT_view_selected(wmOperatorType *ot);
void SEQUENCER_OT_view_ghost_border(wmOperatorType *ot);

/* `sequencer_channels_edit.cc` */

void SEQUENCER_OT_rename_channel(wmOperatorType *ot);

/* `sequencer_preview.cc` */

void sequencer_preview_add_sound(const bContext *C, const Strip *strip);

/* `sequencer_retiming.cc` */
void SEQUENCER_OT_retiming_reset(wmOperatorType *ot);
void SEQUENCER_OT_retiming_show(wmOperatorType *ot);
void SEQUENCER_OT_retiming_key_add(wmOperatorType *ot);
void SEQUENCER_OT_retiming_freeze_frame_add(wmOperatorType *ot);
void SEQUENCER_OT_retiming_transition_add(wmOperatorType *ot);
void SEQUENCER_OT_retiming_key_delete(wmOperatorType *ot);
void SEQUENCER_OT_retiming_segment_speed_set(wmOperatorType *ot);
SeqRetimingKey *retiming_mouseover_key_get(const Scene *scene,
                                           const View2D *v2d,
                                           const int mval[2],
                                           Strip **r_strip);
bool is_mouse_over_retiming_keys_box(const Scene *scene,
                                     const Strip *strip,
                                     const View2D *v2d,
                                     const SpaceSeq *sseq,
                                     int mouse_co_region[2]);
SeqRetimingKey *try_to_realize_fake_keys(const Scene *scene,
                                         const View2D *v2d,
                                         Strip *strip,
                                         const int mval[2]);
wmOperatorStatus sequencer_retiming_key_select_exec(bContext *C,
                                                    wmOperator *op,
                                                    SeqRetimingKey *key,
                                                    const Strip *key_owner);
/* Select a key and all following keys. */
wmOperatorStatus sequencer_select_exec(bContext *C, wmOperator *op);
wmOperatorStatus sequencer_retiming_select_all_exec(bContext *C, wmOperator *op);
wmOperatorStatus sequencer_retiming_box_select_exec(bContext *C, wmOperator *op);

/* `sequencer_retiming_draw.cc` */
void sequencer_retiming_draw_segments(const TimelineDrawContext &ctx,
                                      const StripDrawContext &strip_ctx);
void sequencer_retiming_keys_draw(const TimelineDrawContext &ctx, Span<StripDrawContext> strips);
void sequencer_retiming_speed_labels_draw(const TimelineDrawContext &ctx,
                                          const StripDrawContext &strip_ctx);
rcti strip_retiming_keys_box_get(const Scene *scene, const View2D *v2d, const Strip *strip);
bool retiming_overlay_enabled(const SpaceSeq *sseq);

/* `sequencer_text_edit.cc` */
bool sequencer_text_editing_active_poll(bContext *C);

/**
 * Return the strip used for text editing.
 *
 * \note intended to be used with #sequencer_text_editing_cursor_region_xy_get,
 * where the functionality is split across two functions for the purpose
 * of detecting of IME text should be enabled but is currently isn't visible.
 */
const Strip *sequencer_text_editing_cursor_strip_get(const Scene *scene);
/**
 * Return the text cursor of the active text strip, in region pixels.
 *
 * \param strip: The result of #sequencer_text_editing_cursor_strip_get.
 *
 * \note This may return null even when \a strip is non-null:
 * - The current frame may be off the strip.
 * - The runtime may not be built until the strip renders.
 *
 * In both cases editing stays active and recovers.
 */
std::optional<int2> sequencer_text_editing_cursor_region_xy_get(const Scene *scene,
                                                                const ARegion *region,
                                                                const Strip *strip);

void SEQUENCER_OT_text_cursor_move(wmOperatorType *ot);
void SEQUENCER_OT_text_insert(wmOperatorType *ot);
void SEQUENCER_OT_text_delete(wmOperatorType *ot);
void SEQUENCER_OT_text_line_break(wmOperatorType *ot);
void SEQUENCER_OT_text_select_all(wmOperatorType *ot);
void SEQUENCER_OT_text_deselect_all(wmOperatorType *ot);
void SEQUENCER_OT_text_edit_mode_toggle(wmOperatorType *ot);
void SEQUENCER_OT_text_cursor_set(wmOperatorType *ot);
void SEQUENCER_OT_text_edit_copy(wmOperatorType *ot);
void SEQUENCER_OT_text_edit_paste(wmOperatorType *ot);
void SEQUENCER_OT_text_edit_cut(wmOperatorType *ot);
int2 strip_text_cursor_offset_to_position(const seq::TextVarsRuntime *runtime, int cursor_offset);
IndexRange strip_text_selection_range_get(const TextVars *data);

/* `sequencer_timeline_draw.cc` */
Vector<Strip *> sequencer_visible_strips_get(const bContext *C);
Vector<Strip *> sequencer_visible_strips_get(const Scene *scene, const View2D *v2d);

/* `sequencer_clipboard.cc` */
wmOperatorStatus sequencer_clipboard_copy_exec(bContext *C, wmOperator *op);
wmOperatorStatus sequencer_clipboard_paste_exec(bContext *C, wmOperator *op);
wmOperatorStatus sequencer_clipboard_paste_invoke(bContext *C,
                                                  wmOperator *op,
                                                  const wmEvent *event);

/* `sequencer_add_menu_scene_assets.cc` */
MenuType add_catalog_assets_menu_type();
MenuType add_unassigned_assets_menu_type();
MenuType add_scene_menu_type();

void sequencer_strip_modifier_add_asset_register();

}  // namespace ed::vse
}  // namespace blender
