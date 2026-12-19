/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 *
 * Loading image buffers from files, movies and multi-layer EXR, and acquiring them for use.
 */

#include <mutex>

#include "MEM_guardedalloc.h"

#include "BLI_listbase.hh"
#include "BLI_mempool.hh"
#include "BLI_path_utils.hh"
#include "BLI_string.hh"
#include "BLI_threads.hh"

#include "DNA_image_types.h"
#include "DNA_packedFile_types.h"
#include "DNA_scene_types.h"

#include "BKE_global.hh"
#include "BKE_icons.hh"
#include "BKE_image.hh"
#include "BKE_image_pack.hh"
#include "BKE_image_tiles.hh"
#include "BKE_main.hh"
#include "BKE_packedFile.hh"

#include "IMB_cache.hh"
#include "IMB_colormanagement.hh"
#include "IMB_imbuf.hh"
#include "IMB_imbuf_types.hh"
#include "IMB_openexr.hh"

#include "MOV_read.hh"

#include "RE_pipeline.h"

#include "image_intern.hh"

namespace blender {

/* Forward declarations. */
static ImBuf *image_load_image_file(
    Image *ima, ImageUser *iuser, ImageCacheKey key, int cfra, bool is_sequence);

/* -------------------------------------------------------------------- */
/** \name Load
 * \{ */

/** Common stuff to do with images after loading. */
static void image_init_after_load(Image *ima, ImageUser *iuser, ImBuf * /*ibuf*/)
{
  /* Preview is null when it has never been used as an icon before.
   * Never handle previews/icons outside of main thread. */
  if (G.background == 0 && ima->preview == nullptr && BLI_thread_is_main()) {
    BKE_icon_changed(BKE_icon_id_ensure(&ima->id));
  }

  ImageTile *tile = BKE_image_tile_from_iuser(ima, iuser);
  /* Images should never get loaded if the corresponding tile does not exist,
   * but we should at least not crash if it happens due to a bug elsewhere. */
  BLI_assert(tile != nullptr);
  UNUSED_VARS_NDEBUG(tile);
}

ImBufFlags image_load_alpha_flags(Image *ima)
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

static ImBuf *image_load_sequence_multilayer(Image *ima,
                                             ImageUser *iuser,
                                             ImageCacheKey key,
                                             int frame)
{
  /* Layers are shared by all frames and tiles, buffers are per frame and tile. */
  if (image_has_layers(ima)) {
    ImageCacheKey pass_key = key;
    pass_key.pass = image_user_find_pass(ima, iuser);
    if (ImBuf *ibuf = image_cache_get(ima, pass_key, nullptr)) {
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

  key.view = image_view_effective(ima, iuser);

  /* Cache null to indicate failed load. */
  if (!image_has_layers(ima)) {
    image_cache_put(ima, key, nullptr);
    return nullptr;
  }

  key.pass = image_user_find_pass(ima, iuser);
  ibuf = image_cache_get(ima, key, nullptr);
  if (ibuf) {
    image_init_after_load(ima, iuser, ibuf);
  }
  else {
    /* Cache null to indicate a missing pass. */
    image_cache_put(ima, key, nullptr);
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
    ia->anim = MOV_open_valid_file(filepath, flags, 0, false, &ima->colorspace_settings);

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
  const int tot_viewfiles = image_views_num_files(ima);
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
    image_cache_put(ima, ImageCacheKey{.frame = frame}, ibuf);
  }
  else {
    const int totviews = ima->views.count();
    Array<ImBuf *> ibuf_arr(totviews, nullptr);

    for (int i = 0; i < tot_viewfiles; i++) {
      ibuf_arr[i] = load_movie_single(ima, iuser, frame, i);
    }

    if (BKE_image_is_stereo(ima) && ima->views_format == R_IMF_VIEWS_STEREO_3D && ibuf_arr[0]) {
      IMB_ImBufFromStereo3d(ima->stereo3d_format, ibuf_arr[0], ibuf_arr.data(), &ibuf_arr[1]);
    }

    for (int i = 0; i < totviews; i++) {
      image_cache_put(ima, ImageCacheKey{.frame = frame, .view = i}, ibuf_arr[i]);
    }

    /* return the original requested ImBuf */
    const int requested_view = iuser ? image_view_effective(ima, iuser) : 0;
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

ImBuf *image_load_single(Image *ima,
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
                    image_load_alpha_flags(ima);
  if (layers_only) {
    flag |= ImBufFlags::Test;
  }

  *r_cache_ibuf = true;
  const int tile_number = image_tile_number_from_iuser(ima, iuser);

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
          image_layers_create(ima, exr_handle, IMB_exr_get_passes(exr_handle));
        }
        else {
          image_layers_load(ima, ibuf, exr_handle, key, iuser, view_id);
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
      ima->runtime->layers.file_has_no_layers = true;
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

        BKE_image_autosave_clear(ima);
      }
    }
  }

  return ibuf;
}

/* warning, 'iuser' can be null
 * NOTE: Image->views was already populated (in image_views_update_format)
 */
static ImBuf *image_load_image_file(
    Image *ima, ImageUser *iuser, ImageCacheKey key, int cfra, bool is_sequence)
{
  ImBuf *ibuf = nullptr;
  const bool is_multiview = BKE_image_is_multiview(ima);
  const bool is_tiled = (ima->source == IMA_SRC_TILED);
  const int tot_viewfiles = image_views_num_files(ima);
  bool has_packed = BKE_image_has_packedfile(ima);

  /* Buffers loaded here always belong to the image's own pass (null for
   * multi-layer EXR, whose per-pass buffers are keyed in #image_layers_load). */
  key.pass = nullptr;

  /* Multi-layer EXR passes are loaded on demand, keep the passes loaded before. */
  const bool is_multilayer_loaded = ima->type == IMA_TYPE_MULTILAYER && image_has_layers(ima);

  if (!(is_sequence || is_tiled || is_multilayer_loaded)) {
    /* ensure clean ima */
    BKE_image_free_buffers(ima);
  }

  /* this should never happen, but just playing safe */
  if (!is_sequence && has_packed && !image_packedfiles_complete(ima, tot_viewfiles)) {
    BKE_image_packedfiles_free(ima);
    has_packed = false;
  }

  if (!is_multiview) {
    bool put_in_cache;
    ibuf = image_load_single(
        ima, iuser, cfra, key, 0, has_packed, is_sequence, false, &put_in_cache);
    if (put_in_cache) {
      key.view = IMA_NO_VIEW;
      image_cache_put(ima, key, ibuf);
    }
  }
  else {
    const int totviews = ima->views.count();
    BLI_assert(totviews > 0);

    /* With fewer view files than views, the remaining views are filled in below or unused. */
    Array<ImBuf *> ibuf_arr(totviews, nullptr);
    Array<bool> cache_ibuf_arr(totviews, false);

    const int requested_view = iuser ? image_view_effective(ima, iuser) : 0;
    for (int i = 0; i < tot_viewfiles; i++) {
      if (is_multilayer_loaded && tot_viewfiles > 1 && i != requested_view) {
        ibuf_arr[i] = nullptr;
        cache_ibuf_arr[i] = false;
        continue;
      }
      ibuf_arr[i] = image_load_single(
          ima, iuser, cfra, key, i, has_packed, is_sequence, false, &cache_ibuf_arr[i]);
    }

    /* multi-views/multi-layers OpenEXR files directly populate ima, and return null ibuf... */
    if (BKE_image_is_stereo(ima) && ima->views_format == R_IMF_VIEWS_STEREO_3D &&
        tot_viewfiles == 1 && totviews >= 2)
    {
      if (ibuf_arr[0]) {
        IMB_ImBufFromStereo3d(ima->stereo3d_format, ibuf_arr[0], ibuf_arr.data(), &ibuf_arr[1]);
      }
      /* The right view shares the cache state of the left view, also for a failed load. */
      cache_ibuf_arr[1] = cache_ibuf_arr[0];
    }

    /* return the original requested ImBuf */
    const int ibuf_index = (requested_view >= 0 && requested_view < totviews) ? requested_view : 0;
    ibuf = ibuf_arr[ibuf_index];

    for (int i = 0; i < totviews; i++) {
      if (cache_ibuf_arr[i]) {
        key.view = i;
        image_cache_put(ima, key, ibuf_arr[i]);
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

/* Fetch the buffer of a loaded multi-layer EXR file from the Image.layers cache,
 * (re)building the layers and cache from the file when needed. */
static ImBuf *image_get_ibuf_multilayer(Image *ima, ImageUser *iuser)
{
  /* The layers are loaded; try the cache first. */
  if (image_has_layers(ima)) {
    const ImagePass *pass = image_user_find_pass(ima, iuser);
    ImBuf *ibuf = image_cache_get(
        ima, ImageCacheKey{.pass = pass, .view = image_view_effective(ima, iuser)}, nullptr);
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
    ibuf = image_cache_get(
        ima, ImageCacheKey{.pass = pass, .view = image_view_effective(ima, iuser)}, nullptr);
    if (ibuf) {
      image_init_after_load(ima, iuser, ibuf);
    }
    else {
      /* Cache null to indicate a missing pass. */
      image_cache_put(
          ima, ImageCacheKey{.pass = pass, .view = image_view_effective(ima, iuser)}, nullptr);
    }
  }

  /* Cache null to indicate failed load. A failed file load applies to all passes. */
  if (ibuf == nullptr && !image_has_layers(ima)) {
    image_cache_put(ima, ImageCacheKey{.view = image_view_effective(ima, iuser)}, nullptr);
  }

  return ibuf;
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
    key.tile_number = image_tile_number_from_iuser(ima, iuser);
  }

  key.view = image_view_effective(ima, iuser);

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
    ibuf = image_cache_get(ima, key, r_is_cached_empty);
    ima->lastframe = key.frame;
  }
  else if (ima->source == IMA_SRC_SEQUENCE) {
    if (ima->type == IMA_TYPE_IMAGE) {
      ibuf = image_cache_get(ima, key, r_is_cached_empty);
      ima->lastframe = key.frame;
    }
    else if (ima->type == IMA_TYPE_MULTILAYER) {
      ibuf = image_cache_get(ima, key, r_is_cached_empty);
      ima->lastframe = key.frame;
    }
  }
  else if (ima->source == IMA_SRC_FILE) {
    if (ELEM(ima->type, IMA_TYPE_IMAGE, IMA_TYPE_MULTILAYER)) {
      ibuf = image_cache_get(ima, key, r_is_cached_empty);
    }
  }
  else if (ima->source == IMA_SRC_GENERATED) {
    ibuf = image_cache_get(ima, key, r_is_cached_empty);
  }
  else if (ima->source == IMA_SRC_VIEWER) {
    /* always verify entirely, not that this shouldn't happen
     * as part of texture sampling in rendering anyway, so not
     * a big bottleneck */
  }
  else if (ima->source == IMA_SRC_TILED) {
    if (ELEM(ima->type, IMA_TYPE_IMAGE, IMA_TYPE_MULTILAYER)) {
      ibuf = image_cache_get(ima, key, r_is_cached_empty);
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

  ImageTile *tile = BKE_image_tile_from_iuser(ima, iuser);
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
                                 bool *r_load_failed = nullptr,
                                 const bool cached_only = false)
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
    /* A render output file frame, memory limited in the image it was read from. */
    bool is_output_frame = false;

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
      ImageTile *tile = BKE_image_tile_get(ima, key.tile_number);
      if ((tile->gen_flag & IMA_GEN_TILE) != 0) {
        ibuf = image_generated_ibuf_create(ima, tile);
        image_cache_put(ima, key, ibuf);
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
      ImageTile *base_tile = BKE_image_tile_get(ima, 0);
      if (base_tile->gen_x == 0) {
        base_tile->gen_x = 1024;
      }
      if (base_tile->gen_y == 0) {
        base_tile->gen_y = 1024;
      }
      if (base_tile->gen_depth == 0) {
        base_tile->gen_depth = 24;
      }
      ibuf = image_generated_ibuf_create(ima, base_tile);
      image_cache_put(ima, key, ibuf);
    }
    else if (ima->source == IMA_SRC_VIEWER) {
      if (ima->type == IMA_TYPE_R_RESULT) {
        /* always verify entirely, and potentially
         * returns pointer to release later */
        ibuf = image_render_get_ibuf(ima, iuser, r_lock, is_output_frame);
      }
      else if (ima->type == IMA_TYPE_COMPOSITE) {
        /* requires lock/unlock, otherwise don't return image */
        if (r_lock) {
          /* unlock in BKE_image_release_ibuf */
          BLI_thread_lock(LOCK_VIEWER);
          *r_lock = ima;

          /* XXX anim play for viewer nodes not yet supported */
          /* XXX iuser ? iuser->framenr : 0; */
          ibuf = image_cache_get(ima, key, nullptr);

          if (!ibuf) {
            /* Composite Viewer, all handled in compositor */
            /* fake ibuf, will be filled in compositor */
            ibuf = IMB_allocImBuf(256, 256, ImBufFlags::ByteData | ImBufFlags::FloatData);
            image_cache_put(ima, key, ibuf);
          }
        }
      }
    }

    /* We only want movies and sequences to be memory limited. */
    if (ibuf != nullptr && !ELEM(ima->source, IMA_SRC_MOVIE, IMA_SRC_SEQUENCE) && !is_output_frame)
    {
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

/** \} */

}  // namespace blender
