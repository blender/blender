/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup bke
 *
 * Render slots of a scene, shown in the Render Viewer: the last render, previous renders from new
 * to old, then snapshots from old to new. They are runtime data, see #bke::RenderSlots.
 *
 * The renderer holds the result of the last render. Other still renders are cached in files in
 * the session temporary directory, and read while displayed.
 */

#include <cstdint>
#include <string>

namespace blender {

struct ImBuf;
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
    /** Computed interactively, at #preview_percentage resolution if not 0. */
    Preview,
    /** Render in progress. */
    Rendering,
    /** The render slot is empty. */
    NotRendered,
  };

  Quality quality = Quality::None;
  /** The render slot is in the renderer, as it was rendered last. */
  bool is_last_slot = false;
  int preview_percentage = 0;
  int frame = 0;
};

/** Add the last render slot if missing. */
void BKE_render_slots_ensure(Scene *scene);
int BKE_render_slots_num(const Scene *scene);

RenderSlot *BKE_render_slot_get(Scene *scene, int slot);
/** Name of \a slot for compact labels, for example "Previous 2" for "Previous Render 2". */
std::string BKE_render_slot_short_name(Scene *scene, int slot);

/** Displayed render slot. */
int BKE_render_slot_active_index(const Scene *scene);
/** Make a slot active, loading its layer and passes structs from the cache on disk. */
void BKE_render_slot_set_active(Scene *scene, int slot);
/** Read image buffer for #RenderPass.ibuf or #RenderView.ibuf that \a ibuf points to. */
void BKE_render_slot_ensure_pass_buffer(Scene *scene, int slot, ImBuf **ibuf);

/** Test if the renderer holds the result of \a slot, as it was rendered last. */
bool BKE_render_slot_in_renderer(const Scene *scene, int slot);
/** Test if the renderer holds the result of the active slot. */
bool BKE_render_slot_active_in_renderer(const Scene *scene);
/** Test if \a slot has a render result: in the renderer, in memory or in a cache file. */
bool BKE_render_slot_has_result(Scene *scene, int slot);
/**
 * Status of the render result of \a slot: #Final or #NotRendered. Renders in progress and
 * interactive compositing are up to the caller.
 */
RenderSlotStatus BKE_render_slot_status(Scene *scene, int slot);

/**
 * Call before rendering, to render into a new slot and display it. The last render is
 * moved out of the renderer into a cache file, unless it is not kept. Usually the file
 * was already written in the background after the render.
 */
void BKE_render_slots_begin_render(Scene *scene);
/**
 * Call after rendering. If the slot is kept, the render is written to a cache file in the
 * background, ready for the next render.
 */
void BKE_render_slots_end_render(Scene *scene);
/** Wait for cache files being written in the background, before exit. */
void BKE_render_slots_exit();

/** Remove previous render slots beyond the number to keep, after changing it. */
void BKE_render_slots_keep_previous_update(Scene *scene);

/** Test if \a slot is a last or previous render with a result, to save as snapshot. */
bool BKE_render_slot_can_snapshot(Scene *scene, int slot);
/**
 * Save the render of the last or a previous render slot as snapshot.
 */
bool BKE_render_slot_snapshot(Scene *scene, int slot);
/**
 * Add an empty snapshot slot, for Python API compatibility but not exposed in the UI.
 * Rendering while it is displayed renders into it.
 */
RenderSlot *BKE_render_slot_new_snapshot(Scene *scene, const char *name);
/** Make the slot name non-empty and unique, as it is used as RNA enum identifier. */
void BKE_render_slot_unique_name(Scene *scene, RenderSlot *slot);
/** Remove a previous render or snapshot slot and its cache file. */
bool BKE_render_slot_remove(Scene *scene, int slot);
/** Clear the render result of a slot, keeping the slot. */
bool BKE_render_slot_clear(Scene *scene, int slot);

}  // namespace blender
