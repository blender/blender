/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup obj
 */

#pragma once

#include "BLI_math_matrix_types.hh"
#include "BLI_span.hh"
#include "BLI_utility_mixins.hh"

#include "BKE_curves.hh"

namespace blender::io::obj {

/**
 * Finds the range within the control points that represents the sequence of valid spans or
 * 'segments'.
 *
 * For example, if a NURBS curve of order 2 has following 5 knots:
 *      [0, 0, 0, 1, 1]
 * associated to three control points. Valid control point range would be
 * the interval [1, 2] and the knot sequence [0, 0, 1, 1] since the first
 * knot/point does not contribute to any span/segment.
 */
Span<float> valid_nurb_control_point_range(int8_t order,
                                           Span<float> knots,
                                           IndexRange &point_range);

/**
 * Curves written in parameter form. Bezier and Catmull Rom curves are converted to NURBS curves
 * with the same shape, so only NURBS and poly curves remain.
 */
struct OBJCurves : NonCopyable, NonMovable {
  bke::CurvesGeometry curves;
  float4x4 transform;
  std::string name;

  OBJCurves(const bke::CurvesGeometry &curves, const float4x4 &transform, std::string name);
};

}  // namespace blender::io::obj
