/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "DNA_scene_types.h"

namespace blender {

/** \file
 * \ingroup bke
 */

struct Image;
struct ImBuf;
struct ImageUser;
struct Main;
struct RenderResult;
struct ReportList;
struct Scene;

/* Image datablock saving. */

struct ImageSaveOptions {
  /* Context within which image is saved. */
  Main *bmain = nullptr;
  Scene *scene = nullptr;

  /* Format and absolute file path. */
  ImageFormatData im_format;
  char filepath[/*FILE_MAX*/ 1024] = "";

  /* Options. */
  bool relative = false;
  bool save_copy = false;
  bool save_as_render = false;
  bool do_newpath = false;

  /* Original values, so we can restore when type changes back. */
  int orig_imtype;
  char orig_colorspace[/*MAX_COLORSPACE_NAME*/ 64];

  /* Keep track of previous values for auto updates in UI. */
  bool prev_save_as_render = false;
  int prev_imtype = false;
};

bool BKE_image_save_options_init(ImageSaveOptions *opts,
                                 Main *bmain,
                                 Scene *scene,
                                 Image *ima,
                                 ImageUser *iuser,
                                 bool guess_path,
                                 bool save_as_render);
void BKE_image_save_options_update(ImageSaveOptions *opts, const Image *image);
void BKE_image_save_options_free(ImageSaveOptions *opts);

bool BKE_image_save(
    ReportList *reports, Main *bmain, Image *ima, ImageUser *iuser, const ImageSaveOptions *opts);

/**
 * Load the file written by #BKE_image_save as image datablock, reusing an existing one
 * for the same file.
 */
Image *BKE_image_load_saved(const Image *source_image,
                            const ImageUser *source_iuser,
                            const ImageSaveOptions *opts);

/* Image buffer saving. */

bool BKE_imbuf_alpha_test(ImBuf *ibuf);
/**
 * \note imf->planes is ignored here, its assumed the image channels are already set.
 */
bool BKE_imbuf_write(ImBuf *ibuf, const char *filepath, const ImageFormatData *imf);
/**
 * Same as #BKE_imbuf_write() but crappy workaround not to permanently modify _some_,
 * values in the imbuf.
 */
bool BKE_imbuf_write_as(ImBuf *ibuf,
                        const char *filepath,
                        const ImageFormatData *imf,
                        bool save_copy);
bool BKE_imbuf_write_stamp(const Scene *scene,
                           const RenderResult *rr,
                           ImBuf *ibuf,
                           const char *filepath,
                           const ImageFormatData *imf);

/* Render saving. */

/**
 * Save single or multi-layer OpenEXR files from the render result.
 * Optionally saves only a specific view. Single layer EXR saves the render layer named
 * \a single_layer_name, or the compositing result for null.
 */
bool BKE_image_render_write_exr(ReportList *reports,
                                const RenderResult *rr,
                                const char *filepath,
                                const ImageFormatData *imf,
                                const char *view,
                                const char *single_layer_name);

/**
 * \param filepath_basis: May be used as-is, or used as a basis for multi-view images.
 * \param format: The image format to use for saving, if null, the scene format will be used.
 */
bool BKE_image_render_write(ReportList *reports,
                            RenderResult *rr,
                            const Scene *scene,
                            bool stamp,
                            const char *filepath_basis,
                            const ImageFormatData *format = nullptr,
                            bool save_as_render = true);

}  // namespace blender
