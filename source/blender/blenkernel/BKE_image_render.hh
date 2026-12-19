/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup bke
 *
 * Render result and compositor viewer images of scenes, and their display in the Render Viewer.
 */

#include "BLI_string_ref.hh"

namespace blender {

struct Image;
struct ImageUser;
struct Main;
struct RenderResult;
struct Scene;
struct SpaceImage;
enum eImageRenderStage : char;

/* -------------------------------------------------------------------- */
/** \name Scene Images
 * \{ */

/**
 * Create the render result and viewer images of the scene, as part of its runtime data.
 */
void BKE_image_scene_images_create(Scene *scene);
/**
 * Render result image of the scene. Null for evaluated scenes.
 */
Image *BKE_image_scene_render_get(const Scene *scene);
/**
 * Compositor viewer node image of the scene. Null for evaluated scenes.
 */
Image *BKE_image_scene_viewer_get(const Scene *scene);
/**
 * Find the "Render Result" or "Viewer Node" image for the scene of the active window, for
 * Python API backwards compatibility only.
 */
Image *BKE_image_scene_image_get_by_name(Main *bmain, StringRef name);
/**
 * Scene owning a runtime scene image like the render result, null for other images.
 */
Scene *BKE_image_owner_scene(const Image *ima);
/**
 * Free a runtime scene image like the render result.
 */
void BKE_image_free_runtime(Image *ima);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Render Viewer
 * \{ */

/**
 * Image shown in an image editor.
 */
Image *BKE_image_space_image_get(const SpaceImage *sima);
/**
 * Stage shown in a Render Viewer, resolved for its scene like #BKE_image_user_render_stage.
 */
eImageRenderStage BKE_image_space_render_stage(const SpaceImage *sima);
/**
 * Test if a Render Viewer shows a previous render or snapshot, which is not interactively
 * updated.
 */
bool BKE_image_space_shows_render_snapshot(const SpaceImage *sima);
/**
 * Test if a Render Viewer shows a compositor viewer, rather than an output.
 */
bool BKE_image_space_shows_viewer(const SpaceImage *sima);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Display
 * \{ */

/**
 * Stage of the render pipeline shown for a render result image, from #ImageUser.render_stage
 * resolved for the scene owning the image. For example a scene without compositing shows its
 * render layers instead of the compositor output.
 */
eImageRenderStage BKE_image_user_render_stage(const Image *ima, const ImageUser *iuser);
/**
 * Test if the image is scene referred and should be displayed with a view transform.
 */
bool BKE_image_view_as_render(const Image *image, const ImageUser *iuser);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Render Result
 * \{ */

/**
 * Acquire render result associated with the give image.
 *
 * The returned render result is user-counted It is then required to call *
 * #BKE_image_release_render_result with the non-null render result returned by this function.
 *
 * It is possible to use ibuf acquire/release API while a render result is held.
 *
 * It is allowed to call #BKE_image_release_render_result with render_result of nullptr, but it is
 * not required.
 *
 * With \a read_pixels false, pixels may not be loaded immediately and are loaded on demand.
 */
RenderResult *BKE_image_acquire_render_result(Image *ima, bool read_pixels = false);
void BKE_image_release_render_result(Image *ima, RenderResult *render_result);
/**
 * Free render result layers replaced while rendering. Call on the main thread once the render
 * thread finished, as it may have been using them.
 */
void BKE_image_free_old_render_layers(Image *ima);

/** \} */

}  // namespace blender
