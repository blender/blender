/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#include "BKE_attribute.hh"
#include "BKE_mesh.hh"
#include "BKE_mesh_uvselect.hh"

#include "DNA_mesh_types.h"

namespace blender::bke::mesh {

UVSelectTopology UVSelectTopology::from_mesh(const Mesh &mesh)
{
  const AttributeAccessor attributes = mesh.attributes();
  UVSelectTopology topology{};
  topology.faces = mesh.faces();
  topology.corner_verts = mesh.corner_verts();
  topology.corner_edges = mesh.corner_edges();
  topology.corner_to_face = mesh.corner_to_face_map();
  topology.vert_to_corner = mesh.vert_to_corner_map();
  topology.edge_to_corner = mesh.edge_to_corner_map();
  topology.hide_poly = *attributes.lookup<bool>(".hide_poly", AttrDomain::Face);
  if (const StringRef name = mesh.active_uv_map_name(); !name.is_empty()) {
    topology.uv_map = *attributes.lookup<float2>(name, AttrDomain::Corner);
  }
  return topology;
}

}  // namespace blender::bke::mesh
