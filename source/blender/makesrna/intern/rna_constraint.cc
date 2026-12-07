/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "BLI_math_rotation_c.hh"

#include "BLT_translation.hh"

#include "DNA_constraint_types.h"
#include "DNA_modifier_types.h"
#include "DNA_scene_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "WM_types.hh"

#include "ED_object.hh"

namespace blender {

/* Please keep the names in sync with `constraint.cc`. */
const EnumPropertyItem rna_enum_constraint_type_items[] = {
    RNA_ENUM_ITEM_HEADING(N_("Motion Tracking"), nullptr),
    {CONSTRAINT_TYPE_CAMERASOLVER, "CAMERA_SOLVER", ICON_CON_CAMERASOLVER, "Camera Solver", ""},
    {CONSTRAINT_TYPE_FOLLOWTRACK, "FOLLOW_TRACK", ICON_CON_FOLLOWTRACK, "Follow Track", ""},
    {CONSTRAINT_TYPE_OBJECTSOLVER, "OBJECT_SOLVER", ICON_CON_OBJECTSOLVER, "Object Solver", ""},

    RNA_ENUM_ITEM_HEADING(N_("Transform"), nullptr),
    {CONSTRAINT_TYPE_LOCLIKE,
     "COPY_LOCATION",
     ICON_CON_LOCLIKE,
     "Copy Location",
     "Copy the location of a target (with an optional offset), so that they move together"},
    {CONSTRAINT_TYPE_ROTLIKE,
     "COPY_ROTATION",
     ICON_CON_ROTLIKE,
     "Copy Rotation",
     "Copy the rotation of a target (with an optional offset), so that they rotate together"},
    {CONSTRAINT_TYPE_SIZELIKE,
     "COPY_SCALE",
     ICON_CON_SIZELIKE,
     "Copy Scale",
     "Copy the scale factors of a target (with an optional offset), so that they are scaled by "
     "the same amount"},
    {CONSTRAINT_TYPE_TRANSLIKE,
     "COPY_TRANSFORMS",
     ICON_CON_TRANSLIKE,
     "Copy Transforms",
     "Copy all the transformations of a target, so that they move together"},
    {CONSTRAINT_TYPE_DISTLIMIT,
     "LIMIT_DISTANCE",
     ICON_CON_DISTLIMIT,
     "Limit Distance",
     "Restrict movements to within a certain distance of a target (at the time of constraint "
     "evaluation only)"},
    {CONSTRAINT_TYPE_LOCLIMIT,
     "LIMIT_LOCATION",
     ICON_CON_LOCLIMIT,
     "Limit Location",
     "Restrict movement along each axis within given ranges"},
    {CONSTRAINT_TYPE_ROTLIMIT,
     "LIMIT_ROTATION",
     ICON_CON_ROTLIMIT,
     "Limit Rotation",
     "Restrict rotation along each axis within given ranges"},
    {CONSTRAINT_TYPE_SIZELIMIT,
     "LIMIT_SCALE",
     ICON_CON_SIZELIMIT,
     "Limit Scale",
     "Restrict scaling along each axis with given ranges"},
    {CONSTRAINT_TYPE_SAMEVOL,
     "MAINTAIN_VOLUME",
     ICON_CON_SAMEVOL,
     "Maintain Volume",
     "Compensate for scaling one axis by applying suitable scaling to the other two axes"},
    {CONSTRAINT_TYPE_TRANSFORM,
     "TRANSFORM",
     ICON_CON_TRANSFORM,
     "Transformation",
     "Use one transform property from target to control another (or same) property on owner"},
    {CONSTRAINT_TYPE_TRANSFORM_CACHE,
     "TRANSFORM_CACHE",
     ICON_CON_TRANSFORM_CACHE,
     "Transform Cache",
     "Look up the transformation matrix from an external file"},

    RNA_ENUM_ITEM_HEADING(N_("Tracking"), nullptr),
    {CONSTRAINT_TYPE_CLAMPTO,
     "CLAMP_TO",
     ICON_CON_CLAMPTO,
     "Clamp To",
     "Restrict movements to lie along a curve by remapping location along curve's longest axis"},
    {CONSTRAINT_TYPE_DAMPTRACK,
     "DAMPED_TRACK",
     ICON_CON_TRACKTO,
     "Damped Track",
     "Point towards a target by performing the smallest rotation necessary"},
    {CONSTRAINT_TYPE_KINEMATIC,
     "IK",
     ICON_CON_KINEMATIC,
     "Inverse Kinematics",
     "Control a chain of bones by specifying the endpoint target (Bones only)"},
    {CONSTRAINT_TYPE_LOCKTRACK,
     "LOCKED_TRACK",
     ICON_CON_LOCKTRACK,
     "Locked Track",
     "Rotate around the specified ('locked') axis to point towards a target"},
    {CONSTRAINT_TYPE_SPLINEIK,
     "SPLINE_IK",
     ICON_CON_SPLINEIK,
     "Spline IK",
     "Align chain of bones along a curve (Bones only)"},
    {CONSTRAINT_TYPE_STRETCHTO,
     "STRETCH_TO",
     ICON_CON_STRETCHTO,
     "Stretch To",
     "Stretch along Y-Axis to point towards a target"},
    {CONSTRAINT_TYPE_TRACKTO,
     "TRACK_TO",
     ICON_CON_TRACKTO,
     "Track To",
     "Legacy tracking constraint prone to twisting artifacts"},

    RNA_ENUM_ITEM_HEADING(N_("Relationship"), nullptr),
    {CONSTRAINT_TYPE_ACTION,
     "ACTION",
     ICON_CON_ACTION,
     "Action",
     "Use transform property of target to look up pose for owner from an Action"},
    {CONSTRAINT_TYPE_ARMATURE,
     "ARMATURE",
     ICON_CON_ARMATURE,
     "Armature",
     "Apply weight-blended transformation from multiple bones like the Armature modifier"},
    {CONSTRAINT_TYPE_CHILDOF,
     "CHILD_OF",
     ICON_CON_CHILDOF,
     "Child Of",
     "Make target the 'detachable' parent of owner"},
    {CONSTRAINT_TYPE_MINMAX,
     "FLOOR",
     ICON_CON_FLOOR,
     "Floor",
     "Use position (and optionally rotation) of target to define a 'wall' or 'floor' that the "
     "owner cannot cross"},
    {CONSTRAINT_TYPE_FOLLOWPATH,
     "FOLLOW_PATH",
     ICON_CON_FOLLOWPATH,
     "Follow Path",
     "Use to animate an object/bone following a path"},
    {CONSTRAINT_TYPE_GEOMETRY_ATTRIBUTE,
     "GEOMETRY_ATTRIBUTE",
     ICON_CON_GEOMETRYATTRIBUTE,
     "Geometry Attribute",
     "Retrieve transform from target geometry attribute data"},
    {CONSTRAINT_TYPE_PIVOT,
     "PIVOT",
     ICON_CON_PIVOT,
     "Pivot",
     "Change pivot point for transforms (buggy)"},
    {CONSTRAINT_TYPE_SHRINKWRAP,
     "SHRINKWRAP",
     ICON_CON_SHRINKWRAP,
     "Shrinkwrap",
     "Restrict movements to surface of target mesh"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem target_space_pchan_items[] = {
    {CONSTRAINT_SPACE_WORLD,
     "WORLD",
     0,
     "World Space",
     "The transformation of the target is evaluated relative to the world "
     "coordinate system"},
    {CONSTRAINT_SPACE_CUSTOM,
     "CUSTOM",
     0,
     "Custom Space",
     "The transformation of the target is evaluated relative to a custom object/bone/vertex "
     "group"},
    RNA_ENUM_ITEM_SEPR,
    {CONSTRAINT_SPACE_POSE,
     "POSE",
     0,
     "Pose Space",
     "The transformation of the target is only evaluated in the Pose Space, "
     "the target armature object transformation is ignored"},
    {CONSTRAINT_SPACE_PARLOCAL,
     "LOCAL_WITH_PARENT",
     0,
     "Local With Parent",
     "The transformation of the target bone is evaluated relative to its rest pose "
     "local coordinate system, thus including the parent-induced transformation"},
    {CONSTRAINT_SPACE_LOCAL,
     "LOCAL",
     0,
     "Local Space",
     "The transformation of the target is evaluated relative to its local "
     "coordinate system"},
    {CONSTRAINT_SPACE_OWNLOCAL,
     "LOCAL_OWNER_ORIENT",
     0,
     "Local Space (Owner Orientation)",
     "The transformation of the target bone is evaluated relative to its local coordinate "
     "system, followed by a correction for the difference in target and owner rest pose "
     "orientations. When applied as local transform to the owner produces the same global "
     "motion as the target if the parents are still in rest pose."},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem owner_space_pchan_items[] = {
    {CONSTRAINT_SPACE_WORLD,
     "WORLD",
     0,
     "World Space",
     "The constraint is applied relative to the world coordinate system"},
    {CONSTRAINT_SPACE_CUSTOM,
     "CUSTOM",
     0,
     "Custom Space",
     "The constraint is applied in local space of a custom object/bone/vertex group"},
    RNA_ENUM_ITEM_SEPR,
    {CONSTRAINT_SPACE_POSE,
     "POSE",
     0,
     "Pose Space",
     "The constraint is applied in Pose Space, the object transformation is ignored"},
    {CONSTRAINT_SPACE_PARLOCAL,
     "LOCAL_WITH_PARENT",
     0,
     "Local With Parent",
     "The constraint is applied relative to the rest pose local coordinate system "
     "of the bone, thus including the parent-induced transformation"},
    {CONSTRAINT_SPACE_LOCAL,
     "LOCAL",
     0,
     "Local Space",
     "The constraint is applied relative to the local coordinate system of the object"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem track_axis_items[] = {
    {TRACK_X, "TRACK_X", 0, "X", ""},
    {TRACK_Y, "TRACK_Y", 0, "Y", ""},
    {TRACK_Z, "TRACK_Z", 0, "Z", ""},
    {TRACK_nX, "TRACK_NEGATIVE_X", 0, "-X", ""},
    {TRACK_nY, "TRACK_NEGATIVE_Y", 0, "-Y", ""},
    {TRACK_nZ, "TRACK_NEGATIVE_Z", 0, "-Z", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem euler_order_items[] = {
    {CONSTRAINT_EULER_AUTO, "AUTO", 0, "Default", "Euler using the default rotation order"},
    {CONSTRAINT_EULER_XYZ, "XYZ", 0, "XYZ Euler", "Euler using the XYZ rotation order"},
    {CONSTRAINT_EULER_XZY, "XZY", 0, "XZY Euler", "Euler using the XZY rotation order"},
    {CONSTRAINT_EULER_YXZ, "YXZ", 0, "YXZ Euler", "Euler using the YXZ rotation order"},
    {CONSTRAINT_EULER_YZX, "YZX", 0, "YZX Euler", "Euler using the YZX rotation order"},
    {CONSTRAINT_EULER_ZXY, "ZXY", 0, "ZXY Euler", "Euler using the ZXY rotation order"},
    {CONSTRAINT_EULER_ZYX, "ZYX", 0, "ZYX Euler", "Euler using the ZYX rotation order"},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "DNA_cachefile_types.h"

#  include "BLI_listbase.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

#  include "BKE_action.hh"
#  include "BKE_animsys.hh"
#  include "BKE_constraint.h"
#  include "BKE_context.hh"
#  include "BKE_dynamic_override.hh"
#  include "BKE_global.hh"
#  include "BKE_lib_id.hh"

#  ifdef WITH_ALEMBIC
#    include "ABC_alembic.h"
#  endif

#  include "ANIM_action.hh"

#  include "rna_action_tools.hh"

namespace blender {

static const EnumPropertyItem owner_space_object_items[] = {
    {CONSTRAINT_SPACE_WORLD,
     "WORLD",
     0,
     "World Space",
     "The constraint is applied relative to the world coordinate system"},
    {CONSTRAINT_SPACE_CUSTOM,
     "CUSTOM",
     0,
     "Custom Space",
     "The constraint is applied in local space of a custom object/bone/vertex group"},
    {CONSTRAINT_SPACE_LOCAL,
     "LOCAL",
     0,
     "Local Space",
     "The constraint is applied relative to the local coordinate system of the object"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem target_space_object_items[] = {
    {CONSTRAINT_SPACE_WORLD,
     "WORLD",
     0,
     "World Space",
     "The transformation of the target is evaluated relative to the world coordinate system"},
    {CONSTRAINT_SPACE_CUSTOM,
     "CUSTOM",
     0,
     "Custom Space",
     "The transformation of the target is evaluated relative to a custom object/bone/vertex "
     "group"},
    {CONSTRAINT_SPACE_LOCAL,
     "LOCAL",
     0,
     "Local Space",
     "The transformation of the target is evaluated relative to its local coordinate system"},
    {0, nullptr, 0, nullptr, nullptr},
};

static StructRNA *rna_ConstraintType_refine(PointerRNA *ptr)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);

  switch (con->type) {
    case CONSTRAINT_TYPE_CHILDOF:
      return RNA_ChildOfConstraint;
    case CONSTRAINT_TYPE_TRACKTO:
      return RNA_TrackToConstraint;
    case CONSTRAINT_TYPE_KINEMATIC:
      return RNA_KinematicConstraint;
    case CONSTRAINT_TYPE_FOLLOWPATH:
      return RNA_FollowPathConstraint;
    case CONSTRAINT_TYPE_ROTLIKE:
      return RNA_CopyRotationConstraint;
    case CONSTRAINT_TYPE_LOCLIKE:
      return RNA_CopyLocationConstraint;
    case CONSTRAINT_TYPE_SIZELIKE:
      return RNA_CopyScaleConstraint;
    case CONSTRAINT_TYPE_SAMEVOL:
      return RNA_MaintainVolumeConstraint;
    case CONSTRAINT_TYPE_ARMATURE:
      return RNA_ArmatureConstraint;
    case CONSTRAINT_TYPE_ACTION:
      return RNA_ActionConstraint;
    case CONSTRAINT_TYPE_LOCKTRACK:
      return RNA_LockedTrackConstraint;
    case CONSTRAINT_TYPE_STRETCHTO:
      return RNA_StretchToConstraint;
    case CONSTRAINT_TYPE_MINMAX:
      return RNA_FloorConstraint;
    case CONSTRAINT_TYPE_CLAMPTO:
      return RNA_ClampToConstraint;
    case CONSTRAINT_TYPE_TRANSFORM:
      return RNA_TransformConstraint;
    case CONSTRAINT_TYPE_ROTLIMIT:
      return RNA_LimitRotationConstraint;
    case CONSTRAINT_TYPE_LOCLIMIT:
      return RNA_LimitLocationConstraint;
    case CONSTRAINT_TYPE_SIZELIMIT:
      return RNA_LimitScaleConstraint;
    case CONSTRAINT_TYPE_DISTLIMIT:
      return RNA_LimitDistanceConstraint;
    case CONSTRAINT_TYPE_SHRINKWRAP:
      return RNA_ShrinkwrapConstraint;
    case CONSTRAINT_TYPE_DAMPTRACK:
      return RNA_DampedTrackConstraint;
    case CONSTRAINT_TYPE_SPLINEIK:
      return RNA_SplineIKConstraint;
    case CONSTRAINT_TYPE_TRANSLIKE:
      return RNA_CopyTransformsConstraint;
    case CONSTRAINT_TYPE_PIVOT:
      return RNA_PivotConstraint;
    case CONSTRAINT_TYPE_FOLLOWTRACK:
      return RNA_FollowTrackConstraint;
    case CONSTRAINT_TYPE_CAMERASOLVER:
      return RNA_CameraSolverConstraint;
    case CONSTRAINT_TYPE_OBJECTSOLVER:
      return RNA_ObjectSolverConstraint;
    case CONSTRAINT_TYPE_TRANSFORM_CACHE:
      return RNA_TransformCacheConstraint;
    case CONSTRAINT_TYPE_GEOMETRY_ATTRIBUTE:
      return RNA_GeometryAttributeConstraint;
    default:
      return RNA_UnknownType;
  }
}

static void rna_ConstraintTargetBone_target_set(PointerRNA *ptr,
                                                PointerRNA value,
                                                ReportList * /*reports*/)
{
  bConstraintTarget *tgt = static_cast<bConstraintTarget *>(ptr->data);
  Object *ob = static_cast<Object *>(value.data);

  if (!ob || ob->type == OB_ARMATURE) {
    id_lib_extern(id_cast<ID *>(ob));
    tgt->tar = ob;
  }
}

static void rna_Constraint_name_set(PointerRNA *ptr, const char *value)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  char oldname[sizeof(con->name)];

  /* make a copy of the old name first */
  STRNCPY(oldname, con->name);

  /* copy the new name into the name slot */
  STRNCPY_UTF8(con->name, value);

  /* make sure name is unique */
  if (ptr->owner_id) {
    Object *ob = id_cast<Object *>(ptr->owner_id);
    ListBaseT<bConstraint> *list = ed::object::constraint_list_from_constraint(ob, con, nullptr);

    /* if we have the list, check for unique name, otherwise give up */
    if (list) {
      BKE_constraint_unique_name(con, list);
    }
  }

  /* fix all the animation data and dynoverrides which may link to this */
  if (Main *bmain = ptr->owner_id->owner_bmain_for_write()) {
    const std::string old_infix = RNA_path_name_to_infix(oldname);
    const std::string new_infix = RNA_path_name_to_infix(con->name);
    BKE_animdata_fix_paths(*ptr->owner_id,
                           "constraints",
                           old_infix,
                           new_infix,
                           /*verify_paths=*/true,
                           *bmain);
    bke::dynoverride::fix_rna_paths_rename(*bmain,
                                           *ptr->owner_id,
                                           "constraints",
                                           old_infix,
                                           new_infix,
                                           0,
                                           0,
                                           /*verify_paths=*/true,
                                           /*infix_is_name=*/false);
  }
}

static std::optional<std::string> rna_Constraint_do_compute_path(Object *ob, bConstraint *con)
{
  bPoseChannel *pchan;
  ListBaseT<bConstraint> *lb = ed::object::constraint_list_from_constraint(ob, con, &pchan);

  if (lb == nullptr) {
    printf("%s: internal error, constraint '%s' not found in object '%s'\n",
           __func__,
           con->name,
           ob->id.name);
  }

  if (pchan) {
    char name_esc_pchan[sizeof(pchan->name) * 2];
    char name_esc_const[sizeof(con->name) * 2];
    BLI_str_escape(name_esc_pchan, pchan->name);
    BLI_str_escape(name_esc_const, con->name);
    return fmt::format("pose.bones[\"{}\"].constraints[\"{}\"]", name_esc_pchan, name_esc_const);
  }
  char name_esc_const[sizeof(con->name) * 2];
  BLI_str_escape(name_esc_const, con->name);
  return fmt::format("constraints[\"{}\"]", name_esc_const);
}

static std::optional<std::string> rna_Constraint_path(const PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  bConstraint *con = static_cast<bConstraint *>(ptr->data);

  return rna_Constraint_do_compute_path(ob, con);
}

static bConstraint *rna_constraint_from_target(const PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  bConstraintTarget *tgt = static_cast<bConstraintTarget *>(ptr->data);

  return BKE_constraint_find_from_target(ob, tgt, nullptr);
}

static std::optional<std::string> rna_ConstraintTarget_path(const PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  bConstraintTarget *tgt = static_cast<bConstraintTarget *>(ptr->data);
  bConstraint *con = rna_constraint_from_target(ptr);
  int index = -1;

  if (con != nullptr) {
    if (con->type == CONSTRAINT_TYPE_ARMATURE) {
      bArmatureConstraint *acon = static_cast<bArmatureConstraint *>(con->data);
      index = BLI_findindex(&acon->targets, tgt);
    }
  }

  if (index >= 0) {
    return fmt::format(
        "{}.targets[{}]", rna_Constraint_do_compute_path(ob, con).value_or(""), index);
  }
  printf("%s: internal error, constraint '%s' of object '%s' does not contain the target\n",
         __func__,
         con->name,
         ob->id.name);

  return std::nullopt;
}

static void rna_Constraint_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  ed::object::constraint_tag_update(
      bmain, id_cast<Object *>(ptr->owner_id), static_cast<bConstraint *>(ptr->data));
}

static void rna_Constraint_dependency_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  ed::object::constraint_dependency_tag_update(
      bmain, id_cast<Object *>(ptr->owner_id), static_cast<bConstraint *>(ptr->data));
}

static void rna_ConstraintTarget_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  ed::object::constraint_tag_update(
      bmain, id_cast<Object *>(ptr->owner_id), rna_constraint_from_target(ptr));
}

static void rna_ConstraintTarget_dependency_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  ed::object::constraint_dependency_tag_update(
      bmain, id_cast<Object *>(ptr->owner_id), rna_constraint_from_target(ptr));
}

/* Update only needed so this isn't overwritten on first evaluation. */
static void rna_Constraint_childof_inverse_matrix_update(Main *bmain,
                                                         Scene *scene,
                                                         PointerRNA *ptr)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bChildOfConstraint *data = static_cast<bChildOfConstraint *>(con->data);
  data->flag &= ~CHILDOF_SET_INVERSE;
  rna_Constraint_update(bmain, scene, ptr);
}

static void rna_Constraint_ik_type_set(PointerRNA *ptr, int value)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bKinematicConstraint *ikdata = static_cast<bKinematicConstraint *>(con->data);

  if (ikdata->type != value) {
    /* the type of IK constraint has changed, set suitable default values */
    /* in case constraints reuse same fields incompatible */
    switch (value) {
      case CONSTRAINT_IK_COPYPOSE:
        break;
      case CONSTRAINT_IK_DISTANCE:
        break;
    }
    ikdata->type = eConstraint_IK_Type(value);
  }
}

/* DEPRECATED: use_offset replaced with mix_mode */
static bool rna_Constraint_RotLike_use_offset_get(PointerRNA *ptr)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bRotateLikeConstraint *rotlike = static_cast<bRotateLikeConstraint *>(con->data);
  return rotlike->mix_mode != ROTLIKE_MIX_REPLACE;
}

static void rna_Constraint_RotLike_use_offset_set(PointerRNA *ptr, bool value)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bRotateLikeConstraint *rotlike = static_cast<bRotateLikeConstraint *>(con->data);
  bool curval = (rotlike->mix_mode != ROTLIKE_MIX_REPLACE);
  if (curval != value) {
    rotlike->mix_mode = (value ? ROTLIKE_MIX_OFFSET : ROTLIKE_MIX_REPLACE);
  }
}

static const EnumPropertyItem *rna_Constraint_owner_space_itemf(bContext * /*C*/,
                                                                PointerRNA *ptr,
                                                                PropertyRNA * /*prop*/,
                                                                bool * /*r_free*/)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  bConstraint *con = static_cast<bConstraint *>(ptr->data);

  if (BLI_findindex(&ob->constraints, con) == -1) {
    return owner_space_pchan_items;
  }
  else {
    /* object */
    return owner_space_object_items;
  }
}

static const EnumPropertyItem *rna_Constraint_target_space_itemf(bContext * /*C*/,
                                                                 PointerRNA *ptr,
                                                                 PropertyRNA * /*prop*/,
                                                                 bool * /*r_free*/)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  ListBaseT<bConstraintTarget> targets = {nullptr, nullptr};
  bConstraintTarget *ct;

  if (BKE_constraint_targets_get(con, &targets)) {
    for (ct = targets.first(); ct; ct = ct->next) {
      if (ct->tar && ct->tar->type == OB_ARMATURE && !(ct->flag & CONSTRAINT_TAR_CUSTOM_SPACE)) {
        break;
      }
    }

    BKE_constraint_targets_flush(con, &targets, 1);

    if (ct) {
      return target_space_pchan_items;
    }
  }

  return target_space_object_items;
}

static bConstraintTarget *rna_ArmatureConstraint_target_new(ID *id, bConstraint *con, Main *bmain)
{
  bArmatureConstraint *acon = static_cast<bArmatureConstraint *>(con->data);
  bConstraintTarget *tgt = MEM_new<bConstraintTarget>("Constraint Target");

  tgt->weight = 1.0f;
  BLI_addtail(&acon->targets, tgt);

  ed::object::constraint_dependency_tag_update(bmain, id_cast<Object *>(id), con);
  return tgt;
}

static void rna_ArmatureConstraint_target_remove(
    ID *id, bConstraint *con, Main *bmain, ReportList *reports, PointerRNA *target_ptr)
{
  bArmatureConstraint *acon = static_cast<bArmatureConstraint *>(con->data);
  bConstraintTarget *tgt = static_cast<bConstraintTarget *>(target_ptr->data);

  if (BLI_findindex(&acon->targets, tgt) == -1) {
    BKE_report(reports, RPT_ERROR, "Target is not in the constraint target list");
    return;
  }

  BLI_freelinkN(&acon->targets, tgt);

  ed::object::constraint_dependency_tag_update(bmain, id_cast<Object *>(id), con);
}

static void rna_ArmatureConstraint_target_clear(ID *id, bConstraint *con, Main *bmain)
{
  bArmatureConstraint *acon = static_cast<bArmatureConstraint *>(con->data);

  acon->targets.free_no_destruct();

  ed::object::constraint_dependency_tag_update(bmain, id_cast<Object *>(id), con);
}

static void rna_ActionConstraint_mix_mode_set(PointerRNA *ptr, int value)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bActionConstraint *acon = static_cast<bActionConstraint *>(con->data);

  acon->mix_mode = eActionConstraint_MixMode(value);

  /* The After mode can be computed in world space for efficiency
   * and backward compatibility, while Before or Split requires Local. */
  if (ELEM(value, ACTCON_MIX_AFTER, ACTCON_MIX_AFTER_FULL)) {
    con->ownspace = CONSTRAINT_SPACE_WORLD;
  }
  else {
    con->ownspace = CONSTRAINT_SPACE_LOCAL;
  }
}

static void rna_ActionConstraint_minmax_range(
    PointerRNA *ptr, float *min, float *max, float * /*softmin*/, float * /*softmax*/)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bActionConstraint *acon = static_cast<bActionConstraint *>(con->data);

  /* 0, 1, 2 = magic numbers for rotX, rotY, rotZ */
  if (ELEM(acon->type, 0, 1, 2)) {
    *min = -180.0f;
    *max = 180.0f;
  }
  else {
    *min = -1000.0f;
    *max = 1000.0f;
  }
}

static void rna_ActionConstraint_action_set(PointerRNA *ptr, PointerRNA value, ReportList *reports)
{
  using namespace animrig;
  BLI_assert(ptr->owner_id);
  BLI_assert(*ptr);

  ID &animated_id = *ptr->owner_id;
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bActionConstraint *acon = static_cast<bActionConstraint *>(con->data);

  Action *action = static_cast<Action *>(value.data);

  if (!action) {
    const bool ok = generic_assign_action(
        animated_id, nullptr, acon->act, acon->action_slot_handle, acon->last_slot_identifier);
    BLI_assert_msg(ok, "Un-assigning an Action from an Action Constraint should always work.");
    UNUSED_VARS_NDEBUG(ok);
    return;
  }

  const bool ok = generic_assign_action(
      animated_id, action, acon->act, acon->action_slot_handle, acon->last_slot_identifier);
  if (!ok) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Could not assign action %s to Action Constraint %s",
                action->id.name + 2,
                con->name);
    return;
  }

  /* For the Action Constraint, the auto slot selection gets one more fallback
   * option (compared to the generic code). This is to support the following
   * scenario, which used to be necessary as a workaround for a bug in Blender (#127976):
   *
   * - Python script creates an Action,
   * - assigns it to the animated object,
   * - unassigns it from that object,
   * - and assigns it to the object's Action Constraint.
   *
   * The generic code doesn't work for this. The first assignment would see the slot
   * `XXSlot`, and because it has never been used, just use it. This would change its name to
   * `OBSlot`. The assignment to the Action Constraint would not see a 'virgin' slot, and thus not
   * auto-select `OBSlot`. This behavior makes sense when assigning Actions in the Action editor
   * (it shouldn't automatically pick the first slot of matching ID type), but for the Action
   * Constraint I (Sybren) feel that it could be a bit more 'enthusiastic' in auto-picking a slot.
   *
   * Note that this is the same behavior as for NLA strips, albeit for a slightly different
   * reason. Because of that it's not sharing code with the NLA.
   */
  if (acon->action_slot_handle == Slot::unassigned && action->slots().size() == 1) {
    Slot *first_slot = action->slot(0);
    if (first_slot->is_suitable_for(animated_id)) {
      const ActionSlotAssignmentResult result = generic_assign_action_slot(
          first_slot,
          animated_id,
          acon->act,
          acon->action_slot_handle,
          acon->last_slot_identifier);
      BLI_assert(result == ActionSlotAssignmentResult::OK);
      UNUSED_VARS_NDEBUG(result);
    }
  }
}

static void rna_ActionConstraint_action_slot_handle_set(
    PointerRNA *ptr, const animrig::slot_handle_t new_slot_handle)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bActionConstraint *acon = static_cast<bActionConstraint *>(con->data);

  rna_generic_action_slot_handle_set(new_slot_handle,
                                     *ptr->owner_id,
                                     acon->act,
                                     acon->action_slot_handle,
                                     acon->last_slot_identifier);
}

/**
 * Emit a 'diff' for the .action_slot_handle property whenever the .action property differs.
 *
 * \see rna_generic_action_slot_handle_override_diff()
 */
static void rna_ActionConstraint_action_slot_handle_override_diff(
    Main *bmain, RNAPropertyOverrideDiffContext &rnadiff_ctx)
{
  const bConstraint *con_a = static_cast<bConstraint *>(rnadiff_ctx.prop_a->ptr->data);
  const bConstraint *con_b = static_cast<bConstraint *>(rnadiff_ctx.prop_b->ptr->data);

  const bActionConstraint *act_con_a = static_cast<bActionConstraint *>(con_a->data);
  const bActionConstraint *act_con_b = static_cast<bActionConstraint *>(con_b->data);

  rna_generic_action_slot_handle_override_diff(bmain, rnadiff_ctx, act_con_a->act, act_con_b->act);
}

static PointerRNA rna_ActionConstraint_action_slot_get(PointerRNA *ptr)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bActionConstraint *acon = static_cast<bActionConstraint *>(con->data);

  return rna_generic_action_slot_get(acon->act, acon->action_slot_handle);
}

static void rna_ActionConstraint_action_slot_set(PointerRNA *ptr,
                                                 PointerRNA value,
                                                 ReportList *reports)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bActionConstraint *acon = static_cast<bActionConstraint *>(con->data);

  rna_generic_action_slot_set(value,
                              *ptr->owner_id,
                              acon->act,
                              acon->action_slot_handle,
                              acon->last_slot_identifier,
                              reports);
}

static void rna_iterator_ActionConstraint_action_suitable_slots_begin(
    CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bActionConstraint *acon = static_cast<bActionConstraint *>(con->data);

  rna_iterator_generic_action_suitable_slots_begin(iter, ptr, acon->act);
}

static int rna_SplineIKConstraint_joint_bindings_get_length(const PointerRNA *ptr,
                                                            int length[RNA_MAX_ARRAY_DIMENSION])
{
  const bConstraint *con = static_cast<bConstraint *>(ptr->data);
  const bSplineIKConstraint *ikData = static_cast<bSplineIKConstraint *>(con->data);

  if (ikData) {
    length[0] = ikData->numpoints;
  }
  else {
    length[0] = 0;
  }

  return length[0];
}

static void rna_SplineIKConstraint_joint_bindings_get(PointerRNA *ptr, float *values)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bSplineIKConstraint *ikData = static_cast<bSplineIKConstraint *>(con->data);

  memcpy(values, ikData->points, ikData->numpoints * sizeof(float));
}

static void rna_SplineIKConstraint_joint_bindings_set(PointerRNA *ptr, const float *values)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bSplineIKConstraint *ikData = static_cast<bSplineIKConstraint *>(con->data);

  memcpy(ikData->points, values, ikData->numpoints * sizeof(float));
}

static int rna_ShrinkwrapConstraint_face_cull_get(PointerRNA *ptr)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bShrinkwrapConstraint *swc = static_cast<bShrinkwrapConstraint *>(con->data);
  return swc->flag & CON_SHRINKWRAP_PROJECT_CULL_MASK;
}

static void rna_ShrinkwrapConstraint_face_cull_set(PointerRNA *ptr, int value)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bShrinkwrapConstraint *swc = static_cast<bShrinkwrapConstraint *>(con->data);
  swc->flag = (swc->flag & ~CON_SHRINKWRAP_PROJECT_CULL_MASK) | eShrinkwrap_Flags(value);
}

static bool rna_Constraint_cameraObject_poll(PointerRNA *ptr, PointerRNA value)
{
  Object *ob = static_cast<Object *>(value.data);

  if (ob) {
    if (ob->type == OB_CAMERA && ob != id_cast<Object *>(ptr->owner_id)) {
      return 1;
    }
  }

  return 0;
}

static void rna_Constraint_followTrack_camera_set(PointerRNA *ptr,
                                                  PointerRNA value,
                                                  ReportList * /*reports*/)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bFollowTrackConstraint *data = static_cast<bFollowTrackConstraint *>(con->data);
  Object *ob = static_cast<Object *>(value.data);

  if (ob) {
    if (ob->type == OB_CAMERA && ob != id_cast<Object *>(ptr->owner_id)) {
      data->camera = ob;
      id_lib_extern(id_cast<ID *>(ob));
    }
  }
  else {
    data->camera = nullptr;
  }
}

static void rna_Constraint_followTrack_depthObject_set(PointerRNA *ptr,
                                                       PointerRNA value,
                                                       ReportList * /*reports*/)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bFollowTrackConstraint *data = static_cast<bFollowTrackConstraint *>(con->data);
  Object *ob = static_cast<Object *>(value.data);

  if (ob) {
    if (ob->type == OB_MESH && ob != id_cast<Object *>(ptr->owner_id)) {
      data->depth_ob = ob;
      id_lib_extern(id_cast<ID *>(ob));
    }
  }
  else {
    data->depth_ob = nullptr;
  }
}

static bool rna_Constraint_followTrack_depthObject_poll(PointerRNA *ptr, PointerRNA value)
{
  Object *ob = static_cast<Object *>(value.data);

  if (ob) {
    if (ob->type == OB_MESH && ob != id_cast<Object *>(ptr->owner_id)) {
      return 1;
    }
  }

  return 0;
}

static void rna_Constraint_objectSolver_camera_set(PointerRNA *ptr,
                                                   PointerRNA value,
                                                   ReportList * /*reports*/)
{
  bConstraint *con = static_cast<bConstraint *>(ptr->data);
  bObjectSolverConstraint *data = static_cast<bObjectSolverConstraint *>(con->data);
  Object *ob = static_cast<Object *>(value.data);

  if (ob) {
    if (ob->type == OB_CAMERA && ob != id_cast<Object *>(ptr->owner_id)) {
      data->camera = ob;
      id_lib_extern(id_cast<ID *>(ob));
    }
  }
  else {
    data->camera = nullptr;
  }
}

}  // namespace blender

#else

namespace blender {

static const EnumPropertyItem constraint_distance_items[] = {
    {LIMITDIST_INSIDE,
     "LIMITDIST_INSIDE",
     0,
     "Inside",
     "The object is constrained inside a virtual sphere around the target object, "
     "with a radius defined by the limit distance"},
    {LIMITDIST_OUTSIDE,
     "LIMITDIST_OUTSIDE",
     0,
     "Outside",
     "The object is constrained outside a virtual sphere around the target object, "
     "with a radius defined by the limit distance"},
    {LIMITDIST_ONSURFACE,
     "LIMITDIST_ONSURFACE",
     0,
     "On Surface",
     "The object is constrained on the surface of a virtual sphere around the target object, "
     "with a radius defined by the limit distance"},
    {0, nullptr, 0, nullptr, nullptr},
};

static void rna_def_constraint_headtail_common(rna::StructBuilder srna)
{
  RNA_define_lib_overridable(true);

  srna.add_float("head_tail", PROP_FACTOR)
      .sdna_struct("bConstraint", "headtail")
      .label("Head/Tail")
      .description("Target along length of bone: Head is 0, Tail is 1")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_bbone_shape")
      .sdna_struct("bConstraint", "flag", CONSTRAINT_BBONE_SHAPE)
      .label("Follow B-Bone")
      .description("Follow shape of B-Bone segments when calculating Head/Tail position")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_target_common(rna::StructBuilder srna)
{
  RNA_define_lib_overridable(true);

  srna.add_pointer("target")
      .sdna("tar")
      .label("Target")
      .description("Target object")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_string("subtarget")
      .sdna("subtarget")
      .label("Sub-Target")
      .description("Armature bone, mesh or lattice vertex group, ...")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constrainttarget(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ConstraintTarget");
  srna.label("Constraint Target")
      .description("Target object for multi-target constraints")
      .path_func("rna_ConstraintTarget_path")
      .sdna("bConstraintTarget");

  RNA_define_lib_overridable(true);

  srna.add_pointer("target")
      .sdna("tar")
      .label("Target")
      .description("Target object")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_ConstraintTarget_dependency_update");

  srna.add_string("subtarget")
      .sdna("subtarget")
      .label("Sub-Target")
      .description("Armature bone, mesh or lattice vertex group, ...")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_ConstraintTarget_dependency_update");

  /* space, flag and type still to do. */

  RNA_define_lib_overridable(false);
}

static void rna_def_constrainttarget_bone(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ConstraintTargetBone");
  srna.label("Constraint Target Bone")
      .description("Target bone for multi-target constraints")
      .path_func("rna_ConstraintTarget_path")
      .sdna("bConstraintTarget");

  RNA_define_lib_overridable(true);

  srna.add_pointer("target")
      .sdna("tar")
      .label("Target")
      .description("Target armature")
      .funcs(nullptr, "rna_ConstraintTargetBone_target_set", nullptr, "rna_Armature_object_poll")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_ConstraintTarget_dependency_update");

  srna.add_string("subtarget")
      .sdna("subtarget")
      .label("Sub-Target")
      .description("Target armature bone")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_ConstraintTarget_dependency_update");

  srna.add_float("weight", PROP_FACTOR)
      .sdna("weight")
      .range(0.0f, 1.0f)
      .label("Blend Weight")
      .description("Blending weight of this bone")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_ConstraintTarget_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_childof(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ChildOfConstraint", "Constraint");
  srna.label("Child Of Constraint")
      .description("Create constraint-based parent-child relationship")
      .sdna_from("bChildOfConstraint", "data")
      .icon(ICON_CON_CHILDOF);

  rna_def_constraint_target_common(srna);

  RNA_define_lib_overridable(true);

  srna.add_bool("use_location_x")
      .sdna("flag", CHILDOF_LOCX)
      .label("Location X")
      .description("Use X Location of Parent")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_location_y")
      .sdna("flag", CHILDOF_LOCY)
      .label("Location Y")
      .description("Use Y Location of Parent")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_location_z")
      .sdna("flag", CHILDOF_LOCZ)
      .label("Location Z")
      .description("Use Z Location of Parent")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_rotation_x")
      .sdna("flag", CHILDOF_ROTX)
      .label("Rotation X")
      .description("Use X Rotation of Parent")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_rotation_y")
      .sdna("flag", CHILDOF_ROTY)
      .label("Rotation Y")
      .description("Use Y Rotation of Parent")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_rotation_z")
      .sdna("flag", CHILDOF_ROTZ)
      .label("Rotation Z")
      .description("Use Z Rotation of Parent")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_scale_x")
      .sdna("flag", CHILDOF_SIZEX)
      .label("Scale X")
      .description("Use X Scale of Parent")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_scale_y")
      .sdna("flag", CHILDOF_SIZEY)
      .label("Scale Y")
      .description("Use Y Scale of Parent")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_scale_z")
      .sdna("flag", CHILDOF_SIZEZ)
      .label("Scale Z")
      .description("Use Z Scale of Parent")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("set_inverse_pending")
      .sdna("flag", CHILDOF_SET_INVERSE)
      .label("Set Inverse Pending")
      .description("Set to true to request recalculation of the inverse matrix")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float_array("inverse_matrix", {4, 4}, PROP_MATRIX)
      .sdna("invmat")
      .animatable(false)
      .label("Inverse Matrix")
      .description("Transformation matrix to apply before")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_childof_inverse_matrix_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_armature_deform_targets(BlenderRNA *brna,
                                                       rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("ArmatureConstraintTargets");
  rna::StructBuilder srna = rna::add_struct(brna, "ArmatureConstraintTargets");
  srna.sdna("bConstraint")
      .label("Armature Deform Constraint Targets")
      .description("Collection of target bones and weights")
      .icon(ICON_CON_ARMATURE);

  rna::FunctionBuilder func = srna.add_function("new", "rna_ArmatureConstraint_target_new");
  func.use_self_id().use_main().description("Add a new target to the constraint");
  func.add_pointer("target")
      .struct_type("ConstraintTargetBone")
      .label("")
      .description("New target bone")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_ArmatureConstraint_target_remove");
  func.use_self_id().use_main().use_reports().description("Delete target from the constraint");
  func.add_pointer("target")
      .struct_type("ConstraintTargetBone")
      .label("")
      .description("Target to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("clear", "rna_ArmatureConstraint_target_clear");
  func.use_self_id().use_main().description("Delete all targets from object");
}

static void rna_def_constraint_armature_deform(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "ArmatureConstraint", "Constraint");
  srna.label("Armature Constraint")
      .description("Applies transformations done by the Armature modifier")
      .sdna_from("bArmatureConstraint", "data")
      .icon(ICON_CON_ARMATURE);

  RNA_define_lib_overridable(true);

  prop = srna.add_collection("targets")
             .sdna("targets")
             .struct_type("ConstraintTargetBone")
             .label("Targets")
             .description("Target Bones");
  rna_def_constraint_armature_deform_targets(brna, prop);

  srna.add_bool("use_deform_preserve_volume")
      .sdna("flag", CONSTRAINT_ARMATURE_QUATERNION)
      .label("Preserve Volume")
      .description("Deform rotation interpolation with quaternions")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_bone_envelopes")
      .sdna("flag", CONSTRAINT_ARMATURE_ENVELOPE)
      .label("Use Envelopes")
      .description(
          "Multiply weights by envelope for all bones, instead of acting like Vertex Group based "
          "blending. "
          "The specified weights are still used, and only the listed bones are considered.")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_current_location")
      .sdna("flag", CONSTRAINT_ARMATURE_CUR_LOCATION)
      .label("Use Current Location")
      .description(
          "Use the current bone location for envelopes and choosing B-Bone "
          "segments instead of rest position")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_kinematic(BlenderRNA *brna)
{
  static const EnumPropertyItem constraint_ik_axisref_items[] = {
      {0, "BONE", 0, "Bone", ""},
      {CONSTRAINT_IK_TARGETAXIS, "TARGET", 0, "Target", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem constraint_ik_type_items[] = {
      {CONSTRAINT_IK_COPYPOSE, "COPY_POSE", 0, "Copy Pose", ""},
      {CONSTRAINT_IK_DISTANCE, "DISTANCE", 0, "Distance", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "KinematicConstraint", "Constraint");
  srna.label("Kinematic Constraint")
      .description("Inverse Kinematics")
      .sdna_from("bKinematicConstraint", "data")
      .icon(ICON_CON_KINEMATIC);

  rna_def_constraint_target_common(srna);

  RNA_define_lib_overridable(true);

  srna.add_int("iterations")
      .range(0, 10000)
      .default_value(500)
      .label("Iterations")
      .description("Maximum number of solving iterations")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_pointer("pole_target")
      .sdna("poletar")
      .label("Pole Target")
      .description("Object for pole rotation")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_string("pole_subtarget")
      .sdna("polesubtarget")
      .label("Pole Sub-Target")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_float("pole_angle", PROP_ANGLE)
      .sdna("poleangle")
      .range(-M_PI, M_PI)
      .precision(4)
      .label("Pole Angle")
      .description("Pole rotation offset")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("weight")
      .range(0.01, 1.0f)
      .default_value(1.0f)
      .label("Weight")
      .description("For Tree-IK: Weight of position control for this target");

  srna.add_float("orient_weight")
      .sdna("orientweight")
      .range(0.01, 1.0f)
      .default_value(1.0f)
      .label("Orientation Weight")
      .description("For Tree-IK: Weight of orientation control for this target")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_int("chain_count")
      .sdna("rootbone")
      /* Changing the IK chain length requires a rebuild of depsgraph relations. This makes it
       * unsuitable for animation. */
      .animatable(false)
      .range(0, 255)
      .label("Chain Length")
      .description("How many bones are included in the IK effect - 0 uses all bones")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_bool("use_tail")
      .sdna("flag", CONSTRAINT_IK_TIP)
      .default_value(true)
      .label("Use Tail")
      .description("Include bone's tail as last element in chain")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_enum("reference_axis")
      .sdna_bitflag("flag")
      .items(constraint_ik_axisref_items)
      .label("Axis Reference")
      .description("Constraint axis Lock options relative to Bone or Target reference")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_bool("use_location")
      .sdna("flag", CONSTRAINT_IK_POS)
      .default_value(true)
      .label("Position")
      .description("Chain follows position of target")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_bool("lock_location_x")
      .sdna_negative("flag", CONSTRAINT_IK_NO_POS_X)
      .label("Lock X Pos")
      .description("Constraint position along X axis")
      .update(NC_OBJECT | ND_POSE, "rna_Constraint_dependency_update");

  srna.add_bool("lock_location_y")
      .sdna_negative("flag", CONSTRAINT_IK_NO_POS_Y)
      .label("Lock Y Pos")
      .description("Constraint position along Y axis")
      .update(NC_OBJECT | ND_POSE, "rna_Constraint_dependency_update");

  srna.add_bool("lock_location_z")
      .sdna_negative("flag", CONSTRAINT_IK_NO_POS_Z)
      .label("Lock Z Pos")
      .description("Constraint position along Z axis")
      .update(NC_OBJECT | ND_POSE, "rna_Constraint_dependency_update");

  srna.add_bool("use_rotation")
      .sdna("flag", CONSTRAINT_IK_ROT)
      .label("Rotation")
      .description("Chain follows rotation of target")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_bool("lock_rotation_x")
      .sdna_negative("flag", CONSTRAINT_IK_NO_ROT_X)
      .label("Lock X Rotation")
      .description("Constraint rotation along X axis")
      .update(NC_OBJECT | ND_POSE, "rna_Constraint_dependency_update");

  srna.add_bool("lock_rotation_y")
      .sdna_negative("flag", CONSTRAINT_IK_NO_ROT_Y)
      .label("Lock Y Rotation")
      .description("Constraint rotation along Y axis")
      .update(NC_OBJECT | ND_POSE, "rna_Constraint_dependency_update");

  srna.add_bool("lock_rotation_z")
      .sdna_negative("flag", CONSTRAINT_IK_NO_ROT_Z)
      .label("Lock Z Rotation")
      .description("Constraint rotation along Z axis")
      .update(NC_OBJECT | ND_POSE, "rna_Constraint_dependency_update");

  srna.add_bool("use_stretch")
      .sdna("flag", CONSTRAINT_IK_STRETCH)
      .default_value(true)
      .label("Stretch")
      .description("Enable IK Stretching")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_enum("ik_type")
      .sdna("type")
      .funcs(nullptr, "rna_Constraint_ik_type_set")
      .items(constraint_ik_type_items)
      .label("IK Type")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_enum("limit_mode")
      .sdna("mode")
      .items(constraint_distance_items)
      .label("Limit Mode")
      .description("Distances in relation to sphere of influence to allow")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_float("distance")
      .sdna("dist")
      .range(0.0, 100.0f)
      .label("Distance")
      .description("Radius of limiting sphere")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_track_to(BlenderRNA *brna)
{
  static const EnumPropertyItem up_items[] = {
      {TRACK_X, "UP_X", 0, "X", ""},
      {TRACK_Y, "UP_Y", 0, "Y", ""},
      {TRACK_Z, "UP_Z", 0, "Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "TrackToConstraint", "Constraint");
  srna.label("Track To Constraint").description("Aim the constrained object toward the target");

  rna_def_constraint_headtail_common(srna);

  srna.sdna_from("bTrackToConstraint", "data");

  rna_def_constraint_target_common(srna);

  srna.icon(ICON_CON_TRACKTO);

  RNA_define_lib_overridable(true);

  srna.add_enum("track_axis")
      .sdna("reserved1")
      .items(track_axis_items)
      .default_value(TRACK_nZ)
      .label("Track Axis")
      .description("Axis that points to the target object")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("up_axis")
      .sdna("reserved2")
      .items(up_items)
      .label("Up Axis")
      .description("Axis that points upward")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_target_z")
      .sdna("flags", TARGET_Z_UP)
      .label("Target Z")
      .description("Target's Z axis, not World Z axis, will constrain the Up direction")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_locate_like(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CopyLocationConstraint", "Constraint");
  srna.label("Copy Location Constraint")
      .description("Copy the location of the target")
      .icon(ICON_CON_LOCLIKE);

  rna_def_constraint_headtail_common(srna);

  srna.sdna_from("bLocateLikeConstraint", "data");

  rna_def_constraint_target_common(srna);

  RNA_define_lib_overridable(true);

  srna.add_bool("use_x")
      .sdna("flag", LOCLIKE_X)
      .default_value(true)
      .label("Copy X")
      .description("Copy the target's X location")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_y")
      .sdna("flag", LOCLIKE_Y)
      .default_value(true)
      .label("Copy Y")
      .description("Copy the target's Y location")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_z")
      .sdna("flag", LOCLIKE_Z)
      .default_value(true)
      .label("Copy Z")
      .description("Copy the target's Z location")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("invert_x")
      .sdna("flag", LOCLIKE_X_INVERT)
      .label("Invert X")
      .description("Invert the X location")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("invert_y")
      .sdna("flag", LOCLIKE_Y_INVERT)
      .label("Invert Y")
      .description("Invert the Y location")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("invert_z")
      .sdna("flag", LOCLIKE_Z_INVERT)
      .label("Invert Z")
      .description("Invert the Z location")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_offset")
      .sdna("flag", LOCLIKE_OFFSET)
      .label("Offset")
      .description("Add original location into copied location")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_rotate_like(BlenderRNA *brna)
{
  static const EnumPropertyItem mix_mode_items[] = {
      {ROTLIKE_MIX_REPLACE, "REPLACE", 0, "Replace", "Replace the original rotation with copied"},
      {ROTLIKE_MIX_ADD, "ADD", 0, "Add", "Add euler component values together"},
      {ROTLIKE_MIX_BEFORE,
       "BEFORE",
       0,
       "Before Original",
       "Apply copied rotation before original, as if the constraint target is a parent"},
      {ROTLIKE_MIX_AFTER,
       "AFTER",
       0,
       "After Original",
       "Apply copied rotation after original, as if the constraint target is a child"},
      {ROTLIKE_MIX_OFFSET,
       "OFFSET",
       0,
       "Offset (Legacy)",
       "Combine rotations like the original Offset checkbox. Does not work well for "
       "multiple axis rotations."},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "CopyRotationConstraint", "Constraint");
  srna.label("Copy Rotation Constraint")
      .description("Copy the rotation of the target")
      .sdna_from("bRotateLikeConstraint", "data")
      .icon(ICON_CON_ROTLIKE);

  rna_def_constraint_target_common(srna);

  RNA_define_lib_overridable(true);

  srna.add_bool("use_x")
      .sdna("flag", ROTLIKE_X)
      .default_value(true)
      .label("Copy X")
      .description("Copy the target's X rotation")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_y")
      .sdna("flag", ROTLIKE_Y)
      .default_value(true)
      .label("Copy Y")
      .description("Copy the target's Y rotation")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_z")
      .sdna("flag", ROTLIKE_Z)
      .default_value(true)
      .label("Copy Z")
      .description("Copy the target's Z rotation")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("invert_x")
      .sdna("flag", ROTLIKE_X_INVERT)
      .label("Invert X")
      .description("Invert the X rotation")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("invert_y")
      .sdna("flag", ROTLIKE_Y_INVERT)
      .label("Invert Y")
      .description("Invert the Y rotation")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("invert_z")
      .sdna("flag", ROTLIKE_Z_INVERT)
      .label("Invert Z")
      .description("Invert the Z rotation")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("euler_order")
      .sdna("euler_order")
      .items(euler_order_items)
      .label("Euler Order")
      .description("Explicitly specify the euler rotation order")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("mix_mode")
      .sdna("mix_mode")
      .items(mix_mode_items)
      .label("Mix Mode")
      .description("Specify how the copied and existing rotations are combined")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  /* DEPRECATED: replaced with mix_mode */
  srna.add_bool("use_offset")
      .funcs("rna_Constraint_RotLike_use_offset_get", "rna_Constraint_RotLike_use_offset_set")
      .label("Offset")
      .description("DEPRECATED: Add original rotation into copied rotation")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_size_like(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CopyScaleConstraint", "Constraint");
  srna.label("Copy Scale Constraint")
      .description("Copy the scale of the target")
      .sdna_from("bSizeLikeConstraint", "data")
      .icon(ICON_CON_SIZELIKE);

  rna_def_constraint_target_common(srna);

  RNA_define_lib_overridable(true);

  srna.add_bool("use_x")
      .sdna("flag", SIZELIKE_X)
      .default_value(true)
      .label("Copy X")
      .description("Copy the target's X scale")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_y")
      .sdna("flag", SIZELIKE_Y)
      .default_value(true)
      .label("Copy Y")
      .description("Copy the target's Y scale")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_z")
      .sdna("flag", SIZELIKE_Z)
      .default_value(true)
      .label("Copy Z")
      .description("Copy the target's Z scale")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("power")
      .sdna("power")
      .default_value(1.0f)
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .label("Power")
      .description("Raise the target's scale to the specified power")
      .translation_context(BLT_I18NCONTEXT_CONSTRAINT)
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_make_uniform")
      .sdna("flag", SIZELIKE_UNIFORM)
      .label("Make Uniform")
      .description(
          "Redistribute the copied change in volume equally "
          "between the three axes of the owner")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_offset")
      .sdna("flag", SIZELIKE_OFFSET)
      .label("Offset")
      .description("Combine original scale with copied scale")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_add")
      .sdna_negative("flag", SIZELIKE_MULTIPLY)
      .label("Additive")
      .description("Use addition instead of multiplication to combine scale (2.7 compatibility)")
      .translation_context(BLT_I18NCONTEXT_CONSTRAINT)
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_same_volume(BlenderRNA *brna)
{
  static const EnumPropertyItem axis_items[] = {
      {SAMEVOL_X, "SAMEVOL_X", 0, "X", ""},
      {SAMEVOL_Y, "SAMEVOL_Y", 0, "Y", ""},
      {SAMEVOL_Z, "SAMEVOL_Z", 0, "Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem mode_items[] = {
      {SAMEVOL_STRICT,
       "STRICT",
       0,
       "Strict",
       "Volume is strictly preserved, overriding the scaling of non-free axes"},
      {SAMEVOL_UNIFORM,
       "UNIFORM",
       0,
       "Uniform",
       "Volume is preserved when the object is scaled uniformly. "
       "Deviations from uniform scale on non-free axes are passed through."},
      {SAMEVOL_SINGLE_AXIS,
       "SINGLE_AXIS",
       0,
       "Single Axis",
       "Volume is preserved when the object is scaled only on the free axis. "
       "Non-free axis scaling is passed through."},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MaintainVolumeConstraint", "Constraint");
  srna.label("Maintain Volume Constraint")
      .description("Maintain a constant volume along a single scaling axis")
      .sdna_from("bSameVolumeConstraint", "data")
      .icon(ICON_CON_SAMEVOL);

  RNA_define_lib_overridable(true);

  srna.add_enum("free_axis")
      .sdna("free_axis")
      .items(axis_items)
      .default_value(SAMEVOL_Y)
      .label("Free Axis")
      .description("The free scaling axis of the object")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("mode")
      .sdna("mode")
      .items(mode_items)
      .label("Mode")
      .description("The way the constraint treats original non-free axis scaling")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("volume")
      .range(0.0f, FLT_MAX)
      .soft_range(0.001f, 100.0f)
      .step(1)
      .default_value(1.0f)
      .label("Volume")
      .description("Volume of the bone at rest")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_transform_like(BlenderRNA *brna)
{
  static const EnumPropertyItem mix_mode_items[] = {
      {TRANSLIKE_MIX_REPLACE,
       "REPLACE",
       0,
       "Replace",
       "Replace the original transformation with copied"},
      RNA_ENUM_ITEM_SEPR,
      {TRANSLIKE_MIX_BEFORE_FULL,
       "BEFORE_FULL",
       0,
       "Before Original (Full)",
       "Apply copied transformation before original, using simple matrix multiplication as if "
       "the constraint target is a parent in Full Inherit Scale mode. "
       "Will create shear when combining rotation and non-uniform scale."},
      {TRANSLIKE_MIX_BEFORE,
       "BEFORE",
       0,
       "Before Original (Aligned)",
       "Apply copied transformation before original, as if the constraint target is a parent in "
       "Aligned Inherit Scale mode. This effectively uses Full for location and Split Channels "
       "for rotation and scale."},
      {TRANSLIKE_MIX_BEFORE_SPLIT,
       "BEFORE_SPLIT",
       0,
       "Before Original (Split Channels)",
       "Apply copied transformation before original, handling location, rotation and scale "
       "separately, similar to a sequence of three Copy constraints"},
      RNA_ENUM_ITEM_SEPR,
      {TRANSLIKE_MIX_AFTER_FULL,
       "AFTER_FULL",
       0,
       "After Original (Full)",
       "Apply copied transformation after original, using simple matrix multiplication as if "
       "the constraint target is a child in Full Inherit Scale mode. "
       "Will create shear when combining rotation and non-uniform scale."},
      {TRANSLIKE_MIX_AFTER,
       "AFTER",
       0,
       "After Original (Aligned)",
       "Apply copied transformation after original, as if the constraint target is a child in "
       "Aligned Inherit Scale mode. This effectively uses Full for location and Split Channels "
       "for rotation and scale."},
      {TRANSLIKE_MIX_AFTER_SPLIT,
       "AFTER_SPLIT",
       0,
       "After Original (Split Channels)",
       "Apply copied transformation after original, handling location, rotation and scale "
       "separately, similar to a sequence of three Copy constraints"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "CopyTransformsConstraint", "Constraint");
  srna.label("Copy Transforms Constraint").description("Copy all the transforms of the target");

  rna_def_constraint_headtail_common(srna);

  srna.sdna_from("bTransLikeConstraint", "data").icon(ICON_CON_TRANSLIKE);

  rna_def_constraint_target_common(srna);

  RNA_define_lib_overridable(true);

  srna.add_bool("remove_target_shear")
      .sdna("flag", TRANSLIKE_REMOVE_TARGET_SHEAR)
      .label("Remove Target Shear")
      .description("Remove shear from the target transformation before combining")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("mix_mode")
      .sdna("mix_mode")
      .items(mix_mode_items)
      .label("Mix Mode")
      .description("Specify how the copied and existing transformations are combined")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_minmax(BlenderRNA *brna)
{
  static const EnumPropertyItem minmax_items[] = {
      {TRACK_X, "FLOOR_X", 0, "X", ""},
      {TRACK_Y, "FLOOR_Y", 0, "Y", ""},
      {TRACK_Z, "FLOOR_Z", 0, "Z", ""},
      {TRACK_nX, "FLOOR_NEGATIVE_X", 0, "-X", ""},
      {TRACK_nY, "FLOOR_NEGATIVE_Y", 0, "-Y", ""},
      {TRACK_nZ, "FLOOR_NEGATIVE_Z", 0, "-Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "FloorConstraint", "Constraint");
  srna.label("Floor Constraint")
      .description("Use the target object for location limitation")
      .sdna_from("bMinMaxConstraint", "data")
      .icon(ICON_CON_FLOOR);

  rna_def_constraint_target_common(srna);

  RNA_define_lib_overridable(true);

  srna.add_enum("floor_location")
      .sdna("minmaxflag")
      .items(minmax_items)
      .default_value(TRACK_Z)
      .label("Floor Location")
      .description("Location of target that object will not pass through")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_rotation")
      .sdna("flag", MINMAX_USEROT)
      .label("Use Rotation")
      .description("Use the target's rotation to determine floor")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("offset", PROP_DISTANCE)
      .soft_range(-100.0f, 100.0f)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Offset")
      .description("Offset of floor from object origin")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_action(BlenderRNA *brna)
{
  static const EnumPropertyItem transform_channel_items[] = {
      {20, "LOCATION_X", 0, "X Location", ""},
      {21, "LOCATION_Y", 0, "Y Location", ""},
      {22, "LOCATION_Z", 0, "Z Location", ""},
      {00, "ROTATION_X", 0, "X Rotation", ""},
      {01, "ROTATION_Y", 0, "Y Rotation", ""},
      {02, "ROTATION_Z", 0, "Z Rotation", ""},
      {10, "SCALE_X", 0, "X Scale", ""},
      {11, "SCALE_Y", 0, "Y Scale", ""},
      {12, "SCALE_Z", 0, "Z Scale", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem mix_mode_items[] = {
      {ACTCON_MIX_REPLACE,
       "REPLACE",
       0,
       "Replace",
       "Replace the original transformation with the action channels"},
      RNA_ENUM_ITEM_SEPR,
      {ACTCON_MIX_BEFORE_FULL,
       "BEFORE_FULL",
       0,
       "Before Original (Full)",
       "Apply the action channels before the original transformation, as if applied to an "
       "imaginary parent in Full Inherit Scale mode. Will create shear when combining rotation "
       "and non-uniform scale."},
      {ACTCON_MIX_BEFORE,
       "BEFORE",
       0,
       "Before Original (Aligned)",
       "Apply the action channels before the original transformation, as if applied to an "
       "imaginary parent in Aligned Inherit Scale mode. This effectively uses Full for location "
       "and Split Channels for rotation and scale."},
      {ACTCON_MIX_BEFORE_SPLIT,
       "BEFORE_SPLIT",
       0,
       "Before Original (Split Channels)",
       "Apply the action channels before the original transformation, handling location, rotation "
       "and scale separately"},
      RNA_ENUM_ITEM_SEPR,
      {ACTCON_MIX_AFTER_FULL,
       "AFTER_FULL",
       0,
       "After Original (Full)",
       "Apply the action channels after the original transformation, as if applied to an "
       "imaginary child in Full Inherit Scale mode. Will create shear when combining rotation "
       "and non-uniform scale."},
      {ACTCON_MIX_AFTER,
       "AFTER",
       0,
       "After Original (Aligned)",
       "Apply the action channels after the original transformation, as if applied to an "
       "imaginary child in Aligned Inherit Scale mode. This effectively uses Full for location "
       "and Split Channels for rotation and scale."},
      {ACTCON_MIX_AFTER_SPLIT,
       "AFTER_SPLIT",
       0,
       "After Original (Split Channels)",
       "Apply the action channels after the original transformation, handling location, rotation "
       "and scale separately"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ActionConstraint", "Constraint");
  srna.label("Action Constraint")
      .description("Map an action to the transform axes of a bone")
      .sdna_from("bActionConstraint", "data")
      .icon(ICON_CON_ACTION);

  rna_def_constraint_target_common(srna);

  RNA_define_lib_overridable(true);

  srna.add_enum("mix_mode")
      .sdna("mix_mode")
      .items(mix_mode_items)
      .funcs(nullptr, "rna_ActionConstraint_mix_mode_set")
      .label("Mix Mode")
      .description("Specify how existing transformations and the action channels are combined")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("transform_channel")
      .sdna("type")
      .default_value(20)
      .items(transform_channel_items)
      .label("Transform Channel")
      .description("Transformation channel from the target that is used to key the Action")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_pointer("action")
      .sdna("act")
      .funcs(nullptr, "rna_ActionConstraint_action_set", nullptr, "rna_Action_id_poll")
      .label("Action")
      .description("The constraining action")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  /* This property is not necessary for the Python API (that is better off using
   * slot references/pointers directly), but it is needed for library overrides
   * to work. */
  srna.add_int("action_slot_handle")
      .sdna("action_slot_handle")
      .funcs(nullptr, "rna_ActionConstraint_action_slot_handle_set")
      .label("Action Slot Handle")
      .description(
          "A number that identifies which sub-set of the Action is considered "
          "to be for this Action Constraint")
      .overridable_library()
      .override_funcs("rna_ActionConstraint_action_slot_handle_override_diff", nullptr, nullptr)
      .update(NC_ANIMATION | ND_NLA_ACTCHANGE, "rna_Constraint_update");

  srna.add_string("last_slot_identifier")
      .sdna("last_slot_identifier")
      .label("Last Action Slot Identifier")
      .description(
          "The identifier of the most recently assigned action slot. The slot identifies which "
          "sub-set of the Action is considered to be for this constraint, and its identifier is "
          "used "
          "to find the right slot when assigning an Action.");

  srna.add_pointer("action_slot")
      .struct_type("ActionSlot")
      .editable()
      .animatable(false)
      .label("Action Slot")
      .description(
          "The slot identifies which sub-set of the Action is considered to be for this "
          "strip, and its name is used to find the right slot when assigning another Action")
      .funcs("rna_ActionConstraint_action_slot_get", "rna_ActionConstraint_action_slot_set")
      .update(NC_ANIMATION | ND_NLA_ACTCHANGE, "rna_Constraint_update")
      /* `strip.action_slot` is exposed to RNA as a pointer for things like the action slot
       * selector in the GUI. The ground truth of the assigned slot, however, is
       * `action_slot_handle` declared above. That property is used for library override
       * operations, and this pointer property should just be ignored.
       *
       * This needs PROPOVERRIDE_IGNORE; PROPOVERRIDE_NO_COMPARISON is not suitable here. This
       * property should act as if it is an overridable property (as from the user's perspective,
       * it is), but an override operation should not be created for it. It will be created for
       * `action_slot_handle`, and that's enough. */
      .override_ignore();

  srna.add_collection("action_suitable_slots")
      .struct_type("ActionSlot")
      .funcs("rna_iterator_ActionConstraint_action_suitable_slots_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_dereference_get")
      .label("Action Slots")
      .description("The list of action slots suitable for this NLA strip");

  srna.add_bool("use_bone_object_action")
      .sdna("flag", ACTCON_BONE_USE_OBJECT_ACTION)
      .label("Object Action")
      .description(
          "Bones only: apply the object's transformation channels of the action "
          "to the constrained bone, instead of bone's channels")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_int("frame_start", PROP_TIME)
      .sdna("start")
      .range(MINAFRAME, MAXFRAME)
      .label("Start Frame")
      .description("First frame of the Action to use")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_int("frame_end", PROP_TIME)
      .sdna("end")
      .range(MINAFRAME, MAXFRAME)
      .label("End Frame")
      .description("Last frame of the Action to use")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("max")
      .sdna("max")
      .range(-1000.0f, 1000.0f)
      .label("Maximum")
      .description("Maximum value for target channel range")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update")
      .funcs(nullptr, nullptr, "rna_ActionConstraint_minmax_range");

  srna.add_float("min")
      .sdna("min")
      .range(-1000.0f, 1000.0f)
      .label("Minimum")
      .description("Minimum value for target channel range")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update")
      .funcs(nullptr, nullptr, "rna_ActionConstraint_minmax_range");

  srna.add_float("eval_time", PROP_FACTOR)
      .sdna("eval_time")
      .range(0.0f, 1.0f)
      .label("Evaluation Time")
      .description("Interpolates between Action Start and End frames")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_eval_time")
      .sdna("flag", ACTCON_USE_EVAL_TIME)
      .label("Use Evaluation Time")
      .description(
          "Interpolate between Action Start and End frames, with the Evaluation "
          "Time slider instead of the Target object/bone")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_locked_track(BlenderRNA *brna)
{
  static const EnumPropertyItem lock_items[] = {
      {TRACK_X, "LOCK_X", 0, "X", ""},
      {TRACK_Y, "LOCK_Y", 0, "Y", ""},
      {TRACK_Z, "LOCK_Z", 0, "Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "LockedTrackConstraint", "Constraint");
  srna.label("Locked Track Constraint")
      .description("Point toward the target along the track axis, while locking the other axis")
      .icon(ICON_CON_LOCKTRACK);

  rna_def_constraint_headtail_common(srna);

  srna.sdna_from("bLockTrackConstraint", "data");

  rna_def_constraint_target_common(srna);

  RNA_define_lib_overridable(true);

  srna.add_enum("track_axis")
      .sdna("trackflag")
      .items(track_axis_items)
      .default_value(TRACK_Y)
      .label("Track Axis")
      .description("Axis that points to the target object")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("lock_axis")
      .sdna("lockflag")
      .items(lock_items)
      .default_value(LOCK_Z)
      .label("Locked Axis")
      .description("Axis that points upward")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_follow_path(BlenderRNA *brna)
{
  static const EnumPropertyItem forwardpath_items[] = {
      {TRACK_X, "FORWARD_X", 0, "X", ""},
      {TRACK_Y, "FORWARD_Y", 0, "Y", ""},
      {TRACK_Z, "FORWARD_Z", 0, "Z", ""},
      {TRACK_nX, "TRACK_NEGATIVE_X", 0, "-X", ""},
      {TRACK_nY, "TRACK_NEGATIVE_Y", 0, "-Y", ""},
      {TRACK_nZ, "TRACK_NEGATIVE_Z", 0, "-Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem pathup_items[] = {
      {TRACK_X, "UP_X", 0, "X", ""},
      {TRACK_Y, "UP_Y", 0, "Y", ""},
      {TRACK_Z, "UP_Z", 0, "Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "FollowPathConstraint", "Constraint");
  srna.label("Follow Path Constraint")
      .description("Lock motion to the target path")
      .sdna_from("bFollowPathConstraint", "data")
      .icon(ICON_CON_FOLLOWPATH);

  RNA_define_lib_overridable(true);

  srna.add_pointer("target")
      .sdna("tar")
      .funcs(nullptr, nullptr, nullptr, "rna_Curve_object_poll")
      .label("Target")
      .description("Target Curve object")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_float("offset", PROP_TIME)
      .range(MINAFRAME, MAXFRAME)
      .label("Offset")
      .description("Offset from the position corresponding to the time frame")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("offset_factor", PROP_FACTOR)
      .sdna("offset_fac")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(0.01)
      .label("Offset Factor")
      .description("Percentage value defining target position along length of curve")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("forward_axis")
      .sdna("trackflag")
      .items(forwardpath_items)
      .default_value(TRACK_Y)
      .label("Forward Axis")
      .description("Axis that points forward along the path")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("up_axis")
      .sdna("upflag")
      .items(pathup_items)
      .default_value(UP_Z)
      .label("Up Axis")
      .description("Axis that points upward")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_curve_follow")
      .sdna("followflag", FOLLOWPATH_FOLLOW)
      .label("Follow Curve")
      .description("Object will follow the heading and banking of the curve")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_fixed_location")
      .sdna("followflag", FOLLOWPATH_STATIC)
      .label("Fixed Position")
      .description(
          "Object will stay locked to a single point somewhere along the length of the curve "
          "regardless of time")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_curve_radius")
      .sdna("followflag", FOLLOWPATH_RADIUS)
      .label("Curve Radius")
      .description("Object is scaled by the curve radius")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_stretch_to(BlenderRNA *brna)
{
  static const EnumPropertyItem volume_items[] = {
      {VOLUME_XZ, "VOLUME_XZX", 0, "XZ", ""},
      {VOLUME_X, "VOLUME_X", 0, "X", ""},
      {VOLUME_Z, "VOLUME_Z", 0, "Z", ""},
      {NO_VOLUME, "NO_VOLUME", 0, "None", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem plane_items[] = {
      {PLANE_X, "PLANE_X", 0, "XZ", "Rotate around local X, then Z"},
      {PLANE_Z, "PLANE_Z", 0, "ZX", "Rotate around local Z, then X"},
      {SWING_Y,
       "SWING_Y",
       0,
       "Swing",
       "Use the smallest single axis rotation, similar to Damped Track"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "StretchToConstraint", "Constraint");
  srna.label("Stretch To Constraint")
      .description("Stretch to meet the target object")
      .icon(ICON_CON_STRETCHTO);

  rna_def_constraint_headtail_common(srna);

  srna.sdna_from("bStretchToConstraint", "data");

  rna_def_constraint_target_common(srna);

  RNA_define_lib_overridable(true);

  srna.add_enum("volume")
      .sdna("volmode")
      .items(volume_items)
      .label("Maintain Volume")
      .description("Maintain the object's volume as it stretches")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("keep_axis")
      .sdna("plane")
      .items(plane_items)
      .default_value(SWING_Y)
      .label("Keep Axis")
      .description("The rotation type and axis order to use")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("rest_length", PROP_DISTANCE)
      .sdna("orglength")
      .range(0.0f, 1000.0f)
      .soft_range(0, 100.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Original Length")
      .description("Length at rest position")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("bulge")
      .range(0.0, 100.0f)
      .default_value(1.0f)
      .label("Volume Variation")
      .description("Factor between volume variation and stretching")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_bulge_min")
      .sdna("flag", STRETCHTOCON_USE_BULGE_MIN)
      .label("Use Volume Variation Minimum")
      .description("Use lower limit for volume variation")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_bulge_max")
      .sdna("flag", STRETCHTOCON_USE_BULGE_MAX)
      .label("Use Volume Variation Maximum")
      .description("Use upper limit for volume variation")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("bulge_min")
      .range(0.0, 1.0f)
      .default_value(1.0f)
      .label("Volume Variation Minimum")
      .description("Minimum volume stretching factor")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("bulge_max")
      .range(1.0, 100.0f)
      .default_value(1.0f)
      .label("Volume Variation Maximum")
      .description("Maximum volume stretching factor")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("bulge_smooth", PROP_FACTOR)
      .range(0.0, 1.0f)
      .label("Volume Variation Smoothness")
      .description("Strength of volume stretching clamping")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_clamp_to(BlenderRNA *brna)
{
  static const EnumPropertyItem clamp_items[] = {
      {CLAMPTO_AUTO, "CLAMPTO_AUTO", 0, "Auto", ""},
      {CLAMPTO_X, "CLAMPTO_X", 0, "X", ""},
      {CLAMPTO_Y, "CLAMPTO_Y", 0, "Y", ""},
      {CLAMPTO_Z, "CLAMPTO_Z", 0, "Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ClampToConstraint", "Constraint");
  srna.label("Clamp To Constraint")
      .description("Constrain an object's location to the nearest point along the target path")
      .sdna_from("bClampToConstraint", "data")
      .icon(ICON_CON_CLAMPTO);

  RNA_define_lib_overridable(true);

  srna.add_pointer("target")
      .sdna("tar")
      .funcs(nullptr, nullptr, nullptr, "rna_Curve_object_poll")
      .label("Target")
      .description("Target Object (Curves only)")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_enum("main_axis")
      .sdna("flag")
      .items(clamp_items)
      .label("Main Axis")
      .description("Main axis of movement")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_cyclic")
      .sdna("flag2", CLAMPTO_CYCLIC)
      .label("Cyclic")
      .description("Treat curve as cyclic curve (no clamping to curve bounding box)")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_transform(BlenderRNA *brna)
{
  static const EnumPropertyItem transform_items[] = {
      {TRANS_LOCATION, "LOCATION", 0, "Location", ""},
      {TRANS_ROTATION, "ROTATION", 0, "Rotation", ""},
      {TRANS_SCALE, "SCALE", 0, "Scale", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem mix_mode_loc_items[] = {
      {TRANS_MIXLOC_REPLACE, "REPLACE", 0, "Replace", "Replace component values"},
      {TRANS_MIXLOC_ADD, "ADD", 0, "Add", "Add component values together"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem mix_mode_rot_items[] = {
      {TRANS_MIXROT_REPLACE, "REPLACE", 0, "Replace", "Replace component values"},
      {TRANS_MIXROT_ADD, "ADD", 0, "Add", "Add component values together"},
      {TRANS_MIXROT_BEFORE,
       "BEFORE",
       0,
       "Before Original",
       "Apply new rotation before original, as if it was on a parent"},
      {TRANS_MIXROT_AFTER,
       "AFTER",
       0,
       "After Original",
       "Apply new rotation after original, as if it was on a child"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem mix_mode_scale_items[] = {
      {TRANS_MIXSCALE_REPLACE, "REPLACE", 0, "Replace", "Replace component values"},
      {TRANS_MIXSCALE_MULTIPLY, "MULTIPLY", 0, "Multiply", "Multiply component values together"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "TransformConstraint", "Constraint");
  srna.label("Transformation Constraint")
      .description("Map transformations of the target to the object")
      .sdna_from("bTransformConstraint", "data")
      .icon(ICON_CON_TRANSFORM);

  rna_def_constraint_target_common(srna);

  RNA_define_lib_overridable(true);

  srna.add_enum("map_from")
      .sdna("from")
      .items(transform_items)
      .label("Map From")
      .description("The transformation type to use from the target")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("map_to")
      .sdna("to")
      .items(transform_items)
      .label("Map To")
      .description("The transformation type to affect on the constrained object")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("map_to_x_from")
      .sdna("map[0]")
      .items(rna_enum_axis_xyz_items)
      .label("Map To X From")
      .description("The source axis constrained object's X axis uses")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("map_to_y_from")
      .sdna("map[1]")
      .items(rna_enum_axis_xyz_items)
      .default_value(1)
      .label("Map To Y From")
      .description("The source axis constrained object's Y axis uses")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("map_to_z_from")
      .sdna("map[2]")
      .items(rna_enum_axis_xyz_items)
      .default_value(2)
      .label("Map To Z From")
      .description("The source axis constrained object's Z axis uses")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_motion_extrapolate")
      .sdna("expo", CLAMPTO_CYCLIC)
      .label("Extrapolate Motion")
      .description("Extrapolate ranges")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("from_rotation_mode")
      .sdna("from_rotation_mode")
      .items(rna_enum_driver_target_rotation_mode_items)
      .label("From Mode")
      .description("Specify the type of rotation channels to use")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("to_euler_order")
      .sdna("to_euler_order")
      .items(euler_order_items)
      .label("To Order")
      .description("Explicitly specify the output euler rotation order")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  /* Loc */
  srna.add_float("from_min_x", PROP_DISTANCE)
      .sdna("from_min[0]")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("From Minimum X")
      .description("Bottom range of X axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("from_min_y", PROP_DISTANCE)
      .sdna("from_min[1]")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("From Minimum Y")
      .description("Bottom range of Y axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("from_min_z", PROP_DISTANCE)
      .sdna("from_min[2]")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("From Minimum Z")
      .description("Bottom range of Z axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("from_max_x", PROP_DISTANCE)
      .sdna("from_max[0]")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("From Maximum X")
      .description("Top range of X axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("from_max_y", PROP_DISTANCE)
      .sdna("from_max[1]")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("From Maximum Y")
      .description("Top range of Y axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("from_max_z", PROP_DISTANCE)
      .sdna("from_max[2]")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("From Maximum Z")
      .description("Top range of Z axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_min_x", PROP_DISTANCE)
      .sdna("to_min[0]")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("To Minimum X")
      .description("Bottom range of X axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_min_y", PROP_DISTANCE)
      .sdna("to_min[1]")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("To Minimum Y")
      .description("Bottom range of Y axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_min_z", PROP_DISTANCE)
      .sdna("to_min[2]")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("To Minimum Z")
      .description("Bottom range of Z axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_max_x", PROP_DISTANCE)
      .sdna("to_max[0]")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("To Maximum X")
      .description("Top range of X axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_max_y", PROP_DISTANCE)
      .sdna("to_max[1]")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("To Maximum Y")
      .description("Top range of Y axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_max_z", PROP_DISTANCE)
      .sdna("to_max[2]")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("To Maximum Z")
      .description("Top range of Z axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("mix_mode")
      .sdna("mix_mode_loc")
      .items(mix_mode_loc_items)
      .label("Location Mix Mode")
      .description("Specify how to combine the new location with original")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  /* Rot */
  srna.add_float("from_min_x_rot", PROP_ANGLE)
      .sdna("from_min_rot[0]")
      .soft_range(DEG2RADF(-180.0f), DEG2RADF(180.0f))
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("From Minimum X")
      .description("Bottom range of X axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("from_min_y_rot", PROP_ANGLE)
      .sdna("from_min_rot[1]")
      .soft_range(DEG2RADF(-180.0f), DEG2RADF(180.0f))
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("From Minimum Y")
      .description("Bottom range of Y axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("from_min_z_rot", PROP_ANGLE)
      .sdna("from_min_rot[2]")
      .soft_range(DEG2RADF(-180.0f), DEG2RADF(180.0f))
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("From Minimum Z")
      .description("Bottom range of Z axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("from_max_x_rot", PROP_ANGLE)
      .sdna("from_max_rot[0]")
      .soft_range(DEG2RADF(-180.0f), DEG2RADF(180.0f))
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("From Maximum X")
      .description("Top range of X axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("from_max_y_rot", PROP_ANGLE)
      .sdna("from_max_rot[1]")
      .soft_range(DEG2RADF(-180.0f), DEG2RADF(180.0f))
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("From Maximum Y")
      .description("Top range of Y axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("from_max_z_rot", PROP_ANGLE)
      .sdna("from_max_rot[2]")
      .soft_range(DEG2RADF(-180.0f), DEG2RADF(180.0f))
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("From Maximum Z")
      .description("Top range of Z axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_min_x_rot", PROP_ANGLE)
      .sdna("to_min_rot[0]")
      .soft_range(DEG2RADF(-180.0f), DEG2RADF(180.0f))
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("To Minimum X")
      .description("Bottom range of X axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_min_y_rot", PROP_ANGLE)
      .sdna("to_min_rot[1]")
      .soft_range(DEG2RADF(-180.0f), DEG2RADF(180.0f))
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("To Minimum Y")
      .description("Bottom range of Y axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_min_z_rot", PROP_ANGLE)
      .sdna("to_min_rot[2]")
      .soft_range(DEG2RADF(-180.0f), DEG2RADF(180.0f))
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("To Minimum Z")
      .description("Bottom range of Z axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_max_x_rot", PROP_ANGLE)
      .sdna("to_max_rot[0]")
      .soft_range(DEG2RADF(-180.0f), DEG2RADF(180.0f))
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("To Maximum X")
      .description("Top range of X axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_max_y_rot", PROP_ANGLE)
      .sdna("to_max_rot[1]")
      .soft_range(DEG2RADF(-180.0f), DEG2RADF(180.0f))
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("To Maximum Y")
      .description("Top range of Y axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_max_z_rot", PROP_ANGLE)
      .sdna("to_max_rot[2]")
      .soft_range(DEG2RADF(-180.0f), DEG2RADF(180.0f))
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("To Maximum Z")
      .description("Top range of Z axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("mix_mode_rot")
      .sdna("mix_mode_rot")
      .items(mix_mode_rot_items)
      .label("Rotation Mix Mode")
      .description("Specify how to combine the new rotation with original")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  /* Scale */
  srna.add_float("from_min_x_scale")
      .sdna("from_min_scale[0]")
      .soft_range(-1000.0f, 1000.0f)
      .default_value(1.0f)
      .label("From Minimum X")
      .description("Bottom range of X axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("from_min_y_scale")
      .sdna("from_min_scale[1]")
      .soft_range(-1000.0f, 1000.0f)
      .default_value(1.0f)
      .label("From Minimum Y")
      .description("Bottom range of Y axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("from_min_z_scale")
      .sdna("from_min_scale[2]")
      .soft_range(-1000.0f, 1000.0f)
      .default_value(1.0f)
      .label("From Minimum Z")
      .description("Bottom range of Z axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("from_max_x_scale")
      .sdna("from_max_scale[0]")
      .soft_range(-1000.0f, 1000.0f)
      .default_value(1.0f)
      .label("From Maximum X")
      .description("Top range of X axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("from_max_y_scale")
      .sdna("from_max_scale[1]")
      .soft_range(-1000.0f, 1000.0f)
      .default_value(1.0f)
      .label("From Maximum Y")
      .description("Top range of Y axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("from_max_z_scale")
      .sdna("from_max_scale[2]")
      .soft_range(-1000.0f, 1000.0f)
      .default_value(1.0f)
      .label("From Maximum Z")
      .description("Top range of Z axis source motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_min_x_scale")
      .sdna("to_min_scale[0]")
      .soft_range(-1000.0f, 1000.0f)
      .default_value(1.0f)
      .label("To Minimum X")
      .description("Bottom range of X axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_min_y_scale")
      .sdna("to_min_scale[1]")
      .soft_range(-1000.0f, 1000.0f)
      .default_value(1.0f)
      .label("To Minimum Y")
      .description("Bottom range of Y axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_min_z_scale")
      .sdna("to_min_scale[2]")
      .soft_range(-1000.0f, 1000.0f)
      .default_value(1.0f)
      .label("To Minimum Z")
      .description("Bottom range of Z axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_max_x_scale")
      .sdna("to_max_scale[0]")
      .soft_range(-1000.0f, 1000.0f)
      .default_value(1.0f)
      .label("To Maximum X")
      .description("Top range of X axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_max_y_scale")
      .sdna("to_max_scale[1]")
      .soft_range(-1000.0f, 1000.0f)
      .default_value(1.0f)
      .label("To Maximum Y")
      .description("Top range of Y axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("to_max_z_scale")
      .sdna("to_max_scale[2]")
      .soft_range(-1000.0f, 1000.0f)
      .default_value(1.0f)
      .label("To Maximum Z")
      .description("Top range of Z axis destination motion")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("mix_mode_scale")
      .sdna("mix_mode_scale")
      .items(mix_mode_scale_items)
      .label("Scale Mix Mode")
      .description("Specify how to combine the new scale with original")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_location_limit(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "LimitLocationConstraint", "Constraint");
  srna.label("Limit Location Constraint")
      .description("Limit the location of the constrained object")
      .sdna_from("bLocLimitConstraint", "data")
      .icon(ICON_CON_LOCLIMIT);

  RNA_define_lib_overridable(true);

  srna.add_bool("use_min_x")
      .sdna("flag", LIMIT_XMIN)
      .label("Minimum X")
      .description("Use the minimum X value")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_min_y")
      .sdna("flag", LIMIT_YMIN)
      .label("Minimum Y")
      .description("Use the minimum Y value")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_min_z")
      .sdna("flag", LIMIT_ZMIN)
      .label("Minimum Z")
      .description("Use the minimum Z value")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_max_x")
      .sdna("flag", LIMIT_XMAX)
      .label("Maximum X")
      .description("Use the maximum X value")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_max_y")
      .sdna("flag", LIMIT_YMAX)
      .label("Maximum Y")
      .description("Use the maximum Y value")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_max_z")
      .sdna("flag", LIMIT_ZMAX)
      .label("Maximum Z")
      .description("Use the maximum Z value")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("min_x", PROP_DISTANCE)
      .sdna("xmin")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Minimum X")
      .description("Lowest X value to allow")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("min_y", PROP_DISTANCE)
      .sdna("ymin")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Minimum Y")
      .description("Lowest Y value to allow")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("min_z", PROP_DISTANCE)
      .sdna("zmin")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Minimum Z")
      .description("Lowest Z value to allow")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("max_x", PROP_DISTANCE)
      .sdna("xmax")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Maximum X")
      .description("Highest X value to allow")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("max_y", PROP_DISTANCE)
      .sdna("ymax")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Maximum Y")
      .description("Highest Y value to allow")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("max_z", PROP_DISTANCE)
      .sdna("zmax")
      .soft_range(-1000.0f, 1000.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Maximum Z")
      .description("Highest Z value to allow")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_transform_limit")
      .sdna("flag2", LIMIT_TRANSFORM)
      .label("Affect Transform")
      .description("Transform tools are affected by this constraint as well")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_rotation_limit(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "LimitRotationConstraint", "Constraint");
  srna.label("Limit Rotation Constraint")
      .description("Limit the rotation of the constrained object")
      .sdna_from("bRotLimitConstraint", "data")
      .icon(ICON_CON_ROTLIMIT);

  RNA_define_lib_overridable(true);

  srna.add_bool("use_limit_x")
      .sdna("flag", LIMIT_XROT)
      .label("Limit X")
      .description("Use the minimum X value")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_limit_y")
      .sdna("flag", LIMIT_YROT)
      .label("Limit Y")
      .description("Use the minimum Y value")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_limit_z")
      .sdna("flag", LIMIT_ZROT)
      .label("Limit Z")
      .description("Use the minimum Z value")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("min_x", PROP_ANGLE)
      .sdna("xmin")
      .range(-1000.0, 1000.0f)
      .soft_range(-2 * M_PI, 2 * M_PI)
      .precision(1.0f)
      .label("Minimum X")
      .description("Lower X angle bound")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("min_y", PROP_ANGLE)
      .sdna("ymin")
      .range(-1000.0, 1000.0f)
      .soft_range(-2 * M_PI, 2 * M_PI)
      .precision(1.0f)
      .label("Minimum Y")
      .description("Lower Y angle bound")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("min_z", PROP_ANGLE)
      .sdna("zmin")
      .range(-1000.0, 1000.0f)
      .soft_range(-2 * M_PI, 2 * M_PI)
      .precision(1.0f)
      .label("Minimum Z")
      .description("Lower Z angle bound")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("max_x", PROP_ANGLE)
      .sdna("xmax")
      .range(-1000.0, 1000.0f)
      .soft_range(-2 * M_PI, 2 * M_PI)
      .precision(1.0f)
      .label("Maximum X")
      .description("Upper X angle bound")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("max_y", PROP_ANGLE)
      .sdna("ymax")
      .range(-1000.0, 1000.0f)
      .soft_range(-2 * M_PI, 2 * M_PI)
      .precision(1.0f)
      .label("Maximum Y")
      .description("Upper Y angle bound")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("max_z", PROP_ANGLE)
      .sdna("zmax")
      .range(-1000.0, 1000.0f)
      .soft_range(-2 * M_PI, 2 * M_PI)
      .precision(1.0f)
      .label("Maximum Z")
      .description("Upper Z angle bound")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("euler_order")
      .sdna("euler_order")
      .items(euler_order_items)
      .label("Euler Order")
      .description("Explicitly specify the euler rotation order")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_transform_limit")
      .sdna("flag2", LIMIT_TRANSFORM)
      .label("Affect Transform")
      .description("Transform tools are affected by this constraint as well")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_legacy_behavior")
      .sdna("flag", LIMIT_ROT_LEGACY_BEHAVIOR)
      .label("Legacy Behavior")
      .description(
          "Use the old semi-broken behavior that does not understand that rotations loop around")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_size_limit(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "LimitScaleConstraint", "Constraint");
  srna.label("Limit Size Constraint")
      .description("Limit the scaling of the constrained object")
      .sdna_from("bSizeLimitConstraint", "data")
      .icon(ICON_CON_SIZELIMIT);

  RNA_define_lib_overridable(true);

  srna.add_bool("use_min_x")
      .sdna("flag", LIMIT_XMIN)
      .label("Minimum X")
      .description("Use the minimum X value")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_min_y")
      .sdna("flag", LIMIT_YMIN)
      .label("Minimum Y")
      .description("Use the minimum Y value")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_min_z")
      .sdna("flag", LIMIT_ZMIN)
      .label("Minimum Z")
      .description("Use the minimum Z value")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_max_x")
      .sdna("flag", LIMIT_XMAX)
      .label("Maximum X")
      .description("Use the maximum X value")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_max_y")
      .sdna("flag", LIMIT_YMAX)
      .label("Maximum Y")
      .description("Use the maximum Y value")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_max_z")
      .sdna("flag", LIMIT_ZMAX)
      .label("Maximum Z")
      .description("Use the maximum Z value")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("min_x")
      .sdna("xmin")
      .range(-1000.0, 1000.0f)
      .label("Minimum X")
      .description("Lowest X value to allow")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("min_y")
      .sdna("ymin")
      .range(-1000.0, 1000.0f)
      .label("Minimum Y")
      .description("Lowest Y value to allow")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("min_z")
      .sdna("zmin")
      .range(-1000.0, 1000.0f)
      .label("Minimum Z")
      .description("Lowest Z value to allow")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("max_x")
      .sdna("xmax")
      .range(-1000.0, 1000.0f)
      .label("Maximum X")
      .description("Highest X value to allow")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("max_y")
      .sdna("ymax")
      .range(-1000.0, 1000.0f)
      .label("Maximum Y")
      .description("Highest Y value to allow")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("max_z")
      .sdna("zmax")
      .range(-1000.0, 1000.0f)
      .label("Maximum Z")
      .description("Highest Z value to allow")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_transform_limit")
      .sdna("flag2", LIMIT_TRANSFORM)
      .label("Affect Transform")
      .description("Transform tools are affected by this constraint as well")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_distance_limit(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "LimitDistanceConstraint", "Constraint");
  srna.label("Limit Distance Constraint").description("Limit the distance from target object");

  rna_def_constraint_headtail_common(srna);

  srna.sdna_from("bDistLimitConstraint", "data").icon(ICON_CON_DISTLIMIT);

  rna_def_constraint_target_common(srna);

  RNA_define_lib_overridable(true);

  srna.add_float("distance", PROP_DISTANCE)
      .sdna("dist")
      .soft_range(0.0f, 100.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Distance")
      .description("Radius of limiting sphere")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("limit_mode")
      .sdna("mode")
      .items(constraint_distance_items)
      .label("Limit Mode")
      .description("Distances in relation to sphere of influence to allow")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_transform_limit")
      .sdna("flag", LIMITDIST_TRANSFORM)
      .label("Affect Transform")
      .description("Transforms are affected by this constraint as well")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_shrinkwrap(BlenderRNA *brna)
{
  static const EnumPropertyItem type_items[] = {
      {MOD_SHRINKWRAP_NEAREST_SURFACE,
       "NEAREST_SURFACE",
       0,
       "Nearest Surface Point",
       "Shrink the location to the nearest target surface"},
      {MOD_SHRINKWRAP_PROJECT,
       "PROJECT",
       0,
       "Project",
       "Shrink the location to the nearest target surface along a given axis"},
      {MOD_SHRINKWRAP_NEAREST_VERTEX,
       "NEAREST_VERTEX",
       0,
       "Nearest Vertex",
       "Shrink the location to the nearest target vertex"},
      {MOD_SHRINKWRAP_TARGET_PROJECT,
       "TARGET_PROJECT",
       0,
       "Target Normal Project",
       "Shrink the location to the nearest target surface "
       "along the interpolated vertex normals of the target"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem shrink_face_cull_items[] = {
      {0, "OFF", 0, "Off", "No culling"},
      {CON_SHRINKWRAP_PROJECT_CULL_FRONTFACE,
       "FRONT",
       0,
       "Front",
       "No projection when in front of the face"},
      {CON_SHRINKWRAP_PROJECT_CULL_BACKFACE,
       "BACK",
       0,
       "Back",
       "No projection when behind the face"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ShrinkwrapConstraint", "Constraint");
  srna.label("Shrinkwrap Constraint")
      .description("Create constraint-based shrinkwrap relationship")
      .sdna_from("bShrinkwrapConstraint", "data")
      .icon(ICON_CON_SHRINKWRAP);

  RNA_define_lib_overridable(true);

  srna.add_pointer("target")
      .sdna("target") /* TODO: mesh type. */
      .funcs(nullptr, nullptr, nullptr, "rna_Mesh_object_poll")
      .label("Target")
      .description("Target Mesh object")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_enum("shrinkwrap_type")
      .sdna("shrinkType")
      .items(type_items)
      .label("Shrinkwrap Type")
      .description("Select type of shrinkwrap algorithm for target position")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_enum("wrap_mode")
      .sdna("shrinkMode")
      .items(rna_enum_modifier_shrinkwrap_mode_items)
      .label("Snap Mode")
      .description("Select how to constrain the object to the target surface")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_float("distance", PROP_DISTANCE)
      .sdna("dist")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 100.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Distance")
      .description("Distance to Target")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("project_axis")
      .sdna("projAxis")
      .items(rna_enum_object_axis_items)
      .default_value(OB_POSZ)
      .label("Project Axis")
      .description("Axis constrain to")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("project_axis_space")
      .sdna("projAxisSpace")
      .items(owner_space_pchan_items)
      .default_value(CONSTRAINT_SPACE_LOCAL)
      .funcs(nullptr, nullptr, "rna_Constraint_owner_space_itemf")
      .label("Axis Space")
      .description("Space for the projection axis");

  srna.add_float("project_limit", PROP_DISTANCE)
      .sdna("projLimit")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 100.0f)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Project Distance")
      .description("Limit the distance used for projection (zero disables)")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_project_opposite")
      .sdna("flag", CON_SHRINKWRAP_PROJECT_OPPOSITE)
      .label("Project Opposite")
      .description("Project in both specified and opposite directions")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("cull_face")
      .sdna("flag")
      .items(shrink_face_cull_items)
      .funcs("rna_ShrinkwrapConstraint_face_cull_get", "rna_ShrinkwrapConstraint_face_cull_set")
      .label("Face Cull")
      .description(
          "Stop vertices from projecting to a face on the target when facing towards/away")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_invert_cull")
      .sdna("flag", CON_SHRINKWRAP_PROJECT_INVERT_CULL)
      .label("Invert Cull")
      .description("When projecting in the opposite direction invert the face cull mode")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_track_normal")
      .sdna("flag", CON_SHRINKWRAP_TRACK_NORMAL)
      .label("Align Axis To Normal")
      .description("Align the specified axis to the surface normal")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_enum("track_axis")
      .sdna("trackAxis")
      .items(track_axis_items)
      .label("Track Axis")
      .description("Axis that is aligned to the normal")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_damped_track(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "DampedTrackConstraint", "Constraint");
  srna.label("Damped Track Constraint")
      .description("Point toward target by taking the shortest rotation path")
      .icon(ICON_CON_TRACKTO);

  rna_def_constraint_headtail_common(srna);

  srna.sdna_from("bDampTrackConstraint", "data");

  rna_def_constraint_target_common(srna);

  RNA_define_lib_overridable(true);

  srna.add_enum("track_axis")
      .sdna("trackflag")
      .default_value(TRACK_Y)
      .items(track_axis_items)
      .label("Track Axis")
      .description("Axis that points to the target object")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_spline_ik(BlenderRNA *brna)
{
  static const EnumPropertyItem splineik_xz_scale_mode[] = {
      {CONSTRAINT_SPLINEIK_XZS_NONE, "NONE", 0, "None", "Don't scale the X and Z axes"},
      {CONSTRAINT_SPLINEIK_XZS_ORIGINAL,
       "BONE_ORIGINAL",
       0,
       "Bone Original",
       "Use the original scaling of the bones"},
      {CONSTRAINT_SPLINEIK_XZS_INVERSE,
       "INVERSE_PRESERVE",
       0,
       "Inverse Scale",
       "Scale of the X and Z axes is the inverse of the Y-Scale"},
      {CONSTRAINT_SPLINEIK_XZS_VOLUMETRIC,
       "VOLUME_PRESERVE",
       0,
       "Volume Preservation",
       "Scale of the X and Z axes are adjusted to preserve the volume of the bones"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem splineik_y_scale_mode[] = {
      {CONSTRAINT_SPLINEIK_YS_NONE, "NONE", 0, "None", "Don't scale in the Y axis"},
      {CONSTRAINT_SPLINEIK_YS_FIT_CURVE,
       "FIT_CURVE",
       0,
       "Fit Curve",
       "Scale the bones to fit the entire length of the curve"},
      {CONSTRAINT_SPLINEIK_YS_ORIGINAL,
       "BONE_ORIGINAL",
       0,
       "Bone Original",
       "Use the original Y scale of the bone"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SplineIKConstraint", "Constraint");
  srna.label("Spline IK Constraint")
      .description("Align 'n' bones along a curve")
      .sdna_from("bSplineIKConstraint", "data")
      .icon(ICON_CON_SPLINEIK);

  RNA_define_lib_overridable(true);

  /* target chain */
  srna.add_pointer("target")
      .sdna("tar")
      .funcs(nullptr, nullptr, nullptr, "rna_Curve_object_poll")
      .label("Target")
      .description("Curve that controls this relationship")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_int("chain_count")
      .sdna("chainlen")
      /* Changing the IK chain length requires a rebuild of depsgraph relations. This makes it
       * unsuitable for animation. */
      .animatable(false)
      /* This should be capped at 255 if compatibility with Blender 5.x and earlier is important.
       */
      .range(1, 255)
      .label("Chain Length")
      .description("How many bones are included in the chain")
      /* XXX: this update goes wrong... needs extra flush? */
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  /* direct access to bindings */
  /* NOTE: only to be used by experienced users */
  /* XXX this is the maximum value allowed - why? */
  srna.add_float_array("joint_bindings", 32, PROP_FACTOR)
      .dynamic("rna_SplineIKConstraint_joint_bindings_get_length")
      .funcs("rna_SplineIKConstraint_joint_bindings_get",
             "rna_SplineIKConstraint_joint_bindings_set")
      .label("Joint Bindings")
      .description(
          "(EXPERIENCED USERS ONLY) The relative positions of the joints along the chain, "
          "as percentages")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  /* settings */
  srna.add_bool("use_chain_offset")
      .sdna("flag", CONSTRAINT_SPLINEIK_NO_ROOT)
      .label("Chain Offset")
      .description("Offset the entire chain relative to the root joint")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_even_divisions")
      .sdna("flag", CONSTRAINT_SPLINEIK_EVENSPLITS)
      .label("Even Divisions")
      .description("Ignore the relative lengths of the bones when fitting to the curve")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_curve_radius")
      .sdna_negative("flag", CONSTRAINT_SPLINEIK_NO_CURVERAD)
      .label("Use Curve Radius")
      .description(
          "Average radius of the endpoints is used to tweak the X and Z Scaling of the bones, "
          "on top of XZ Scale mode")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  /* xz scaling mode */
  srna.add_enum("xz_scale_mode")
      .sdna("xzScaleMode")
      .items(splineik_xz_scale_mode)
      .label("XZ Scale Mode")
      .description("Method used for determining the scaling of the X and Z axes of the bones")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  /* y scaling mode */
  srna.add_enum("y_scale_mode")
      .sdna("yScaleMode")
      .items(splineik_y_scale_mode)
      .default_value(CONSTRAINT_SPLINEIK_YS_FIT_CURVE)
      .label("Y Scale Mode")
      .description(
          "Method used for determining the scaling of the Y axis of the bones, "
          "on top of the shape and scaling of the curve itself")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  /* take original scaling of the bone into account in volume preservation */
  srna.add_bool("use_original_scale")
      .sdna("flag", CONSTRAINT_SPLINEIK_USE_ORIGINAL_SCALE)
      .default_value(true)
      .label("Use Original Scale")
      .description("Apply volume preservation over the original scaling")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  /* Volume preservation for "volumetric" scale mode. */
  srna.add_float("bulge")
      .range(0.0, 100.0f)
      .default_value(1.0f)
      .label("Volume Variation")
      .description("Factor between volume variation and stretching")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_bulge_min")
      .sdna("flag", CONSTRAINT_SPLINEIK_USE_BULGE_MIN)
      .label("Use Volume Variation Minimum")
      .description("Use lower limit for volume variation")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("use_bulge_max")
      .sdna("flag", CONSTRAINT_SPLINEIK_USE_BULGE_MAX)
      .label("Use Volume Variation Maximum")
      .description("Use upper limit for volume variation")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("bulge_min")
      .range(0.0, 1.0f)
      .default_value(1.0f)
      .label("Volume Variation Minimum")
      .description("Minimum volume stretching factor")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("bulge_max")
      .range(1.0, 100.0f)
      .label("Volume Variation Maximum")
      .description("Maximum volume stretching factor")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float("bulge_smooth", PROP_FACTOR)
      .range(0.0, 1.0f)
      .label("Volume Variation Smoothness")
      .description("Strength of volume stretching clamping")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_pivot(BlenderRNA *brna)
{
  static const EnumPropertyItem pivot_rotAxis_items[] = {
      {PIVOTCON_AXIS_NONE, "ALWAYS_ACTIVE", 0, "Always", "Use the pivot point in every rotation"},
      {PIVOTCON_AXIS_X_NEG,
       "NX",
       0,
       "-X Rotation",
       "Use the pivot point in the negative rotation range around the X-axis"},
      {PIVOTCON_AXIS_Y_NEG,
       "NY",
       0,
       "-Y Rotation",
       "Use the pivot point in the negative rotation range around the Y-axis"},
      {PIVOTCON_AXIS_Z_NEG,
       "NZ",
       0,
       "-Z Rotation",
       "Use the pivot point in the negative rotation range around the Z-axis"},
      {PIVOTCON_AXIS_X,
       "X",
       0,
       "X Rotation",
       "Use the pivot point in the positive rotation range around the X-axis"},
      {PIVOTCON_AXIS_Y,
       "Y",
       0,
       "Y Rotation",
       "Use the pivot point in the positive rotation range around the Y-axis"},
      {PIVOTCON_AXIS_Z,
       "Z",
       0,
       "Z Rotation",
       "Use the pivot point in the positive rotation range around the Z-axis"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "PivotConstraint", "Constraint");
  srna.label("Pivot Constraint").description("Rotate around a different point");

  rna_def_constraint_headtail_common(srna);

  srna.sdna_from("bPivotConstraint", "data").icon(ICON_CON_PIVOT);

  RNA_define_lib_overridable(true);

  /* target-defined pivot */
  srna.add_pointer("target")
      .sdna("tar")
      .label("Target")
      .description("Target Object, defining the position of the pivot when defined")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_string("subtarget")
      .sdna("subtarget")
      .label("Sub-Target")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  /* pivot offset */
  srna.add_bool("use_relative_location")
      .sdna_negative("flag", PIVOTCON_FLAG_OFFSET_ABS)
      .label("Use Relative Offset")
      .description("Offset will be an absolute point in space instead of relative to the target")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_float_array("offset", 3, PROP_TRANSLATION)
      .sdna("offset")
      .label("Offset")
      .description(
          "Offset of pivot from target (when set), or from owner's location "
          "(when Fixed Position is off), or the absolute pivot point")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  /* rotation-based activation */
  srna.add_enum("rotation_range")
      .sdna("rotAxis")
      .items(pivot_rotAxis_items)
      .default_value(PIVOTCON_AXIS_X_NEG)
      .label("Enabled Rotation Range")
      .description("Rotation range on which pivoting should occur")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_follow_track(BlenderRNA *brna)
{
  static const EnumPropertyItem frame_method_items[] = {
      {FOLLOWTRACK_FRAME_STRETCH, "STRETCH", 0, "Stretch", ""},
      {FOLLOWTRACK_FRAME_FIT, "FIT", 0, "Fit", ""},
      {FOLLOWTRACK_FRAME_CROP, "CROP", 0, "Crop", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "FollowTrackConstraint", "Constraint");
  srna.label("Follow Track Constraint")
      .description("Lock motion to the target motion track")
      .sdna_from("bFollowTrackConstraint", "data")
      .icon(ICON_CON_FOLLOWTRACK);

  RNA_define_lib_overridable(true);

  /* movie clip */
  srna.add_pointer("clip")
      .sdna("clip")
      .label("Movie Clip")
      .description("Movie Clip to get tracking data from")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  /* track */
  srna.add_string("track")
      .sdna("track")
      .label("Track")
      .description("Movie tracking track to follow")
      .translation_context(BLT_I18NCONTEXT_ID_MOVIECLIP)
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  /* use default clip */
  srna.add_bool("use_active_clip")
      .sdna("flag", FOLLOWTRACK_ACTIVECLIP)
      .default_value(true)
      .label("Active Clip")
      .description("Use active clip defined in scene")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  /* use 3d position */
  srna.add_bool("use_3d_position")
      .sdna("flag", FOLLOWTRACK_USE_3D_POSITION)
      .label("3D Position")
      .description("Use 3D position of track to parent to")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  /* object */
  srna.add_string("object")
      .sdna("object")
      .label("Object")
      .description("Movie tracking object to follow (if empty, camera object is used)")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  /* camera */
  srna.add_pointer("camera")
      .sdna("camera")
      .label("Camera")
      .description("Camera to which motion is parented (if empty active scene camera is used)")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update")
      .funcs(nullptr,
             "rna_Constraint_followTrack_camera_set",
             nullptr,
             "rna_Constraint_cameraObject_poll");

  /* depth object */
  srna.add_pointer("depth_object")
      .sdna("depth_ob")
      .label("Depth Object")
      .description(
          "Object used to define depth in camera space by projecting onto surface of this object")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update")
      .funcs(nullptr,
             "rna_Constraint_followTrack_depthObject_set",
             nullptr,
             "rna_Constraint_followTrack_depthObject_poll");

  /* frame method */
  srna.add_enum("frame_method")
      .sdna_bitflag("frame_method")
      .items(frame_method_items)
      .label("Frame Method")
      .description("How the footage fits in the camera frame")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  /* use undistortion */
  srna.add_bool("use_undistorted_position")
      .sdna("flag", FOLLOWTRACK_USE_UNDISTORTION)
      .label("Undistort")
      .description("Parent to undistorted position of 2D track")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_camera_solver(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CameraSolverConstraint", "Constraint");
  srna.label("Camera Solver Constraint")
      .description("Lock motion to the reconstructed camera movement")
      .sdna_from("bCameraSolverConstraint", "data")
      .icon(ICON_CON_CAMERASOLVER);

  RNA_define_lib_overridable(true);

  /* movie clip */
  srna.add_pointer("clip")
      .sdna("clip")
      .label("Movie Clip")
      .description("Movie Clip to get tracking data from")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  /* use default clip */
  srna.add_bool("use_active_clip")
      .sdna("flag", CAMERASOLVER_ACTIVECLIP)
      .default_value(true)
      .label("Active Clip")
      .description("Use active clip defined in scene")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_object_solver(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ObjectSolverConstraint", "Constraint");
  srna.label("Object Solver Constraint")
      .description("Lock motion to the reconstructed object movement")
      .sdna_from("bObjectSolverConstraint", "data")
      .icon(ICON_CON_OBJECTSOLVER);

  RNA_define_lib_overridable(true);

  /* movie clip */
  srna.add_pointer("clip")
      .sdna("clip")
      .label("Movie Clip")
      .description("Movie Clip to get tracking data from")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  /* use default clip */
  srna.add_bool("use_active_clip")
      .sdna("flag", CAMERASOLVER_ACTIVECLIP)
      .default_value(true)
      .label("Active Clip")
      .description("Use active clip defined in scene")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("set_inverse_pending")
      .sdna("flag", OBJECTSOLVER_SET_INVERSE)
      .label("Set Inverse Pending")
      .description("Set to true to request recalculation of the inverse matrix")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  /* object */
  srna.add_string("object")
      .sdna("object")
      .label("Object")
      .description("Movie tracking object to follow")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  /* camera */
  srna.add_pointer("camera")
      .sdna("camera")
      .label("Camera")
      .description("Camera to which motion is parented (if empty active scene camera is used)")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update")
      .funcs(nullptr,
             "rna_Constraint_objectSolver_camera_set",
             nullptr,
             "rna_Constraint_cameraObject_poll");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_transform_cache(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "TransformCacheConstraint", "Constraint");
  srna.label("Transform Cache Constraint")
      .description("Look up transformation from an external file")
      .sdna_from("bTransformCacheConstraint", "data")
      .icon(ICON_CON_TRANSFORM_CACHE);

  RNA_define_lib_overridable(true);

  srna.add_pointer("cache_file")
      .sdna("cache_file")
      .struct_type("CacheFile")
      .label("Cache File")
      .editable()
      .id_self_check()
      .update("rna_Constraint_dependency_update");

  srna.add_string("object_path")
      .label("Object Path")
      .description("Path to the object in the Alembic archive used to lookup the transform matrix")
      .update("rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_constraint_geometry_attribute(BlenderRNA *brna)
{
  static const EnumPropertyItem domain_items[] = {
      {CON_ATTRIBUTE_DOMAIN_POINT, "POINT", 0, "Point"},
      {CON_ATTRIBUTE_DOMAIN_EDGE, "EDGE", 0, "Edge"},
      {CON_ATTRIBUTE_DOMAIN_FACE, "FACE", 0, "Face"},
      {CON_ATTRIBUTE_DOMAIN_FACE_CORNER, "FACE_CORNER", 0, "Face Corner"},
      {CON_ATTRIBUTE_DOMAIN_CURVE, "CURVE", 0, "Spline"},
      {CON_ATTRIBUTE_DOMAIN_INSTANCE, "INSTANCE", 0, "Instance"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem type_items[] = {
      {CON_ATTRIBUTE_VECTOR, "VECTOR", 0, "Vector", "Vector data type, affects position"},
      {CON_ATTRIBUTE_QUATERNION,
       "QUATERNION",
       0,
       "Quaternion",
       "Quaternion data type, affects rotation"},
      {CON_ATTRIBUTE_4X4MATRIX,
       "FLOAT4X4",
       0,
       "4x4 Matrix",
       "4x4 Matrix data type, affects transform"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem attribute_mix_mode_items[] = {
      {CON_ATTRIBUTE_MIX_REPLACE,
       "REPLACE",
       0,
       "Replace",
       "Replace the original transformation with the transform from the attribute"},
      RNA_ENUM_ITEM_SEPR,
      {CON_ATTRIBUTE_MIX_BEFORE_FULL,
       "BEFORE_FULL",
       0,
       "Before Original (Full)",
       "Apply copied transformation before original, using simple matrix multiplication as if "
       "the constraint target is a parent in Full Inherit Scale mode. "
       "Will create shear when combining rotation and non-uniform scale."},
      {CON_ATTRIBUTE_MIX_BEFORE_SPLIT,
       "BEFORE_SPLIT",
       0,
       "Before Original (Split Channels)",
       "Apply copied transformation before original, handling location, rotation and scale "
       "separately, similar to a sequence of three Copy constraints"},
      RNA_ENUM_ITEM_SEPR,
      {CON_ATTRIBUTE_MIX_AFTER_FULL,
       "AFTER_FULL",
       0,
       "After Original (Full)",
       "Apply copied transformation after original, using simple matrix multiplication as if "
       "the constraint target is a child in Full Inherit Scale mode. "
       "Will create shear when combining rotation and non-uniform scale."},
      {CON_ATTRIBUTE_MIX_AFTER_SPLIT,
       "AFTER_SPLIT",
       0,
       "After Original (Split Channels)",
       "Apply copied transformation after original, handling location, rotation and scale "
       "separately, similar to a sequence of three Copy constraints"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GeometryAttributeConstraint", "Constraint");
  srna.label("Geometry Attribute Constraint")
      .description("Create a constraint-based relationship with an attribute from geometry")
      .sdna_from("bGeometryAttributeConstraint", "data")
      .icon(ICON_CON_GEOMETRYATTRIBUTE);

  RNA_define_lib_overridable(true);

  srna.add_pointer("target")
      .sdna("target")
      .label("Target")
      .description("Target geometry object")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_string("attribute_name")
      .sdna("attribute_name")
      .label("Attribute Name")
      .description("Name of the attribute to retrieve the transform from")
      .editable()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("domain")
      .sdna("domain")
      .items(domain_items)
      .label("Domain Type")
      .description("Attribute domain")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("apply_target_transform")
      .sdna("apply_target_transform", 1)
      .label("Target Transform")
      .description("Apply the target object's world transform on top of the attribute's transform")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("data_type")
      .sdna("data_type")
      .items(type_items)
      .label("Data Type")
      .description("Select data type of attribute")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_int("sample_index")
      .sdna("sample_index")
      .range(0, INT_MAX)
      .label("Sample Index")
      .description("Sample Index")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("mix_loc")
      .sdna("flags", MIX_LOC)
      .label("Mix Location")
      .description("Mix Location")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("mix_rot")
      .sdna("flags", MIX_ROT)
      .label("Mix Rotation")
      .description("Mix Rotation")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_bool("mix_scl")
      .sdna("flags", MIX_SCALE)
      .label("Mix Scale")
      .description("Mix Scale")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("mix_mode")
      .sdna("mix_mode")
      .items(attribute_mix_mode_items)
      .label("Mix Mode")
      .description("Specify how the copied and existing transformations are combined")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  RNA_define_lib_overridable(false);
}

/* Define the base struct for constraints. */

void RNA_def_constraint(BlenderRNA *brna)
{
  /* data */
  rna::StructBuilder srna = rna::add_struct(brna, "Constraint");
  srna.label("Constraint")
      .description("Constraint modifying the transformation of objects and bones")
      .refine_func("rna_ConstraintType_refine")
      .path_func("rna_Constraint_path")
      .sdna("bConstraint")
      .icon(ICON_CONSTRAINT);

  /* strings */
  srna.add_string("name")
      .funcs(nullptr, nullptr, "rna_Constraint_name_set")
      .label("Name")
      .description("Constraint name")
      .name_property()
      .update(NC_OBJECT | ND_CONSTRAINT | NA_RENAME);

  /* enums */
  srna.add_enum("type")
      .editable(false)
      .sdna("type")
      .items(rna_enum_constraint_type_items)
      .label("Type");

  srna.add_bool("is_override_data")
      .label("Override Constraint")
      .description(
          "In a local override object, whether this constraint comes from the "
          "linked reference object, or is local to the override")
      .editable(false)
      .sdna_negative("flag", CONSTRAINT_OVERRIDE_LIBRARY_LOCAL);

  RNA_define_lib_overridable(true);

  srna.add_enum("owner_space")
      .sdna("ownspace")
      .items(owner_space_pchan_items)
      .funcs(nullptr, nullptr, "rna_Constraint_owner_space_itemf")
      .label("Owner Space")
      .description("Space that owner is evaluated in")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_enum("target_space")
      .sdna("tarspace")
      .items(target_space_pchan_items)
      .funcs(nullptr, nullptr, "rna_Constraint_target_space_itemf")
      .label("Target Space")
      .description("Space that target is evaluated in")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  srna.add_pointer("space_object")
      .sdna("space_object")
      .label("Object")
      .description("Object for Custom Space")
      .editable()
      .overridable_library()
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  srna.add_string("space_subtarget")
      .sdna("space_subtarget")
      .label("Sub-Target")
      .description("Armature bone, mesh or lattice vertex group, ...")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_dependency_update");

  /* flags */
  srna.add_bool("mute")
      .sdna("flag", CONSTRAINT_OFF)
      .label("Disable")
      .description("Enable/Disable Constraint")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update")
      .icon(ICON_HIDE_OFF, -1);

  srna.add_bool("enabled")
      .sdna_negative("flag", CONSTRAINT_OFF)
      .label("Enabled")
      .description("Use the results of this constraint")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update")
      .icon(ICON_HIDE_ON, 1);

  srna.add_bool("show_expanded")
      .no_deg_update()
      .sdna("ui_expand_flag")
      .label("Expanded")
      .description("Constraint's panel is expanded in UI")
      .icon(ICON_RIGHTARROW, 1);

  /* XXX this is really an internal flag,
   * but it may be useful for some tools to be able to access this... */
  srna.add_bool("is_valid")
      .editable(false)
      .sdna_negative("flag", CONSTRAINT_DISABLE)
      .label("Valid")
      .description("Constraint has valid settings and can be evaluated");

  /* TODO: setting this to true must ensure that all others in stack are turned off too... */
  srna.add_bool("active")
      .sdna("flag", CONSTRAINT_ACTIVE)
      .label("Active")
      .description("Constraint is the one being edited");

  /* values */
  srna.add_float("influence", PROP_FACTOR)
      .sdna("enforce")
      .range(0.0f, 1.0f)
      .label("Influence")
      .description("Amount of influence constraint will have on the final solution")
      .update(NC_OBJECT | ND_CONSTRAINT, "rna_Constraint_update");

  /* readonly values */
  srna.add_float("error_location")
      .sdna("lin_error")
      .editable(false)
      .label("Lin error")
      .description(
          "Amount of residual error in Blender space unit for constraints that work on position");

  srna.add_float("error_rotation")
      .sdna("rot_error")
      .editable(false)
      .label("Rotation error")
      .description("Amount of residual error in radians for constraints that work on orientation");

  RNA_define_lib_overridable(false);

  /* pointers */
  rna_def_constrainttarget(brna);
  rna_def_constrainttarget_bone(brna);

  rna_def_constraint_childof(brna);
  rna_def_constraint_armature_deform(brna);
  rna_def_constraint_stretch_to(brna);
  rna_def_constraint_follow_path(brna);
  rna_def_constraint_locked_track(brna);
  rna_def_constraint_action(brna);
  rna_def_constraint_size_like(brna);
  rna_def_constraint_same_volume(brna);
  rna_def_constraint_locate_like(brna);
  rna_def_constraint_rotate_like(brna);
  rna_def_constraint_transform_like(brna);
  rna_def_constraint_minmax(brna);
  rna_def_constraint_track_to(brna);
  rna_def_constraint_kinematic(brna);
  rna_def_constraint_clamp_to(brna);
  rna_def_constraint_distance_limit(brna);
  rna_def_constraint_size_limit(brna);
  rna_def_constraint_rotation_limit(brna);
  rna_def_constraint_location_limit(brna);
  rna_def_constraint_transform(brna);
  rna_def_constraint_shrinkwrap(brna);
  rna_def_constraint_damped_track(brna);
  rna_def_constraint_spline_ik(brna);
  rna_def_constraint_pivot(brna);
  rna_def_constraint_follow_track(brna);
  rna_def_constraint_camera_solver(brna);
  rna_def_constraint_object_solver(brna);
  rna_def_constraint_transform_cache(brna);
  rna_def_constraint_geometry_attribute(brna);
}

}  // namespace blender

#endif
