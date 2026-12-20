/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 *
 * Multi-view and stereo images.
 */

#include <atomic>
#include <string>

#include "MEM_guardedalloc.h"

#include "BLI_fileops.hh"
#include "BLI_listbase.hh"
#include "BLI_path_utils.hh"
#include "BLI_string.hh"
#include "BLI_string_utf8.hh"
#include "BLI_threads.hh"

#include "DNA_image_types.h"
#include "DNA_scene_types.h"

#include "BKE_image.hh"
#include "BKE_image_pack.hh"
#include "BKE_main.hh"
#include "BKE_scene.hh"

#include "IMB_openexr.hh"

#include "RE_pipeline.h"

#include "image_intern.hh"

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Views
 * \{ */

void BKE_image_free_views(Image *image)
{
  image->views.free_no_destruct();
}

static void image_viewer_create_views(const RenderData *rd, Image *ima)
{
  if ((rd->scemode & R_MULTIVIEW) == 0) {
    image_view_add(ima, "", "");
  }
  else {
    for (SceneRenderView &srv : rd->views) {
      if (BKE_scene_multiview_is_render_view_active(rd, &srv) == false) {
        continue;
      }
      image_view_add(ima, srv.name, "");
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

    image_cache_free(ima);
    BKE_image_free_views(ima);

    /* add new views */
    image_viewer_create_views(rd, ima);
  }

  BLI_thread_unlock(LOCK_DRAW_IMAGE);
}

int image_user_view_index(const Image *ima, const ImageUser *iuser)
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

ImageView *BKE_image_user_view(const Image *ima, const ImageUser *iuser)
{
  return static_cast<ImageView *>(BLI_findlink(&ima->views, image_user_view_index(ima, iuser)));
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

void image_views_init_multilayer(Image *ima, const Span<StringRefNull> view_names)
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

void image_views_init_multilayer(Image *ima, const RenderResult *rr)
{
  Vector<StringRefNull> view_names;
  if (rr) {
    for (const RenderView &rv : rr->views) {
      view_names.append(rv.name);
    }
  }
  image_views_init_multilayer(ima, view_names);
}

void image_view_add(Image *ima, const char *viewname, const char *filepath)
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
Vector<StringRefNull> image_views_exr_names(ExrReadHandle *handle)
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
 * \return the number of files will vary according to the stereo format.
 */
int image_views_num_files(Image *ima)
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

bool image_views_in_individual_files(const Image *ima)
{
  return (ima->flag & IMA_USE_VIEWS) && ima->views_format == R_IMF_VIEWS_INDIVIDUAL &&
         BKE_image_is_multiview(ima) && ima->views.first()->filepath[0] != '\0';
}

int image_view_effective(Image *ima, const ImageUser *iuser)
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
      image_view_add(ima, name.c_str(), filepath_view);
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

void image_views_update_format(Image *ima)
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
      image_view_add(ima, names[i], ima->filepath);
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
    image_views_update_format(ima);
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

}  // namespace blender
