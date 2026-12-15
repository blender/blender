/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup stl
 */

#pragma once

#include "BLI_span.hh"

#include "stl_data.hh"

namespace blender {

struct Mesh;

namespace io::stl {

Mesh *stl_mesh_from_triangles(Span<PackedTriangle> tris, bool use_custom_normals);

}  // namespace io::stl
}  // namespace blender
