/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup obj
 */

#pragma once

#include "BLI_utility_mixins.hh"

#include "DNA_curve_types.h"

#include "obj_import_objects.hh"

namespace blender {

struct OBJImportParams;
namespace bke {
class CurvesGeometry;
};

namespace io::obj {

/**
 * Make a Blender #Curves data-block from a Geometry of GEOM_CURVE type.
 */
class CurveFromGeometry : NonMovable, NonCopyable {
 private:
  const Geometry &curve_geometry_;
  const GlobalVertices &global_vertices_;

 public:
  CurveFromGeometry(const Geometry &geometry, const GlobalVertices &global_vertices)
      : curve_geometry_(geometry), global_vertices_(global_vertices)
  {
  }

  Curves *create_curve(const OBJImportParams &import_params);

  Object *create_curve_object(Main *bmain, const OBJImportParams &import_params);

 private:
  /**
   * Check if the file data describes a NURBS spline that can be created.
   */
  bool is_valid() const;

  /**
   * Create a NURBS curve from the Geometry.
   */
  void create_nurbs(bke::CurvesGeometry &curves, const OBJImportParams &import_params);

  eNurbKnotFlag detect_knot_mode(const OBJImportParams &import_params,
                                 int8_t degree,
                                 Span<int> indices,
                                 Span<float> knots,
                                 Span<int> multiplicity);
};
}  // namespace io::obj
}  // namespace blender
