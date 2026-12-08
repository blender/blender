/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup wm
 *
 * Window icon generation for Wayland.
 * Rasterizes the full-color application SVG for a window icon.
 */

#include <algorithm>
#include <cstring>

#include "GHOST_Types.hh"

#include "BLI_math_vector_types.hh"
#include "BLI_span.hh"

#include "IMB_svg.hh"

#include "wm_window_icon.hh"

extern "C" const char datatoc_blender_app_icon_svg[];

static void wm_ghost_icon_generate(const GHOST_IconGenerator * /*icon_generator*/,
                                   GHOST_IWindow * /*window*/,
                                   uint8_t *pixels,
                                   int icon_size)
{
  const size_t buffer_size = size_t(icon_size) * icon_size * 4;

  /* Clear the buffer first since the SVG may not fill the entire square. */
  memset(pixels, 0, buffer_size);

  /* Rasterize the Blender logo SVG into the icon buffer. */
  std::optional<blender::SVGImage> image = blender::SVGImage::from_memory(
      datatoc_blender_app_icon_svg);
  /* The bundled SVG is known to be valid. */
  if (!image) [[unlikely]] {
    return;
  }
  const blender::float2 image_size = image->size();
  if (image_size.x == 0.0f || image_size.y == 0.0f) [[unlikely]] {
    return;
  }

  /* Scale to fit the icon, centering the shorter axis. */
  const float scale = float(icon_size) / std::max(image_size.x, image_size.y);
  const blender::float2 offset = (float(icon_size) - image_size * scale) * 0.5f;

  image->rasterize(blender::MutableSpan<uint8_t>(pixels, int64_t(buffer_size)),
                   blender::int2(icon_size),
                   scale,
                   offset);
}

const GHOST_IconGenerator wm_ghost_icon_generator = {
    /*generate_fn*/ wm_ghost_icon_generate,
    /*user_data*/ nullptr,
};
