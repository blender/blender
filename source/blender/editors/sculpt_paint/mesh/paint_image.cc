/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edsculpt
 * \brief Functions to paint images in 2D and 3D.
 */

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "DNA_space_types.h"
#include "MEM_guardedalloc.h"

#include "BLI_listbase.hh"
#include "BLI_math_color_c.hh"
#include "BLI_math_matrix.hh"
#include "BLI_math_vector.hh"
#include "BLI_rand.hh"
#include "BLI_string.hh"
#include "BLI_utildefines.hh"

#include "IMB_imbuf.hh"
#include "IMB_imbuf_types.hh"
#include "IMB_partial_update.hh"

#include "DNA_brush_types.h"
#include "DNA_material_types.h"
#include "DNA_mesh_types.h"
#include "DNA_node_types.h"
#include "DNA_object_types.h"
#include "DNA_scene_types.h"

#include "BKE_brush.hh"
#include "BKE_bvh.hh"
#include "BKE_colorband.hh"
#include "BKE_context.hh"
#include "BKE_image.hh"
#include "BKE_image_gpu.hh"
#include "BKE_library.hh"
#include "BKE_main.hh"
#include "BKE_material.hh"
#include "BKE_mesh.hh"
#include "BKE_node_runtime.hh"
#include "BKE_object.hh"
#include "BKE_object_types.hh"
#include "BKE_paint.hh"
#include "BKE_paint_types.hh"
#include "BKE_scene.hh"

#include "NOD_texture.h"

#include "DEG_depsgraph.hh"
#include "DEG_depsgraph_query.hh"

#include "UI_view2d.hh"

#include "ED_grease_pencil.hh"
#include "ED_image.hh"
#include "ED_object.hh"
#include "ED_paint.hh"
#include "ED_screen.hh"
#include "ED_view3d.hh"

#include "WM_api.hh"
#include "WM_message.hh"
#include "WM_toolsystem.hh"
#include "WM_types.hh"

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "IMB_colormanagement.hh"

#include "mesh_paint.hh"

#include "../paint_intern.hh"

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Image Paint Tile Utilities (Partial Update)
 * \{ */

/**
 * This is a static resource for non-global access.
 * Maybe it should be exposed as part of the paint operation,
 * but for now just give a public interface.
 */
static ImagePaintPartialRedraw imapaintpartial = {{0}};

ImagePaintPartialRedraw *get_imapaintpartial()
{
  return &imapaintpartial;
}

void set_imapaintpartial(ImagePaintPartialRedraw *ippr)
{
  imapaintpartial = *ippr;
}

/* Image paint Partial Redraw & Dirty Region. */

void ED_imapaint_clear_partial_redraw()
{
  BLI_rcti_init_minmax(&imapaintpartial.dirty_region);
}

void imapaint_region_tiles(
    ImBuf *ibuf, int x, int y, int w, int h, int *tx, int *ty, int *tw, int *th)
{
  int srcx = 0, srcy = 0;

  IMB_rectclip(ibuf, nullptr, &x, &y, &srcx, &srcy, &w, &h);

  *tw = ((x + w - 1) >> ED_IMAGE_UNDO_TILE_BITS);
  *th = ((y + h - 1) >> ED_IMAGE_UNDO_TILE_BITS);
  *tx = (x >> ED_IMAGE_UNDO_TILE_BITS);
  *ty = (y >> ED_IMAGE_UNDO_TILE_BITS);
}

void ED_imapaint_dirty_region(
    Image *ima, ImBuf *ibuf, ImageUser *iuser, int x, int y, int w, int h)
{
  int tilex, tiley, tilew, tileh, tx, ty;
  int srcx = 0, srcy = 0;

  IMB_rectclip(ibuf, nullptr, &x, &y, &srcx, &srcy, &w, &h);

  if (w == 0 || h == 0) {
    return;
  }

  rcti rect_to_merge;
  BLI_rcti_init(&rect_to_merge, x, x + w, y, y + h);
  BLI_rcti_do_minmax_rcti(&imapaintpartial.dirty_region, &rect_to_merge);

  imapaint_region_tiles(ibuf, x, y, w, h, &tilex, &tiley, &tilew, &tileh);

  PaintTileMap *undo_tiles = ED_image_paint_tile_map_get();

  for (ty = tiley; ty <= tileh; ty++) {
    for (tx = tilex; tx <= tilew; tx++) {
      ED_image_paint_tile_push(undo_tiles, ima, ibuf, iuser, tx, ty, nullptr, nullptr);
    }
  }

  IMB_mark_dirty(ibuf);
}

void imapaint_image_update(ImBuf *ibuf)
{
  if (ibuf == nullptr || BLI_rcti_is_empty(&imapaintpartial.dirty_region)) {
    return;
  }

  /* When buffer is partial updated the planes should be set to a larger value than 8. This will
   * make sure that partial updating is working but uses more GPU memory as the gpu texture will
   * have 4 channels. When so the whole texture needs to be re-uploaded to the GPU using the new
   * texture format. */
  if (ELEM(ibuf->color_mode, ImColorMode::BW, ImColorMode::BW_A)) {
    ibuf->color_mode = ImColorMode::RGBA;
    IMB_partial_update_mark_full(ibuf);
    return;
  }

  IMB_partial_update_mark_region(ibuf, imapaintpartial.dirty_region);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Image Paint Blur
 * \{ */

BlurKernel *paint_new_blur_kernel(Brush *br, bool proj)
{
  int i, j;
  BlurKernel *kernel = MEM_new<BlurKernel>("BlurKernel");

  float radius;
  int side;
  eBlurKernelType type = static_cast<eBlurKernelType>(br->blur_mode);

  if (proj) {
    radius = 0.5f;

    side = kernel->side = 2;
    kernel->side_squared = kernel->side * kernel->side;
    kernel->wdata = MEM_new_array_uninitialized<float>(kernel->side_squared, "blur kernel data");
    kernel->pixel_len = radius;
  }
  else {
    if (br->blur_kernel_radius <= 0) {
      br->blur_kernel_radius = 1;
    }

    radius = br->blur_kernel_radius;

    side = kernel->side = radius * 2 + 1;
    kernel->side_squared = kernel->side * kernel->side;
    kernel->wdata = MEM_new_array_uninitialized<float>(kernel->side_squared, "blur kernel data");
    kernel->pixel_len = br->blur_kernel_radius;
  }

  switch (type) {
    case KERNEL_BOX:
      for (i = 0; i < kernel->side_squared; i++) {
        kernel->wdata[i] = 1.0;
      }
      break;

    case KERNEL_GAUSSIAN: {
      /* at 3.0 standard deviations distance, kernel is about zero */
      float standard_dev = radius / 3.0f;

      /* make the necessary adjustment to the value for use in the normal distribution formula */
      standard_dev = -standard_dev * standard_dev * 2;

      for (i = 0; i < side; i++) {
        for (j = 0; j < side; j++) {
          float idist = radius - i;
          float jdist = radius - j;
          float value = exp((idist * idist + jdist * jdist) / standard_dev);

          kernel->wdata[i + j * side] = value;
        }
      }

      break;
    }

    default:
      printf("unidentified kernel type, aborting\n");
      paint_delete_blur_kernel(kernel);
      MEM_delete(kernel);
      return nullptr;
  }

  return kernel;
}

void paint_delete_blur_kernel(BlurKernel *kernel)
{
  if (kernel->wdata) {
    MEM_delete(kernel->wdata);
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Image Paint Poll
 * \{ */

static Brush *image_paint_brush(bContext *C)
{
  Scene *scene = CTX_data_scene(C);
  ToolSettings *settings = scene->toolsettings;

  return BKE_paint_brush(&settings->imapaint.paint);
}

static bool image_paint_poll_ex(bContext *C, bool check_tool)
{
  if (!image_paint_brush(C)) {
    return false;
  }

  if (SpaceImage *sima = CTX_wm_space_image(C)) {
    const Image *image = ED_space_image(sima);
    if (image != nullptr && (!ID_IS_EDITABLE(image) || ID_IS_OVERRIDE_LIBRARY(image))) {
      return false;
    }
    if (sima->mode == SI_MODE_PAINT) {
      const ARegion *region = CTX_wm_region(C);
      if (region->regiontype == RGN_TYPE_WINDOW) {
        if (!check_tool || WM_toolsystem_active_tool_is_brush(C)) {
          return true;
        }
      }
    }
  }
  else {
    Object *obact = CTX_data_active_object(C);
    if ((obact && obact->mode & OB_MODE_TEXTURE_PAINT) && CTX_wm_region_view3d(C)) {
      if (!check_tool || WM_toolsystem_active_tool_is_brush(C)) {
        return true;
      }
    }
  }

  return false;
}

bool ED_image_tools_paint_poll(bContext *C)
{
  return image_paint_poll_ex(C, true);
}

bool image_paint_poll_ignore_tool(bContext *C)
{
  return image_paint_poll_ex(C, false);
}

static bool image_paint_2d_clone_poll(bContext *C)
{
  const Scene *scene = CTX_data_scene(C);
  const ToolSettings *settings = scene->toolsettings;
  const ImagePaintSettings &image_paint_settings = settings->imapaint;
  Brush *brush = image_paint_brush(C);

  if (!CTX_wm_region_view3d(C) && ED_image_tools_paint_poll(C)) {
    if (brush && (brush->image_brush_type == IMAGE_PAINT_BRUSH_TYPE_CLONE)) {
      if (image_paint_settings.clone) {
        return true;
      }
    }
  }

  return false;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Paint Operator
 * \{ */

bool paint_use_opacity_masking(const Paint *paint, const Brush *brush)
{
  return ((ELEM(brush->stroke_method,
                BRUSH_STROKE_AIRBRUSH,
                BRUSH_STROKE_DRAG_DOT,
                BRUSH_STROKE_ANCHORED)) ||
                  ELEM(brush->image_brush_type,
                       IMAGE_PAINT_BRUSH_TYPE_SMEAR,
                       IMAGE_PAINT_BRUSH_TYPE_SOFTEN) ||
                  (brush->image_brush_type == IMAGE_PAINT_BRUSH_TYPE_FILL) ||
                  (brush->flag & BRUSH_USE_GRADIENT) ||
                  BKE_brush_color_jitter_get_settings(paint, brush) ||
                  (brush->mtex.tex && !ELEM(brush->mtex.brush_map_mode,
                                            MTEX_MAP_MODE_TILED,
                                            MTEX_MAP_MODE_STENCIL,
                                            MTEX_MAP_MODE_3D)) ?
              false :
              true);
}

void paint_brush_color_get(const Paint *paint,
                           Brush *br,
                           std::optional<float3> &initial_hsv_jitter,
                           bool invert,
                           float distance,
                           float pressure,
                           float r_color[3])
{
  if (invert) {
    copy_v3_v3(r_color, BKE_brush_secondary_color_get(paint, br));
  }
  else {
    const std::optional<BrushColorJitterSettings> color_jitter_settings =
        BKE_brush_color_jitter_get_settings(paint, br);
    if (br->flag & BRUSH_USE_GRADIENT) {
      float color_gr[4];
      switch (br->gradient_stroke_mode) {
        case BRUSH_GRADIENT_PRESSURE:
          BKE_colorband_evaluate(br->gradient, pressure, color_gr);
          break;
        case BRUSH_GRADIENT_SPACING_REPEAT: {
          float coord = fmod(distance / br->gradient_spacing, 1.0);
          BKE_colorband_evaluate(br->gradient, coord, color_gr);
          break;
        }
        case BRUSH_GRADIENT_SPACING_CLAMP: {
          BKE_colorband_evaluate(br->gradient, distance / br->gradient_spacing, color_gr);
          break;
        }
      }
      copy_v3_v3(r_color, color_gr);
    }
    else if (color_jitter_settings) {
      /* Perform color jitter with sRGB transfer function. This is inconsistent with other
       * paint modes which do it in linear space. But arguably it's better to do it in the
       * more perceptually uniform color space. */
      float3 color = BKE_brush_color_get(paint, br);
      linearrgb_to_srgb_v3_v3(color, color);
      color = BKE_paint_randomize_color(
          *color_jitter_settings, *initial_hsv_jitter, distance, pressure, color);
      srgb_to_linearrgb_v3_v3(r_color, color);
    }
    else {
      copy_v3_v3(r_color, BKE_brush_color_get(paint, br));
    }
  }
}

void paint_brush_init_tex(Brush *brush)
{
  /* init mtex nodes */
  if (brush) {
    MTex *mtex = &brush->mtex;
    if (mtex->tex && mtex->tex->nodetree) {
      /* has internal flag to detect it only does it once */
      ntreeTexBeginExecTree(mtex->tex->nodetree);
    }
    mtex = &brush->mask_mtex;
    if (mtex->tex && mtex->tex->nodetree) {
      ntreeTexBeginExecTree(mtex->tex->nodetree);
    }
  }
}

void paint_brush_exit_tex(Brush *brush)
{
  if (brush) {
    MTex *mtex = &brush->mtex;
    if (mtex->tex && mtex->tex->nodetree) {
      ntreeTexEndExecTree(mtex->tex->nodetree->runtime->execdata);
    }
    mtex = &brush->mask_mtex;
    if (mtex->tex && mtex->tex->nodetree) {
      ntreeTexEndExecTree(mtex->tex->nodetree->runtime->execdata);
    }
  }
}

bool get_imapaint_zoom(bContext *C, float *zoomx, float *zoomy)
{
  ScrArea *area = CTX_wm_area(C);
  if (area && area->spacetype == SPACE_IMAGE) {
    SpaceImage *sima = area->spacedata.first_as<SpaceImage>();
    if (sima->mode == SI_MODE_PAINT) {
      ARegion *region = CTX_wm_region(C);
      ED_space_image_get_zoom(sima, region, zoomx, zoomy);
      return true;
    }
  }

  *zoomx = *zoomy = 1;

  return false;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Cursor Drawing
 * \{ */

static void toggle_paint_cursor(Scene &scene, bool enable)
{
  ToolSettings *settings = scene.toolsettings;
  Paint &p = settings->imapaint.paint;

  if (p.runtime->paint_cursor && !enable) {
    WM_cursor_overlay_end(static_cast<wmCursorOverlay *>(p.runtime->paint_cursor));
    p.runtime->paint_cursor = nullptr;
    bke::paint::cursor_reinitialize_textures(p);
  }
  else if (enable) {
    ED_paint_cursor_start(&p, ED_image_tools_paint_poll);
  }
}

void ED_space_image_paint_update(Main *bmain, wmWindowManager *wm, Scene *scene)
{
  ToolSettings *settings = scene->toolsettings;
  ImagePaintSettings *imapaint = &settings->imapaint;
  bool enabled = false;

  for (wmWindow &win : wm->windows) {
    bScreen *screen = WM_window_get_active_screen(&win);

    for (ScrArea &area : screen->areabase) {
      if (area.spacetype == SPACE_IMAGE) {
        if ((area.spacedata.first_as<SpaceImage>())->mode == SI_MODE_PAINT) {
          enabled = true;
        }
      }
    }
  }

  if (enabled) {
    BKE_paint_init(bmain, scene, PaintMode::Texture2D);

    ED_paint_cursor_start(&imapaint->paint, ED_image_tools_paint_poll);
  }
  else {
    bke::paint::cursor_reinitialize_textures(imapaint->paint);
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Grab Clone Operator
 * \{ */

struct GrabClone {
  float startoffset[2];
  int startx, starty;
};

static void grab_clone_apply(bContext *C, wmOperator *op)
{
  const Scene *scene = CTX_data_scene(C);
  ToolSettings *settings = scene->toolsettings;
  ImagePaintSettings &image_paint_settings = settings->imapaint;
  float delta[2];

  RNA_float_get_array(op->ptr, "delta", delta);
  add_v2_v2(image_paint_settings.clone_offset, delta);
  ED_region_tag_redraw(CTX_wm_region(C));
}

static wmOperatorStatus grab_clone_exec(bContext *C, wmOperator *op)
{
  grab_clone_apply(C, op);

  return OPERATOR_FINISHED;
}

static wmOperatorStatus grab_clone_invoke(bContext *C, wmOperator *op, const wmEvent *event)
{
  const Scene *scene = CTX_data_scene(C);
  const ToolSettings *settings = scene->toolsettings;
  const ImagePaintSettings &image_paint_settings = settings->imapaint;
  GrabClone *cmv;

  cmv = MEM_new_zeroed<GrabClone>("GrabClone");
  copy_v2_v2(cmv->startoffset, image_paint_settings.clone_offset);
  cmv->startx = event->xy[0];
  cmv->starty = event->xy[1];
  op->customdata = cmv;

  WM_event_add_modal_handler(C, op);

  return OPERATOR_RUNNING_MODAL;
}

static wmOperatorStatus grab_clone_modal(bContext *C, wmOperator *op, const wmEvent *event)
{
  const Scene *scene = CTX_data_scene(C);
  ToolSettings *settings = scene->toolsettings;
  ImagePaintSettings &image_paint_settings = settings->imapaint;
  ARegion *region = CTX_wm_region(C);
  GrabClone *cmv = static_cast<GrabClone *>(op->customdata);
  float startfx, startfy, fx, fy, delta[2];
  int xmin = region->winrct.xmin, ymin = region->winrct.ymin;

  switch (event->type) {
    case LEFTMOUSE:
    case MIDDLEMOUSE:
    case RIGHTMOUSE: /* XXX hardcoded */
      MEM_delete(cmv);
      return OPERATOR_FINISHED;
    case MOUSEMOVE:
      /* mouse moved, so move the clone image */
      ui::view2d_region_to_view(
          &region->v2d, cmv->startx - xmin, cmv->starty - ymin, &startfx, &startfy);
      ui::view2d_region_to_view(&region->v2d, event->xy[0] - xmin, event->xy[1] - ymin, &fx, &fy);

      delta[0] = fx - startfx;
      delta[1] = fy - startfy;
      RNA_float_set_array(op->ptr, "delta", delta);

      copy_v2_v2(image_paint_settings.clone_offset, cmv->startoffset);

      grab_clone_apply(C, op);
      break;
    default: {
      break;
    }
  }

  return OPERATOR_RUNNING_MODAL;
}

static void grab_clone_cancel(bContext * /*C*/, wmOperator *op)
{
  GrabClone *cmv = static_cast<GrabClone *>(op->customdata);
  MEM_delete(cmv);
}

void PAINT_OT_grab_clone(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Grab Clone";
  ot->idname = "PAINT_OT_grab_clone";
  ot->description = "Move the clone source image";

  /* API callbacks. */
  ot->exec = grab_clone_exec;
  ot->invoke = grab_clone_invoke;
  ot->modal = grab_clone_modal;
  ot->cancel = grab_clone_cancel;
  ot->poll = image_paint_2d_clone_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO | OPTYPE_BLOCKING;

  /* properties */
  rna::StructBuilder srna = ot->srna;
  srna.add_float_array("delta", 2, PROP_XYZ)
      .label("Delta")
      .description("Delta offset of clone image in 0.0 to 1.0 coordinates")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1.0f, 1.0f)
      .step(1);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Set Clone Source Operator
 * \{ */

static bool paint_clone_source_set_poll(bContext *C)
{
  if (!USER_EXPERIMENTAL_TEST(&U, use_3d_texture_paint)) {
    return false;
  }
  const Object *ob = CTX_data_active_object(C);
  if (!ob || !(ob->mode & OB_MODE_TEXTURE_PAINT) || !ob->runtime->sculpt_session) {
    return false;
  }
  const Brush *brush = image_paint_brush(C);
  return brush && brush->image_brush_type == IMAGE_PAINT_BRUSH_TYPE_CLONE;
}

static std::optional<float3> clone_source_raycast(const Depsgraph &depsgraph,
                                                  const ARegion &region,
                                                  const View3D &v3d,
                                                  const Object &ob,
                                                  const float2 &position)
{
  float3 start;
  float3 end;
  if (!ED_view3d_win_to_segment_clipped(&depsgraph, &region, &v3d, position, start, end, true)) {
    return std::nullopt;
  }
  const Object &ob_eval = *DEG_get_evaluated(&depsgraph, &ob);
  const Mesh *mesh_eval = BKE_object_get_evaluated_mesh(&ob_eval);
  if (mesh_eval == nullptr || mesh_eval->faces_num == 0) {
    return std::nullopt;
  }
  const float4x4 &world_to_object = ob_eval.world_to_object();
  start = math::transform_point(world_to_object, start);
  end = math::transform_point(world_to_object, end);

  const bke::bvh::Ray ray(start, end - start, 1.0f);
  const std::optional<bke::bvh::RayHit> hit = mesh_eval->bvh_tris().ray_intersect(ray);
  if (!hit) {
    return std::nullopt;
  }
  return hit->position(ray);
}

static void clone_source_location_update(
    bContext *C, SculptSession &ss, ARegion &region, const View3D &v3d, const float2 &position)
{
  const Depsgraph &depsgraph = *CTX_data_ensure_evaluated_depsgraph(C);
  const Object &ob = *CTX_data_active_object(C);
  if (const std::optional<float3> hit = clone_source_raycast(depsgraph, region, v3d, ob, position))
  {
    ss.texture_paint.paint_clone_source_location = *hit;
  }
  else {
    const RegionView3D &rv3d = *CTX_wm_region_view3d(C);
    float3 location;
    ED_view3d_win_to_3d(&v3d, &region, -float3(rv3d.ofs), position, location);
    ss.texture_paint.paint_clone_source_location = math::transform_point(ob.world_to_object(),
                                                                         location);
  }
  ss.texture_paint.paint_clone_source_offset.reset();
  ED_region_tag_redraw(&region);
}

static wmOperatorStatus paint_clone_source_set_exec(bContext *C, wmOperator *op)
{
  ARegion *region = CTX_wm_region(C);
  const View3D *v3d = CTX_wm_view3d(C);
  if (region == nullptr || region->regiontype != RGN_TYPE_WINDOW || v3d == nullptr) {
    return OPERATOR_CANCELLED;
  }
  const float2 position(RNA_float_get(op->ptr, "mouse_x"), RNA_float_get(op->ptr, "mouse_y"));
  Object *ob = CTX_data_active_object(C);
  SculptSession *ss = ob->runtime->sculpt_session;
  clone_source_location_update(C, *ss, *region, *v3d, position);
  return OPERATOR_FINISHED;
}

static wmOperatorStatus paint_clone_source_set_invoke(bContext *C,
                                                      wmOperator *op,
                                                      const wmEvent *event)
{
  RNA_float_set(op->ptr, "mouse_x", event->mval[0]);
  RNA_float_set(op->ptr, "mouse_y", event->mval[1]);
  return paint_clone_source_set_exec(C, op);
}

void PAINT_OT_clone_source_set(wmOperatorType *ot)
{
  ot->name = "Set Clone Source";
  ot->idname = "PAINT_OT_clone_source_set";
  ot->description = "Set the location on the mesh surface the clone brush samples from";

  ot->invoke = paint_clone_source_set_invoke;
  ot->exec = paint_clone_source_set_exec;
  ot->poll = paint_clone_source_set_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_DEPENDS_ON_CURSOR;

  rna::StructBuilder srna = ot->srna;
  srna.add_float("mouse_x")
      .default_value(0.0f)
      .range(0.0f, FLT_MAX)
      .label("Mouse X")
      .description("Region space position of the clone source")
      .soft_range(0.0f, 10000.0f);
  srna.add_float("mouse_y")
      .default_value(0.0f)
      .range(0.0f, FLT_MAX)
      .label("Mouse Y")
      .description("Region space position of the clone source")
      .soft_range(0.0f, 10000.0f);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Texture Paint Toggle Operator
 * \{ */

void ED_object_texture_paint_mode_enter_ex(Main &bmain,
                                           Scene &scene,
                                           Depsgraph &depsgraph,
                                           Object &ob)
{
  Image *ima = nullptr;
  ImagePaintSettings &imapaint = scene.toolsettings->imapaint;

  /* This has to stay here to regenerate the texture paint
   * cache in case we are loading a file */
  BKE_texpaint_slots_refresh_object(&scene, &ob);

  ED_paint_proj_mesh_data_check(scene, ob, nullptr, nullptr, nullptr, nullptr);

  /* entering paint mode also sets image to editors */
  if (imapaint.mode == IMAGEPAINT_MODE_MATERIAL) {
    /* set the current material active paint slot on image editor */
    Material *ma = BKE_object_material_get(&ob, ob.actcol);

    if (ma && ma->texpaintslot) {
      ima = ma->texpaintslot[ma->paint_active_slot].ima;
    }
  }
  else if (imapaint.mode == IMAGEPAINT_MODE_IMAGE) {
    ima = imapaint.canvas;
  }

  if (ima) {
    ED_space_image_sync(&bmain, ima, false);
  }

  if (USER_EXPERIMENTAL_TEST(&U, use_3d_texture_paint)) {
    ed::sculpt_paint::mode_enter_generic(bmain, depsgraph, scene, ob, OB_MODE_TEXTURE_PAINT);

    /* Initialize the screen space clone source offset so that it's immediatly clear what the tool
     * does. */
    SculptSession *ss = ob.runtime->sculpt_session;
    ss->texture_paint.paint_clone_source_offset = float2(-80.0f, 80.0f) * UI_SCALE_FAC;
  }
  else {
    ob.mode |= OB_MODE_TEXTURE_PAINT;
    BKE_paint_init(&bmain, &scene, PaintMode::Texture3D);
    BKE_paint_brushes_validate(&bmain, &imapaint.paint);
    toggle_paint_cursor(scene, true);

    Mesh *mesh = BKE_mesh_from_object(&ob);
    BLI_assert(mesh != nullptr);
    DEG_id_tag_update(&mesh->id, ID_RECALC_SYNC_TO_EVAL);

    /* Ensure we have evaluated data for bounding box. */
    BKE_scene_graph_evaluated_ensure(&depsgraph, &bmain);

    /* Set pivot to bounding box center. */
    Object *ob_eval = DEG_get_evaluated(&depsgraph, &ob);
    paint_init_pivot(ob_eval ? ob_eval : &ob, &scene, &imapaint.paint);
  }

  WM_main_add_notifier(NC_SCENE | ND_MODE, &scene);
}

void ED_object_texture_paint_mode_enter(bContext *C)
{
  Main &bmain = *CTX_data_main(C);
  Object &ob = *CTX_data_active_object(C);
  Scene &scene = *CTX_data_scene(C);
  Depsgraph &depsgraph = *CTX_data_depsgraph_pointer(C);

  ED_object_texture_paint_mode_enter_ex(bmain, scene, depsgraph, ob);
}

void ED_object_texture_paint_mode_exit_ex(Main & /*bmain*/, Scene &scene, Object &ob)
{
  if (USER_EXPERIMENTAL_TEST(&U, use_3d_texture_paint)) {
    ed::sculpt_paint::mode_exit_generic(scene, ob, OB_MODE_TEXTURE_PAINT);
  }
  else {
    ob.mode &= ~OB_MODE_TEXTURE_PAINT;

    toggle_paint_cursor(scene, false);
  }

  Mesh *mesh = BKE_mesh_from_object(&ob);
  BLI_assert(mesh != nullptr);
  DEG_id_tag_update(&mesh->id, ID_RECALC_SYNC_TO_EVAL);
  WM_main_add_notifier(NC_SCENE | ND_MODE, &scene);
}

void ED_object_texture_paint_mode_exit(bContext *C)
{
  Main &bmain = *CTX_data_main(C);
  Object &ob = *CTX_data_active_object(C);
  Scene &scene = *CTX_data_scene(C);
  ED_object_texture_paint_mode_exit_ex(bmain, scene, ob);
}

static bool texture_paint_object_toggle_poll(bContext *C)
{
  Object *ob = CTX_data_active_object(C);
  if (ob == nullptr || ob->type != OB_MESH) {
    return false;
  }
  if (ob->data == nullptr || !ID_IS_EDITABLE(ob->data) || ID_IS_OVERRIDE_LIBRARY(ob->data)) {
    return false;
  }

  return true;
}

static wmOperatorStatus texture_paint_toggle_exec(bContext *C, wmOperator *op)
{
  using namespace blender::ed;
  wmMsgBus *mbus = CTX_wm_message_bus(C);
  Main &bmain = *CTX_data_main(C);
  Scene &scene = *CTX_data_scene(C);
  Object &ob = *CTX_data_active_object(C);
  const int mode_flag = OB_MODE_TEXTURE_PAINT;
  const bool is_mode_set = (ob.mode & mode_flag) != 0;

  if (!is_mode_set) {
    if (!object::mode_compat_set(C, &ob, eObjectMode(mode_flag), op->reports)) {
      return OPERATOR_CANCELLED;
    }
  }

  if (ob.mode & mode_flag) {
    ED_object_texture_paint_mode_exit_ex(bmain, scene, ob);
  }
  else {
    Depsgraph *depsgraph = CTX_data_depsgraph_pointer(C);
    ED_object_texture_paint_mode_enter_ex(bmain, scene, *depsgraph, ob);
  }

  WM_msg_publish_rna_prop(mbus, &ob.id, &ob, Object, mode);

  WM_toolsystem_update_from_context_view3d(C);

  return OPERATOR_FINISHED;
}

void PAINT_OT_texture_paint_toggle(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Texture Paint Mode";
  ot->idname = "PAINT_OT_texture_paint_toggle";
  ot->description = "Toggle texture paint mode in 3D view";

  /* API callbacks. */
  ot->exec = texture_paint_toggle_exec;
  ot->poll = texture_paint_object_toggle_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Brush Color Flip Operator
 * \{ */

static wmOperatorStatus brush_colors_flip_exec(bContext *C, wmOperator * /*op*/)
{
  Paint *paint = BKE_paint_get_active_from_context(C);
  Brush *br = BKE_paint_brush(paint);

  if (BKE_brush_use_unified_color(paint, br)) {
    UnifiedPaintSettings &ups = paint->unified_paint_settings;
    swap_v3_v3(ups.color, ups.secondary_color);
    BKE_brush_color_sync_legacy(&ups);
  }
  else if (br) {
    swap_v3_v3(br->color, br->secondary_color);
    BKE_brush_color_sync_legacy(br);
    BKE_brush_tag_unsaved_changes(br);
  }
  else {
    return OPERATOR_CANCELLED;
  }

  WM_event_add_notifier(C, NC_BRUSH | NA_EDITED, br);

  return OPERATOR_FINISHED;
}

static bool brush_colors_flip_poll(bContext *C)
{
  if (ED_image_tools_paint_poll(C)) {
    Brush *br = image_paint_brush(C);
    if (ELEM(br->image_brush_type, IMAGE_PAINT_BRUSH_TYPE_DRAW, IMAGE_PAINT_BRUSH_TYPE_FILL)) {
      return true;
    }
  }
  else {
    Object *ob = CTX_data_active_object(C);
    if (ob != nullptr) {
      if (ob->mode & (OB_MODE_VERTEX_PAINT | OB_MODE_TEXTURE_PAINT | OB_MODE_SCULPT)) {
        return true;
      }
      if (ed::greasepencil::grease_pencil_painting_poll(C) ||
          ed::greasepencil::grease_pencil_vertex_painting_poll(C))
      {
        return true;
      }
    }
  }
  return false;
}

void PAINT_OT_brush_colors_flip(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Swap Colors";
  ot->idname = "PAINT_OT_brush_colors_flip";
  ot->description = "Swap primary and secondary brush colors";

  /* API callbacks. */
  ot->exec = brush_colors_flip_exec;
  ot->poll = brush_colors_flip_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Texture Paint Bucket Fill Operator
 * \{ */

void ED_imapaint_bucket_fill(bContext *C, float const color[3], wmOperator *op, const int mouse[2])
{
  SpaceImage *sima = CTX_wm_space_image(C);

  Image *ima = (sima) ? ED_space_image(sima) : nullptr;
  if (ima) {

    ED_image_undo_push_begin(op->type->name, PaintMode::Texture2D);

    const float mouse_init[2] = {float(mouse[0]), float(mouse[1])};
    paint_2d_bucket_fill(C, color, nullptr, mouse_init, nullptr, nullptr);

    ED_image_undo_push_end();

    DEG_id_tag_update(&ima->id, 0);
  }
}

static bool texture_paint_object_poll(bContext *C)
{
  if (texture_paint_object_toggle_poll(C)) {
    if (CTX_data_active_object(C)->mode & OB_MODE_TEXTURE_PAINT) {
      return true;
    }
  }

  return false;
}

float3 BKE_paint_seed_hsv_jitter()
{
  RandomNumberGenerator rng = RandomNumberGenerator::from_random_seed();
  return float3{rng.get_float(), rng.get_float(), rng.get_float()};
}

bool image_texture_paint_poll(bContext *C)
{
  if (CTX_wm_space_image(C)) {
    return ED_image_tools_paint_poll(C);
  }

  return (texture_paint_object_poll(C) || ED_image_tools_paint_poll(C));
}

bool facemask_paint_poll(bContext *C)
{
  return BKE_paint_select_face_test(CTX_data_active_object(C));
}

bool vert_paint_poll(bContext *C)
{
  return BKE_paint_select_vert_test(CTX_data_active_object(C));
}

bool mask_paint_poll(bContext *C)
{
  return BKE_paint_select_elem_test(CTX_data_active_object(C));
}

/** \} */

}  // namespace blender
