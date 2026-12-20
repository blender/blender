/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 *
 * Layers and passes of multi-layer images, and their selection by image users.
 */

#include <atomic>
#include <string>

#include "MEM_guardedalloc.h"

#include "BLI_listbase.hh"
#include "BLI_path_utils.hh"
#include "BLI_string.hh"
#include "BLI_string_utf8.hh"
#include "BLI_vector.hh"

#include "DNA_image_types.h"
#include "DNA_scene_types.h"

#include "BKE_image.hh"
#include "BKE_image_pack.hh"
#include "BKE_main.hh"

#include "IMB_cache.hh"
#include "IMB_imbuf.hh"
#include "IMB_imbuf_types.hh"
#include "IMB_openexr.hh"

#include "RE_pipeline.h"

#include "image_intern.hh"

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Layers and Passes
 * \{ */

/* Free a layer list and all owned passes. */
void image_layers_free(ListBaseT<ImageLayer> *layers)
{
  for (ImageLayer &layer : *layers) {
    layer.passes.free_no_destruct();
  }
  layers->free_no_destruct();
}

bool image_has_layers(const Image *ima)
{
  /* Atomic to match atomic write in #image_layers_replace. */
  return std::atomic_ref(const_cast<Image *>(ima)->layers.first_)
             .load(std::memory_order_acquire) != nullptr;
}

bool image_layers_equal(const ListBaseT<ImageLayer> &a, const ListBaseT<ImageLayer> &b)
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
          pass_a->channels_num != pass_b->channels_num || pass_a->flag != pass_b->flag)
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
void image_layers_replace(Image *ima, ListBaseT<ImageLayer> &&new_layers)
{
  ListBaseT<ImageLayer> layers = new_layers;
  new_layers.clear_no_delete();

  /* Set by the caller when read from a file. */
  ima->runtime->layers.filepath.clear();
  ima->runtime->layers.file_has_no_layers = false;

  const ListBaseT<ImageLayer> replaced = ima->layers;
  Vector<ListBaseT<ImageLayer>> &old = ima->runtime->layers.old_layers;

  if (image_layers_equal(layers, replaced)) {
    image_layers_free(&layers);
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
      image_layers_free(&layers);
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

void image_layers_free_old(Image *ima)
{
  for (ListBaseT<ImageLayer> &layers : ima->runtime->layers.old_layers) {
    image_layers_free(&layers);
  }
  ima->runtime->layers.old_layers.clear();

  for (ListBaseT<ImageView> &views : ima->runtime->layers.old_views) {
    views.free_no_destruct();
  }
  ima->runtime->layers.old_views.clear();
}

/**
 * Build #Image.layers from the header of a multi-layer EXR file, without reading pixels.
 * The caller must hold the cache mutex.
 */
void image_layers_ensure_from_header(Image *ima, const ImageUser *iuser)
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

  /* Loaded buffers would be freed when the file turned into a multi-layer EXR on disk.
   * Don't read a header without layers again. */
  if (ima->runtime->cache != nullptr || ima->runtime->layers.file_has_no_layers) {
    return;
  }

  /* The image user frame may not be computed yet, while the file path of a sequence is one of
   * its frames, e.g. the one picked when opening. */
  ImageUser header_iuser;
  if (iuser) {
    header_iuser = *iuser;
  }
  else {
    BKE_image_user_default(&header_iuser);
  }
  if (ima->source == IMA_SRC_SEQUENCE) {
    header_iuser.framenr = BKE_image_sequence_guess_offset(ima);
  }

  bool cache_ibuf;
  image_load_single(ima,
                    &header_iuser,
                    header_iuser.framenr,
                    ImageCacheKey{},
                    0,
                    BKE_image_has_packedfile(ima),
                    ima->source == IMA_SRC_SEQUENCE,
                    true,
                    &cache_ibuf);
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
const ImageLayer *image_user_find_layer(const Image *ima, const ImageUser *iuser)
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
const ImagePass *image_user_find_pass(const Image *ima,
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

const ImagePass *image_user_find_pass(const Image *ima, const ImageUser *iuser)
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

bool BKE_image_has_layers(const Image *ima)
{
  return ima->type == IMA_TYPE_R_RESULT || image_has_layers(ima);
}

const ListBaseT<ImageLayer> &BKE_image_layers(const Image *ima)
{
  image_render_sync_layers(const_cast<Image *>(ima));

  static const ListBaseT<ImageLayer> empty_layers = {};
  return image_has_layers(ima) ? ima->layers : empty_layers;
}

const ListBaseT<ImageLayer> &BKE_image_ensure_layers(Image *ima, const ImageUser *iuser)
{
  {
    std::scoped_lock lock(ima->runtime->cache_mutex);
    image_layers_ensure_from_header(ima, iuser);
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

std::string BKE_image_user_exr_part_name(Image *ima, const ImageUser *iuser)
{
  if (!ELEM(ima->source, IMA_SRC_FILE, IMA_SRC_SEQUENCE, IMA_SRC_TILED)) {
    return "";
  }

  /* Look up the layer and pass in the file, which may find this is not a multi-layer file.
   * This only reads the header, no pixels. */
  BKE_image_ensure_layers(ima, iuser);
  if (ima->type != IMA_TYPE_MULTILAYER) {
    return "";
  }

  /* Match part names from #IMB_exr_write_pass. */
  const auto part_name = [](const char *layer_name, const char *pass_name) {
    return (layer_name[0] == '\0') ? std::string(pass_name) :
                                     layer_name + ("." + std::string(pass_name));
  };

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

/** Views in individual files, which each contain a single view, unnamed or named. */
static bool image_file_is_individual_view(const Image *ima, ExrReadHandle *handle)
{
  return image_views_in_individual_files(ima) && IMB_exr_get_views(handle).size() <= 1;
}

/**
 * Build #Image.layers and #Image.views from the header of the first EXR file loaded.
 * They are shared by all frames and UDIM tiles.
 */
void image_layers_create(Image *ima, ExrReadHandle *handle, const Span<ExrPassInfo> passes)
{
  /* Views may have been freed while keeping the layers, for example when changing
   * the multiview settings. So always restore them. Except for views in individual
   * files. */
  if (!image_file_is_individual_view(ima, handle)) {
    image_views_init_multilayer(ima, image_views_exr_names(handle));
  }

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
    ImagePass *pass = static_cast<ImagePass *>(
        BLI_findstring(&layer->passes, pass_name.c_str(), offsetof(ImagePass, name)));
    if (pass != nullptr) {
      /* Another view of the same pass, half float only if all views are. */
      if (!info.half_float) {
        pass->flag &= ~IMA_PASS_HALF_FLOAT;
      }
      continue;
    }
    pass = MEM_new<ImagePass>(__func__);
    STRNCPY(pass->name, pass_name.c_str());
    STRNCPY(pass->chan_id, std::string(info.chan_id).c_str());
    pass->channels_num = info.channels;
    SET_FLAG_FROM_TEST(pass->flag, info.half_float, IMA_PASS_HALF_FLOAT);
    BLI_addtail(&layer->passes, pass);
  }
  image_layers_replace(ima, std::move(layers));

  /* Store absolute file path, in case blend file gets saved elsewhere. */
  char filepath[FILE_MAX];
  STRNCPY(filepath, ima->filepath);
  BLI_path_abs(filepath, ID_BLEND_PATH_FROM_GLOBAL(&ima->id));
  ima->runtime->layers.filepath = filepath;

  /* Lookups now include the pass, use the default pass like #BKE_image_tile_fill. */
  const ImagePass *default_pass = image_user_find_pass(ima, nullptr);
  for (auto [key, ibuf] : modified_ibufs) {
    key.pass = default_pass;
    image_cache_put(ima, key, ibuf);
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
        if (ImBuf *ibuf = image_cache_peek(ima, key)) {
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
void image_layers_load(Image *ima,
                       ImBuf *ibuf,
                       ExrReadHandle *handle,
                       ImageCacheKey key,
                       ImageUser *iuser,
                       const int file_view_id)
{
  Vector<ExrPassInfo> passes = IMB_exr_get_passes(handle);
  image_layers_create(ima, handle, passes);

  const ImagePass *selected_pass = image_user_find_pass(ima, iuser);
  const ImageLayer *selected_layer = selected_pass ? image_pass_layer(ima, selected_pass) :
                                                     nullptr;
  if (selected_layer == nullptr) {
    return;
  }

  /* Find the part of the file containing the selected pass and view. */
  const int selected_view = BKE_image_is_multiview(ima) ? image_view_effective(ima, iuser) : 0;
  const bool individual_files = image_file_is_individual_view(ima, handle);
  auto entry_view = [&](const ExrPassInfo &entry) {
    return (individual_files || entry.view.is_empty()) ?
               file_view_id :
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
    /* Match the view keying of #image_view_effective: a numeric view for a
     * multi-view image, #IMA_NO_VIEW for a single-view one. */
    put_key.view = BKE_image_is_multiview(ima) ? entry_view(entry) : IMA_NO_VIEW;

    if (ImBuf *cached_ibuf = image_cache_peek(ima, put_key)) {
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

    image_cache_put(ima, read_keys[i], pass_ibuf);
    IMB_freeImBuf(pass_ibuf);
  }

  IMB_freeImBuf(metadata_ibuf);
}

/** The selected pass, null if the image has no layers. */

/** \} */

}  // namespace blender
