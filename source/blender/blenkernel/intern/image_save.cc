/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#include <cerrno>
#include <cstring>

#include "BLI_fileops.hh"
#include "BLI_index_range.hh"
#include "BLI_listbase.hh"
#include "BLI_path_utils.hh"
#include "BLI_string_ref.hh"
#include "BLI_string_utf8.hh"
#include "BLI_task.hh"
#include "BLI_vector.hh"

#include "BLT_translation.hh"

#include "DNA_image_types.h"
#include "DNA_scene_types.h"

#include "MEM_guardedalloc.h"

#include "IMB_colormanagement.hh"
#include "IMB_imbuf.hh"
#include "IMB_imbuf_types.hh"
#include "IMB_openexr.hh"

#include "BKE_colortools.hh"
#include "BKE_global.hh"
#include "BKE_image.hh"
#include "BKE_image_format.hh"
#include "BKE_image_metadata.hh"
#include "BKE_image_pack.hh"
#include "BKE_image_render.hh"
#include "BKE_image_save.hh"
#include "BKE_image_tiles.hh"
#include "BKE_lib_id.hh"
#include "BKE_library.hh"
#include "BKE_main.hh"
#include "BKE_report.hh"
#include "BKE_scene.hh"

#include "RE_pipeline.h"

#include "CLG_log.h"

#include "image_intern.hh"

namespace blender {

static CLG_LogRef LOG = {"image"};
static CLG_LogRef LOG_RENDER = {"render"};

/**
 * Half float is stored per pass, only save as half if no color pass loses precision.
 * Data passes are always written as full float, so no need to take those into account.
 */
static void image_multilayer_format_verify_depth(const Image *ima, ImageFormatData &im_format)
{
  if (im_format.depth != R_IMF_CHAN_DEPTH_16) {
    return;
  }

  for (const ImageLayer &layer : BKE_image_layers(ima)) {
    for (const ImagePass &pass : layer.passes) {
      if (!IMB_chan_id_is_color(pass.chan_id) || (pass.flag & IMA_PASS_HALF_FLOAT)) {
        continue;
      }

      im_format.depth = R_IMF_CHAN_DEPTH_32;
      /* B44 only supports half float. */
      if (ELEM(im_format.exr_codec, R_IMF_EXR_CODEC_B44, R_IMF_EXR_CODEC_B44A)) {
        im_format.exr_codec = R_IMF_EXR_CODEC_ZIP;
      }
      return;
    }
  }
}

/* A render result image showing a render output file uses the runtime image
 * datablock used to load that file. */
static bool image_save_render_output_resolve(Image *&ima,
                                             ImageUser *&iuser,
                                             ImageUser &r_output_iuser)
{
  Image *output_ima = image_render_output_image_user(ima, iuser, r_output_iuser);
  if (output_ima == nullptr) {
    return false;
  }
  ima = output_ima;
  iuser = &r_output_iuser;
  return true;
}

bool BKE_image_save_options_init(ImageSaveOptions *opts,
                                 Main *bmain,
                                 Scene *scene,
                                 Image *ima,
                                 ImageUser *iuser,
                                 const bool guess_path,
                                 const bool save_as_render)
{
  /* For saving a tiled image we need an iuser, so use a local one if there isn't already one. */
  ImageUser save_iuser;
  if (iuser == nullptr) {
    BKE_image_user_default(&save_iuser);
    iuser = &save_iuser;
  }

  ImageUser output_iuser;
  const bool is_render_output = image_save_render_output_resolve(ima, iuser, output_iuser);

  *opts = ImageSaveOptions{};

  opts->bmain = bmain;
  opts->scene = scene;

  BKE_image_format_init(&opts->im_format);

  void *lock;
  ImBuf *ibuf = BKE_image_acquire_ibuf(ima, iuser, &lock);

  /* Renders are saved with view transform by default, except render output files
   * that already have it applied. */
  opts->save_as_render = (ima->source == IMA_SRC_VIEWER || save_as_render) && !is_render_output;

  if (ibuf) {
    const char *ima_colorspace = ima->colorspace_settings.name;

    if (opts->save_as_render) {
      /* Render/compositor output or user chose to save with render settings. */
      BKE_image_format_init_for_write(&opts->im_format, scene, nullptr);
      if (!BKE_image_is_multiview(ima)) {
        /* In case multiview is disabled,
         * render settings would be invalid for render result in this area. */
        opts->im_format.stereo3d_format = *ima->stereo3d_format;
        opts->im_format.views_format = ima->views_format;
      }
    }
    else {
      BKE_image_format_from_imbuf(&opts->im_format, ibuf);
      if (ima->source == IMA_SRC_GENERATED &&
          !IMB_colormanagement_space_name_is_data(ima_colorspace))
      {
        ima_colorspace = IMB_colormanagement_role_colorspace_name_get(COLOR_ROLE_DEFAULT_BYTE);
      }

      /* use the multiview image settings as the default */
      opts->im_format.stereo3d_format = *ima->stereo3d_format;
      opts->im_format.views_format = ima->views_format;

      /* Keep all layers of a multi-layer EXR, and its views in one file unless they were
       * loaded from individual files. */
      if (ima->type == IMA_TYPE_MULTILAYER && opts->im_format.imtype == R_IMF_IMTYPE_OPENEXR) {
        BKE_image_format_set(&opts->im_format, nullptr, R_IMF_IMTYPE_MULTILAYER);
        /* Views read from a multi-view EXR file have no file path. */
        const ImageView *first_view = ima->views.first();
        if (first_view == nullptr || first_view->filepath[0] == '\0') {
          opts->im_format.views_format = R_IMF_VIEWS_MULTIVIEW;
        }
        image_multilayer_format_verify_depth(ima, opts->im_format);
      }

      /* Render output: colorspace from render settings. */
      BKE_image_format_color_management_copy_from_scene(&opts->im_format, scene);
    }

    /* Default to saving in the same colorspace as the image setting. */
    if (!opts->save_as_render) {
      IMB_colormanagement_colorspace_settings_set(&opts->im_format.linear_colorspace_settings,
                                                  ima_colorspace);
    }

    opts->im_format.color_management = R_IMF_COLOR_MANAGEMENT_FOLLOW_SCENE;

    /* Compute filepath, but don't resolve multiview and UDIM which are handled
     * by the image saving code itself. */
    BKE_image_user_file_path_ex(bmain, iuser, ima, opts->filepath, false, false);

    /* For movies, replace extension and add the frame number to avoid writing over the movie file
     * itself and provide a good default file path. */
    if (ima->source == IMA_SRC_MOVIE) {
      char filepath_no_ext[FILE_MAX];
      STRNCPY(filepath_no_ext, opts->filepath);
      BLI_path_extension_strip(filepath_no_ext);
      SNPRINTF(opts->filepath, "%s_%.*d", filepath_no_ext, 4, ibuf->fileframe);
      BKE_image_path_ext_from_imformat_ensure(opts->filepath, &opts->im_format);
    }

    /* sanitize all settings */

    /* unlikely but just in case */
    if (!ELEM(opts->im_format.color_mode,
              ImColorMode::BW,
              ImColorMode::BW_A,
              ImColorMode::RGB,
              ImColorMode::RGBA))
    {
      opts->im_format.color_mode = ImColorMode::RGBA;
    }
    if ((opts->im_format.color_mode == ImColorMode::BW_A) &&
        !(BKE_imtype_valid_channels(opts->im_format.imtype) & IMA_CHAN_FLAG_BW_A))
    {
      opts->im_format.color_mode = ImColorMode::RGBA;
    }

    /* some formats don't use quality so fallback to scenes quality */
    if (opts->im_format.quality == 0) {
      opts->im_format.quality = scene->r.im_format.quality;
    }

    /* check for empty path */
    if (guess_path && opts->filepath[0] == 0) {
      const bool is_prev_save = !STREQ(G.filepath_last_image, "//");
      if (opts->save_as_render) {
        if (is_prev_save) {
          STRNCPY(opts->filepath, G.filepath_last_image);
        }
        else {
          BLI_path_join(opts->filepath, "//", DATA_("Untitled"));
          BLI_path_abs(opts->filepath, BKE_main_blendfile_path(bmain));
        }
      }
      else {
        BLI_path_join(opts->filepath, "//", ima->id.name + 2);
        BLI_path_make_safe_filename(opts->filepath + 2);
        BLI_path_abs(opts->filepath,
                     is_prev_save ? G.filepath_last_image : BKE_main_blendfile_path(bmain));
      }

      /* append UDIM marker if not present */
      if (ima->source == IMA_SRC_TILED && strstr(opts->filepath, "<UDIM>") == nullptr) {
        int len = strlen(opts->filepath);
        STR_CONCAT(opts->filepath, len, ".<UDIM>");
      }
    }
  }

  /* Copy for detecting UI changes. */
  opts->orig_imtype = opts->im_format.imtype;
  STRNCPY(opts->orig_colorspace, opts->im_format.linear_colorspace_settings.name);
  opts->prev_save_as_render = opts->save_as_render;
  opts->prev_imtype = opts->im_format.imtype;

  BKE_image_release_ibuf(ima, ibuf, lock);

  return (ibuf != nullptr);
}

void BKE_image_save_options_update(ImageSaveOptions *opts, const Image *image)
{
  /* Auto update color space when changing save as render and file type. */
  if (opts->save_as_render) {
    if (!opts->prev_save_as_render) {
      if (ELEM(image->type, IMA_TYPE_R_RESULT, IMA_TYPE_COMPOSITE)) {
        BKE_image_format_free(&opts->im_format);
        BKE_image_format_init_for_write(&opts->im_format, opts->scene, nullptr);
      }
      else {
        BKE_image_format_color_management_copy_from_scene(&opts->im_format, opts->scene);
      }
    }
  }
  else if (opts->prev_save_as_render || BKE_imtype_requires_linear_float(opts->im_format.imtype) !=
                                            BKE_imtype_requires_linear_float(opts->prev_imtype))
  {
    if (IMB_colormanagement_space_name_is_data(opts->im_format.linear_colorspace_settings.name)) {
      /* Stays the same regardless of file format. */
    }
    else if (BKE_imtype_requires_linear_float(opts->im_format.imtype) ==
             BKE_imtype_requires_linear_float(opts->orig_imtype))
    {
      /* Same type of colorspace needed as original image, so preserve that. */
      IMB_colormanagement_colorspace_settings_set(&opts->im_format.linear_colorspace_settings,
                                                  opts->orig_colorspace);
    }
    else {
      /* Update for different file format. */
      BKE_image_format_update_color_space_for_type(&opts->im_format);
    }
  }

  opts->prev_save_as_render = opts->save_as_render;
  opts->prev_imtype = opts->im_format.imtype;
}

void BKE_image_save_options_free(ImageSaveOptions *opts)
{
  BKE_image_format_free(&opts->im_format);
}

static bool image_save_multilayer_exr_is_complete(const Image *ima, const ImageSaveOptions *opts);

static void image_save_update_filepath(Image *ima,
                                       const char *filepath,
                                       const ImageSaveOptions *opts,
                                       const bool is_complete)
{
  if (opts->do_newpath) {
    STRNCPY(ima->filepath, filepath);

    /* only image path, never ibuf */
    if (opts->relative) {
      const char *relbase = ID_BLEND_PATH(opts->bmain, &ima->id);
      BLI_path_rel(ima->filepath, relbase); /* only after saving */
    }
  }

  /* The image file now contains all passes, load passes from it from now on. */
  if (ima->type == IMA_TYPE_MULTILAYER && is_complete &&
      image_save_multilayer_exr_is_complete(ima, opts))
  {
    char image_filepath[FILE_MAX];
    STRNCPY(image_filepath, ima->filepath);
    BLI_path_abs(image_filepath, ID_BLEND_PATH(opts->bmain, &ima->id));
    if (BLI_path_cmp_normalized(image_filepath, filepath) == 0) {
      std::scoped_lock lock(ima->runtime->cache_mutex);
      ima->runtime->layers.filepath = image_filepath;
    }
  }
}

/* Update image file color space when saving to another color space. */
static void image_save_update_colorspace(Image *ima,
                                         const ImageSaveOptions *opts,
                                         bool *r_colorspace_changed)
{
  const bool linear_float_output = BKE_imtype_requires_linear_float(opts->im_format.imtype);

  if (!opts->save_as_render || linear_float_output) {
    if (opts->im_format.linear_colorspace_settings.name[0] &&
        !BKE_color_managed_colorspace_settings_equals(&ima->colorspace_settings,
                                                      &opts->im_format.linear_colorspace_settings))
    {
      BKE_color_managed_colorspace_settings_copy(&ima->colorspace_settings,
                                                 &opts->im_format.linear_colorspace_settings);
      *r_colorspace_changed = true;
    }
  }
  else if (opts->save_as_render) {
    /* Set the display colorspace that we converted to. */
    const ColorSpace *colorspace = IMB_colormangement_display_get_color_space(
        &opts->im_format.view_settings, &opts->im_format.display_settings);
    if (colorspace) {
      StringRefNull colorspace_name = IMB_colormanagement_colorspace_get_name(colorspace);
      if (colorspace_name != ima->colorspace_settings.name) {
        IMB_colormanagement_colorspace_settings_set(&ima->colorspace_settings,
                                                    colorspace_name.c_str());
      }
    }

    /* View transform is now baked in, so don't apply it a second time for viewing. */
    if (ima->flag & IMA_VIEW_AS_RENDER) {
      ima->flag &= ~IMA_VIEW_AS_RENDER;
    }

    *r_colorspace_changed = true;
  }
}

static void image_save_post(ReportList *reports,
                            Image *ima,
                            ImBuf *ibuf,
                            int ok,
                            const ImageSaveOptions *opts,
                            const bool save_copy,
                            const char *filepath,
                            bool *r_colorspace_changed)
{
  if (!ok) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Could not write image: %s",
                errno ? strerror(errno) : "internal error, see console");
    return;
  }

  if (save_copy) {
    return;
  }

  if (ibuf && opts->do_newpath) {
    ibuf->filepath = filepath;
  }

  /* The tiled image code-path must call this on its own. */
  if (ima->source != IMA_SRC_TILED) {
    image_save_update_filepath(ima, filepath, opts, true);
  }

  if (ibuf) {
    ibuf->userflags &= ~IB_BITMAPDIRTY;
  }

  /* change type? */
  if (ima->type == IMA_TYPE_R_RESULT) {
    ima->type = IMA_TYPE_IMAGE;

    /* workaround to ensure the render result buffer is no longer used
     * by this image, otherwise can crash when a new render result is
     * created. */
    if (ibuf) {
      IMB_free_byte_pixels(ibuf);
      IMB_free_float_pixels(ibuf);
    }
  }
  if (ELEM(ima->source, IMA_SRC_GENERATED, IMA_SRC_VIEWER)) {
    ima->source = IMA_SRC_FILE;
    ima->type = IMA_TYPE_IMAGE;
    ImageTile *base_tile = BKE_image_tile_get(ima, 0);
    base_tile->gen_flag &= ~IMA_GEN_TILE;
  }

  image_save_update_colorspace(ima, opts, r_colorspace_changed);
}

static void imbuf_save_post(ImBuf *ibuf, ImBuf *colormanaged_ibuf)
{
  if (colormanaged_ibuf != ibuf) {
    /* This guys might be modified by image buffer write functions,
     * need to copy them back from color managed image buffer to an
     * original one, so file type of image is being properly updated.
     */
    ibuf->ftype = colormanaged_ibuf->ftype;
    ibuf->foptions = colormanaged_ibuf->foptions;
    ibuf->color_mode = colormanaged_ibuf->color_mode;

    IMB_freeImBuf(colormanaged_ibuf);
  }
}

static bool image_save_multilayer_exr(ReportList *reports,
                                      Image *ima,
                                      ImageUser *iuser,
                                      const ImageSaveOptions *opts,
                                      bool save_copy,
                                      bool &r_complete);

/**
 * \return success.
 * \note `ima->filepath` and `ibuf->filepath` will reference the same path
 * (although `ima->filepath` may be blend-file relative).
 * \note for multi-view the first `ibuf` is important to get the settings.
 * \param r_complete: Optional, set to false if passes were skipped while writing.
 */
static bool image_save_single(ReportList *reports,
                              Image *ima,
                              ImageUser *iuser,
                              const ImageSaveOptions *opts,
                              bool *r_colorspace_changed,
                              bool *r_complete)
{
  if (r_complete) {
    *r_complete = true;
  }

  /* Render layer to write for single layer EXR, or null for compositor or sequencer output.
   * Before #BKE_image_acquire_ibuf since #BKE_image_user_layer locks the render result too. */
  const ImageLayer *exr_layer = (iuser && BKE_image_user_render_stage(ima, iuser) ==
                                              IMA_RENDER_STAGE_LAYERS) ?
                                    BKE_image_user_layer(ima, iuser) :
                                    nullptr;
  const char *exr_layer_name = exr_layer ? exr_layer->name : nullptr;

  /* Scene render result and viewer images must keep their type, always save a copy. */
  const bool save_copy = opts->save_copy || BKE_image_owner_scene(ima) != nullptr;
  const bool save_as_render = opts->save_as_render;
  const ImageFormatData *imf = &opts->im_format;

  /* Write EXR from image layers. Except single layer stereo, written as stereo image below. */
  const bool is_exr_layers = ELEM(imf->imtype, R_IMF_IMTYPE_OPENEXR, R_IMF_IMTYPE_MULTILAYER) &&
                             !(imf->imtype == R_IMF_IMTYPE_OPENEXR &&
                               imf->views_format == R_IMF_VIEWS_STEREO_3D);

  void *lock;
  ImBuf *ibuf = BKE_image_acquire_ibuf(ima, iuser, &lock);
  RenderResult *rr = nullptr;
  bool ok = false;

  if (is_exr_layers && ima->type == IMA_TYPE_MULTILAYER && BKE_image_has_layers(ima)) {
    /* The selected pass may be missing in this frame or UDIM tile while others exist, so
     * \a ibuf may be null here. Passes are acquired individually for writing. */
    bool is_complete = false;
    ok = image_save_multilayer_exr(reports, ima, iuser, opts, save_copy, is_complete);
    if (r_complete) {
      *r_complete = is_complete;
    }
    if (ok) {
      /* Only a file with the whole image replaces the image file. */
      image_save_post(reports,
                      ima,
                      ibuf,
                      ok,
                      opts,
                      save_copy || !is_complete,
                      opts->filepath,
                      r_colorspace_changed);
    }
    BKE_image_release_ibuf(ima, ibuf, lock);
    return ok;
  }

  if (ibuf == nullptr || (!ibuf->byte_data() && !ibuf->float_data())) {
    BKE_image_release_ibuf(ima, ibuf, lock);
    return ok;
  }

  ImBuf *colormanaged_ibuf = nullptr;

  if (ima->type == IMA_TYPE_R_RESULT) {
    /* enforce user setting for RGB, RGBA or BW_A, but skip BW */
    if (opts->im_format.color_mode == ImColorMode::RGBA) {
      ibuf->color_mode = ImColorMode::RGBA;
    }
    else if (opts->im_format.color_mode == ImColorMode::RGB) {
      ibuf->color_mode = ImColorMode::RGB;
    }
    else if (opts->im_format.color_mode == ImColorMode::BW_A) {
      ibuf->color_mode = ImColorMode::BW_A;
    }
  }
  else {
    /* TODO: better solution, if a 24bit image is painted onto it may contain alpha. */
    if ((opts->im_format.color_mode == ImColorMode::RGBA) &&
        /* it has been painted onto */
        (ibuf->userflags & IB_BITMAPDIRTY))
    {
      /* checks each pixel, not ideal */
      ibuf->color_mode = BKE_imbuf_alpha_test(ibuf) ? ImColorMode::RGBA : ImColorMode::RGB;
    }
  }

  /* we need renderresult for exr and rendered multiview */
  rr = BKE_image_acquire_render_result(ima, true);
  const bool is_mono = !(rr ? RE_ResultIsMultiView(rr) : BKE_image_is_multiview(ima));
  const bool is_exr_rr = rr && ELEM(imf->imtype, R_IMF_IMTYPE_OPENEXR, R_IMF_IMTYPE_MULTILAYER) &&
                         RE_HasFloatPixels(rr);

  /* error handling */
  if (rr == nullptr) {
    if (imf->imtype == R_IMF_IMTYPE_MULTILAYER) {
      BKE_report(reports, RPT_ERROR, "Did not write, no Multilayer Image");
      BKE_image_release_render_result(ima, rr);
      BKE_image_release_ibuf(ima, ibuf, lock);
      return ok;
    }
  }
  else {
    if (imf->views_format == R_IMF_VIEWS_STEREO_3D) {
      if (!BKE_image_is_stereo(ima)) {
        BKE_reportf(reports,
                    RPT_ERROR,
                    R"(Did not write, the image doesn't have a "%s" and "%s" views)",
                    STEREO_LEFT_NAME,
                    STEREO_RIGHT_NAME);
        BKE_image_release_render_result(ima, rr);
        BKE_image_release_ibuf(ima, ibuf, lock);
        return ok;
      }

      /* It shouldn't ever happen. */
      if ((BLI_findstring(&rr->views, STEREO_LEFT_NAME, offsetof(RenderView, name)) == nullptr) ||
          (BLI_findstring(&rr->views, STEREO_RIGHT_NAME, offsetof(RenderView, name)) == nullptr))
      {
        BKE_reportf(reports,
                    RPT_ERROR,
                    R"(Did not write, the image doesn't have a "%s" and "%s" views)",
                    STEREO_LEFT_NAME,
                    STEREO_RIGHT_NAME);
        BKE_image_release_render_result(ima, rr);
        BKE_image_release_ibuf(ima, ibuf, lock);
        return ok;
      }
    }
    BKE_imbuf_stamp_info(rr, ibuf);
  }

  /* Don't write permanently into the render-result. */
  ImBufMetadata rr_meta_prev{};

  if (save_as_render && rr) {
    /* These could be used in the case of a null `rr`, currently they're not though.
     * Note that setting zero when there is no `rr` is intentional,
     * this signifies no valid PPM is set. */
    rr_meta_prev = rr->meta;
    ImBufMetadata meta{};

    if (opts->scene) {
      BKE_scene_image_metadata_get(&opts->scene->r, &meta);
    }

    rr->meta = meta;
  }

  /* From now on, calls to #BKE_image_release_render_result must restore the PPM beforehand. */
  auto render_result_restore_ppm = [rr, save_as_render, rr_meta_prev]() {
    if (save_as_render && rr) {
      rr->meta = rr_meta_prev;
    }
  };

  /* fancy multiview OpenEXR */
  if (imf->views_format == R_IMF_VIEWS_MULTIVIEW && is_exr_rr) {
    /* save render result */
    ok = BKE_image_render_write_exr(reports, rr, opts->filepath, imf, nullptr, exr_layer_name);

    render_result_restore_ppm();
    BKE_image_release_render_result(ima, rr);
    image_save_post(reports, ima, ibuf, ok, opts, true, opts->filepath, r_colorspace_changed);
    BKE_image_release_ibuf(ima, ibuf, lock);
  }
  /* regular mono pipeline */
  else if (is_mono) {
    if (is_exr_rr) {
      ok = BKE_image_render_write_exr(reports, rr, opts->filepath, imf, nullptr, exr_layer_name);
    }
    else {
      colormanaged_ibuf = IMB_colormanagement_imbuf_for_write(ibuf, save_as_render, true, imf);
      ok = BKE_imbuf_write_as(colormanaged_ibuf, opts->filepath, imf, save_copy);
      imbuf_save_post(ibuf, colormanaged_ibuf);
    }

    render_result_restore_ppm();
    BKE_image_release_render_result(ima, rr);
    image_save_post(reports,
                    ima,
                    ibuf,
                    ok,
                    opts,
                    (is_exr_rr ? true : save_copy),
                    opts->filepath,
                    r_colorspace_changed);
    BKE_image_release_ibuf(ima, ibuf, lock);
  }
  /* individual multiview images */
  else if (imf->views_format == R_IMF_VIEWS_INDIVIDUAL) {
    ImColorMode color_mode = ibuf->color_mode;
    const int totviews = (rr ? rr->views.count() : ima->views.count());

    if (!is_exr_rr) {
      BKE_image_release_ibuf(ima, ibuf, lock);
    }

    ok = true;
    for (int i = 0; i < totviews; i++) {
      char filepath[FILE_MAX];
      bool ok_view = false;
      const char *view = rr ? (static_cast<RenderView *>(BLI_findlink(&rr->views, i)))->name :
                              (static_cast<ImageView *>(BLI_findlink(&ima->views, i)))->name;

      if (is_exr_rr) {
        BKE_scene_multiview_view_filepath_get(&opts->scene->r, opts->filepath, view, filepath);
        ok_view = BKE_image_render_write_exr(reports, rr, filepath, imf, view, exr_layer_name);
        image_save_post(reports, ima, ibuf, ok_view, opts, true, filepath, r_colorspace_changed);
      }
      else {
        /* copy iuser to get the correct ibuf for this view */
        ImageUser view_iuser;

        if (iuser) {
          /* copy iuser to get the correct ibuf for this view */
          view_iuser = *iuser;
        }
        else {
          BKE_image_user_default(&view_iuser);
        }

        view_iuser.view = i;
        view_iuser.flag &= ~IMA_SHOW_STEREO;

        ibuf = BKE_image_acquire_ibuf(ima, &view_iuser, &lock);
        ibuf->color_mode = color_mode;

        BKE_scene_multiview_view_filepath_get(&opts->scene->r, opts->filepath, view, filepath);

        colormanaged_ibuf = IMB_colormanagement_imbuf_for_write(ibuf, save_as_render, true, imf);
        ok_view = BKE_imbuf_write_as(colormanaged_ibuf, filepath, &opts->im_format, save_copy);
        imbuf_save_post(ibuf, colormanaged_ibuf);
        image_save_post(reports, ima, ibuf, ok_view, opts, true, filepath, r_colorspace_changed);
        BKE_image_release_ibuf(ima, ibuf, lock);
      }
      ok &= ok_view;
    }

    render_result_restore_ppm();
    BKE_image_release_render_result(ima, rr);

    if (is_exr_rr) {
      BKE_image_release_ibuf(ima, ibuf, lock);
    }
  }
  /* stereo (multiview) images */
  else if (opts->im_format.views_format == R_IMF_VIEWS_STEREO_3D) {
    if (imf->imtype == R_IMF_IMTYPE_MULTILAYER) {
      ok = BKE_image_render_write_exr(reports, rr, opts->filepath, imf, nullptr, exr_layer_name);

      render_result_restore_ppm();
      BKE_image_release_render_result(ima, rr);
      image_save_post(reports, ima, ibuf, ok, opts, true, opts->filepath, r_colorspace_changed);
      BKE_image_release_ibuf(ima, ibuf, lock);
    }
    else {
      ImBuf *ibuf_stereo[2] = {nullptr};

      ImColorMode color_mode = ibuf->color_mode;
      const char *names[2] = {STEREO_LEFT_NAME, STEREO_RIGHT_NAME};

      /* we need to get the specific per-view buffers */
      BKE_image_release_ibuf(ima, ibuf, lock);
      bool stereo_ok = true;

      for (int i = 0; i < 2; i++) {
        ImageUser view_iuser;

        if (iuser) {
          view_iuser = *iuser;
        }
        else {
          BKE_image_user_default(&view_iuser);
        }

        view_iuser.flag &= ~IMA_SHOW_STEREO;

        if (rr) {
          view_iuser.view = BLI_findstringindex(&rr->views, names[i], offsetof(RenderView, name));
        }
        else {
          view_iuser.view = i;
        }

        ibuf = BKE_image_acquire_ibuf(ima, &view_iuser, &lock);

        if (ibuf == nullptr) {
          BKE_report(
              reports, RPT_ERROR, "Did not write, unexpected error when saving stereo image");
          BKE_image_release_ibuf(ima, ibuf, lock);
          stereo_ok = false;
          break;
        }

        ibuf->color_mode = color_mode;

        /* color manage the ImBuf leaving it ready for saving */
        colormanaged_ibuf = IMB_colormanagement_imbuf_for_write(ibuf, save_as_render, true, imf);

        BKE_image_format_to_imbuf(colormanaged_ibuf, imf);

        /* duplicate buffer to prevent locker issue when using render result */
        ibuf_stereo[i] = IMB_dupImBuf(colormanaged_ibuf);

        imbuf_save_post(ibuf, colormanaged_ibuf);

        BKE_image_release_ibuf(ima, ibuf, lock);
      }

      if (stereo_ok) {
        ibuf = IMB_stereo3d_ImBuf(imf, ibuf_stereo[0], ibuf_stereo[1]);

        /* save via traditional path */
        if (ibuf) {
          ok = BKE_imbuf_write_as(ibuf, opts->filepath, imf, save_copy);

          IMB_freeImBuf(ibuf);
        }
      }

      for (int i = 0; i < 2; i++) {
        IMB_freeImBuf(ibuf_stereo[i]);
      }

      render_result_restore_ppm();
      BKE_image_release_render_result(ima, rr);
    }
  }
  else {
    render_result_restore_ppm();
    BKE_image_release_render_result(ima, rr);
    BKE_image_release_ibuf(ima, ibuf, lock);
  }

  return ok;
}

bool BKE_image_save(
    ReportList *reports, Main *bmain, Image *ima, ImageUser *iuser, const ImageSaveOptions *opts)
{
  /* For saving a tiled image we need an iuser, so use a local one if there isn't already one. */
  ImageUser save_iuser;
  if (iuser == nullptr) {
    BKE_image_user_default(&save_iuser);
    iuser = &save_iuser;
  }

  ImageUser output_iuser;
  image_save_render_output_resolve(ima, iuser, output_iuser);

  bool colorspace_changed = false;

  eUDIM_TILE_FORMAT tile_format;
  char *udim_pattern = nullptr;

  if (ima->source == IMA_SRC_TILED) {
    /* Verify filepath for tiled images contains a valid UDIM marker. */
    udim_pattern = BKE_image_tile_strformat(opts->filepath, &tile_format);
    if (tile_format == UDIM_TILE_FORMAT_NONE) {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "When saving a tiled image, the path '%s' must contain a valid UDIM marker",
                  opts->filepath);
      return false;
    }
  }

  /* Save images */
  bool ok = false;
  if (ima->source != IMA_SRC_TILED) {
    ok = image_save_single(reports, ima, iuser, opts, &colorspace_changed, nullptr);
  }
  else {
    /* Save all the tiles. */
    bool is_complete = true;
    for (ImageTile &tile : ima->tiles) {
      ImageSaveOptions tile_opts = *opts;
      BKE_image_tile_filepath_from_number(
          tile_opts.filepath, udim_pattern, tile_format, tile.tile_number);

      iuser->tile = tile.tile_number;
      bool tile_complete;
      ok = image_save_single(reports, ima, iuser, &tile_opts, &colorspace_changed, &tile_complete);
      if (!ok) {
        break;
      }
      is_complete &= tile_complete;
    }

    /* Set the image path and clear the per-tile generated flag only if all tiles were ok. */
    if (ok) {
      for (ImageTile &tile : ima->tiles) {
        tile.gen_flag &= ~IMA_GEN_TILE;
      }
      image_save_update_filepath(ima, opts->filepath, opts, is_complete);
    }
    MEM_delete(udim_pattern);
  }

  if (ok) {
    if (ima->flag & IMA_AUTOSAVE_TEMPPACK) {
      BKE_image_autosave_clear(ima);
    }
  }

  if (colorspace_changed) {
    BKE_image_signal(bmain, ima, nullptr, IMA_SIGNAL_COLORMANAGE);
  }

  return ok;
}

Image *BKE_image_load_saved(const Image *source_image,
                            const ImageUser *source_iuser,
                            const ImageSaveOptions *opts)
{
  Main *bmain = opts->bmain;
  const ImageFormatData *imf = &opts->im_format;

  /* Multi-view EXR files are not included, their views are found when loading the file. */
  const bool use_views = BKE_image_is_multiview(source_image) &&
                         ELEM(imf->views_format, R_IMF_VIEWS_INDIVIDUAL, R_IMF_VIEWS_STEREO_3D);

  /* For individual views, the image file path is the one of the first view. */
  char filepath[FILE_MAX];
  STRNCPY(filepath, opts->filepath);
  if (use_views && imf->views_format == R_IMF_VIEWS_INDIVIDUAL) {
    BKE_scene_multiview_view_filepath_get(
        &opts->scene->r, opts->filepath, source_image->views.first()->name, filepath);
  }

  bool exists = false;
  Image *ima = BKE_image_load_exists(bmain, filepath, true, &exists);
  if (ima == nullptr) {
    return nullptr;
  }
  if (exists) {
    /* The caller adds a user if needed. */
    id_us_min(&ima->id);
    BKE_image_packedfiles_free(ima);
  }

  STRNCPY(ima->filepath, filepath);
  if (opts->relative) {
    BLI_path_rel(ima->filepath, ID_BLEND_PATH(bmain, &ima->id));
  }

  SET_FLAG_FROM_TEST(
      ima->flag, BKE_image_view_as_render(source_image, source_iuser), IMA_VIEW_AS_RENDER);

  bool colorspace_changed = false;
  image_save_update_colorspace(ima, opts, &colorspace_changed);

  SET_FLAG_FROM_TEST(ima->flag, use_views, IMA_USE_VIEWS);
  if (use_views) {
    ima->views_format = imf->views_format;
    *ima->stereo3d_format = imf->stereo3d_format;
    BKE_image_views_init_from_scene(ima, opts->scene);
  }
  else {
    BKE_image_free_views(ima);
  }

  BKE_image_signal(bmain, ima, nullptr, IMA_SIGNAL_RELOAD);
  return ima;
}

/* OpenEXR saving, single and multilayer. */

static const float *image_exr_from_scene_linear_to_output(const float *rect,
                                                          const int width,
                                                          const int height,
                                                          const int channels,
                                                          const ImageFormatData *imf,
                                                          Vector<float *> &tmp_output_rects,
                                                          StringRefNull &r_colorspace)
{
  if (imf == nullptr) {
    return rect;
  }

  const char *to_colorspace = imf->linear_colorspace_settings.name;
  if (to_colorspace[0] == '\0' || IMB_colormanagement_space_name_is_scene_linear(to_colorspace)) {
    return rect;
  }

  const size_t size = size_t(width) * size_t(height) * size_t(channels);
  float *output_rect = MEM_new_array_uninitialized<float>(size, __func__);
  std::copy_n(rect, size, output_rect);
  tmp_output_rects.append(output_rect);

  const char *from_colorspace = IMB_colormanagement_role_colorspace_name_get(
      COLOR_ROLE_SCENE_LINEAR);
  IMB_colormanagement_transform_float(
      output_rect, width, height, channels, from_colorspace, to_colorspace, false);

  r_colorspace = to_colorspace;

  return output_rect;
}

static const float *image_exr_from_rgb_to_bw(const float *input_buffer,
                                             int width,
                                             int height,
                                             int channels,
                                             Vector<float *> &temporary_buffers)
{
  float *gray_scale_output = MEM_new_array_uninitialized<float>(size_t(width) * size_t(height),
                                                                "Gray Scale Buffer For EXR");
  temporary_buffers.append(gray_scale_output);

  threading::parallel_for(IndexRange(height), 1, [&](const IndexRange sub_y_range) {
    for (const int64_t y : sub_y_range) {
      for (const int64_t x : IndexRange(width)) {
        const int64_t index = y * int64_t(width) + x;
        gray_scale_output[index] = IMB_colormanagement_get_luminance(input_buffer +
                                                                     index * channels);
      }
    }
  });

  return gray_scale_output;
}

static float *image_exr_opaque_alpha_buffer(int width,
                                            int height,
                                            Vector<float *> &temporary_buffers)
{
  float *alpha_output = MEM_new_array_uninitialized<float>(size_t(width) * size_t(height),
                                                           "Opaque Alpha Buffer For EXR");
  temporary_buffers.append(alpha_output);

  threading::parallel_for(IndexRange(height), 1, [&](const IndexRange sub_y_range) {
    for (const int64_t y : sub_y_range) {
      for (const int64_t x : IndexRange(width)) {
        alpha_output[y * int64_t(width) + x] = 1.0;
      }
    }
  });

  return alpha_output;
}

static void add_exr_compositing_result(ExrWriteHandle *exr_handle,
                                       const RenderResult *render_result,
                                       const ImageFormatData *imf,
                                       const char *view_name,
                                       Vector<float *> &temporary_buffers)
{
  /* Render result has no compositing result. */
  if (!render_result->have_combined) {
    return;
  }

  const bool is_multi_layer = !(imf && imf->imtype == R_IMF_IMTYPE_OPENEXR);

  /* Write the compositing result for the view with the given view name, or for all views if no
   * view name is given. */
  for (RenderView &render_view : render_result->views) {
    if (!render_view.ibuf || !(render_view.ibuf->float_data() || render_view.ibuf->byte_data())) {
      continue;
    }

    /* If a view name is given, then we skip views that do not match the given view name.
     * Otherwise, we always add the views. */
    if (view_name && !STREQ(view_name, render_view.name)) {
      continue;
    }

    /* If a view name is given, that means we are writing a single view, so no need to identify the
     * channel by the view name, and we supply an empty view to the rest of the code. */
    const char *render_view_name = view_name ? "" : render_view.name;

    /* Compositing results is always a 4-channel RGBA. */
    const int channels_count_in_buffer = 4;
    const float *output_buffer = render_view.ibuf->float_data();
    StringRefNull colorspace = IMB_colormanagement_role_colorspace_name_get(
        COLOR_ROLE_SCENE_LINEAR);

    /* Convert byte results like sequencer renders to scene linear float. */
    if (output_buffer == nullptr) {
      const ImBuf &ibuf = *render_view.ibuf;
      float *float_buffer = MEM_new_array_uninitialized<float>(size_t(ibuf.x) * size_t(ibuf.y) * 4,
                                                               "Float Buffer For EXR");
      temporary_buffers.append(float_buffer);
      IMB_colormanagement_transform_byte_to_float(float_buffer,
                                                  ibuf.byte_data(),
                                                  ibuf.x,
                                                  ibuf.y,
                                                  4,
                                                  IMB_colormanagement_get_byte_colorspace(&ibuf),
                                                  colorspace.c_str());
      output_buffer = float_buffer;
    }

    output_buffer = image_exr_from_scene_linear_to_output(output_buffer,
                                                          render_result->rectx,
                                                          render_result->recty,
                                                          channels_count_in_buffer,
                                                          imf,
                                                          temporary_buffers,
                                                          colorspace);

    /* For multi-layer EXRs, we write the buffer as is with all its 4 channels. */
    const bool half_float = (imf && imf->depth == R_IMF_CHAN_DEPTH_16);
    if (is_multi_layer) {
      IMB_exr_write_pass(exr_handle,
                         RE_EXR_COMPOSITE_LAYER "." RE_PASSNAME_COMBINED,
                         "RGBA",
                         render_view_name,
                         colorspace,
                         channels_count_in_buffer,
                         channels_count_in_buffer * render_result->rectx,
                         output_buffer,
                         half_float);
      continue;
    }

    /* For single layer EXR, we only add the channels specified in the image format and do any
     * needed color format conversion.
     *
     * In case of a single required channel, we need to do RGBA to BW conversion. */

    const ImColorMode color_mode = imf ? imf->color_mode : ImColorMode::RGBA;
    if (color_mode == ImColorMode::BW) {
      const float *gray_scale_output = image_exr_from_rgb_to_bw(output_buffer,
                                                                render_result->rectx,
                                                                render_result->recty,
                                                                channels_count_in_buffer,
                                                                temporary_buffers);
      IMB_exr_write_pass(exr_handle,
                         "",
                         "V",
                         render_view_name,
                         colorspace,
                         1,
                         render_result->rectx,
                         gray_scale_output,
                         half_float);
      continue;
    }

    /* Add RGB[A] channels. This will essentially skip the alpha channel if only three channels
     * were required. */
    StringRefNull channelnames = color_mode == ImColorMode::RGBA ? "RGBA" : "RGB";
    IMB_exr_write_pass(exr_handle,
                       "",
                       channelnames,
                       render_view_name,
                       colorspace,
                       channels_count_in_buffer,
                       channels_count_in_buffer * render_result->rectx,
                       output_buffer,
                       half_float);
  }
}

/**
 * Write a pass to an EXR file. For single layer EXR, only the channels required by the image
 * format are written, converting as needed.
 *
 * \param layer_name: Layer name to include in the multi-layer pass name, or null.
 */
static void image_exr_write_pass(ExrWriteHandle *exrhandle,
                                 const ImageFormatData *imf,
                                 const char *layer_name,
                                 const char *pass_name,
                                 const char *chan_id,
                                 const int channels,
                                 const char *viewname,
                                 const int width,
                                 const int height,
                                 const float *rect,
                                 Vector<float *> &tmp_output_rects)
{
  const bool multi_layer = !(imf && imf->imtype == R_IMF_IMTYPE_OPENEXR);

  /* We only store RGBA passes as half float, for
   * others precision loss can be problematic. */
  const bool pass_RGBA = IMB_chan_id_is_color(chan_id);
  const bool half_float = (imf && imf->depth == R_IMF_CHAN_DEPTH_16);
  const bool pass_half_float = half_float && pass_RGBA;

  /* Color-space conversion only happens on RGBA passes. */
  const float *output_rect = rect;
  StringRefNull colorspace = IMB_colormanagement_role_colorspace_name_get(
      (pass_RGBA) ? COLOR_ROLE_SCENE_LINEAR : COLOR_ROLE_DATA);

  if (pass_RGBA) {
    output_rect = image_exr_from_scene_linear_to_output(
        output_rect, width, height, channels, imf, tmp_output_rects, colorspace);
  }

  /* For multi-layer EXRs, we write the pass as is with all of its channels. */
  if (multi_layer) {
    std::string layer_pass_name = pass_name;
    if (layer_name) {
      layer_pass_name = layer_name + ("." + layer_pass_name);
    }

    std::string channelnames = StringRef(chan_id, channels);
    IMB_exr_write_pass(exrhandle,
                       layer_pass_name,
                       channelnames,
                       viewname,
                       colorspace,
                       channels,
                       channels * width,
                       output_rect,
                       pass_half_float);
    return;
  }

  /* For single layer EXR, we only add the channels specified in the image format and do any
   * needed color format conversion.
   *
   * First, if the required channels equal the pass channels, we add the channels as is. Or,
   * we add the RGB[A] channels if the pass is RGB[A] and we require RGB[A]. If the alpha
   * channel is required but does not exist in the pass, it will be added below. */
  const int required_channels = imf ? int(imf->color_mode) / 8 : 4;
  if (required_channels == channels || (required_channels != 1 && channels != 1)) {
    std::string channelnames = StringRef(chan_id, std::min(required_channels, channels));
    IMB_exr_write_pass(exrhandle,
                       "",
                       channelnames,
                       viewname,
                       colorspace,
                       channels,
                       channels * width,
                       output_rect,
                       pass_half_float);
  }
  else if (required_channels == 1) {
    /* In case of a single required channel, we need to do RGB[A] to BW conversion. We know
     * the input is RGB[A] and not single channel because it filed the condition above. */
    const float *gray_scale_output = image_exr_from_rgb_to_bw(
        output_rect, width, height, channels, tmp_output_rects);
    IMB_exr_write_pass(
        exrhandle, "", "V", viewname, colorspace, 1, width, gray_scale_output, pass_half_float);
  }
  else if (channels == 1) {
    /* In case of a single channel pass, we need to broadcast the same channel for each of
     * the RGB channels that are required. We know the RGB is required because single channel
     * requirement was handled above. The alpha channel will be added later. */
    for (int i = 0; i < 3; i++) {
      IMB_exr_write_pass(exrhandle,
                         "",
                         std::string(1, "RGB"[i]).c_str(),
                         viewname,
                         colorspace,
                         1,
                         width,
                         output_rect,
                         pass_half_float);
    }
  }

  /* Add an opaque alpha channel if the pass contains no alpha channel but an alpha channel
   * is required. */
  if (required_channels == 4 && channels < 4) {
    float *alpha_output = image_exr_opaque_alpha_buffer(width, height, tmp_output_rects);
    IMB_exr_write_pass(
        exrhandle, "", "A", viewname, colorspace, 1, width, alpha_output, pass_half_float);
  }
}

bool BKE_image_render_write_exr(ReportList *reports,
                                const RenderResult *rr,
                                const char *filepath,
                                const ImageFormatData *imf,
                                const char *view,
                                const char *single_layer_name)
{
  const int write_multipart = (imf ? imf->exr_flag & R_IMF_EXR_FLAG_MULTIPART : true);
  ExrWriteHandle *exrhandle = IMB_exr_write_begin(write_multipart);
  const bool multi_layer = !(imf && imf->imtype == R_IMF_IMTYPE_OPENEXR);

  /* Render layer for single layer EXR. Without one, write the compositing result, or the first
   * render layer when there is no compositing result. */
  const RenderLayer *single_layer = nullptr;
  if (!multi_layer && (single_layer_name || !rr->have_combined)) {
    single_layer = static_cast<const RenderLayer *>(
        single_layer_name ?
            BLI_findstring(&rr->layers, single_layer_name, offsetof(RenderLayer, name)) :
            nullptr);
    if (single_layer == nullptr) {
      single_layer = rr->layers.first();
    }
  }

  /* First add views since IMB_exr_add_channels checks number of views. */
  const RenderView *first_rview = rr->views.first();
  if (first_rview && (first_rview->next || first_rview->name[0])) {
    for (RenderView &rview : rr->views) {
      if (!view || STREQ(view, rview.name)) {
        IMB_exr_write_view(exrhandle, rview.name);
      }
    }
  }

  Vector<float *> tmp_output_rects;
  if (multi_layer || single_layer == nullptr) {
    add_exr_compositing_result(exrhandle, rr, imf, view, tmp_output_rects);
  }

  /* Other render layers. */
  const bool has_multiple_layers = BLI_listbase_count_at_most(&rr->layers, 2) > 1;
  for (RenderLayer &rl : rr->layers) {
    /* Skip other render layers if requested. */
    if (!multi_layer && &rl != single_layer) {
      continue;
    }

    /* Unless we have a single unnamed layer, include the layer name. */
    const char *layer_name = (has_multiple_layers || rl.name[0] != '\0') ? rl.name : nullptr;

    for (RenderPass &render_pass : rl.passes) {
      /* Skip non-RGBA and Z passes if not using multi layer. */
      if (!multi_layer && !STR_ELEM(render_pass.name, RE_PASSNAME_COMBINED, "")) {
        continue;
      }

      /* Skip pass if it does not match the requested view(s). */
      const char *viewname = render_pass.view;
      if (view) {
        if (!STREQ(view, viewname)) {
          continue;
        }

        viewname = "";
      }

      image_exr_write_pass(exrhandle,
                           imf,
                           layer_name,
                           render_pass.name,
                           render_pass.chan_id,
                           render_pass.channels,
                           viewname,
                           rr->rectx,
                           rr->recty,
                           render_pass.ibuf->float_data(),
                           tmp_output_rects);
    }
  }

  errno = 0;

  BLI_file_ensure_parent_dir_exists(filepath);

  const int compress = (imf ? imf->exr_codec : 0);
  const int quality = (imf ? imf->quality : 90);
  bool success = IMB_exr_write_end(
      exrhandle, filepath, rr->rectx, rr->recty, &rr->meta, compress, quality, rr->stamp_data);
  if (!success) {
    /* TODO: get the error from openexr's exception. */
    BKE_reportf(
        reports, RPT_ERROR, "Error writing render result, %s (see console)", strerror(errno));
  }

  for (float *rect : tmp_output_rects) {
    MEM_delete(rect);
  }

  return success;
}

static ImageUser image_save_pass_iuser(const ImageUser *iuser,
                                       const ImageLayer &layer,
                                       const ImagePass &pass,
                                       const int view_id)
{
  ImageUser pass_iuser;
  if (iuser) {
    pass_iuser = *iuser;
  }
  else {
    BKE_image_user_default(&pass_iuser);
  }

  STRNCPY(pass_iuser.layer_name, layer.name);
  STRNCPY(pass_iuser.pass_name, pass.name);
  pass_iuser.view = view_id;
  pass_iuser.layer = pass_iuser.pass = 0;
  pass_iuser.flag &= ~IMA_SHOW_STEREO;

  return pass_iuser;
}

/**
 * Write #Image.layers to an EXR file. For single layer EXR, only the combined pass
 * of the layer selected by \a iuser is written.
 *
 * \param imf: Image format, or null for full float multi-layer without compression.
 * \param view: Write only this view, or all views if null.
 * \param clear_dirty: Clear the modified state of the written buffers, if all passes were
 * written.
 * \param r_complete: Set to false if passes were skipped.
 */
static bool image_write_exr(ReportList *reports,
                            Image *ima,
                            const ImageUser *iuser,
                            const char *filepath,
                            const ImageFormatData *imf,
                            const char *view,
                            const ImBufMetadata *meta,
                            const StampData *stamp,
                            const bool clear_dirty,
                            bool &r_complete)
{
  const int write_multipart = (imf ? imf->exr_flag & R_IMF_EXR_FLAG_MULTIPART : true);
  const bool multi_layer = !(imf && imf->imtype == R_IMF_IMTYPE_OPENEXR);
  const ImageLayer *single_layer = multi_layer ? nullptr : BKE_image_user_layer(ima, iuser);
  const ListBaseT<ImageLayer> &layers = BKE_image_layers(ima);
  if (layers.is_empty()) {
    BKE_report(reports, RPT_ERROR, "Did not write, image has no layers");
    return false;
  }
  const bool has_multiple_layers = BLI_listbase_count_at_most(&layers, 2) > 1;

  /* Image views, or a single unnamed view. */
  Vector<const char *> view_names;
  for (const ImageView &image_view : ima->views) {
    view_names.append(image_view.name);
  }
  if (view_names.is_empty()) {
    view_names.append("");
  }

  /* Acquire all passes before writing, to not write a file without passes that failed to load.
   * Image buffers must remain valid until the file is written. */
  struct WritePass {
    const char *layer_name;
    const ImagePass *pass;
    const char *viewname;
    ImBuf *ibuf;
  };
  Vector<WritePass> write_passes;
  int width = 0, height = 0;
  bool load_failed = false;

  for (const ImageLayer &layer : layers) {
    if (single_layer && &layer != single_layer) {
      continue;
    }

    /* Unless we have a single unnamed layer, include the layer name. */
    const char *layer_name = (has_multiple_layers || layer.name[0] != '\0') ? layer.name : nullptr;

    for (const int view_id : view_names.index_range()) {
      /* Skip views that don't match the requested view. When writing a single view, no need to
       * identify the channels by view name. */
      const char *viewname = view_names[view_id];
      if (view) {
        if (!STREQ(view, viewname)) {
          continue;
        }
        viewname = "";
      }

      for (const ImagePass &pass : layer.passes) {
        /* Skip non-RGBA and Z passes if not using multi layer. */
        if (!multi_layer && !STR_ELEM(pass.name, RE_PASSNAME_COMBINED, "")) {
          continue;
        }

        ImageUser pass_iuser = image_save_pass_iuser(iuser, layer, pass, view_id);
        ImBuf *ibuf = BKE_image_acquire_ibuf(ima, &pass_iuser, nullptr);
        if (ibuf == nullptr) {
          /* Sequences and UDIM tiles share layers, and a pass may be missing in this frame or
           * tile. A single file has all passes, so one failing to load would be lost. */
          if (ima->source == IMA_SRC_FILE && !load_failed) {
            BKE_reportf(
                reports, RPT_ERROR, "Did not write, could not load pass \"%s\"", pass.name);
            load_failed = true;
          }
          continue;
        }

        /* Passes may not match layers built from another file, or be resized individually. */
        const int channels = pass.channels_num;
        if (width == 0) {
          width = ibuf->x;
          height = ibuf->y;
        }
        if (!ibuf->float_data() || ibuf->channels != channels || ibuf->x != width ||
            ibuf->y != height)
        {
          BKE_reportf(reports,
                      RPT_WARNING,
                      "Skipped pass \"%s\" with mismatched size or channels",
                      pass.name);
          BKE_image_release_ibuf(ima, ibuf, nullptr);
          r_complete = false;
          continue;
        }
        write_passes.append({layer_name, &pass, viewname, ibuf});
      }
    }
  }

  if (load_failed) {
    for (const WritePass &write_pass : write_passes) {
      BKE_image_release_ibuf(ima, write_pass.ibuf, nullptr);
    }
    return false;
  }

  ExrWriteHandle *exrhandle = IMB_exr_write_begin(write_multipart);

  /* First add views since IMB_exr_add_channels checks number of views. */
  if (BKE_image_is_multiview(ima)) {
    for (const char *view_name : view_names) {
      if (!view || STREQ(view, view_name)) {
        IMB_exr_write_view(exrhandle, view_name);
      }
    }
  }

  Vector<float *> tmp_output_rects;
  for (const WritePass &write_pass : write_passes) {
    image_exr_write_pass(exrhandle,
                         imf,
                         write_pass.layer_name,
                         write_pass.pass->name,
                         write_pass.pass->chan_id,
                         write_pass.pass->channels_num,
                         write_pass.viewname,
                         write_pass.ibuf->x,
                         write_pass.ibuf->y,
                         write_pass.ibuf->float_data(),
                         tmp_output_rects);
  }

  errno = 0;

  BLI_file_ensure_parent_dir_exists(filepath);

  const int compress = (imf ? imf->exr_codec : 0);
  const int quality = (imf ? imf->quality : 90);
  const bool success = IMB_exr_write_end(
      exrhandle, filepath, width, height, meta, compress, quality, stamp);
  if (!success) {
    /* TODO: get the error from openexr's exception. */
    BKE_reportf(
        reports, RPT_ERROR, "Error writing render result, %s (see console)", strerror(errno));
  }

  for (float *rect : tmp_output_rects) {
    MEM_delete(rect);
  }
  for (const WritePass &write_pass : write_passes) {
    if (success && clear_dirty && r_complete) {
      write_pass.ibuf->userflags &= ~IB_BITMAPDIRTY;
    }
    BKE_image_release_ibuf(ima, write_pass.ibuf, nullptr);
  }

  return success;
}

/**
 * Save EXR file(s) from #Image.layers, one file per view for individual views.
 * \param r_complete: Set to false if passes were skipped.
 */
static bool image_save_exr_layers(ReportList *reports,
                                  Image *ima,
                                  ImageUser *iuser,
                                  const ImageSaveOptions *opts,
                                  const ImBufMetadata *meta,
                                  const StampData *stamp,
                                  const bool clear_dirty,
                                  bool &r_complete)
{
  const ImageFormatData *imf = &opts->im_format;

  if (imf->views_format == R_IMF_VIEWS_STEREO_3D && !BKE_image_is_stereo(ima)) {
    BKE_reportf(reports,
                RPT_ERROR,
                R"(Did not write, the image doesn't have a "%s" and "%s" views)",
                STEREO_LEFT_NAME,
                STEREO_RIGHT_NAME);
    return false;
  }

  if (imf->views_format == R_IMF_VIEWS_INDIVIDUAL && BKE_image_is_multiview(ima)) {
    bool ok = true;
    for (const ImageView &view : ima->views) {
      char filepath[FILE_MAX];
      BKE_scene_multiview_view_filepath_get(&opts->scene->r, opts->filepath, view.name, filepath);
      ok &= image_write_exr(
          reports, ima, iuser, filepath, imf, view.name, meta, stamp, clear_dirty, r_complete);
    }
    return ok;
  }

  return image_write_exr(
      reports, ima, iuser, opts->filepath, imf, nullptr, meta, stamp, clear_dirty, r_complete);
}

/** True if the saved file contains all layers, passes and views, so can be a full replacement. */
static bool image_save_multilayer_exr_is_complete(const Image *ima, const ImageSaveOptions *opts)
{
  const ImageFormatData *imf = &opts->im_format;
  return imf->imtype == R_IMF_IMTYPE_MULTILAYER && !opts->save_as_render &&
         !(imf->views_format == R_IMF_VIEWS_INDIVIDUAL && BKE_image_is_multiview(ima));
}

/**
 * \param r_complete: Whether the file contains the whole image, see
 * #image_save_multilayer_exr_is_complete.
 */
static bool image_save_multilayer_exr(ReportList *reports,
                                      Image *ima,
                                      ImageUser *iuser,
                                      const ImageSaveOptions *opts,
                                      const bool save_copy,
                                      bool &r_complete)
{
  r_complete = image_save_multilayer_exr_is_complete(ima, opts);

  /* Metadata and pixel density are shared between passes, take them from the first that loads.
   * Passes can be missing for a frame or tile, as layers are shared by all of them. */
  ImBuf *ibuf = nullptr;
  for (const ImageLayer &layer : BKE_image_layers(ima)) {
    for (const ImagePass &pass : layer.passes) {
      ImageUser pass_iuser = image_save_pass_iuser(iuser, layer, pass, 0);
      ibuf = BKE_image_acquire_ibuf(ima, &pass_iuser, nullptr);
      if (ibuf) {
        break;
      }
    }
    if (ibuf) {
      break;
    }
  }
  if (ibuf == nullptr) {
    BKE_report(reports, RPT_ERROR, "Did not write, no Multilayer Image");
    return false;
  }

  StampData *stamp = BKE_stamp_data_from_imbuf(ibuf);
  const bool ok = image_save_exr_layers(
      reports, ima, iuser, opts, &ibuf->meta, stamp, !save_copy && r_complete, r_complete);
  BKE_stamp_data_free(stamp);

  BKE_image_release_ibuf(ima, ibuf, nullptr);
  return ok;
}

/* Render output. */

static void image_render_print_save_message(ReportList *reports,
                                            const char *filepath,
                                            int ok,
                                            int err)
{
  if (ok) {
    /* no need to report, just some helpful console info */
    CLOG_INFO_NOCHECK(&LOG_RENDER, "Saved: '%s'", filepath);
  }
  else {
    /* report on error since users will want to know what failed */
    BKE_reportf(
        reports, RPT_ERROR, "Render error (%s) cannot save: '%s'", strerror(err), filepath);
  }
}

static bool image_render_write_stamp_test(ReportList *reports,
                                          const Scene *scene,
                                          const RenderResult *rr,
                                          ImBuf *ibuf,
                                          const char *filepath,
                                          const ImageFormatData *imf,
                                          const bool stamp)
{
  bool ok;

  if (stamp) {
    /* writes the name of the individual cameras */
    ok = BKE_imbuf_write_stamp(scene, rr, ibuf, filepath, imf);
  }
  else {
    ok = BKE_imbuf_write(ibuf, filepath, imf);
  }

  image_render_print_save_message(reports, filepath, ok, errno);

  return ok;
}

bool BKE_image_render_write(ReportList *reports,
                            RenderResult *rr,
                            const Scene *scene,
                            const bool stamp,
                            const char *filepath_basis,
                            const ImageFormatData *format,
                            bool save_as_render)
{
  bool ok = true;

  if (!rr) {
    return false;
  }

  ImageFormatData image_format;
  BKE_image_format_init_for_write(&image_format, scene, format);

  if (!save_as_render) {
    BKE_color_managed_colorspace_settings_copy(&image_format.linear_colorspace_settings,
                                               &format->linear_colorspace_settings);
  }

  const bool is_mono = !RE_ResultIsMultiView(rr);
  const bool is_exr_rr = ELEM(
                             image_format.imtype, R_IMF_IMTYPE_OPENEXR, R_IMF_IMTYPE_MULTILAYER) &&
                         RE_HasFloatPixels(rr);
  const float dither = scene->r.dither_intensity;

  if (image_format.views_format == R_IMF_VIEWS_MULTIVIEW && is_exr_rr) {
    ok = BKE_image_render_write_exr(reports, rr, filepath_basis, &image_format, nullptr, nullptr);
    image_render_print_save_message(reports, filepath_basis, ok, errno);
  }

  /* mono, legacy code */
  else if (is_mono || (image_format.views_format == R_IMF_VIEWS_INDIVIDUAL)) {
    int view_id = 0;
    for (const RenderView *rv = rr->views.first(); rv; rv = rv->next, view_id++) {
      char filepath[FILE_MAX];
      if (is_mono) {
        STRNCPY(filepath, filepath_basis);
      }
      else {
        BKE_scene_multiview_view_filepath_get(&scene->r, filepath_basis, rv->name, filepath);
      }

      bool ok_view = true;

      if (is_exr_rr) {
        ok_view = BKE_image_render_write_exr(
            reports, rr, filepath, &image_format, rv->name, nullptr);
        image_render_print_save_message(reports, filepath, ok_view, errno);

        /* optional preview images for exr */
        if (ok_view && (image_format.flag & R_IMF_FLAG_PREVIEW_JPG)) {
          /* Restored after writing the preview, for the EXR of the next view. */
          const char exr_imtype = image_format.imtype;
          const eImageFormatDepth exr_depth = image_format.depth;
          image_format.imtype = R_IMF_IMTYPE_JPEG90;
          image_format.depth = R_IMF_CHAN_DEPTH_8;

          if (BLI_path_extension_check(filepath, ".exr")) {
            filepath[strlen(filepath) - 4] = 0;
          }
          BKE_image_path_ext_from_imformat_ensure(filepath, &image_format);

          ImBuf *ibuf = RE_render_result_rect_to_ibuf(rr, &image_format, dither, view_id);
          ibuf->color_mode = ImColorMode::RGB;
          IMB_colormanagement_imbuf_for_write(ibuf, save_as_render, false, &image_format);

          ok_view = image_render_write_stamp_test(
              reports, scene, rr, ibuf, filepath, &image_format, stamp);

          IMB_freeImBuf(ibuf);

          image_format.imtype = exr_imtype;
          image_format.depth = exr_depth;
        }
      }
      else {
        ImBuf *ibuf = RE_render_result_rect_to_ibuf(rr, &image_format, dither, view_id);

        IMB_colormanagement_imbuf_for_write(ibuf, save_as_render, false, &image_format);

        ok_view = image_render_write_stamp_test(
            reports, scene, rr, ibuf, filepath, &image_format, stamp);

        /* imbuf knows which rects are not part of ibuf */
        IMB_freeImBuf(ibuf);
      }

      ok &= ok_view;
    }
  }
  else { /* R_IMF_VIEWS_STEREO_3D */
    BLI_assert(image_format.views_format == R_IMF_VIEWS_STEREO_3D);

    char filepath[FILE_MAX];
    STRNCPY(filepath, filepath_basis);

    if (image_format.imtype == R_IMF_IMTYPE_MULTILAYER) {
      printf("Stereo 3D not supported for MultiLayer image: %s\n", filepath);
    }
    else {
      ImBuf *ibuf_arr[3] = {nullptr};
      const char *names[2] = {STEREO_LEFT_NAME, STEREO_RIGHT_NAME};
      int i;

      for (i = 0; i < 2; i++) {
        int view_id = BLI_findstringindex(&rr->views, names[i], offsetof(RenderView, name));
        ibuf_arr[i] = RE_render_result_rect_to_ibuf(rr, &image_format, dither, view_id);
        IMB_colormanagement_imbuf_for_write(ibuf_arr[i], save_as_render, false, &image_format);
      }

      ibuf_arr[2] = IMB_stereo3d_ImBuf(&image_format, ibuf_arr[0], ibuf_arr[1]);

      if (ibuf_arr[2]) {
        ok = image_render_write_stamp_test(
            reports, scene, rr, ibuf_arr[2], filepath, &image_format, stamp);

        /* optional preview images for exr */
        if (ok && is_exr_rr && (image_format.flag & R_IMF_FLAG_PREVIEW_JPG)) {
          image_format.imtype = R_IMF_IMTYPE_JPEG90;
          image_format.depth = R_IMF_CHAN_DEPTH_8;

          if (BLI_path_extension_check(filepath, ".exr")) {
            filepath[strlen(filepath) - 4] = 0;
          }

          BKE_image_path_ext_from_imformat_ensure(filepath, &image_format);
          ibuf_arr[2]->color_mode = ImColorMode::RGB;

          ok = image_render_write_stamp_test(
              reports, scene, rr, ibuf_arr[2], filepath, &image_format, stamp);
        }
      }
      else {
        BKE_reportf(reports, RPT_ERROR, "Failed to create stereo image buffer");
        ok = false;
      }

      /* imbuf knows which rects are not part of ibuf */
      for (i = 0; i < 3; i++) {
        if (ibuf_arr[i]) {
          IMB_freeImBuf(ibuf_arr[i]);
        }
      }
    }
  }

  BKE_image_format_free(&image_format);

  return ok;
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

}  // namespace blender
