/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 *
 * Render result and compositor viewer images of scenes, and their display in the Render Viewer.
 */

#include "MEM_guardedalloc.h"

#include "BLI_listbase.hh"
#include "BLI_string.hh"
#include "BLI_threads.hh"

#include "DNA_image_types.h"
#include "DNA_scene_types.h"
#include "DNA_space_types.h"
#include "DNA_windowmanager_types.h"

#include "BKE_compositor.hh"
#include "BKE_global.hh"
#include "BKE_image.hh"
#include "BKE_image_render.hh"
#include "BKE_lib_id.hh"
#include "BKE_main.hh"
#include "BKE_render_slots.hh"
#include "BKE_scene.hh"
#include "BKE_scene_runtime.hh"
#include "BKE_wm_runtime.hh"

#include "IMB_imbuf.hh"
#include "IMB_imbuf_types.hh"

#include "RE_pipeline.h"

#include "image_intern.hh"

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Render Images
 * \{ */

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

bool BKE_image_space_shows_render_snapshot(const SpaceImage *sima)
{
  const Scene *scene = sima->iuser_scene;
  if (!(sima->flag & SI_RENDER_VIEWER) || scene == nullptr) {
    return false;
  }
  const int slot = BKE_render_slot_active_index(scene);
  return !BKE_render_slot_active_in_renderer(scene) && !BKE_render_slot_is_animation(scene, slot);
}

bool BKE_image_space_shows_viewer(const SpaceImage *sima)
{
  if (!(sima->flag & SI_RENDER_VIEWER) || sima->iuser_scene == nullptr ||
      BKE_image_space_render_stage(sima) != IMA_RENDER_STAGE_COMPOSITOR)
  {
    return false;
  }

  /* Viewers are composited from the last render slot. */
  if (!BKE_render_slot_active_in_renderer(sima->iuser_scene)) {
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

static bool image_render_output_is_display_referred(const Image *image, const ImageUser *iuser)
{
  if (image->type != IMA_TYPE_R_RESULT) {
    return false;
  }
  Scene *scene = BKE_image_owner_scene(image);
  if (scene == nullptr ||
      BKE_render_slot_source(scene, BKE_render_slot_active_index(scene), scene->r.cfra, iuser) !=
          RenderSlotSource::OutputFile)
  {
    return false;
  }

  const std::optional<RenderOutputFile> file = render_slots_output_file(
      scene, scene->r.cfra, iuser->view);
  return file && !file->is_scene_linear;
}

bool BKE_image_view_as_render(const Image *image, const ImageUser *iuser)
{
  return (image->flag & IMA_VIEW_AS_RENDER) &&
         !image_render_output_is_display_referred(image, iuser);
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
  BKE_image_free_data(ima);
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
    if (Image *ima = render_slots_output_image_get(&scene)) {
      fn(*ima);
    }
  }
}

RenderResult *BKE_image_acquire_render_result(Image *ima, const bool read_pixels)
{
  Scene *scene = BKE_image_owner_scene(ima);

  std::scoped_lock lock(ima->runtime->cache_mutex);

  RenderResult *rr = nullptr;

  /* Only render results still use a RenderResult, loaded multi-layer EXR files keep their
   * layers in #Image.layers. */
  if (scene && ima->type == IMA_TYPE_R_RESULT) {
    const int slot = BKE_render_slot_active_index(scene);
    if (BKE_render_slot_is_animation(scene, slot)) {
      /* No render result, views are synced from the output files instead. */
      return nullptr;
    }
    if (BKE_render_slot_active_in_renderer(scene)) {
      rr = RE_AcquireResultRead(RE_GetSceneRender(scene));
    }
    else if (RenderSlot *render_slot = BKE_render_slot_get(scene, slot)) {
      if (read_pixels) {
        BKE_render_slot_ensure_pass_buffer(scene, slot, nullptr);
      }
      rr = render_slot->render;
    }

    /* set proper views */
    image_views_init_multilayer(ima, rr);
  }

  if (rr) {
    RE_ReferenceRenderResult(rr);
  }

  return rr;
}

void BKE_image_release_render_result(Image *ima, RenderResult *render_result)
{
  Scene *scene = BKE_image_owner_scene(ima);

  if (render_result) {
    /* Decrement user counter, and free if nobody else holds a reference to the result. */
    std::scoped_lock lock(ima->runtime->cache_mutex);
    RE_FreeRenderResult(render_result);
  }

  if (scene && ima->type == IMA_TYPE_R_RESULT) {
    if (BKE_render_slot_active_in_renderer(scene)) {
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

/** Runtime image datablock to read the animation output \a file through. */
static Image *render_output_image_ensure(Scene *scene, const RenderOutputFile &file)
{
  const eImageSource source = file.is_movie ? IMA_SRC_MOVIE : IMA_SRC_SEQUENCE;
  Image *ima = render_slots_output_image_get(scene);
  if (ima == nullptr || ima->source != source || ima->filepath != file.image_filepath) {
    ima = image_scene_runtime_create(scene, "Render Output", IMA_TYPE_IMAGE);
    ima->source = source;
    ima->flag &= ~IMA_VIEW_AS_RENDER;
    STRNCPY(ima->filepath, file.image_filepath.c_str());
    ima->alpha_mode = BKE_image_alpha_mode_from_extension_ex(ima->filepath);
    render_slots_output_image_set(scene, ima);
  }
  return ima;
}

/** Layers of multi-layer EXR animation output files. */
static ListBaseT<ImageLayer> image_render_output_layers(Scene *scene)
{
  ListBaseT<ImageLayer> layers = {nullptr, nullptr};
  const std::optional<RenderOutputFile> file = render_slots_output_file(scene, scene->r.cfra, 0);
  if (!file || !file->is_multilayer) {
    return layers;
  }

  Image *output_ima = render_output_image_ensure(scene, *file);
  ImageUser iuser;
  BKE_image_user_default(&iuser);
  iuser.framenr = file->image_frame;
  for (const ImageLayer &src_layer : BKE_image_ensure_layers(output_ima, &iuser)) {
    if (STREQ(src_layer.name, RE_EXR_COMPOSITE_LAYER)) {
      continue;
    }
    ImageLayer *layer = MEM_new<ImageLayer>(__func__);
    STRNCPY(layer->name, src_layer.name);
    BLI_duplicatelist(&layer->passes, &src_layer.passes);
    BLI_addtail(&layers, layer);
  }
  return layers;
}

/** Sync #Image.layers and #Image.views from animation output files. */
static void image_render_sync_output_layers(Image *ima, Scene *scene)
{
  /* Output files are only read on the main thread, other threads use the synced layers. */
  if (!BLI_thread_is_main()) {
    return;
  }

  ListBaseT<ImageLayer> layers = image_render_output_layers(scene);
  std::scoped_lock lock(ima->runtime->cache_mutex);
  if (image_layers_equal(layers, ima->layers)) {
    image_layers_free(&layers);
  }
  else {
    image_layers_replace(ima, std::move(layers));
  }
  image_views_init_multilayer(ima, render_slots_output_view_names(scene));

  /* Not a render result version, to sync again when switching to another slot. */
  ima->runtime->layers.render_result_layers_version.store(UINT64_MAX, std::memory_order_release);
}

/** Sync #Image.layers from a #RenderResult, or animation output files. */
void image_render_sync_layers(Image *ima)
{
  if (ima->type != IMA_TYPE_R_RESULT) {
    return;
  }

  Scene *scene = BKE_image_owner_scene(ima);
  if (scene && BKE_render_slot_is_animation(scene, BKE_render_slot_active_index(scene))) {
    image_render_sync_output_layers(ima, scene);
    return;
  }

  /* Copy the layers when the render result version changed. It's unique over
   * all render results, so this also detects switching render slots. */
  std::atomic<uint64_t> &synced_version = ima->runtime->layers.render_result_layers_version;
  RenderResult *rr = BKE_image_acquire_render_result(ima);
  const uint64_t version = rr ? rr->layers_version : 0;
  const bool changed = synced_version.load(std::memory_order_acquire) != version;
  ListBaseT<ImageLayer> layers = {nullptr, nullptr};
  if (changed && rr != nullptr) {
    layers = image_copy_render_layers(rr);
  }
  BKE_image_release_render_result(ima, rr);

  if (!changed) {
    return;
  }

  /* Other threads read the layers while holding the lock, when acquiring buffers. Lock only
   * after releasing the render result, as they acquire it while holding the lock. */
  std::scoped_lock lock(ima->runtime->cache_mutex);

  /* Another thread synced while we were building the layers list. */
  if (synced_version.load(std::memory_order_relaxed) == version) {
    image_layers_free(&layers);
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
  image_layers_free_old(ima);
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

/* Runtime image and its image user to read animation output at the given frame and view. */
static Image *render_output_image_user(Scene *scene,
                                       const int frame,
                                       const int view,
                                       const Image *render_ima,
                                       const ImageUser *render_iuser,
                                       ImageUser &r_iuser)
{
  const std::optional<RenderOutputFile> file = render_slots_output_file(scene, frame, view);
  if (!file) {
    return nullptr;
  }

  Image *ima = render_output_image_ensure(scene, *file);
  r_iuser = *render_iuser;
  r_iuser.framenr = file->image_frame;
  r_iuser.view = view;
  r_iuser.layer = 0;
  r_iuser.pass = 0;

  if (file->is_multilayer) {
    /* Find compositing output or layer for multi-layer display. */
    const bool show_layers = BKE_image_user_render_stage(render_ima, render_iuser) ==
                             IMA_RENDER_STAGE_LAYERS;
    const ImageLayer *layer = show_layers ? image_user_find_layer(render_ima, render_iuser) :
                                            nullptr;
    STRNCPY(r_iuser.layer_name, layer ? layer->name : RE_EXR_COMPOSITE_LAYER);
  }

  return ima;
}

/* Acquire image buffer for animation output at the given frame and view. */
static ImBuf *render_output_acquire(Scene *scene,
                                    const int frame,
                                    const int view,
                                    const Image *render_ima,
                                    const ImageUser *render_iuser)
{
  ImageUser iuser;
  Image *ima = render_output_image_user(scene, frame, view, render_ima, render_iuser, iuser);
  return ima ? BKE_image_acquire_ibuf(ima, &iuser, nullptr) : nullptr;
}

Image *image_render_output_image_user(Image *ima, const ImageUser *iuser, ImageUser &r_iuser)
{
  if (ima->type != IMA_TYPE_R_RESULT || iuser == nullptr) {
    return nullptr;
  }
  Scene *scene = BKE_image_owner_scene(ima);
  if (scene == nullptr) {
    return nullptr;
  }

  const int frame = scene->r.cfra;
  if (BKE_render_slot_source(scene, BKE_render_slot_active_index(scene), frame, iuser) !=
      RenderSlotSource::OutputFile)
  {
    return nullptr;
  }
  return render_output_image_user(
      scene, frame, image_user_view_index(ima, iuser), ima, iuser, r_iuser);
}

/* showing RGBA result itself (from compo/sequence) or
 * like exr, using layers etc */
/* always returns a single ibuf, also during render progress */
ImBuf *image_render_get_ibuf(Image *ima, ImageUser *iuser, void **r_lock, bool &r_is_output_frame)
{
  RenderView *rv;
  ImBuf *pass_ibuf = nullptr;
  float dither;

  Scene *scene = BKE_image_owner_scene(ima);
  if (!(iuser && scene)) {
    return nullptr;
  }

  /* if we the caller is not going to release the lock, don't give the image */
  if (!r_lock) {
    return nullptr;
  }

  const int frame = scene->r.cfra;
  const int slot_index = BKE_render_slot_active_index(scene);
  const bool from_render = BKE_render_slot_active_in_renderer(scene);

  Render *re = RE_GetSceneRender(scene);

  const int actview = image_user_view_index(ima, iuser);

  switch (BKE_render_slot_source(scene, slot_index, frame, iuser)) {
    case RenderSlotSource::OutputFile:
      r_is_output_frame = true;
      return render_output_acquire(scene, frame, actview, ima, iuser);
    case RenderSlotSource::None:
      return nullptr;
    case RenderSlotSource::Result:
      break;
  }

  RenderResult rres{};
  RenderSlot *slot;
  if (from_render) {
    RE_AcquireResultImage(re, &rres, actview);
  }
  else if ((slot = BKE_render_slot_get(scene, slot_index)) && slot->render) {
    rres = *(slot->render);
  }

  /* Pixels of cached render slots are read on demand. */
  auto read_pixels = [&](ImBuf *&ibuf) {
    if (!from_render && ibuf == nullptr) {
      BKE_render_slot_ensure_pass_buffer(scene, slot_index, &ibuf);
    }
    return ibuf;
  };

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
    if (rv) {
      pass_ibuf = read_pixels(rv->ibuf);
    }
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
    pass_ibuf = (rpass) ? read_pixels(rpass->ibuf) : nullptr;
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
      pass_ibuf = read_pixels(rpass->ibuf);
      if (!STREQ(rpass->name, RE_PASSNAME_COMBINED)) {
        dither = 0.0f; /* don't dither passes */
      }
    }
  }
  else if (rv) {
    /* Without render layers, for example a viewport render, show the view. */
    pass_ibuf = read_pixels(rv->ibuf);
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
    image_cache_put(ima, ImageCacheKey{}, empty_ibuf);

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
    pass_ibuf = image_cache_get(ima, ImageCacheKey{}, nullptr);

    /* Assign the current render resolution to the image buffer.
     * The actual storage is still empty. The intended use is to merely communicate the actual
     * render resolution prior to render border is "un-cropped". */
    pass_ibuf->x = rres.rectx;
    pass_ibuf->y = rres.recty;
  }

  return pass_ibuf;
}

/** \} */

}  // namespace blender
