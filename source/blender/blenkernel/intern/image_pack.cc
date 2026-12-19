/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 *
 * Packing image files and buffers into blend files, including autosave.
 */

#include "CLG_log.h"

#include "MEM_guardedalloc.h"

#include "BLI_listbase.hh"
#include "BLI_path_utils.hh"
#include "BLI_string.hh"

#include "DNA_image_types.h"
#include "DNA_packedFile_types.h"

#include "BKE_image.hh"
#include "BKE_image_format.hh"
#include "BKE_image_pack.hh"
#include "BKE_image_tiles.hh"
#include "BKE_main.hh"
#include "BKE_packedFile.hh"
#include "BKE_report.hh"

#include "IMB_imbuf.hh"
#include "IMB_imbuf_types.hh"

#include "image_intern.hh"

namespace blender {

static CLG_LogRef LOG = {"image"};

/* -------------------------------------------------------------------- */
/** \name Packing
 * \{ */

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

void image_free_autosave_packedfiles(Image *ima)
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

void copy_image_packedfiles(ListBaseT<ImagePackedFile> *lb_dst,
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

bool image_packedfiles_complete(const Image *ima, const int tot_viewfiles)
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

bool BKE_image_has_packedfile(const Image *ima)
{
  return (ima->packedfiles.is_empty() == false);
}

/** \} */

}  // namespace blender
