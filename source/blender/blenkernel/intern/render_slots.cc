/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#include <atomic>
#include <fmt/format.h>

#include "BLI_fileops.hh"
#include "BLI_listbase.hh"
#include "BLI_path_utils.hh"
#include "BLI_string.hh"
#include "BLI_string_utf8.hh"
#include "BLI_string_utils.hh"

#include "BLT_translation.hh"

#include "CLG_log.h"

#include "DNA_image_types.h"
#include "DNA_scene_types.h"

#include "BKE_appdir.hh"
#include "BKE_global.hh"
#include "BKE_image.hh"
#include "BKE_image_format.hh"
#include "BKE_image_save.hh"
#include "BKE_render_slots.hh"
#include "BKE_scene_runtime.hh"

#include "RE_pipeline.h"

namespace blender {

static CLG_LogRef LOG = {"render.slots"};

/** \} */

static ListBaseT<RenderSlot> &slots_list(Scene *scene)
{
  return scene->runtime->render_slots.list;
}

static const ListBaseT<RenderSlot> &slots_list(const Scene *scene)
{
  return scene->runtime->render_slots.list;
}

static int slot_index(Scene *scene, const RenderSlot *slot)
{
  return BLI_findindex(&slots_list(scene), slot);
}

static RenderSlot *slot_find_flag(Scene *scene, const int flag)
{
  for (RenderSlot &slot : slots_list(scene)) {
    if (slot.flag & flag) {
      return &slot;
    }
  }
  return nullptr;
}

/* Last render slot, always first unless missing. */
static RenderSlot *slot_last_render(Scene *scene)
{
  RenderSlot *slot = slots_list(scene).first();
  return (slot && !(slot->flag & RENDER_SLOT_SNAPSHOT)) ? slot : nullptr;
}

/* -------------------------------------------------------------------- */
/** \name Cache Files
 * \{ */

static void slot_cache_filepath(const RenderSlot &slot, MutableCStr r_filepath)
{
  char filename[32];
  SNPRINTF(filename, "%d.exr", slot.cache_id);
  BLI_path_join(r_filepath, BKE_tempdir_session(), "render_slots", filename);
}

/* Unique in the session, as files of scenes that were freed may remain until undo. */
static int cache_id_new()
{
  static std::atomic<int> last_cache_id = 0;
  return ++last_cache_id;
}

/* Write the render result to a new cache file of the slot. */
static void slot_cache_write(RenderSlot &slot, const RenderResult &rr)
{
  /* Nothing to write for a render cancelled before it had pixels. */
  if (rr.rectx <= 0 || rr.recty <= 0 || (!rr.passes_allocated && !rr.layers.is_empty())) {
    return;
  }

  slot.cache_id = cache_id_new();

  char filepath[FILE_MAX];
  slot_cache_filepath(slot, filepath);
  BLI_file_ensure_parent_dir_exists(filepath);

  ImageFormatData format;
  BKE_image_format_init_for_render_cache(&format);
  const bool ok = BKE_image_render_write_exr(nullptr, &rr, filepath, &format, nullptr, nullptr);
  BKE_image_format_free(&format);
  if (!ok) {
    CLOG_WARN(&LOG, "Failed to write render slot cache \"%s\"", filepath);
    return;
  }

  slot.flag |= RENDER_SLOT_CACHED;
  slot.cache_frame = rr.framenr;
  slot.text = rr.text ? BLI_strdup(rr.text) : nullptr;
  slot.stamp_data = BKE_stamp_data_copy(rr.stamp_data);
}

/* Copy the cache file of the slot to a new cache file of another slot. */
static void slot_cache_copy(const RenderSlot &src, RenderSlot &dst)
{
  char src_filepath[FILE_MAX];
  slot_cache_filepath(src, src_filepath);

  dst.cache_id = cache_id_new();
  char dst_filepath[FILE_MAX];
  slot_cache_filepath(dst, dst_filepath);

  if (BLI_copy(src_filepath, dst_filepath) != 0) {
    CLOG_WARN(&LOG, "Failed to copy render slot cache \"%s\"", src_filepath);
    return;
  }

  dst.flag |= src.flag & RENDER_SLOT_CACHED;
  dst.cache_frame = src.cache_frame;
  dst.text = src.text ? BLI_strdup(src.text) : nullptr;
  dst.stamp_data = BKE_stamp_data_copy(src.stamp_data);
}

/* Read the header of the cache file of the slot, if not in memory already. Pixels are read on
 * demand by #BKE_render_slot_ensure_pass_buffer. */
static void slot_cache_read(RenderSlot &slot)
{
  if (slot.render || !(slot.flag & RENDER_SLOT_CACHED)) {
    return;
  }

  char filepath[FILE_MAX];
  slot_cache_filepath(slot, filepath);
  slot.render = RE_ReadRenderResultEXR(filepath, false);
  if (slot.render == nullptr) {
    CLOG_WARN(&LOG, "Failed to read render slot cache \"%s\"", filepath);
    return;
  }
  slot.render->framenr = slot.cache_frame;
  slot.render->text = slot.text ? BLI_strdup(slot.text) : nullptr;
  slot.render->stamp_data = BKE_stamp_data_copy(slot.stamp_data);
}

/* Free the render result of the slot, and delete its cache file. */
static void slot_free_data(RenderSlot &slot)
{
  if (slot.render) {
    RE_FreeRenderResult(slot.render);
    slot.render = nullptr;
  }

  if (slot.flag & RENDER_SLOT_CACHED) {
    char filepath[FILE_MAX];
    slot_cache_filepath(slot, filepath);
    BLI_delete(filepath, false, false);
    slot.flag &= ~RENDER_SLOT_CACHED;
  }

  MEM_SAFE_DELETE(slot.text);
  BKE_stamp_data_free(slot.stamp_data);
  slot.stamp_data = nullptr;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Slots
 * \{ */

bke::RenderSlots::~RenderSlots()
{
  for (RenderSlot &slot : this->list) {
    slot_free_data(slot);
  }
  this->list.free_no_destruct();
}

void bke::RenderSlots::swap(RenderSlots &other)
{
  std::swap(this->list, other.list);
  std::swap(this->active, other.active);
  this->active_in_renderer = other.active_in_renderer.exchange(this->active_in_renderer);
}

/* Add a last render slot, making the previous one the newest previous render. */
static RenderSlot *slot_still_add(Scene *scene)
{
  RenderSlot *slot = MEM_new<RenderSlot>("Render Slot");

  bke::RenderSlots &slots = scene->runtime->render_slots;
  if (!slots.list.is_empty()) {
    slots.active++;
  }
  BLI_addhead(&slots.list, slot);
  return slot;
}

static bool slot_has_flag(const Scene *scene, const int slot, const int flag)
{
  const RenderSlot *render_slot = static_cast<const RenderSlot *>(
      BLI_findlink(&slots_list(scene), slot));
  return render_slot && (render_slot->flag & flag);
}

/* Update after changing the active slot or which slot is in the renderer. */
static void slots_update_active_in_renderer(Scene *scene)
{
  bke::RenderSlots &slots = scene->runtime->render_slots;
  slots.active_in_renderer = slot_has_flag(scene, slots.active, RENDER_SLOT_IN_RENDERER);
}

void BKE_render_slot_unique_name(Scene *scene, RenderSlot *slot)
{
  BLI_uniquename(&slots_list(scene),
                 slot,
                 DATA_("Snapshot"),
                 '.',
                 offsetof(RenderSlot, name),
                 sizeof(slot->name));
}

/* Make the slot a snapshot, moving it after the other snapshots. It gets a unique name like
 * "Snapshot 3" if none is given. */
static void slot_make_snapshot(Scene *scene, RenderSlot *slot, const char *name)
{
  RenderSlot *active_slot = BKE_render_slot_get(scene, BKE_render_slot_active_index(scene));

  slot->flag |= RENDER_SLOT_SNAPSHOT;
  if (name && name[0]) {
    STRNCPY_UTF8(slot->name, name);
    BKE_render_slot_unique_name(scene, slot);
  }
  else {
    for (int number = 1;; number++) {
      char unique_name[sizeof(slot->name)];
      SNPRINTF_UTF8(unique_name, "%s %d", DATA_("Snapshot"), number);
      if (!BLI_findstring(&slots_list(scene), unique_name, offsetof(RenderSlot, name))) {
        STRNCPY_UTF8(slot->name, unique_name);
        break;
      }
    }
  }

  BLI_remlink(&slots_list(scene), slot);
  BLI_addtail(&slots_list(scene), slot);

  scene->runtime->render_slots.active = slot_index(scene, active_slot);
}

/* Add a snapshot slot after the other snapshots. */
static RenderSlot *slot_snapshot_add(Scene *scene, const char *name)
{
  RenderSlot *slot = MEM_new<RenderSlot>("Render Slot");
  BLI_addtail(&slots_list(scene), slot);
  slot_make_snapshot(scene, slot, name);
  return slot;
}

/* Name of a previous render slot, for example "Previous Render 2", or "Previous 2" if short.
 * Numbered only when keeping more than one. */
static std::string slot_previous_name(const Scene *scene, const int number, const bool short_name)
{
  const char *name = short_name ? DATA_("Previous") : DATA_("Previous Render");
  if (scene->render_keep_previous <= 1) {
    return name;
  }
  return fmt::format("{} {}", name, number);
}

/* Name the last and previous render slots. */
static void slots_update_names(Scene *scene)
{
  int index = 0;
  for (RenderSlot &slot : slots_list(scene)) {
    if (slot.flag & RENDER_SLOT_SNAPSHOT) {
      continue;
    }

    if (index == 0) {
      STRNCPY_UTF8(slot.name, DATA_("Last Render"));
    }
    else {
      STRNCPY_UTF8(slot.name, slot_previous_name(scene, index, false).c_str());
    }
    index++;
  }

  /* Keep snapshot names unique, as they are used as enum identifiers. */
  for (RenderSlot &slot : slots_list(scene)) {
    if (slot.flag & RENDER_SLOT_SNAPSHOT) {
      BKE_render_slot_unique_name(scene, &slot);
    }
  }
}

void BKE_render_slots_ensure(Scene *scene)
{
  RenderSlot *last_render = slot_last_render(scene);
  if (last_render == nullptr) {
    last_render = slot_still_add(scene);
  }

  /* Show a render result that the renderer may have from before, or that is rendered next, when
   * no other slot holds the renderer's result. */
  if (!(last_render->flag & RENDER_SLOT_CACHED) &&
      slot_find_flag(scene, RENDER_SLOT_IN_RENDERER) == nullptr)
  {
    last_render->flag |= RENDER_SLOT_IN_RENDERER;
  }

  slots_update_names(scene);
  slots_update_active_in_renderer(scene);
}

int BKE_render_slots_num(const Scene *scene)
{
  return slots_list(scene).count();
}

RenderSlot *BKE_render_slot_get(Scene *scene, const int slot)
{
  return static_cast<RenderSlot *>(BLI_findlink(&slots_list(scene), slot));
}

int BKE_render_slot_active_index(const Scene *scene)
{
  return scene->runtime->render_slots.active;
}

void BKE_render_slot_set_active(Scene *scene, const int slot)
{
  scene->runtime->render_slots.active = slot;

  /* Only the displayed cached slot is in memory. */
  for (const auto [index, render_slot] : slots_list(scene).enumerate()) {
    if (!(render_slot.flag & RENDER_SLOT_CACHED)) {
      continue;
    }
    if (index == slot) {
      slot_cache_read(render_slot);
    }
    else if (render_slot.render) {
      RE_FreeRenderResult(render_slot.render);
      render_slot.render = nullptr;
    }
  }

  slots_update_active_in_renderer(scene);

  /* Composited frames may have used another slot. */
  scene->runtime->compositor.cache.clear_frames();
}

void BKE_render_slot_ensure_pass_buffer(Scene *scene, const int slot, ImBuf **ibuf)
{
  RenderSlot *render_slot = BKE_render_slot_get(scene, slot);
  if (render_slot == nullptr || render_slot->render == nullptr ||
      !(render_slot->flag & RENDER_SLOT_CACHED))
  {
    return;
  }

  std::scoped_lock lock(scene->runtime->render_slots.read_pass_buffer_mutex);
  if (ibuf && *ibuf) {
    return;
  }

  char filepath[FILE_MAX];
  slot_cache_filepath(*render_slot, filepath);
  RE_ReadRenderResultEXRPass(filepath, render_slot->render, ibuf);
}

std::string BKE_render_slot_short_name(Scene *scene, const int slot)
{
  const RenderSlot *render_slot = BKE_render_slot_get(scene, slot);
  if (render_slot == nullptr) {
    return "";
  }

  /* Number of the previous render, counting the last render as 0. */
  int number = 0;
  for (const RenderSlot &other : slots_list(scene)) {
    if (&other == render_slot) {
      break;
    }
    if (!(other.flag & RENDER_SLOT_SNAPSHOT)) {
      number++;
    }
  }

  const bool is_previous = number > 0 && !(render_slot->flag & RENDER_SLOT_SNAPSHOT);
  return is_previous ? slot_previous_name(scene, number, true) : render_slot->name;
}

bool BKE_render_slot_in_renderer(const Scene *scene, const int slot)
{
  return slot_has_flag(scene, slot, RENDER_SLOT_IN_RENDERER);
}

bool BKE_render_slot_active_in_renderer(const Scene *scene)
{
  return scene->runtime->render_slots.active_in_renderer;
}

bool BKE_render_slot_has_result(Scene *scene, const int slot)
{
  return BKE_render_slot_status(scene, slot).quality == RenderSlotStatus::Quality::Final;
}

RenderSlotStatus BKE_render_slot_status(Scene *scene, const int slot)
{
  RenderSlotStatus status;
  const RenderSlot *render_slot = BKE_render_slot_get(scene, slot);
  if (render_slot == nullptr) {
    return status;
  }

  status.is_last_slot = render_slot->flag & RENDER_SLOT_IN_RENDERER;
  status.quality = RenderSlotStatus::Quality::NotRendered;

  /* Cached slots are read from their file only while displayed. */
  if (render_slot->flag & RENDER_SLOT_CACHED) {
    status.quality = RenderSlotStatus::Quality::Final;
    status.frame = render_slot->cache_frame;
    return status;
  }

  if (status.is_last_slot) {
    Render *re = RE_GetSceneRender(scene);
    if (const RenderResult *rr = RE_AcquireResultRead(re)) {
      status.quality = RenderSlotStatus::Quality::Final;
      status.frame = rr->framenr;
    }
    RE_ReleaseResult(re);
    return status;
  }

  if (render_slot->render) {
    status.quality = RenderSlotStatus::Quality::Final;
    status.frame = render_slot->render->framenr;
  }
  return status;
}

/* Remove a slot. Its render result is removed from the renderer if it is in there. */
static void slot_remove(Scene *scene, RenderSlot *slot)
{
  RenderSlot *active_slot = BKE_render_slot_get(scene, BKE_render_slot_active_index(scene));

  if (slot->flag & RENDER_SLOT_IN_RENDERER) {
    RE_ClearResult(RE_GetSceneRender(scene));
  }

  /* Display the next older slot, or else the newer one. */
  if (slot == active_slot) {
    active_slot = slot->next ? slot->next : slot->prev;
  }

  BLI_remlink(&slots_list(scene), slot);
  slot_free_data(*slot);
  MEM_delete(slot);

  BKE_render_slots_ensure(scene);
  if (active_slot == nullptr) {
    active_slot = slot_last_render(scene);
  }
  BKE_render_slot_set_active(scene, slot_index(scene, active_slot));
}

/* Remove previous render slots beyond the number to keep. */
static void slots_prune(Scene *scene)
{
  int num_previous = -1;
  for (RenderSlot *slot = slots_list(scene).first(), *next; slot; slot = next) {
    next = slot->next;
    if (slot->flag & RENDER_SLOT_SNAPSHOT) {
      continue;
    }
    if (num_previous++ < scene->render_keep_previous) {
      continue;
    }
    slot_remove(scene, slot);
  }
}

/* Slot to render a still into: an empty displayed snapshot, an empty last render slot like the one
 * of a newly loaded file, or else a new last render slot. */
static RenderSlot *slot_for_still_render(Scene *scene)
{
  const int active_index = BKE_render_slot_active_index(scene);
  RenderSlot *active = BKE_render_slot_get(scene, active_index);
  if (active && (active->flag & RENDER_SLOT_SNAPSHOT) &&
      !BKE_render_slot_has_result(scene, active_index))
  {
    return active;
  }

  RenderSlot *last_render = slot_last_render(scene);
  if (!BKE_render_slot_has_result(scene, slot_index(scene, last_render))) {
    return last_render;
  }

  return slot_still_add(scene);
}

void BKE_render_slots_begin_render(Scene *scene)
{
  BKE_render_slots_ensure(scene);

  Render *re = RE_GetSceneRender(scene);
  RenderSlot *last_slot = slot_find_flag(scene, RENDER_SLOT_IN_RENDERER);

  /* Move the last render out of the renderer into a cache file. The new render replaces it in the
   * renderer.
   *
   * TODO: The file is written on the main thread, delaying the start of the render. */
  if (last_slot) {
    const bool keep = (last_slot->flag & RENDER_SLOT_SNAPSHOT) || scene->render_keep_previous > 0;
    const RenderResult *rr = RE_AcquireResultRead(re);
    if (rr && keep) {
      slot_cache_write(*last_slot, *rr);
    }
    RE_ReleaseResult(re);
    last_slot->flag &= ~RENDER_SLOT_IN_RENDERER;
  }

  RenderSlot *target_slot = slot_for_still_render(scene);
  target_slot->flag |= RENDER_SLOT_IN_RENDERER;
  BKE_render_slot_set_active(scene, slot_index(scene, target_slot));

  slots_prune(scene);
  slots_update_names(scene);
}

void BKE_render_slots_keep_previous_update(Scene *scene)
{
  BKE_render_slots_ensure(scene);
  slots_prune(scene);
  slots_update_names(scene);
}

bool BKE_render_slot_can_snapshot(Scene *scene, const int slot)
{
  const RenderSlot *render_slot = BKE_render_slot_get(scene, slot);
  if (render_slot == nullptr || (render_slot->flag & RENDER_SLOT_SNAPSHOT)) {
    return false;
  }

  /* Not while rendering into it. */
  if ((render_slot->flag & RENDER_SLOT_IN_RENDERER) && G.is_rendering) {
    return false;
  }

  return BKE_render_slot_has_result(scene, slot);
}

bool BKE_render_slot_snapshot(Scene *scene, const int slot)
{
  if (!BKE_render_slot_can_snapshot(scene, slot)) {
    return false;
  }

  /* A previous render becomes the snapshot. */
  RenderSlot &render_slot = *BKE_render_slot_get(scene, slot);
  if (&render_slot != slot_last_render(scene)) {
    slot_make_snapshot(scene, &render_slot, nullptr);
    slots_update_names(scene);
    return true;
  }

  /* The last render is always kept, so copy its render from the renderer or the cache file. */
  RenderSlot *snapshot = slot_snapshot_add(scene, nullptr);
  if (render_slot.flag & RENDER_SLOT_IN_RENDERER) {
    Render *re = RE_GetSceneRender(scene);
    if (const RenderResult *rr = RE_AcquireResultRead(re)) {
      slot_cache_write(*snapshot, *rr);
    }
    RE_ReleaseResult(re);
  }
  else if (render_slot.flag & RENDER_SLOT_CACHED) {
    slot_cache_copy(render_slot, *snapshot);
  }

  if (!(snapshot->flag & RENDER_SLOT_CACHED)) {
    slot_remove(scene, snapshot);
    return false;
  }
  return true;
}

RenderSlot *BKE_render_slot_new_snapshot(Scene *scene, const char *name)
{
  BKE_render_slots_ensure(scene);
  return slot_snapshot_add(scene, name);
}

bool BKE_render_slot_remove(Scene *scene, const int slot)
{
  RenderSlot *render_slot = BKE_render_slot_get(scene, slot);
  if (render_slot == nullptr || render_slot == slot_last_render(scene)) {
    return false;
  }

  /* Don't remove the slot while rendering into it. */
  if ((render_slot->flag & RENDER_SLOT_IN_RENDERER) && G.is_rendering) {
    return false;
  }

  slot_remove(scene, render_slot);
  return true;
}

bool BKE_render_slot_clear(Scene *scene, const int slot)
{
  RenderSlot *render_slot = BKE_render_slot_get(scene, slot);
  if (render_slot == nullptr) {
    return false;
  }

  if (render_slot->flag & RENDER_SLOT_IN_RENDERER) {
    if (G.is_rendering) {
      return false;
    }
    Render *re = RE_GetSceneRender(scene);
    if (!re) {
      return false;
    }
    RE_ClearResult(re);
    return true;
  }

  slot_free_data(*render_slot);
  BKE_render_slots_ensure(scene);
  return true;
}

/** \} */

}  // namespace blender
