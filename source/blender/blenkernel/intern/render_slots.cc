/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <fmt/format.h>
#include <mutex>

#ifndef WIN32
#  include <dirent.h>
#else
#  include "BLI_winstuff.hh"
#endif

#include "MEM_guardedalloc.h"

#include "BLI_bit_vector.hh"
#include "BLI_fileops.hh"
#include "BLI_listbase.hh"
#include "BLI_memory_utils.hh"
#include "BLI_path_utils.hh"
#include "BLI_string.hh"
#include "BLI_string_utf8.hh"
#include "BLI_string_utils.hh"
#include "BLI_task_c.hh"
#include "BLI_threads.hh"
#include "BLI_time.hh"

#include "BLT_translation.hh"

#include "CLG_log.h"

#include "DNA_image_types.h"
#include "DNA_scene_types.h"
#include "DNA_userdef_types.h"

#include "BKE_appdir.hh"
#include "BKE_blender_project.hh"
#include "BKE_global.hh"
#include "BKE_image.hh"
#include "BKE_image_format.hh"
#include "BKE_image_metadata.hh"
#include "BKE_image_render.hh"
#include "BKE_image_save.hh"
#include "BKE_render_slots.hh"
#include "BKE_scene.hh"
#include "BKE_scene_runtime.hh"

#include "MOV_write.hh"

#include "RE_pipeline.h"

#include "image_intern.hh"

namespace blender {

static CLG_LogRef LOG = {"render.slots"};

/** \} */

/* Animation output slot settings. */
struct bke::RenderSlotOutputSettings : NonCopyable {
  struct View {
    std::string name;
    std::string filepath;
    BitVector<> checked;
    BitVector<> exists;
  };

  /* Showing output of an animation render, or detected files on disk after opening blend file? */
  bool is_from_render = false;
  bool is_movie = false;
  bool is_scene_linear = false;
  bool is_multilayer = false;
  int sfra = 0;
  int efra = 0;
  int frame_step = 1;
  /* Views are written to individual files, read through one image. */
  bool views_in_individual_files = false;
  /* Empty if the render writes no files or the output path is invalid. */
  Vector<View> views;
  /* Any of the files exists on disk, looked up on demand. */
  std::optional<bool> any_file_exists;
  /* Scene frame when #any_file_exists was looked up. */
  int any_file_exists_frame = 0;
  /* Runtime image datablock to read files of all views through. */
  Image *image = nullptr;

  ~RenderSlotOutputSettings()
  {
    if (this->image) {
      BKE_image_free_runtime(this->image);
    }
  }
};

namespace bke {

struct RenderSlotCacheWrite {
  int cache_id = 0;
  /* Path of the cache file, the temporary directory is not thread-safe to query. */
  std::string filepath;
  /* #RenderResult::layers_version of the written result. */
  uint64_t layers_version = 0;
  /* Copy sharing the pixels of the original render result. */
  RenderResult *rr = nullptr;

  std::mutex mutex;
  std::condition_variable done_condition;
  bool done = false;
  bool ok = false;
  /* The file is not needed anymore, delete it once written. */
  bool discarded = false;
};

}  // namespace bke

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
  return (slot && !(slot->flag & (RENDER_SLOT_ANIMATION | RENDER_SLOT_SNAPSHOT))) ? slot : nullptr;
}

/* -------------------------------------------------------------------- */
/** \name Cache Files
 * \{ */

static void cache_filepath(const int cache_id, MutableCStr r_filepath)
{
  char filename[32];
  SNPRINTF(filename, "%d.exr", cache_id);
  BLI_path_join(r_filepath, BKE_tempdir_session(), "render_slots", filename);
}

static void slot_cache_filepath(const RenderSlot &slot, MutableCStr r_filepath)
{
  cache_filepath(slot.cache_id, r_filepath);
}

/* Unique in the session, as files of scenes that were freed may remain until undo. */
static int cache_id_new()
{
  static std::atomic<int> last_cache_id = 0;
  return ++last_cache_id;
}

/* Nothing to write for a render cancelled before it had pixels. */
static bool result_has_pixels(const RenderResult &rr)
{
  return rr.rectx > 0 && rr.recty > 0 && (rr.passes_allocated || rr.layers.is_empty());
}

/* Write the render result to a cache file. Thread-safe. */
static bool cache_write(const char *filepath, const RenderResult &rr)
{
  BLI_file_ensure_parent_dir_exists(filepath);

  ImageFormatData format;
  BKE_image_format_init_for_render_cache(&format);
  const bool ok = BKE_image_render_write_exr(nullptr, &rr, filepath, &format, nullptr, nullptr);
  BKE_image_format_free(&format);
  if (!ok) {
    CLOG_WARN(&LOG, "Failed to write render slot cache \"%s\"", filepath);
  }
  return ok;
}

static void cache_delete(const int cache_id)
{
  char filepath[FILE_MAX];
  cache_filepath(cache_id, filepath);
  BLI_delete(filepath, false, false);
}

/* Test if a slot or the renderer uses the cache file. A snapshot shares the file of the render it
 * was made from. */
static bool cache_is_used(const bke::RenderSlots &slots, const int cache_id)
{
  if (slots.renderer_cache_write && slots.renderer_cache_write->cache_id == cache_id) {
    return true;
  }
  for (const RenderSlot &slot : slots.list) {
    if ((slot.flag & RENDER_SLOT_CACHED) && slot.cache_id == cache_id) {
      return true;
    }
  }
  return false;
}

/* Make the cache file the slot's, with the render result written to it. */
static void slot_cache_set(RenderSlot &slot, const int cache_id, const RenderResult &rr)
{
  slot.cache_id = cache_id;
  slot.flag |= RENDER_SLOT_CACHED;
  slot.cache_frame = rr.framenr;
  slot.text = rr.text ? BLI_strdup(rr.text) : nullptr;
  slot.stamp_data = BKE_stamp_data_copy(rr.stamp_data);
}

/* Write the render result to a new cache file of the slot. */
static void slot_cache_write(RenderSlot &slot, const RenderResult &rr)
{
  if (!result_has_pixels(rr)) {
    return;
  }

  const int cache_id = cache_id_new();
  char filepath[FILE_MAX];
  cache_filepath(cache_id, filepath);
  if (cache_write(filepath, rr)) {
    slot_cache_set(slot, cache_id, rr);
  }
}

/* Share the cache file of the slot with another slot. */
static void slot_cache_share(const RenderSlot &src, RenderSlot &dst)
{
  dst.cache_id = src.cache_id;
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

/* Free the render result of the slot, and delete its cache file if no other slot shares it. */
static void slot_free_data(const bke::RenderSlots &slots, RenderSlot &slot)
{
  if (slot.render) {
    RE_FreeRenderResult(slot.render);
    slot.render = nullptr;
  }

  if (slot.flag & RENDER_SLOT_CACHED) {
    slot.flag &= ~RENDER_SLOT_CACHED;
    if (!cache_is_used(slots, slot.cache_id)) {
      cache_delete(slot.cache_id);
    }
  }

  MEM_SAFE_DELETE(slot.text);
  BKE_stamp_data_free(slot.stamp_data);
  slot.stamp_data = nullptr;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Background Cache Writes
 *
 * After rendering, the renderer's result of a kept slot is written in the background, so the next
 * render can move it out of the renderer without writing it.
 * \{ */

using CacheWritePtr = std::shared_ptr<bke::RenderSlotCacheWrite>;

static TaskPool *cache_write_pool = nullptr;
/* Skip writes that did not start yet, on exit. */
static std::atomic<bool> cache_write_cancel = false;

static void cache_write_task(TaskPool * /*pool*/, void *task_data)
{
  bke::RenderSlotCacheWrite &write = **static_cast<CacheWritePtr *>(task_data);

  bool discarded;
  {
    std::scoped_lock lock(write.mutex);
    discarded = write.discarded;
  }

  const bool ok = !discarded && !cache_write_cancel &&
                  cache_write(write.filepath.c_str(), *write.rr);
  RE_FreeRenderResult(write.rr);
  write.rr = nullptr;

  std::scoped_lock lock(write.mutex);
  write.done = true;
  write.ok = ok;
  if (write.discarded && ok) {
    BLI_delete(write.filepath.c_str(), false, false);
  }
  write.done_condition.notify_all();
}

static void cache_write_task_free(TaskPool * /*pool*/, void *task_data)
{
  MEM_delete(static_cast<CacheWritePtr *>(task_data));
}

/* Wait for the background write, returning whether the file was written. */
static bool cache_write_wait(bke::RenderSlotCacheWrite &write)
{
  std::unique_lock lock(write.mutex);
  write.done_condition.wait(lock, [&]() { return write.done; });
  return write.ok;
}

/* Discard the background write. Its file is deleted, now or once written, unless a snapshot
 * shares it. */
static void cache_write_discard(bke::RenderSlots &slots)
{
  const CacheWritePtr write = std::move(slots.renderer_cache_write);
  if (!write || cache_is_used(slots, write->cache_id)) {
    return;
  }

  std::scoped_lock lock(write->mutex);
  write->discarded = true;
  if (write->done && write->ok) {
    BLI_delete(write->filepath.c_str(), false, false);
  }
}

void BKE_render_slots_exit()
{
  cache_write_cancel = true;
  if (cache_write_pool == nullptr) {
    return;
  }
  BLI_task_pool_work_and_wait(cache_write_pool);
  BLI_task_pool_free(cache_write_pool);
  cache_write_pool = nullptr;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Slots
 * \{ */

bke::RenderSlots::RenderSlots() = default;

bke::RenderSlots::~RenderSlots()
{
  cache_write_discard(*this);
  for (RenderSlot &slot : this->list) {
    slot_free_data(*this, slot);
  }
  this->list.free_no_destruct();
}

void bke::RenderSlots::swap(RenderSlots &other)
{
  std::swap(this->list, other.list);
  std::swap(this->active, other.active);
  this->active_in_renderer = other.active_in_renderer.exchange(this->active_in_renderer);
  std::swap(this->renderer_cache_write, other.renderer_cache_write);
  std::swap(this->output_settings, other.output_settings);
  std::swap(this->show_animation_after_render, other.show_animation_after_render);

  for (RenderSlots *slots : {this, &other}) {
    if (slots->output_settings && !slots->output_settings->is_from_render) {
      slots->output_settings.reset();
    }
  }
}

/* Number of previous renders to keep. None in background mode, to avoid writing cache files that
 * are never displayed. */
static int num_keep_previous()
{
  return G.background ? 0 : U.render_keep_previous;
}

/* Test if the render of the slot is kept when the next render starts. */
static bool slot_is_kept(const RenderSlot &slot)
{
  if (slot.flag & RENDER_SLOT_ANIMATION) {
    return false;
  }
  return (slot.flag & RENDER_SLOT_SNAPSHOT) || num_keep_previous() > 0;
}

/* Use the file of the background write for the slot if it is up to date, otherwise write the
 * renderer's result to a new cache file. */
static void slot_cache_write_from_renderer(Scene *scene, RenderSlot &slot)
{
  Render *re = RE_GetSceneRender(scene);
  const RenderResult *rr = RE_AcquireResultRead(re);
  BLI_SCOPED_DEFER([&]() { RE_ReleaseResult(re); });
  if (rr == nullptr) {
    return;
  }

  const CacheWritePtr &write = scene->runtime->render_slots.renderer_cache_write;
  if (!write || write->layers_version != rr->layers_version || !cache_write_wait(*write)) {
    slot_cache_write(slot, *rr);
    return;
  }

  slot_cache_set(slot, write->cache_id, *rr);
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

/* Insert the slot before another, or last if null, keeping the same slot active. */
static void slot_insert_before(Scene *scene, RenderSlot *next, RenderSlot *slot)
{
  RenderSlot *active_slot = BKE_render_slot_get(scene, BKE_render_slot_active_index(scene));
  BLI_insertlinkbefore(&slots_list(scene), next, slot);
  if (active_slot) {
    scene->runtime->render_slots.active = slot_index(scene, active_slot);
  }
}

/* Add a snapshot slot after the other snapshots, with a unique name. */
static RenderSlot *slot_snapshot_add(Scene *scene, const char *name)
{
  RenderSlot *slot = MEM_new<RenderSlot>("Render Slot");
  slot->flag |= RENDER_SLOT_SNAPSHOT;
  slot_insert_before(scene, slot_find_flag(scene, RENDER_SLOT_ANIMATION), slot);

  if (name && name[0]) {
    STRNCPY_UTF8(slot->name, name);
    BKE_render_slot_unique_name(scene, slot);
    return slot;
  }

  for (int number = 1;; number++) {
    char unique_name[sizeof(slot->name)];
    SNPRINTF_UTF8(unique_name, "%s %d", DATA_("Snapshot"), number);
    if (!BLI_findstring(&slots_list(scene), unique_name, offsetof(RenderSlot, name))) {
      STRNCPY_UTF8(slot->name, unique_name);
      return slot;
    }
  }
}

/* Name of a previous render slot, for example "Previous Render 2", or "Previous 2" if short.
 * Numbered only when keeping more than one, by position in the list to match the number keys that
 * switch slots. The last render is the first. */
static std::string slot_previous_name(const int index, const bool short_name)
{
  const char *name = short_name ? DATA_("Previous") : DATA_("Previous Render");
  if (num_keep_previous() <= 1) {
    return name;
  }
  return fmt::format("{} {}", name, index + 1);
}

/* Name the last and previous render slots. */
static void slots_update_names(Scene *scene)
{
  int index = 0;
  for (RenderSlot &slot : slots_list(scene)) {
    if (slot.flag & (RENDER_SLOT_ANIMATION | RENDER_SLOT_SNAPSHOT)) {
      continue;
    }

    if (index == 0) {
      STRNCPY_UTF8(slot.name, DATA_("Last Render"));
    }
    else {
      STRNCPY_UTF8(slot.name, slot_previous_name(index, false).c_str());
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

/* Test if the slot is the last or a previous render. */
static bool slot_is_still(const RenderSlot &slot)
{
  return !(slot.flag & (RENDER_SLOT_ANIMATION | RENDER_SLOT_SNAPSHOT));
}

/* Test if the slot has no render, and is not used by the renderer. */
static bool slot_is_empty(const RenderSlot &slot)
{
  return !slot.render && !(slot.flag & (RENDER_SLOT_CACHED | RENDER_SLOT_IN_RENDERER));
}

/* Oldest of the last and previous render slots. */
static RenderSlot *slot_oldest_still(Scene *scene, int *r_num)
{
  RenderSlot *oldest = nullptr;
  *r_num = 0;
  for (RenderSlot &slot : slots_list(scene)) {
    if (slot_is_still(slot)) {
      oldest = &slot;
      (*r_num)++;
    }
  }
  return oldest;
}

/* Match the number of previous render slots to the number to keep, with empty
 * slots for previous renders if they don't exist yet. */
static void slots_ensure_previous(Scene *scene)
{
  const int num_keep = num_keep_previous() + 1;
  int num;
  RenderSlot *oldest = slot_oldest_still(scene, &num);

  for (; num < num_keep; num++) {
    RenderSlot *slot = MEM_new<RenderSlot>("Render Slot");
    slot_insert_before(scene, oldest->next, slot);
    oldest = slot;
  }

  while (num > num_keep && slot_is_empty(*oldest)) {
    const int index = slot_index(scene, oldest);
    int &active = scene->runtime->render_slots.active;
    if (index == active) {
      BKE_render_slot_set_active(scene, 0);
    }
    else if (index < active) {
      active--;
    }

    BLI_remlink(&slots_list(scene), oldest);
    MEM_delete(oldest);
    oldest = slot_oldest_still(scene, &num);
  }
}

void BKE_render_slots_ensure(Scene *scene)
{
  RenderSlot *last_render = slot_last_render(scene);
  if (last_render == nullptr) {
    last_render = slot_still_add(scene);
  }

  slots_ensure_previous(scene);

  /* Show a render result that the renderer may have from before, or that is rendered next, when
   * no other slot holds the renderer's result. */
  if (!(last_render->flag & RENDER_SLOT_CACHED) &&
      slot_find_flag(scene, RENDER_SLOT_IN_RENDERER) == nullptr)
  {
    last_render->flag |= RENDER_SLOT_IN_RENDERER;
  }

  /* The animation slot is last, after the still slots. */
  if (slot_find_flag(scene, RENDER_SLOT_ANIMATION) == nullptr) {
    RenderSlot *slot = MEM_new<RenderSlot>("Animation Render Slot");
    STRNCPY_UTF8(slot->name, DATA_("Animation Output"));
    slot->flag |= RENDER_SLOT_ANIMATION;
    BLI_addtail(&slots_list(scene), slot);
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
  SET_FLAG_FROM_TEST(
      scene->flag, BKE_render_slot_is_animation(scene, slot), SCE_RENDER_SLOT_SHOW_ANIMATION);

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

void BKE_render_slot_set_active_animation(Scene *scene)
{
  BKE_render_slots_ensure(scene);
  BKE_render_slot_set_active(scene,
                             slot_index(scene, slot_find_flag(scene, RENDER_SLOT_ANIMATION)));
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
  if (render_slot->flag & RENDER_SLOT_ANIMATION) {
    return DATA_("Animation");
  }

  /* Index of the previous render, the last render is 0. */
  int previous_index = 0;
  for (const RenderSlot &other : slots_list(scene)) {
    if (&other == render_slot) {
      break;
    }
    if (!(other.flag & (RENDER_SLOT_ANIMATION | RENDER_SLOT_SNAPSHOT))) {
      previous_index++;
    }
  }

  const bool is_previous = previous_index > 0 &&
                           !(render_slot->flag & (RENDER_SLOT_ANIMATION | RENDER_SLOT_SNAPSHOT));
  return is_previous ? slot_previous_name(previous_index, true) : render_slot->name;
}

bool BKE_render_slot_is_animation(const Scene *scene, const int slot)
{
  return slot_has_flag(scene, slot, RENDER_SLOT_ANIMATION);
}

bool BKE_render_slot_in_renderer(const Scene *scene, const int slot)
{
  return slot_has_flag(scene, slot, RENDER_SLOT_IN_RENDERER);
}

bool BKE_render_slot_active_in_renderer(const Scene *scene)
{
  return scene->runtime->render_slots.active_in_renderer;
}

static RenderSlotStatus slot_result_status(Scene *scene, const int slot)
{
  RenderSlotStatus status;
  const RenderSlot *render_slot = BKE_render_slot_get(scene, slot);
  if (render_slot == nullptr) {
    return status;
  }

  status.is_last_slot = (render_slot->flag & RENDER_SLOT_IN_RENDERER) != 0;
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

static bke::RenderSlotOutputSettings *output_settings_ensure(Scene *scene);
static bool output_any_file_exists(const Scene *scene, bke::RenderSlotOutputSettings &settings);

bool BKE_render_slot_has_result(Scene *scene, const int slot)
{
  if (BKE_render_slot_is_animation(scene, slot)) {
    bke::RenderSlotOutputSettings *settings = output_settings_ensure(scene);
    return settings && output_any_file_exists(scene, *settings);
  }
  return slot_result_status(scene, slot).quality == RenderSlotStatus::Quality::Final;
}

/* Remove a slot. Its render result is removed from the renderer if it is in there. */
static void slot_remove(Scene *scene, RenderSlot *slot)
{
  RenderSlot *animation_slot = slot_find_flag(scene, RENDER_SLOT_ANIMATION);
  RenderSlot *active_slot = BKE_render_slot_get(scene, BKE_render_slot_active_index(scene));

  if (slot->flag & RENDER_SLOT_IN_RENDERER) {
    RE_ClearResult(RE_GetSceneRender(scene));
    cache_write_discard(scene->runtime->render_slots);
  }

  /* Display the next older slot with a render, or else the newer one. */
  if (slot == active_slot) {
    active_slot = slot->next;
    while (active_slot && active_slot != animation_slot &&
           !BKE_render_slot_has_result(scene, slot_index(scene, active_slot)))
    {
      active_slot = active_slot->next;
    }
    if (active_slot == nullptr || active_slot == animation_slot) {
      active_slot = slot->prev;
      while (active_slot && !BKE_render_slot_has_result(scene, slot_index(scene, active_slot))) {
        active_slot = active_slot->prev;
      }
    }
  }

  BLI_remlink(&slots_list(scene), slot);
  slot_free_data(scene->runtime->render_slots, *slot);
  MEM_delete(slot);

  int &active = scene->runtime->render_slots.active;
  active = active_slot ? slot_index(scene, active_slot) : 0;
  BKE_render_slots_ensure(scene);
  BKE_render_slot_set_active(scene, active);
}

/* Previous render slot to remove first: the oldest empty one, or else the oldest. */
static RenderSlot *slot_find_prune(Scene *scene, int *r_num)
{
  RenderSlot *oldest = slot_oldest_still(scene, r_num);
  const RenderSlot *last_render = slot_last_render(scene);

  for (RenderSlot *slot = oldest; slot && slot != last_render; slot = slot->prev) {
    if (slot_is_empty(*slot)) {
      return slot;
    }
  }

  return oldest;
}

/* Remove previous render slots beyond the number to keep. */
static void slots_prune(Scene *scene)
{
  int num;
  RenderSlot *slot = slot_find_prune(scene, &num);
  while (num > num_keep_previous() + 1) {
    slot_remove(scene, slot);
    slot = slot_find_prune(scene, &num);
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

static std::unique_ptr<bke::RenderSlotOutputSettings> output_settings_from_scene(
    Scene *scene, const RenderSlotAnimationRange &range);

/* Test if an animation render writes output files. */
static bool scene_writes_output_files(const Scene *scene)
{
  return scene->r.mode & R_SAVE_OUTPUT;
}

void BKE_render_slots_begin_render(Scene *scene,
                                   const std::optional<RenderSlotAnimationRange> &animation)
{
  BKE_render_slots_ensure(scene);

  RenderSlot *last_slot = slot_find_flag(scene, RENDER_SLOT_IN_RENDERER);

  /* Move the last render out of the renderer into a cache file. The new render replaces it in the
   * renderer. */
  if (last_slot) {
    if (slot_is_kept(*last_slot)) {
      slot_cache_write_from_renderer(scene, *last_slot);
    }
    last_slot->flag &= ~RENDER_SLOT_IN_RENDERER;
  }
  cache_write_discard(scene->runtime->render_slots);

  /* The animation slot shows the files of this render from now on, even if the output settings
   * change. A render without files keeps showing the files of the previous one. */
  bke::RenderSlots &slots = scene->runtime->render_slots;
  slots.show_animation_after_render = false;
  if (animation) {
    std::unique_ptr<bke::RenderSlotOutputSettings> settings = output_settings_from_scene(
        scene, *animation);
    if (!settings->views.is_empty()) {
      settings->is_from_render = true;
      slots.output_settings = std::move(settings);
      slots.show_animation_after_render = true;
      BKE_render_slots_animation_output_reload(scene);
    }
  }

  /* Render into a still slot, which keeps the last frame of an animation with its passes. */
  RenderSlot *target_slot = slot_for_still_render(scene);
  target_slot->flag |= RENDER_SLOT_IN_RENDERER;
  BKE_render_slot_set_active(scene, slot_index(scene, target_slot));

  slots_prune(scene);
  slots_update_names(scene);
}

/* Write the last renders result asynchronously in the background. */
static void renderer_cache_write_start(Scene *scene)
{
  /* Not while rendering, as the result is incomplete. Not on exit, as it would be discarded. */
  if (G.is_rendering || cache_write_cancel) {
    return;
  }

  const RenderSlot *slot = slot_find_flag(scene, RENDER_SLOT_IN_RENDERER);
  if (slot == nullptr || !slot_is_kept(*slot)) {
    return;
  }

  Render *re = RE_GetSceneRender(scene);
  RenderResult *rr = RE_AcquireResultRead(re);
  BLI_SCOPED_DEFER([&]() { RE_ReleaseResult(re); });
  if (rr == nullptr || !result_has_pixels(*rr)) {
    return;
  }

  bke::RenderSlots &slots = scene->runtime->render_slots;
  if (slots.renderer_cache_write &&
      slots.renderer_cache_write->layers_version == rr->layers_version)
  {
    return;
  }

  /* Make a copy of the render result with implicit sharing. */
  cache_write_discard(slots);
  const CacheWritePtr write = std::make_shared<bke::RenderSlotCacheWrite>();
  write->cache_id = cache_id_new();
  char filepath[FILE_MAX];
  cache_filepath(write->cache_id, filepath);
  write->filepath = filepath;
  write->layers_version = rr->layers_version;
  write->rr = RE_DuplicateRenderResult(rr);
  slots.renderer_cache_write = write;

  if (cache_write_pool == nullptr) {
    cache_write_pool = BLI_task_pool_create_background(nullptr, TASK_PRIORITY_LOW);
  }
  BLI_task_pool_push(cache_write_pool,
                     cache_write_task,
                     MEM_new<CacheWritePtr>(__func__, write),
                     true,
                     cache_write_task_free);
}

void BKE_render_slots_keep_previous_update(Scene *scene)
{
  BKE_render_slots_ensure(scene);
  slots_prune(scene);
  slots_update_names(scene);
  renderer_cache_write_start(scene);
}

void BKE_render_slots_end_render(Scene *scene, const bool completed)
{
  /* Show the files of a completed animation render, unless another slot was
   * selected while rendering. */
  bke::RenderSlots &slots = scene->runtime->render_slots;
  if (slots.show_animation_after_render && completed && BKE_render_slot_active_in_renderer(scene))
  {
    BKE_render_slot_set_active_animation(scene);
  }
  slots.show_animation_after_render = false;
  renderer_cache_write_start(scene);
}

bool BKE_render_slot_can_snapshot(Scene *scene, const int slot)
{
  const RenderSlot *render_slot = BKE_render_slot_get(scene, slot);
  if (render_slot == nullptr ||
      (render_slot->flag & (RENDER_SLOT_ANIMATION | RENDER_SLOT_SNAPSHOT)))
  {
    return false;
  }

  /* Not while rendering into it. */
  if ((render_slot->flag & RENDER_SLOT_IN_RENDERER) && G.is_rendering) {
    return false;
  }

  return BKE_render_slot_has_result(scene, slot);
}

const RenderSlot *BKE_render_slot_snapshot(Scene *scene, const int slot)
{
  if (!BKE_render_slot_can_snapshot(scene, slot)) {
    return nullptr;
  }

  const RenderSlot &render_slot = *BKE_render_slot_get(scene, slot);
  RenderSlot *snapshot = slot_snapshot_add(scene, nullptr);
  if (render_slot.flag & RENDER_SLOT_IN_RENDERER) {
    slot_cache_write_from_renderer(scene, *snapshot);
  }
  else if (render_slot.flag & RENDER_SLOT_CACHED) {
    slot_cache_share(render_slot, *snapshot);
  }

  if (!(snapshot->flag & RENDER_SLOT_CACHED)) {
    slot_remove(scene, snapshot);
    return nullptr;
  }

  BKE_render_slot_set_active(scene, slot_index(scene, snapshot));
  return snapshot;
}

bool BKE_render_slot_move_snapshot(Scene *scene, const int from, const int to)
{
  if (from == to || !slot_has_flag(scene, from, RENDER_SLOT_SNAPSHOT) ||
      !slot_has_flag(scene, to, RENDER_SLOT_SNAPSHOT))
  {
    return false;
  }

  RenderSlot *active_slot = BKE_render_slot_get(scene, BKE_render_slot_active_index(scene));
  BLI_listbase_move_index(&slots_list(scene), from, to);
  scene->runtime->render_slots.active = slot_index(scene, active_slot);
  return true;
}

RenderSlot *BKE_render_slot_new_snapshot(Scene *scene, const char *name)
{
  BKE_render_slots_ensure(scene);
  return slot_snapshot_add(scene, name);
}

bool BKE_render_slot_can_remove(Scene *scene, const int slot)
{
  const RenderSlot *render_slot = BKE_render_slot_get(scene, slot);
  if (render_slot == nullptr || (render_slot->flag & RENDER_SLOT_ANIMATION) ||
      render_slot == slot_last_render(scene))
  {
    return false;
  }

  /* Not while rendering into it. */
  if ((render_slot->flag & RENDER_SLOT_IN_RENDERER) && G.is_rendering) {
    return false;
  }

  /* Empty previous render slots are there for future renders. */
  return (render_slot->flag & RENDER_SLOT_SNAPSHOT) || BKE_render_slot_has_result(scene, slot);
}

bool BKE_render_slot_remove(Scene *scene, const int slot)
{
  if (!BKE_render_slot_can_remove(scene, slot)) {
    return false;
  }

  /* Leave an empty slot for previous renders. */
  RenderSlot *render_slot = BKE_render_slot_get(scene, slot);
  if (!(render_slot->flag & RENDER_SLOT_SNAPSHOT)) {
    return BKE_render_slot_clear(scene, slot);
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
    cache_write_discard(scene->runtime->render_slots);
    return true;
  }

  slot_free_data(scene->runtime->render_slots, *render_slot);
  BKE_render_slots_ensure(scene);
  return true;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Animation Output Files
 * \{ */

/* Output files of an animation render of the scene, built like the render pipeline does. */
static std::unique_ptr<bke::RenderSlotOutputSettings> output_settings_from_scene(
    Scene *scene, const RenderSlotAnimationRange &range)
{
  auto settings = std::make_unique<bke::RenderSlotOutputSettings>();

  if (!scene_writes_output_files(scene)) {
    return settings;
  }
  const RenderData &rd = scene->r;

  settings->is_movie = BKE_imtype_is_movie(rd.im_format.imtype);
  settings->is_scene_linear = BKE_imtype_requires_linear_float(rd.im_format.imtype);
  settings->is_multilayer = rd.im_format.imtype == R_IMF_IMTYPE_MULTILAYER;
  settings->sfra = range.frame_start;
  settings->efra = std::max(range.frame_start, range.frame_end);
  settings->frame_step = std::max(rd.frame_step, 1);
  const int frames_num = settings->is_movie ? 1 : settings->efra - settings->sfra + 1;

  const bool is_multiview_name = (rd.scemode & R_MULTIVIEW) &&
                                 rd.im_format.views_format == R_IMF_VIEWS_INDIVIDUAL;
  for (const int view : IndexRange(BKE_scene_multiview_num_views_get(&rd))) {
    const char *suffix = is_multiview_name ? BKE_scene_multiview_view_id_suffix_get(&rd, view) :
                                             nullptr;
    if (suffix == nullptr) {
      suffix = "";
    }

    char filepath[FILE_MAX] = "";
    if (settings->is_movie) {
      BKE_blender_project_read_callback(G_MAIN, [&](const bke::BlenderProject *project) {
        MOV_filepath_from_settings(
            filepath, scene, project, &rd, range.is_preview, suffix, nullptr);
      });
    }
    else if (!BKE_image_path_from_render_output(G_MAIN,
                                                scene,
                                                &rd,
                                                settings->sfra,
                                                &rd.im_format,
                                                true,
                                                nullptr,
                                                nullptr,
                                                filepath))
    {
      filepath[0] = '\0';
    }
    else if (suffix[0] != '\0') {
      /* Like #BKE_scene_multiview_view_filepath_get, which names the files of views. */
      BLI_path_suffix(MutableCStr(filepath, FILE_MAX), suffix, "");
    }

    /* No files to show for an invalid output path. */
    if (filepath[0] == '\0') {
      settings->views.clear();
      return settings;
    }

    settings->views.append({BKE_scene_multiview_render_view_name_get(&rd, view),
                            filepath,
                            BitVector<>(frames_num),
                            BitVector<>(frames_num)});
  }

  settings->views_in_individual_files = is_multiview_name && settings->views.size() > 1;

  return settings;
}

static bke::RenderSlotOutputSettings *output_settings_ensure(Scene *scene)
{
  /* This should only be called on the main thread, the if check is defensive. */
  BLI_assert(BLI_thread_is_main());
  if (!BLI_thread_is_main()) {
    return nullptr;
  }

  std::unique_ptr<bke::RenderSlotOutputSettings> &settings =
      scene->runtime->render_slots.output_settings;
  if (settings == nullptr) {
    settings = output_settings_from_scene(scene, {scene->r.sfra, scene->r.efra, false});
  }
  return settings.get();
}

/* Test if any frame of the image sequence exists. */
static bool output_any_frame_exists(const bke::RenderSlotOutputSettings &settings,
                                    const StringRefNull filepath)
{
  char dirpath[FILE_MAX], filename[FILE_MAX], head[FILE_MAX], tail[FILE_MAX];
  BLI_path_split_dir_file(filepath.c_str(), dirpath, filename);
  ushort digits_len;
  BLI_path_sequence_decode(filename, head, tail, &digits_len);

  DIR *dir = opendir(dirpath);
  if (dir == nullptr) {
    return false;
  }
  BLI_SCOPED_DEFER([&]() { closedir(dir); });

  while (const dirent *entry = readdir(dir)) {
    ushort entry_digits_len;
    const int frame = BLI_path_sequence_decode(
        entry->d_name, std::nullopt, std::nullopt, &entry_digits_len);
    if (frame < settings.sfra || frame > settings.efra ||
        (frame - settings.sfra) % settings.frame_step != 0)
    {
      continue;
    }

    char frame_filename[FILE_MAX];
    BLI_path_sequence_encode(frame_filename, head, tail, digits_len, frame);
    if (STREQ(entry->d_name, frame_filename)) {
      return true;
    }
  }
  return false;
}

static bool output_any_file_exists(const Scene *scene, bke::RenderSlotOutputSettings &settings)
{
  /* While rendering an animation, look again after every frame until the first file is written. */
  const int frame = scene->r.cfra;
  const bool is_waiting_for_file = settings.is_from_render && G.is_rendering &&
                                   settings.any_file_exists == false &&
                                   settings.any_file_exists_frame != frame;
  if (!settings.any_file_exists || is_waiting_for_file) {
    settings.any_file_exists_frame = frame;
    settings.any_file_exists = std::any_of(
        settings.views.begin(),
        settings.views.end(),
        [&](const bke::RenderSlotOutputSettings::View &view) {
          return settings.is_movie ? BLI_exists(view.filepath.c_str()) :
                                     output_any_frame_exists(settings, view.filepath);
        });
  }
  return *settings.any_file_exists;
}

std::optional<RenderOutputFile> render_slots_output_file(Scene *scene,
                                                         const int frame,
                                                         const int view)
{
  bke::RenderSlotOutputSettings *settings_ptr = output_settings_ensure(scene);
  if (settings_ptr == nullptr || view >= settings_ptr->views.size() ||
      settings_ptr->views[view].filepath.empty())
  {
    return std::nullopt;
  }
  bke::RenderSlotOutputSettings &settings = *settings_ptr;
  bke::RenderSlotOutputSettings::View &output_view = settings.views[view];

  RenderOutputFile file;
  file.frame = std::max(settings.sfra, std::min(frame, settings.efra));
  file.frame -= (file.frame - settings.sfra) % settings.frame_step;
  /* With views in individual files, other view filepath are deduced from one filepath. */
  file.image_filepath = settings.views_in_individual_files ? settings.views[0].filepath :
                                                             output_view.filepath;
  file.is_movie = settings.is_movie;
  file.is_scene_linear = settings.is_scene_linear;
  file.is_multilayer = settings.is_multilayer;
  if (settings.is_movie) {
    /* The movie starts at the first frame of the render. */
    file.filepath = output_view.filepath;
    file.image_frame = (file.frame - settings.sfra) / settings.frame_step + 1;
  }
  else {
    /* Replace the frame number like the image sequence reading the files does. */
    char head[FILE_MAX], tail[FILE_MAX], filepath[FILE_MAX];
    ushort digits_len;
    BLI_path_sequence_decode(output_view.filepath.c_str(), head, tail, &digits_len);
    BLI_path_sequence_encode(MutableCStr(filepath, FILE_MAX), head, tail, digits_len, file.frame);
    file.filepath = filepath;
    file.image_frame = file.frame;
  }

  /* Access the file system once per file. */
  const int index = settings.is_movie ? 0 : file.frame - settings.sfra;
  if (!output_view.checked[index]) {
    output_view.checked[index].set();
    output_view.exists[index].set(BLI_exists(file.filepath.c_str()));
  }
  if (!output_view.exists[index]) {
    return std::nullopt;
  }
  return file;
}

static RenderSlotSource slot_source(Scene *scene,
                                    const int slot,
                                    const int frame,
                                    const ImageUser *iuser,
                                    RenderOutputFile *r_file)
{
  /* Still slots show their render result at any frame. */
  if (!BKE_render_slot_is_animation(scene, slot)) {
    return RenderSlotSource::Result;
  }

  if (iuser == nullptr) {
    return RenderSlotSource::None;
  }

  /* Single-layer files show the same output for all render stages, layers and passes. */
  std::optional<RenderOutputFile> file = render_slots_output_file(scene, frame, iuser->view);
  if (!file) {
    return RenderSlotSource::None;
  }

  if (r_file) {
    *r_file = std::move(*file);
  }
  return RenderSlotSource::OutputFile;
}

RenderSlotSource BKE_render_slot_source(
    Scene *scene, const int slot, const int frame, const ImageUser *iuser, std::string *r_filepath)
{
  RenderOutputFile file;
  const RenderSlotSource source = slot_source(scene, slot, frame, iuser, &file);
  if (r_filepath) {
    *r_filepath = std::move(file.filepath);
  }
  return source;
}

RenderSlotStatus BKE_render_slot_status(Scene *scene,
                                        const int slot,
                                        const int frame,
                                        const ImageUser *iuser)
{
  RenderSlotStatus status = slot_result_status(scene, slot);
  RenderOutputFile file;
  switch (slot_source(scene, slot, frame, iuser, &file)) {
    case RenderSlotSource::Result:
      break;
    case RenderSlotSource::OutputFile:
      status.quality = RenderSlotStatus::Quality::Cache;
      status.frame = file.frame;
      break;
    case RenderSlotSource::None:
      status.quality = RenderSlotStatus::Quality::NotRendered;
      break;
  }
  return status;
}

void BKE_render_slots_animation_output_tag_update(Scene *scene)
{
  bke::RenderSlots &slots = scene->runtime->render_slots;
  /* If the output settings came from the last animation render, keep them
   * until the next animation render. */
  if (slots.output_settings && !slots.output_settings->is_from_render) {
    slots.output_settings.reset();
  }
}

void BKE_render_slots_animation_output_reload(Scene *scene)
{
  bke::RenderSlots &slots = scene->runtime->render_slots;
  if (slots.output_settings == nullptr) {
    return;
  }
  for (bke::RenderSlotOutputSettings::View &view : slots.output_settings->views) {
    view.checked.fill(false);
  }
  slots.output_settings->any_file_exists.reset();
  render_slots_output_image_set(scene, nullptr);
}

Vector<StringRefNull> render_slots_output_view_names(Scene *scene)
{
  Vector<StringRefNull> names;
  if (const bke::RenderSlotOutputSettings *settings = output_settings_ensure(scene)) {
    for (const bke::RenderSlotOutputSettings::View &view : settings->views) {
      names.append(view.name);
    }
  }
  return names;
}

Image *render_slots_output_image_get(const Scene *scene)
{
  const bke::RenderSlots &slots = scene->runtime->render_slots;
  return slots.output_settings ? slots.output_settings->image : nullptr;
}

void render_slots_output_image_set(Scene *scene, Image *image)
{
  bke::RenderSlotOutputSettings &settings = *scene->runtime->render_slots.output_settings;
  if (settings.image) {
    BKE_image_free_runtime(settings.image);
  }
  settings.image = image;

  /* Create views when views are individual files. */
  if (image && settings.views_in_individual_files) {
    image->flag |= IMA_USE_VIEWS;
    image->views_format = R_IMF_VIEWS_INDIVIDUAL;
    for (const bke::RenderSlotOutputSettings::View &view : settings.views) {
      image_view_add(image, view.name.c_str(), view.filepath.c_str());
    }
  }
}

/** \} */

}  // namespace blender
