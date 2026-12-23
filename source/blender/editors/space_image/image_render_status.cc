/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup spimage
 *
 * Status of what the Render Viewer shows.
 */

#include <fmt/format.h>

#include "DNA_image_types.h"
#include "DNA_scene_types.h"
#include "DNA_space_types.h"

#include "BLT_translation.hh"

#include "BKE_context.hh"
#include "BKE_image.hh"
#include "BKE_image_render.hh"
#include "BKE_render_slots.hh"

#include "RE_pipeline.h"

#include "ED_image.hh"
#include "ED_render.hh"

#include "UI_interface_c.hh"
#include "UI_interface_layout.hh"
#include "UI_resources.hh"

#include "WM_api.hh"

namespace blender {

RenderSlotStatus ED_space_image_render_status(const bContext *C, const SpaceImage *sima)
{
  Scene *scene = sima->iuser_scene;
  if (!(sima->flag & SI_RENDER_VIEWER) || scene == nullptr) {
    return {};
  }

  /* Viewers are composited from render passes, not from output files currently. */
  const int frame = scene->r.cfra;
  const bool shows_viewer = BKE_image_space_shows_viewer(sima);
  RenderSlotStatus status = BKE_render_slot_status(
      scene, BKE_render_slot_active_index(scene), frame, shows_viewer ? nullptr : &sima->iuser);

  /* Render in progress, into the last slot. The job is owned by the scene where rendering
   * started, which may differ from a scene rendered for its compositor Render Layers node. */
  Scene *job_scene = ED_render_job_get_scene(C);
  const bool is_rendering = job_scene &&
                            (job_scene == scene || ED_render_job_get_current_scene(C) == scene) &&
                            WM_jobs_progress_test(
                                CTX_wm_manager(C), job_scene, WM_JOB_TYPE_RENDER);
  if (status.is_last_slot && is_rendering) {
    status.quality = RenderSlotStatus::Quality::Rendering;
    status.frame = frame;
    return status;
  }

  /* Viewers composited interactively, at the preview scale. */
  if (shows_viewer && status.quality == RenderSlotStatus::Quality::Final) {
    status.quality = RenderSlotStatus::Quality::Preview;
    status.frame = frame;
    if (flag_is_set(scene->r.compositor_proxy_flags, CompositorProxyFlags::UsePreviewScale)) {
      status.preview_percentage = scene->r.compositor_proxy_preview_scale;
    }
  }

  return status;
}

/* -------------------------------------------------------------------- */
/** \name Template
 * \{ */

/* Description of the displayed render, for example "Interactive compositor preview". */
static std::string render_status_description(const RenderSlotStatus &status)
{
  switch (status.quality) {
    case RenderSlotStatus::Quality::None:
      return "";
    case RenderSlotStatus::Quality::Final:
      return TIP_("Final render");
    case RenderSlotStatus::Quality::Cache:
      return TIP_("Final render from output files");
    case RenderSlotStatus::Quality::Preview:
      return TIP_("Interactive compositor preview");
    case RenderSlotStatus::Quality::Rendering:
      return TIP_("Render in progress");
    case RenderSlotStatus::Quality::NotRendered:
      return TIP_("Not rendered yet");
  }
  return "";
}

/* Tooltip of the menu button, computed when shown as the status may have changed. */
static std::string render_status_tooltip_func(bContext *C, void * /*arg*/, const StringRef tip)
{
  const SpaceImage *sima = CTX_wm_space_image(C);
  if (sima == nullptr) {
    return tip;
  }
  const RenderSlotStatus status = ED_space_image_render_status(C, sima);
  return render_status_description(status);
}

void uiTemplateRenderStatus(ui::Layout *layout, bContext *C)
{
  const SpaceImage *sima = CTX_wm_space_image(C);
  if (sima == nullptr) {
    return;
  }
  Scene *scene = sima->iuser_scene;
  if (scene == nullptr) {
    return;
  }
  /* Menu with the name of the displayed render slot, or the preview scale when composited
   * interactively. */
  const RenderSlotStatus status = ED_space_image_render_status(C, sima);
  const int slot_index = BKE_render_slot_active_index(scene);
  const RenderSlot *render_slot = BKE_render_slot_get(scene, slot_index);
  const bool is_snapshot = render_slot && (render_slot->flag & RENDER_SLOT_SNAPSHOT);
  const bool is_animation_slot = BKE_render_slot_is_animation(scene, slot_index);
  std::string label;
  if (status.quality == RenderSlotStatus::Quality::Preview) {
    label = status.preview_percentage ?
                fmt::format(fmt::runtime(IFACE_("Preview {}%")), status.preview_percentage) :
                IFACE_("Preview");
  }
  else {
    label = BKE_render_slot_short_name(scene, slot_index);
  }

  const int icon = is_snapshot       ? ICON_RENDER_SNAPSHOT :
                   is_animation_slot ? ICON_RENDER_ANIMATION :
                                       ICON_RENDER_STILL;
  ui::Button *but = layout->menu("IMAGE_MT_render_slots", label, icon);
  if (but) {
    button_type_set_menu_from_pulldown(but);
    button_func_tooltip_set(but, render_status_tooltip_func, nullptr, nullptr);
  }
}

/** \} */

}  // namespace blender
