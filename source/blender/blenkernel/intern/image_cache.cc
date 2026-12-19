/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 *
 * Cache of loaded image buffers, and freeing them to limit memory usage.
 */

#include <mutex>

#include "MEM_guardedalloc.h"

#include "BLI_hash.hh"
#include "BLI_listbase.hh"
#include "BLI_time.hh"
#include "BLI_vector.hh"

#include "DNA_image_types.h"
#include "DNA_userdef_types.h"

#include "BKE_global.hh"
#include "BKE_image.hh"
#include "BKE_main.hh"

#include "IMB_cache.hh"
#include "IMB_imbuf.hh"
#include "IMB_imbuf_types.hh"

#include "MOV_read.hh"

#include "image_intern.hh"

namespace blender {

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

void imagecache_remove(Image *image, ImageCacheKey key)
{
  if (image->runtime->cache == nullptr) {
    return;
  }

  IMB_cache_remove(image->runtime->cache, &key);
}

ImBuf *imagecache_get(Image *image, ImageCacheKey key, bool *r_is_cached_empty)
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

ImBuf *imagecache_peek(Image *image, ImageCacheKey key)
{
  if (image->runtime->cache) {
    return IMB_cache_peek(image->runtime->cache, &key);
  }
  return nullptr;
}

void image_free_cached_frames(Image *image)
{
  if (image->runtime->cache) {
    IMB_cache_free(image->runtime->cache);
    image->runtime->cache = nullptr;
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Free Buffers
 * \{ */

void image_free_anims(Image *ima)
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

}  // namespace blender
