/* SPDX-FileCopyrightText: 2006 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup render
 */

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "MEM_guardedalloc.h"

#include "BLI_hash_md5.hh"
#include "BLI_listbase.hh"
#include "BLI_memory_utils.hh"
#include "BLI_path_utils.hh"
#include "BLI_rect.hh"
#include "BLI_string.hh"
#include "BLI_string_utf8.hh"
#include "BLI_string_utils.hh"
#include "BLI_utildefines.hh"
#include "BLI_vector_set.hh"

#include "DNA_layer_types.h"
#include "DNA_userdef_types.h"

#include "BKE_appdir.hh"
#include "BKE_image.hh"
#include "BKE_image_format.hh"
#include "BKE_image_metadata.hh"
#include "BKE_image_save.hh"
#include "BKE_main.hh"
#include "BKE_report.hh"
#include "BKE_scene.hh"

#include "IMB_colormanagement.hh"
#include "IMB_imbuf.hh"
#include "IMB_imbuf_types.hh"
#include "IMB_openexr.hh"
#include "IMB_partial_update.hh"

#include "render_result.h"
#include "render_types.h"

namespace blender {

uint64_t render_result_layers_version_new()
{
  static std::atomic<uint64_t> counter = 0;
  return counter.fetch_add(1, std::memory_order_relaxed) + 1;
}

/* -------------------------------------------------------------------- */
/** \name Free
 * \{ */

static void render_result_views_free(RenderResult *rr)
{
  while (rr->views.first()) {
    RenderView *rv = rr->views.first();
    BLI_remlink(&rr->views, rv);

    IMB_freeImBuf(rv->ibuf);

    MEM_delete(rv);
  }

  rr->have_combined = false;
}

void render_result_free(RenderResult *rr)
{
  if (rr == nullptr) {
    return;
  }

  /* Only actually free when RenderResult when the render result has zero users which is its
   * default state.
   * There is no need to lock as the user-counted render results are protected by mutex at the
   * higher call stack level. */
  if (rr->user_counter > 0) {
    --rr->user_counter;
    return;
  }

  while (rr->layers.first()) {
    RenderLayer *rl = rr->layers.first();

    while (rl->passes.first()) {
      RenderPass *rpass = rl->passes.first();

      IMB_freeImBuf(rpass->ibuf);

      BLI_freelinkN(&rl->passes, rpass);
    }
    BLI_remlink(&rr->layers, rl);
    MEM_delete(rl);
  }

  render_result_views_free(rr);

  IMB_freeImBuf(rr->ibuf);

  if (rr->text) {
    MEM_delete(rr->text);
  }
  if (rr->error) {
    MEM_delete(rr->error);
  }

  BKE_stamp_data_free(rr->stamp_data);

  MEM_delete(rr);
}

void render_result_free_list(ListBaseT<RenderResult> *lb, RenderResult *rr)
{
  RenderResult *rrnext;

  for (; rr; rr = rrnext) {
    rrnext = rr->next;

    if (lb && lb->first_) {
      BLI_remlink(lb, rr);
    }

    render_result_free(rr);
  }
}

void render_result_free_gpu_texture_caches(RenderResult *rr)
{
  for (RenderLayer &rl : rr->layers) {
    for (RenderPass &rpass : rl.passes) {
      IMB_free_gpu_textures(rpass.ibuf);
    }
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Multi-View
 * \{ */

void render_result_views_shallowcopy(RenderResult *dst, RenderResult *src)
{
  if (dst == nullptr || src == nullptr) {
    return;
  }

  for (RenderView &rview : src->views) {
    RenderView *rv;

    rv = MEM_new<RenderView>("new render view");
    BLI_addtail(&dst->views, rv);

    STRNCPY_UTF8(rv->name, rview.name);

    rv->ibuf = rview.ibuf;
  }
}

void render_result_views_shallowdelete(RenderResult *rr)
{
  if (rr == nullptr) {
    return;
  }

  while (rr->views.first()) {
    RenderView *rv = rr->views.first();
    BLI_remlink(&rr->views, rv);
    MEM_delete(rv);
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name New
 * \{ */

static void assign_render_pass_ibuf_colorspace(RenderPass &render_pass)
{
  if (RE_RenderPassIsColor(&render_pass)) {
    return;
  }

  const char *data_colorspace = IMB_colormanagement_role_colorspace_name_get(COLOR_ROLE_DATA);
  IMB_colormanagement_assign_float_colorspace(render_pass.ibuf, data_colorspace);
}

static void render_layer_allocate_pass(RenderResult *rr, RenderPass *rp)
{
  if (rp->ibuf && rp->ibuf->float_data()) {
    return;
  }

  /* NOTE: In-lined manual allocation to support floating point buffers of an arbitrary number of
   * channels. */

  const size_t rectsize = size_t(rr->rectx) * rr->recty * rp->channels;
  float *buffer_data = MEM_new_array_zeroed<float>(rectsize, rp->name);

  rp->ibuf = IMB_allocImBuf(rr->rectx, rr->recty, ImBufFlags::Zero);
  rp->ibuf->color_mode = IMB_color_mode_from_channels(rp->channels, rp->chan_id);
  rp->ibuf->channels = rp->channels;
  rp->ibuf->meta = rr->meta;
  rp->ibuf->assign_float_data(buffer_data);
  assign_render_pass_ibuf_colorspace(*rp);

  if (STREQ(rp->name, RE_PASSNAME_VECTOR)) {
    /* initialize to max speed */
    for (int x = rectsize - 1; x >= 0; x--) {
      buffer_data[x] = PASS_VECTOR_MAX;
    }
  }
  else if (STREQ(rp->name, RE_PASSNAME_DEPTH)) {
    for (int x = rectsize - 1; x >= 0; x--) {
      buffer_data[x] = 1e10f;
    }
  }
  else if (STR_ELEM(rp->name, RE_PASSNAME_SHADOW, "Shadow Catcher", "Noisy Shadow Catcher")) {
    for (int x = rectsize - 1; x >= 0; x--) {
      buffer_data[x] = 1.0f;
    }
  }
}

RenderPass *render_layer_add_pass(RenderResult *rr,
                                  RenderLayer *rl,
                                  int channels,
                                  const char *name,
                                  const char *viewname,
                                  const char *chan_id,
                                  const bool allocate)
{
  const int view_id = BLI_findstringindex(&rr->views, viewname, offsetof(RenderView, name));
  RenderPass *rpass = MEM_new<RenderPass>(name);

  rpass->channels = channels;
  rpass->rectx = rl->rectx;
  rpass->recty = rl->recty;
  rpass->view_id = view_id;

  STRNCPY(rpass->name, name);
  STRNCPY(rpass->chan_id, chan_id);
  STRNCPY(rpass->view, viewname);
  RE_render_result_full_channel_name(
      rpass->fullname, nullptr, rpass->name, rpass->view, rpass->chan_id, -1);

  BLI_addtail(&rl->passes, rpass);
  rr->layers_version = render_result_layers_version_new();

  if (allocate) {
    render_layer_allocate_pass(rr, rpass);
  }
  else {
    /* The result contains non-allocated pass now, so tag it as such. */
    rr->passes_allocated = false;
  }

  return rpass;
}

RenderResult *render_result_new(Render *re,
                                const rcti *partrct,
                                const char *layername,
                                const char *viewname)
{
  RenderResult *rr;
  RenderLayer *rl;
  int rectx, recty;

  rectx = BLI_rcti_size_x(partrct);
  recty = BLI_rcti_size_y(partrct);

  if (rectx <= 0 || recty <= 0) {
    return nullptr;
  }

  rr = MEM_new<RenderResult>("new render result");
  rr->layers_version = render_result_layers_version_new();
  rr->rectx = rectx;
  rr->recty = recty;
  rr->framenr = re->r.cfra;

  BKE_scene_image_metadata_get(&re->r, &rr->meta);

  /* tilerect is relative coordinates within render disprect. do not subtract crop yet */
  rr->tilerect.xmin = partrct->xmin - re->disprect.xmin;
  rr->tilerect.xmax = partrct->xmax - re->disprect.xmin;
  rr->tilerect.ymin = partrct->ymin - re->disprect.ymin;
  rr->tilerect.ymax = partrct->ymax - re->disprect.ymin;

  rr->passes_allocated = false;

  render_result_views_new(rr, &re->r);

  /* Check render-data for amount of layers. */
  FOREACH_VIEW_LAYER_TO_RENDER_BEGIN (re, view_layer) {
    if (layername && layername[0]) {
      if (!STREQ(view_layer->name, layername)) {
        continue;
      }
    }

    rl = MEM_new<RenderLayer>("new render layer");
    BLI_addtail(&rr->layers, rl);

    STRNCPY_UTF8(rl->name, view_layer->name);
    rl->layflag = view_layer->layflag;

    rl->passflag = view_layer->passflag;

    rl->rectx = rectx;
    rl->recty = recty;

    for (RenderView &rv : rr->views) {
      const char *view = rv.name;

      if (viewname && viewname[0]) {
        if (!STREQ(view, viewname)) {
          continue;
        }
      }

      /* A render-layer should always have a "Combined" pass. */
      render_layer_add_pass(rr, rl, 4, "Combined", view, "RGBA", false);
    }
  }
  FOREACH_VIEW_LAYER_TO_RENDER_END;

  /* Preview-render doesn't do layers, so we make a default one. */
  if (rr->layers.is_empty() && !(layername && layername[0])) {
    rl = MEM_new<RenderLayer>("new render layer");
    BLI_addtail(&rr->layers, rl);

    rl->rectx = rectx;
    rl->recty = recty;

    for (RenderView &rv : rr->views) {
      const char *view = rv.name;

      if (viewname && viewname[0]) {
        if (!STREQ(view, viewname)) {
          continue;
        }
      }

      /* A render-layer should always have a "Combined" pass. */
      render_layer_add_pass(rr, rl, 4, RE_PASSNAME_COMBINED, view, "RGBA", false);
    }

    /* NOTE: this has to be in sync with `scene.cc`. */
    rl->layflag = SCE_LAY_FLAG_DEFAULT;
    rl->passflag = SCE_PASS_COMBINED;

    re->single_view_layer[0] = '\0';
  }

  return rr;
}

void render_result_passes_allocated_ensure(RenderResult *rr)
{
  if (rr == nullptr) {
    /* Happens when the result was not yet allocated for the current scene or slot configuration.
     */
    return;
  }

  for (RenderLayer &rl : rr->layers) {
    for (RenderPass &rp : rl.passes) {
      render_layer_allocate_pass(rr, &rp);
    }
  }

  rr->passes_allocated = true;
}

void render_result_clone_passes(Render *re, RenderResult *rr, const char *viewname)
{
  for (RenderLayer &rl : rr->layers) {
    RenderLayer *main_rl = RE_GetRenderLayer(re->result, rl.name);
    if (!main_rl) {
      continue;
    }

    for (RenderPass &main_rp : main_rl->passes) {
      if (viewname && viewname[0] && !STREQ(main_rp.view, viewname)) {
        continue;
      }

      /* Compare `fullname` to make sure that the view also is equal. */
      const RenderPass *rp = static_cast<const RenderPass *>(
          BLI_findstring(&rl.passes, main_rp.fullname, offsetof(RenderPass, fullname)));
      if (!rp) {
        render_layer_add_pass(
            rr, &rl, main_rp.channels, main_rp.name, main_rp.view, main_rp.chan_id, false);
      }
    }
  }
}

void RE_create_render_pass(RenderResult *rr,
                           const char *name,
                           int channels,
                           const char *chan_id,
                           const char *layername,
                           const char *viewname,
                           const bool allocate)
{
  for (RenderLayer &rl : rr->layers) {
    if (layername && layername[0] && !STREQ(rl.name, layername)) {
      continue;
    }

    for (RenderView &rv : rr->views) {
      const char *view = rv.name;

      if (viewname && viewname[0] && !STREQ(view, viewname)) {
        continue;
      }

      /* Ensure that the pass doesn't exist yet. */
      bool pass_exists = false;
      for (RenderPass &rp : rl.passes) {
        if (STREQ(rp.name, name) && STREQ(rp.view, view)) {
          pass_exists = true;
          break;
        }
      }

      if (!pass_exists) {
        render_layer_add_pass(rr, &rl, channels, name, view, chan_id, allocate);
      }
    }
  }
}

void RE_pass_set_buffer_data(RenderPass *pass, float *data)
{
  ImBuf *ibuf = RE_RenderPassEnsureImBuf(pass);

  ibuf->assign_float_data(data);
  IMB_partial_update_mark_full(ibuf);
}

void RE_render_result_full_channel_name(char *fullname,
                                        const char *layname,
                                        const char *passname,
                                        const char *viewname,
                                        const char *chan_id,
                                        const int channel)
{
  /* OpenEXR compatible full channel name. */
  const char *strings[4];
  int strings_len = 0;

  if (layname && layname[0]) {
    strings[strings_len++] = layname;
  }
  if (passname && passname[0]) {
    strings[strings_len++] = passname;
  }
  if (viewname && viewname[0]) {
    strings[strings_len++] = viewname;
  }

  char token[2];
  if (channel >= 0) {
    ARRAY_SET_ITEMS(token, chan_id[channel], '\0');
    strings[strings_len++] = token;
  }

  BLI_string_join_array_by_sep_char(
      MutableCStr(fullname, EXR_PASS_MAXNAME), '.', strings, strings_len);
}

static int passtype_from_name(const char *name)
{
  const char delim[] = {'.', '\0'};
  const char *sep, *suf;
  int len = BLI_str_partition(name, delim, &sep, &suf);

#define CHECK_PASS(NAME) \
  if (STREQLEN(name, RE_PASSNAME_##NAME, len)) { \
    return SCE_PASS_##NAME; \
  } \
  ((void)0)

  CHECK_PASS(COMBINED);
  CHECK_PASS(DEPTH);
  CHECK_PASS(VECTOR);
  CHECK_PASS(NORMAL);
  CHECK_PASS(UV);
  CHECK_PASS(EMIT);
  CHECK_PASS(SHADOW);
  CHECK_PASS(AO);
  CHECK_PASS(ENVIRONMENT);
  CHECK_PASS(INDEXOB);
  CHECK_PASS(INDEXMA);
  CHECK_PASS(MIST);
  CHECK_PASS(DIFFUSE_DIRECT);
  CHECK_PASS(DIFFUSE_INDIRECT);
  CHECK_PASS(DIFFUSE_COLOR);
  CHECK_PASS(GLOSSY_DIRECT);
  CHECK_PASS(GLOSSY_INDIRECT);
  CHECK_PASS(GLOSSY_COLOR);
  CHECK_PASS(TRANSM_DIRECT);
  CHECK_PASS(TRANSM_INDIRECT);
  CHECK_PASS(TRANSM_COLOR);
  CHECK_PASS(SUBSURFACE_DIRECT);
  CHECK_PASS(SUBSURFACE_INDIRECT);
  CHECK_PASS(SUBSURFACE_COLOR);

#undef CHECK_PASS
  return 0;
}

static void render_result_add_view(RenderResult *rr, const char *name)
{
  RenderView *rv = MEM_new<RenderView>("new render view");
  STRNCPY_UTF8(rv->name, name);

  /* For stereo drawing we need to ensure:
   * STEREO_LEFT_NAME  == STEREO_LEFT_ID and
   * STEREO_RIGHT_NAME == STEREO_RIGHT_ID */

  if (STREQ(name, STEREO_LEFT_NAME)) {
    BLI_addhead(&rr->views, rv);
  }
  else if (STREQ(name, STEREO_RIGHT_NAME)) {
    RenderView *left_rv = static_cast<RenderView *>(
        BLI_findstring(&rr->views, STEREO_LEFT_NAME, offsetof(RenderView, name)));

    if (left_rv == nullptr) {
      BLI_addhead(&rr->views, rv);
    }
    else {
      BLI_insertlinkafter(&rr->views, left_rv, rv);
    }
  }
  else {
    BLI_addtail(&rr->views, rv);
  }
}

int RE_pass_name_compare(const char *name_a, const char *name_b)
{
  const uint passtype_a = passtype_from_name(name_a);
  const uint passtype_b = passtype_from_name(name_b);

  /* Render passes with default type always go first. */
  if (passtype_b && !passtype_a) {
    return 1;
  }
  if (passtype_a && !passtype_b) {
    return -1;
  }

  if (passtype_a && passtype_b) {
    return (passtype_a > passtype_b) - (passtype_a < passtype_b);
  }
  return strncmp(name_a, name_b, EXR_PASS_MAXNAME);
}

static int order_render_passes(const void *a, const void *b)
{
  /* 1 if `a` is after `b`. */
  const RenderPass *rpa = static_cast<const RenderPass *>(a);
  const RenderPass *rpb = static_cast<const RenderPass *>(b);

  const int cmp = RE_pass_name_compare(rpa->name, rpb->name);
  if (cmp != 0) {
    return cmp > 0;
  }

  /* they have the same type */
  /* left first */
  if (STREQ(rpa->view, STEREO_LEFT_NAME)) {
    return 0;
  }
  if (STREQ(rpb->view, STEREO_LEFT_NAME)) {
    return 1;
  }

  /* right second */
  if (STREQ(rpa->view, STEREO_RIGHT_NAME)) {
    return 0;
  }
  if (STREQ(rpb->view, STEREO_RIGHT_NAME)) {
    return 1;
  }

  /* remaining in ascending id order */
  return (rpa->view_id < rpb->view_id);
}

/** The image buffer of \a rr that a pass in an EXR file is read into, if any. */
static ImBuf **render_result_exr_entry_ibuf(RenderResult *rr, const ExrPassInfo &entry)
{
  const int view_id = entry.view.is_empty() ? 0 :
                                              BLI_findstringindex(&rr->views,
                                                                  entry.view.c_str(),
                                                                  offsetof(RenderView, name));

  /* The compositing result is in the views. */
  if (entry.layer == RE_EXR_COMPOSITE_LAYER) {
    RenderView *rv = static_cast<RenderView *>(BLI_findlink(&rr->views, view_id));
    return (rv && entry.pass == RE_PASSNAME_COMBINED) ? &rv->ibuf : nullptr;
  }

  RenderLayer *rl = RE_GetRenderLayer(rr, entry.layer.c_str());
  if (rl == nullptr) {
    return nullptr;
  }
  for (RenderPass &rpass : rl->passes) {
    if (entry.pass == rpass.name && rpass.view_id == view_id) {
      return &rpass.ibuf;
    }
  }
  return nullptr;
}

static void render_result_exr_read_pass(ExrReadHandle *exrhandle, RenderResult *rr, ImBuf **ibuf)
{
  /* Find the EXR part corresponding to this image buffer pointer. */
  const Vector<ExrPassInfo> entries = IMB_exr_get_passes(exrhandle);
  int part = -1;
  if (ibuf) {
    for (const ExrPassInfo &entry : entries) {
      if (render_result_exr_entry_ibuf(rr, entry) == ibuf) {
        part = entry.part;
        break;
      }
    }
    if (part == -1) {
      return;
    }
  }

  /* Read all the passes in this part. */
  Vector<ExrPassInfo> read_entries;
  Vector<ImBuf **> read_ibufs;
  for (const ExrPassInfo &entry : entries) {
    ImBuf **entry_ibuf = render_result_exr_entry_ibuf(rr, entry);
    if (entry_ibuf == nullptr || *entry_ibuf != nullptr || (ibuf && entry.part != part)) {
      continue;
    }
    read_entries.append(entry);
    read_ibufs.append(entry_ibuf);
  }

  const char *colorspace = IMB_colormanagement_role_colorspace_name_get(COLOR_ROLE_SCENE_LINEAR);
  IMB_exr_read_passes(exrhandle, read_entries, colorspace, false);
  for (const int i : read_entries.index_range()) {
    *read_ibufs[i] = read_entries[i].ibuf;
  }
}

RenderResult *RE_ReadRenderResultEXR(const char *filepath, const bool read_pixels)
{
  ExrReadHandle *exrhandle = IMB_exr_open(filepath);
  if (exrhandle == nullptr) {
    return nullptr;
  }
  BLI_SCOPED_DEFER([&]() { IMB_exr_close(exrhandle); });

  const int2 size = IMB_exr_get_size(exrhandle);
  RenderResult *rr = MEM_new<RenderResult>(__func__);
  rr->layers_version = render_result_layers_version_new();
  rr->rectx = size.x;
  rr->recty = size.y;
  IMB_exr_get_image_metadata(exrhandle, &rr->meta);

  /* Create views. */
  VectorSet<std::string> view_names;
  for (const StringRefNull &view : IMB_exr_get_views(exrhandle)) {
    view_names.add(std::string(view));
  }
  if (view_names.is_empty()) {
    view_names.add("");
  }
  for (const std::string &name : view_names) {
    render_result_add_view(rr, name.c_str());
  }

  /* Create render layers and passes. */
  for (const ExrPassInfo &entry : IMB_exr_get_passes(exrhandle)) {
    if (entry.layer == RE_EXR_COMPOSITE_LAYER) {
      rr->have_combined |= entry.pass == RE_PASSNAME_COMBINED;
      continue;
    }

    /* Find or create render layer. */
    RenderLayer *rl = RE_GetRenderLayer(rr, entry.layer.c_str());
    if (rl == nullptr) {
      rl = MEM_new<RenderLayer>(__func__);
      BLI_addtail(&rr->layers, rl);
      BLI_strncpy(rl->name, entry.layer.c_str(), EXR_LAY_MAXNAME);
      rl->rectx = size.x;
      rl->recty = size.y;
    }

    /* Create render pass. */
    RenderPass *rpass = MEM_new<RenderPass>(__func__);
    BLI_addtail(&rl->passes, rpass);
    rpass->rectx = size.x;
    rpass->recty = size.y;
    rpass->channels = entry.channels;
    STRNCPY(rpass->chan_id, entry.chan_id.c_str());
    STRNCPY(rpass->name, entry.pass.c_str());
    STRNCPY(rpass->view, entry.view.c_str());
    rl->passflag |= passtype_from_name(rpass->name);
    RE_render_result_full_channel_name(
        rpass->fullname, nullptr, rpass->name, rpass->view, rpass->chan_id, -1);
    rpass->view_id = (rpass->view[0] != '\0') ?
                         BLI_findstringindex(&rr->views, rpass->view, offsetof(RenderView, name)) :
                         0;
  }

  /* Render result passes are sorted within a layer. */
  for (RenderLayer &rl : rr->layers) {
    BLI_listbase_sort(&rl.passes, order_render_passes);
  }

  if (read_pixels) {
    render_result_exr_read_pass(exrhandle, rr, nullptr);
  }

  return rr;
}

void RE_ReadRenderResultEXRPass(const char *filepath, RenderResult *rr, ImBuf **ibuf)
{
  ExrReadHandle *exrhandle = IMB_exr_open(filepath);
  if (exrhandle == nullptr) {
    return;
  }
  render_result_exr_read_pass(exrhandle, rr, ibuf);
  IMB_exr_close(exrhandle);
}

void render_result_view_new(RenderResult *rr, const char *viewname)
{
  RenderView *rv = MEM_new<RenderView>("new render view");
  BLI_addtail(&rr->views, rv);
  STRNCPY_UTF8(rv->name, viewname);
}

void render_result_views_new(RenderResult *rr, const RenderData *rd)
{
  /* clear previously existing views - for sequencer */
  render_result_views_free(rr);

  /* check renderdata for amount of views */
  if (rd->scemode & R_MULTIVIEW) {
    for (SceneRenderView &srv : rd->views) {
      if (BKE_scene_multiview_is_render_view_active(rd, &srv) == false) {
        continue;
      }
      render_result_view_new(rr, srv.name);
    }
  }

  /* we always need at least one view */
  if (rr->views.is_empty()) {
    render_result_view_new(rr, "");
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Merge
 * \{ */

static void do_merge_tile(
    RenderResult *rr, RenderResult *rrpart, float *target, float *tile, int pixsize)
{
  int y, tilex, tiley;
  size_t ofs, copylen;

  copylen = tilex = rrpart->rectx;
  tiley = rrpart->recty;

  ofs = (size_t(rrpart->tilerect.ymin) * rr->rectx + rrpart->tilerect.xmin);
  target += pixsize * ofs;

  copylen *= sizeof(float) * pixsize;
  tilex *= pixsize;
  ofs = pixsize * rr->rectx;

  for (y = 0; y < tiley; y++) {
    memcpy(target, tile, copylen);
    target += ofs;
    tile += tilex;
  }
}

void render_result_merge(RenderResult *rr, RenderResult *rrpart)
{
  rcti tile_region;
  BLI_rcti_init(&tile_region,
                rrpart->tilerect.xmin,
                rrpart->tilerect.xmin + rrpart->rectx,
                rrpart->tilerect.ymin,
                rrpart->tilerect.ymin + rrpart->recty);

  for (RenderLayer &rl : rr->layers) {
    RenderLayer *rlp = RE_GetRenderLayer(rrpart, rl.name);

    if (rlp) {
      /* Passes are allocated in sync. */
      for (RenderPass *rpass = rl.passes.first(), *rpassp = rlp->passes.first(); rpass && rpassp;
           rpass = rpass->next)
      {
        /* For save buffers, skip any passes that are only saved to disk. */
        if (rpass->ibuf == nullptr || rpassp->ibuf == nullptr) {
          continue;
        }
        if (rpass->ibuf->float_data() == nullptr || rpassp->ibuf->float_data() == nullptr) {
          continue;
        }
        /* Render-result have all passes, render-part only the active view's passes. */
        if (!STREQ(rpassp->fullname, rpass->fullname)) {
          continue;
        }

        do_merge_tile(rr,
                      rrpart,
                      rpass->ibuf->float_data_for_write(),
                      rpassp->ibuf->float_data_for_write(),
                      rpass->channels);

        IMB_partial_update_mark_region(rpass->ibuf, tile_region);

        /* manually get next render pass */
        rpassp = rpassp->next;
      }
    }
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Single Layer Rendering
 * \{ */

void render_result_single_layer_begin(Render *re)
{
  /* all layers except the active one get temporally pushed away */

  /* officially pushed result should be nullptr... error can happen with do_seq */
  RE_FreeRenderResult(re->pushedresult);

  re->pushedresult = re->result;
  re->result = nullptr;
}

void render_result_single_layer_end(Render *re)
{
  if (re->result == nullptr) {
    printf("pop render result error; no current result!\n");
    return;
  }

  if (!re->pushedresult) {
    return;
  }

  if (re->pushedresult->rectx == re->result->rectx && re->pushedresult->recty == re->result->recty)
  {
    /* find which layer in re->pushedresult should be replaced */
    RenderLayer *rl = re->result->layers.first();

    /* render result should be empty after this */
    BLI_remlink(&re->result->layers, rl);

    /* reconstruct render result layers */
    for (ViewLayer &view_layer : re->scene->view_layers) {
      if (STREQ(view_layer.name, re->single_view_layer)) {
        BLI_addtail(&re->result->layers, rl);
      }
      else {
        RenderLayer *rlpush = RE_GetRenderLayer(re->pushedresult, view_layer.name);
        if (rlpush) {
          BLI_remlink(&re->pushedresult->layers, rlpush);
          BLI_addtail(&re->result->layers, rlpush);
        }
      }
    }

    re->result->layers_version = render_result_layers_version_new();
  }

  RE_FreeRenderResult(re->pushedresult);
  re->pushedresult = nullptr;
}

bool render_result_exr_file_read_path(RenderResult *rr,
                                      RenderLayer *rl_single,
                                      ReportList *reports,
                                      const char *filepath)
{
  ExrReadHandle *exrhandle = IMB_exr_open(filepath);
  if (exrhandle == nullptr) {
    return false;
  }

  const int2 size = IMB_exr_get_size(exrhandle);
  const int rectx = size.x;
  const int recty = size.y;

  ListBaseT<RenderLayer> layers = (rr) ? rr->layers : ListBaseT<RenderLayer>{rl_single, rl_single};
  const int expected_rectx = (rr) ? rr->rectx : rl_single->rectx;
  const int expected_recty = (rr) ? rr->recty : rl_single->recty;

  if (rectx != expected_rectx || recty != expected_recty) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Reading render result: dimensions don't match, expected %dx%d",
                expected_rectx,
                expected_recty);
    IMB_exr_close(exrhandle);
    return true;
  }

  /* Build vector of passes to read. */
  const Vector<ExrPassInfo> file_passes = IMB_exr_get_passes(exrhandle);
  Vector<ExrPassInfo> requests;

  for (RenderLayer &rl : layers) {
    if (rl_single && rl_single != &rl) {
      continue;
    }
    for (RenderPass &rpass : rl.passes) {
      const ExrPassInfo *layer_match = nullptr;
      const ExrPassInfo *single_layer_match = nullptr;
      for (const ExrPassInfo &info : file_passes) {
        if (info.pass != rpass.name || info.view != rpass.view) {
          continue;
        }

        if (info.layer == rl.name) {
          layer_match = &info;
        }
        else if (rl_single && info.layer.is_empty()) {
          single_layer_match = &info;
        }
      }

      RE_render_result_full_channel_name(
          rpass.fullname, nullptr, rpass.name, rpass.view, rpass.chan_id, -1);

      /* Prefer with layer name included, otherwise read without layer name. */
      const ExrPassInfo *match = layer_match ? layer_match : single_layer_match;
      if (match == nullptr) {
        BKE_reportf(nullptr,
                    RPT_WARNING,
                    "Reading render result: expected pass \"%s.%s\" not found",
                    rl.name,
                    rpass.name);
        continue;
      }

      if (rpass.ibuf == nullptr) {
        BKE_reportf(nullptr,
                    RPT_WARNING,
                    "Reading render result: pass \"%s.%s\" has no buffer, skipping",
                    rl.name,
                    rpass.name);
        continue;
      }

      if (match->channels != rpass.channels) {
        /* Only a non-fatal warning, IMB_exr_read_passes will accept this
         * and leave missing channels 0. */
        BKE_reportf(nullptr,
                    RPT_WARNING,
                    "Reading render result: pass \"%s.%s\" has %d channels, expected %d",
                    rl.name,
                    rpass.name,
                    match->channels,
                    rpass.channels);
      }

      requests.append({.layer = match->layer,
                       .pass = match->pass,
                       .view = match->view,
                       .chan_id = match->chan_id,
                       .ibuf = rpass.ibuf});
    }
  }

  IMB_exr_read_passes(exrhandle, requests);
  for (const auto &request : requests) {
    IMB_partial_update_mark_full(request.ibuf);
  }
  IMB_exr_close(exrhandle);

  return true;
}

#define FILE_CACHE_MAX (FILE_MAXDIR + FILE_MAXFILE + MAX_ID_NAME + 100)

static void render_result_exr_file_cache_path(Scene *sce, const char *root, MutableCStr r_path)
{
  char filename_full[FILE_MAXFILE + MAX_ID_NAME + 100];
  char filename[FILE_MAXFILE];
  char dirname[FILE_MAXDIR];
  char path_digest[16] = {0};
  char path_hexdigest[33];

  /* If root is relative, use either current .blend file dir, or temp one if not saved. */
  const char *blendfile_path = BKE_main_blendfile_path_from_global();
  if (blendfile_path[0] != '\0') {
    BLI_path_split_dir_file(blendfile_path, dirname, filename);
    BLI_path_extension_strip(filename); /* Strip `.blend`. */
    BLI_hash_md5_buffer(blendfile_path, strlen(blendfile_path), path_digest);
  }
  else {
    STRNCPY(dirname, BKE_tempdir_base());
    STRNCPY(filename, "UNSAVED");
  }
  BLI_hash_md5_to_hexdigest(path_digest, path_hexdigest);

  /* Default to *non-volatile* temp dir. */
  char root_buf[FILE_MAX];
  if (*root == '\0') {
    root = BKE_tempdir_base();
  }
  else if (BLI_path_is_rel(root)) {
    STRNCPY(root_buf, root);
    BLI_path_abs(root_buf, dirname);
    root = root_buf;
  }

  /* FIXME: MAX_ID_NAME & FILE_MAXFILE
   *
   * If #filename is already long (it is initialized from the blend-file name itself), adding the
   * scene name can cause the file name to be truncated.
   */
  SNPRINTF(filename_full, "cached_RR_%s_%s_%s.exr", filename, sce->id.name + 2, path_hexdigest);

  BLI_path_join(r_path, root, filename_full);
}

void render_result_exr_file_cache_write(Render *re)
{
  RenderResult *rr = re->result;
  char str[FILE_CACHE_MAX];
  const char *root = U.render_cachedir;

  render_result_passes_allocated_ensure(rr);

  render_result_exr_file_cache_path(re->scene, root, str);
  printf("Caching exr file, %dx%d, %s\n", rr->rectx, rr->recty, str);

  BKE_image_render_write_exr(nullptr, rr, str, nullptr, nullptr, nullptr);
}

bool render_result_exr_file_cache_read(Render *re)
{
  /* File path to cache. */
  char filepath[FILE_CACHE_MAX] = "";
  const char *root = U.render_cachedir;
  render_result_exr_file_cache_path(re->scene, root, filepath);

  printf("read exr cache file: %s\n", filepath);

  RenderResult *rr = RE_ReadRenderResultEXR(filepath);
  if (rr == nullptr) {
    printf("cannot read: %s\n", filepath);
    return false;
  }

  RE_FreeRenderResult(re->result);
  re->result = rr;

  return true;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Combined Pixel Rect
 * \{ */

ImBuf *RE_render_result_rect_to_ibuf(RenderResult *rr,
                                     const ImageFormatData *imf,
                                     const float dither,
                                     const int view_id)
{
  ImBuf *ibuf = IMB_allocImBuf(rr->rectx, rr->recty, ImBufFlags::Zero);
  ibuf->color_mode = imf->color_mode;
  RenderView *rv = RE_RenderViewGetById(rr, view_id);

  /* if not exists, BKE_imbuf_write makes one */
  if (rv->ibuf) {
    ibuf->byte_buffer = rv->ibuf->byte_buffer;
    ibuf->float_buffer = rv->ibuf->float_buffer;
    ibuf->channels = rv->ibuf->channels;
  }

  IMB_colormanagement_assign_float_colorspace(
      ibuf, IMB_colormanagement_role_colorspace_name_get(COLOR_ROLE_SCENE_LINEAR));

  /* float factor for random dither, imbuf takes care of it */
  ibuf->dither = dither;

  ibuf->meta = rr->meta;

  /* prepare to gamma correct to sRGB color space
   * note that sequence editor can generate 8bpc render buffers
   */
  if (ibuf->byte_data()) {
    if (BKE_imtype_valid_depths(imf->imtype) &
        (R_IMF_CHAN_DEPTH_12 | R_IMF_CHAN_DEPTH_16 | R_IMF_CHAN_DEPTH_32))
    {
      if (imf->depth == R_IMF_CHAN_DEPTH_8) {
        ibuf->float_buffer = {};
      }
      else {
        IMB_float_from_byte(ibuf);
      }
    }
    else {
      ibuf->float_buffer = {};
    }
  }

  /* Color -> gray-scale, in scene linear space before the view transform is applied.
   * Otherwise writers compute luminance from display values. */
  /* editing directly would alter the render view */
  if (ELEM(imf->color_mode, ImColorMode::BW, ImColorMode::BW_A) &&
      imf->imtype != R_IMF_IMTYPE_MULTILAYER &&
      !(ibuf->float_data() && !ibuf->byte_data() && ibuf->channels == 1))
  {
    ImBuf *ibuf_bw = IMB_dupImBuf(ibuf);
    IMB_color_to_bw(ibuf_bw);
    IMB_freeImBuf(ibuf);
    ibuf = ibuf_bw;
  }

  return ibuf;
}

void RE_render_result_rect_from_ibuf(RenderResult *rr, const ImBuf *ibuf, const int view_id)
{
  RenderView *rv = RE_RenderViewGetById(rr, view_id);

  ImBuf *rv_ibuf = RE_RenderViewEnsureImBuf(rr, rv);

  if (ibuf->float_data()) {
    rr->have_combined = true;

    rv_ibuf->float_buffer = ibuf->float_buffer;

    /* TSK! Since sequence render doesn't free the *rr render result, the old rect32
     * can hang around when sequence render has rendered a 32 bits one before */
    IMB_free_byte_pixels(rv_ibuf);
  }
  else if (ibuf->byte_data()) {
    rr->have_combined = true;

    rv_ibuf->byte_buffer = ibuf->byte_buffer;

    /* Same things as above, old rectf can hang around from previous render. */
    IMB_free_float_pixels(rv_ibuf);
  }

  IMB_partial_update_mark_full(rv_ibuf);
}

void render_result_rect_fill_zero(RenderResult *rr, const int view_id)
{
  RenderView *rv = RE_RenderViewGetById(rr, view_id);

  ImBuf *ibuf = RE_RenderViewEnsureImBuf(rr, rv);

  if (!ibuf->float_data() && !ibuf->byte_data()) {
    ibuf->assign_byte_data(
        MEM_new_array_zeroed<uint8_t>(4 * size_t(rr->rectx) * size_t(rr->recty), __func__));
    IMB_partial_update_mark_full(ibuf);
    return;
  }

  if (ibuf->float_data()) {
    memset(ibuf->float_data_for_write(), 0, sizeof(float[4]) * rr->rectx * rr->recty);
  }

  if (ibuf->byte_data()) {
    memset(ibuf->byte_data_for_write(), 0, 4 * rr->rectx * rr->recty);
  }

  IMB_partial_update_mark_full(ibuf);
}

void render_result_rect_get_pixels(RenderResult *rr,
                                   uint8_t *rect,
                                   int rectx,
                                   int recty,
                                   const ColorManagedViewSettings *view_settings,
                                   const ColorManagedDisplaySettings *display_settings,
                                   const int view_id)
{
  const RenderView *rv = RE_RenderViewGetById(rr, view_id);
  if (const ImBuf *ibuf = rv ? rv->ibuf : nullptr) {
    if (ibuf->byte_data()) {
      memcpy(rect, ibuf->byte_data(), sizeof(int) * rr->rectx * rr->recty);
      return;
    }
    if (ibuf->float_data()) {
      IMB_colormanagement_scene_linear_to_display_buffer(
          rect, ibuf->float_data(), rr->rectx, rr->recty, view_settings, display_settings);
      return;
    }
  }

  /* Fill with black as a fallback. */
  memset(rect, 0, sizeof(int) * rectx * recty);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Multi-View Functions
 * \{ */

bool RE_HasFloatPixels(const RenderResult *result)
{
  for (const RenderView &rview : result->views) {
    ImBuf *ibuf = rview.ibuf;
    if (!ibuf) {
      continue;
    }
    if (ibuf->byte_data() && !ibuf->float_data()) {
      return false;
    }
  }

  return true;
}

bool RE_RenderResult_is_stereo(const RenderResult *result)
{
  if (!BLI_findstring(&result->views, STEREO_LEFT_NAME, offsetof(RenderView, name))) {
    return false;
  }

  if (!BLI_findstring(&result->views, STEREO_RIGHT_NAME, offsetof(RenderView, name))) {
    return false;
  }

  return true;
}

RenderView *RE_RenderViewGetById(RenderResult *rr, const int view_id)
{
  RenderView *rv = static_cast<RenderView *>(BLI_findlink(&rr->views, view_id));
  BLI_assert(rr->views.first());
  return rv ? rv : rr->views.first();
}

RenderView *RE_RenderViewGetByName(RenderResult *rr, const char *viewname)
{
  RenderView *rv = static_cast<RenderView *>(
      BLI_findstring(&rr->views, viewname, offsetof(RenderView, name)));
  BLI_assert(rr->views.first());
  return rv ? rv : rr->views.first();
}

static RenderPass *duplicate_render_pass(RenderPass *rpass)
{
  RenderPass *new_rpass = MEM_new<RenderPass>("new render pass", *rpass);
  new_rpass->next = new_rpass->prev = nullptr;

  new_rpass->ibuf = IMB_dupImBuf(rpass->ibuf);

  return new_rpass;
}

static RenderLayer *duplicate_render_layer(RenderLayer *rl)
{
  RenderLayer *new_rl = MEM_new<RenderLayer>("new render layer", *rl);
  new_rl->next = new_rl->prev = nullptr;
  new_rl->passes.first_ = new_rl->passes.last_ = nullptr;
  for (RenderPass &rpass : rl->passes) {
    RenderPass *new_rpass = duplicate_render_pass(&rpass);
    BLI_addtail(&new_rl->passes, new_rpass);
  }
  return new_rl;
}

static RenderView *duplicate_render_view(RenderView *rview)
{
  RenderView *new_rview = MEM_new<RenderView>("new render view", *rview);

  new_rview->ibuf = IMB_dupImBuf(rview->ibuf);

  return new_rview;
}

RenderResult *RE_DuplicateRenderResult(RenderResult *rr)
{
  RenderResult *new_rr = MEM_new<RenderResult>("new duplicated render result", *rr);
  new_rr->next = new_rr->prev = nullptr;
  new_rr->user_counter = 0;
  new_rr->text = rr->text ? BLI_strdup(rr->text) : nullptr;
  new_rr->error = rr->error ? BLI_strdup(rr->error) : nullptr;
  new_rr->layers.first_ = new_rr->layers.last_ = nullptr;
  new_rr->views.first_ = new_rr->views.last_ = nullptr;
  for (RenderLayer &rl : rr->layers) {
    RenderLayer *new_rl = duplicate_render_layer(&rl);
    BLI_addtail(&new_rr->layers, new_rl);
  }
  for (RenderView &rview : rr->views) {
    RenderView *new_rview = duplicate_render_view(&rview);
    BLI_addtail(&new_rr->views, new_rview);
  }

  new_rr->ibuf = IMB_dupImBuf(rr->ibuf);

  new_rr->stamp_data = BKE_stamp_data_copy(new_rr->stamp_data);

  new_rr->meta = rr->meta;

  return new_rr;
}

ImBuf *RE_RenderPassEnsureImBuf(RenderPass *render_pass)
{
  if (!render_pass->ibuf) {
    render_pass->ibuf = IMB_allocImBuf(render_pass->rectx, render_pass->recty, ImBufFlags::Zero);
    render_pass->ibuf->color_mode = IMB_color_mode_from_channels(render_pass->channels,
                                                                 render_pass->chan_id);
    render_pass->ibuf->channels = render_pass->channels;
    assign_render_pass_ibuf_colorspace(*render_pass);
  }

  return render_pass->ibuf;
}

ImBuf *RE_RenderViewEnsureImBuf(const RenderResult *render_result, RenderView *render_view)
{
  if (!render_view->ibuf) {
    render_view->ibuf = IMB_allocImBuf(
        render_result->rectx, render_result->recty, ImBufFlags::Zero);
  }

  return render_view->ibuf;
}

bool RE_RenderPassIsColor(const RenderPass *render_pass)
{
  return IMB_chan_id_is_color(render_pass->chan_id);
}

/** \} */

}  // namespace blender
