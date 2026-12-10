/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup obj
 */

#include <numeric>

#include "BKE_attribute_filters.hh"
#include "BKE_curves.hh"

#include "GEO_set_curve_type.hh"

#include "obj_export_nurbs.hh"

namespace blender::io::obj {

/* -------------------------------------------------------------------- */
/** \name Utility
 * \{ */

/**
 * Find the multiplicity entry with the valid span occurring on the right side of the related
 * break-point/knot.
 */
static int find_leftmost_span(const int8_t order, const Span<int> multiplicity)
{
  int index = -1;
  int acc = 0;
  while (acc < order) {
    acc += multiplicity[++index];
  }
  BLI_assert(index > -1);
  return index;
}

/**
 * Find the multiplicity entry with the valid span occurring on the left side of the related
 * break-point/knot.
 */
static int find_rightmost_span(const int8_t order, const Span<int> multiplicity)
{
  int index = multiplicity.size();
  int acc = 0;
  while (acc < order) {
    acc += multiplicity[--index];
  }
  BLI_assert(index < multiplicity.size());
  return index;
}

Span<float> valid_nurb_control_point_range(const int8_t order,
                                           const Span<float> knots,
                                           IndexRange &point_range)
{
  /* No consideration for cyclic, export must expand the knot vector! */
  BLI_assert(knots.size() == bke::curves::nurbs::knots_num(point_range.size(), order, false));

  /* This assumes multiplicity < order * 2 */
  const int order2 = order * 2;
  Vector<int> left_mult = bke::curves::nurbs::calculate_multiplicity_sequence(
      knots.slice(0, order2));
  Vector<int> right_mult = bke::curves::nurbs::calculate_multiplicity_sequence(
      knots.slice(knots.size() - order2, order2));

  const int leftmost = find_leftmost_span(order, left_mult);
  const int rightmost = find_rightmost_span(order, right_mult);

  /* For reasonable curve knots they should add up to 0 */
  const int acc_start = std::accumulate(left_mult.begin(), left_mult.begin() + leftmost + 1, 0);
  const int acc_end = std::accumulate(&right_mult[rightmost], right_mult.end(), 0);
  int skip_start = acc_start - order;
  int skip_end = acc_end - order;

  /* Update ranges */
  point_range = point_range.drop_front(skip_start).drop_back(skip_end);
  return knots.drop_front(skip_start).drop_back(skip_end);
}

/** \} */

/**
 * OBJ files only store B-spline curves, so convert curve types that can't be written directly.
 */
static bke::CurvesGeometry convert_to_nurbs_or_poly(const bke::CurvesGeometry &curves)
{
  if (!curves.has_curve_with_type({CURVE_TYPE_BEZIER, CURVE_TYPE_CATMULL_ROM})) {
    return curves;
  }
  IndexMaskMemory memory;
  const IndexMask selection = IndexMask::from_union(
      curves.indices_for_curve_type(CURVE_TYPE_BEZIER, memory),
      curves.indices_for_curve_type(CURVE_TYPE_CATMULL_ROM, memory),
      memory);
  /* Positions are the only point attribute written to the file. */
  const bke::AttributeFilterFromFunc attribute_filter([](const StringRef name) {
    return name == "position" ? bke::AttributeFilter::Result::Process :
                                bke::AttributeFilter::Result::AllowSkip;
  });
  return geometry::convert_curves(curves, selection, CURVE_TYPE_NURBS, attribute_filter);
}

OBJCurves::OBJCurves(const bke::CurvesGeometry &curves,
                     const float4x4 &transform,
                     std::string name)
    : curves(convert_to_nurbs_or_poly(curves)), transform(transform), name(std::move(name))
{
}

}  // namespace blender::io::obj
