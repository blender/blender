/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup bke
 *
 * Render slots of a scene, shown in the Render Viewer: the last render, previous renders from new
 * to old, snapshots in user defined order, then the animation slot. They are runtime data, see
 * #bke::RenderSlots.
 *
 * The renderer holds the result of the last render. Other still renders are cached in files in
 * the session temporary directory, and read while displayed. The animation slot shows the render
 * output files of the current frame.
 */

#include <cstdint>
#include <optional>
#include <string>

namespace blender {

struct ImBuf;
struct ImageUser;
struct RenderResult;
struct RenderSlot;
struct Render;
struct Scene;

/** Status of the render in a render slot, or shown in a Render Viewer. */
struct RenderSlotStatus {
  enum class Quality : int8_t {
    /** No render slot. */
    None,
    /** Final render. */
    Final,
    /** Final render read from a file. */
    Cache,
    /** Computed interactively, at #preview_percentage resolution if not 0. */
    Preview,
    /** Render in progress. */
    Rendering,
    /** The render slot is empty, or the animation slot has no file for the frame. */
    NotRendered,
  };

  Quality quality = Quality::None;
  /** The render slot is in the renderer, as it was rendered last. */
  bool is_last_slot = false;
  int preview_percentage = 0;
  int frame = 0;
};

/** What a render slot shows at a frame. */
enum class RenderSlotSource : int8_t {
  /** The render result of the slot: in the renderer, in memory or in a cache file. */
  Result,
  /** Render output file of an animation render. */
  OutputFile,
  /** Nothing, if the animation slot has no file for the frame. */
  None,
};

/** Add the last render slot, empty previous render slots and the animation slot if missing. */
void BKE_render_slots_ensure(Scene *scene);
int BKE_render_slots_num(const Scene *scene);

RenderSlot *BKE_render_slot_get(Scene *scene, int slot);
/** Name of \a slot for compact labels, for example "Previous 2" for "Previous Render 2". */
std::string BKE_render_slot_short_name(Scene *scene, int slot);

/** Displayed render slot. */
int BKE_render_slot_active_index(const Scene *scene);
/** Make a slot active, loading its layer and passes structs from the cache on disk. */
void BKE_render_slot_set_active(Scene *scene, int slot);
/** Display the animation slot. */
void BKE_render_slot_set_active_animation(Scene *scene);
/** Read image buffer for #RenderPass.ibuf or #RenderView.ibuf that \a ibuf points to. */
void BKE_render_slot_ensure_pass_buffer(Scene *scene, int slot, ImBuf **ibuf);

/** Test if the slot is the animation output slot. */
bool BKE_render_slot_is_animation(const Scene *scene, int slot);
/** Test if the renderer holds the result of \a slot, as it was rendered last. */
bool BKE_render_slot_in_renderer(const Scene *scene, int slot);
/** Test if the renderer holds the result of the active slot. */
bool BKE_render_slot_active_in_renderer(const Scene *scene);
/**
 * Test if \a slot has a render result: in the renderer, in memory or in a cache file. For the
 * animation slot, test if there are output files on disk.
 */
bool BKE_render_slot_has_result(Scene *scene, int slot);
/** Where the render shown by the slot came from. */
RenderSlotSource BKE_render_slot_source(Scene *scene,
                                        int slot,
                                        int frame,
                                        const ImageUser *iuser = nullptr,
                                        std::string *r_filepath = nullptr);
/** Status of what \a slot shows at \a frame, see #BKE_render_slot_source. */
RenderSlotStatus BKE_render_slot_status(Scene *scene,
                                        int slot,
                                        int frame,
                                        const ImageUser *iuser = nullptr);

/** Refresh animation slot images when scene settings change the output path. */
void BKE_render_slots_animation_output_tag_update(Scene *scene);
/** Re-read animation slot images after animation rendering completes. */
void BKE_render_slots_animation_output_reload(Scene *scene);

/** Frames rendered by an animation render. */
struct RenderSlotAnimationRange {
  int frame_start = 0;
  int frame_end = 0;
  /** Movie files are named after the preview range. */
  bool is_preview = false;
};

/**
 * Call before rendering, to render into a new still slot that is displayed, also for an animation
 * render. The last render is moved out of the renderer into a cache file, unless it is not kept.
 * Usually the file was already written in the background after the render.
 * \param animation: Frames of an animation render, none for a still render.
 */
void BKE_render_slots_begin_render(Scene *scene,
                                   const std::optional<RenderSlotAnimationRange> &animation);
/**
 * Call after rendering. After a completed animation render, the animation slot is displayed.
 * If the slot is kept, the render is written to a cache file in the background, ready for
 * the next render.
 */
void BKE_render_slots_end_render(Scene *scene, bool completed);
/** Wait for cache files being written in the background, before exit. */
void BKE_render_slots_exit();

/** Add or remove previous render slots to match the number to keep, after changing it. */
void BKE_render_slots_keep_previous_update(Scene *scene);

/** Test if \a slot is a last or previous render with a result, to save as snapshot. */
bool BKE_render_slot_can_snapshot(Scene *scene, int slot);
/**
 * Save the render of the last or a previous render slot as snapshot, and display the snapshot. The
 * render stays in its slot too, with the cache file shared. Returns the snapshot slot, or null on
 * failure.
 */
const RenderSlot *BKE_render_slot_snapshot(Scene *scene, int slot);
/** Move the snapshot at index \a from to index \a to, which must be a snapshot too. */
bool BKE_render_slot_move_snapshot(Scene *scene, int from, int to);
/**
 * Add an empty snapshot slot, for Python API compatibility but not exposed in the UI.
 * Rendering while it is displayed renders into it.
 */
RenderSlot *BKE_render_slot_new_snapshot(Scene *scene, const char *name);
/** Make the slot name non-empty and unique, as it is used as RNA enum identifier. */
void BKE_render_slot_unique_name(Scene *scene, RenderSlot *slot);
/** Test if \a slot is a snapshot, or a previous render with a result. */
bool BKE_render_slot_can_remove(Scene *scene, int slot);
/** Remove a snapshot slot, or clear a previous render slot, including the cache file. */
bool BKE_render_slot_remove(Scene *scene, int slot);
/** Clear the render result of a slot, keeping the slot. */
bool BKE_render_slot_clear(Scene *scene, int slot);

}  // namespace blender
