/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup render
 */

#pragma once

#include <cstdint>
#include <string>

namespace blender {

namespace compositor {
class RenderContext;
enum class SideEffectOutputTypes : uint8_t;
}  // namespace compositor

struct bNodeTree;
struct Image;
struct Render;
struct Main;
struct RenderData;
struct Scene;

/* ------------------------------------------------------------------------------------------------
 * Render Compositor
 *
 * Implementation of the compositor for final rendering, as opposed to the viewport compositor
 * that is part of the draw manager. The input and output of this is pre-existing RenderResult
 * buffers in scenes, that are uploaded to and read back from the GPU. */

namespace render {
class Compositor;

class CompositorInputData {
 public:
  Render &render;
  const Main &main;
  const Scene &scene;
  const RenderData &render_data;
  std::string view_name;
  compositor::RenderContext *render_context;
  compositor::SideEffectOutputTypes needed_side_effects_outputs;
  /* Identifies if the compositor is executing due to the user making a modification or if it is
   * executing due to playback or rendering. */
  const bool triggered_by_user = false;
  /* Image to write the viewer node output to, created on the main thread. Only set when the
   * viewer node output is needed. */
  Image *viewer_image = nullptr;
};

}  // namespace render

/* Execute compositor. */
void RE_compositor_execute(render::CompositorInputData input_data);

/* Free compositor caches. */
void RE_compositor_free(Render &render);

}  // namespace blender
