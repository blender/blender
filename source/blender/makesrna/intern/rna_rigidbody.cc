/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 * \brief RNA property definitions for Rigid Body data-types
 */

#include <cstdlib>
#include <cstring>

#include "BLI_math_base_c.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "DNA_rigidbody_types.h"

#include "WM_types.hh"

namespace blender {

/* roles of objects in RigidBody Sims */
static const EnumPropertyItem rna_enum_rigidbody_object_type_items_data[] = {
    {RBO_TYPE_ACTIVE,
     "ACTIVE",
     0,
     "Active",
     "Object is directly controlled by simulation results"},
    {RBO_TYPE_PASSIVE,
     "PASSIVE",
     0,
     "Passive",
     "Object is directly controlled by animation system"},
};
const Span<EnumPropertyItem> rna_enum_rigidbody_object_type_items =
    rna_enum_rigidbody_object_type_items_data;

/* collision shapes of objects in rigid body sim */
static const EnumPropertyItem rna_enum_rigidbody_object_shape_items_data[] = {
    {RB_SHAPE_BOX,
     "BOX",
     ICON_MESH_CUBE,
     "Box",
     "Box-like shapes (i.e. cubes), including planes (i.e. ground planes)"},
    {RB_SHAPE_SPHERE, "SPHERE", ICON_MESH_UVSPHERE, "Sphere", ""},
    {RB_SHAPE_CAPSULE, "CAPSULE", ICON_MESH_CAPSULE, "Capsule", ""},
    {RB_SHAPE_CYLINDER, "CYLINDER", ICON_MESH_CYLINDER, "Cylinder", ""},
    {RB_SHAPE_CONE, "CONE", ICON_MESH_CONE, "Cone", ""},
    {RB_SHAPE_CONVEXH,
     "CONVEX_HULL",
     ICON_MESH_ICOSPHERE,
     "Convex Hull",
     "A mesh-like surface encompassing (i.e. shrinkwrap over) all vertices (best results with "
     "fewer vertices)"},
    {RB_SHAPE_TRIMESH,
     "MESH",
     ICON_MESH_MONKEY,
     "Mesh",
     "Mesh consisting of triangles only, allowing for more detailed interactions than convex "
     "hulls"},
    {RB_SHAPE_COMPOUND,
     "COMPOUND",
     ICON_MESH_DATA,
     "Compound Parent",
     "Combines all of its direct rigid body children into one rigid object"},
};
const Span<EnumPropertyItem> rna_enum_rigidbody_object_shape_items =
    rna_enum_rigidbody_object_shape_items_data;

/* collision shapes of constraints in rigid body sim */
static const EnumPropertyItem rna_enum_rigidbody_constraint_type_items_data[] = {
    {RBC_TYPE_FIXED, "FIXED", ICON_NONE, "Fixed", "Glue rigid bodies together"},
    {RBC_TYPE_POINT,
     "POINT",
     ICON_NONE,
     "Point",
     "Constrain rigid bodies to move around common pivot point"},
    {RBC_TYPE_HINGE, "HINGE", ICON_NONE, "Hinge", "Restrict rigid body rotation to one axis"},
    {RBC_TYPE_SLIDER,
     "SLIDER",
     ICON_NONE,
     "Slider",
     "Restrict rigid body translation to one axis"},
    {RBC_TYPE_PISTON,
     "PISTON",
     ICON_NONE,
     "Piston",
     "Restrict rigid body translation and rotation to one axis"},
    {RBC_TYPE_6DOF,
     "GENERIC",
     ICON_NONE,
     "Generic",
     "Restrict translation and rotation to specified axes"},
    {RBC_TYPE_6DOF_SPRING,
     "GENERIC_SPRING",
     ICON_NONE,
     "Generic Spring",
     "Restrict translation and rotation to specified axes with springs"},
    {RBC_TYPE_MOTOR, "MOTOR", ICON_NONE, "Motor", "Drive rigid body around or along an axis"},
};
const Span<EnumPropertyItem> rna_enum_rigidbody_constraint_type_items =
    rna_enum_rigidbody_constraint_type_items_data;

/* bullet spring type */
static const EnumPropertyItem rna_enum_rigidbody_constraint_spring_type_items[] = {
    {RBC_SPRING_TYPE1,
     "SPRING1",
     ICON_NONE,
     "Blender 2.7",
     "Spring implementation used in Blender 2.7. Damping is capped at 1.0"},
    {RBC_SPRING_TYPE2,
     "SPRING2",
     ICON_NONE,
     "Blender 2.8",
     "New implementation available since 2.8"},
};

#ifndef RNA_RUNTIME
/* mesh source for collision shape creation */
static const EnumPropertyItem rigidbody_mesh_source_items[] = {
    {RBO_MESH_BASE, "BASE", 0, "Base", "Base mesh"},
    {RBO_MESH_DEFORM, "DEFORM", 0, "Deform", "Deformations (shape keys, deform modifiers)"},
    {RBO_MESH_FINAL, "FINAL", 0, "Final", "All modifiers"},
};
#endif

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "DNA_scene_types.h"

#  ifdef WITH_BULLET
#    include "RBI_api.h"
#  endif

#  include "BKE_rigidbody.h"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "WM_api.hh"

namespace blender {

/* ******************************** */

static void rna_RigidBodyWorld_reset(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  RigidBodyWorld *rbw = static_cast<RigidBodyWorld *>(ptr->data);

  BKE_rigidbody_cache_reset(rbw);
}

static std::optional<std::string> rna_RigidBodyWorld_path(const PointerRNA * /*ptr*/)
{
  return "rigidbody_world";
}

static void rna_RigidBodyWorld_num_solver_iterations_set(PointerRNA *ptr, int value)
{
  RigidBodyWorld *rbw = static_cast<RigidBodyWorld *>(ptr->data);

  rbw->num_solver_iterations = value;

#  ifdef WITH_BULLET
  rbDynamicsWorld *physics_world = BKE_rigidbody_world_physics(rbw);
  if (physics_world) {
    RB_dworld_set_solver_iterations(physics_world, value);
  }
#  endif
}

static void rna_RigidBodyWorld_split_impulse_set(PointerRNA *ptr, bool value)
{
  RigidBodyWorld *rbw = static_cast<RigidBodyWorld *>(ptr->data);

  SET_FLAG_FROM_TEST(rbw->flag, value, RBW_FLAG_USE_SPLIT_IMPULSE);

#  ifdef WITH_BULLET
  rbDynamicsWorld *physics_world = BKE_rigidbody_world_physics(rbw);
  if (physics_world) {
    RB_dworld_set_split_impulse(physics_world, value);
  }
#  endif
}

static void rna_RigidBodyWorld_objects_collection_update(Main *bmain,
                                                         Scene *scene,
                                                         PointerRNA *ptr)
{
  RigidBodyWorld *rbw = static_cast<RigidBodyWorld *>(ptr->data);
  BKE_rigidbody_objects_collection_validate(bmain, scene, rbw);
  rna_RigidBodyWorld_reset(bmain, scene, ptr);
}

static void rna_RigidBodyWorld_constraints_collection_update(Main *bmain,
                                                             Scene *scene,
                                                             PointerRNA *ptr)
{
  RigidBodyWorld *rbw = static_cast<RigidBodyWorld *>(ptr->data);
  BKE_rigidbody_constraints_collection_validate(scene, rbw);
  rna_RigidBodyWorld_reset(bmain, scene, ptr);
}

/* ******************************** */

static void rna_RigidBodyOb_reset(Main * /*bmain*/, Scene *scene, PointerRNA * /*ptr*/)
{
  if (scene != nullptr) {
    RigidBodyWorld *rbw = scene->rigidbody_world;
    BKE_rigidbody_cache_reset(rbw);
  }
}

static void rna_RigidBodyOb_shape_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);

  rna_RigidBodyOb_reset(bmain, scene, ptr);
  DEG_relations_tag_update(bmain);

  WM_main_add_notifier(NC_OBJECT | ND_DRAW, ob);
}

static void rna_RigidBodyOb_shape_reset(Main * /*bmain*/, Scene *scene, PointerRNA *ptr)
{
  if (scene != nullptr) {
    RigidBodyWorld *rbw = scene->rigidbody_world;
    BKE_rigidbody_cache_reset(rbw);
  }

  RigidBodyOb *rbo = static_cast<RigidBodyOb *>(ptr->data);
  if (rbo->shared->physics_shape) {
    rbo->flag |= RBO_FLAG_NEEDS_RESHAPE;
  }
}

static void rna_RigidBodyOb_mesh_source_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);

  rna_RigidBodyOb_reset(bmain, scene, ptr);
  DEG_relations_tag_update(bmain);

  WM_main_add_notifier(NC_OBJECT | ND_DRAW, ob);
}

static std::optional<std::string> rna_RigidBodyOb_path(const PointerRNA * /*ptr*/)
{
  /* NOTE: this hardcoded path should work as long as only Objects have this */
  return "rigid_body";
}

static void rna_RigidBodyOb_type_set(PointerRNA *ptr, int value)
{
  RigidBodyOb *rbo = static_cast<RigidBodyOb *>(ptr->data);

  rbo->type = eRigidBodyOb_Type(value);
  rbo->flag |= RBO_FLAG_NEEDS_VALIDATE;
}

static void rna_RigidBodyOb_shape_set(PointerRNA *ptr, int value)
{
  RigidBodyOb *rbo = static_cast<RigidBodyOb *>(ptr->data);

  rbo->shape = eRigidBody_Shape(value);
  rbo->flag |= RBO_FLAG_NEEDS_VALIDATE;
}

static void rna_RigidBodyOb_disabled_set(PointerRNA *ptr, bool value)
{
  RigidBodyOb *rbo = static_cast<RigidBodyOb *>(ptr->data);

  SET_FLAG_FROM_TEST(rbo->flag, !value, RBO_FLAG_DISABLED);

#  ifdef WITH_BULLET
  /* update kinematic state if necessary - only needed for active bodies */
  if ((rbo->shared->physics_object) && (rbo->type == RBO_TYPE_ACTIVE)) {
    RB_body_set_mass(static_cast<rbRigidBody *>(rbo->shared->physics_object), RBO_GET_MASS(rbo));
    RB_body_set_kinematic_state(static_cast<rbRigidBody *>(rbo->shared->physics_object), !value);
    rbo->flag |= RBO_FLAG_NEEDS_VALIDATE;
  }
#  endif
}

static void rna_RigidBodyOb_mass_set(PointerRNA *ptr, float value)
{
  RigidBodyOb *rbo = static_cast<RigidBodyOb *>(ptr->data);

  rbo->mass = value;

#  ifdef WITH_BULLET
  /* only active bodies need mass update */
  if ((rbo->shared->physics_object) && (rbo->type == RBO_TYPE_ACTIVE)) {
    RB_body_set_mass(static_cast<rbRigidBody *>(rbo->shared->physics_object), RBO_GET_MASS(rbo));
  }
#  endif
}

static void rna_RigidBodyOb_friction_set(PointerRNA *ptr, float value)
{
  RigidBodyOb *rbo = static_cast<RigidBodyOb *>(ptr->data);

  rbo->friction = value;

#  ifdef WITH_BULLET
  if (rbo->shared->physics_object) {
    RB_body_set_friction(static_cast<rbRigidBody *>(rbo->shared->physics_object), value);
  }
#  endif
}

static void rna_RigidBodyOb_restitution_set(PointerRNA *ptr, float value)
{
  RigidBodyOb *rbo = static_cast<RigidBodyOb *>(ptr->data);

  rbo->restitution = value;
#  ifdef WITH_BULLET
  if (rbo->shared->physics_object) {
    RB_body_set_restitution(static_cast<rbRigidBody *>(rbo->shared->physics_object), value);
  }
#  endif
}

static void rna_RigidBodyOb_collision_margin_set(PointerRNA *ptr, float value)
{
  RigidBodyOb *rbo = static_cast<RigidBodyOb *>(ptr->data);

  rbo->margin = value;

#  ifdef WITH_BULLET
  if (rbo->shared->physics_shape) {
    RB_shape_set_margin(static_cast<rbCollisionShape *>(rbo->shared->physics_shape),
                        RBO_GET_MARGIN(rbo));
  }
#  endif
}

static void rna_RigidBodyOb_collision_collections_set(PointerRNA *ptr, const bool *values)
{
  RigidBodyOb *rbo = static_cast<RigidBodyOb *>(ptr->data);
  int i;

  for (i = 0; i < 20; i++) {
    if (values[i]) {
      rbo->col_groups |= (1 << i);
    }
    else {
      rbo->col_groups &= ~(1 << i);
    }
  }
  rbo->flag |= RBO_FLAG_NEEDS_VALIDATE;
}

static void rna_RigidBodyOb_kinematic_state_set(PointerRNA *ptr, bool value)
{
  RigidBodyOb *rbo = static_cast<RigidBodyOb *>(ptr->data);

  SET_FLAG_FROM_TEST(rbo->flag, value, RBO_FLAG_KINEMATIC);

#  ifdef WITH_BULLET
  /* update kinematic state if necessary */
  if (rbo->shared->physics_object) {
    RB_body_set_mass(static_cast<rbRigidBody *>(rbo->shared->physics_object), RBO_GET_MASS(rbo));
    RB_body_set_kinematic_state(static_cast<rbRigidBody *>(rbo->shared->physics_object), value);
    rbo->flag |= RBO_FLAG_NEEDS_VALIDATE;
  }
#  endif
}

static void rna_RigidBodyOb_activation_state_set(PointerRNA *ptr, bool value)
{
  RigidBodyOb *rbo = static_cast<RigidBodyOb *>(ptr->data);

  SET_FLAG_FROM_TEST(rbo->flag, value, RBO_FLAG_USE_DEACTIVATION);

#  ifdef WITH_BULLET
  /* update activation state if necessary - only active bodies can be deactivated */
  if ((rbo->shared->physics_object) && (rbo->type == RBO_TYPE_ACTIVE)) {
    RB_body_set_activation_state(static_cast<rbRigidBody *>(rbo->shared->physics_object), value);
  }
#  endif
}

static void rna_RigidBodyOb_linear_sleepThresh_set(PointerRNA *ptr, float value)
{
  RigidBodyOb *rbo = static_cast<RigidBodyOb *>(ptr->data);

  rbo->lin_sleep_thresh = value;

#  ifdef WITH_BULLET
  /* only active bodies need sleep threshold update */
  if ((rbo->shared->physics_object) && (rbo->type == RBO_TYPE_ACTIVE)) {
    RB_body_set_linear_sleep_thresh(static_cast<rbRigidBody *>(rbo->shared->physics_object),
                                    value);
  }
#  endif
}

static void rna_RigidBodyOb_angular_sleepThresh_set(PointerRNA *ptr, float value)
{
  RigidBodyOb *rbo = static_cast<RigidBodyOb *>(ptr->data);

  rbo->ang_sleep_thresh = value;

#  ifdef WITH_BULLET
  /* only active bodies need sleep threshold update */
  if ((rbo->shared->physics_object) && (rbo->type == RBO_TYPE_ACTIVE)) {
    RB_body_set_angular_sleep_thresh(static_cast<rbRigidBody *>(rbo->shared->physics_object),
                                     value);
  }
#  endif
}

static void rna_RigidBodyOb_linear_damping_set(PointerRNA *ptr, float value)
{
  RigidBodyOb *rbo = static_cast<RigidBodyOb *>(ptr->data);

  rbo->lin_damping = value;

#  ifdef WITH_BULLET
  /* only active bodies need damping update */
  if ((rbo->shared->physics_object) && (rbo->type == RBO_TYPE_ACTIVE)) {
    RB_body_set_linear_damping(static_cast<rbRigidBody *>(rbo->shared->physics_object), value);
  }
#  endif
}

static void rna_RigidBodyOb_angular_damping_set(PointerRNA *ptr, float value)
{
  RigidBodyOb *rbo = static_cast<RigidBodyOb *>(ptr->data);

  rbo->ang_damping = value;

#  ifdef WITH_BULLET
  /* only active bodies need damping update */
  if ((rbo->shared->physics_object) && (rbo->type == RBO_TYPE_ACTIVE)) {
    RB_body_set_angular_damping(static_cast<rbRigidBody *>(rbo->shared->physics_object), value);
  }
#  endif
}

static std::optional<std::string> rna_RigidBodyCon_path(const PointerRNA * /*ptr*/)
{
  /* NOTE: this hardcoded path should work as long as only Objects have this */
  return "rigid_body_constraint";
}

static void rna_RigidBodyCon_type_set(PointerRNA *ptr, int value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->type = eRigidBodyCon_Type(value);
  rbc->flag |= RBC_FLAG_NEEDS_VALIDATE;
}

static void rna_RigidBodyCon_spring_type_set(PointerRNA *ptr, int value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->spring_type = eRigidBodyCon_SpringType(value);
  rbc->flag |= RBC_FLAG_NEEDS_VALIDATE;
}

static void rna_RigidBodyCon_enabled_set(PointerRNA *ptr, bool value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  SET_FLAG_FROM_TEST(rbc->flag, value, RBC_FLAG_ENABLED);

#  ifdef WITH_BULLET
  if (rbc->physics_constraint) {
    RB_constraint_set_enabled(static_cast<rbConstraint *>(rbc->physics_constraint), value);
  }
#  endif
}

static void rna_RigidBodyCon_disable_collisions_set(PointerRNA *ptr, bool value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  SET_FLAG_FROM_TEST(rbc->flag, value, RBC_FLAG_DISABLE_COLLISIONS);

  rbc->flag |= RBC_FLAG_NEEDS_VALIDATE;
}

static void rna_RigidBodyCon_use_breaking_set(PointerRNA *ptr, bool value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  if (value) {
    rbc->flag |= RBC_FLAG_USE_BREAKING;
#  ifdef WITH_BULLET
    if (rbc->physics_constraint) {
      RB_constraint_set_breaking_threshold(static_cast<rbConstraint *>(rbc->physics_constraint),
                                           rbc->breaking_threshold);
    }
#  endif
  }
  else {
    rbc->flag &= ~RBC_FLAG_USE_BREAKING;
#  ifdef WITH_BULLET
    if (rbc->physics_constraint) {
      RB_constraint_set_breaking_threshold(static_cast<rbConstraint *>(rbc->physics_constraint),
                                           FLT_MAX);
    }
#  endif
  }
}

static void rna_RigidBodyCon_breaking_threshold_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->breaking_threshold = value;

#  ifdef WITH_BULLET
  if (rbc->physics_constraint && (rbc->flag & RBC_FLAG_USE_BREAKING)) {
    RB_constraint_set_breaking_threshold(static_cast<rbConstraint *>(rbc->physics_constraint),
                                         value);
  }
#  endif
}

static void rna_RigidBodyCon_override_solver_iterations_set(PointerRNA *ptr, bool value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  if (value) {
    rbc->flag |= RBC_FLAG_OVERRIDE_SOLVER_ITERATIONS;
#  ifdef WITH_BULLET
    if (rbc->physics_constraint) {
      RB_constraint_set_solver_iterations(static_cast<rbConstraint *>(rbc->physics_constraint),
                                          rbc->num_solver_iterations);
    }
#  endif
  }
  else {
    rbc->flag &= ~RBC_FLAG_OVERRIDE_SOLVER_ITERATIONS;
#  ifdef WITH_BULLET
    if (rbc->physics_constraint) {
      RB_constraint_set_solver_iterations(static_cast<rbConstraint *>(rbc->physics_constraint),
                                          -1);
    }
#  endif
  }
}

static void rna_RigidBodyCon_num_solver_iterations_set(PointerRNA *ptr, int value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->num_solver_iterations = value;

#  ifdef WITH_BULLET
  if (rbc->physics_constraint && (rbc->flag & RBC_FLAG_OVERRIDE_SOLVER_ITERATIONS)) {
    RB_constraint_set_solver_iterations(static_cast<rbConstraint *>(rbc->physics_constraint),
                                        value);
  }
#  endif
}

#  ifdef WITH_BULLET
static void rna_RigidBodyCon_do_set_spring_stiffness(RigidBodyCon *rbc,
                                                     float value,
                                                     int flag,
                                                     int axis)
{
  if (rbc->physics_constraint && rbc->type == RBC_TYPE_6DOF_SPRING && (rbc->flag & flag)) {
    switch (rbc->spring_type) {
      case RBC_SPRING_TYPE1:
        RB_constraint_set_stiffness_6dof_spring(
            static_cast<rbConstraint *>(rbc->physics_constraint), axis, value);
        break;
      case RBC_SPRING_TYPE2:
        RB_constraint_set_stiffness_6dof_spring2(
            static_cast<rbConstraint *>(rbc->physics_constraint), axis, value);
        break;
    }
  }
}
#  endif

static void rna_RigidBodyCon_spring_stiffness_x_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->spring_stiffness_x = value;

#  ifdef WITH_BULLET
  rna_RigidBodyCon_do_set_spring_stiffness(rbc, value, RBC_FLAG_USE_SPRING_X, RB_LIMIT_LIN_X);
#  endif
}

static void rna_RigidBodyCon_spring_stiffness_y_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->spring_stiffness_y = value;

#  ifdef WITH_BULLET
  rna_RigidBodyCon_do_set_spring_stiffness(rbc, value, RBC_FLAG_USE_SPRING_Y, RB_LIMIT_LIN_Y);
#  endif
}

static void rna_RigidBodyCon_spring_stiffness_z_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->spring_stiffness_z = value;

#  ifdef WITH_BULLET
  rna_RigidBodyCon_do_set_spring_stiffness(rbc, value, RBC_FLAG_USE_SPRING_Z, RB_LIMIT_LIN_Z);
#  endif
}

static void rna_RigidBodyCon_spring_stiffness_ang_x_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->spring_stiffness_ang_x = value;

#  ifdef WITH_BULLET
  rna_RigidBodyCon_do_set_spring_stiffness(rbc, value, RBC_FLAG_USE_SPRING_ANG_X, RB_LIMIT_ANG_X);
#  endif
}

static void rna_RigidBodyCon_spring_stiffness_ang_y_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->spring_stiffness_ang_y = value;

#  ifdef WITH_BULLET
  rna_RigidBodyCon_do_set_spring_stiffness(rbc, value, RBC_FLAG_USE_SPRING_ANG_Y, RB_LIMIT_ANG_Y);
#  endif
}

static void rna_RigidBodyCon_spring_stiffness_ang_z_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->spring_stiffness_ang_z = value;

#  ifdef WITH_BULLET
  rna_RigidBodyCon_do_set_spring_stiffness(rbc, value, RBC_FLAG_USE_SPRING_ANG_Z, RB_LIMIT_ANG_Z);
#  endif
}

#  ifdef WITH_BULLET
static void rna_RigidBodyCon_do_set_spring_damping(RigidBodyCon *rbc,
                                                   float value,
                                                   int flag,
                                                   int axis)
{
  if (rbc->physics_constraint && rbc->type == RBC_TYPE_6DOF_SPRING && (rbc->flag & flag)) {
    switch (rbc->spring_type) {
      case RBC_SPRING_TYPE1:
        RB_constraint_set_damping_6dof_spring(
            static_cast<rbConstraint *>(rbc->physics_constraint), axis, value);
        break;
      case RBC_SPRING_TYPE2:
        RB_constraint_set_damping_6dof_spring2(
            static_cast<rbConstraint *>(rbc->physics_constraint), axis, value);
        break;
    }
  }
}
#  endif

static void rna_RigidBodyCon_spring_damping_x_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->spring_damping_x = value;

#  ifdef WITH_BULLET
  rna_RigidBodyCon_do_set_spring_damping(rbc, value, RBC_FLAG_USE_SPRING_X, RB_LIMIT_LIN_X);
#  endif
}

static void rna_RigidBodyCon_spring_damping_y_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->spring_damping_y = value;
#  ifdef WITH_BULLET
  rna_RigidBodyCon_do_set_spring_damping(rbc, value, RBC_FLAG_USE_SPRING_Y, RB_LIMIT_LIN_Y);
#  endif
}

static void rna_RigidBodyCon_spring_damping_z_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->spring_damping_z = value;
#  ifdef WITH_BULLET
  rna_RigidBodyCon_do_set_spring_damping(rbc, value, RBC_FLAG_USE_SPRING_Z, RB_LIMIT_LIN_Z);
#  endif
}

static void rna_RigidBodyCon_spring_damping_ang_x_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->spring_damping_ang_x = value;

#  ifdef WITH_BULLET
  rna_RigidBodyCon_do_set_spring_damping(rbc, value, RBC_FLAG_USE_SPRING_ANG_X, RB_LIMIT_ANG_X);
#  endif
}

static void rna_RigidBodyCon_spring_damping_ang_y_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->spring_damping_ang_y = value;
#  ifdef WITH_BULLET
  rna_RigidBodyCon_do_set_spring_damping(rbc, value, RBC_FLAG_USE_SPRING_ANG_Y, RB_LIMIT_ANG_Y);
#  endif
}

static void rna_RigidBodyCon_spring_damping_ang_z_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->spring_damping_ang_z = value;
#  ifdef WITH_BULLET
  rna_RigidBodyCon_do_set_spring_damping(rbc, value, RBC_FLAG_USE_SPRING_ANG_Z, RB_LIMIT_ANG_Z);
#  endif
}

static void rna_RigidBodyCon_motor_lin_max_impulse_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->motor_lin_max_impulse = value;

#  ifdef WITH_BULLET
  if (rbc->physics_constraint && rbc->type == RBC_TYPE_MOTOR) {
    RB_constraint_set_max_impulse_motor(
        static_cast<rbConstraint *>(rbc->physics_constraint), value, rbc->motor_ang_max_impulse);
  }
#  endif
}

static void rna_RigidBodyCon_use_motor_lin_set(PointerRNA *ptr, bool value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  SET_FLAG_FROM_TEST(rbc->flag, value, RBC_FLAG_USE_MOTOR_LIN);

#  ifdef WITH_BULLET
  if (rbc->physics_constraint) {
    RB_constraint_set_enable_motor(static_cast<rbConstraint *>(rbc->physics_constraint),
                                   rbc->flag & RBC_FLAG_USE_MOTOR_LIN,
                                   rbc->flag & RBC_FLAG_USE_MOTOR_ANG);
  }
#  endif
}

static void rna_RigidBodyCon_use_motor_ang_set(PointerRNA *ptr, bool value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  SET_FLAG_FROM_TEST(rbc->flag, value, RBC_FLAG_USE_MOTOR_ANG);

#  ifdef WITH_BULLET
  if (rbc->physics_constraint) {
    RB_constraint_set_enable_motor(static_cast<rbConstraint *>(rbc->physics_constraint),
                                   rbc->flag & RBC_FLAG_USE_MOTOR_LIN,
                                   rbc->flag & RBC_FLAG_USE_MOTOR_ANG);
  }
#  endif
}

static void rna_RigidBodyCon_motor_lin_target_velocity_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->motor_lin_target_velocity = value;

#  ifdef WITH_BULLET
  if (rbc->physics_constraint && rbc->type == RBC_TYPE_MOTOR) {
    RB_constraint_set_target_velocity_motor(static_cast<rbConstraint *>(rbc->physics_constraint),
                                            value,
                                            rbc->motor_ang_target_velocity);
  }
#  endif
}

static void rna_RigidBodyCon_motor_ang_max_impulse_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->motor_ang_max_impulse = value;

#  ifdef WITH_BULLET
  if (rbc->physics_constraint && rbc->type == RBC_TYPE_MOTOR) {
    RB_constraint_set_max_impulse_motor(
        static_cast<rbConstraint *>(rbc->physics_constraint), rbc->motor_lin_max_impulse, value);
  }
#  endif
}

static void rna_RigidBodyCon_motor_ang_target_velocity_set(PointerRNA *ptr, float value)
{
  RigidBodyCon *rbc = static_cast<RigidBodyCon *>(ptr->data);

  rbc->motor_ang_target_velocity = value;

#  ifdef WITH_BULLET
  if (rbc->physics_constraint && rbc->type == RBC_TYPE_MOTOR) {
    RB_constraint_set_target_velocity_motor(static_cast<rbConstraint *>(rbc->physics_constraint),
                                            rbc->motor_lin_target_velocity,
                                            value);
  }
#  endif
}

/* Sweep test */
static void rna_RigidBodyWorld_convex_sweep_test(RigidBodyWorld *rbw,
                                                 ReportList *reports,
                                                 Object *object,
                                                 const float ray_start[3],
                                                 const float ray_end[3],
                                                 float r_location[3],
                                                 float r_hitpoint[3],
                                                 float r_normal[3],
                                                 int *r_hit)
{
#  ifdef WITH_BULLET
  RigidBodyOb *rob = object->rigidbody_object;
  rbDynamicsWorld *physics_world = BKE_rigidbody_world_physics(rbw);

  if (physics_world != nullptr && rob->shared->physics_object != nullptr) {
    RB_world_convex_sweep_test(physics_world,
                               static_cast<rbRigidBody *>(rob->shared->physics_object),
                               ray_start,
                               ray_end,
                               r_location,
                               r_hitpoint,
                               r_normal,
                               r_hit);
    if (*r_hit == -2) {
      BKE_report(reports,
                 RPT_ERROR,
                 "A non convex collision shape was passed to the function, use only convex "
                 "collision shapes");
    }
  }
  else {
    *r_hit = -1;
    BKE_report(reports,
               RPT_ERROR,
               "Rigidbody world was not properly initialized, need to step the simulation first");
  }
#  else
  UNUSED_VARS(rbw, reports, object, ray_start, ray_end, r_location, r_hitpoint, r_normal, r_hit);
#  endif
}

static PointerRNA rna_RigidBodyWorld_PointCache_get(PointerRNA *ptr)
{
  RigidBodyWorld *rbw = static_cast<RigidBodyWorld *>(ptr->data);
  return RNA_pointer_create_with_parent(*ptr, RNA_PointCache, rbw->shared->pointcache);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_rigidbody_world(BlenderRNA *brna)
{

  rna::StructBuilder srna = rna::add_struct(brna, "RigidBodyWorld");
  srna.sdna("RigidBodyWorld")
      .label("Rigid Body World")
      .description("Self-contained rigid body simulation environment and settings")
      .path_func("rna_RigidBodyWorld_path");

  /* groups */
  srna.add_pointer("collection")
      .struct_type("Collection")
      .sdna("group")
      .editable()
      .id_self_check()
      .id_refcount()
      .overridable_library()
      .label("Collection")
      .description("Collection containing objects participating in this simulation")
      .update(NC_SCENE, "rna_RigidBodyWorld_objects_collection_update");

  srna.add_pointer("constraints")
      .struct_type("Collection")
      .editable()
      .id_self_check()
      .id_refcount()
      .overridable_library()
      .label("Constraints")
      .description("Collection containing rigid body constraint objects")
      .update(NC_SCENE, "rna_RigidBodyWorld_constraints_collection_update");

  /* booleans */
  srna.add_bool("enabled")
      .sdna_negative("flag", RBW_FLAG_MUTED)
      .label("Enabled")
      .description("Simulation will be evaluated")
      .update(NC_SCENE);

  /* time scale */
  srna.add_float("time_scale")
      .sdna("time_scale")
      .range(0.0f, 100.0f)
      .soft_range(0.0f, 10.0f)
      .step(1)
      .default_value(1.0f)
      .label("Time Scale")
      .description("Change the speed of the simulation")
      .update(NC_SCENE, "rna_RigidBodyWorld_reset");

  /* timestep */
  srna.add_int("substeps_per_frame")
      .sdna("substeps_per_frame")
      .range(1, SHRT_MAX)
      .soft_range(1, 1000)
      .default_value(10)
      .label("Substeps Per Frame")
      .description(
          "Number of simulation steps taken per frame (higher values are more accurate "
          "but slower)")
      .update(NC_SCENE, "rna_RigidBodyWorld_reset");

  /* constraint solver iterations */
  srna.add_int("solver_iterations")
      .sdna("num_solver_iterations")
      .range(1, 1000)
      .soft_range(10, 100)
      .default_value(10)
      .funcs(nullptr, "rna_RigidBodyWorld_num_solver_iterations_set")
      .label("Solver Iterations")
      .description(
          "Number of constraint solver iterations made per simulation step (higher values are "
          "more "
          "accurate but slower)")
      .update(NC_SCENE, "rna_RigidBodyWorld_reset");

  /* split impulse */
  srna.add_bool("use_split_impulse")
      .sdna("flag", RBW_FLAG_USE_SPLIT_IMPULSE)
      .funcs(nullptr, "rna_RigidBodyWorld_split_impulse_set")
      .label("Split Impulse")
      .description(
          "Reduce extra velocity that can build up when objects collide (lowers simulation "
          "stability a little so use only when necessary)")
      .update(NC_SCENE, "rna_RigidBodyWorld_reset");

  /* cache */
  srna.add_pointer("point_cache")
      .never_null()
      .funcs("rna_RigidBodyWorld_PointCache_get")
      .struct_type("PointCache")
      .label("Point Cache");

  /* effector weights */
  srna.add_pointer("effector_weights")
      .struct_type("EffectorWeights")
      .editable(false)
      .overridable_library()
      .label("Effector Weights");

  /* Sweep test */
  rna::FunctionBuilder func = srna.add_function("convex_sweep_test",
                                                "rna_RigidBodyWorld_convex_sweep_test");
  func.description("Sweep test convex rigidbody against the current rigidbody world")
      .use_reports();
  func.add_pointer("object")
      .struct_type("Object")
      .label("")
      .description("Rigidbody object with a convex collision shape")
      .never_null()
      .required();
  /* ray start and end */
  func.add_float_array("start", 3, PROP_XYZ)
      .label("")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .required();
  func.add_float_array("end", 3, PROP_XYZ)
      .label("")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .required();
  func.add_float_array("object_location", 3, PROP_XYZ)
      .label("Location")
      .description("The hit location of this sweep test")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .function_output();
  func.add_float_array("hitpoint", 3, PROP_XYZ)
      .label("Hitpoint")
      .description("The hit location of this sweep test")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .function_output();
  func.add_float_array("normal", 3, PROP_XYZ)
      .label("Normal")
      .description("The face normal at the sweep test hit location")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .function_output();
  func.add_int("has_hit")
      .label("")
      .description("If the function has found collision point, value is 1, otherwise 0")
      .soft_range(0, 0)
      .function_output();
}

static void rna_def_rigidbody_object(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "RigidBodyObject");
  srna.sdna("RigidBodyOb")
      .label("Rigid Body Object")
      .description("Settings for object participating in Rigid Body Simulation")
      .path_func("rna_RigidBodyOb_path");

  /* Enums */
  srna.add_enum("type")
      .sdna("type")
      .items(rna_enum_rigidbody_object_type_items)
      .funcs(nullptr, "rna_RigidBodyOb_type_set")
      .label("Type")
      .description("Role of object in Rigid Body Simulations")
      .animatable(false)
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  srna.add_enum("mesh_source")
      .sdna("mesh_source")
      .items(rigidbody_mesh_source_items)
      .label("Mesh Source")
      .description("Source of the mesh used to create collision shape")
      .animatable(false)
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_mesh_source_update");

  /* booleans */
  srna.add_bool("enabled")
      .sdna_negative("flag", RBO_FLAG_DISABLED)
      .funcs(nullptr, "rna_RigidBodyOb_disabled_set")
      .label("Enabled")
      .description("Rigid Body actively participates to the simulation")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  srna.add_enum("collision_shape")
      .sdna("shape")
      .items(rna_enum_rigidbody_object_shape_items)
      .funcs(nullptr, "rna_RigidBodyOb_shape_set")
      .label("Collision Shape")
      .description("Collision Shape of object in Rigid Body Simulations")
      .animatable(false)
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_shape_update");

  srna.add_bool("kinematic")
      .sdna("flag", RBO_FLAG_KINEMATIC)
      .funcs(nullptr, "rna_RigidBodyOb_kinematic_state_set")
      .label("Kinematic")
      .description("Allow rigid body to be controlled by the animation system")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  srna.add_bool("use_deform")
      .sdna("flag", RBO_FLAG_USE_DEFORM)
      .label("Deforming")
      .description("Rigid body deforms during simulation")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  /* Physics Parameters */
  srna.add_float("mass", PROP_MASS)
      .sdna("mass")
      .range(0.001f, FLT_MAX) /* range must always be positive (and non-zero) */
      .default_value(1.0f)
      .funcs(nullptr, "rna_RigidBodyOb_mass_set")
      .label("Mass")
      .description("How much the object 'weighs' irrespective of gravity")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  /* Dynamics Parameters - Activation */
  /* TODO: define and figure out how to implement these. */

  /* Dynamics Parameters - Deactivation */
  srna.add_bool("use_deactivation")
      .sdna("flag", RBO_FLAG_USE_DEACTIVATION)
      .default_value(true)
      .funcs(nullptr, "rna_RigidBodyOb_activation_state_set")
      .label("Enable Deactivation")
      .description(
          "Enable deactivation of resting rigid bodies (increases performance and stability "
          "but can cause glitches)")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  srna.add_bool("use_start_deactivated")
      .sdna("flag", RBO_FLAG_START_DEACTIVATED)
      .label("Start Deactivated")
      .description("Deactivate rigid body at the start of the simulation")
      .animatable(false)
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  srna.add_float("deactivate_linear_velocity", PropertySubType(PROP_UNIT_VELOCITY))
      .sdna("lin_sleep_thresh")
      .range(FLT_MIN, FLT_MAX) /* range must always be positive (and non-zero) */
      .default_value(0.4f)
      .funcs(nullptr, "rna_RigidBodyOb_linear_sleepThresh_set")
      .label("Linear Velocity Deactivation Threshold")
      .description("Linear Velocity below which simulation stops simulating object")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  srna.add_float("deactivate_angular_velocity", PropertySubType(PROP_UNIT_VELOCITY))
      .sdna("ang_sleep_thresh")
      .range(FLT_MIN, FLT_MAX) /* range must always be positive (and non-zero) */
      .default_value(0.5f)
      .funcs(nullptr, "rna_RigidBodyOb_angular_sleepThresh_set")
      .label("Angular Velocity Deactivation Threshold")
      .description("Angular Velocity below which simulation stops simulating object")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  /* Dynamics Parameters - Damping Parameters */
  srna.add_float("linear_damping", PROP_FACTOR)
      .sdna("lin_damping")
      .range(0.0f, 1.0f)
      .default_value(0.04f)
      .funcs(nullptr, "rna_RigidBodyOb_linear_damping_set")
      .label("Linear Damping")
      .description("Amount of linear velocity that is lost over time")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  srna.add_float("angular_damping", PROP_FACTOR)
      .sdna("ang_damping")
      .range(0.0f, 1.0f)
      .default_value(0.1f)
      .funcs(nullptr, "rna_RigidBodyOb_angular_damping_set")
      .label("Angular Damping")
      .description("Amount of angular velocity that is lost over time")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  /* Collision Parameters - Surface Parameters */
  srna.add_float("friction", PROP_FACTOR)
      .sdna("friction")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(1)
      .default_value(0.5f)
      .funcs(nullptr, "rna_RigidBodyOb_friction_set")
      .label("Friction")
      .description("Resistance of object to movement")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  srna.add_float("restitution", PROP_FACTOR)
      .sdna("restitution")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(1)
      .default_value(0.0f)
      .funcs(nullptr, "rna_RigidBodyOb_restitution_set")
      .label("Bounciness")
      .description(
          "Tendency of object to bounce after colliding with another "
          "(0 = stays still, 1 = perfectly elastic)")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  /* Collision Parameters - Sensitivity */
  srna.add_bool("use_margin")
      .sdna("flag", RBO_FLAG_USE_MARGIN)
      .default_value(false)
      .label("Collision Margin")
      .description("Use custom collision margin (some shapes will have a visible gap around them)")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_shape_reset");

  srna.add_float("collision_margin", PropertySubType(PROP_UNIT_LENGTH))
      .sdna("margin")
      .range(0.0f, 1.0f)
      .step(0.01)
      .default_value(0.04f)
      .funcs(nullptr, "rna_RigidBodyOb_collision_margin_set")
      .label("Collision Margin")
      .description(
          "Threshold of distance near surface where collisions are still considered "
          "(best results when non-zero)")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_shape_reset");

  srna.add_bool_array("collision_collections", 20, PROP_LAYER_MEMBER)
      .sdna_bitset("col_groups", 1 << 0)
      .funcs(nullptr, "rna_RigidBodyOb_collision_collections_set")
      .label("Collision Collections")
      .description("Collision collections rigid body belongs to")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset")
      .library_editable();
}

static void rna_def_rigidbody_constraint(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "RigidBodyConstraint");
  srna.sdna("RigidBodyCon")
      .label("Rigid Body Constraint")
      .description("Constraint influencing Objects inside Rigid Body Simulation")
      .path_func("rna_RigidBodyCon_path");

  /* Enums */
  srna.add_enum("type")
      .sdna("type")
      .items(rna_enum_rigidbody_constraint_type_items)
      .funcs(nullptr, "rna_RigidBodyCon_type_set")
      .label("Type")
      .description("Type of Rigid Body Constraint")
      .animatable(false)
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  srna.add_enum("spring_type")
      .sdna("spring_type")
      .items(rna_enum_rigidbody_constraint_spring_type_items)
      .funcs(nullptr, "rna_RigidBodyCon_spring_type_set")
      .label("Spring Type")
      .description("Which implementation of spring to use")
      .animatable(false)
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  srna.add_bool("enabled")
      .sdna("flag", RBC_FLAG_ENABLED)
      .funcs(nullptr, "rna_RigidBodyCon_enabled_set")
      .label("Enabled")
      .description("Enable this constraint")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  srna.add_bool("disable_collisions")
      .sdna("flag", RBC_FLAG_DISABLE_COLLISIONS)
      .funcs(nullptr, "rna_RigidBodyCon_disable_collisions_set")
      .label("Disable Collisions")
      .description("Disable collisions between constrained rigid bodies")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  srna.add_pointer("object1")
      .sdna("ob1")
      .editable()
      .overridable_library()
      .label("Object 1")
      .description("First Rigid Body Object to be constrained")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  srna.add_pointer("object2")
      .sdna("ob2")
      .editable()
      .overridable_library()
      .label("Object 2")
      .description("Second Rigid Body Object to be constrained")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  /* Breaking Threshold */
  srna.add_bool("use_breaking")
      .sdna("flag", RBC_FLAG_USE_BREAKING)
      .funcs(nullptr, "rna_RigidBodyCon_use_breaking_set")
      .label("Breakable")
      .description("Constraint can be broken if it receives an impulse above the threshold")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  srna.add_float("breaking_threshold")
      .sdna("breaking_threshold")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1000.0f)
      .step(100.0)
      .precision(2)
      .default_value(10.0f)
      .funcs(nullptr, "rna_RigidBodyCon_breaking_threshold_set")
      .label("Breaking Threshold")
      .description("Impulse threshold that must be reached for the constraint to break")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  /* Solver Iterations */
  srna.add_bool("use_override_solver_iterations")
      .sdna("flag", RBC_FLAG_OVERRIDE_SOLVER_ITERATIONS)
      .funcs(nullptr, "rna_RigidBodyCon_override_solver_iterations_set")
      .label("Override Solver Iterations")
      .description("Override the number of solver iterations for this constraint")
      .update(NC_OBJECT | ND_POINTCACHE, "rna_RigidBodyOb_reset");

  srna.add_int("solver_iterations")
      .sdna("num_solver_iterations")
      .range(1, 1000)
      .soft_range(1, 100)
      .default_value(10)
      .funcs(nullptr, "rna_RigidBodyCon_num_solver_iterations_set")
      .label("Solver Iterations")
      .description(
          "Number of constraint solver iterations made per simulation step (higher values are "
          "more "
          "accurate but slower)")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  /* Limits */
  srna.add_bool("use_limit_lin_x")
      .sdna("flag", RBC_FLAG_USE_LIMIT_LIN_X)
      .label("X Axis")
      .description("Limit translation on X axis")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_bool("use_limit_lin_y")
      .sdna("flag", RBC_FLAG_USE_LIMIT_LIN_Y)
      .label("Y Axis")
      .description("Limit translation on Y axis")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_bool("use_limit_lin_z")
      .sdna("flag", RBC_FLAG_USE_LIMIT_LIN_Z)
      .label("Z Axis")
      .description("Limit translation on Z axis")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_bool("use_limit_ang_x")
      .sdna("flag", RBC_FLAG_USE_LIMIT_ANG_X)
      .label("X Angle")
      .description("Limit rotation around X axis")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_bool("use_limit_ang_y")
      .sdna("flag", RBC_FLAG_USE_LIMIT_ANG_Y)
      .label("Y Angle")
      .description("Limit rotation around Y axis")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_bool("use_limit_ang_z")
      .sdna("flag", RBC_FLAG_USE_LIMIT_ANG_Z)
      .label("Z Angle")
      .description("Limit rotation around Z axis")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_bool("use_spring_x")
      .sdna("flag", RBC_FLAG_USE_SPRING_X)
      .label("X Spring")
      .description("Enable spring on X axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_bool("use_spring_y")
      .sdna("flag", RBC_FLAG_USE_SPRING_Y)
      .label("Y Spring")
      .description("Enable spring on Y axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_bool("use_spring_z")
      .sdna("flag", RBC_FLAG_USE_SPRING_Z)
      .label("Z Spring")
      .description("Enable spring on Z axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_bool("use_spring_ang_x")
      .sdna("flag", RBC_FLAG_USE_SPRING_ANG_X)
      .label("X Angle Spring")
      .description("Enable spring on X rotational axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_bool("use_spring_ang_y")
      .sdna("flag", RBC_FLAG_USE_SPRING_ANG_Y)
      .label("Y Angle Spring")
      .description("Enable spring on Y rotational axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_bool("use_spring_ang_z")
      .sdna("flag", RBC_FLAG_USE_SPRING_ANG_Z)
      .label("Z Angle Spring")
      .description("Enable spring on Z rotational axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_bool("use_motor_lin")
      .sdna("flag", RBC_FLAG_USE_MOTOR_LIN)
      .funcs(nullptr, "rna_RigidBodyCon_use_motor_lin_set")
      .label("Linear Motor")
      .description("Enable linear motor")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_bool("use_motor_ang")
      .sdna("flag", RBC_FLAG_USE_MOTOR_ANG)
      .funcs(nullptr, "rna_RigidBodyCon_use_motor_ang_set")
      .label("Angular Motor")
      .description("Enable angular motor")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("limit_lin_x_lower", PropertySubType(PROP_UNIT_LENGTH))
      .sdna("limit_lin_x_lower")
      .default_value(-1.0f)
      .label("Lower X Limit")
      .description("Lower limit of X axis translation")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_float("limit_lin_x_upper", PropertySubType(PROP_UNIT_LENGTH))
      .sdna("limit_lin_x_upper")
      .default_value(1.0f)
      .label("Upper X Limit")
      .description("Upper limit of X axis translation")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_float("limit_lin_y_lower", PropertySubType(PROP_UNIT_LENGTH))
      .sdna("limit_lin_y_lower")
      .default_value(-1.0f)
      .label("Lower Y Limit")
      .description("Lower limit of Y axis translation")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_float("limit_lin_y_upper", PropertySubType(PROP_UNIT_LENGTH))
      .sdna("limit_lin_y_upper")
      .default_value(1.0f)
      .label("Upper Y Limit")
      .description("Upper limit of Y axis translation")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_float("limit_lin_z_lower", PropertySubType(PROP_UNIT_LENGTH))
      .sdna("limit_lin_z_lower")
      .default_value(-1.0f)
      .label("Lower Z Limit")
      .description("Lower limit of Z axis translation")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_float("limit_lin_z_upper", PropertySubType(PROP_UNIT_LENGTH))
      .sdna("limit_lin_z_upper")
      .default_value(1.0f)
      .label("Upper Z Limit")
      .description("Upper limit of Z axis translation")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_float("limit_ang_x_lower", PROP_ANGLE)
      .sdna("limit_ang_x_lower")
      .range(-M_PI * 2, M_PI * 2)
      .default_value(-M_PI_4)
      .label("Lower X Angle Limit")
      .description("Lower limit of X axis rotation")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_float("limit_ang_x_upper", PROP_ANGLE)
      .sdna("limit_ang_x_upper")
      .range(-M_PI * 2, M_PI * 2)
      .default_value(M_PI_4)
      .label("Upper X Angle Limit")
      .description("Upper limit of X axis rotation")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_float("limit_ang_y_lower", PROP_ANGLE)
      .sdna("limit_ang_y_lower")
      .range(-M_PI * 2, M_PI * 2)
      .default_value(-M_PI_4)
      .label("Lower Y Angle Limit")
      .description("Lower limit of Y axis rotation")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_float("limit_ang_y_upper", PROP_ANGLE)
      .sdna("limit_ang_y_upper")
      .range(-M_PI * 2, M_PI * 2)
      .default_value(M_PI_4)
      .label("Upper Y Angle Limit")
      .description("Upper limit of Y axis rotation")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_float("limit_ang_z_lower", PROP_ANGLE)
      .sdna("limit_ang_z_lower")
      .range(-M_PI * 2, M_PI * 2)
      .default_value(-M_PI_4)
      .label("Lower Z Angle Limit")
      .description("Lower limit of Z axis rotation")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_float("limit_ang_z_upper", PROP_ANGLE)
      .sdna("limit_ang_z_upper")
      .range(-M_PI * 2, M_PI * 2)
      .default_value(M_PI_4)
      .label("Upper Z Angle Limit")
      .description("Upper limit of Z axis rotation")
      .update(NC_OBJECT | ND_DRAW, "rna_RigidBodyOb_reset");

  srna.add_float("spring_stiffness_x")
      .sdna("spring_stiffness_x")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 100.0f)
      .step(1)
      .default_value(10.0f)
      .funcs(nullptr, "rna_RigidBodyCon_spring_stiffness_x_set")
      .label("X Axis Stiffness")
      .description("Stiffness on the X axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("spring_stiffness_y")
      .sdna("spring_stiffness_y")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 100.0f)
      .step(1)
      .default_value(10.0f)
      .funcs(nullptr, "rna_RigidBodyCon_spring_stiffness_y_set")
      .label("Y Axis Stiffness")
      .description("Stiffness on the Y axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("spring_stiffness_z")
      .sdna("spring_stiffness_z")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 100.0f)
      .step(1)
      .default_value(10.0f)
      .funcs(nullptr, "rna_RigidBodyCon_spring_stiffness_z_set")
      .label("Z Axis Stiffness")
      .description("Stiffness on the Z axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("spring_stiffness_ang_x")
      .sdna("spring_stiffness_ang_x")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 100.0f)
      .step(1)
      .default_value(10.0f)
      .funcs(nullptr, "rna_RigidBodyCon_spring_stiffness_ang_x_set")
      .label("X Angle Stiffness")
      .description("Stiffness on the X rotational axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("spring_stiffness_ang_y")
      .sdna("spring_stiffness_ang_y")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 100.0f)
      .step(1)
      .default_value(10.0f)
      .funcs(nullptr, "rna_RigidBodyCon_spring_stiffness_ang_y_set")
      .label("Y Angle Stiffness")
      .description("Stiffness on the Y rotational axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("spring_stiffness_ang_z")
      .sdna("spring_stiffness_ang_z")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 100.0f)
      .step(1)
      .default_value(10.0f)
      .funcs(nullptr, "rna_RigidBodyCon_spring_stiffness_ang_z_set")
      .label("Z Angle Stiffness")
      .description("Stiffness on the Z rotational axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("spring_damping_x")
      .sdna("spring_damping_x")
      .range(0.0f, FLT_MAX)
      .default_value(0.5f)
      .funcs(nullptr, "rna_RigidBodyCon_spring_damping_x_set")
      .label("Damping X")
      .description("Damping on the X axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("spring_damping_y")
      .sdna("spring_damping_y")
      .range(0.0f, FLT_MAX)
      .default_value(0.5f)
      .funcs(nullptr, "rna_RigidBodyCon_spring_damping_y_set")
      .label("Damping Y")
      .description("Damping on the Y axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("spring_damping_z")
      .sdna("spring_damping_z")
      .range(0.0f, FLT_MAX)
      .default_value(0.5f)
      .funcs(nullptr, "rna_RigidBodyCon_spring_damping_z_set")
      .label("Damping Z")
      .description("Damping on the Z axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("spring_damping_ang_x")
      .sdna("spring_damping_ang_x")
      .range(0.0f, FLT_MAX)
      .default_value(0.5f)
      .funcs(nullptr, "rna_RigidBodyCon_spring_damping_ang_x_set")
      .label("Damping X Angle")
      .description("Damping on the X rotational axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("spring_damping_ang_y")
      .sdna("spring_damping_ang_y")
      .range(0.0f, FLT_MAX)
      .default_value(0.5f)
      .funcs(nullptr, "rna_RigidBodyCon_spring_damping_ang_y_set")
      .label("Damping Y Angle")
      .description("Damping on the Y rotational axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("spring_damping_ang_z")
      .sdna("spring_damping_ang_z")
      .range(0.0f, FLT_MAX)
      .default_value(0.5f)
      .funcs(nullptr, "rna_RigidBodyCon_spring_damping_ang_z_set")
      .label("Damping Z Angle")
      .description("Damping on the Z rotational axis")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("motor_lin_target_velocity", PropertySubType(PROP_UNIT_VELOCITY))
      .sdna("motor_lin_target_velocity")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-100.0f, 100.0f)
      .step(1)
      .default_value(1.0f)
      .funcs(nullptr, "rna_RigidBodyCon_motor_lin_target_velocity_set")
      .label("Target Velocity")
      .description("Target linear motor velocity")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("motor_lin_max_impulse")
      .sdna("motor_lin_max_impulse")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 100.0f)
      .step(1)
      .default_value(1.0f)
      .funcs(nullptr, "rna_RigidBodyCon_motor_lin_max_impulse_set")
      .label("Max Impulse")
      .description("Maximum linear motor impulse")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("motor_ang_target_velocity")
      .sdna("motor_ang_target_velocity")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-100.0f, 100.0f)
      .step(1)
      .default_value(1.0f)
      .funcs(nullptr, "rna_RigidBodyCon_motor_ang_target_velocity_set")
      .label("Target Velocity")
      .description("Target angular motor velocity")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");

  srna.add_float("motor_ang_max_impulse")
      .sdna("motor_ang_max_impulse")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 100.0f)
      .step(1)
      .default_value(1.0f)
      .funcs(nullptr, "rna_RigidBodyCon_motor_ang_max_impulse_set")
      .label("Max Impulse")
      .description("Maximum angular motor impulse")
      .update(NC_OBJECT, "rna_RigidBodyOb_reset");
}

void RNA_def_rigidbody(BlenderRNA *brna)
{
  rna_def_rigidbody_world(brna);
  rna_def_rigidbody_object(brna);
  rna_def_rigidbody_constraint(brna);
}

}  // namespace blender

#endif
