/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2026 Blender Authors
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

#include "MEM_guardedalloc.h"

#include "IMB_cache.hh"
#include "IMB_colormanagement.hh"
#include "IMB_imbuf.hh"
#include "IMB_imbuf_types.hh"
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
#include "BLI_task_c.hh"
#include "BLI_threads.hh"
#include "BLI_time.hh"
#include "BLI_utildefines.hh"

#include "BLT_translation.hh"

#include "BKE_bpath.hh"
#include "BKE_colortools.hh"
#include "BKE_global.hh"
#include "BKE_icons.hh"
#include "BKE_idtype.hh"
#include "BKE_image.hh"
#include "BKE_image_format.hh"
#include "BKE_image_gpu.hh"
#include "BKE_image_pack.hh"
#include "BKE_image_render.hh"
#include "BKE_image_tiles.hh"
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

#include "RE_pipeline.h"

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
    slot.text = nullptr;
    slot.stamp_data = nullptr;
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
    slot.text = nullptr;
    slot.stamp_data = nullptr;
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

/** \} */

/* -------------------------------------------------------------------- */
/** \name Allocate & Free, Data Managing
 * \{ */

void BKE_image_free_data(Image *ima)
{
  image_free_data(&ima->id);
}

/* only image block itself */
void image_init(Image *ima, eImageSource source, eImageType type)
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

Image *image_alloc(Main *bmain,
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

/** \} */

/* -------------------------------------------------------------------- */
/** \name Signals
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

void BKE_image_signal(Main *bmain, Image *ima, ImageUser *iuser, const eImageSignal signal)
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
        image_user_init(ima, iuser);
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

/** \} */

/* -------------------------------------------------------------------- */
/** \name Image Users and Properties
 * \{ */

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

int BKE_image_sequence_guess_offset(Image *image)
{
  return BLI_path_sequence_decode(image->filepath, std::nullopt, std::nullopt, nullptr);
}

bool BKE_image_has_anim(Image *ima)
{
  return (ima->anims.is_empty() == false);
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

/** \} */

}  // namespace blender
