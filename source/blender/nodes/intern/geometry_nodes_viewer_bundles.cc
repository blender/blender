/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup nodes
 */

#include "NOD_bundle_type.hh"
#include "NOD_geometry_nodes_viewer_bundles.hh"
#include "NOD_socket_declarations.hh"
#include "NOD_socket_declarations_geometry.hh"

namespace blender::nodes::viewer_bundles {

const FlatBundleTypePtr &View3DFacesOverlayBundle::get_bundle_type()
{
  static const FlatBundleTypePtr bundle_type = []() {
    FlatBundleTypeBuilder b(View3DFacesOverlayBundle::name);
    b.add<decl::Geometry>("geometry"_ustr).description("Meshes whose faces are drawn");
    b.add<decl::Color>("color"_ustr)
        .default_value(View3DFacesOverlayBundle::default_color)
        .evaluated_geometry_field()
        .description("Color of the faces, evaluated on the meshes");
    const FlatBundleTypePtr bundle_type = b.build();
    BundleTypeRegistry::register_type(bundle_type);
    return bundle_type;
  }();
  return bundle_type;
}

const FlatBundleTypePtr &View3DLinesOverlayBundle::get_bundle_type()
{
  static const FlatBundleTypePtr bundle_type = []() {
    FlatBundleTypeBuilder b(View3DLinesOverlayBundle::name);
    b.add<decl::Geometry>("geometry"_ustr).description("Mesh edges and curves drawn as lines");
    b.add<decl::Color>("color"_ustr)
        .default_value(View3DLinesOverlayBundle::default_color)
        .evaluated_geometry_field()
        .description("Color of the lines, evaluated on the meshes and curves");
    b.add<decl::Float>("width"_ustr)
        .default_value(View3DLinesOverlayBundle::default_line_width)
        .min(0.0f)
        .subtype(PROP_PIXEL)
        .structure_type(StructureType::Single)
        .description("Width of the lines in pixels");
    const FlatBundleTypePtr bundle_type = b.build();
    BundleTypeRegistry::register_type(bundle_type);
    return bundle_type;
  }();
  return bundle_type;
}

const FlatBundleTypePtr &View3DPointsOverlayBundle::get_bundle_type()
{
  static const FlatBundleTypePtr bundle_type = []() {
    FlatBundleTypeBuilder b(View3DPointsOverlayBundle::name);
    b.add<decl::Geometry>("geometry"_ustr)
        .description("Meshes, curves and point clouds whose points are drawn");
    b.add<decl::Color>("color"_ustr)
        .default_value(View3DPointsOverlayBundle::default_color)
        .evaluated_geometry_field()
        .description("Color of the points, evaluated on the point domain");
    b.add<decl::Float>("radius"_ustr)
        .default_value(View3DPointsOverlayBundle::default_radius)
        .min(0.0f)
        .subtype(PROP_PIXEL)
        .structure_type(StructureType::Field)
        .description("Radius of the points in pixels, evaluated on the point domain");
    const FlatBundleTypePtr bundle_type = b.build();
    BundleTypeRegistry::register_type(bundle_type);
    return bundle_type;
  }();
  return bundle_type;
}

}  // namespace blender::nodes::viewer_bundles
