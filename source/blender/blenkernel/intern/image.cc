/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <optional>
#ifndef WIN32
#  include <unistd.h>
#else
#  include <io.h>
#endif

#include <regex>
#include <string>

#include "BLI_array.hh"
#include "BLI_fileops.hh"
#include "BLI_hash.hh"
#include "BLI_listbase.hh"
#include "BLI_path_utils.hh"
#include "BLI_rect.hh"
#include "BLI_string.hh"
#include "BLI_string_utils.hh"
#include "BLI_vector.hh"

#include "CLG_log.h"

#include "MEM_guardedalloc.h"

#include "IMB_cache.hh"
#include "IMB_colormanagement.hh"
#include "IMB_imbuf.hh"
#include "IMB_imbuf_types.hh"
#include "IMB_metadata.hh"
#include "IMB_openexr.hh"
#include "IMB_partial_update.hh"

#include "MOV_read.hh"

/* Allow using deprecated functionality for .blend file I/O. */
#define DNA_DEPRECATED_ALLOW

#include "DNA_brush_types.h"
#include "DNA_camera_types.h"
#include "DNA_image_types.h"
#include "DNA_light_types.h"
#include "DNA_material_types.h"
#include "DNA_object_types.h"
#include "DNA_packedFile_types.h"
#include "DNA_scene_types.h"
#include "DNA_sequence_types.h"
#include "DNA_userdef_types.h"
#include "DNA_windowmanager_types.h"
#include "DNA_world_types.h"

#include "BLI_math_vector_c.hh"
#include "BLI_mempool.hh"
#include "BLI_string_utf8.hh"
#include "BLI_system.hh"
#include "BLI_task_c.hh"
#include "BLI_threads.hh"
#include "BLI_time.hh"
#include "BLI_timecode.hh" /* For stamp time-code format. */
#include "BLI_utildefines.hh"

#include "BLT_translation.hh"

#include "BKE_bpath.hh"
#include "BKE_colortools.hh"
#include "BKE_compositor.hh"
#include "BKE_global.hh"
#include "BKE_icons.hh"
#include "BKE_idtype.hh"
#include "BKE_image.hh"
#include "BKE_image_format.hh"
#include "BKE_image_gpu.hh"
#include "BKE_lib_id.hh"
#include "BKE_library.hh"
#include "BKE_main.hh"
#include "BKE_node.hh"
#include "BKE_node_legacy_types.hh"
#include "BKE_node_runtime.hh"
#include "BKE_node_tree_update.hh"
#include "BKE_packedFile.hh"
#include "BKE_preview_image.hh"
#include "BKE_report.hh"
#include "BKE_scene.hh"
#include "BKE_scene_runtime.hh"
#include "BKE_wm_runtime.hh"
#include "BKE_workspace.hh"

#include "BLF_api.hh"

#include "RE_pipeline.h"

#include "SEQ_utils.hh" /* SEQ_get_topmost_sequence() */

#include "GPU_material.hh"

#include "BLI_sys_types.hh" /* for intptr_t support */

#include "DEG_depsgraph.hh"
#include "DEG_depsgraph_query.hh"

#include "DRW_engine.hh"

#include "BLO_read_write.hh"

/* for image user iteration */
#include "DNA_node_types.h"
#include "DNA_screen_types.h"
#include "DNA_space_types.h"

#include "image_intern.hh"

namespace blender {

static CLG_LogRef LOG = {"image"};

static void image_free_old_layers(Image *ima);
static void image_init(Image *ima, eImageSource source, eImageType type);
static void image_free_layers(ListBaseT<ImageLayer> *layers);
static const ImageLayer *image_user_find_layer(const Image *ima, const ImageUser *iuser);
static const ImagePass *image_user_find_pass(const Image *ima,
                                             const ImageLayer *layer,
                                             const ImageUser *iuser);
static const ImagePass *image_user_find_pass(const Image *ima, const ImageUser *iuser);
static int image_effective_view(Image *ima, const ImageUser *iuser);
static void image_free_autosave_packedfiles(Image *ima);
static void copy_image_packedfiles(ListBaseT<ImagePackedFile> *lb_dst,
                                   const ListBaseT<ImagePackedFile> *lb_src);

/* -------------------------------------------------------------------- */
/** \name Image #IDTypeInfo API
 * \{ */

static void image_init_data(ID *id)
{
  Image *image = id_cast<Image *>(id);

  if (image != nullptr) {
    image_init(image, IMA_SRC_GENERATED, IMA_TYPE_UV_TEST);
  }
}

static void image_copy_data(Main * /*bmain*/,
                            std::optional<Library *> /*owner_library*/,
                            ID *id_dst,
                            const ID *id_src,
                            const int flag)
{
  const Image *image_src = id_cast<const Image *>(id_src);
  Image *image_dst = id_cast<Image *>(id_dst);
  image_dst->runtime = MEM_new<bke::ImageRuntime>(__func__);

  BKE_color_managed_colorspace_settings_copy(&image_dst->colorspace_settings,
                                             &image_src->colorspace_settings);

  copy_image_packedfiles(&image_dst->packedfiles, &image_src->packedfiles);
  copy_image_packedfiles(&image_dst->autosave_packedfiles, &image_src->autosave_packedfiles);

  image_dst->stereo3d_format = static_cast<Stereo3dFormat *>(
      MEM_dupalloc(image_src->stereo3d_format));
  BLI_duplicatelist(&image_dst->views, &image_src->views);

  BLI_duplicatelist(&image_dst->renderslots, &image_src->renderslots);
  for (RenderSlot &slot : image_dst->renderslots) {
    slot.render = nullptr;
  }

  image_dst->anims.clear_no_delete();

  BLI_duplicatelist(&image_dst->tiles, &image_src->tiles);

  {
    /* Layers may be built or replaced by other threads holding the lock. */
    std::scoped_lock lock(image_src->runtime->cache_mutex);
    BLI_duplicatelist(&image_dst->layers, &image_src->layers);
    ImageLayer *layer_dst = image_dst->layers.first();
    for (const ImageLayer &layer_src : image_src->layers) {
      BLI_duplicatelist(&layer_dst->passes, &layer_src.passes);
      layer_dst = layer_dst->next;
    }
  }

  if ((flag & LIB_ID_COPY_NO_PREVIEW) == 0) {
    BKE_previewimg_id_copy(&image_dst->id, &image_src->id);
  }
  else {
    image_dst->preview = nullptr;
  }
}

static void image_free_data(ID *id)
{
  Image *image = id_cast<Image *>(id);

  /* Also frees animations (#Image.anims list). */
  BKE_image_free_buffers(image);

  BKE_image_free_packedfiles(image);
  image_free_autosave_packedfiles(image);

  image->renderslots.free_no_destruct();

  BKE_image_free_views(image);
  MEM_SAFE_DELETE(image->stereo3d_format);

  BKE_icon_id_delete(&image->id);
  BKE_previewimg_id_free(&image->id);

  image->tiles.free_no_destruct();

  image_free_layers(&image->layers);
  image_free_old_layers(image);
  MEM_delete(image->runtime);
}

static void image_foreach_cache(ID *id,
                                IDTypeForeachCacheFunctionCallback function_callback,
                                void *user_data)
{
  Image *image = id_cast<Image *>(id);
  IDCacheKey key;
  key.id_session_uid = id->session_uid;

  key.identifier = offsetof(Image, anims.first_);
  function_callback(id, &key, &image->anims.first_, 0, user_data);
  key.identifier = offsetof(Image, anims.last_);
  function_callback(id, &key, &image->anims.last_, 0, user_data);

  /* Layers built from the file are not written, keep them so undo does not need to reload.
   * Persistent so layers read from a file are not cleared and leaked. */
  key.identifier = offsetof(Image, layers.first_);
  function_callback(id, &key, &image->layers.first_, IDTYPE_CACHE_CB_FLAGS_PERSISTENT, user_data);
  key.identifier = offsetof(Image, layers.last_);
  function_callback(id, &key, &image->layers.last_, IDTYPE_CACHE_CB_FLAGS_PERSISTENT, user_data);

  /* Ensure we don't collide with the identifiers used above. */
  constexpr size_t runtime_base_id = size_t(1) << 32u;

  key.identifier = runtime_base_id + offsetof(bke::ImageRuntime, cache);
  function_callback(id, &key, reinterpret_cast<void **>(&image->runtime->cache), 0, user_data);
}

static void image_foreach_texture_cache_path(BPathForeachPathData *bpath_data,
                                             const char *source_filepath_abs,
                                             const char *cache_dir)
{
  bpath_data->is_cache = true;
  bpath_data->is_expanded = true;
  BKE_image_texture_cache_filepaths_foreach(
      source_filepath_abs, cache_dir, [&](StringRef cache_filepath) {
        char cache_path[FILE_MAX];
        cache_filepath.copy_utf8_truncated(cache_path);
        BKE_bpath_foreach_path_readonly_process(bpath_data, cache_path);
      });
  bpath_data->is_expanded = false;
  bpath_data->is_cache = false;
}

static void image_foreach_expanded_path(BPathForeachPathData *bpath_data,
                                        const char *expanded_path,
                                        const eBPathForeachFlag flag)
{
  bpath_data->is_expanded = true;
  BKE_bpath_foreach_path_readonly_process(bpath_data, expanded_path);
  if (flag & BKE_BPATH_FOREACH_PATH_EXPAND_CACHES) {
    image_foreach_texture_cache_path(bpath_data, expanded_path, U.texture_cachedir);
  }
  bpath_data->is_expanded = false;
}

static void image_foreach_path(ID *id, BPathForeachPathData *bpath_data)
{
  Image *ima = id_cast<Image *>(id);
  const eBPathForeachFlag flag = bpath_data->flag;

  if (BKE_image_has_packedfile(ima) && (flag & BKE_BPATH_FOREACH_PATH_SKIP_PACKED) != 0) {
    return;
  }
  /* Skip empty file paths, these are typically from generated images and
   * don't make sense to add directories to until the image has been saved
   * once to give it a meaningful value. */
  /* TODO re-assess whether this behavior is desired in the new generic code context. */
  if (!BKE_image_source_is_file(ima) || !BKE_image_has_filepath(ima)) {
    return;
  }

  char abs_filepath[FILE_MAX];
  STRNCPY(abs_filepath, ima->filepath);
  if (bpath_data->absolute_base_path) {
    BLI_path_abs(abs_filepath, bpath_data->absolute_base_path);
  }
  else {
    BLI_path_abs(abs_filepath, ID_BLEND_PATH(bpath_data->bmain, &ima->id));
  }

  if (ima->source == IMA_SRC_TILED && (flag & BKE_BPATH_FOREACH_PATH_EXPAND_TOKENS)) {
    /* Expand all UDIM tiles. */
    eUDIM_TILE_FORMAT tile_format;
    char *udim_pattern = BKE_image_get_tile_strformat(abs_filepath, &tile_format);
    if (tile_format != UDIM_TILE_FORMAT_NONE) {
      for (const ImageTile &tile : ima->tiles) {
        char tile_filepath[FILE_MAX];
        BKE_image_set_filepath_from_tile_number(
            tile_filepath, udim_pattern, tile_format, tile.tile_number);
        if (BLI_is_file(tile_filepath)) {
          image_foreach_expanded_path(bpath_data, tile_filepath, flag);
        }
      }
    }
    MEM_SAFE_DELETE(udim_pattern);
    return;
  }

  if (ima->source == IMA_SRC_SEQUENCE && (flag & BKE_BPATH_FOREACH_PATH_EXPAND_SEQUENCES)) {
    /* Expand all image sequence frames. */
    BKE_bpath_sequence_filepaths_foreach(abs_filepath, [&](StringRef frame_filepath) {
      char frame_path[FILE_MAX];
      frame_filepath.copy_utf8_truncated(frame_path);
      image_foreach_expanded_path(bpath_data, frame_path, flag);
    });
    return;
  }

  /* If this is a tiled image, and we're asked to resolve the tokens in the virtual
   * filepath, use the first tile to generate a concrete path for use during processing. */
  bool result = false;
  if (ima->source == IMA_SRC_TILED && (flag & BKE_BPATH_FOREACH_PATH_RESOLVE_TOKEN) != 0) {
    char temp_path[FILE_MAX], orig_file[FILE_MAXFILE];
    STRNCPY(temp_path, ima->filepath);
    BLI_path_split_file_part(temp_path, orig_file);

    eUDIM_TILE_FORMAT tile_format;
    char *udim_pattern = BKE_image_get_tile_strformat(temp_path, &tile_format);
    BKE_image_set_filepath_from_tile_number(
        temp_path, udim_pattern, tile_format, (ima->tiles.first())->tile_number);
    MEM_SAFE_DELETE(udim_pattern);

    result = BKE_bpath_foreach_path_fixed_process(bpath_data, temp_path);
    if (result) {
      /* Put the filepath back together using the new directory and the original file name. */
      char new_dir[FILE_MAXDIR];
      BLI_path_split_dir_part(temp_path, new_dir);
      BLI_path_join(ima->filepath, new_dir, orig_file);
    }
  }
  else {
    result = BKE_bpath_foreach_path_fixed_process(bpath_data, ima->filepath);
  }

  /* Also emit the cache file paths for the (non-expanded) source path. */
  if ((flag & BKE_BPATH_FOREACH_PATH_EXPAND_CACHES) &&
      !ELEM(ima->source, IMA_SRC_MOVIE, IMA_SRC_SEQUENCE, IMA_SRC_TILED))
  {
    image_foreach_texture_cache_path(bpath_data, abs_filepath, U.texture_cachedir);
  }

  if (result) {
    if (flag & BKE_BPATH_FOREACH_PATH_RELOAD_EDITED) {
      if (!BKE_image_has_packedfile(ima) &&
          /* Image may have been painted onto (and not saved, #44543). */
          !BKE_image_is_dirty(ima))
      {
        BKE_image_signal(bpath_data->bmain, ima, nullptr, IMA_SIGNAL_RELOAD);
      }
    }
  }
}

/**
 * Test if image layers should be written to the blend file,
 * Always false for now until layer and pass editing is supported.
 */
static bool image_layers_do_blend_write(const Image * /*ima*/)
{
  return false;
}

static void image_blend_write(BlendWriter *writer, ID *id, const void *id_address)
{
  Image *ima = id_cast<Image *>(id);
  const bool is_undo = writer->is_undo();

  /* Clear all data that isn't read to reduce false detection of changed image during memfile undo.
   */
  ima->runtime = nullptr;

  ima->anims.clear_no_delete();

  if (!image_layers_do_blend_write(ima)) {
    BLI_listbase_clear(&ima->layers);
  }

  ImagePackedFile *imapf;

  BLI_assert(ima->packedfile == nullptr);
  if (!is_undo) {
    /* Do not store packed files in case this is a library override ID. */
    if (ID_IS_OVERRIDE_LIBRARY(ima)) {
      ima->packedfiles.clear_no_delete();
      ima->autosave_packedfiles.clear_no_delete();
    }
    else {
      /* Some trickery to keep forward compatibility of packed images. */
      if (ima->packedfiles.first() != nullptr) {
        imapf = ima->packedfiles.first();
        ima->packedfile = imapf->packedfile;
      }
    }
  }

  /* write LibData */
  writer->write_id_struct(id_address, ima);
  BKE_id_blend_write(writer, &ima->id);

  for (ImagePackedFile &imapf : ima->packedfiles) {
    writer->write_struct(&imapf);
    BKE_packedfile_blend_write(writer, imapf.packedfile);
  }
  for (ImagePackedFile &imapf : ima->autosave_packedfiles) {
    writer->write_struct(&imapf);
    BKE_packedfile_blend_write(writer, imapf.packedfile);
  }

  BKE_previewimg_blend_write(writer, ima->preview);

  for (ImageView &iv : ima->views) {
    writer->write_struct(&iv);
  }
  writer->write_struct(ima->stereo3d_format);

  writer->write_struct_list(&ima->tiles, [&](BlendStructWriter<ImageTile> &struct_writer) {
    if (!is_undo) {
      struct_writer.shallow_data.runtime = {};
    }
  });

  writer->write_struct_list(&ima->layers);
  for (ImageLayer &layer : ima->layers) {
    writer->write_struct_list(&layer.passes);
  }

  ima->packedfile = nullptr;

  writer->write_struct_list(&ima->renderslots);
}

static void image_blend_read_data(BlendDataReader *reader, ID *id)
{
  Image *ima = id_cast<Image *>(id);
  BLO_read_struct_list(reader, ImageTile, &ima->tiles);

  BLO_read_struct_list(reader, ImageLayer, &ima->layers);
  for (ImageLayer &layer : ima->layers) {
    BLO_read_struct_list(reader, ImagePass, &layer.passes);
  }

  /* Only read for versioning, render results are stored in #Scene.render_slots. */
  BLO_read_struct_list(reader, RenderSlot, &(ima->renderslots));
  for (RenderSlot &slot : ima->renderslots) {
    slot.render = nullptr;
  }

  BLO_read_struct_list(reader, ImageView, &(ima->views));
  BLO_read_struct_list(reader, ImagePackedFile, &(ima->packedfiles));

  if (ima->packedfiles.first()) {
    for (ImagePackedFile &imapf : ima->packedfiles.items_mutable()) {
      BKE_packedfile_blend_read(reader, &imapf.packedfile, imapf.filepath);
      if (!imapf.packedfile) {
        BLI_remlink(&ima->packedfiles, &imapf);
        MEM_delete(&imapf);
      }
    }
    ima->packedfile = nullptr;
  }
  else {
    BKE_packedfile_blend_read(reader, &ima->packedfile, ima->filepath);
  }

  BLO_read_struct_list(reader, ImagePackedFile, &ima->autosave_packedfiles);
  if (ima->autosave_packedfiles.first()) {
    for (ImagePackedFile &imapf : ima->autosave_packedfiles.items_mutable()) {
      BKE_packedfile_blend_read(reader, &imapf.packedfile, imapf.filepath);
      if (!imapf.packedfile) {
        BLI_remlink(&ima->autosave_packedfiles, &imapf);
        MEM_delete(&imapf);
      }
    }
  }

  ima->anims.clear_no_delete();
  BLO_read_struct(reader, PreviewImage, &ima->preview);
  BKE_previewimg_blend_read(reader, ima->preview);
  BLO_read_struct(reader, Stereo3dFormat, &ima->stereo3d_format);

  ima->runtime = MEM_new<bke::ImageRuntime>(__func__);
}

static void image_blend_read_after_liblink(BlendLibReader *reader, ID *id)
{
  Image *ima = reinterpret_cast<Image *>(id);

  if (!BLO_read_lib_is_undo(reader)) {
    BKE_image_populate_cache_from_autosave(ima);
    BLI_assert_msg(!(ima->flag & IMA_AUTOSAVE_TEMPPACK),
                   "An image should never be marked as temporary packed after loading");
    BLI_assert_msg(BLI_listbase_count(&ima->autosave_packedfiles) == 0,
                   "An image should never have autosave data after loading");
  }

  /* Images have some kind of 'main' cache, when null we should also clear all others. */
  /* Needs to be done *after* cache pointers are restored (call to
   * `foreach_cache`/`blo_cache_storage_entry_restore_in_new`), easier for now to do it in
   * lib_link... */
  if (ima->runtime->cache == nullptr) {
    BKE_image_free_buffers(ima);
  }
}

IDTypeInfo IDType_ID_IM = {
    .id_code = Image::id_type,
    .id_filter = FILTER_ID_IM,
    .dependencies_id_types = 0,
    .main_listbase_index = INDEX_ID_IM,
    .struct_size = sizeof(Image),
    .name = "Image",
    .name_plural = N_("images"),
    .translation_context = BLT_I18NCONTEXT_ID_IMAGE,
    .flags = IDTYPE_FLAGS_NO_ANIMDATA | IDTYPE_FLAGS_APPEND_IS_REUSABLE,
    .asset_type_info = nullptr,

    .init_data = image_init_data,
    .copy_data = image_copy_data,
    .free_data = image_free_data,
    .sanitize_data = nullptr,
    .make_local = nullptr,
    .foreach_id = nullptr,
    .foreach_cache = image_foreach_cache,
    .foreach_path = image_foreach_path,
    .foreach_working_space_color = nullptr,
    .foreach_asset_weak_reference = nullptr,
    .owner_pointer_get = nullptr,
    .foreach_embedded_id = nullptr,

    .blend_write = image_blend_write,
    .blend_read_data = image_blend_read_data,
    .blend_read_after_liblink = image_blend_read_after_liblink,

    .blend_read_undo_preserve = nullptr,

    .lib_override_apply_post = nullptr,
};

/* prototypes */
static int image_num_viewfiles(Image *ima);
static bool image_packedfiles_complete(const Image *ima, int tot_viewfiles);
static ImBuf *image_load_image_file(
    Image *ima, ImageUser *iuser, ImageCacheKey key, int cfra, bool is_sequence);
static ImBuf *load_image_single(Image *ima,
                                ImageUser *iuser,
                                int cfra,
                                const ImageCacheKey &key,
                                int view_id,
                                bool has_packed,
                                bool is_sequence,
                                bool layers_only,
                                bool *r_cache_ibuf);
static void image_user_file_path(const Main *bmain,
                                 const ImageUser *iuser,
                                 const Image *ima,
                                 const char *base_filepath,
                                 char *filepath,
                                 bool resolve_udim,
                                 bool resolve_multiview);
static ImBuf *image_acquire_ibuf(Image *ima,
                                 ImageUser *iuser,
                                 void **r_lock,
                                 const bool ensure_host_buffer,
                                 bool *r_load_failed = nullptr,
                                 const bool cached_only = false);
static void image_update_views_format(Image *ima);
static void image_add_view(Image *ima, const char *viewname, const char *filepath);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Image Cache
 * \{ */

static uint imagecache_hashhash(const void *key_v)
{
  const ImageCacheKey *key = static_cast<const ImageCacheKey *>(key_v);
  return uint(
      get_default_hash(key->udim_type, key->pass, key->frame, key->tile_number, key->view));
}

static bool imagecache_hashcmp(const void *a_v, const void *b_v)
{
  const ImageCacheKey *a = static_cast<const ImageCacheKey *>(a_v);
  const ImageCacheKey *b = static_cast<const ImageCacheKey *>(b_v);

  return !(*a == *b);
}

static void imagecache_keydata(void *userkey, int *framenr, int *proxy, int *render_flags)
{
  ImageCacheKey *key = static_cast<ImageCacheKey *>(userkey);

  *framenr = key->frame;
  *proxy = IMB_PROXY_NONE;
  *render_flags = 0;
}

void imagecache_put(Image *image, ImageCacheKey key, ImBuf *ibuf)
{
  if (image->runtime->cache == nullptr) {
    // char cache_name[64];
    // SNPRINTF_UTF8(cache_name, "Image Datablock %s", image->id.name);

    image->runtime->cache = IMB_cache_create(
        "Image Datablock Cache", sizeof(ImageCacheKey), imagecache_hashhash, imagecache_hashcmp);
    IMB_cache_set_getdata_callback(image->runtime->cache, imagecache_keydata);
  }

  if (ibuf != nullptr) {
    ibuf->lastused = BLI_time_now_seconds_i();
  }

  IMB_cache_put(image->runtime->cache, &key, ibuf);
}

static void imagecache_remove(Image *image, ImageCacheKey key)
{
  if (image->runtime->cache == nullptr) {
    return;
  }

  IMB_cache_remove(image->runtime->cache, &key);
}

static ImBuf *imagecache_get(Image *image, ImageCacheKey key, bool *r_is_cached_empty)
{
  if (image->runtime->cache) {
    ImBuf *ibuf = IMB_cache_get(image->runtime->cache, &key, r_is_cached_empty);
    if (ibuf != nullptr) {
      ibuf->lastused = BLI_time_now_seconds_i();
    }
    return ibuf;
  }

  return nullptr;
}

static ImBuf *imagecache_peek(Image *image, ImageCacheKey key)
{
  if (image->runtime->cache) {
    return IMB_cache_peek(image->runtime->cache, &key);
  }
  return nullptr;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Allocate & Free, Data Managing
 * \{ */

static void image_free_cached_frames(Image *image)
{
  if (image->runtime->cache) {
    IMB_cache_free(image->runtime->cache);
    image->runtime->cache = nullptr;
  }
}

static void image_free_packedfiles(ListBaseT<ImagePackedFile> &packedfiles)
{
  while (packedfiles.last()) {
    ImagePackedFile *imapf = packedfiles.last();
    if (imapf->packedfile) {
      BKE_packedfile_free(imapf->packedfile);
    }
    BLI_remlink(&packedfiles, imapf);
    MEM_delete(imapf);
  }
}

void BKE_image_free_packedfiles(Image *ima)
{
  image_free_packedfiles(ima->packedfiles);
}

static void image_free_autosave_packedfiles(Image *ima)
{
  while (ima->autosave_packedfiles.last()) {
    ImagePackedFile *imapf = ima->autosave_packedfiles.last();
    if (imapf->packedfile) {
      BKE_packedfile_free(imapf->packedfile);
    }
    BLI_remlink(&ima->autosave_packedfiles, imapf);
    MEM_delete(imapf);
  }
}

void BKE_image_clear_autosave(Image *ima)
{
  image_free_autosave_packedfiles(ima);
  ima->flag &= ~IMA_AUTOSAVE_TEMPPACK;
}

void BKE_image_free_views(Image *image)
{
  image->views.free_no_destruct();
}

static void image_free_anims(Image *ima)
{
  while (ima->anims.last()) {
    ImageAnim *ia = ima->anims.last();
    if (ia->anim) {
      MOV_close(ia->anim);
      ia->anim = nullptr;
    }
    BLI_remlink(&ima->anims, ia);
    MEM_delete(ia);
  }
}

void BKE_image_free_buffers_ex(Image *ima, bool do_lock)
{
  if (do_lock) {
    ima->runtime->cache_mutex.lock();
  }
  image_free_cached_frames(ima);

  image_free_anims(ima);

  /* #Image.layers of a multi-layer EXR are kept, and only rebuilt on reload. */

  if (do_lock) {
    ima->runtime->cache_mutex.unlock();
  }
}

void BKE_image_free_buffers(Image *ima)
{
  BKE_image_free_buffers_ex(ima, false);
}

void BKE_image_free_old_buffers(Main *bmain)
{
  static int64_t lasttime = 0;
  const int64_t ctime = BLI_time_now_seconds_i();

  /*
   * Run garbage collector once for every collecting period of time
   * if textimeout is 0, that's the option to NOT run the collector
   */
  if (U.textimeout == 0 || ctime % U.texcollectrate || ctime == lasttime) {
    return;
  }

  /* of course not! */
  if (G.is_rendering) {
    return;
  }

  lasttime = ctime;

  BKE_image_foreach(*bmain, [&](Image &ima) {
    if ((ima.flag & IMA_NOCOLLECT) || ima.runtime->cache == nullptr) {
      return;
    }

    bool any_buffer_left = false;
    {
      std::scoped_lock lock(ima.runtime->cache_mutex);

      /* Gather entries to remove. */
      Vector<ImageCacheKey> to_remove;
      ImBufCacheIter *iter = IMB_cacheIter_new(ima.runtime->cache);
      while (!IMB_cacheIter_done(iter)) {
        ImBuf *ibuf = IMB_cacheIter_getImBuf(iter);
        if (ibuf != nullptr) {
          /* GPU buffers: free when past timeout and image buffer is not used elsewhere. */
          bool freed_gpu = false;
          if (ctime - ibuf->gpu.lastused > U.textimeout) {
            if ((ibuf->gpu.texture || ibuf->gpu.flag & IMB_GPU_LOAD_FAILED) &&
                ibuf->refcounter == 0)
            {
              IMB_free_gpu_textures(ibuf);
              freed_gpu = true;
            }
          }

          /* CPU buffers: free whole image buffer if past timeout, and image has not been
           * edited and has not GPU buffers. When the GPU texture was just freed, keep the
           * buffer for another more collection cycle to give it a chance to be reused. */
          if (!freed_gpu && ibuf->gpu.texture == nullptr &&
              (ibuf->userflags & IB_BITMAPDIRTY) == 0 && (ctime - ibuf->lastused > U.textimeout))
          {
            to_remove.append(*static_cast<const ImageCacheKey *>(IMB_cacheIter_getUserKey(iter)));
          }
          else {
            any_buffer_left = true;
          }
        }
        IMB_cacheIter_step(iter);
      }
      IMB_cacheIter_free(iter);

      /* Remove entries. */
      for (const ImageCacheKey &key : to_remove) {
        imagecache_remove(&ima, key);
      }
    }

    /* If there are no buffers, also close the movie reader handles. */
    if (!any_buffer_left && !BLI_listbase_is_empty(&ima.anims)) {
      image_free_anims(&ima);
    }
  });
}

void BKE_image_free_data(Image *ima)
{
  image_free_data(&ima->id);
}

static ImageTile *imagetile_alloc(int tile_number)
{
  ImageTile *tile = MEM_new<ImageTile>("Image Tile");
  tile->tile_number = tile_number;
  tile->gen_x = 1024;
  tile->gen_y = 1024;
  tile->gen_type = IMA_GENTYPE_GRID;
  return tile;
}

/* Free a layer list and all owned passes. */
static void image_free_layers(ListBaseT<ImageLayer> *layers)
{
  for (ImageLayer &layer : *layers) {
    layer.passes.free_no_destruct();
  }
  layers->free_no_destruct();
}

static bool image_has_layers(const Image *ima)
{
  /* Atomic to match atomic write in #image_layers_replace. */
  return std::atomic_ref(const_cast<Image *>(ima)->layers.first_)
             .load(std::memory_order_acquire) != nullptr;
}

static bool image_layers_equal(const ListBaseT<ImageLayer> &a, const ListBaseT<ImageLayer> &b)
{
  const ImageLayer *layer_a = a.first();
  const ImageLayer *layer_b = b.first();
  for (; layer_a && layer_b; layer_a = layer_a->next, layer_b = layer_b->next) {
    if (!STREQ(layer_a->name, layer_b->name)) {
      return false;
    }
    const ImagePass *pass_a = layer_a->passes.first();
    const ImagePass *pass_b = layer_b->passes.first();
    for (; pass_a && pass_b; pass_a = pass_a->next, pass_b = pass_b->next) {
      if (!STREQ(pass_a->name, pass_b->name) || !STREQ(pass_a->chan_id, pass_b->chan_id) ||
          pass_a->channels_num != pass_b->channels_num)
      {
        return false;
      }
    }
    if (pass_a || pass_b) {
      return false;
    }
  }
  return layer_a == nullptr && layer_b == nullptr;
}

/** Replace #Image.layers, taking ownership of \a new_layers. */
static void image_layers_replace(Image *ima, ListBaseT<ImageLayer> &&new_layers)
{
  ListBaseT<ImageLayer> layers = new_layers;
  new_layers.clear_no_delete();

  /* Set by the caller when read from a file. */
  ima->runtime->layers.filepath.clear();

  const ListBaseT<ImageLayer> replaced = ima->layers;
  Vector<ListBaseT<ImageLayer>> &old = ima->runtime->layers.old_layers;

  if (image_layers_equal(layers, replaced)) {
    image_free_layers(&layers);
    return;
  }

  /* Remove pass buffers, they are keyed by passes of the replaced layers. */
  if (!BLI_listbase_is_empty(&replaced) && ima->runtime->cache != nullptr) {
    IMB_cache_cleanup(
        ima->runtime->cache,
        [](ImBuf * /*ibuf*/, void *userkey, void * /*userdata*/) {
          return static_cast<const ImageCacheKey *>(userkey)->pass != nullptr;
        },
        nullptr);
  }

  /* Reuse equal old layers, to not accumulate copies, e.g. when reloading the same file. */
  for (const int64_t i : old.index_range()) {
    if (image_layers_equal(layers, old[i])) {
      image_free_layers(&layers);
      layers = old[i];
      old.remove_and_reorder(i);
      break;
    }
  }

  ima->layers.last_ = layers.last_;
  std::atomic_ref(ima->layers.first_).store(layers.first_, std::memory_order_release);

  /* Keep old layers, as the Python/RNA API may access these from multiple
   * threads and we have no concept of reference counting there. */
  if (!BLI_listbase_is_empty(&replaced)) {
    old.append(replaced);
  }
}

static void image_free_old_layers(Image *ima)
{
  for (ListBaseT<ImageLayer> &layers : ima->runtime->layers.old_layers) {
    image_free_layers(&layers);
  }
  ima->runtime->layers.old_layers.clear();

  for (ListBaseT<ImageView> &views : ima->runtime->layers.old_views) {
    views.free_no_destruct();
  }
  ima->runtime->layers.old_views.clear();
}

/* only image block itself */
static void image_init(Image *ima, eImageSource source, eImageType type)
{
  INIT_DEFAULT_STRUCT_AFTER(ima, id);

  ima->source = source;
  ima->type = type;

  if (source == IMA_SRC_VIEWER) {
    ima->flag |= IMA_VIEW_AS_RENDER;
  }

  ImageTile *tile = imagetile_alloc(1001);
  BLI_addtail(&ima->tiles, tile);

  ima->runtime = MEM_new<bke::ImageRuntime>(__func__);

  BKE_color_managed_colorspace_settings_init(&ima->colorspace_settings);
  ima->stereo3d_format = MEM_new<Stereo3dFormat>("Image Stereo Format");
}

static Image *image_alloc(Main *bmain,
                          std::optional<Library *> owner_library,
                          const char *name,
                          eImageSource source,
                          eImageType type)
{
  Image *ima;

  ima = static_cast<Image *>(BKE_libblock_alloc_in_lib(bmain, owner_library, ID_IM, name, 0));
  if (ima) {
    image_init(ima, source, type);
  }

  return ima;
}

static void copy_image_packedfiles(ListBaseT<ImagePackedFile> *lb_dst,
                                   const ListBaseT<ImagePackedFile> *lb_src)
{
  const ImagePackedFile *imapf_src;

  lb_dst->clear_no_delete();
  for (imapf_src = lb_src->first(); imapf_src; imapf_src = imapf_src->next) {
    ImagePackedFile *imapf_dst = MEM_new<ImagePackedFile>("Image Packed Files (copy)");

    imapf_dst->view = imapf_src->view;
    imapf_dst->tile_number = imapf_src->tile_number;
    STRNCPY(imapf_dst->filepath, imapf_src->filepath);

    if (imapf_src->packedfile) {
      imapf_dst->packedfile = BKE_packedfile_duplicate(imapf_src->packedfile);
    }

    BLI_addtail(lb_dst, imapf_dst);
  }
}

bool BKE_image_scale(Image *image, int width, int height, ImageUser *iuser)
{
  /* NOTE: We could be clever and scale all imbuf's
   * but since some are mipmaps its not so simple. */

  ImBuf *ibuf;
  void *lock;

  ibuf = BKE_image_acquire_ibuf(image, iuser, &lock);

  if (ibuf) {
    IMB_scale(ibuf, width, height, IMBScaleFilter::Box, false);
    IMB_partial_update_mark_full(ibuf);
    IMB_mark_dirty(ibuf);
  }

  BKE_image_release_ibuf(image, ibuf, lock);

  return (ibuf != nullptr);
}

static int image_get_tile_number_from_iuser(const Image *ima, const ImageUser *iuser)
{
  BLI_assert(ima != nullptr && ima->tiles.first());
  ImageTile *tile = ima->tiles.first();
  return (iuser && iuser->tile) ? iuser->tile : tile->tile_number;
}

ImageTile *BKE_image_get_tile(Image *ima, int tile_number)
{
  if (ima == nullptr) {
    return nullptr;
  }

  /* Tiles 0 and 1001 are a special case and refer to the first tile, typically
   * coming from non-UDIM-aware code. */
  if (ELEM(tile_number, 0, 1001)) {
    return ima->tiles.first();
  }

  /* Must have a tiled image and a valid tile number at this point. */
  if (ima->source != IMA_SRC_TILED || tile_number < 1001 || tile_number > IMA_UDIM_MAX) {
    return nullptr;
  }

  for (ImageTile &tile : ima->tiles) {
    if (tile.tile_number == tile_number) {
      return &tile;
    }
  }

  return nullptr;
}

ImageTile *BKE_image_get_tile_from_iuser(Image *ima, const ImageUser *iuser)
{
  return BKE_image_get_tile(ima, image_get_tile_number_from_iuser(ima, iuser));
}

int BKE_image_get_tile_from_pos(Image *ima, const float uv[2], float r_uv[2], float r_ofs[2])
{
  float local_ofs[2];
  if (r_ofs == nullptr) {
    r_ofs = local_ofs;
  }

  copy_v2_v2(r_uv, uv);
  zero_v2(r_ofs);

  if ((ima->source != IMA_SRC_TILED) || uv[0] < 0.0f || uv[1] < 0.0f || uv[0] >= 10.0f) {
    return 0;
  }

  int ix = int(uv[0]);
  int iy = int(uv[1]);
  int tile_number = 1001 + 10 * iy + ix;

  if (BKE_image_get_tile(ima, tile_number) == nullptr) {
    return 0;
  }
  r_ofs[0] = ix;
  r_ofs[1] = iy;
  sub_v2_v2(r_uv, r_ofs);

  return tile_number;
}

void BKE_image_get_tile_uv(const Image *ima, const int tile_number, float r_uv[2])
{
  if (ima->source != IMA_SRC_TILED) {
    zero_v2(r_uv);
  }
  else {
    const int tile_index = tile_number - 1001;
    r_uv[0] = float(tile_index % 10);
    r_uv[1] = float(tile_index / 10);
  }
}

/** Linear distance between #x and the unit interval. */
static float distance_to_unit_interval(float x)
{
  /* The unit interval is between 0 and 1.
   * Within the interval, return 0.
   * Outside the interval, return the distance to the nearest boundary.
   * Intuitively, the function looks like:
   *  \ |   | /
   * __\|___|/__
   *    0   1
   */

  if (x <= 0.0f) {
    return -x; /* Distance to left border. */
  }
  if (x <= 1.0f) {
    return 0.0f; /* Inside unit interval. */
  }
  return x - 1.0f; /* Distance to right border. */
}

/** Distance squared between #co and the unit square with lower-left starting at #udim. */
static float distance_squared_to_udim(const float co[2], const float udim[2])
{
  float delta[2];
  sub_v2_v2v2(delta, co, udim);
  delta[0] = distance_to_unit_interval(delta[0]);
  delta[1] = distance_to_unit_interval(delta[1]);
  return len_squared_v2(delta);
}

static bool nearest_udim_tile_tie_break(const float best_dist_sq,
                                        const float best_uv[2],
                                        const float dist_sq,
                                        const float uv[2])
{
  if (best_dist_sq == dist_sq) {   /* Exact same distance? Tie-break. */
    if (best_uv[0] == uv[0]) {     /* Exact same U? Tie-break. */
      return (uv[1] > best_uv[1]); /* Higher than previous candidate? */
    }
    return (uv[0] > best_uv[0]); /* Further right than previous candidate? */
  }
  return (dist_sq < best_dist_sq); /* Closer than previous candidate? */
}

int BKE_image_find_nearest_tile_with_offset(const Image *image,
                                            const float co[2],
                                            float r_uv_offset[2])
{
  /* NOTE: If the coordinates are integers, take special care to break ties. */

  zero_v2(r_uv_offset);
  int tile_number_best = -1;

  if (!image || image->source != IMA_SRC_TILED) {
    return tile_number_best;
  }

  /* Distance squared to the closest UDIM tile. */
  float dist_best_sq = FLT_MAX;

  for (const ImageTile &tile : image->tiles) {
    float uv_offset[2];
    BKE_image_get_tile_uv(image, tile.tile_number, uv_offset);

    /* Distance squared between #co and closest point on UDIM tile. */
    const float dist_sq = distance_squared_to_udim(co, uv_offset);

    if (dist_sq == 0) { /* Either inside in the UDIM, or on its boundary. */
      if (floorf(co[0]) == uv_offset[0] && floorf(co[1]) == uv_offset[1]) {
        /* Within the half-open interval of the UDIM. */
        copy_v2_v2(r_uv_offset, uv_offset);
        return tile_number_best;
      }
    }

    if (nearest_udim_tile_tie_break(dist_best_sq, r_uv_offset, dist_sq, uv_offset)) {
      /* Tile is better than previous best, update. */
      dist_best_sq = dist_sq;
      copy_v2_v2(r_uv_offset, uv_offset);
      tile_number_best = tile.tile_number;
    }
  }
  return tile_number_best;
}

int BKE_image_find_nearest_tile(const Image *image, const float co[2])
{
  float uv_offset_dummy[2];
  return BKE_image_find_nearest_tile_with_offset(image, co, uv_offset_dummy);
}

static void image_init_color_management(Image *ima)
{
  ImBuf *ibuf;
  char filepath[FILE_MAX];

  BKE_image_user_file_path(nullptr, ima, filepath);

  /* Will set input color space to image format default's. */
  ibuf = IMB_load_image_from_filepath(
      filepath, ImBufFlags::Test | ImBufFlags::AlphaDetect, &ima->colorspace_settings);

  if (ibuf) {
    if (flag_is_set(ibuf->flags, ImBufFlags::AlphaPremul)) {
      ima->alpha_mode = IMA_ALPHA_PREMUL;
    }
    else if (flag_is_set(ibuf->flags, ImBufFlags::AlphaChannelPacked)) {
      ima->alpha_mode = IMA_ALPHA_CHANNEL_PACKED;
    }
    else if (flag_is_set(ibuf->flags, ImBufFlags::AlphaIgnore)) {
      ima->alpha_mode = IMA_ALPHA_IGNORE;
    }
    else {
      ima->alpha_mode = IMA_ALPHA_STRAIGHT;
    }

    IMB_freeImBuf(ibuf);
  }
}

char BKE_image_alpha_mode_from_extension_ex(const char *filepath)
{
  if (BLI_path_extension_check_n(filepath, ".exr", ".cin", ".dpx", ".hdr", nullptr)) {
    return IMA_ALPHA_PREMUL;
  }

  return IMA_ALPHA_STRAIGHT;
}

void BKE_image_alpha_mode_from_extension(Image *image)
{
  image->alpha_mode = eImageAlphaMode(BKE_image_alpha_mode_from_extension_ex(image->filepath));
}

static void image_abs_path(Main *bmain,
                           Library *owner_library,
                           const char *filepath,
                           char *r_filepath_abs)
{
  BLI_strncpy(r_filepath_abs, filepath, FILE_MAX);
  if (owner_library) {
    BLI_path_abs(r_filepath_abs, owner_library->runtime->filepath_abs);
  }
  else {
    BLI_path_abs(r_filepath_abs, BKE_main_blendfile_path(bmain));
  }
}

Image *BKE_image_load(Main *bmain, const char *filepath, bool check_open)
{
  return BKE_image_load_in_lib(bmain, std::nullopt, filepath, check_open);
}

Image *BKE_image_load_in_lib(Main *bmain,
                             std::optional<Library *> owner_library,
                             const char *filepath,
                             bool check_open)
{
  Image *ima;
  int file;
  char filepath_abs[FILE_MAX];

  /* If no owner library is explicitly given, use the current library from the given #Main. */
  Library *owner_lib = owner_library.value_or(bmain->curlib);

  image_abs_path(bmain, owner_lib, filepath, filepath_abs);

  /* Does it exist on the file-system? */
  if (check_open) {
    file = BLI_open(filepath_abs, O_BINARY | O_RDONLY, 0);
    if (file == -1) {
      if (!BKE_image_tile_filepath_exists(filepath_abs)) {
        return nullptr;
      }
    }
    else {
      close(file);
    }
  }

  ima = image_alloc(
      bmain, owner_library, BLI_path_basename(filepath), IMA_SRC_FILE, IMA_TYPE_IMAGE);
  STRNCPY(ima->filepath, filepath);

  if (BLI_path_extension_check_array(filepath, imb_ext_movie)) {
    ima->source = IMA_SRC_MOVIE;
  }

  image_init_color_management(ima);

  return ima;
}

Image *BKE_image_load_exists(Main *bmain, const char *filepath, bool check_open, bool *r_exists)
{
  return BKE_image_load_exists_in_lib(bmain, std::nullopt, filepath, check_open, r_exists);
}

Image *BKE_image_load_exists_in_lib(Main *bmain,
                                    std::optional<Library *> owner_library,
                                    const char *filepath,
                                    bool check_open,
                                    bool *r_exists)
{
  Image *ima;
  char filepath_abs[FILE_MAX], filepath_test[FILE_MAX];

  /* If not owner library is explicitly given, use the current library from the given Main. */
  Library *owner_lib = owner_library.value_or(bmain->curlib);

  image_abs_path(bmain, owner_lib, filepath, filepath_abs);

  /* First search an identical filepath. */
  for (ima = bmain->images.first(); ima; ima = static_cast<Image *>(ima->id.next)) {
    if (!ELEM(ima->source, IMA_SRC_VIEWER, IMA_SRC_GENERATED)) {
      STRNCPY(filepath_test, ima->filepath);
      BLI_path_abs(filepath_test, ID_BLEND_PATH(bmain, &ima->id));

      if (BLI_path_cmp(filepath_test, filepath_abs) != 0) {
        continue;
      }
      if (BKE_image_has_anim(ima) && (ima->id.us != 0)) {
        /* TODO explain why animated images with already one or more users are skipped? */
        continue;
      }
      if (ima->id.lib != owner_lib) {
        continue;
      }
      /* FIXME Should not happen here. Only code actually adding an ID usage should increment this
       * counter. */
      id_us_plus(&ima->id);
      if (r_exists) {
        *r_exists = true;
      }
      return ima;
    }
  }

  if (r_exists) {
    *r_exists = false;
  }
  return BKE_image_load_in_lib(bmain, owner_library, filepath, check_open);
}

struct ImageFillData {
  short gen_type;
  uint width;
  uint height;
  uchar *rect;
  float *rect_float;
  float fill_color[4];
};

static void image_buf_fill_isolated(void *usersata_v)
{
  ImageFillData *usersata = static_cast<ImageFillData *>(usersata_v);

  const short gen_type = usersata->gen_type;
  const uint width = usersata->width;
  const uint height = usersata->height;

  uchar *rect = usersata->rect;
  float *rect_float = usersata->rect_float;

  switch (gen_type) {
    case IMA_GENTYPE_GRID:
      BKE_image_buf_fill_checker(rect, rect_float, width, height);
      break;
    case IMA_GENTYPE_GRID_COLOR:
      BKE_image_buf_fill_checker_color(rect, rect_float, width, height);
      break;
    default:
      BKE_image_buf_fill_color(rect, rect_float, width, height, usersata->fill_color);
      break;
  }
}

static ImBuf *add_ibuf_for_tile(Image *ima, ImageTile *tile)
{
  ImBuf *ibuf;
  uchar *rect = nullptr;
  float *rect_float = nullptr;
  float fill_color[4];

  ImColorMode color_mode = ImColorMode(tile->gen_depth);
  const bool floatbuf = (tile->gen_flag & IMA_GEN_FLOAT) != 0;
  if (floatbuf) {
    ibuf = IMB_allocImBuf(tile->gen_x, tile->gen_y, ImBufFlags::FloatData);

    if (ima->colorspace_settings.name[0] == '\0') {
      const char *colorspace = IMB_colormanagement_role_colorspace_name_get(
          COLOR_ROLE_SCENE_LINEAR);

      IMB_colormanagement_colorspace_settings_set(&ima->colorspace_settings, colorspace);
    }

    if (ibuf != nullptr) {
      ibuf->color_mode = color_mode;
      rect_float = ibuf->float_data_for_write();
      IMB_colormanagement_assign_float_colorspace(ibuf, ima->colorspace_settings.name);
    }

    if (IMB_colormanagement_space_name_is_data(ima->colorspace_settings.name)) {
      copy_v4_v4(fill_color, tile->gen_color);
    }
    else {
      /* The input color here should ideally be linear already, but for now
       * we just convert and postpone breaking the API for later. */
      srgb_to_linearrgb_v4(fill_color, tile->gen_color);
    }
  }
  else {
    ibuf = IMB_allocImBuf(tile->gen_x, tile->gen_y, ImBufFlags::ByteData);

    if (ima->colorspace_settings.name[0] == '\0') {
      const char *colorspace = IMB_colormanagement_role_colorspace_name_get(
          COLOR_ROLE_DEFAULT_BYTE);

      IMB_colormanagement_colorspace_settings_set(&ima->colorspace_settings, colorspace);
    }

    if (ibuf != nullptr) {
      ibuf->color_mode = color_mode;
      rect = ibuf->byte_data_for_write();
      IMB_colormanagement_assign_byte_colorspace(ibuf, ima->colorspace_settings.name);
    }

    copy_v4_v4(fill_color, tile->gen_color);
  }

  if (!ibuf) {
    return nullptr;
  }

  char filepath[FILE_MAX];
  STRNCPY(filepath, ima->filepath);
  BLI_path_abs(filepath, ID_BLEND_PATH_FROM_GLOBAL(&ima->id));
  ibuf->filepath = filepath;

  /* Mark the tile itself as having been generated. */
  tile->gen_flag |= IMA_GEN_TILE;

  ImageFillData data;

  data.gen_type = tile->gen_type;
  data.width = tile->gen_x;
  data.height = tile->gen_y;
  data.rect = rect;
  data.rect_float = rect_float;
  copy_v4_v4(data.fill_color, fill_color);

  BLI_task_isolate(image_buf_fill_isolated, &data);

  return ibuf;
}

Image *BKE_image_add_generated(Main *bmain,
                               uint width,
                               uint height,
                               const char *name,
                               int depth,
                               int floatbuf,
                               short gen_type,
                               const float color[4],
                               const bool stereo3d,
                               const bool is_data,
                               const bool tiled)
{
  /* Saving the image changes it's #Image.source to #IMA_SRC_FILE (leave as generated here). */
  Image *ima;
  if (tiled) {
    ima = image_alloc(bmain, std::nullopt, name, IMA_SRC_TILED, IMA_TYPE_IMAGE);
  }
  else {
    ima = image_alloc(bmain, std::nullopt, name, IMA_SRC_GENERATED, IMA_TYPE_UV_TEST);
  }
  if (ima == nullptr) {
    return nullptr;
  }

  int view_id;
  const char *names[2] = {STEREO_LEFT_NAME, STEREO_RIGHT_NAME};

  /* NOTE: leave `ima->filepath` unset,
   * setting it to a dummy value may write to an invalid file-path. */

  /* The generation info is always stored in the tiles. The first tile
   * will be used for non-tiled images. */
  ImageTile *tile = ima->tiles.first();
  tile->gen_x = width;
  tile->gen_y = height;
  tile->gen_type = eImageGenType(gen_type);
  tile->gen_flag |= eImage_GenFlag(floatbuf ? IMA_GEN_FLOAT : 0);
  tile->gen_depth = depth;
  copy_v4_v4(tile->gen_color, color);

  if (is_data) {
    IMB_colormanagement_colorspace_settings_set(
        &ima->colorspace_settings, IMB_colormanagement_role_colorspace_name_get(COLOR_ROLE_DATA));
  }

  for (view_id = 0; view_id < 2; view_id++) {
    ImBuf *ibuf;
    ibuf = add_ibuf_for_tile(ima, tile);
    const int tile_number = tiled ? 1001 : 0;
    const int view = stereo3d ? view_id : IMA_NO_VIEW;
    imagecache_put(ima, ImageCacheKey{.tile_number = tile_number, .view = view}, ibuf);

    /* #imagecache_put puts buffer to the cache, which increments user counter. */
    IMB_freeImBuf(ibuf);
    if (!stereo3d) {
      break;
    }

    image_add_view(ima, names[view_id], "");
  }

  return ima;
}

static void image_colorspace_from_imbuf(Image *image, const ImBuf *ibuf)
{
  const char *colorspace_name = nullptr;

  if (ibuf->float_data()) {
    colorspace_name = IMB_colormanagement_get_float_colorspace(ibuf);
  }

  if (ibuf->byte_data() && !colorspace_name) {
    colorspace_name = IMB_colormanagement_get_byte_colorspace(ibuf);
  }

  if (colorspace_name) {
    IMB_colormanagement_colorspace_settings_set(&image->colorspace_settings, colorspace_name);
  }
}

Image *BKE_image_add_from_imbuf(Main *bmain, ImBuf *ibuf, const char *name)
{
  if (name == nullptr) {
    name = BLI_path_basename(ibuf->filepath.c_str());
  }

  /* When the image buffer has valid path create a new image with "file" source and copy the path
   * from the image buffer.
   * Otherwise create "generated" image, avoiding invalid configuration with an empty file path. */
  const eImageSource source = ibuf->filepath[0] != '\0' ? IMA_SRC_FILE : IMA_SRC_GENERATED;

  Image *ima = image_alloc(bmain, std::nullopt, name, source, IMA_TYPE_IMAGE);

  if (!ima) {
    return nullptr;
  }

  BKE_image_replace_imbuf(ima, ibuf);

  return ima;
}

void BKE_image_replace_imbuf(Image *image, ImBuf *ibuf)
{
  BLI_assert(image->type == IMA_TYPE_IMAGE &&
             ELEM(image->source, IMA_SRC_FILE, IMA_SRC_GENERATED));

  BKE_image_free_buffers(image);

  imagecache_put(image, ImageCacheKey{}, ibuf);
  image_colorspace_from_imbuf(image, ibuf);

  /* Keep generated image type flags consistent with the image buffer. */
  if (image->source == IMA_SRC_GENERATED) {
    ImageTile *base_tile = BKE_image_get_tile(image, 0);
    if (ibuf->float_data()) {
      base_tile->gen_flag |= IMA_GEN_FLOAT;
    }
    else {
      base_tile->gen_flag &= ~IMA_GEN_FLOAT;
    }

    base_tile->gen_x = ibuf->x;
    base_tile->gen_y = ibuf->y;
  }

  /* Consider image dirty since its content can not be re-created unless the image is explicitly
   * saved. */
  IMB_mark_dirty(ibuf);
}

/** Encode image buffer to memory as PNG or EXR, returns null on failure. */
static ImagePackedFile *image_memorypack_imbuf(ImBuf *ibuf,
                                               int view,
                                               int tile_number,
                                               const char *filepath)
{
  ibuf->ftype = ibuf->float_data() ? IMB_FTYPE_OPENEXR : IMB_FTYPE_PNG;

  Vector<uint8_t> encoded = IMB_save_image_to_buffer(ibuf, ImBufFlags::ByteData);
  if (encoded.is_empty()) {
    CLOG_STR_ERROR(&LOG, "memory save for pack error");
    return nullptr;
  }

  auto *shared_data = new ImplicitSharedValue<Vector<uint8_t>>(std::move(encoded));
  PackedFile *pf = BKE_packedfile_new_from_memory(
      shared_data->data.data(), int(shared_data->data.size()), shared_data);

  ImagePackedFile *imapf = MEM_new<ImagePackedFile>("Image PackedFile");
  STRNCPY(imapf->filepath, filepath);
  imapf->packedfile = pf;
  imapf->view = view;
  imapf->tile_number = tile_number;
  return imapf;
}

bool BKE_image_memorypack(Image *ima, ReportList *reports)
{
  /* Not supported, this would need to write all passes to a multi-layer EXR. Return before
   * freeing the packed files, so they are not lost. */
  if (ima->type == IMA_TYPE_MULTILAYER) {
    BKE_reportf(
        reports, RPT_ERROR, "Cannot pack multi-layer image \"%s\" from memory", ima->id.name + 2);
    return false;
  }

  const int tot_viewfiles = image_num_viewfiles(ima);
  const bool is_tiled = (ima->source == IMA_SRC_TILED);
  const bool is_multiview = BKE_image_is_multiview(ima);
  ImageUser iuser{};
  BKE_imageuser_default(&iuser);
  char tiled_filepath[FILE_MAX];

  /* Encode all files before replacing the packed files, so they are kept if any fails. Buffers
   * that are not cached, for example freed after a timeout, are loaded from the packed files. */
  ListBaseT<ImagePackedFile> packedfiles = {nullptr, nullptr};
  Vector<ImBuf *> ibufs;
  bool ok = true;

  for (int view = 0; view < tot_viewfiles && ok; view++) {
    for (ImageTile &tile : ima->tiles) {
      ImageUser view_iuser = iuser;
      view_iuser.tile = is_tiled ? tile.tile_number : 0;
      view_iuser.view = view;
      view_iuser.flag &= ~IMA_SHOW_STEREO;
      ImBuf *ibuf = BKE_image_acquire_ibuf(ima, &view_iuser, nullptr);
      if (!ibuf) {
        ok = false;
        break;
      }
      ibufs.append(ibuf);

      const char *filepath = ibuf->filepath.c_str();
      if (is_tiled) {
        iuser.tile = tile.tile_number;
        BKE_image_user_file_path(&iuser, ima, tiled_filepath);
        filepath = tiled_filepath;
      }
      else if (is_multiview) {
        ImageView *iv = static_cast<ImageView *>(BLI_findlink(&ima->views, view));
        /* if the image was a R_IMF_VIEWS_STEREO_3D we force _L, _R suffices */
        if (ima->views_format == R_IMF_VIEWS_STEREO_3D) {
          const char *suffix[2] = {STEREO_LEFT_SUFFIX, STEREO_RIGHT_SUFFIX};
          BLI_path_suffix(MutableCStr(iv->filepath, FILE_MAX), suffix[view], "");
        }
        filepath = iv->filepath;
      }

      ImagePackedFile *imapf = image_memorypack_imbuf(ibuf, view, tile.tile_number, filepath);
      if (imapf == nullptr) {
        ok = false;
        break;
      }
      BLI_addtail(&packedfiles, imapf);
    }
  }

  if (!ok) {
    BKE_reportf(reports, RPT_ERROR, "Could not pack image \"%s\" to memory", ima->id.name + 2);
    image_free_packedfiles(packedfiles);
    for (ImBuf *ibuf : ibufs) {
      BKE_image_release_ibuf(ima, ibuf, nullptr);
    }
    return false;
  }

  image_free_packedfiles(ima->packedfiles);
  ima->packedfiles = packedfiles;
  for (ImBuf *ibuf : ibufs) {
    ibuf->userflags &= ~IB_BITMAPDIRTY;
    BKE_image_release_ibuf(ima, ibuf, nullptr);
  }

  if (is_multiview) {
    ima->views_format = R_IMF_VIEWS_INDIVIDUAL;
  }

  /* Images which were "generated" before packing should now be
   * treated as if they were saved as real files. */
  if (ima->source == IMA_SRC_GENERATED) {
    ima->source = IMA_SRC_FILE;
    ima->type = IMA_TYPE_IMAGE;
  }

  /* Clear the per-tile generated flag. Mirrors similar processing inside #BKE_image_save. */
  for (ImageTile &tile : ima->tiles) {
    tile.gen_flag &= ~IMA_GEN_TILE;
  }
  BKE_image_clear_autosave(ima);

  return true;
}

/** Pack image buffer to memory as PNG or EXR. */
static bool image_memorypack_imbuf_for_autosave(
    Image *ima, ImBuf *ibuf, int view, int tile_number, const char *filepath)
{
  ibuf->ftype = ibuf->float_data() ? IMB_FTYPE_OPENEXR : IMB_FTYPE_PNG;

  Vector<uint8_t> encoded = IMB_save_image_to_buffer(ibuf, ImBufFlags::ByteData);
  if (encoded.is_empty()) {
    CLOG_STR_ERROR(&LOG, "memory save for pack error");
    image_free_autosave_packedfiles(ima);
    return false;
  }

  auto *shared_data = new ImplicitSharedValue<Vector<uint8_t>>(std::move(encoded));
  PackedFile *pf = BKE_packedfile_new_from_memory(
      shared_data->data.data(), int(shared_data->data.size()), shared_data);

  ImagePackedFile *imapf = MEM_new<ImagePackedFile>("Image PackedFile");
  STRNCPY(imapf->filepath, filepath);
  imapf->packedfile = pf;
  imapf->view = view;
  imapf->tile_number = tile_number;
  BLI_addtail(&ima->autosave_packedfiles, imapf);

  /* We should not clear the dirty flag when auto-saving. */

  return true;
}

bool BKE_image_autosave_memorypack(Image *ima)
{
  bool ok = true;

  image_free_autosave_packedfiles(ima);

  const int tot_viewfiles = image_num_viewfiles(ima);
  const bool is_tiled = (ima->source == IMA_SRC_TILED);
  const bool is_multiview = BKE_image_is_multiview(ima);
  ImageUser iuser{};
  BKE_imageuser_default(&iuser);
  char tiled_filepath[FILE_MAX];

  for (int view = 0; view < tot_viewfiles; view++) {
    for (ImageTile &tile : ima->tiles) {
      const int key_view = is_multiview ? view : IMA_NO_VIEW;
      const int tile_number = is_tiled ? tile.tile_number : 0;
      ImBuf *ibuf = imagecache_get(
          ima, ImageCacheKey{.tile_number = tile_number, .view = key_view}, nullptr);
      if (!ibuf) {
        ok = false;
        break;
      }

      const char *filepath = ibuf->filepath.c_str();
      if (is_tiled) {
        iuser.tile = tile.tile_number;
        BKE_image_user_file_path(&iuser, ima, tiled_filepath);
        filepath = tiled_filepath;
      }
      else if (is_multiview) {
        ImageView *iv = static_cast<ImageView *>(BLI_findlink(&ima->views, view));
        /* if the image was a R_IMF_VIEWS_STEREO_3D we force _L, _R suffices */
        if (ima->views_format == R_IMF_VIEWS_STEREO_3D) {
          const char *suffix[2] = {STEREO_LEFT_SUFFIX, STEREO_RIGHT_SUFFIX};
          BLI_path_suffix(MutableCStr(iv->filepath, FILE_MAX), suffix[view], "");
        }
        filepath = iv->filepath;
      }

      ok = ok && image_memorypack_imbuf_for_autosave(ima, ibuf, view, tile.tile_number, filepath);
      IMB_freeImBuf(ibuf);
    }
  }

  if (is_multiview) {
    ima->views_format = R_IMF_VIEWS_INDIVIDUAL;
  }

  if (ok) {
    ima->flag |= IMA_AUTOSAVE_TEMPPACK;
  }

  return ok;
}

void BKE_image_packfiles(ReportList *reports, Image *ima, const char *basepath)
{
  const int tot_viewfiles = image_num_viewfiles(ima);

  ImageUser iuser{};
  BKE_imageuser_default(&iuser);
  for (int view = 0; view < tot_viewfiles; view++) {
    iuser.view = view;
    for (ImageTile &tile : ima->tiles) {
      iuser.tile = tile.tile_number;
      char filepath[FILE_MAX];
      BKE_image_user_file_path(&iuser, ima, filepath);

      ImagePackedFile *imapf = MEM_new<ImagePackedFile>("Image packed file");
      BLI_addtail(&ima->packedfiles, imapf);

      imapf->packedfile = BKE_packedfile_new(reports, filepath, basepath);
      imapf->view = view;
      imapf->tile_number = tile.tile_number;
      if (imapf->packedfile) {
        STRNCPY(imapf->filepath, filepath);
      }
      else {
        BLI_freelinkN(&ima->packedfiles, imapf);
      }
    }
  }

  BKE_image_clear_autosave(ima);
}

void BKE_image_packfiles_from_mem(ReportList *reports,
                                  Image *ima,
                                  char *data,
                                  const size_t data_len)
{
  const int tot_viewfiles = image_num_viewfiles(ima);

  if (tot_viewfiles != 1) {
    BKE_report(reports, RPT_ERROR, "Cannot pack multiview images from raw data currently...");
    MEM_delete_void(static_cast<void *>(data));
  }
  else if (ima->source == IMA_SRC_TILED) {
    BKE_report(reports, RPT_ERROR, "Cannot pack tiled images from raw data currently...");
    MEM_delete_void(static_cast<void *>(data));
  }
  else {
    BKE_image_free_packedfiles(ima);

    ImagePackedFile *imapf = MEM_new<ImagePackedFile>(__func__);
    BLI_addtail(&ima->packedfiles, imapf);
    imapf->packedfile = BKE_packedfile_new_from_memory(data, data_len);
    imapf->view = 0;
    imapf->tile_number = 1001;
    STRNCPY(imapf->filepath, ima->filepath);

    /* The image should not be marked as "generated" since image data was provided. */
    ImageTile *base_tile = BKE_image_get_tile(ima, 0);
    base_tile->gen_flag &= ~IMA_GEN_TILE;

    BKE_image_clear_autosave(ima);
  }
}

void BKE_image_packfile_ensure(
    Main *bmain, Image *image, ReportList *reports, const char *data, const int data_len)
{
  if (ID_IS_LINKED(image)) {
    BKE_reportf(reports, RPT_ERROR, "Cannot pack linked image '%s'", image->id.name + 2);
    return;
  }
  if (ELEM(image->type, IMA_TYPE_R_RESULT, IMA_TYPE_COMPOSITE)) {
    BKE_report(reports, RPT_ERROR, "Cannot pack render result or viewer node images");
    return;
  }
  const bool is_packed = BKE_image_has_packedfile(image);
  const bool is_dirty = BKE_image_is_dirty(image);

  if (is_packed && !is_dirty && !data) {
    /* Image is already packed and considered unmodified, do not attempt to repack it, since:
     * - Its original file may not be available anymore on the current FS.
     * - Repacking from the current runtime buffer will force the packedfile format to OpenEXR or
     *   PNG (see code of #image_memorypack_imbuf).
     *
     * See #152638.
     */
    BKE_report(reports, RPT_INFO, "Image is already packed");
    return;
  }

  if (data) {
    char *data_dup = static_cast<char *>(
        MEM_new_array_uninitialized(size_t(data_len), 1, __func__));
    memcpy(data_dup, data, size_t(data_len));
    BKE_image_packfiles_from_mem(reports, image, data_dup, size_t(data_len));
  }
  else if (is_dirty) {
    BKE_image_memorypack(image, reports);
  }
  else {
    BKE_image_free_packedfiles(image);
    BKE_image_packfiles(reports, image, ID_BLEND_PATH(bmain, &image->id));
  }
}

static uintptr_t image_mem_size(Image *image)
{
  uintptr_t size = 0;

  /* viewers have memory depending on other rules, has no valid rect pointer */
  if (image->source == IMA_SRC_VIEWER) {
    return 0;
  }

  std::scoped_lock lock(image->runtime->cache_mutex);

  if (image->runtime->cache != nullptr) {
    ImBufCacheIter *iter = IMB_cacheIter_new(image->runtime->cache);

    while (!IMB_cacheIter_done(iter)) {
      ImBuf *ibuf = IMB_cacheIter_getImBuf(iter);
      const ImageCacheKey *key = static_cast<const ImageCacheKey *>(
          IMB_cacheIter_getUserKey(iter));
      IMB_cacheIter_step(iter);
      if (ibuf == nullptr || key->udim_type != ImageUDIMTexture::None) {
        continue;
      }

      size += IMB_get_size_in_memory(ibuf);
    }
    IMB_cacheIter_free(iter);
  }

  return size;
}

void BKE_image_print_memlist(Main *bmain)
{
  Image *ima;
  uintptr_t size, totsize = 0;

  for (ima = bmain->images.first(); ima; ima = static_cast<Image *>(ima->id.next)) {
    totsize += image_mem_size(ima);
  }

  printf("\ntotal image memory len: %.3f MB\n", double(totsize) / double(1024 * 1024));

  for (ima = bmain->images.first(); ima; ima = static_cast<Image *>(ima->id.next)) {
    size = image_mem_size(ima);

    if (size) {
      printf("%s len: %.3f MB\n", ima->id.name + 2, double(size) / double(1024 * 1024));
    }
  }
}

static bool imagecache_check_dirty(ImBuf *ibuf, void * /*userkey*/, void * /*userdata*/)
{
  if (ibuf == nullptr) {
    return false;
  }
  return (ibuf->userflags & IB_BITMAPDIRTY) == 0;
}

void BKE_image_free_all_textures(Main *bmain)
{
#undef CHECK_FREED_SIZE

  Tex *tex;
  Image *ima;
#ifdef CHECK_FREED_SIZE
  uintptr_t tot_freed_size = 0;
#endif

  for (ima = bmain->images.first(); ima; ima = static_cast<Image *>(ima->id.next)) {
    ima->id.tag &= ~ID_TAG_DOIT;
  }

  for (tex = bmain->textures.first(); tex; tex = static_cast<Tex *>(tex->id.next)) {
    if (tex->ima) {
      tex->ima->id.tag |= ID_TAG_DOIT;
    }
  }

  for (ima = bmain->images.first(); ima; ima = static_cast<Image *>(ima->id.next)) {
    if (ima->runtime->cache && (ima->id.tag & ID_TAG_DOIT)) {
#ifdef CHECK_FREED_SIZE
      uintptr_t old_size = image_mem_size(ima);
#endif

      IMB_cache_cleanup(ima->runtime->cache, imagecache_check_dirty, nullptr);

#ifdef CHECK_FREED_SIZE
      tot_freed_size += old_size - image_mem_size(ima);
#endif
    }
  }
#ifdef CHECK_FREED_SIZE
  printf("%s: freed total %lu MB\n", __func__, tot_freed_size / (1024 * 1024));
#endif
}

static bool imagecache_check_free_anim(ImBuf *ibuf, void *userkey, void *userdata)
{
  if (ibuf == nullptr) {
    return true;
  }
  const ImageCacheKey *key = static_cast<const ImageCacheKey *>(userkey);
  const int except_frame = *static_cast<int *>(userdata);
  if (key->udim_type != ImageUDIMTexture::None) {
    return false;
  }
  return (ibuf->userflags & IB_BITMAPDIRTY) == 0 && (except_frame != key->frame);
}

void BKE_image_all_free_anim_ibufs(Main *bmain, int except_frame)
{
  Image *ima;

  for (ima = bmain->images.first(); ima; ima = static_cast<Image *>(ima->id.next)) {
    if (BKE_image_is_animated(ima)) {
      std::scoped_lock lock(ima->runtime->cache_mutex);
      if (ima->runtime->cache != nullptr) {
        IMB_cache_cleanup(ima->runtime->cache, imagecache_check_free_anim, &except_frame);
      }
    }
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Read and Write
 * \{ */

#define STAMP_NAME_SIZE ((MAX_ID_NAME - 2) + 16)
/* could allow access externally - 512 is for long names,
 * STAMP_NAME_SIZE is for id names, allowing them some room for description */
struct StampDataCustomField {
  StampDataCustomField *next, *prev;
  /* TODO(sergey): Think of better size here, maybe dynamically allocated even. */
  char key[512];
  char *value;
  /* TODO(sergey): Support non-string values. */
};

struct StampData {
  char file[512];
  char note[512];
  char date[512];
  char marker[512];
  char time[512];
  char frame[512];
  char frame_range[512];
  char camera[STAMP_NAME_SIZE];
  char cameralens[STAMP_NAME_SIZE];
  char scene[STAMP_NAME_SIZE];
  char strip[STAMP_NAME_SIZE];
  char rendertime[STAMP_NAME_SIZE];
  char memory[STAMP_NAME_SIZE];
  char hostname[512];

  /* Custom fields are used to put extra meta information header from render
   * engine to the result image.
   *
   * NOTE: This fields are not stamped onto the image. At least for now.
   */
  ListBaseT<StampDataCustomField> custom_fields;
};
#undef STAMP_NAME_SIZE

/**
 * \param do_prefix: Include a label like "File ", "Date ", etc. in the stamp data strings.
 * \param use_dynamic: Also include data that can change on a per-frame basis.
 */
static void stampdata(
    const Scene *scene, Object *camera, StampData *stamp_data, int do_prefix, bool use_dynamic)
{
  char text[256];
  tm *tl;
  time_t t;

  if (scene->r.stamp & R_STAMP_FILENAME) {
    const char *blendfile_path = BKE_main_blendfile_path_from_global();
    SNPRINTF_UTF8(stamp_data->file,
                  do_prefix ? "File %s" : "%s",
                  (blendfile_path[0] != '\0') ? blendfile_path : "<untitled>");
  }
  else {
    stamp_data->file[0] = '\0';
  }

  if (scene->r.stamp & R_STAMP_NOTE) {
    /* Never do prefix for Note */
    STRNCPY_UTF8(stamp_data->note, scene->r.stamp_udata);
  }
  else {
    stamp_data->note[0] = '\0';
  }

  if (scene->r.stamp & R_STAMP_DATE) {
    t = time(nullptr);
    tl = localtime(&t);
    SNPRINTF_UTF8(text,
                  "%04d/%02d/%02d %02d:%02d:%02d",
                  tl->tm_year + 1900,
                  tl->tm_mon + 1,
                  tl->tm_mday,
                  tl->tm_hour,
                  tl->tm_min,
                  tl->tm_sec);
    SNPRINTF_UTF8(stamp_data->date, do_prefix ? "Date %s" : "%s", text);
  }
  else {
    stamp_data->date[0] = '\0';
  }

  if (use_dynamic && scene->r.stamp & R_STAMP_MARKER) {
    const char *name = BKE_scene_find_last_marker_name(scene, scene->r.cfra);

    if (name) {
      STRNCPY_UTF8(text, name);
    }
    else {
      STRNCPY_UTF8(text, "<none>");
    }

    SNPRINTF_UTF8(stamp_data->marker, do_prefix ? "Marker %s" : "%s", text);
  }
  else {
    stamp_data->marker[0] = '\0';
  }

  if (use_dynamic && scene->r.stamp & R_STAMP_TIME) {
    const short timecode_style = USER_TIMECODE_SMPTE_FULL;
    BLI_timecode_string_from_time(
        text, 0, FRA2TIME(scene->r.cfra), scene->frames_per_second(), timecode_style);
    SNPRINTF_UTF8(stamp_data->time, do_prefix ? "Timecode %s" : "%s", text);
  }
  else {
    stamp_data->time[0] = '\0';
  }

  if (use_dynamic && scene->r.stamp & R_STAMP_FRAME) {
    char fmtstr[32];
    int digits = 1;

    if (scene->r.efra > 9) {
      digits = integer_digits_i(scene->r.efra);
    }

    SNPRINTF_UTF8(fmtstr, do_prefix ? "Frame %%0%di" : "%%0%di", digits);
    SNPRINTF_UTF8(stamp_data->frame, fmtstr, scene->r.cfra);
  }
  else {
    stamp_data->frame[0] = '\0';
  }

  if (scene->r.stamp & R_STAMP_FRAME_RANGE) {
    SNPRINTF_UTF8(stamp_data->frame_range,
                  do_prefix ? "Frame Range %d:%d" : "%d:%d",
                  scene->r.sfra,
                  scene->r.efra);
  }
  else {
    stamp_data->frame_range[0] = '\0';
  }

  if (use_dynamic && scene->r.stamp & R_STAMP_CAMERA) {
    SNPRINTF_UTF8(stamp_data->camera,
                  do_prefix ? "Camera %s" : "%s",
                  camera ? camera->id.name + 2 : "<none>");
  }
  else {
    stamp_data->camera[0] = '\0';
  }

  if (use_dynamic && scene->r.stamp & R_STAMP_CAMERALENS) {
    if (camera && camera->type == OB_CAMERA) {
      SNPRINTF_UTF8(text, "%.2f", ((Camera *)camera->data)->lens);
    }
    else {
      STRNCPY_UTF8(text, "<none>");
    }

    SNPRINTF_UTF8(stamp_data->cameralens, do_prefix ? "Lens %s" : "%s", text);
  }
  else {
    stamp_data->cameralens[0] = '\0';
  }

  if (scene->r.stamp & R_STAMP_SCENE) {
    SNPRINTF_UTF8(stamp_data->scene, do_prefix ? "Scene %s" : "%s", scene->id.name + 2);
  }
  else {
    stamp_data->scene[0] = '\0';
  }

  if (use_dynamic && scene->r.stamp & R_STAMP_SEQSTRIP) {
    const Strip *strip = seq::strip_topmost_get(scene, scene->r.cfra);

    if (strip) {
      STRNCPY_UTF8(text, strip->name + 2);
    }
    else {
      STRNCPY_UTF8(text, "<none>");
    }

    SNPRINTF_UTF8(stamp_data->strip, do_prefix ? "Strip %s" : "%s", text);
  }
  else {
    stamp_data->strip[0] = '\0';
  }

  {
    Render *re = RE_GetSceneRender(scene);
    RenderStats *stats = re ? RE_GetStats(re) : nullptr;

    if (use_dynamic && stats && (scene->r.stamp & R_STAMP_RENDERTIME)) {
      BLI_timecode_string_from_time_simple(text, stats->lastframetime);

      SNPRINTF_UTF8(stamp_data->rendertime, do_prefix ? "RenderTime %s" : "%s", text);
    }
    else {
      stamp_data->rendertime[0] = '\0';
    }

    if (use_dynamic && stats && (scene->r.stamp & R_STAMP_MEMORY)) {
      SNPRINTF_UTF8(stamp_data->memory, do_prefix ? "Peak Memory %dM" : "%dM", stats->mem_peak);
    }
    else {
      stamp_data->memory[0] = '\0';
    }
  }
  if (scene->r.stamp & R_STAMP_FRAME_RANGE) {
    SNPRINTF_UTF8(stamp_data->frame_range,
                  do_prefix ? "Frame Range %d:%d" : "%d:%d",
                  scene->r.sfra,
                  scene->r.efra);
  }
  else {
    stamp_data->frame_range[0] = '\0';
  }

  if (scene->r.stamp & R_STAMP_HOSTNAME) {
    char hostname[500]; /* sizeof(stamp_data->hostname) minus some bytes for a label. */
    BLI_hostname_get(hostname);
    SNPRINTF_UTF8(stamp_data->hostname, do_prefix ? "Hostname %s" : "%s", hostname);
  }
  else {
    stamp_data->hostname[0] = '\0';
  }
}

static void stampdata_from_template(StampData *stamp_data,
                                    const Scene *scene,
                                    const StampData *stamp_data_template,
                                    bool do_prefix)
{
  if (scene->r.stamp & R_STAMP_FILENAME) {
    SNPRINTF_UTF8(stamp_data->file, do_prefix ? "File %s" : "%s", stamp_data_template->file);
  }
  else {
    stamp_data->file[0] = '\0';
  }
  if (scene->r.stamp & R_STAMP_NOTE) {
    STRNCPY_UTF8(stamp_data->note, stamp_data_template->note);
  }
  else {
    stamp_data->note[0] = '\0';
  }
  if (scene->r.stamp & R_STAMP_DATE) {
    SNPRINTF_UTF8(stamp_data->date, do_prefix ? "Date %s" : "%s", stamp_data_template->date);
  }
  else {
    stamp_data->date[0] = '\0';
  }
  if (scene->r.stamp & R_STAMP_MARKER) {
    SNPRINTF_UTF8(stamp_data->marker, do_prefix ? "Marker %s" : "%s", stamp_data_template->marker);
  }
  else {
    stamp_data->marker[0] = '\0';
  }
  if (scene->r.stamp & R_STAMP_TIME) {
    SNPRINTF_UTF8(stamp_data->time, do_prefix ? "Timecode %s" : "%s", stamp_data_template->time);
  }
  else {
    stamp_data->time[0] = '\0';
  }
  if (scene->r.stamp & R_STAMP_FRAME) {
    SNPRINTF_UTF8(stamp_data->frame, do_prefix ? "Frame %s" : "%s", stamp_data_template->frame);
  }
  else {
    stamp_data->frame[0] = '\0';
  }
  if (scene->r.stamp & R_STAMP_FRAME_RANGE) {
    SNPRINTF_UTF8(stamp_data->frame_range,
                  do_prefix ? "Frame Range %s" : "%s",
                  stamp_data_template->frame_range);
  }
  else {
    stamp_data->frame_range[0] = '\0';
  }
  if (scene->r.stamp & R_STAMP_CAMERA) {
    SNPRINTF_UTF8(stamp_data->camera, do_prefix ? "Camera %s" : "%s", stamp_data_template->camera);
  }
  else {
    stamp_data->camera[0] = '\0';
  }
  if (scene->r.stamp & R_STAMP_CAMERALENS) {
    SNPRINTF_UTF8(
        stamp_data->cameralens, do_prefix ? "Lens %s" : "%s", stamp_data_template->cameralens);
  }
  else {
    stamp_data->cameralens[0] = '\0';
  }
  if (scene->r.stamp & R_STAMP_SCENE) {
    SNPRINTF_UTF8(stamp_data->scene, do_prefix ? "Scene %s" : "%s", stamp_data_template->scene);
  }
  else {
    stamp_data->scene[0] = '\0';
  }
  if (scene->r.stamp & R_STAMP_SEQSTRIP) {
    SNPRINTF_UTF8(stamp_data->strip, do_prefix ? "Strip %s" : "%s", stamp_data_template->strip);
  }
  else {
    stamp_data->strip[0] = '\0';
  }
  if (scene->r.stamp & R_STAMP_RENDERTIME) {
    SNPRINTF_UTF8(stamp_data->rendertime,
                  do_prefix ? "RenderTime %s" : "%s",
                  stamp_data_template->rendertime);
  }
  else {
    stamp_data->rendertime[0] = '\0';
  }
  if (scene->r.stamp & R_STAMP_MEMORY) {
    SNPRINTF_UTF8(
        stamp_data->memory, do_prefix ? "Peak Memory %s" : "%s", stamp_data_template->memory);
  }
  else {
    stamp_data->memory[0] = '\0';
  }
  if (scene->r.stamp & R_STAMP_HOSTNAME) {
    SNPRINTF_UTF8(
        stamp_data->hostname, do_prefix ? "Hostname %s" : "%s", stamp_data_template->hostname);
  }
  else {
    stamp_data->hostname[0] = '\0';
  }
}

void BKE_image_stamp_buf(Scene *scene,
                         Object *camera,
                         const StampData *stamp_data_template,
                         ImBuf *ibuf)
{
  StampData stamp_data;
  int w, h, pad;
  int x, y, y_ofs;
  int h_fixed;

  /* vars for calculating wordwrap */
  struct {
    ResultBLF info;
    rcti rect;
  } wrap;

  /* this could be an argument if we want to operate on non linear float imbuf's
   * for now though this is only used for renders which use scene settings */

#define TEXT_SIZE_CHECK(str, w, h) \
  ((str[0]) && ((void)(h = h_fixed), (w = int(BLF_width(style, str)))))

#define TEXT_SIZE_CHECK_WORD_WRAP(str, w, h) \
  ((str[0]) && (BLF_boundbox(style_wrap, str, &wrap.rect, &wrap.info), \
                (void)(h = h_fixed * wrap.info.lines), \
                (w = BLI_rcti_size_x(&wrap.rect))))

#define BUFF_MARGIN_X 2
#define BUFF_MARGIN_Y 1

  if (!ibuf->byte_data() && !ibuf->float_data()) {
    return;
  }

  bool do_prefix = (scene->r.stamp & R_STAMP_HIDE_LABELS) == 0;
  if (stamp_data_template == nullptr) {
    stampdata(scene, camera, &stamp_data, do_prefix, true);
  }
  else {
    stampdata_from_template(&stamp_data, scene, stamp_data_template, do_prefix);
  }

  /* TODO: do_versions. */
  if (scene->r.stamp_font_id < 8) {
    scene->r.stamp_font_id = 12;
  }

  BLFStyle style;
  style.fontid = BLF_builtin_mono_font();
  style.size = scene->r.stamp_font_id;

  BLFStyle style_wrap = style;
  style_wrap.flags |= BLF_WORD_WRAP;
  style_wrap.wrap_width = ibuf->x - (BUFF_MARGIN_X * 2);

  BLFBuffer buffer;
  buffer.float_data = ibuf->float_data_for_write();
  buffer.byte_data = ibuf->byte_data_for_write();
  buffer.size = int2(ibuf->x, ibuf->y);
  buffer.colorspace = ibuf->byte_buffer.colorspace;

  const auto draw_text =
      [&](const BLFStyle &text_style, const int text_x, const int text_y, const char *str) {
        BLFDrawParams params;
        params.position = float3(text_x, text_y, 0.0f);
        /* No conversion to scene linear needed, color is sRGB. */
        params.color = float4(scene->r.fg_stamp);
        BLF_draw_buffer(text_style, params, buffer, str);
      };

  const BLFMetrics metrics = BLF_metrics(style);
  pad = metrics.max_advance;

  /* use 'h_fixed' rather than 'h', aligns better */
  h_fixed = metrics.line_height;
  y_ofs = -metrics.descender;

  x = 0;
  y = ibuf->y;

  /* Background needs to be converted to scene linear. */
  float bg_stamp[4];
  IMB_colormanagement_srgb_to_scene_linear_v3(bg_stamp, scene->r.bg_stamp);
  bg_stamp[3] = scene->r.bg_stamp[3];

  if (TEXT_SIZE_CHECK(stamp_data.file, w, h)) {
    /* Top left corner */
    y -= h;

    /* also a little of space to the background. */
    IMB_rectfill_area(ibuf,
                      bg_stamp,
                      x - BUFF_MARGIN_X,
                      y - BUFF_MARGIN_Y,
                      w + BUFF_MARGIN_X,
                      y + h + BUFF_MARGIN_Y);

    /* and draw the text. */
    draw_text(style, x, y + y_ofs, stamp_data.file);

    /* the extra pixel for background. */
    y -= BUFF_MARGIN_Y * 2;
  }

  /* Top left corner, below File */
  if (TEXT_SIZE_CHECK(stamp_data.date, w, h)) {
    y -= h;

    /* and space for background. */
    IMB_rectfill_area(
        ibuf, bg_stamp, 0, y - BUFF_MARGIN_Y, w + BUFF_MARGIN_X, y + h + BUFF_MARGIN_Y);

    draw_text(style, x, y + y_ofs, stamp_data.date);

    /* the extra pixel for background. */
    y -= BUFF_MARGIN_Y * 2;
  }

  /* Top left corner, below File, Date */
  if (TEXT_SIZE_CHECK(stamp_data.rendertime, w, h)) {
    y -= h;

    /* and space for background. */
    IMB_rectfill_area(
        ibuf, bg_stamp, 0, y - BUFF_MARGIN_Y, w + BUFF_MARGIN_X, y + h + BUFF_MARGIN_Y);

    draw_text(style, x, y + y_ofs, stamp_data.rendertime);

    /* the extra pixel for background. */
    y -= BUFF_MARGIN_Y * 2;
  }

  /* Top left corner, below File, Date, Render-time */
  if (TEXT_SIZE_CHECK(stamp_data.memory, w, h)) {
    y -= h;

    /* and space for background. */
    IMB_rectfill_area(
        ibuf, bg_stamp, 0, y - BUFF_MARGIN_Y, w + BUFF_MARGIN_X, y + h + BUFF_MARGIN_Y);

    draw_text(style, x, y + y_ofs, stamp_data.memory);

    /* the extra pixel for background. */
    y -= BUFF_MARGIN_Y * 2;
  }

  /* Top left corner, below: File, Date, Render-time, Memory. */
  if (TEXT_SIZE_CHECK(stamp_data.hostname, w, h)) {
    y -= h;

    /* and space for background. */
    IMB_rectfill_area(
        ibuf, bg_stamp, 0, y - BUFF_MARGIN_Y, w + BUFF_MARGIN_X, y + h + BUFF_MARGIN_Y);

    draw_text(style, x, y + y_ofs, stamp_data.hostname);

    /* the extra pixel for background. */
    y -= BUFF_MARGIN_Y * 2;
  }

  /* Top left corner, below: File, Date, Memory, Render-time, Host-name. */
  if (TEXT_SIZE_CHECK_WORD_WRAP(stamp_data.note, w, h)) {
    y -= h;

    /* and space for background. */
    IMB_rectfill_area(
        ibuf, bg_stamp, 0, y - BUFF_MARGIN_Y, w + BUFF_MARGIN_X, y + h + BUFF_MARGIN_Y);

    draw_text(style_wrap, x, y + y_ofs + (h - h_fixed), stamp_data.note);
  }

  x = 0;
  y = 0;

  /* Bottom left corner, leaving space for timing */
  if (TEXT_SIZE_CHECK(stamp_data.marker, w, h)) {

    /* extra space for background. */
    IMB_rectfill_area(ibuf,
                      bg_stamp,
                      x - BUFF_MARGIN_X,
                      y - BUFF_MARGIN_Y,
                      w + BUFF_MARGIN_X,
                      y + h + BUFF_MARGIN_Y);

    /* and pad the text. */
    draw_text(style, x, y + y_ofs, stamp_data.marker);

    /* space width. */
    x += w + pad;
  }

  /* Left bottom corner */
  if (TEXT_SIZE_CHECK(stamp_data.time, w, h)) {

    /* extra space for background */
    IMB_rectfill_area(
        ibuf, bg_stamp, x - BUFF_MARGIN_X, y, x + w + BUFF_MARGIN_X, y + h + BUFF_MARGIN_Y);

    /* and pad the text. */
    draw_text(style, x, y + y_ofs, stamp_data.time);

    /* space width. */
    x += w + pad;
  }

  if (TEXT_SIZE_CHECK(stamp_data.frame, w, h)) {

    /* extra space for background. */
    IMB_rectfill_area(ibuf,
                      bg_stamp,
                      x - BUFF_MARGIN_X,
                      y - BUFF_MARGIN_Y,
                      x + w + BUFF_MARGIN_X,
                      y + h + BUFF_MARGIN_Y);

    /* and pad the text. */
    draw_text(style, x, y + y_ofs, stamp_data.frame);

    /* space width. */
    x += w + pad;
  }

  if (TEXT_SIZE_CHECK(stamp_data.frame_range, w, h)) {

    /* extra space for background. */
    IMB_rectfill_area(ibuf,
                      bg_stamp,
                      x - BUFF_MARGIN_X,
                      y - BUFF_MARGIN_Y,
                      x + w + BUFF_MARGIN_X,
                      y + h + BUFF_MARGIN_Y);

    /* and pad the text. */
    draw_text(style, x, y + y_ofs, stamp_data.frame_range);

    /* space width. */
    x += w + pad;
  }

  if (TEXT_SIZE_CHECK(stamp_data.camera, w, h)) {

    /* extra space for background. */
    IMB_rectfill_area(ibuf,
                      bg_stamp,
                      x - BUFF_MARGIN_X,
                      y - BUFF_MARGIN_Y,
                      x + w + BUFF_MARGIN_X,
                      y + h + BUFF_MARGIN_Y);
    draw_text(style, x, y + y_ofs, stamp_data.camera);

    /* space width. */
    x += w + pad;
  }

  if (TEXT_SIZE_CHECK(stamp_data.cameralens, w, h)) {

    /* extra space for background. */
    IMB_rectfill_area(ibuf,
                      bg_stamp,
                      x - BUFF_MARGIN_X,
                      y - BUFF_MARGIN_Y,
                      x + w + BUFF_MARGIN_X,
                      y + h + BUFF_MARGIN_Y);
    draw_text(style, x, y + y_ofs, stamp_data.cameralens);
  }

  if (TEXT_SIZE_CHECK(stamp_data.scene, w, h)) {

    /* Bottom right corner, with an extra space because the BLF API is too strict! */
    x = ibuf->x - w - 2;

    /* extra space for background. */
    IMB_rectfill_area(ibuf,
                      bg_stamp,
                      x - BUFF_MARGIN_X,
                      y - BUFF_MARGIN_Y,
                      x + w + BUFF_MARGIN_X,
                      y + h + BUFF_MARGIN_Y);

    /* and pad the text. */
    draw_text(style, x, y + y_ofs, stamp_data.scene);
  }

  if (TEXT_SIZE_CHECK(stamp_data.strip, w, h)) {

    /* Top right corner, with an extra space because the BLF API is too strict! */
    x = ibuf->x - w - pad;
    y = ibuf->y - h;

    /* extra space for background. */
    IMB_rectfill_area(ibuf,
                      bg_stamp,
                      x - BUFF_MARGIN_X,
                      y - BUFF_MARGIN_Y,
                      x + w + BUFF_MARGIN_X,
                      y + h + BUFF_MARGIN_Y);

    draw_text(style, x, y + y_ofs, stamp_data.strip);
  }

#undef TEXT_SIZE_CHECK
#undef TEXT_SIZE_CHECK_WORD_WRAP
#undef BUFF_MARGIN_X
#undef BUFF_MARGIN_Y
}

void BKE_render_result_stamp_info(Scene *scene,
                                  Object *camera,
                                  RenderResult *rr,
                                  bool allocate_only)
{
  StampData *stamp_data;

  if (!(scene && (scene->r.stamp & R_STAMP_ALL)) && !allocate_only) {
    return;
  }

  if (!rr->stamp_data) {
    stamp_data = MEM_new_zeroed<StampData>("RenderResult.stamp_data");
  }
  else {
    stamp_data = rr->stamp_data;
  }

  if (!allocate_only) {
    stampdata(scene, camera, stamp_data, 0, true);
  }

  if (!rr->stamp_data) {
    rr->stamp_data = stamp_data;
  }
}

StampData *BKE_stamp_info_from_scene_static(const Scene *scene)
{
  StampData *stamp_data;

  if (!(scene && (scene->r.stamp & R_STAMP_ALL))) {
    return nullptr;
  }

  /* Memory is allocated here (instead of by the caller) so that the caller
   * doesn't have to know the size of the StampData struct. */
  stamp_data = MEM_new_zeroed<StampData>(__func__);
  stampdata(scene, nullptr, stamp_data, 0, false);

  return stamp_data;
}

static const char *stamp_metadata_fields[] = {
    "File",
    "Note",
    "Date",
    "Marker",
    "Time",
    "Frame",
    "FrameRange",
    "Camera",
    "Lens",
    "Scene",
    "Strip",
    "RenderTime",
    "Memory",
    "Hostname",
    nullptr,
};

bool BKE_stamp_is_known_field(const char *field_name)
{
  int i = 0;
  while (stamp_metadata_fields[i] != nullptr) {
    if (STREQ(field_name, stamp_metadata_fields[i])) {
      return true;
    }
    i++;
  }
  return false;
}

void BKE_stamp_info_callback(void *data,
                             StampData *stamp_data,
                             StampCallback callback,
                             bool noskip)
{
  if ((callback == nullptr) || (stamp_data == nullptr)) {
    return;
  }

#define CALL(member, value_str) \
  if (noskip || stamp_data->member[0]) { \
    callback(data, value_str, MutableCStr(stamp_data->member)); \
  } \
  ((void)0)

  /* TODO(sergey): Use stamp_metadata_fields somehow, or make it more generic
   * meta information to avoid duplication. */
  CALL(file, "File");
  CALL(note, "Note");
  CALL(date, "Date");
  CALL(marker, "Marker");
  CALL(time, "Time");
  CALL(frame, "Frame");
  CALL(frame_range, "FrameRange");
  CALL(camera, "Camera");
  CALL(cameralens, "Lens");
  CALL(scene, "Scene");
  CALL(strip, "Strip");
  CALL(rendertime, "RenderTime");
  CALL(memory, "Memory");
  CALL(hostname, "Hostname");

  for (StampDataCustomField &custom_field : stamp_data->custom_fields) {
    if (noskip || custom_field.value[0]) {
      callback(
          data, custom_field.key, MutableCStr(custom_field.value, strlen(custom_field.value) + 1));
    }
  }

#undef CALL
}

static void stamp_data_add_custom_field(StampData *stamp_data, const char *key, const char *value)
{
  StampDataCustomField *field = MEM_new_uninitialized<StampDataCustomField>(
      "StampData Custom Field");
  STRNCPY_UTF8(field->key, key);
  field->value = BLI_strdup(value);
  BLI_addtail(&stamp_data->custom_fields, field);
}

void BKE_render_result_stamp_data(RenderResult *rr, const char *key, const char *value)
{
  if (rr->stamp_data == nullptr) {
    rr->stamp_data = MEM_new_zeroed<StampData>("RenderResult.stamp_data");
  }
  stamp_data_add_custom_field(rr->stamp_data, key, value);
}

StampData *BKE_stamp_data_copy(const StampData *stamp_data)
{
  if (stamp_data == nullptr) {
    return nullptr;
  }

  StampData *stamp_datan = MEM_dupalloc(stamp_data);
  BLI_duplicatelist(&stamp_datan->custom_fields, &stamp_data->custom_fields);

  for (StampDataCustomField &custom_fieldn : stamp_datan->custom_fields) {
    custom_fieldn.value = MEM_dupalloc(custom_fieldn.value);
  }

  return stamp_datan;
}

void BKE_stamp_data_free(StampData *stamp_data)
{
  if (stamp_data == nullptr) {
    return;
  }
  for (StampDataCustomField &custom_field : stamp_data->custom_fields) {
    MEM_delete(custom_field.value);
  }
  stamp_data->custom_fields.free_no_destruct();
  MEM_delete(stamp_data);
}

/* wrap for callback only */
static void metadata_set_field(void *data, const char *propname, MutableCStr propvalue)
{
  /* We know it is an `ImBuf *` because that's what we pass to #BKE_stamp_info_callback. */
  ImBuf *imbuf = static_cast<ImBuf *>(data);
  IMB_metadata_set_field(imbuf->metadata_for_write(), propname, propvalue.data());
}

static void metadata_get_field(void *data, const char *propname, MutableCStr propvalue)
{
  /* We know it is an `ImBuf *` because that's what we pass to #BKE_stamp_info_callback. */
  ImBuf *imbuf = static_cast<ImBuf *>(data);
  IMB_metadata_get_field(imbuf->metadata(), propname, propvalue);
}

void BKE_imbuf_stamp_info(const RenderResult *rr, ImBuf *ibuf)
{
  StampData *stamp_data = const_cast<StampData *>(rr->stamp_data);
  BKE_stamp_info_callback(ibuf, stamp_data, metadata_set_field, false);
}

static void metadata_copy_custom_fields(const char *field, const char *value, void *stamp_data_v)
{
  if (BKE_stamp_is_known_field(field)) {
    return;
  }
  stamp_data_add_custom_field(static_cast<StampData *>(stamp_data_v), field, value);
}

static void stamp_data_from_imbuf(StampData *stamp_data, ImBuf *ibuf)
{
  BKE_stamp_info_callback(ibuf, stamp_data, metadata_get_field, true);
  /* Copy render engine specific settings. */
  IMB_metadata_foreach(ibuf, metadata_copy_custom_fields, stamp_data);
}

void BKE_stamp_info_from_imbuf(RenderResult *rr, ImBuf *ibuf)
{
  if (rr->stamp_data == nullptr) {
    rr->stamp_data = MEM_new_zeroed<StampData>("RenderResult.stamp_data");
  }
  stamp_data_from_imbuf(rr->stamp_data, ibuf);
}

StampData *BKE_stamp_data_from_imbuf(ImBuf *ibuf)
{
  StampData *stamp_data = MEM_new_zeroed<StampData>("StampData");
  stamp_data_from_imbuf(stamp_data, ibuf);
  return stamp_data;
}

bool BKE_imbuf_alpha_test(ImBuf *ibuf)
{
  if (const float *buf = ibuf->float_data()) {
    for (size_t tot = IMB_get_pixel_count(ibuf); tot--; buf += 4) {
      if (buf[3] < 1.0f) {
        return true;
      }
    }
  }
  else if (const uchar *buf = ibuf->byte_data()) {
    for (size_t tot = IMB_get_pixel_count(ibuf); tot--; buf += 4) {
      if (buf[3] != 255) {
        return true;
      }
    }
  }

  return false;
}

bool BKE_imbuf_write(ImBuf *ibuf, const char *filepath, const ImageFormatData *imf)
{
  if (!BLI_file_ensure_parent_dir_exists(filepath)) {
    CLOG_ERROR(&LOG, "Couldn't create directory for file %s: %s", filepath, std::strerror(errno));
    return false;
  }

  BKE_image_format_to_imbuf(ibuf, imf);

  const bool ok = IMB_save_image(ibuf, filepath, ImBufFlags::ByteData);
  if (!ok && errno != 0) {
    perror(filepath);
  }

  return ok;
}

bool BKE_imbuf_write_as(ImBuf *ibuf,
                        const char *filepath,
                        const ImageFormatData *imf,
                        const bool save_copy)
{
  const eImbFileType ftype_back = ibuf->ftype;
  const ImbFormatOptions foptions_back = ibuf->foptions;
  const ImColorMode color_mode_back = ibuf->color_mode;

  ibuf->color_mode = imf->color_mode;

  bool ok = BKE_imbuf_write(ibuf, filepath, imf);

  if (save_copy) {
    /* note that we are not restoring _all_ settings */
    ibuf->color_mode = color_mode_back;
    ibuf->ftype = ftype_back;
    ibuf->foptions = foptions_back;
  }

  return ok;
}

bool BKE_imbuf_write_stamp(const Scene *scene,
                           const RenderResult *rr,
                           ImBuf *ibuf,
                           const char *filepath,
                           const ImageFormatData *imf)
{
  if (scene && scene->r.stamp & R_STAMP_ALL) {
    BKE_imbuf_stamp_info(rr, ibuf);
  }

  return BKE_imbuf_write(ibuf, filepath, imf);
}

MovieReader *openanim_noload(const char *filepath,
                             const ImBufFlags flags,
                             const int streamindex,
                             const bool keep_original_colorspace,
                             ColorManagedColorspaceSettings *colorspace_settings)
{
  MovieReader *anim;

  anim = MOV_open_file(
      filepath, flags, streamindex, keep_original_colorspace, colorspace_settings);
  return anim;
}

MovieReader *openanim(const char *filepath,
                      const ImBufFlags ibuf_flags,
                      const int streamindex,
                      const bool keep_original_colorspace,
                      ColorManagedColorspaceSettings *colorspace_settings)
{
  MovieReader *anim;
  ImBuf *ibuf;

  anim = MOV_open_file(
      filepath, ibuf_flags, streamindex, keep_original_colorspace, colorspace_settings);
  if (anim == nullptr) {
    return nullptr;
  }

  ibuf = MOV_decode_frame(anim, 0, IMB_PROXY_NONE);
  if (ibuf == nullptr) {
    const char *reason;
    if (!BLI_exists(filepath)) {
      reason = "file doesn't exist";
    }
    else {
      reason = "not an anim";
    }
    CLOG_INFO(&LOG, "unable to load anim, %s: %s", reason, filepath);

    MOV_close(anim);
    return nullptr;
  }
  IMB_freeImBuf(ibuf);

  return anim;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name New Image API
 * \{ */

/* Notes about Image storage
 * - packedfile
 *   -> written in .blend
 * - filename
 *   -> written in .blend
 * - movie
 *   -> comes from packedfile or filename
 * - renderresult
 *   -> comes from packedfile or filename
 * - listbase
 *   -> ibufs from EXR-handle.
 * - flip-book array
 *   -> ibufs come from movie, temporary renderresult or sequence
 * - ibuf
 *   -> comes from packedfile or filename or generated
 */

static eImageRenderStage image_render_stage_resolve(Scene *scene, const eImageRenderStage stage)
{
  if (stage == IMA_RENDER_STAGE_SEQUENCER || scene == nullptr) {
    return stage;
  }

  /* Rendering a scene that uses the sequencer renders only its strips, not view layers. */
  if (RE_seq_render_active(scene, &scene->r)) {
    return IMA_RENDER_STAGE_SEQUENCER;
  }
  if (stage != IMA_RENDER_STAGE_COMPOSITOR) {
    return stage;
  }

  const bool has_composite = bke::compositor::is_enabled(*scene,
                                                         bke::compositor::ExecutionMode::Render) ||
                             bke::compositor::is_enabled(*scene,
                                                         bke::compositor::ExecutionMode::Preview);
  return has_composite ? IMA_RENDER_STAGE_COMPOSITOR : IMA_RENDER_STAGE_LAYERS;
}

eImageRenderStage BKE_image_user_render_stage(const Image *ima, const ImageUser *iuser)
{
  return image_render_stage_resolve(BKE_image_owner_scene(ima),
                                    iuser ? iuser->render_stage : IMA_RENDER_STAGE_COMPOSITOR);
}

eImageRenderStage BKE_image_space_render_stage(const SpaceImage *sima)
{
  return image_render_stage_resolve(sima->iuser_scene, sima->iuser.render_stage);
}

bool BKE_image_space_shows_viewer(const SpaceImage *sima)
{
  if (!(sima->flag & SI_RENDER_VIEWER) || sima->iuser_scene == nullptr ||
      BKE_image_space_render_stage(sima) != IMA_RENDER_STAGE_COMPOSITOR)
  {
    return false;
  }

  switch (sima->render_display_compositor) {
    case SI_RENDER_DISPLAY_COMPOSITOR_ACTIVE_VIEWER:
      /* Without an active viewer node, the compositor writes its output as viewer. Show the
       * render result while rendering always, to see its progress. */
      return !G.is_rendering;
    case SI_RENDER_DISPLAY_COMPOSITOR_OUTPUT:
      return false;
  }
  return false;
}

Image *BKE_image_space_image_get(const SpaceImage *sima)
{
  if (sima->flag & SI_RENDER_VIEWER) {
    if (sima->iuser_scene == nullptr) {
      return nullptr;
    }
    return BKE_image_space_shows_viewer(sima) ? BKE_image_scene_viewer_get(sima->iuser_scene) :
                                                BKE_image_scene_render_get(sima->iuser_scene);
  }
  return sima->image;
}

static Image *image_scene_runtime_create(Scene *scene, const char *name, const eImageType type)
{
  Image *ima = static_cast<Image *>(
      BKE_libblock_alloc_in_lib(nullptr, std::nullopt, ID_IM, name, LIB_ID_CREATE_NO_MAIN));
  image_init(ima, IMA_SRC_VIEWER, type);
  ima->runtime->owner_scene = scene;
  return ima;
}

void BKE_image_scene_images_create(Scene *scene)
{
  BLI_assert(scene->runtime->render_image == nullptr && scene->runtime->viewer_image == nullptr);
  scene->runtime->render_image = image_scene_runtime_create(
      scene, "Render Result", IMA_TYPE_R_RESULT);
  scene->runtime->viewer_image = image_scene_runtime_create(
      scene, "Viewer Node", IMA_TYPE_COMPOSITE);
}

Image *BKE_image_scene_render_get(const Scene *scene)
{
  return scene->runtime->render_image;
}

Image *BKE_image_scene_viewer_get(const Scene *scene)
{
  return scene->runtime->viewer_image;
}

Image *BKE_image_scene_image_get_by_name(Main *bmain, const StringRef name)
{
  /* Scene of the active window, which matches the context scene in most cases.
   * This function only exist for Python API approximate backwards compatibility. */
  const Scene *scene = nullptr;
  if (const wmWindowManager *wm = bmain->wm.first()) {
    const wmWindow *win = (wm->runtime && wm->runtime->winactive) ? wm->runtime->winactive :
                                                                    wm->windows.first();
    if (win) {
      scene = win->scene;
    }
  }
  if (scene == nullptr) {
    scene = bmain->scenes.first();
  }
  if (scene == nullptr) {
    return nullptr;
  }

  if (name == "Render Result") {
    return BKE_image_scene_render_get(scene);
  }
  if (name == "Viewer Node") {
    return BKE_image_scene_viewer_get(scene);
  }
  return nullptr;
}

Scene *BKE_image_owner_scene(const Image *ima)
{
  return ima->runtime->owner_scene;
}

void BKE_image_free_runtime(Image *ima)
{
  image_free_data(&ima->id);
  BKE_libblock_free_data(&ima->id, true);
  BKE_libblock_free_data_py(&ima->id);
  MEM_delete(ima);
}

void BKE_image_foreach(Main &bmain, const FunctionRef<void(Image &ima)> fn)
{
  for (Image &ima : bmain.images) {
    fn(ima);
  }

  for (Scene &scene : bmain.scenes) {
    if (Image *ima = BKE_image_scene_render_get(&scene)) {
      fn(*ima);
    }
    if (Image *ima = BKE_image_scene_viewer_get(&scene)) {
      fn(*ima);
    }
  }
}

static void image_viewer_create_views(const RenderData *rd, Image *ima)
{
  if ((rd->scemode & R_MULTIVIEW) == 0) {
    image_add_view(ima, "", "");
  }
  else {
    for (SceneRenderView &srv : rd->views) {
      if (BKE_scene_multiview_is_render_view_active(rd, &srv) == false) {
        continue;
      }
      image_add_view(ima, srv.name, "");
    }
  }
}

/* Returns true if the views of the given image match the actives views in the given render data.
 * Returns false otherwise to indicate that the image views should be recreated to make them match
 * the render data. */
static bool image_views_match_render_views(const Image *image, const RenderData *render_data)
{
  /* The number of views in the image do not match the number of active views in the render
   * data. */
  const int number_of_active_views = BKE_scene_multiview_num_views_get(render_data);
  if (image->views.count() != number_of_active_views) {
    return false;
  }

  /* If the render data is not multi-view, then a single unnamed view should exist in the image,
   * otherwise, the views don't match. We don't have to check that a single view exist, since this
   * is handled by the check above for the number of views. */
  if (!(render_data->scemode & R_MULTIVIEW)) {
    const ImageView *image_view = image->views.first();
    /* If the view is unnamed, the views match, otherwise, they don't. */
    return image_view->name[0] == '\0';
  }

  /* The render data is multi-view, so we need to check that for every view in the image, a
   * corresponding active render view with the same name exists, noting that they may not
   * necessarily be in the same order. */
  for (ImageView &image_view : image->views) {
    SceneRenderView *scene_render_view = static_cast<SceneRenderView *>(
        BLI_findstring(&render_data->views, image_view.name, offsetof(SceneRenderView, name)));
    /* A render view doesn't exist for that image view with the same name, so the views don't
     * match. */
    if (!scene_render_view) {
      return false;
    }

    /* A render view exists for that image view with the same name, but it is disabled, so the
     * views don't match. */
    if (!BKE_scene_multiview_is_render_view_active(render_data, scene_render_view)) {
      return false;
    }
  }

  return true;
}

void BKE_image_ensure_viewer_views(const RenderData *rd, Image *ima, ImageUser *iuser)
{
  BLI_thread_lock(LOCK_DRAW_IMAGE);

  if (!BKE_scene_multiview_is_stereo3d(rd)) {
    iuser->flag &= ~IMA_SHOW_STEREO;
  }

  if (!image_views_match_render_views(ima, rd)) {
    std::scoped_lock lock(ima->runtime->cache_mutex);

    image_free_cached_frames(ima);
    BKE_image_free_views(ima);

    /* add new views */
    image_viewer_create_views(rd, ima);
  }

  BLI_thread_unlock(LOCK_DRAW_IMAGE);
}

static void image_walk_ntree_all_users(
    bNodeTree *ntree,
    ID *id,
    void *customdata,
    void callback(Image *ima, ID *iuser_id, ImageUser *iuser, void *customdata))
{
  switch (ntree->type) {
    case NTREE_SHADER:
      for (bNode *node : ntree->all_nodes()) {
        if (node->id) {
          if (node->type_legacy == SH_NODE_TEX_IMAGE) {
            NodeTexImage *tex = static_cast<NodeTexImage *>(node->storage);
            Image *ima = id_cast<Image *>(node->id);
            callback(ima, id, &tex->iuser, customdata);
          }
          if (node->type_legacy == SH_NODE_TEX_ENVIRONMENT) {
            NodeTexImage *tex = static_cast<NodeTexImage *>(node->storage);
            Image *ima = id_cast<Image *>(node->id);
            callback(ima, id, &tex->iuser, customdata);
          }
        }
      }
      break;
    case NTREE_TEXTURE:
      for (bNode *node : ntree->all_nodes()) {
        if (node->id && node->type_legacy == TEX_NODE_IMAGE) {
          Image *ima = id_cast<Image *>(node->id);
          ImageUser *iuser = static_cast<ImageUser *>(node->storage);
          callback(ima, id, iuser, customdata);
        }
      }
      break;
    case NTREE_COMPOSIT:
      for (bNode *node : ntree->all_nodes()) {
        if (node->id && node->type_legacy == CMP_NODE_IMAGE) {
          Image *ima = id_cast<Image *>(node->id);
          ImageUser *iuser = static_cast<ImageUser *>(node->storage);
          callback(ima, id, iuser, customdata);
        }
        if (node->type_legacy == CMP_NODE_CRYPTOMATTE) {
          CMPNodeCryptomatteSource source = static_cast<CMPNodeCryptomatteSource>(node->custom1);
          if (source == CMP_NODE_CRYPTOMATTE_SOURCE_IMAGE) {
            Image *image = id_cast<Image *>(node->id);
            ImageUser *image_user = &static_cast<NodeCryptomatte *>(node->storage)->iuser;
            callback(image, id, image_user, customdata);
          }
        }
      }
      break;
    case NTREE_GEOMETRY:
    case NTREE_CUSTOM:
    case NTREE_UNDEFINED:
      break;
  }
}

static void image_walk_gpu_materials(
    ID *id,
    ListBaseT<LinkData> *gpu_materials,
    void *customdata,
    void callback(Image *ima, ID *iuser_id, ImageUser *iuser, void *customdata))
{
  for (LinkData &link : *gpu_materials) {
    GPUMaterial *gpu_material = static_cast<GPUMaterial *>(link.data);
    ListBaseT<GPUMaterialTexture> textures = GPU_material_textures(gpu_material);
    for (GPUMaterialTexture &gpu_material_texture : textures) {
      if (gpu_material_texture.iuser_available) {
        callback(gpu_material_texture.ima, id, &gpu_material_texture.iuser, customdata);
      }
    }
  }
}

static void image_walk_id_all_users(
    ID *id,
    bool skip_nested_nodes,
    void *customdata,
    void callback(Image *ima, ID *iuser_id, ImageUser *iuser, void *customdata))
{
  switch (GS(id->name)) {
    case ID_OB: {
      Object *ob = id_cast<Object *>(id);
      if (ob->empty_drawtype == OB_EMPTY_IMAGE && ob->data) {
        callback(id_cast<Image *>(ob->data), &ob->id, ob->iuser, customdata);
      }
      break;
    }
    case ID_MA: {
      Material *ma = id_cast<Material *>(id);
      if (ma->nodetree && !skip_nested_nodes) {
        image_walk_ntree_all_users(ma->nodetree, &ma->id, customdata, callback);
      }
      image_walk_gpu_materials(id, &ma->gpumaterial, customdata, callback);
      break;
    }
    case ID_LA: {
      Light *light = id_cast<Light *>(id);
      if (light->nodetree && !skip_nested_nodes) {
        image_walk_ntree_all_users(light->nodetree, &light->id, customdata, callback);
      }
      break;
    }
    case ID_WO: {
      World *world = id_cast<World *>(id);
      if (world->nodetree && !skip_nested_nodes) {
        image_walk_ntree_all_users(world->nodetree, &world->id, customdata, callback);
      }
      image_walk_gpu_materials(id, &world->gpumaterial, customdata, callback);
      break;
    }
    case ID_TE: {
      Tex *tex = id_cast<Tex *>(id);
      if (tex->type == TEX_IMAGE && tex->ima) {
        callback(tex->ima, &tex->id, &tex->iuser, customdata);
      }
      if (tex->nodetree && tex->use_nodes && !skip_nested_nodes) {
        image_walk_ntree_all_users(tex->nodetree, &tex->id, customdata, callback);
      }
      break;
    }
    case ID_NT: {
      bNodeTree *ntree = id_cast<bNodeTree *>(id);
      image_walk_ntree_all_users(ntree, &ntree->id, customdata, callback);
      break;
    }
    case ID_CA: {
      Camera *cam = id_cast<Camera *>(id);
      for (CameraBGImage &bgpic : cam->bg_images) {
        callback(bgpic.ima, &cam->id, &bgpic.iuser, customdata);
      }
      break;
    }
    case ID_WM: {
      wmWindowManager *wm = id_cast<wmWindowManager *>(id);
      for (wmWindow &win : wm->windows) {
        const bScreen *screen = BKE_workspace_active_screen_get(win.workspace_hook);

        for (ScrArea &area : screen->areabase) {
          if (area.spacetype == SPACE_IMAGE) {
            SpaceImage *sima = area.spacedata.first_as<SpaceImage>();
            callback(BKE_image_space_image_get(sima), nullptr, &sima->iuser, customdata);
          }
        }
      }
      break;
    }
    default:
      break;
  }
}

void BKE_image_walk_all_users(
    const Main *mainp,
    void *customdata,
    void callback(Image *ima, ID *iuser_id, ImageUser *iuser, void *customdata))
{
  for (Scene *scene = mainp->scenes.first(); scene; scene = static_cast<Scene *>(scene->id.next)) {
    image_walk_id_all_users(&scene->id, false, customdata, callback);
  }

  for (Object *ob = mainp->objects.first(); ob; ob = static_cast<Object *>(ob->id.next)) {
    image_walk_id_all_users(&ob->id, false, customdata, callback);
  }

  for (bNodeTree *ntree = mainp->nodetrees.first(); ntree;
       ntree = static_cast<bNodeTree *>(ntree->id.next))
  {
    image_walk_id_all_users(&ntree->id, false, customdata, callback);
  }

  for (Material *ma = mainp->materials.first(); ma; ma = static_cast<Material *>(ma->id.next)) {
    image_walk_id_all_users(&ma->id, false, customdata, callback);
  }

  for (Light *light = mainp->lights.first(); light; light = static_cast<Light *>(light->id.next)) {
    image_walk_id_all_users(&light->id, false, customdata, callback);
  }

  for (World *world = mainp->worlds.first(); world; world = static_cast<World *>(world->id.next)) {
    image_walk_id_all_users(&world->id, false, customdata, callback);
  }

  for (Tex *tex = mainp->textures.first(); tex; tex = static_cast<Tex *>(tex->id.next)) {
    image_walk_id_all_users(&tex->id, false, customdata, callback);
  }

  for (Camera *cam = mainp->cameras.first(); cam; cam = static_cast<Camera *>(cam->id.next)) {
    image_walk_id_all_users(&cam->id, false, customdata, callback);
  }
  /* Only ever 1 `wm`. */
  for (wmWindowManager *wm = mainp->wm.first(); wm;
       wm = static_cast<wmWindowManager *>(wm->id.next))
  {
    image_walk_id_all_users(&wm->id, false, customdata, callback);
  }
}

static void image_tag_frame_recalc(Image *ima, ID *iuser_id, ImageUser *iuser, void *customdata)
{
  Image *changed_image = static_cast<Image *>(customdata);

  if (ima == changed_image && BKE_image_is_animated(ima)) {
    iuser->flag |= IMA_NEED_FRAME_RECALC;

    if (iuser_id) {
      /* Must copy image user changes to evaluated data-block. */
      DEG_id_tag_update(iuser_id, ID_RECALC_SYNC_TO_EVAL);
    }
  }
}

static void image_tag_reload(Image *ima, ID *iuser_id, ImageUser * /*iuser*/, void *customdata)
{
  Image *changed_image = static_cast<Image *>(customdata);

  if (ima == changed_image) {
    if (iuser_id) {
      /* Must copy image user changes to evaluated data-block. */
      DEG_id_tag_update(iuser_id, ID_RECALC_SYNC_TO_EVAL);
    }
  }
}

void BKE_imageuser_default(ImageUser *iuser)
{
  *iuser = ImageUser{};
  iuser->frames = 100;
  iuser->sfra = 1;
}

/**
 * Build #Image.layers from the header of a multi-layer EXR file, without reading pixels.
 * The caller must hold the cache mutex.
 */
static void image_ensure_layers_from_header(Image *ima, const ImageUser *iuser)
{
  if (image_has_layers(ima) || !ELEM(ima->type, IMA_TYPE_IMAGE, IMA_TYPE_MULTILAYER) ||
      !ELEM(ima->source, IMA_SRC_FILE, IMA_SRC_SEQUENCE, IMA_SRC_TILED))
  {
    return;
  }

  /* Avoid file access for other image types, packed files keep their original path. */
  const char **exr_extensions = IMB_ftype_file_extensions(IMB_FTYPE_OPENEXR);
  if (exr_extensions == nullptr || !BLI_path_extension_check_array(ima->filepath, exr_extensions))
  {
    return;
  }

  /* Loaded buffers would be freed when the file turned into a multi-layer EXR on disk. */
  if (ima->runtime->cache != nullptr) {
    return;
  }

  /* The image user frame may not be computed yet, while the file path of a sequence is one of
   * its frames, e.g. the one picked when opening. */
  ImageUser header_iuser;
  if (iuser) {
    header_iuser = *iuser;
  }
  else {
    BKE_imageuser_default(&header_iuser);
  }
  if (ima->source == IMA_SRC_SEQUENCE) {
    header_iuser.framenr = BKE_image_sequence_guess_offset(ima);
  }

  bool cache_ibuf;
  load_image_single(ima,
                    &header_iuser,
                    header_iuser.framenr,
                    ImageCacheKey{},
                    0,
                    BKE_image_has_packedfile(ima),
                    ima->source == IMA_SRC_SEQUENCE,
                    true,
                    &cache_ibuf);
}

/** #BKE_image_init_imageuser, with the cache mutex held. */
static void image_init_imageuser(Image *ima, ImageUser *iuser)
{
  /* Legacy indices are for the previously assigned image, while names can match. */
  iuser->layer = iuser->pass = 0;

  image_ensure_layers_from_header(ima, iuser);

  /* Fix the layer and pass names when the layers are known, keeping the current names if the
   * image has them. Otherwise the names select a layer and pass when used. */
  const ImageLayer *layer = image_has_layers(ima) ? image_user_find_layer(ima, iuser) : nullptr;
  if (layer == nullptr) {
    return;
  }
  const ImagePass *pass = image_user_find_pass(ima, layer, iuser);
  STRNCPY(iuser->layer_name, layer->name);
  STRNCPY(iuser->pass_name, pass ? pass->name : "");
  iuser->layer = iuser->pass = 0;
}

void BKE_image_init_imageuser(Image *ima, ImageUser *iuser)
{
  std::scoped_lock lock(ima->runtime->cache_mutex);
  image_init_imageuser(ima, iuser);
}

static void image_free_tile(Image *ima, ImageTile *tile)
{
  /* UDIM tiles are packed into an atlas for the GPU, so need to free all. */
  BKE_image_free_gpu_udim_textures(ima);

  /* Remove all views and multilayer passes of the tile. */
  if (ima->runtime->cache != nullptr) {
    int tile_number = tile->tile_number;
    IMB_cache_cleanup(
        ima->runtime->cache,
        [](ImBuf * /*ibuf*/, void *userkey, void *userdata) {
          const ImageCacheKey *key = static_cast<const ImageCacheKey *>(userkey);
          const int tile_number = *static_cast<int *>(userdata);
          return key->udim_type == ImageUDIMTexture::None && key->tile_number == tile_number;
        },
        &tile_number);
  }
}

static bool image_remove_tile(Image *ima, ImageTile *tile)
{
  if (ima->tiles.is_single()) {
    /* Can't remove the last remaining tile. */
    return false;
  }

  image_free_tile(ima, tile);
  BLI_remlink(&ima->tiles, tile);
  MEM_delete(tile);

  return true;
}

static void image_remove_all_tiles(Image *ima)
{
  /* Remove all but the final tile. */
  while (image_remove_tile(ima, ima->tiles.last())) {
    ;
  }
}

void BKE_image_signal(Main *bmain, Image *ima, ImageUser *iuser, int signal)
{
  if (ima == nullptr) {
    return;
  }

  ima->runtime->cache_mutex.lock();

  switch (signal) {
    case IMA_SIGNAL_FREE:
      BKE_image_free_buffers(ima);
      break;
    case IMA_SIGNAL_SRC_CHANGE:
      if (ima->type == IMA_TYPE_UV_TEST) {
        if (ima->source != IMA_SRC_GENERATED) {
          ima->type = IMA_TYPE_IMAGE;
        }
      }

      if (ima->source == IMA_SRC_GENERATED) {
        ImageTile *base_tile = BKE_image_get_tile(ima, 0);
        if (base_tile->gen_x == 0 || base_tile->gen_y == 0) {
          ImBuf *ibuf = imagecache_get(ima, ImageCacheKey{}, nullptr);
          if (ibuf) {
            base_tile->gen_x = ibuf->x;
            base_tile->gen_y = ibuf->y;
            IMB_freeImBuf(ibuf);
          }
        }

        /* Changing source type to generated will likely change file format
         * used by generated image buffer. Saving different file format to
         * the old name might confuse other applications.
         *
         * Here we ensure original image path wouldn't be used when saving
         * generated image.
         */
        ima->filepath[0] = '\0';
      }

      if (ima->source != IMA_SRC_TILED) {
        /* Free all but the first tile. */
        image_remove_all_tiles(ima);

        /* If this used to be a UDIM image, get the concrete filepath associated
         * with the remaining tile and use that as the new filepath. */
        ImageTile *base_tile = BKE_image_get_tile(ima, 0);
        if (BKE_image_is_filename_tokenized(ima->filepath)) {
          const bool was_relative = BLI_path_is_rel(ima->filepath);

          eUDIM_TILE_FORMAT tile_format;
          char *udim_pattern = BKE_image_get_tile_strformat(ima->filepath, &tile_format);
          BKE_image_set_filepath_from_tile_number(
              ima->filepath, udim_pattern, tile_format, base_tile->tile_number);
          MEM_delete(udim_pattern);

          if (was_relative) {
            const char *relbase = ID_BLEND_PATH(bmain, &ima->id);
            BLI_path_rel(ima->filepath, relbase);
          }
        }

        /* If the remaining tile was not number 1001, we need to reassign it so that
         * ibuf lookups from the cache still succeed. */
        base_tile->tile_number = 1001;
      }
      else {
        /* When changing to UDIM, attempt to tokenize the filepath. */
        BKE_image_ensure_tile_token(ima->filepath);
      }

      BKE_image_free_buffers(ima);
      if (ima->type != IMA_TYPE_R_RESULT) {
        image_layers_replace(ima, {});
      }

      if (iuser) {
        image_tag_frame_recalc(ima, nullptr, iuser, ima);
      }
      BKE_image_walk_all_users(bmain, ima, image_tag_frame_recalc);

      break;

    case IMA_SIGNAL_RELOAD:
      /* try to repack file */
      if (BKE_image_has_packedfile(ima)) {
        const int tot_viewfiles = image_num_viewfiles(ima);

        if (!image_packedfiles_complete(ima, tot_viewfiles)) {
          /* in case there are new available files to be loaded */
          BKE_image_free_packedfiles(ima);
          BKE_image_packfiles(nullptr, ima, ID_BLEND_PATH(bmain, &ima->id));
        }
        else {
          for (ImagePackedFile &imapf : ima->packedfiles) {
            PackedFile *pf;
            pf = BKE_packedfile_new(nullptr, imapf.filepath, ID_BLEND_PATH(bmain, &ima->id));
            if (pf) {
              BKE_packedfile_free(imapf.packedfile);
              imapf.packedfile = pf;
            }
            else {
              printf("ERROR: Image \"%s\" not available. Keeping packed image\n", imapf.filepath);
            }
          }
        }

        if (BKE_image_has_packedfile(ima)) {
          BKE_image_free_buffers(ima);
        }
      }
      else {
        BKE_image_free_buffers(ima);
      }

      if (ima->type != IMA_TYPE_R_RESULT) {
        image_layers_replace(ima, {});
      }

      if (ima->source == IMA_SRC_TILED) {
        ListBaseT<LinkData> new_tiles = {nullptr, nullptr};
        int new_start, new_range;

        char filepath[FILE_MAX];
        STRNCPY(filepath, ima->filepath);
        BLI_path_abs(filepath, ID_BLEND_PATH_FROM_GLOBAL(&ima->id));
        bool result = BKE_image_get_tile_info(filepath, &new_tiles, &new_start, &new_range);
        if (result) {
          /* Because the prior and new list of tiles are both sparse sequences, we need to be sure
           * to account for how the two sets might or might not overlap. To be complete, we start
           * the refresh process by clearing all existing tiles, stopping when there's only 1 tile
           * left. */
          image_remove_all_tiles(ima);

          ImageTile *base_tile = BKE_image_get_tile(ima, 0);
          int remaining_tile_number = base_tile->tile_number;
          bool needs_final_cleanup = true;

          /* Add in all the new tiles. As the image is proven to be on disk at this point, remove
           * the generation flag from the remaining tile in case this was previously a generated
           * image. */
          base_tile->gen_flag &= ~IMA_GEN_TILE;
          for (LinkData &new_tile : new_tiles) {
            int new_tile_number = POINTER_AS_INT(new_tile.data);
            BKE_image_add_tile(ima, new_tile_number, nullptr);
            if (new_tile_number == remaining_tile_number) {
              needs_final_cleanup = false;
            }
          }

          /* Final cleanup if the prior remaining tile was never encountered in the new list. */
          if (needs_final_cleanup) {
            BKE_image_remove_tile(ima, BKE_image_get_tile(ima, remaining_tile_number));
          }
        }
        new_tiles.free_no_destruct();
      }
      else if (ima->filepath[0] != '\0') {
        /* If the filepath is set at this point remove the generation flag. */
        ImageTile *base_tile = BKE_image_get_tile(ima, 0);
        base_tile->gen_flag &= ~IMA_GEN_TILE;
      }

      if (ima->source != IMA_SRC_VIEWER) {
        image_update_views_format(ima);
      }

      if (iuser) {
        image_tag_reload(ima, nullptr, iuser, ima);
      }
      BKE_image_walk_all_users(bmain, ima, image_tag_reload);
      break;
    case IMA_SIGNAL_USER_NEW_IMAGE:
      if (iuser && ELEM(ima->source, IMA_SRC_FILE, IMA_SRC_SEQUENCE, IMA_SRC_TILED)) {
        image_init_imageuser(ima, iuser);
      }
      break;
    case IMA_SIGNAL_COLORMANAGE:
      BKE_image_free_buffers(ima);
      break;
  }

  /* NOTE: It is important that the image is unlocked before calling the node tree updates since
   * its update functions might need to acquire image buffers from this image. */
  ima->runtime->cache_mutex.unlock();

  /* Only the image user changed, the caller updates its owner. */
  if (signal == IMA_SIGNAL_USER_NEW_IMAGE) {
    return;
  }

  BKE_ntree_update_tag_id_changed(bmain, &ima->id);
  BKE_ntree_update(*bmain);
}

/**
 * Old files have no layer and pass names, and select them by index instead.
 * Other image users leave the indices at zero, which selects the first layer
 * and default pass like unset names.
 *
 * Indices are ignored for render results, which show the default until a layer and pass are
 * selected again.
 */
static bool image_user_layer_is_legacy(const Image *ima, const ImageUser *iuser)
{
  return ima->type != IMA_TYPE_R_RESULT && iuser->layer_name[0] == '\0' && iuser->layer != 0;
}

/**
 * Like #image_user_layer_is_legacy for the pass. Each is checked separately, so setting one name
 * without the image to convert indices (e.g. from Python) keeps the other selection.
 */
static bool image_user_pass_is_legacy(const Image *ima, const ImageUser *iuser)
{
  return ima->type != IMA_TYPE_R_RESULT && iuser->pass_name[0] == '\0' && iuser->pass != 0;
}

static bool image_user_is_legacy(const Image *ima, const ImageUser *iuser)
{
  return image_user_layer_is_legacy(ima, iuser) || image_user_pass_is_legacy(ima, iuser);
}

/**
 * Find the selected layer by name. An empty name is the name of an unnamed
 * layer. Fall back to the first layer if not found.
 */
static const ImageLayer *image_user_find_layer(const Image *ima, const ImageUser *iuser)
{
  const ImageLayer *layer = image_user_layer_is_legacy(ima, iuser) ?
                                static_cast<const ImageLayer *>(
                                    BLI_findlink(&ima->layers, iuser->layer)) :
                                static_cast<const ImageLayer *>(BLI_findstring(
                                    &ima->layers, iuser->layer_name, offsetof(ImageLayer, name)));
  if (layer == nullptr) {
    layer = ima->layers.first();
  }
  return layer;
}

/** Passes of \a layer in render pass order, e.g. with Combined first. */
static Vector<const ImagePass *> image_layer_passes_in_render_order(const ImageLayer *layer)
{
  Vector<const ImagePass *> passes;
  for (const ImagePass &pass : layer->passes) {
    passes.append(&pass);
  }
  std::stable_sort(passes.begin(), passes.end(), [](const ImagePass *a, const ImagePass *b) {
    return RE_pass_name_compare(a->name, b->name) < 0;
  });
  return passes;
}

/**
 * Pass to show when none is selected: the first in render pass order rather than file order,
 * e.g. Combined instead of AO.
 */
static const ImagePass *image_layer_default_pass(const ImageLayer *layer)
{
  const ImagePass *default_pass = layer->passes.first();
  for (const ImagePass &pass : layer->passes) {
    if (RE_pass_name_compare(pass.name, default_pass->name) < 0) {
      default_pass = &pass;
    }
  }
  return default_pass;
}

/**
 * Old files index #RenderLayer.passes: sorted like render passes when loaded from a file, with a
 * pass for each view. Map it assuming every pass has all views, as in Blender renders.
 */
static const ImagePass *image_user_find_pass_from_legacy_index(const Image *ima,
                                                               const ImageLayer *layer,
                                                               const int index)
{
  const int views_num = std::max(1, BLI_listbase_count(&ima->views));
  const int64_t pass_index = index / views_num;

  const Vector<const ImagePass *> passes = image_layer_passes_in_render_order(layer);
  return passes.index_range().contains(pass_index) ? passes[pass_index] : nullptr;
}

/** Find the selected pass in \a laye. */
static const ImagePass *image_user_find_pass(const Image *ima,
                                             const ImageLayer *layer,
                                             const ImageUser *iuser)
{
  const ImagePass *pass = image_user_pass_is_legacy(ima, iuser) ?
                              image_user_find_pass_from_legacy_index(ima, layer, iuser->pass) :
                              static_cast<const ImagePass *>(BLI_findstring(
                                  &layer->passes, iuser->pass_name, offsetof(ImagePass, name)));
  if (pass == nullptr) {
    pass = image_layer_default_pass(layer);
  }
  return pass;
}

static int image_user_view_index(const Image *ima, const ImageUser *iuser)
{
  if (iuser == nullptr) {
    return 0;
  }
  const int views_num = BLI_listbase_count(&ima->views);
  if (BKE_image_is_stereo(ima) && (iuser->flag & IMA_SHOW_STEREO)) {
    return std::clamp(int(iuser->multiview_eye), 0, std::max(0, views_num - 1));
  }
  /* Fall back to the first view when out of range. */
  return (iuser->view >= 0 && iuser->view < views_num) ? iuser->view : 0;
}

/** The selected pass, null if the image has no layers. */
static const ImagePass *image_user_find_pass(const Image *ima, const ImageUser *iuser)
{
  const ImageLayer *layer = iuser ? image_user_find_layer(ima, iuser) : ima->layers.first();
  if (layer == nullptr) {
    return nullptr;
  }
  return iuser ? image_user_find_pass(ima, layer, iuser) : image_layer_default_pass(layer);
}

/** Convert legacy indices to names, before changing the selection by name. */
static void image_user_convert_legacy(const Image *ima, ImageUser *iuser)
{
  if (!image_user_is_legacy(ima, iuser)) {
    return;
  }
  const ImageLayer *layer = image_user_find_layer(ima, iuser);
  if (layer == nullptr) {
    return;
  }
  const ImagePass *pass = image_user_find_pass(ima, layer, iuser);
  STRNCPY(iuser->layer_name, layer->name);
  STRNCPY(iuser->pass_name, pass ? pass->name : "");
  iuser->layer = iuser->pass = 0;
}

int BKE_image_get_tile_label(const Image *ima, const ImageTile *tile, MutableCStr label)
{
  label[0] = '\0';
  if (ima == nullptr || tile == nullptr) {
    return 0;
  }

  if (tile->label[0]) {
    return STRNCPY_RLEN(label, tile->label);
  }
  return SNPRINTF_RLEN(label, "%d", tile->tile_number);
}

bool BKE_image_get_tile_info(char *filepath,
                             ListBaseT<LinkData> *tiles,
                             int *r_tile_start,
                             int *r_tile_range)
{
  char filename[FILE_MAXFILE], dirname[FILE_MAXDIR];
  BLI_path_split_dir_file(filepath, dirname, filename);

  if (!BKE_image_is_filename_tokenized(filename)) {
    BKE_image_ensure_tile_token_filename_only(filename);
  }

  eUDIM_TILE_FORMAT tile_format;
  char *udim_pattern = BKE_image_get_tile_strformat(filename, &tile_format);

  bool all_valid_udim = true;
  int min_udim = IMA_UDIM_MAX + 1;
  int max_udim = 0;
  int id;

  direntry *dirs;
  const uint dirs_num = BLI_filelist_dir_contents(dirname, &dirs);
  for (int i = 0; i < dirs_num; i++) {
    if (!(dirs[i].type & S_IFREG)) {
      continue;
    }

    if (!BKE_image_get_tile_number_from_filepath(dirs[i].relname, udim_pattern, tile_format, &id))
    {
      continue;
    }

    if (id < 1001 || id > IMA_UDIM_MAX) {
      all_valid_udim = false;
      break;
    }

    BLI_addtail(tiles, BLI_genericNodeN(POINTER_FROM_INT(id)));
    min_udim = min_ii(min_udim, id);
    max_udim = max_ii(max_udim, id);
  }
  BLI_filelist_free(dirs, dirs_num);
  MEM_SAFE_DELETE(udim_pattern);

  if (all_valid_udim && min_udim <= IMA_UDIM_MAX) {
    BLI_path_join(MutableCStr(filepath, FILE_MAX), dirname, filename);

    *r_tile_start = min_udim;
    *r_tile_range = max_udim - min_udim + 1;
    return true;
  }
  return false;
}

ImageTile *BKE_image_add_tile(Image *ima, int tile_number, const char *label)
{
  if (ima->source != IMA_SRC_TILED) {
    return nullptr;
  }

  if (tile_number < 1001 || tile_number > IMA_UDIM_MAX) {
    return nullptr;
  }

  /* Search the first tile that has a higher number.
   * We then insert before that to keep the list sorted. */
  ImageTile *next_tile;
  for (next_tile = ima->tiles.first(); next_tile; next_tile = next_tile->next) {
    if (next_tile->tile_number == tile_number) {
      /* Tile already exists. */
      return nullptr;
    }
    if (next_tile->tile_number > tile_number) {
      break;
    }
  }

  ImageTile *tile = imagetile_alloc(tile_number);

  if (next_tile) {
    BLI_insertlinkbefore(&ima->tiles, next_tile, tile);
  }
  else {
    BLI_addtail(&ima->tiles, tile);
  }

  if (label) {
    STRNCPY_UTF8(tile->label, label);
  }

  BKE_image_free_gpu_udim_textures(ima);

  return tile;
}

bool BKE_image_remove_tile(Image *ima, ImageTile *tile)
{
  if (ima == nullptr || tile == nullptr || ima->source != IMA_SRC_TILED) {
    return false;
  }

  return image_remove_tile(ima, tile);
}

void BKE_image_reassign_tile(Image *ima, ImageTile *tile, int new_tile_number)
{
  if (ima == nullptr || tile == nullptr || ima->source != IMA_SRC_TILED) {
    return;
  }

  if (new_tile_number < 1001 || new_tile_number > IMA_UDIM_MAX) {
    return;
  }

  const int old_tile_number = tile->tile_number;
  tile->tile_number = new_tile_number;

  /* Find all views and multilayer passes of the tile. */
  Vector<ImageCacheKey> keys;
  if (ima->runtime->cache != nullptr) {
    ImBufCacheIter *iter = IMB_cacheIter_new(ima->runtime->cache);
    while (!IMB_cacheIter_done(iter)) {
      const ImageCacheKey *key = static_cast<const ImageCacheKey *>(
          IMB_cacheIter_getUserKey(iter));
      if (key->udim_type == ImageUDIMTexture::None && key->tile_number == old_tile_number) {
        keys.append(*key);
      }
      IMB_cacheIter_step(iter);
    }
    IMB_cacheIter_free(iter);
  }

  /* Move loaded buffers to the new tile number, and drop cached load failures. */
  for (ImageCacheKey key : keys) {
    ImBuf *ibuf = imagecache_get(ima, key, nullptr);
    imagecache_remove(ima, key);
    if (ibuf == nullptr) {
      continue;
    }

    key.tile_number = new_tile_number;
    imagecache_put(ima, key, ibuf);
    IMB_freeImBuf(ibuf);
  }

  BKE_image_free_gpu_udim_textures(ima);
}

static int tile_sort_cb(const void *a, const void *b)
{
  const ImageTile *tile_a = static_cast<const ImageTile *>(a);
  const ImageTile *tile_b = static_cast<const ImageTile *>(b);
  return (tile_a->tile_number > tile_b->tile_number) ? 1 : 0;
}

void BKE_image_sort_tiles(Image *ima)
{
  if (ima == nullptr || ima->source != IMA_SRC_TILED) {
    return;
  }

  BLI_listbase_sort(&ima->tiles, tile_sort_cb);
}

bool BKE_image_fill_tile(Image *ima, ImageTile *tile)
{
  if (ima == nullptr || tile == nullptr || ima->source != IMA_SRC_TILED) {
    return false;
  }

  image_free_tile(ima, tile);

  ImBuf *tile_ibuf = add_ibuf_for_tile(ima, tile);

  if (tile_ibuf != nullptr) {
    const ImageCacheKey key{.pass = image_has_layers(ima) ? image_user_find_pass(ima, nullptr) :
                                                            nullptr,
                            .tile_number = tile->tile_number,
                            .view = BKE_image_is_multiview(ima) ? 0 : IMA_NO_VIEW};
    imagecache_put(ima, key, tile_ibuf);
    BKE_image_release_ibuf(ima, tile_ibuf, nullptr);
    return true;
  }
  return false;
}

bool BKE_image_is_filename_tokenized(char *filepath)
{
  const char *filename = BLI_path_basename(filepath);
  return strstr(filename, "<UDIM>") != nullptr || strstr(filename, "<UVTILE>") != nullptr;
}

void BKE_image_ensure_tile_token_filename_only(MutableCStr filename)
{
  BLI_assert_msg(BLI_path_slash_find(filename.data()) == nullptr,
                 "Only the file-name component should be used!");

  if (BKE_image_is_filename_tokenized(filename.data())) {
    return;
  }

  std::string path(filename.data());
  std::smatch match;

  /* General 4-digit "udim" pattern. As this format is susceptible to ambiguity
   * with other digit sequences, we can leverage the supported range of roughly
   * 1000 through 2000 to provide better detection. */
  std::regex pattern(R"((.*[._-])([12]\d{3})([._-].*))");
  if (std::regex_search(path, match, pattern)) {
    STRNCPY(filename, match.format("$1<UDIM>$3").c_str());
    return;
  }

  /* General `u##_v###` `uvtile` pattern. */
  pattern = std::regex(R"((.*)(u\d{1,2}_v\d{1,3})(\D.*))");
  if (std::regex_search(path, match, pattern)) {
    STRNCPY(filename, match.format("$1<UVTILE>$3").c_str());
    return;
  }
}

void BKE_image_ensure_tile_token(MutableCStr filepath)
{
  const char *filename = BLI_path_basename(filepath.data());
  BKE_image_ensure_tile_token_filename_only(filepath.drop_front(filename - filepath.data()));
}

bool BKE_image_tile_filepath_exists(const char *filepath)
{
  BLI_assert(!BLI_path_is_rel(filepath));

  char dirname[FILE_MAXDIR];
  BLI_path_split_dir_part(filepath, dirname);

  eUDIM_TILE_FORMAT tile_format;
  char *udim_pattern = BKE_image_get_tile_strformat(filepath, &tile_format);

  bool found = false;
  direntry *dirs;
  const uint dirs_num = BLI_filelist_dir_contents(dirname, &dirs);
  for (int i = 0; i < dirs_num; i++) {
    if (!(dirs[i].type & S_IFREG)) {
      continue;
    }

    int id;
    if (!BKE_image_get_tile_number_from_filepath(dirs[i].path, udim_pattern, tile_format, &id)) {
      continue;
    }

    if (id < 1001 || id > IMA_UDIM_MAX) {
      continue;
    }

    found = true;
    break;
  }
  BLI_filelist_free(dirs, dirs_num);
  MEM_SAFE_DELETE(udim_pattern);

  return found;
}

char *BKE_image_get_tile_strformat(const char *filepath, eUDIM_TILE_FORMAT *r_tile_format)
{
  if (filepath == nullptr || r_tile_format == nullptr) {
    return nullptr;
  }

  if (strstr(filepath, "<UDIM>") != nullptr) {
    *r_tile_format = UDIM_TILE_FORMAT_UDIM;
    return BLI_string_replaceN(filepath, "<UDIM>", "%d");
  }
  if (strstr(filepath, "<UVTILE>") != nullptr) {
    *r_tile_format = UDIM_TILE_FORMAT_UVTILE;
    return BLI_string_replaceN(filepath, "<UVTILE>", "u%d_v%d");
  }

  *r_tile_format = UDIM_TILE_FORMAT_NONE;
  return nullptr;
}

bool BKE_image_get_tile_number_from_filepath(const char *filepath,
                                             const char *pattern,
                                             eUDIM_TILE_FORMAT tile_format,
                                             int *r_tile_number)
{
  if (filepath == nullptr || pattern == nullptr || r_tile_number == nullptr) {
    return false;
  }

  int u, v;
  bool result = false;

  if (tile_format == UDIM_TILE_FORMAT_UDIM) {
    if (sscanf(filepath, pattern, &u) == 1) {
      *r_tile_number = u;
      result = true;
    }
  }
  else if (tile_format == UDIM_TILE_FORMAT_UVTILE) {
    if (sscanf(filepath, pattern, &u, &v) == 2) {
      *r_tile_number = 1001 + (u - 1) + ((v - 1) * 10);
      result = true;
    }
  }

  return result;
}

void BKE_image_set_filepath_from_tile_number(char *filepath,
                                             const char *pattern,
                                             eUDIM_TILE_FORMAT tile_format,
                                             int tile_number)
{
  if (filepath == nullptr || pattern == nullptr) {
    return;
  }

  if (tile_format == UDIM_TILE_FORMAT_UDIM) {
    BLI_snprintf(filepath, FILE_MAX, pattern, tile_number);
  }
  else if (tile_format == UDIM_TILE_FORMAT_UVTILE) {
    int u = ((tile_number - 1001) % 10);
    int v = ((tile_number - 1001) / 10);
    BLI_snprintf(filepath, FILE_MAX, pattern, u + 1, v + 1);
  }
}

bool BKE_image_has_layers(const Image *ima)
{
  return ima->type == IMA_TYPE_R_RESULT || image_has_layers(ima);
}

static void image_sync_render_layers(Image *ima);

const ListBaseT<ImageLayer> &BKE_image_layers(const Image *ima)
{
  image_sync_render_layers(const_cast<Image *>(ima));

  static const ListBaseT<ImageLayer> empty_layers = {};
  return image_has_layers(ima) ? ima->layers : empty_layers;
}

const ListBaseT<ImageLayer> &BKE_image_ensure_layers(Image *ima, const ImageUser *iuser)
{
  {
    std::scoped_lock lock(ima->runtime->cache_mutex);
    image_ensure_layers_from_header(ima, iuser);
  }
  return BKE_image_layers(ima);
}

bool BKE_image_layers_have_name(const Image *ima)
{
  const ListBaseT<ImageLayer> &layers = BKE_image_layers(ima);
  const ImageLayer *first = layers.first();
  return first && (first->next || first->name[0] != '\0');
}

ImageLayer *BKE_image_user_layer(const Image *ima, const ImageUser *iuser)
{
  const ListBaseT<ImageLayer> &layers = BKE_image_layers(ima);
  if (layers.is_empty()) {
    return nullptr;
  }
  if (iuser == nullptr) {
    return layers.first();
  }
  return const_cast<ImageLayer *>(image_user_find_layer(ima, iuser));
}

ImagePass *BKE_image_user_pass(const Image *ima, const ImageUser *iuser)
{
  if (!image_has_layers(ima)) {
    return nullptr;
  }
  return const_cast<ImagePass *>(image_user_find_pass(ima, iuser));
}

ImageView *BKE_image_user_view(const Image *ima, const ImageUser *iuser)
{
  return static_cast<ImageView *>(BLI_findlink(&ima->views, image_user_view_index(ima, iuser)));
}

std::string BKE_image_user_exr_part_name(Image *ima, const ImageUser *iuser)
{
  if (ima->type != IMA_TYPE_MULTILAYER ||
      !ELEM(ima->source, IMA_SRC_FILE, IMA_SRC_SEQUENCE, IMA_SRC_TILED))
  {
    return "";
  }

  /* Match part names from #IMB_exr_write_pass. */
  const auto part_name = [](const char *layer_name, const char *pass_name) {
    return (layer_name[0] == '\0') ? std::string(pass_name) :
                                     layer_name + ("." + std::string(pass_name));
  };

  /* Look up the layer and pass in the file, for the same fallback to the first layer and
   * default pass as other image users when the selected names are not found. */
  BKE_image_ensure_layers(ima, iuser);
  const ImageLayer *layer = BKE_image_user_layer(ima, iuser);
  const ImagePass *pass = BKE_image_user_pass(ima, iuser);
  if (layer == nullptr || pass == nullptr) {
    return "";
  }
  return part_name(layer->name, pass->name);
}

void BKE_image_user_layer_set(const Image *ima, ImageUser *iuser, const StringRefNull layer_name)
{
  /* Convert first, to keep a legacy pass selection if the new layer has the same pass. */
  image_user_convert_legacy(ima, iuser);
  STRNCPY(iuser->layer_name, layer_name.c_str());
}

void BKE_image_user_pass_set(const Image *ima, ImageUser *iuser, const StringRefNull pass_name)
{
  /* Convert first, to keep a legacy layer selection. */
  image_user_convert_legacy(ima, iuser);
  STRNCPY(iuser->pass_name, pass_name.c_str());
}

bool BKE_image_is_multilayer(const Image *ima)
{
  /* If layer or pass changes, we need an index for the imbufs list. */
  /* NOTE:  it is called for rendered results, but it doesn't use the index! */

  if (ELEM(ima->source, IMA_SRC_FILE, IMA_SRC_SEQUENCE, IMA_SRC_TILED)) {
    if (ima->type == IMA_TYPE_MULTILAYER) {
      return true;
    }
  }
  else if (ima->source == IMA_SRC_VIEWER) {
    if (ima->type == IMA_TYPE_R_RESULT) {
      return true;
    }
  }
  return false;
}

bool BKE_image_is_multiview(const Image *ima)
{
  ImageView *view = ima->views.first();
  return (view && (view->next || view->name[0]));
}

bool BKE_image_is_stereo(const Image *ima)
{
  return BKE_image_is_multiview(ima) &&
         (BLI_findstring(&ima->views, STEREO_LEFT_NAME, offsetof(ImageView, name)) &&
          BLI_findstring(&ima->views, STEREO_RIGHT_NAME, offsetof(ImageView, name)));
}

/** Test if \a views has the given names. */
static bool image_views_match(const ListBaseT<ImageView> &views,
                              const Span<StringRefNull> view_names)
{
  const ImageView *iv = views.first();
  for (const StringRefNull name : view_names) {
    if (iv == nullptr || iv->name != name) {
      return false;
    }
    iv = iv->next;
  }
  return iv == nullptr;
}

static void image_init_multilayer_multiview(Image *ima, const Span<StringRefNull> view_names)
{
  /* Set #Image.views from the views of a render result or multi-layer EXR file.
   * Like layers, old views are kept as other threads may still be reading them. */

  if (image_views_match(ima->views, view_names)) {
    return;
  }

  Vector<ListBaseT<ImageView>> &old = ima->runtime->layers.old_views;
  ListBaseT<ImageView> views = {nullptr, nullptr};
  for (const int64_t i : old.index_range()) {
    if (image_views_match(old[i], view_names)) {
      views = old[i];
      old.remove_and_reorder(i);
      break;
    }
  }
  if (views.is_empty()) {
    for (const StringRefNull name : view_names) {
      ImageView *iv = MEM_new<ImageView>("Viewer Image View");
      STRNCPY_UTF8(iv->name, name.c_str());
      BLI_addtail(&views, iv);
    }
  }

  const ListBaseT<ImageView> replaced = ima->views;
  ima->views.last_ = views.last_;
  std::atomic_ref(ima->views.first_).store(views.first_, std::memory_order_release);

  if (!replaced.is_empty()) {
    old.append(replaced);
  }
}

static void image_init_multilayer_multiview(Image *ima, const RenderResult *rr)
{
  Vector<StringRefNull> view_names;
  if (rr) {
    for (const RenderView &rv : rr->views) {
      view_names.append(rv.name);
    }
  }
  image_init_multilayer_multiview(ima, view_names);
}

RenderResult *BKE_image_acquire_renderresult(Image *ima)
{
  Scene *scene = BKE_image_owner_scene(ima);

  std::scoped_lock lock(ima->runtime->cache_mutex);

  RenderResult *rr = nullptr;

  /* Only render results still use a RenderResult, loaded multi-layer EXR files keep their
   * layers in #Image.layers. */
  if (scene && ima->type == IMA_TYPE_R_RESULT) {
    if (scene->render_slot == scene->last_render_slot) {
      rr = RE_AcquireResultRead(RE_GetSceneRender(scene));
    }
    else if (RenderSlot *slot = BKE_image_get_renderslot(scene, scene->render_slot)) {
      rr = slot->render;
    }

    /* set proper views */
    image_init_multilayer_multiview(ima, rr);
  }

  if (rr) {
    RE_ReferenceRenderResult(rr);
  }

  return rr;
}

void BKE_image_release_renderresult(Image *ima, RenderResult *render_result)
{
  Scene *scene = BKE_image_owner_scene(ima);

  if (render_result) {
    /* Decrement user counter, and free if nobody else holds a reference to the result. */
    std::scoped_lock lock(ima->runtime->cache_mutex);
    RE_FreeRenderResult(render_result);
  }

  if (scene && ima->type == IMA_TYPE_R_RESULT) {
    if (scene->render_slot == scene->last_render_slot) {
      RE_ReleaseResult(RE_GetSceneRender(scene));
    }
  }
}

/* Build a new layer list from the render result, to be assigned to #Image.layers at once. */
static ListBaseT<ImageLayer> image_copy_render_layers(const RenderResult *rr)
{
  ListBaseT<ImageLayer> layers = {nullptr, nullptr};
  for (const RenderLayer &src_layer : rr->layers) {
    ImageLayer *layer = MEM_new<ImageLayer>(__func__);
    STRNCPY(layer->name, src_layer.name);
    BLI_addtail(&layers, layer);

    for (const RenderPass &src_pass : src_layer.passes) {
      /* A render layer has a pass for each view, an image layer one for all views. */
      if (BLI_findstring(&layer->passes, src_pass.name, offsetof(ImagePass, name))) {
        continue;
      }
      ImagePass *pass = MEM_new<ImagePass>(__func__);
      STRNCPY(pass->name, src_pass.name);
      STRNCPY(pass->chan_id, src_pass.chan_id);
      pass->channels_num = src_pass.channels;
      BLI_addtail(&layer->passes, pass);
    }
  }

  return layers;
}

/** Sync #Image.layers from a #RenderResult. */
static void image_sync_render_layers(Image *ima)
{
  if (ima->type != IMA_TYPE_R_RESULT) {
    return;
  }

  /* Copy the layers when the render result version changed. It's unique over
   * all render results, so this also detects switching render slots. */
  std::atomic<uint64_t> &synced_version = ima->runtime->layers.render_result_layers_version;
  RenderResult *rr = BKE_image_acquire_renderresult(ima);
  const uint64_t version = rr ? rr->layers_version : 0;
  const bool changed = synced_version.load(std::memory_order_acquire) != version;
  ListBaseT<ImageLayer> layers = {nullptr, nullptr};
  if (changed && rr != nullptr) {
    layers = image_copy_render_layers(rr);
  }
  BKE_image_release_renderresult(ima, rr);

  if (!changed) {
    return;
  }

  /* Other threads read the layers while holding the lock, when acquiring buffers. Lock only
   * after releasing the render result, as they acquire it while holding the lock. */
  std::scoped_lock lock(ima->runtime->cache_mutex);

  /* Another thread synced while we were building the layers list. */
  if (synced_version.load(std::memory_order_relaxed) == version) {
    image_free_layers(&layers);
    return;
  }

  /* Replaced layers may still be read by other threads, e.g. Python handlers on the render
   * thread. They are freed after render. */
  image_layers_replace(ima, std::move(layers));
  synced_version.store(version, std::memory_order_release);
}

void BKE_image_free_old_render_layers(Image *ima)
{
  if (ima == nullptr || ima->type != IMA_TYPE_R_RESULT) {
    return;
  }

  std::scoped_lock lock(ima->runtime->cache_mutex);
  image_free_old_layers(ima);
}

bool BKE_image_is_openexr(Image *ima)
{
  if (ELEM(ima->source, IMA_SRC_FILE, IMA_SRC_SEQUENCE, IMA_SRC_TILED)) {
    return BLI_path_extension_check(ima->filepath, ".exr");
  }
  return false;
}

void BKE_image_backup_render(Scene *scene, bool free_current_slot)
{
  /* called right before rendering, scene->render_slots contains render
   * result pointers for everything but the current render */
  Render *re = RE_GetSceneRender(scene);

  /* Ensure we always have a valid render slot. */
  if (!scene->render_slots.first()) {
    BKE_image_add_renderslot(scene, nullptr);
    scene->render_slot = 0;
    scene->last_render_slot = 0;
  }
  else if (scene->render_slot >= scene->render_slots.count()) {
    scene->render_slot = 0;
    scene->last_render_slot = 0;
  }

  RenderSlot *last_slot = BKE_image_get_renderslot(scene, scene->last_render_slot);
  RenderSlot *cur_slot = BKE_image_get_renderslot(scene, scene->render_slot);

  if (last_slot && scene->render_slot != scene->last_render_slot) {
    last_slot->render = nullptr;
    RE_SwapResult(re, &last_slot->render);

    if (cur_slot->render) {
      if (free_current_slot) {
        BKE_image_clear_renderslot(scene, scene->render_slot);
      }
      else {
        RE_SwapResult(re, &cur_slot->render);
      }
    }
  }

  scene->last_render_slot = scene->render_slot;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Multiview Load OpenEXR
 * \{ */

static void image_add_view(Image *ima, const char *viewname, const char *filepath)
{
  ImageView *iv = MEM_new<ImageView>("Viewer Image View");
  STRNCPY_UTF8(iv->name, viewname);
  STRNCPY(iv->filepath, filepath);

  /* For stereo drawing we need to ensure:
   * STEREO_LEFT_NAME  == STEREO_LEFT_ID and
   * STEREO_RIGHT_NAME == STEREO_RIGHT_ID */

  if (STREQ(viewname, STEREO_LEFT_NAME)) {
    BLI_addhead(&ima->views, iv);
  }
  else if (STREQ(viewname, STEREO_RIGHT_NAME)) {
    ImageView *left_iv = static_cast<ImageView *>(
        BLI_findstring(&ima->views, STEREO_LEFT_NAME, offsetof(ImageView, name)));

    if (left_iv == nullptr) {
      BLI_addhead(&ima->views, iv);
    }
    else {
      BLI_insertlinkafter(&ima->views, left_iv, iv);
    }
  }
  else {
    BLI_addtail(&ima->views, iv);
  }
}

/**
 * View names of a multi-layer EXR file, with an unnamed view if it has none. Stereo views go
 * first, for stereo drawing.
 */
static Vector<StringRefNull> image_exr_view_names(ExrReadHandle *handle)
{
  Vector<StringRefNull> names;
  for (const StringRefNull view : IMB_exr_get_views(handle)) {
    if (view == STEREO_LEFT_NAME) {
      names.insert(0, view);
    }
    else if (view == STEREO_RIGHT_NAME) {
      names.insert(names.first_index_of_try(STEREO_LEFT_NAME) + 1, view);
    }
    else {
      names.append(view);
    }
  }
  if (names.is_empty()) {
    names.append("");
  }
  return names;
}

/**
 * Build #Image.layers and #Image.views from the header of the first EXR file loaded.
 * They are shared by all frames and UDIM tiles.
 */
static void image_create_layers(Image *ima, ExrReadHandle *handle, const Span<ExrPassInfo> passes)
{
  if (image_has_layers(ima)) {
    return;
  }

  /* Clear buffers cached before the layers existed, for example a failed load. Keep modified
   * buffers, like a painted generated UDIM tile, to cache them again with a pass below. */
  Vector<std::pair<ImageCacheKey, ImBuf *>> modified_ibufs;
  if (ima->runtime->cache != nullptr) {
    IMB_cache_cleanup(
        ima->runtime->cache,
        [](ImBuf *ibuf, void *userkey, void *userdata) {
          if (ibuf && (ibuf->userflags & IB_BITMAPDIRTY)) {
            IMB_refImBuf(ibuf);
            static_cast<Vector<std::pair<ImageCacheKey, ImBuf *>> *>(userdata)->append(
                {*static_cast<const ImageCacheKey *>(userkey), ibuf});
          }
          return true;
        },
        &modified_ibufs);
  }

  image_init_multilayer_multiview(ima, image_exr_view_names(handle));

  /* Build the view-independent layers from the EXR header (file order). */
  ListBaseT<ImageLayer> layers = {nullptr, nullptr};
  for (const ExrPassInfo &info : passes) {
    const std::string layer_name(info.layer);
    ImageLayer *layer = static_cast<ImageLayer *>(
        BLI_findstring(&layers, layer_name.c_str(), offsetof(ImageLayer, name)));
    if (layer == nullptr) {
      layer = MEM_new<ImageLayer>(__func__);
      STRNCPY(layer->name, layer_name.c_str());
      BLI_addtail(&layers, layer);
    }
    const std::string pass_name(info.pass);
    if (BLI_findstring(&layer->passes, pass_name.c_str(), offsetof(ImagePass, name)) != nullptr) {
      continue;
    }
    ImagePass *pass = MEM_new<ImagePass>(__func__);
    STRNCPY(pass->name, pass_name.c_str());
    STRNCPY(pass->chan_id, std::string(info.chan_id).c_str());
    pass->channels_num = info.channels;
    BLI_addtail(&layer->passes, pass);
  }
  image_layers_replace(ima, std::move(layers));
  ima->runtime->layers.filepath = ima->filepath;

  /* Lookups now include the pass, use the default pass like #BKE_image_fill_tile. */
  const ImagePass *default_pass = image_user_find_pass(ima, nullptr);
  for (auto [key, ibuf] : modified_ibufs) {
    key.pass = default_pass;
    imagecache_put(ima, key, ibuf);
    IMB_freeImBuf(ibuf);
  }
}

/** The layer containing \a pass. */
static const ImageLayer *image_pass_layer(const Image *ima, const ImagePass *pass)
{
  for (const ImageLayer &layer : ima->layers) {
    if (BLI_findindex(&layer.passes, pass) != -1) {
      return &layer;
    }
  }
  return nullptr;
}

/**
 * A cached pass buffer for the frame or tile of \a key, to share its file metadata.
 * The caller must free it.
 */
static ImBuf *image_multilayer_find_cached_ibuf(Image *ima, ImageCacheKey key)
{
  const int views_num = BKE_image_is_multiview(ima) ? ima->views.count() : 0;
  for (const ImageLayer &layer : ima->layers) {
    for (const ImagePass &pass : layer.passes) {
      key.pass = &pass;
      for (const int view : IndexRange(std::max(views_num, 1))) {
        key.view = views_num ? view : IMA_NO_VIEW;
        if (ImBuf *ibuf = imagecache_peek(ima, key)) {
          return ibuf;
        }
      }
    }
  }
  return nullptr;
}

/**
 * After an EXR-handle #ImBuf load, ensure #Image.layers exists and read the pass
 * selected by \a iuser into the per-Image keyed cache. \a key carries the cache
 * slot (frame or UDIM tile) the buffers belong to.
 *
 * Passes are read on demand. Other passes in the same part of the file are read
 * along with it, as that costs little extra. For example single-part files are
 * read entirely, and multi-part files written by Blender one pass at a time.
 */
static void image_create_multilayer(
    Image *ima, ImBuf *ibuf, ExrReadHandle *handle, ImageCacheKey key, ImageUser *iuser)
{
  Vector<ExrPassInfo> passes = IMB_exr_get_passes(handle);
  image_create_layers(ima, handle, passes);

  const ImagePass *selected_pass = image_user_find_pass(ima, iuser);
  const ImageLayer *selected_layer = selected_pass ? image_pass_layer(ima, selected_pass) :
                                                     nullptr;
  if (selected_layer == nullptr) {
    return;
  }

  /* Find the part of the file containing the selected pass and view. */
  const int selected_view = BKE_image_is_multiview(ima) ? image_effective_view(ima, iuser) : 0;
  auto entry_view = [&](const ExrPassInfo &entry) {
    return entry.view.is_empty() ?
               0 :
               BLI_findstringindex(&ima->views, entry.view.c_str(), offsetof(ImageView, name));
  };
  const ExrPassInfo *selected_entry = nullptr;
  for (const ExrPassInfo &entry : passes) {
    if (entry.layer == selected_layer->name && entry.pass == selected_pass->name &&
        entry_view(entry) == selected_view)
    {
      selected_entry = &entry;
      break;
    }
  }
  if (selected_entry == nullptr) {
    return;
  }

  /* Gather passes of that part, keeping buffers that are already cached and may have been
   * modified, for example by painting. */
  Vector<ExrPassInfo> read_entries;
  Vector<ImageCacheKey> read_keys;
  for (const ExrPassInfo &entry : passes) {
    if (entry.part != selected_entry->part) {
      continue;
    }
    const ImageLayer *layer = static_cast<const ImageLayer *>(
        BLI_findstring(&ima->layers, entry.layer.c_str(), offsetof(ImageLayer, name)));
    const ImagePass *pass = layer ? static_cast<const ImagePass *>(
                                        BLI_findstring(&layer->passes,
                                                       entry.pass.c_str(),
                                                       offsetof(ImagePass, name))) :
                                    nullptr;
    /* Layers are shared by all frames, tiles and views. Skip passes that changed
     * in the meantime and differ in this file. */
    if (pass == nullptr || entry.channels != pass->channels_num) {
      continue;
    }

    ImageCacheKey put_key = key;
    put_key.pass = pass;
    /* Match the view keying of #image_effective_view: a numeric view for a
     * multi-view image, #IMA_NO_VIEW for a single-view one. */
    put_key.view = BKE_image_is_multiview(ima) ? entry_view(entry) : IMA_NO_VIEW;

    if (ImBuf *cached_ibuf = imagecache_peek(ima, put_key)) {
      IMB_freeImBuf(cached_ibuf);
      continue;
    }

    read_entries.append(entry);
    read_keys.append(put_key);
  }

  /* Move the selected pass to the end, so it goes in the cache last and is more likely
   * to not be evicted. */
  for (int64_t i = read_entries.size() - 1, end = read_entries.size(); i >= 0; i--) {
    if (read_keys[i].pass == selected_pass) {
      end--;
      std::swap(read_entries[i], read_entries[end]);
      std::swap(read_keys[i], read_keys[end]);
    }
  }

  if (read_entries.is_empty()) {
    return;
  }

  const char *colorspace = ima->colorspace_settings.name;
  const bool predivide = (ima->alpha_mode == IMA_ALPHA_PREMUL);
  IMB_exr_read_passes(handle, read_entries, colorspace, predivide);

  /* Cryptomatte manifests can be large, so all passes share the file metadata, also with
   * passes read before. */
  ImBuf *metadata_ibuf = image_multilayer_find_cached_ibuf(ima, key);
  if (metadata_ibuf == nullptr) {
    metadata_ibuf = ibuf;
    IMB_refImBuf(ibuf);
  }

  ImBufMetadata meta;
  IMB_exr_get_image_metadata(handle, &meta);

  for (const int i : read_entries.index_range()) {
    ImBuf *pass_ibuf = read_entries[i].ibuf;
    if (pass_ibuf == nullptr) {
      continue;
    }

    /* Remember which frame this sequence buffer holds, for per-frame cache management. */
    pass_ibuf->fileframe = key.frame;

    /* File format and options, for saving. Half float is per pass, not for the whole file. */
    const bool half_float = pass_ibuf->foptions.flag & OPENEXR_HALF;
    pass_ibuf->ftype = ibuf->ftype;
    pass_ibuf->foptions = ibuf->foptions;
    SET_FLAG_FROM_TEST(pass_ibuf->foptions.flag, half_float, OPENEXR_HALF);
    pass_ibuf->meta = meta;
    if (metadata_ibuf->metadata() != nullptr) {
      pass_ibuf->assign_metadata(metadata_ibuf->metadata(), metadata_ibuf->metadata_sharing_info);
    }

    imagecache_put(ima, read_keys[i], pass_ibuf);
    IMB_freeImBuf(pass_ibuf);
  }

  IMB_freeImBuf(metadata_ibuf);
}

/** Common stuff to do with images after loading. */
static void image_init_after_load(Image *ima, ImageUser *iuser, ImBuf * /*ibuf*/)
{
  /* Preview is null when it has never been used as an icon before.
   * Never handle previews/icons outside of main thread. */
  if (G.background == 0 && ima->preview == nullptr && BLI_thread_is_main()) {
    BKE_icon_changed(BKE_icon_id_ensure(&ima->id));
  }

  ImageTile *tile = BKE_image_get_tile_from_iuser(ima, iuser);
  /* Images should never get loaded if the corresponding tile does not exist,
   * but we should at least not crash if it happens due to a bug elsewhere. */
  BLI_assert(tile != nullptr);
  UNUSED_VARS_NDEBUG(tile);
}

static ImBufFlags imbuf_alpha_flags_for_image(Image *ima)
{
  switch (ima->alpha_mode) {
    case IMA_ALPHA_STRAIGHT:
      return ImBufFlags::Zero;
    case IMA_ALPHA_PREMUL:
      return ImBufFlags::AlphaPremul;
    case IMA_ALPHA_CHANNEL_PACKED:
      return ImBufFlags::AlphaChannelPacked;
    case IMA_ALPHA_IGNORE:
      return ImBufFlags::AlphaIgnore;
  }

  return ImBufFlags::Zero;
}

/**
 * \return the number of files will vary according to the stereo format.
 */
static int image_num_viewfiles(Image *ima)
{
  const bool is_multiview = BKE_image_is_multiview(ima);

  if (!is_multiview) {
    return 1;
  }
  if (ima->views_format == R_IMF_VIEWS_STEREO_3D) {
    return 1;
  }
  /* Views read from a multi-view EXR file have no file path. */
  if (ima->type == IMA_TYPE_MULTILAYER && ima->views.first()->filepath[0] == '\0') {
    return 1;
  }
  /* R_IMF_VIEWS_INDIVIDUAL */

  return ima->views.count();
}

static bool image_packedfiles_complete(const Image *ima, const int tot_viewfiles)
{
  /* Test if there is a packed file for every view file and tile. Files packed
   * before the views were known may have fewer, extra packed files are unused. */
  for (const int view : IndexRange(tot_viewfiles)) {
    for (const ImageTile &tile : ima->tiles) {
      bool found = false;
      for (const ImagePackedFile &imapf : ima->packedfiles) {
        if (imapf.view == view && imapf.tile_number == tile.tile_number) {
          found = true;
          break;
        }
      }
      if (!found) {
        return false;
      }
    }
  }
  return true;
}

static ImBuf *image_load_sequence_multilayer(Image *ima,
                                             ImageUser *iuser,
                                             ImageCacheKey key,
                                             int frame)
{
  /* Layers are shared by all frames and tiles, buffers are per frame and tile. */
  if (image_has_layers(ima)) {
    ImageCacheKey pass_key = key;
    pass_key.pass = image_user_find_pass(ima, iuser);
    if (ImBuf *ibuf = imagecache_get(ima, pass_key, nullptr)) {
      image_init_after_load(ima, iuser, ibuf);
      return ibuf;
    }
  }

  /* Load the buffers of this frame or tile, building the layers if needed. Without a pass in the
   * key, for caching the buffer of a file that is not multi-layer. */
  ImBuf *ibuf = image_load_image_file(ima, iuser, key, frame, true);
  if (ibuf) { /* actually an error */
    ima->type = IMA_TYPE_IMAGE;
    image_layers_replace(ima, {});
    printf("error, multi is normal image\n");
    return ibuf;
  }

  key.view = image_effective_view(ima, iuser);

  /* Cache null to indicate failed load. */
  if (!image_has_layers(ima)) {
    imagecache_put(ima, key, nullptr);
    return nullptr;
  }

  key.pass = image_user_find_pass(ima, iuser);
  ibuf = imagecache_get(ima, key, nullptr);
  if (ibuf) {
    image_init_after_load(ima, iuser, ibuf);
  }
  else {
    /* Cache null to indicate a missing pass. */
    imagecache_put(ima, key, nullptr);
  }

  return ibuf;
}

static ImBuf *load_movie_single(Image *ima, ImageUser *iuser, int frame, const int view_id)
{
  ImBuf *ibuf = nullptr;
  ImageAnim *ia;

  ia = static_cast<ImageAnim *>(BLI_findlink(&ima->anims, view_id));

  if (ia->anim == nullptr) {
    char filepath[FILE_MAX];
    ImBufFlags flags = (ima->flag & IMA_DEINTERLACE) ? ImBufFlags::Deinterlace : ImBufFlags::Zero;
    ImageUser iuser_t{};

    if (iuser) {
      iuser_t = *iuser;
    }

    iuser_t.view = view_id;

    BKE_image_user_file_path(&iuser_t, ima, filepath);

    /* FIXME: make several stream accessible in image editor, too. */
    ia->anim = openanim(filepath, flags, 0, false, &ima->colorspace_settings);

    /* let's initialize this user */
    if (ia->anim && iuser && iuser->frames == 0) {
      iuser->frames = MOV_get_duration_frames(ia->anim);
    }
  }

  if (ia->anim) {
    int dur = MOV_get_duration_frames(ia->anim);
    int fra = frame - 1;

    fra = std::max(fra, 0);
    fra = std::min(fra, dur - 1);
    ibuf = IMB_makeSingleUser(MOV_decode_frame(ia->anim, fra, IMB_PROXY_NONE));

    if (ibuf) {
      image_init_after_load(ima, iuser, ibuf);
    }
  }

  return ibuf;
}

static ImBuf *image_load_movie_file(Image *ima, ImageUser *iuser, int frame)
{
  ImBuf *ibuf = nullptr;
  const bool is_multiview = BKE_image_is_multiview(ima);
  const int tot_viewfiles = image_num_viewfiles(ima);
  if (!BLI_listbase_count_is_equal_to(&ima->anims, tot_viewfiles)) {
    image_free_anims(ima);

    for (int i = 0; i < tot_viewfiles; i++) {
      /* allocate the ImageAnim */
      ImageAnim *ia = MEM_new<ImageAnim>("Image Anim");
      BLI_addtail(&ima->anims, ia);
    }
  }

  if (!is_multiview) {
    ibuf = load_movie_single(ima, iuser, frame, 0);
    imagecache_put(ima, ImageCacheKey{.frame = frame}, ibuf);
  }
  else {
    const int totviews = ima->views.count();
    Array<ImBuf *> ibuf_arr(totviews);

    for (int i = 0; i < tot_viewfiles; i++) {
      ibuf_arr[i] = load_movie_single(ima, iuser, frame, i);
    }

    if (BKE_image_is_stereo(ima) && ima->views_format == R_IMF_VIEWS_STEREO_3D) {
      IMB_ImBufFromStereo3d(ima->stereo3d_format, ibuf_arr[0], ibuf_arr.data(), &ibuf_arr[1]);
    }

    for (int i = 0; i < totviews; i++) {
      imagecache_put(ima, ImageCacheKey{.frame = frame, .view = i}, ibuf_arr[i]);
    }

    /* return the original requested ImBuf */
    const int requested_view = iuser ? image_effective_view(ima, iuser) : 0;
    ibuf = ibuf_arr[(requested_view >= 0 && requested_view < totviews) ? requested_view : 0];

    /* "remove" the others (decrease their refcount) */
    for (int i = 0; i < totviews; i++) {
      if (ibuf_arr[i] != ibuf) {
        IMB_freeImBuf(ibuf_arr[i]);
      }
    }
  }

  return ibuf;
}

static ImBuf *load_image_single(Image *ima,
                                ImageUser *iuser,
                                int cfra,
                                const ImageCacheKey &key,
                                const int view_id,
                                const bool has_packed,
                                const bool is_sequence,
                                const bool layers_only,
                                bool *r_cache_ibuf)
{
  char filepath[FILE_MAX];
  ImBuf *ibuf = nullptr;
  ExrReadHandle *exr_handle = nullptr;
  ImBufFlags flag = ImBufFlags::ByteData | ImBufFlags::MultiLayer | ImBufFlags::Metadata |
                    imbuf_alpha_flags_for_image(ima);
  if (layers_only) {
    flag |= ImBufFlags::Test;
  }

  *r_cache_ibuf = true;
  const int tile_number = image_get_tile_number_from_iuser(ima, iuser);

  /* is there a PackedFile with this image ? */
  if (has_packed && !is_sequence) {
    for (ImagePackedFile &imapf : ima->packedfiles) {
      if (imapf.view == view_id && imapf.tile_number == tile_number) {
        if (imapf.packedfile) {
          uchar *data = static_cast<uchar *>(const_cast<void *>(imapf.packedfile->data));
          ibuf = IMB_load_image_from_memory(data,
                                            imapf.packedfile->size,
                                            flag,
                                            "<packed data>",
                                            nullptr,
                                            &ima->colorspace_settings);
          if (ibuf && flag_is_set(ibuf->flags, ImBufFlags::MultiLayer)) {
            exr_handle = IMB_exr_open_multilayer_from_memory(data, imapf.packedfile->size);
          }
        }
        break;
      }
    }
  }
  else {
    if (is_sequence && !layers_only) {
      ima->lastframe = cfra;
    }

    /* get the correct filepath */
    const bool is_tiled = (ima->source == IMA_SRC_TILED);
    if (!(is_sequence || is_tiled)) {
      BKE_image_user_frame_calc(ima, iuser, cfra);
    }

    ImageUser iuser_t{};
    if (iuser) {
      iuser_t = *iuser;
    }
    else {
      iuser_t.framenr = ima->lastframe;
    }

    iuser_t.view = view_id;

    /* Passes of multi-layer images are loaded on demand, from the same filepath
     * the layers were originally loaded from (in case it changed). */
    const std::string &layers_filepath = ima->runtime->layers.filepath;
    image_user_file_path(G_MAIN,
                         &iuser_t,
                         ima,
                         layers_filepath.empty() ? ima->filepath : layers_filepath.c_str(),
                         filepath,
                         true,
                         true);

    /* read ibuf */
    ibuf = IMB_load_image_from_filepath(filepath, flag, &ima->colorspace_settings);
    if (ibuf && flag_is_set(ibuf->flags, ImBufFlags::MultiLayer)) {
      exr_handle = IMB_exr_open_multilayer(filepath);
    }
  }

  if (ibuf) {
    if (flag_is_set(ibuf->flags, ImBufFlags::MultiLayer)) {
      /* Handle multilayer and multiview cases, don't assign ibuf here: the
       * multi-layer pixels are loaded into the Image.layers cache. The
       * loaded ibuf only contains metadata, so it is discarded here. */
      if (exr_handle) {
        if (layers_only) {
          image_create_layers(ima, exr_handle, IMB_exr_get_passes(exr_handle));
        }
        else {
          image_create_multilayer(ima, ibuf, exr_handle, key, iuser);
        }
        IMB_exr_close(exr_handle);
        ima->type = IMA_TYPE_MULTILAYER;
      }
      IMB_freeImBuf(ibuf);
      ibuf = nullptr;
      /* Null ibuf in the cache means the image failed to load. For multi-layer
       * EXR the pixels live in the per-Image cache, so leaving ibuf null here
       * is intentional. */
      *r_cache_ibuf = false;
    }
    else if (layers_only) {
      /* Not a multi-layer EXR file, only the header was read. */
      IMB_freeImBuf(ibuf);
      ibuf = nullptr;
      *r_cache_ibuf = false;
    }
    else {
      image_init_after_load(ima, iuser, ibuf);

      /* Remember which frame this sequence buffer holds, for per-frame cache management. */
      if (is_sequence) {
        ibuf->fileframe = cfra;
      }

      /* Make packed file for auto-pack. */
      if (!is_sequence && (has_packed == false) && (G.fileflags & G_FILE_AUTOPACK)) {
        ImagePackedFile *imapf = MEM_new<ImagePackedFile>("Image Pack-file");
        BLI_addtail(&ima->packedfiles, imapf);

        STRNCPY(imapf->filepath, filepath);
        imapf->view = view_id;
        imapf->tile_number = tile_number;
        imapf->packedfile = BKE_packedfile_new(
            nullptr, filepath, ID_BLEND_PATH_FROM_GLOBAL(&ima->id));

        BKE_image_clear_autosave(ima);
      }
    }
  }

  return ibuf;
}

/* warning, 'iuser' can be null
 * NOTE: Image->views was already populated (in image_update_views_format)
 */
static ImBuf *image_load_image_file(
    Image *ima, ImageUser *iuser, ImageCacheKey key, int cfra, bool is_sequence)
{
  ImBuf *ibuf = nullptr;
  const bool is_multiview = BKE_image_is_multiview(ima);
  const bool is_tiled = (ima->source == IMA_SRC_TILED);
  const int tot_viewfiles = image_num_viewfiles(ima);
  bool has_packed = BKE_image_has_packedfile(ima);

  /* Buffers loaded here always belong to the image's own pass (null for
   * multi-layer EXR, whose per-pass buffers are keyed in #image_create_multilayer). */
  key.pass = nullptr;

  /* Multi-layer EXR passes are loaded on demand, keep the passes loaded before. */
  const bool is_multilayer_loaded = ima->type == IMA_TYPE_MULTILAYER && image_has_layers(ima);

  if (!(is_sequence || is_tiled || is_multilayer_loaded)) {
    /* ensure clean ima */
    BKE_image_free_buffers(ima);
  }

  /* this should never happen, but just playing safe */
  if (!is_sequence && has_packed && !image_packedfiles_complete(ima, tot_viewfiles)) {
    BKE_image_free_packedfiles(ima);
    has_packed = false;
  }

  if (!is_multiview) {
    bool put_in_cache;
    ibuf = load_image_single(
        ima, iuser, cfra, key, 0, has_packed, is_sequence, false, &put_in_cache);
    if (put_in_cache) {
      key.view = IMA_NO_VIEW;
      imagecache_put(ima, key, ibuf);
    }
  }
  else {
    const int totviews = ima->views.count();
    BLI_assert(totviews > 0);

    /* With fewer view files than views, the remaining views are filled in below or unused. */
    Array<ImBuf *> ibuf_arr(totviews, nullptr);
    Array<bool> cache_ibuf_arr(totviews, false);

    const int requested_view = iuser ? image_effective_view(ima, iuser) : 0;
    for (int i = 0; i < tot_viewfiles; i++) {
      if (is_multilayer_loaded && tot_viewfiles > 1 && i != requested_view) {
        ibuf_arr[i] = nullptr;
        cache_ibuf_arr[i] = false;
        continue;
      }
      ibuf_arr[i] = load_image_single(
          ima, iuser, cfra, key, i, has_packed, is_sequence, false, &cache_ibuf_arr[i]);
    }

    /* multi-views/multi-layers OpenEXR files directly populate ima, and return null ibuf... */
    if (BKE_image_is_stereo(ima) && ima->views_format == R_IMF_VIEWS_STEREO_3D && ibuf_arr[0] &&
        tot_viewfiles == 1 && totviews >= 2)
    {
      IMB_ImBufFromStereo3d(ima->stereo3d_format, ibuf_arr[0], ibuf_arr.data(), &ibuf_arr[1]);
    }

    /* return the original requested ImBuf */
    const int ibuf_index = (requested_view >= 0 && requested_view < totviews) ? requested_view : 0;
    ibuf = ibuf_arr[ibuf_index];

    for (int i = 0; i < totviews; i++) {
      if (cache_ibuf_arr[i]) {
        key.view = i;
        imagecache_put(ima, key, ibuf_arr[i]);
      }
    }

    /* "remove" the others (decrease their refcount) */
    for (int i = 0; i < totviews; i++) {
      if (ibuf_arr[i] != ibuf) {
        IMB_freeImBuf(ibuf_arr[i]);
      }
    }
  }

  return ibuf;
}

static int image_effective_view(Image *ima, const ImageUser *iuser)
{
  if (!BKE_image_is_multiview(ima)) {
    return IMA_NO_VIEW;
  }
  /* Backdrop hack / workaround when there is no `iuser`. */
  if ((ima->source == IMA_SRC_VIEWER) && (ima->type == IMA_TYPE_COMPOSITE) && (iuser == nullptr) &&
      BKE_image_is_stereo(ima))
  {
    return ima->eye;
  }
  return image_user_view_index(ima, iuser);
}

void BKE_image_populate_cache_from_autosave(Image *ima)
{
  if (!(ima->flag & IMA_AUTOSAVE_TEMPPACK)) {
    const int count = BLI_listbase_count(&ima->autosave_packedfiles);
    if (count != 0) {
      /* Logically, this shouldn't happen but avoid returning early and leaving the file in an
       * invalid state if we encounter this situation. */
      CLOG_ERROR(
          &LOG,
          "Image (%s) has %d autosaved files but no `IMA_AUTOSAVE_TEMPPACK` flag! Restoring flag.",
          ima->id.name,
          count);
      ima->flag |= IMA_AUTOSAVE_TEMPPACK;
    }
    else {
      return;
    }
  }

  std::scoped_lock lock(ima->runtime->cache_mutex);

  const bool tiled = ima->source == IMA_SRC_TILED;
  const bool has_multiple_views = BKE_image_is_multiview(ima);

  const ImBufFlags flag = ImBufFlags::ByteData | ImBufFlags::Metadata |
                          imbuf_alpha_flags_for_image(ima);
  for (ImagePackedFile &imapf : ima->autosave_packedfiles) {
    if (imapf.packedfile) {
      const int tile_number = tiled ? imapf.tile_number : 0;
      const int view = has_multiple_views ? imapf.view : IMA_NO_VIEW;

      ImBuf *ibuf = IMB_load_image_from_memory(
          static_cast<uchar *>(const_cast<void *>(imapf.packedfile->data)),
          imapf.packedfile->size,
          flag,
          "<packed data>",
          nullptr,
          &ima->colorspace_settings);
      if (ibuf) {
        ibuf->userflags |= IB_BITMAPDIRTY;
        imagecache_put(ima, ImageCacheKey{.tile_number = tile_number, .view = view}, ibuf);
        IMB_freeImBuf(ibuf);
      }
    }
  }

  BKE_image_clear_autosave(ima);
}

/* Fetch the buffer of a loaded multi-layer EXR file from the Image.layers cache,
 * (re)building the layers and cache from the file when needed. */
static ImBuf *image_get_ibuf_multilayer(Image *ima, ImageUser *iuser)
{
  /* The layers are loaded; try the cache first. */
  if (image_has_layers(ima)) {
    const ImagePass *pass = image_user_find_pass(ima, iuser);
    ImBuf *ibuf = imagecache_get(
        ima, ImageCacheKey{.pass = pass, .view = image_effective_view(ima, iuser)}, nullptr);
    if (ibuf) {
      return ibuf;
    }
    /* Buffers were evicted from the cache; fall through to reload them. */
  }

  ImBuf *ibuf = image_load_image_file(ima, iuser, ImageCacheKey{}, 0, false);
  if (ibuf) {
    /* Not a multi-layer EXR after all. */
    ima->type = IMA_TYPE_IMAGE;
    image_layers_replace(ima, {});
    return ibuf;
  }

  if (image_has_layers(ima)) {
    const ImagePass *pass = image_user_find_pass(ima, iuser);
    ibuf = imagecache_get(
        ima, ImageCacheKey{.pass = pass, .view = image_effective_view(ima, iuser)}, nullptr);
    if (ibuf) {
      image_init_after_load(ima, iuser, ibuf);
    }
    else {
      /* Cache null to indicate a missing pass. */
      imagecache_put(
          ima, ImageCacheKey{.pass = pass, .view = image_effective_view(ima, iuser)}, nullptr);
    }
  }

  /* Cache null to indicate failed load. A failed file load applies to all passes. */
  if (ibuf == nullptr && !image_has_layers(ima)) {
    imagecache_put(ima, ImageCacheKey{.view = image_effective_view(ima, iuser)}, nullptr);
  }

  return ibuf;
}

/** First pass of the render layer for the view, falling back to the first pass. */
static RenderPass *image_render_layer_first_pass(RenderLayer *rl, const int view)
{
  RenderPass *first = rl->passes.first();
  if (first == nullptr) {
    return nullptr;
  }
  for (RenderPass &rpass : rl->passes) {
    if (STREQ(rpass.name, first->name) && rpass.view_id == view) {
      return &rpass;
    }
  }
  return first;
}

/* showing RGBA result itself (from compo/sequence) or
 * like exr, using layers etc */
/* always returns a single ibuf, also during render progress */
static ImBuf *image_get_render_result(Image *ima, ImageUser *iuser, void **r_lock)
{
  RenderView *rv;
  ImBuf *pass_ibuf = nullptr;
  float dither;

  Scene *scene = BKE_image_owner_scene(ima);
  if (!(iuser && scene)) {
    return nullptr;
  }
  const bool from_render = (scene->render_slot == scene->last_render_slot);

  /* if we the caller is not going to release the lock, don't give the image */
  if (!r_lock) {
    return nullptr;
  }

  Render *re = RE_GetSceneRender(scene);

  const int actview = image_user_view_index(ima, iuser);

  RenderResult rres{};
  RenderSlot *slot;
  if (from_render) {
    RE_AcquireResultImage(re, &rres, actview);
  }
  else if ((slot = BKE_image_get_renderslot(scene, scene->render_slot)) && slot->render) {
    rres = *(slot->render);
    rres.have_combined = (rres.views.first())->ibuf != nullptr;
  }

  if (!(rres.rectx > 0 && rres.recty > 0)) {
    if (from_render) {
      RE_ReleaseResultImage(re);
    }
    return nullptr;
  }

  /* release is done in BKE_image_release_ibuf using r_lock */
  if (from_render) {
    BLI_thread_lock(LOCK_VIEWER);
    *r_lock = re;
    rv = nullptr;
  }
  else {
    rv = static_cast<RenderView *>(BLI_findlink(&rres.views, actview));
    if (rv == nullptr) {
      rv = rres.views.first();
    }
  }

  /* this gives active layer, composite or sequence result */
  if (rv == nullptr) {
    pass_ibuf = rres.ibuf;
  }
  else {
    pass_ibuf = rv->ibuf;
  }

  dither = scene->r.dither_intensity;

  const bool show_output = BKE_image_user_render_stage(ima, iuser) != IMA_RENDER_STAGE_LAYERS;
  if (show_output && rres.have_combined) {
    /* Compositor or sequencer output. */
  }
  else if (show_output) {
    /* Without output, fall back to the first layer like final renders. While rendering, show
     * the progress of the layer being rendered instead. */
    RenderLayer *rl = (from_render && G.is_rendering) ?
                          RE_GetRenderLayer(&rres, iuser->layer_name) :
                          nullptr;
    if (rl == nullptr) {
      rl = rres.layers.first();
    }
    RenderPass *rpass = (rl) ? image_render_layer_first_pass(rl, actview) : nullptr;
    pass_ibuf = (rpass) ? rpass->ibuf : nullptr;
  }
  else if (rres.layers.first()) {
    /* Render layer and pass. */
    RenderLayer *rl = RE_GetRenderLayer(&rres, iuser->layer_name);
    if (rl == nullptr) {
      rl = rres.layers.first();
    }
    /* A running render has no #rv, look up the view by id then. */
    const RenderView *view = rv ? rv : RE_RenderViewGetById(&rres, actview);
    RenderPass *rpass = RE_pass_find_by_name(rl, iuser->pass_name, view ? view->name : "");
    if (rpass == nullptr) {
      rpass = image_render_layer_first_pass(rl, actview);
    }
    if (rpass) {
      pass_ibuf = rpass->ibuf;
      if (!STREQ(rpass->name, RE_PASSNAME_COMBINED)) {
        dither = 0.0f; /* don't dither passes */
      }
    }
  }

  /* Put an empty image buffer to the cache. This allows to achieve the following:
   *
   * 1. It makes it so the generic logic in the #BKE_image_has_loaded_ibuf properly detects that
   * an Image used to display render result has loaded image buffer.
   *
   * Surely there are all the design questions about scene-dependent Render Result image
   * data-block, and the behavior of the flag dependent on whether the Render Result image was ever
   * shown on screen. The purpose of this code is to preserve the Python API behavior to the level
   * prior to the #RenderResult refactor to use #ImBuf which happened for Blender 4.0.
   *
   * 2. Provides an image buffer which can be used to communicate the render resolution (with
   * possible border render applied to it) prior to the actual pixels storage is allocated. */
  if (ima->runtime->cache == nullptr) {
    ImBuf *empty_ibuf = IMB_allocImBuf(0, 0, ImBufFlags::Zero);
    imagecache_put(ima, ImageCacheKey{}, empty_ibuf);

    /* The cache references the image buffer, and the freeing only happens if the buffer has 0
     * references at the time when the #IMB_freeImBuf() is called. This particular image buffer is
     * to be freed together with the cache, without any extra reference counting done by any image
     * pixel accessor. */
    IMB_freeImBuf(empty_ibuf);
  }

  if (pass_ibuf) {
    /* TODO(@sergey): Perhaps its better to assign dither when #ImBuf is allocated for the render
     * result. It will avoid modification here, and allow comparing render results with different
     * dither applied to them. */
    pass_ibuf->dither = dither;

    IMB_refImBuf(pass_ibuf);
  }
  else {
    pass_ibuf = imagecache_get(ima, ImageCacheKey{}, nullptr);

    /* Assign the current render resolution to the image buffer.
     * The actual storage is still empty. The intended use is to merely communicate the actual
     * render resolution prior to render border is "un-cropped". */
    pass_ibuf->x = rres.rectx;
    pass_ibuf->y = rres.recty;
  }

  return pass_ibuf;
}

static ImageCacheKey image_get_cache_key(Image *ima, ImageUser *iuser)
{
  ImageCacheKey key;

  /* For a loaded multi-layer EXR or render-result viewer the pass is part
   * of the buffer identity. Images without layers only have a view to resolve. */
  if (ima->type == IMA_TYPE_MULTILAYER && image_has_layers(ima)) {
    key.pass = image_user_find_pass(ima, iuser);
  }

  if (ELEM(ima->source, IMA_SRC_MOVIE, IMA_SRC_SEQUENCE)) {
    key.frame = iuser ? iuser->framenr : ima->lastframe;
  }
  else if (ima->source == IMA_SRC_TILED) {
    key.tile_number = image_get_tile_number_from_iuser(ima, iuser);
  }

  key.view = image_effective_view(ima, iuser);

  return key;
}

/* Get the ibuf from an image cache for a given image user.
 *
 * Returns referenced image buffer if it exists, callee is to
 * call IMB_freeImBuf to de-reference the image buffer after
 * it's done handling it.
 */
static ImBuf *image_get_cached_ibuf(Image *ima,
                                    ImageUser *iuser,
                                    ImageCacheKey *r_key,
                                    bool *r_is_cached_empty)
{
  ImBuf *ibuf = nullptr;
  const ImageCacheKey key = image_get_cache_key(ima, iuser);

  /* see if we already have an appropriate ibuf, with image source and type */
  if (ima->source == IMA_SRC_MOVIE) {
    ibuf = imagecache_get(ima, key, r_is_cached_empty);
    ima->lastframe = key.frame;
  }
  else if (ima->source == IMA_SRC_SEQUENCE) {
    if (ima->type == IMA_TYPE_IMAGE) {
      ibuf = imagecache_get(ima, key, r_is_cached_empty);
      ima->lastframe = key.frame;
    }
    else if (ima->type == IMA_TYPE_MULTILAYER) {
      ibuf = imagecache_get(ima, key, r_is_cached_empty);
      ima->lastframe = key.frame;
    }
  }
  else if (ima->source == IMA_SRC_FILE) {
    if (ELEM(ima->type, IMA_TYPE_IMAGE, IMA_TYPE_MULTILAYER)) {
      ibuf = imagecache_get(ima, key, r_is_cached_empty);
    }
  }
  else if (ima->source == IMA_SRC_GENERATED) {
    ibuf = imagecache_get(ima, key, r_is_cached_empty);
  }
  else if (ima->source == IMA_SRC_VIEWER) {
    /* always verify entirely, not that this shouldn't happen
     * as part of texture sampling in rendering anyway, so not
     * a big bottleneck */
  }
  else if (ima->source == IMA_SRC_TILED) {
    if (ELEM(ima->type, IMA_TYPE_IMAGE, IMA_TYPE_MULTILAYER)) {
      ibuf = imagecache_get(ima, key, r_is_cached_empty);
    }
  }

  if (r_key) {
    *r_key = key;
  }

  return ibuf;
}

BLI_INLINE bool image_quick_test(Image *ima, const ImageUser *iuser)
{
  if (ima == nullptr) {
    return false;
  }

  ImageTile *tile = BKE_image_get_tile_from_iuser(ima, iuser);
  if (tile == nullptr) {
    return false;
  }

  return true;
}

/**
 * Checks optional #ImageUser and verifies/creates #ImBuf. If ensure_host_buffer is true and the
 * image buffer has GPU data, they will be read to the host.
 *
 * \warning Not thread-safe, so callee should worry about thread locks.
 */
static ImBuf *image_acquire_ibuf(Image *ima,
                                 ImageUser *iuser,
                                 void **r_lock,
                                 const bool ensure_host_buffer,
                                 bool *r_load_failed,
                                 const bool cached_only)
{
  ImBuf *ibuf = nullptr;
  ImageCacheKey key;

  if (r_lock) {
    *r_lock = nullptr;
  }
  if (r_load_failed) {
    *r_load_failed = false;
  }

  /* quick reject tests */
  if (!image_quick_test(ima, iuser)) {
    return nullptr;
  }

  bool is_cached_empty = false;
  ibuf = image_get_cached_ibuf(ima, iuser, &key, &is_cached_empty);
  if (is_cached_empty) {
    if (r_load_failed) {
      *r_load_failed = true;
    }
    return nullptr;
  }

  if (ibuf == nullptr && cached_only) {
    /* Don't load from file. */
    return nullptr;
  }

  if (ibuf == nullptr) {
    /* We are sure we have to load the ibuf, using source and type. */
    if (ima->source == IMA_SRC_MOVIE) {
      /* Source is from single file, use flip-book to store ibuf. */
      ibuf = image_load_movie_file(ima, iuser, key.frame);
    }
    else if (ima->source == IMA_SRC_SEQUENCE) {
      if (ima->type == IMA_TYPE_IMAGE) {
        /* Regular files, ibufs in flip-book, allows saving. */
        ibuf = image_load_image_file(ima, iuser, key, key.frame, true);
      }
      /* no else; on load the ima type can change */
      if (ima->type == IMA_TYPE_MULTILAYER) {
        /* Only 1 layer/pass stored in imbufs, no EXR-handle anim storage, no saving. */
        ibuf = image_load_sequence_multilayer(ima, iuser, key, key.frame);
      }
    }
    else if (ima->source == IMA_SRC_TILED) {
      /* Nothing was cached. Check to see if the tile should be generated. */
      ImageTile *tile = BKE_image_get_tile(ima, key.tile_number);
      if ((tile->gen_flag & IMA_GEN_TILE) != 0) {
        ibuf = add_ibuf_for_tile(ima, tile);
        imagecache_put(ima, key, ibuf);
      }
      else {
        if (ima->type == IMA_TYPE_IMAGE) {
          /* Regular files, ibufs in flip-book, allows saving */
          ibuf = image_load_image_file(ima, iuser, key, 0, false);
        }
        /* no else; on load the ima type can change */
        if (ima->type == IMA_TYPE_MULTILAYER) {
          /* Only 1 layer/pass stored in imbufs, no EXR-handle anim storage, no saving. */
          ibuf = image_load_sequence_multilayer(ima, iuser, key, 0);
        }
      }
    }
    else if (ima->source == IMA_SRC_FILE) {

      if (ima->type == IMA_TYPE_IMAGE) {
        /* cfra only for '#', this global is OK */
        ibuf = image_load_image_file(ima, iuser, ImageCacheKey{}, key.frame, false);
      }
      /* no else; on load the ima type can change */
      if (ima->type == IMA_TYPE_MULTILAYER) {
        /* keeps render result, stores ibufs in listbase, allows saving */
        ibuf = image_get_ibuf_multilayer(ima, iuser);
      }
    }
    else if (ima->source == IMA_SRC_GENERATED) {
      /* Generated is: `ibuf` is allocated dynamically. */
      /* UV test-grid or black or solid etc. */
      ImageTile *base_tile = BKE_image_get_tile(ima, 0);
      if (base_tile->gen_x == 0) {
        base_tile->gen_x = 1024;
      }
      if (base_tile->gen_y == 0) {
        base_tile->gen_y = 1024;
      }
      if (base_tile->gen_depth == 0) {
        base_tile->gen_depth = 24;
      }
      ibuf = add_ibuf_for_tile(ima, base_tile);
      imagecache_put(ima, key, ibuf);
    }
    else if (ima->source == IMA_SRC_VIEWER) {
      if (ima->type == IMA_TYPE_R_RESULT) {
        /* always verify entirely, and potentially
         * returns pointer to release later */
        ibuf = image_get_render_result(ima, iuser, r_lock);
      }
      else if (ima->type == IMA_TYPE_COMPOSITE) {
        /* requires lock/unlock, otherwise don't return image */
        if (r_lock) {
          /* unlock in BKE_image_release_ibuf */
          BLI_thread_lock(LOCK_VIEWER);
          *r_lock = ima;

          /* XXX anim play for viewer nodes not yet supported */
          /* XXX iuser ? iuser->framenr : 0; */
          ibuf = imagecache_get(ima, key, nullptr);

          if (!ibuf) {
            /* Composite Viewer, all handled in compositor */
            /* fake ibuf, will be filled in compositor */
            ibuf = IMB_allocImBuf(256, 256, ImBufFlags::ByteData | ImBufFlags::FloatData);
            imagecache_put(ima, key, ibuf);
          }
        }
      }
    }

    /* We only want movies and sequences to be memory limited. */
    if (ibuf != nullptr && !ELEM(ima->source, IMA_SRC_MOVIE, IMA_SRC_SEQUENCE)) {
      ibuf->userflags |= IB_PERSISTENT;
    }
  }

  if (ensure_host_buffer) {
    IMB_ensure_host_buffer(ibuf);
  }

  return ibuf;
}

ImBuf *BKE_image_acquire_ibuf(Image *ima, ImageUser *iuser, void **r_lock)
{
  /* NOTE: same as #image_acquire_ibuf, but can be used to retrieve images being rendered in
   * a thread safe way, always call both acquire and release. */

  if (ima == nullptr) {
    if (r_lock) {
      *r_lock = nullptr;
    }
    return nullptr;
  }

  std::scoped_lock lock(ima->runtime->cache_mutex);
  return image_acquire_ibuf(ima, iuser, r_lock, true);
}

/* Identical to BKE_image_acquire_ibuf but passing false to the ensure_host_buffer argument for the
 * image_acquire_ibuf function. */
ImBuf *BKE_image_acquire_ibuf_gpu(
    Image *ima, ImageUser *iuser, void **r_lock, bool *r_load_failed, const bool cached_only)
{
  if (ima == nullptr) {
    if (r_lock) {
      *r_lock = nullptr;
    }
    if (r_load_failed) {
      *r_load_failed = false;
    }
    return nullptr;
  }

  std::scoped_lock lock(ima->runtime->cache_mutex);
  return image_acquire_ibuf(ima, iuser, r_lock, false, r_load_failed, cached_only);
}

void BKE_image_release_ibuf(Image *ima, ImBuf *ibuf, void *lock)
{
  if (lock != nullptr) {
    /* for getting image during threaded render / compositing, need to release */
    if (lock == ima) {
      BLI_thread_unlock(LOCK_VIEWER); /* viewer image */
    }
    else {
      RE_ReleaseResultImage(static_cast<Render *>(lock)); /* render result */
      BLI_thread_unlock(LOCK_VIEWER);                     /* view image imbuf */
    }
  }

  if (ibuf) {
    std::scoped_lock lock(ima->runtime->cache_mutex);
    IMB_freeImBuf(ibuf);
  }
}

bool BKE_image_has_ibuf(Image *ima, ImageUser *iuser)
{
  ImBuf *ibuf;

  /* quick reject tests */
  if (!image_quick_test(ima, iuser)) {
    return false;
  }

  std::scoped_lock lock(ima->runtime->cache_mutex);

  ibuf = image_get_cached_ibuf(ima, iuser, nullptr, nullptr);

  if (!ibuf) {
    ibuf = image_acquire_ibuf(ima, iuser, nullptr, false);
  }

  IMB_freeImBuf(ibuf);

  return ibuf != nullptr;
}

ImBuf *BKE_image_preview(Image *ima, const short max_size, short *r_width, short *r_height)
{
  void *lock;
  ImBuf *image_ibuf = BKE_image_acquire_ibuf(ima, nullptr, &lock);
  if (image_ibuf == nullptr) {
    return nullptr;
  }

  ImBuf *preview = IMB_dupImBuf(image_ibuf);
  float scale = float(max_size) / float(std::max(image_ibuf->x, image_ibuf->y));
  if (r_width) {
    *r_width = image_ibuf->x;
  }
  if (r_height) {
    *r_height = image_ibuf->y;
  }
  BKE_image_release_ibuf(ima, image_ibuf, lock);

  /* Resize. */
  IMB_scale(preview, scale * image_ibuf->x, scale * image_ibuf->y, IMBScaleFilter::Box, false);
  IMB_byte_from_float(preview);

  return preview;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Pool for Image Buffers
 * \{ */

struct ImagePoolItem {
  ImagePoolItem *next, *prev;
  Image *image;
  ImBuf *ibuf;
  ImageCacheKey key;
};

struct ImagePool {
  ListBaseT<ImagePoolItem> image_buffers = {};
  BLI_mempool *memory_pool = nullptr;
  Mutex mutex;
};

ImagePool *BKE_image_pool_new()
{
  ImagePool *pool = MEM_new<ImagePool>(__func__);
  pool->memory_pool = BLI_mempool_create(sizeof(ImagePoolItem), 0, 128, BLI_MEMPOOL_NOP);
  return pool;
}

void BKE_image_pool_free(ImagePool *pool)
{
  /* Use single lock to dereference all the image buffers. */
  {
    std::scoped_lock lock(pool->mutex);
    for (ImagePoolItem *item = pool->image_buffers.first(); item != nullptr; item = item->next) {
      if (item->ibuf != nullptr) {
        std::scoped_lock lock(item->image->runtime->cache_mutex);
        IMB_freeImBuf(item->ibuf);
      }
    }

    BLI_mempool_destroy(pool->memory_pool);
  }
  MEM_delete(pool);
}

BLI_INLINE ImBuf *image_pool_find_item(ImagePool *pool,
                                       Image *image,
                                       ImageCacheKey key,
                                       bool *r_found)
{
  for (ImagePoolItem &item : pool->image_buffers) {
    if (item.image == image && item.key == key) {
      *r_found = true;
      return item.ibuf;
    }
  }

  *r_found = false;
  return nullptr;
}

ImBuf *BKE_image_pool_acquire_ibuf(Image *ima, ImageUser *iuser, ImagePool *pool)
{
  ImBuf *ibuf;
  bool found;

  if (!image_quick_test(ima, iuser)) {
    return nullptr;
  }

  if (pool == nullptr) {
    /* Pool could be null, in this case use general acquire function. */
    return BKE_image_acquire_ibuf(ima, iuser, nullptr);
  }

  const ImageCacheKey key = image_get_cache_key(ima, iuser);

  /* Use double-checked locking, to avoid locking when the requested image buffer is already in the
   * pool. */

  ibuf = image_pool_find_item(pool, ima, key, &found);
  if (found) {
    return ibuf;
  }

  /* Lock the pool, to allow thread-safe modification of the content of the pool. */
  std::scoped_lock lock(pool->mutex);

  ibuf = image_pool_find_item(pool, ima, key, &found);

  /* Will also create item even in cases image buffer failed to load,
   * prevents trying to load the same buggy file multiple times. */
  if (!found) {
    ImagePoolItem *item;

    /* Thread-safe acquisition of an image buffer from the image.
     * The acquisition does not use image pools, so there is no risk of recursive or out-of-order
     * mutex locking. */
    ibuf = BKE_image_acquire_ibuf(ima, iuser, nullptr);

    item = static_cast<ImagePoolItem *>(BLI_mempool_alloc(pool->memory_pool));
    item->image = ima;
    item->key = key;
    item->ibuf = ibuf;

    BLI_addtail(&pool->image_buffers, item);
  }

  return ibuf;
}

void BKE_image_pool_release_ibuf(Image *ima, ImBuf *ibuf, ImagePool *pool)
{
  /* if pool wasn't actually used, use general release stuff,
   * for pools image buffers will be dereferenced on pool free
   */
  if (pool == nullptr) {
    BKE_image_release_ibuf(ima, ibuf, nullptr);
  }
}

bool BKE_image_user_match(const ImageUser &a, const ImageUser &b)
{
  return a.frames == b.frames && a.offset == b.offset && a.sfra == b.sfra && a.cycl == b.cycl &&
         a.view == b.view && a.multiview_eye == b.multiview_eye &&
         (a.flag & IMA_SHOW_STEREO) == (b.flag & IMA_SHOW_STEREO) && a.layer == b.layer &&
         a.pass == b.pass && STREQ(a.layer_name, b.layer_name) &&
         STREQ(a.pass_name, b.pass_name) && a.tile == b.tile;
}

int BKE_image_user_frame_get(const ImageUser *iuser, int cfra, bool *r_is_in_range)
{
  const int len = iuser->frames;

  if (r_is_in_range) {
    *r_is_in_range = false;
  }

  if (len == 0) {
    return 0;
  }

  int framenr;
  cfra = cfra - iuser->sfra + 1;

  /* cyclic */
  if (iuser->cycl) {
    cfra = ((cfra) % len);
    if (cfra < 0) {
      cfra += len;
    }
    if (cfra == 0) {
      cfra = len;
    }

    if (r_is_in_range) {
      *r_is_in_range = true;
    }
  }

  if (cfra < 0) {
    cfra = 0;
  }
  else if (cfra > len) {
    cfra = len;
  }
  else {
    if (r_is_in_range) {
      *r_is_in_range = true;
    }
  }

  /* transform to images space */
  framenr = cfra;
  framenr = std::min(framenr, iuser->frames);

  if (iuser->cycl) {
    framenr = ((framenr) % len);
    while (framenr < 0) {
      framenr += len;
    }
    if (framenr == 0) {
      framenr = len;
    }
  }

  /* important to apply after else we can't loop on frames 100 - 110 for eg. */
  framenr += iuser->offset;

  return framenr;
}

void BKE_image_user_frame_calc(Image *ima, ImageUser *iuser, int cfra)
{
  if (iuser) {
    if (ima && BKE_image_is_animated(ima)) {
      /* Compute current frame for animated image. */
      bool is_in_range;
      const int framenr = BKE_image_user_frame_get(iuser, cfra, &is_in_range);

      if (is_in_range) {
        iuser->flag |= IMA_USER_FRAME_IN_RANGE;
      }
      else {
        iuser->flag &= ~IMA_USER_FRAME_IN_RANGE;
      }

      iuser->framenr = framenr;
    }
    else {
      /* Set fixed frame number for still image. */
      iuser->framenr = 0;
      iuser->flag |= IMA_USER_FRAME_IN_RANGE;
    }

    iuser->flag &= ~IMA_NEED_FRAME_RECALC;
  }
}

/* goes over all ImageUsers, and sets frame numbers if auto-refresh is set */
static void image_editors_update_frame(Image *ima,
                                       ID * /*iuser_id*/,
                                       ImageUser *iuser,
                                       void *customdata)
{
  if (ima && BKE_image_is_animated(ima)) {
    if ((iuser->flag & IMA_ANIM_ALWAYS) || (iuser->flag & IMA_NEED_FRAME_RECALC)) {
      int cfra = *static_cast<int *>(customdata);

      BKE_image_user_frame_calc(ima, iuser, cfra);
    }
  }
}

void BKE_image_editors_update_frame(const Main *bmain, int cfra)
{
  /* This only updates images used by the user interface. For others the
   * dependency graph will call BKE_image_user_id_eval_animation. */
  wmWindowManager *wm = bmain->wm.first();
  image_walk_id_all_users(&wm->id, false, &cfra, image_editors_update_frame);
}

static void image_user_id_has_animation(Image *ima,
                                        ID * /*iuser_id*/,
                                        ImageUser * /*iuser*/,
                                        void *customdata)
{
  if (ima && BKE_image_is_animated(ima)) {
    *static_cast<bool *>(customdata) = true;
  }
}

bool BKE_image_user_id_has_animation(ID *id)
{
  /* For the dependency graph, this does not consider nested node
   * trees as these are handled as their own data-block. */
  bool has_animation = false;
  bool skip_nested_nodes = true;
  image_walk_id_all_users(id, skip_nested_nodes, &has_animation, image_user_id_has_animation);
  return has_animation;
}

static void image_user_id_eval_animation(Image *ima,
                                         ID * /*iduser_id*/,
                                         ImageUser *iuser,
                                         void *customdata)
{
  if (ima && BKE_image_is_animated(ima)) {
    Depsgraph *depsgraph = static_cast<Depsgraph *>(customdata);

    if ((iuser->flag & IMA_ANIM_ALWAYS) || (iuser->flag & IMA_NEED_FRAME_RECALC) ||
        (DEG_get_mode(depsgraph) == DAG_EVAL_RENDER))
    {
      float cfra = DEG_get_ctime(depsgraph);

      BKE_image_user_frame_calc(ima, iuser, cfra);
    }
  }
}

void BKE_image_user_id_eval_animation(Depsgraph *depsgraph, ID *id)
{
  /* This is called from the dependency graph to update the image
   * users in data-blocks. It computes the current frame number
   * and tags the image to be refreshed.
   * This does not consider nested node trees as these are handled
   * as their own data-block. */
  bool skip_nested_nodes = true;
  image_walk_id_all_users(id, skip_nested_nodes, depsgraph, image_user_id_eval_animation);
}

void BKE_image_user_file_path(const ImageUser *iuser, const Image *ima, char *filepath)
{
  BKE_image_user_file_path_ex(G_MAIN, iuser, ima, filepath, true, true);
}

static void image_user_file_path(const Main *bmain,
                                 const ImageUser *iuser,
                                 const Image *ima,
                                 const char *base_filepath,
                                 char *filepath,
                                 const bool resolve_udim,
                                 const bool resolve_multiview)
{
  if (resolve_multiview && BKE_image_is_multiview(ima) && iuser) {
    ImageView *iv = static_cast<ImageView *>(BLI_findlink(&ima->views, iuser->view));
    if (iv && iv->filepath[0]) {
      BLI_strncpy(filepath, iv->filepath, FILE_MAX);
    }
    else {
      BLI_strncpy(filepath, base_filepath, FILE_MAX);
    }
  }
  else {
    BLI_strncpy(filepath, base_filepath, FILE_MAX);
  }

  if (ELEM(ima->source, IMA_SRC_SEQUENCE, IMA_SRC_TILED)) {
    char head[FILE_MAX], tail[FILE_MAX];
    ushort numlen;

    int index;
    if (ima->source == IMA_SRC_SEQUENCE) {
      index = iuser ? iuser->framenr : ima->lastframe;
      BLI_path_sequence_decode(filepath, head, tail, &numlen);
      BLI_path_sequence_encode(MutableCStr(filepath, FILE_MAX), head, tail, numlen, index);
    }
    else if (resolve_udim) {
      index = image_get_tile_number_from_iuser(ima, iuser);

      eUDIM_TILE_FORMAT tile_format;
      char *udim_pattern = BKE_image_get_tile_strformat(filepath, &tile_format);
      BKE_image_set_filepath_from_tile_number(filepath, udim_pattern, tile_format, index);
      MEM_SAFE_DELETE(udim_pattern);
    }
  }

  BLI_path_abs(filepath, ID_BLEND_PATH(bmain, &ima->id));
}

void BKE_image_user_file_path_ex(const Main *bmain,
                                 const ImageUser *iuser,
                                 const Image *ima,
                                 char *filepath,
                                 const bool resolve_udim,
                                 const bool resolve_multiview)
{
  image_user_file_path(
      bmain, iuser, ima, ima->filepath, filepath, resolve_udim, resolve_multiview);
}

bool BKE_image_has_alpha(Image *image)
{
  void *lock;
  ImBuf *ibuf = BKE_image_acquire_ibuf(image, nullptr, &lock);
  bool result = ibuf ? ibuf->can_contain_alpha() : false;
  BKE_image_release_ibuf(image, ibuf, lock);
  return result;
}

bool BKE_image_is_float(Image *image)
{
  if (image == nullptr) {
    return false;
  }

  void *lock;
  ImBuf *ibuf = BKE_image_acquire_ibuf(image, nullptr, &lock);
  if (ibuf == nullptr) {
    BKE_image_release_ibuf(image, ibuf, &lock);
    return false;
  }

  const bool is_float = ibuf->float_data() != nullptr;
  BKE_image_release_ibuf(image, ibuf, lock);
  return is_float;
}

void BKE_image_get_size(Image *image, ImageUser *iuser, int *r_width, int *r_height)
{
  ImBuf *ibuf = nullptr;
  void *lock;

  if (image != nullptr) {
    ibuf = BKE_image_acquire_ibuf(image, iuser, &lock);
  }

  if (ibuf && ibuf->x > 0 && ibuf->y > 0) {
    *r_width = ibuf->x;
    *r_height = ibuf->y;
  }
  else if (image != nullptr && image->type == IMA_TYPE_R_RESULT &&
           BKE_image_owner_scene(image) != nullptr)
  {
    BKE_render_resolution(&BKE_image_owner_scene(image)->r, true, r_width, r_height);
  }
  else {
    *r_width = IMG_SIZE_FALLBACK;
    *r_height = IMG_SIZE_FALLBACK;
  }

  if (image != nullptr) {
    BKE_image_release_ibuf(image, ibuf, lock);
  }
}

void BKE_image_get_size_fl(Image *image, ImageUser *iuser, float r_size[2])
{
  int width, height;
  BKE_image_get_size(image, iuser, &width, &height);

  r_size[0] = float(width);
  r_size[1] = float(height);
}

void BKE_image_get_aspect(Image *image, float *r_aspx, float *r_aspy)
{
  *r_aspx = 1.0;

  /* x is always 1 */
  if (image) {
    *r_aspy = image->aspy / image->aspx;
  }
  else {
    *r_aspy = 1.0f;
  }
}

uchar *BKE_image_get_pixels_for_frame(Image *image, int frame, int tile)
{
  ImageUser iuser;
  BKE_imageuser_default(&iuser);
  void *lock;
  ImBuf *ibuf;
  uchar *pixels = nullptr;

  iuser.framenr = frame;
  iuser.tile = tile;

  ibuf = BKE_image_acquire_ibuf(image, &iuser, &lock);

  if (ibuf) {
    pixels = ibuf->byte_data_for_write();

    if (pixels) {
      pixels = MEM_dupalloc(pixels);
    }

    BKE_image_release_ibuf(image, ibuf, lock);
  }

  if (!pixels) {
    return nullptr;
  }

  return pixels;
}

float *BKE_image_get_float_pixels_for_frame(Image *image, int frame, int tile)
{
  ImageUser iuser;
  BKE_imageuser_default(&iuser);
  void *lock;
  ImBuf *ibuf;
  float *pixels = nullptr;

  iuser.framenr = frame;
  iuser.tile = tile;

  ibuf = BKE_image_acquire_ibuf(image, &iuser, &lock);

  if (ibuf) {
    pixels = ibuf->float_data_for_write();

    if (pixels) {
      pixels = MEM_dupalloc(pixels);
    }

    BKE_image_release_ibuf(image, ibuf, lock);
  }

  if (!pixels) {
    return nullptr;
  }

  return pixels;
}

int BKE_image_sequence_guess_offset(Image *image)
{
  return BLI_path_sequence_decode(image->filepath, std::nullopt, std::nullopt, nullptr);
}

bool BKE_image_has_anim(Image *ima)
{
  return (ima->anims.is_empty() == false);
}

bool BKE_image_has_packedfile(const Image *ima)
{
  return (ima->packedfiles.is_empty() == false);
}

bool BKE_image_has_filepath(const Image *ima)
{
  /* This could be improved to detect cases like //../../, currently path
   * remapping empty file paths empty. */
  return ima->filepath[0] != '\0';
}

bool BKE_image_source_is_file(const Image *ima)
{
  return ELEM(ima->source, IMA_SRC_FILE, IMA_SRC_MOVIE, IMA_SRC_SEQUENCE, IMA_SRC_TILED);
}

bool BKE_image_is_animated(Image *image)
{
  return ELEM(image->source, IMA_SRC_MOVIE, IMA_SRC_SEQUENCE);
}

bool BKE_image_has_multiple_ibufs(Image *image)
{
  return ELEM(image->source, IMA_SRC_MOVIE, IMA_SRC_SEQUENCE, IMA_SRC_TILED);
}

bool BKE_image_is_dirty_writable(Image *image, bool *r_is_writable)
{
  bool is_dirty = false;
  bool is_writable = false;

  std::scoped_lock lock(image->runtime->cache_mutex);
  if (image->runtime->cache != nullptr) {
    ImBufCacheIter *iter = IMB_cacheIter_new(image->runtime->cache);

    while (!IMB_cacheIter_done(iter)) {
      ImBuf *ibuf = IMB_cacheIter_getImBuf(iter);
      if (ibuf != nullptr && ibuf->userflags & IB_BITMAPDIRTY) {
        is_writable = BKE_image_buffer_format_writable(ibuf);
        is_dirty = true;
        break;
      }
      IMB_cacheIter_step(iter);
    }
    IMB_cacheIter_free(iter);
  }

  if (r_is_writable) {
    *r_is_writable = is_writable;
  }

  return is_dirty;
}

bool BKE_image_is_dirty(Image *image)
{
  return BKE_image_is_dirty_writable(image, nullptr);
}

bool BKE_image_buffer_format_writable(ImBuf *ibuf)
{
  ImageFormatData im_format;
  ImbFormatOptions options_dummy;
  BKE_image_format_from_imbuf(&im_format, ibuf);
  return (BKE_imtype_to_ftype(im_format.imtype, &options_dummy) == ibuf->ftype);
}

void BKE_image_file_format_set(Image *image, eImbFileType ftype, const ImbFormatOptions *options)
{
  std::scoped_lock lock(image->runtime->cache_mutex);
  if (image->runtime->cache != nullptr) {
    ImBufCacheIter *iter = IMB_cacheIter_new(image->runtime->cache);

    while (!IMB_cacheIter_done(iter)) {
      ImBuf *ibuf = IMB_cacheIter_getImBuf(iter);
      if (ibuf != nullptr) {
        ibuf->ftype = ftype;
        ibuf->foptions = *options;
      }
      IMB_cacheIter_step(iter);
    }
    IMB_cacheIter_free(iter);
  }
}

bool BKE_image_has_loaded_ibuf(Image *image)
{
  bool has_loaded_ibuf = false;

  std::scoped_lock lock(image->runtime->cache_mutex);
  if (image->runtime->cache != nullptr) {
    ImBufCacheIter *iter = IMB_cacheIter_new(image->runtime->cache);

    while (!IMB_cacheIter_done(iter)) {
      ImBuf *ibuf = IMB_cacheIter_getImBuf(iter);
      const ImageCacheKey *key = static_cast<const ImageCacheKey *>(
          IMB_cacheIter_getUserKey(iter));
      if (ibuf != nullptr && key->udim_type == ImageUDIMTexture::None) {
        has_loaded_ibuf = true;
        break;
      }
      IMB_cacheIter_step(iter);
    }
    IMB_cacheIter_free(iter);
  }

  return has_loaded_ibuf;
}

ImBuf *BKE_image_get_ibuf_with_name(Image *image, const char *filepath)
{
  BLI_assert(!BLI_path_is_rel(filepath));
  ImBuf *ibuf = nullptr;

  std::scoped_lock lock(image->runtime->cache_mutex);
  if (image->runtime->cache != nullptr) {
    ImBufCacheIter *iter = IMB_cacheIter_new(image->runtime->cache);

    while (!IMB_cacheIter_done(iter)) {
      ImBuf *current_ibuf = IMB_cacheIter_getImBuf(iter);
      if (current_ibuf != nullptr && current_ibuf->filepath == filepath) {
        ibuf = current_ibuf;
        IMB_refImBuf(ibuf);
        break;
      }
      IMB_cacheIter_step(iter);
    }
    IMB_cacheIter_free(iter);
  }

  return ibuf;
}

ImBuf *BKE_image_get_first_ibuf(Image *image)
{
  ImBuf *ibuf = nullptr;

  std::scoped_lock lock(image->runtime->cache_mutex);
  if (image->runtime->cache != nullptr) {
    ImBufCacheIter *iter = IMB_cacheIter_new(image->runtime->cache);

    while (!IMB_cacheIter_done(iter)) {
      ibuf = IMB_cacheIter_getImBuf(iter);
      const ImageCacheKey *key = static_cast<const ImageCacheKey *>(
          IMB_cacheIter_getUserKey(iter));
      if (ibuf != nullptr && key->udim_type == ImageUDIMTexture::None) {
        IMB_refImBuf(ibuf);
        break;
      }
      IMB_cacheIter_step(iter);
    }
    IMB_cacheIter_free(iter);
  }

  return ibuf;
}

/**
 * Create views stored in individual files, creating e.g. "shot_L.png" and "shot_R.png"
 * from filename "shot.png" and suffixes "L" and "R".
 */
static void image_add_individual_views(
    Image *ima, const Span<std::pair<std::string, std::string>> names_and_suffixes)
{
  /* Split file path into base name and extension. */
  const char delims[] = {'.', '\0'};
  const char *ext = nullptr;
  const char *unused;
  const size_t basename_len = BLI_str_rpartition(ima->filepath, delims, &ext, &unused);
  if (ext == nullptr) {
    return;
  }

  /* Split base name into prefix and the suffix of one of the views. Use the
   * longest matching suffix incase the it's empty or the end of another suffix. */
  char prefix[FILE_MAX] = {'\0'};
  int64_t match_len = -1;
  for (const auto &[name, suffix] : names_and_suffixes) {
    if (basename_len >= suffix.size() && int64_t(suffix.size()) > match_len &&
        STREQLEN(ima->filepath + basename_len - suffix.size(), suffix.c_str(), suffix.size()))
    {
      BLI_strncpy(prefix, ima->filepath, basename_len - suffix.size() + 1);
      match_len = int64_t(suffix.size());
    }
  }
  if (prefix[0] == '\0') {
    return;
  }

  for (const auto &[name, suffix] : names_and_suffixes) {
    char filepath_view[FILE_MAX];
    SNPRINTF(filepath_view, "%s%s%s", prefix, suffix.c_str(), ext);

    char filepath_abs[FILE_MAX];
    STRNCPY(filepath_abs, filepath_view);
    BLI_path_abs(filepath_abs, ID_BLEND_PATH_FROM_GLOBAL(&ima->id));
    if (BLI_exists(filepath_abs)) {
      image_add_view(ima, name.c_str(), filepath_view);
    }
  }

  if (!BKE_image_is_multiview(ima)) {
    BKE_image_free_views(ima);
  }
}

/**
 * Extract the name and file suffixes of views from the per-view filepaths,
 * e.g. "shot_L.png" and "shot_R.png" give suffixes "L" and "R". This is used
 * to update the image view filepaths when Image.filepath changes.
 */
static Vector<std::pair<std::string, std::string>> image_individual_view_suffixes(const Image *ima)
{
  /* Suffix is the part of the file name not shared between filepaths,
   * without the extension. */
  Vector<std::pair<std::string, std::string>> names_and_stems;
  for (const ImageView &iv : ima->views) {
    const StringRef filepath = iv.filepath;
    const int64_t ext_start = filepath.rfind('.');
    if (ext_start == StringRef::not_found) {
      return {};
    }
    names_and_stems.append({iv.name, filepath.substr(0, ext_start)});
  }
  if (names_and_stems.size() < 2) {
    return {};
  }

  size_t prefix_len = names_and_stems[0].second.size();
  for (const auto &[name, stem] : names_and_stems.as_span().drop_front(1)) {
    size_t i = 0;
    while (i < prefix_len && i < stem.size() && stem[i] == names_and_stems[0].second[i]) {
      i++;
    }
    prefix_len = i;
  }

  /* A suffix may be empty, e.g. "shot.png" next to "shot_L.png". */
  Vector<std::pair<std::string, std::string>> names_and_suffixes;
  for (const auto &[name, stem] : names_and_stems) {
    names_and_suffixes.append({name, stem.substr(prefix_len)});
  }
  return names_and_suffixes;
}

static void image_update_views_format(Image *ima)
{
  if ((ima->flag & IMA_USE_VIEWS) == 0) {
    BKE_image_free_views(ima);
    return;
  }

  if (ima->views_format == R_IMF_VIEWS_STEREO_3D) {
    /* Left and right views packed in a single file. */
    BKE_image_free_views(ima);
    const char *names[2] = {STEREO_LEFT_NAME, STEREO_RIGHT_NAME};
    for (int i = 0; i < 2; i++) {
      image_add_view(ima, names[i], ima->filepath);
    }
    return;
  }

  /* Packed file views should not be updated based on the files on disk,
   * theire images and mapping to views are fixed. */
  if (BKE_image_has_packedfile(ima)) {
    return;
  }

  /* R_IMF_VIEWS_INDIVIDUAL: find the view files again, for the current image file path. */
  const Vector<std::pair<std::string, std::string>> names_and_suffixes =
      image_individual_view_suffixes(ima);
  BKE_image_free_views(ima);
  image_add_individual_views(ima, names_and_suffixes);
}

void BKE_image_views_init_from_scene(Image *ima, const Scene *scene)
{
  if (!((ima->flag & IMA_USE_VIEWS) && ima->views_format == R_IMF_VIEWS_INDIVIDUAL)) {
    image_update_views_format(ima);
    return;
  }

  /* Use the names and file suffixes of the scene render views. */
  Vector<std::pair<std::string, std::string>> names_and_suffixes;
  if (scene) {
    const RenderData &rd = scene->r;
    for (const SceneRenderView &srv : rd.views) {
      if (srv.viewflag & SCE_VIEW_DISABLE) {
        continue;
      }
      if (rd.views_format != SCE_VIEWS_FORMAT_MULTIVIEW &&
          !STR_ELEM(srv.name, STEREO_LEFT_NAME, STEREO_RIGHT_NAME))
      {
        continue;
      }
      names_and_suffixes.append({srv.name, srv.suffix});
    }
  }

  BKE_image_free_views(ima);
  image_add_individual_views(ima, names_and_suffixes);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Render Slots
 * \{ */

void BKE_image_ensure_renderslots(Scene *scene)
{
  if (!BLI_listbase_is_empty(&scene->render_slots)) {
    return;
  }

  for (int i = 0; i < 8; i++) {
    BKE_image_add_renderslot(scene, nullptr);
  }
  scene->render_slot = 0;
  scene->last_render_slot = 0;
}

RenderSlot *BKE_image_add_renderslot(Scene *scene, const char *name)
{
  RenderSlot *slot = MEM_new<RenderSlot>("Image new Render Slot");
  if (name && name[0]) {
    STRNCPY_UTF8(slot->name, name);
  }
  else {
    int n = scene->render_slots.count() + 1;
    SNPRINTF_UTF8(slot->name, DATA_("Slot %d"), n);
  }
  BLI_addtail(&scene->render_slots, slot);
  return slot;
}

bool BKE_image_remove_renderslot(Scene *scene, int slot)
{
  if (slot == scene->last_render_slot) {
    /* Don't remove render slot while rendering to it. */
    if (G.is_rendering) {
      return false;
    }
  }

  int num_slots = scene->render_slots.count();
  if (slot >= num_slots || num_slots == 1) {
    return false;
  }

  RenderSlot *remove_slot = static_cast<RenderSlot *>(BLI_findlink(&scene->render_slots, slot));
  RenderSlot *current_slot = static_cast<RenderSlot *>(
      BLI_findlink(&scene->render_slots, scene->render_slot));
  RenderSlot *current_last_slot = static_cast<RenderSlot *>(
      BLI_findlink(&scene->render_slots, scene->last_render_slot));

  RenderSlot *next_slot;
  if (current_slot == remove_slot) {
    next_slot = static_cast<RenderSlot *>(
        BLI_findlink(&scene->render_slots, (slot == num_slots - 1) ? slot - 1 : slot + 1));
  }
  else {
    next_slot = current_slot;
  }

  /* If the slot to be removed is the slot with the last render,
   * make another slot the last render slot. */
  if (remove_slot == current_last_slot) {
    /* Choose the currently selected slot unless that one is being removed,
     * in that case take the next one. */
    RenderSlot *next_last_slot;
    if (current_slot == remove_slot) {
      next_last_slot = next_slot;
    }
    else {
      next_last_slot = current_slot;
    }

    Render *re = RE_GetSceneRender(scene);
    if (re != nullptr) {
      RE_SwapResult(re, &current_last_slot->render);
      RE_SwapResult(re, &next_last_slot->render);
    }
    current_last_slot = next_last_slot;
  }

  current_slot = next_slot;

  BLI_remlink(&scene->render_slots, remove_slot);

  scene->render_slot = BLI_findindex(&scene->render_slots, current_slot);
  scene->last_render_slot = BLI_findindex(&scene->render_slots, current_last_slot);

  if (remove_slot->render) {
    RE_FreeRenderResult(remove_slot->render);
  }
  MEM_delete(remove_slot);

  return true;
}

bool BKE_image_clear_renderslot(Scene *scene, int slot)
{
  if (slot == scene->last_render_slot) {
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

  RenderSlot *render_slot = static_cast<RenderSlot *>(BLI_findlink(&scene->render_slots, slot));
  if (!render_slot) {
    return false;
  }
  if (render_slot->render) {
    RE_FreeRenderResult(render_slot->render);
    render_slot->render = nullptr;
  }
  return true;
}

RenderSlot *BKE_image_get_renderslot(Scene *scene, int index)
{
  /* Can be null for scenes without render slots. */
  return static_cast<RenderSlot *>(BLI_findlink(&scene->render_slots, index));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Texture Cache File Discovery
 * \{ */

/* Recognize a filename written by Cycles `unique_filename_tx`, which has the form
 * `<source_basename>.<digits>-<32 hex chars>.tx` */
static bool is_texture_cache_filename(StringRef relname, StringRef source_basename)
{
  if (!relname.endswith(".tx")) {
    return false;
  }
  relname = relname.drop_known_suffix(".tx");
  if (!relname.startswith(source_basename)) {
    return false;
  }
  relname = relname.drop_known_prefix(source_basename);
  if (!relname.startswith(".")) {
    return false;
  }
  relname = relname.drop_known_prefix(".");

  int64_t dash_pos = 0;
  while (dash_pos < relname.size() && relname[dash_pos] >= '0' && relname[dash_pos] <= '9') {
    dash_pos++;
  }
  if (dash_pos == 0 || dash_pos >= relname.size() || relname[dash_pos] != '-') {
    return false;
  }
  relname = relname.drop_prefix(dash_pos + 1);

  const int64_t hex_len = 32;
  if (relname.size() != hex_len) {
    return false;
  }
  for (const char c : relname) {
    if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) {
      return false;
    }
  }
  return true;
}

static void scan_texture_cache_dir(const char *dir,
                                   const char *source_filepath_abs,
                                   StringRef source_basename,
                                   FunctionRef<void(StringRef cache_filepath)> callback)
{
  if (!BLI_is_dir(dir)) {
    return;
  }

  direntry *filelist = nullptr;
  const uint nentries = BLI_filelist_dir_contents(dir, &filelist);
  for (uint i = 0; i < nentries; i++) {
    if (!(filelist[i].type & S_IFREG)) {
      continue;
    }
    if (!is_texture_cache_filename(StringRef(filelist[i].relname), source_basename)) {
      continue;
    }
    /* Defensive check to not emit the original source file path. */
    if (STREQ(filelist[i].path, source_filepath_abs)) {
      continue;
    }
    callback(StringRef(filelist[i].path));
  }
  BLI_filelist_free(filelist, nentries);
}

void BKE_image_texture_cache_filepaths_foreach(
    const char *source_filepath_abs,
    const char *texture_cache_dir,
    FunctionRef<void(StringRef cache_filepath)> callback)
{
  char source_dir[FILE_MAX];
  char source_basename[FILE_MAXFILE];
  BLI_path_split_dir_part(source_filepath_abs, source_dir);
  BLI_path_split_file_part(source_filepath_abs, source_basename);
  if (source_basename[0] == '\0') {
    return;
  }

  /* First look in user configured cache directory. */
  char user_dir[FILE_MAX] = "";
  if (texture_cache_dir && texture_cache_dir[0] != '\0') {
    if (BLI_path_is_abs_from_cwd(texture_cache_dir)) {
      STRNCPY(user_dir, texture_cache_dir);
    }
    else {
      BLI_path_join(user_dir, source_dir, texture_cache_dir);
    }
    BLI_path_normalize(user_dir);
  }

  /* Also look in default cache directory. */
  char default_dir[FILE_MAX];
  BLI_path_join(default_dir, source_dir, "blender_tx");
  BLI_path_normalize(default_dir);

  scan_texture_cache_dir(default_dir, source_filepath_abs, source_basename, callback);
  if (user_dir[0] != '\0' && !STREQ(user_dir, default_dir)) {
    scan_texture_cache_dir(user_dir, source_filepath_abs, source_basename, callback);
  }
}

/** \} */

}  // namespace blender
