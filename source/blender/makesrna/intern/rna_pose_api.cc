/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>
#include <cstring>
#include <ctime>

/* #include "BLI_sys_types.hh" */

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_types.hh"
#include "rna_internal.hh" /* own include */

#ifdef RNA_RUNTIME

#  include "BKE_animsys.hh"
#  include "BKE_armature.hh"
#  include "BKE_context.hh"
#  include "BKE_pose_backup.h"

#  include "DNA_action_types.h"
#  include "DNA_anim_types.h"
#  include "DNA_armature_types.h"

#  include "BLI_math_matrix_c.hh"

#  include "ANIM_action.hh"
#  include "ANIM_pose.hh"

#  include "DEG_depsgraph.hh"

#  include "WM_api.hh"

namespace blender {

static float rna_PoseBone_do_envelope(ID *self, bPoseChannel *chan, const float vec[3])
{
  Bone *bone = chan->bone_get(id_cast<Object &>(*self));

  float scale = (bone->flag & BONE_MULT_VG_ENV) == BONE_MULT_VG_ENV ? bone->weight : 1.0f;

  return distfactor_to_bone(vec,
                            chan->pose_head,
                            chan->pose_tail,
                            bone->rad_head * scale,
                            bone->rad_tail * scale,
                            bone->dist * scale);
}

static void rna_PoseBone_bbone_segment_index(ID *self,
                                             bPoseChannel *pchan,
                                             ReportList *reports,
                                             const float pt[3],
                                             int *r_index,
                                             float *r_blend_next)
{
  Bone *bone = pchan->bone_get(id_cast<Object &>(*self));
  if (!bone || bone->segments <= 1) {
    BKE_reportf(reports, RPT_ERROR, "Bone '%s' is not a B-Bone!", pchan->name);
    return;
  }
  if (pchan->runtime.bbone_segments != bone->segments) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Bone '%s' has out of date B-Bone segment data - depsgraph update required!",
                pchan->name);
    return;
  }

  BKE_pchan_bbone_deform_segment_index({pchan, bone}, pt, r_index, r_blend_next);
}

static void rna_PoseBone_bbone_segment_matrix(
    ID *self, bPoseChannel *pchan, ReportList *reports, float mat_ret[16], int index, bool rest)
{
  Bone *bone = pchan->bone_get(id_cast<Object &>(*self));
  if (!bone || bone->segments <= 1) {
    BKE_reportf(reports, RPT_ERROR, "Bone '%s' is not a B-Bone!", pchan->name);
    return;
  }
  if (pchan->runtime.bbone_segments != bone->segments) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Bone '%s' has out of date B-Bone segment data - depsgraph update required!",
                pchan->name);
    return;
  }
  if (index < 0 || index > pchan->runtime.bbone_segments) {
    BKE_reportf(
        reports, RPT_ERROR, "Invalid index %d for B-Bone segments of '%s'!", index, pchan->name);
    return;
  }

  if (rest) {
    copy_m4_m4(reinterpret_cast<float (*)[4]>(mat_ret), pchan->runtime.bbone_rest_mats[index].mat);
  }
  else {
    copy_m4_m4(reinterpret_cast<float (*)[4]>(mat_ret), pchan->runtime.bbone_pose_mats[index].mat);
  }
}

static void rna_PoseBone_compute_bbone_handles(ID *self,
                                               bPoseChannel *pchan,
                                               ReportList *reports,
                                               float ret_h1[3],
                                               float *ret_roll1,
                                               float ret_h2[3],
                                               float *ret_roll2,
                                               bool rest,
                                               bool ease,
                                               bool offsets)
{
  Object *ob = id_cast<Object *>(self);
  bArmature &armature = id_cast<bArmature &>(*ob->data);

  Bone *bone = pchan->bone_get(*ob);
  if (!bone || bone->segments <= 1) {
    BKE_reportf(reports, RPT_ERROR, "Bone '%s' is not a B-Bone!", pchan->name);
    return;
  }

  BBoneSplineParameters params;

  BKE_pchan_bbone_spline_params_get({pchan, bone}, armature, rest, &params);
  BKE_pchan_bbone_handles_compute(
      &params, ret_h1, ret_roll1, ret_h2, ret_roll2, ease || offsets, offsets);
}

static void rna_Pose_apply_pose_from_action(ID *pose_owner,
                                            bContext *C,
                                            bAction *action,
                                            const float evaluation_time)
{
  BLI_assert(GS(pose_owner->name) == ID_OB);
  Object *pose_owner_ob = id_cast<Object *>(pose_owner);

  AnimationEvalContext anim_eval_context = {CTX_data_depsgraph_pointer(C), evaluation_time};
  animrig::pose_apply_action({pose_owner_ob}, action->wrap(), &anim_eval_context, 1.0);

  /* Do NOT tag with ID_RECALC_ANIMATION, as that would overwrite the just-applied pose. */
  DEG_id_tag_update(pose_owner, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(C, NC_OBJECT | ND_POSE, pose_owner);
}

static void rna_Pose_blend_pose_from_action(ID *pose_owner,
                                            bContext *C,
                                            bAction *action,
                                            const float blend_factor,
                                            const float evaluation_time)
{
  BLI_assert(GS(pose_owner->name) == ID_OB);
  Object *pose_owner_ob = id_cast<Object *>(pose_owner);

  AnimationEvalContext anim_eval_context = {CTX_data_depsgraph_pointer(C), evaluation_time};
  animrig::pose_apply_action({pose_owner_ob}, action->wrap(), &anim_eval_context, blend_factor);

  /* Do NOT tag with ID_RECALC_ANIMATION, as that would overwrite the just-applied pose. */
  DEG_id_tag_update(pose_owner, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(C, NC_OBJECT | ND_POSE, pose_owner);
}

static void rna_Pose_backup_create(ID *pose_owner, bAction *action)
{
  BLI_assert(GS(pose_owner->name) == ID_OB);
  if (!action || action->wrap().slot_array_num == 0) {
    /* A pose asset without slots has no data, this usually doesn't happen but can happen by
     * tagging an empty action as a pose asset. */
    return;
  }
  Object *pose_owner_ob = id_cast<Object *>(pose_owner);
  BKE_pose_backup_create_on_object(pose_owner_ob, action);
}

static bool rna_Pose_backup_restore(ID *pose_owner, bContext *C)
{
  BLI_assert(GS(pose_owner->name) == ID_OB);
  Object *pose_owner_ob = id_cast<Object *>(pose_owner);

  const bool success = BKE_pose_backup_restore_on_object(pose_owner_ob);
  if (!success) {
    return false;
  }

  /* Do NOT tag with ID_RECALC_ANIMATION, as that would overwrite the just-applied pose. */
  DEG_id_tag_update(pose_owner, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(C, NC_OBJECT | ND_POSE, pose_owner);

  return true;
}

static void rna_Pose_backup_clear(ID *pose_owner)
{
  BLI_assert(GS(pose_owner->name) == ID_OB);
  Object *pose_owner_ob = id_cast<Object *>(pose_owner);

  BKE_pose_backup_clear(pose_owner_ob);
}

}  // namespace blender

#else

namespace blender {

void RNA_api_pose(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("apply_pose_from_action",
                                                "rna_Pose_apply_pose_from_action");
  func.use_self_id().use_context().no_self().description(
      "Apply the given action to this pose by evaluating it at a specific time. Only updates "
      "the "
      "pose of selected bones, or all bones if none are selected.");
  func.add_pointer("action")
      .struct_type("Action")
      .label("Action")
      .description("The Action containing the pose")
      .required();
  func.add_float("evaluation_time")
      .label("Evaluation Time")
      .description("Time at which the given action is evaluated to obtain the pose")
      .range(-FLT_MAX, FLT_MAX)
      .step(1);

  func = srna.add_function("blend_pose_from_action", "rna_Pose_blend_pose_from_action");
  func.use_self_id().use_context().no_self().description(
      "Blend the given action into this pose by evaluating it at a "
      "specific time. Only updates the "
      "pose of selected bones, or all bones if none are selected.");
  func.add_pointer("action")
      .struct_type("Action")
      .label("Action")
      .description("The Action containing the pose")
      .required();
  func.add_float("blend_factor")
      .label("Blend Factor")
      .description("How much the given Action affects the final pose")
      .default_value(1.0f)
      .range(0.0f, 1.0f)
      .step(1);
  func.add_float("evaluation_time")
      .label("Evaluation Time")
      .description("Time at which the given action is evaluated to obtain the pose")
      .range(-FLT_MAX, FLT_MAX)
      .step(1);

  func = srna.add_function("backup_create", "rna_Pose_backup_create");
  func.description(
          "Create a backup of the current pose. Only those bones that are animated in the Action "
          "are "
          "backed up. The object owns the backup, and each object can have only one backup at a "
          "time. "
          "When you no longer need it, it must be freed use ``backup_clear()``.")
      .use_self_id()
      .no_self();
  func.add_pointer("action")
      .struct_type("Action")
      .label("Action")
      .description(
          "An Action with animation data for the bones. "
          "Only the animated bones will be included in the backup.")
      .required();

  func = srna.add_function("backup_restore", "rna_Pose_backup_restore");
  func.use_self_id().use_context().no_self().description(
      "Restore the previously made pose backup. "
      "This can be called multiple times. See ``Pose.backup_create()`` for more info.");
  /* return value */
  func.add_bool("success")
      .label("")
      .description(
          "``True`` when the backup was restored, ``False`` if there was no backup to restore")
      .function_return();

  func = srna.add_function("backup_clear", "rna_Pose_backup_clear");
  func.description(
          "Free a previously made pose backup. See ``Pose.backup_create()`` for more info.")
      .use_self_id()
      .no_self();
}

void RNA_api_pose_channel(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("evaluate_envelope", "rna_PoseBone_do_envelope");
  func.use_self_id().description("Calculate bone envelope at given point");
  func.add_float_array("point", 3, PROP_XYZ_LENGTH)
      .label("Point")
      .description("Position in 3d space to evaluate")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .required();
  /* return value */
  func.add_float("factor")
      .label("Factor")
      .description("Envelope factor")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .function_return();

  /* B-Bone segment index from point */
  func = srna.add_function("bbone_segment_index", "rna_PoseBone_bbone_segment_index");
  func.use_reports().use_self_id().description(
      "Retrieve the index and blend factor of the B-Bone segments based on vertex position");
  func.add_float_array("point", 3, PROP_XYZ_LENGTH)
      .label("Point")
      .description("Vertex position in armature pose space")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .required();
  /* outputs */
  func.add_int("index")
      .label("")
      .description("The index of the first segment joint affecting the point")
      .function_output();
  func.add_float("blend_next")
      .label("")
      .description("The blend factor between the given and the following joint")
      .function_output();

  /* B-Bone segment matrices */
  func = srna.add_function("bbone_segment_matrix", "rna_PoseBone_bbone_segment_matrix");
  func.description("Retrieve the matrix of the joint between B-Bone segments if available")
      .use_reports()
      .use_self_id();
  func.add_float_array("matrix_return", {4, 4}, PROP_MATRIX)
      .label("")
      .description("The resulting matrix in bone local space")
      .function_output();
  func.add_int("index")
      .label("")
      .description("Index of the segment endpoint")
      .range(0, INT_MAX)
      .soft_range(0, 10000)
      .required();
  func.add_bool("rest").label("").description("Return the rest pose matrix");

  /* B-Bone custom handle positions */
  func = srna.add_function("compute_bbone_handles", "rna_PoseBone_compute_bbone_handles");
  func.description("Retrieve the vectors and rolls coming from B-Bone custom handles")
      .use_reports()
      .use_self_id();
  func.add_float_array("handle1", 3, PROP_XYZ)
      .label("")
      .description("The direction vector of the start handle in bone local space")
      .function_output();
  func.add_float("roll1")
      .label("")
      .description("Roll of the start handle")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .function_output();
  func.add_float_array("handle2", 3, PROP_XYZ)
      .label("")
      .description("The direction vector of the end handle in bone local space")
      .function_output();
  func.add_float("roll2")
      .label("")
      .description("Roll of the end handle")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .function_output();
  func.add_bool("rest").label("").description("Return the rest pose state");
  func.add_bool("ease").label("").description("Apply scale from ease values");
  func.add_bool("offsets").label("").description(
      "Apply roll and curve offsets from bone properties");
}

}  // namespace blender

#endif
