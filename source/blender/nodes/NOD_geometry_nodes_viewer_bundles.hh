/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "BLI_color_types.hh"
#include "BLI_string_ref.hh"

#include "NOD_bundle_type_fwd.hh"

namespace blender::nodes::viewer_bundles {

/**
 * Draws the faces of meshes in the "geometry" item with a flat color from the "color" field.
 * Loose edges and vertices are not drawn.
 */
class View3DFacesOverlayBundle {
 public:
  static constexpr StringRefNull name = "Blender.Overlay.View3D.Faces";
  static constexpr ColorGeometry4f default_color = ColorGeometry4f(1.0f, 1.0f, 1.0f, 1.0f);
  static const FlatBundleTypePtr &get_bundle_type();
};

/**
 * Draws mesh edges and curves in the "geometry" item as lines with a flat color from the "color"
 * field and a screen space width from the "width" item.
 */
class View3DLinesOverlayBundle {
 public:
  static constexpr StringRefNull name = "Blender.Overlay.View3D.Lines";
  static constexpr ColorGeometry4f default_color = ColorGeometry4f(1.0f, 1.0f, 1.0f, 1.0f);
  static constexpr float default_line_width = 1.0f;
  static constexpr StringRefNull line_width_instance_attribute_name = ".viewer_line_width";
  static const FlatBundleTypePtr &get_bundle_type();
};

/**
 * Draws the points of meshes, curves and point clouds in the "geometry" item with a flat color
 * from the "color" field and a screen space radius from the "radius" field.
 */
class View3DPointsOverlayBundle {
 public:
  static constexpr StringRefNull name = "Blender.Overlay.View3D.Points";
  static constexpr ColorGeometry4f default_color = ColorGeometry4f(1.0f, 1.0f, 1.0f, 1.0f);
  static constexpr float default_radius = 3.0f;
  static const FlatBundleTypePtr &get_bundle_type();
};

}  // namespace blender::nodes::viewer_bundles
