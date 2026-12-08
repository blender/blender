/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "testing/testing.h"

#include "DNA_material_types.h"
#include "DNA_mesh_types.h"
#include "DNA_object_types.h"

#include "BKE_gtest_base.hh"
#include "BKE_lib_id.hh"
#include "BKE_main.hh"
#include "BKE_material.hh"
#include "BKE_mesh.h"
#include "BKE_mesh.hh"
#include "BKE_object.hh"

namespace blender::bke::tests {

class ObjectToMeshTest : public BlenderGTestBase {
 public:
  Main *bmain = nullptr;
  Object *object = nullptr;
  Mesh *mesh = nullptr;
  Material *data_material_0 = nullptr;
  Material *data_material_1 = nullptr;
  Material *object_material = nullptr;

  void SetUp() override
  {
    bmain = BKE_main_new();
    mesh = BKE_mesh_add(bmain, "Mesh");
    object = BKE_object_add_only_object(bmain, OB_MESH, "Object");
    object->data = &mesh->id;

    data_material_0 = BKE_material_add(bmain, "DataMaterial0");
    data_material_1 = BKE_material_add(bmain, "DataMaterial1");
    object_material = BKE_material_add(bmain, "ObjectMaterial");

    BKE_object_material_assign(bmain, object, data_material_0, 1, BKE_MAT_ASSIGN_OBDATA);
    BKE_object_material_assign(bmain, object, data_material_1, 2, BKE_MAT_ASSIGN_OBDATA);
  }

  void TearDown() override
  {
    BKE_main_free(bmain);
  }
};

/* Slots linked to the object must resolve to the object material, not the mesh data one. */
TEST_F(ObjectToMeshTest, object_linked_material_slot)
{
  BKE_object_material_assign(bmain, object, object_material, 2, BKE_MAT_ASSIGN_OBJECT);
  ASSERT_EQ(mesh->totcol, 2);
  ASSERT_EQ(mesh->mat[1], data_material_1);

  Mesh *new_mesh = BKE_mesh_new_from_object(nullptr, object, false, false, false);
  ASSERT_NE(new_mesh, nullptr);
  ASSERT_EQ(new_mesh->totcol, 2);
  EXPECT_EQ(new_mesh->mat[0], data_material_0);
  EXPECT_EQ(new_mesh->mat[1], object_material);

  BKE_id_free(nullptr, new_mesh);
}

/* Without object-linked slots, the materials of the mesh data are kept. */
TEST_F(ObjectToMeshTest, data_linked_material_slots)
{
  Mesh *new_mesh = BKE_mesh_new_from_object(nullptr, object, false, false, false);
  ASSERT_NE(new_mesh, nullptr);
  ASSERT_EQ(new_mesh->totcol, 2);
  EXPECT_EQ(new_mesh->mat[0], data_material_0);
  EXPECT_EQ(new_mesh->mat[1], data_material_1);

  BKE_id_free(nullptr, new_mesh);
}

}  // namespace blender::bke::tests
