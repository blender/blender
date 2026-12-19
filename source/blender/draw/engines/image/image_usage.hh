/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw_engine
 */

#pragma once

#include <climits>
#include <cstring>

#include "DNA_color_types.h"
#include "DNA_image_types.h"
#include "DNA_scene_types.h"

#include "BKE_image.hh"
#include "BKE_image_render.hh"
#include "BKE_render_slots.hh"

namespace blender::image_engine {

/**
 * ImageUsage contains data of the image and image user to identify changes that require a rebuild
 * the texture slots.
 */
struct ImageUsage {
  /** Layer of the image that is used. */
  char layer_name[/*MAX_NAME*/ 64] = "";
  /** Render pass of the image that is used. */
  char pass_name[/*MAX_NAME*/ 64] = "";
  short view = 0;
  /** Render slot of the image that is displayed. */
  short render_slot = 0;
  /** Render pipeline stage that is displayed. */
  short render_stage = 0;
  char multiview_eye = 0;
  bool show_stereo = false;
  /* Animation output render slot. */
  int render_file_frame = INT_MIN;
  RenderSlotSource render_source = RenderSlotSource::Result;

  /** Colorspace name of the image (#ColorManagedColorspaceSettings::name). */
  char colorspace_name[/*MAX_COLORSPACE_NAME*/ 64] = "";
  /** IMA_ALPHA_* */
  char alpha_mode = 0;
  bool last_tile_drawing = false;

  const void *last_image = nullptr;

  ImageUsage() = default;
  ImageUsage(const blender::Image *image,
             const blender::ImageUser *image_user,
             bool do_tile_drawing)
  {
    if (image_user) {
      memcpy(layer_name, image_user->layer_name, sizeof(layer_name));
      memcpy(pass_name, image_user->pass_name, sizeof(pass_name));
      view = image_user->view;
      multiview_eye = image_user->multiview_eye;
      show_stereo = (image_user->flag & IMA_SHOW_STEREO) != 0;
    }
    render_stage = BKE_image_user_render_stage(image, image_user);
    Scene *scene = BKE_image_owner_scene(image);
    render_slot = scene ? BKE_render_slot_active_index(scene) : 0;
    if (scene && image->type == IMA_TYPE_R_RESULT) {
      render_source = BKE_render_slot_source(scene, render_slot, scene->r.cfra, image_user);
      if (render_source != RenderSlotSource::Result) {
        render_file_frame = scene->r.cfra;
      }
    }
    memcpy(colorspace_name, image->colorspace_settings.name, sizeof(colorspace_name));
    alpha_mode = image->alpha_mode;
    last_image = static_cast<const void *>(image);
    last_tile_drawing = do_tile_drawing;
  }

  bool operator==(const ImageUsage &other) const = default;
};

}  // namespace blender::image_engine
