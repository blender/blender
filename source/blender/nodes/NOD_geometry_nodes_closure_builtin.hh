/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "DNA_color_types.h"
#include "DNA_colorband_types.h"

#include "NOD_geometry_nodes_closure_fwd.hh"

namespace blender::nodes {

ClosurePtr closure_from_float_curve_mapping(const CurveMapping &curve_mapping);
ClosurePtr closure_from_vector_curves_mapping(const CurveMapping &curve_mapping);
ClosurePtr closure_from_rgb_curves_mapping(const CurveMapping &curve_mapping);
ClosurePtr closure_from_color_ramp(const ColorBand &color_ramp);

}  // namespace blender::nodes
