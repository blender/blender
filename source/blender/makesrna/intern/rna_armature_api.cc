/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>
#include <cstring>
#include <ctime>

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh" /* own include */

#ifdef RNA_RUNTIME

#  include <cstddef>

#  include "DNA_armature_types.h"

#  include "BLI_math_matrix_c.hh"
#  include "BLI_math_vector_c.hh"

#  include "BKE_armature.hh"
#  include "BKE_report.hh"

#  include "ED_armature.hh"

#  include "ANIM_bone_collections.hh"

#  include "WM_api.hh"

namespace blender {

static void rna_EditBone_align_roll(EditBone *ebo, const float no[3])
{
  ebo->roll = ED_armature_ebone_roll_to_vector(ebo, no, false);
  WM_main_add_notifier(NC_GEOM | ND_DATA, nullptr);
}

static float rna_Bone_do_envelope(Bone *bone, const float vec[3])
{
  float scale = (bone->flag & BONE_MULT_VG_ENV) == BONE_MULT_VG_ENV ? bone->weight : 1.0f;
  return distfactor_to_bone(vec,
                            bone->arm_head,
                            bone->arm_tail,
                            bone->rad_head * scale,
                            bone->rad_tail * scale,
                            bone->dist * scale);
}

static void rna_Bone_convert_local_to_pose(Bone *bone,
                                           float r_matrix[16],
                                           const float matrix[16],
                                           const float matrix_local[16],
                                           const float parent_matrix[16],
                                           const float parent_matrix_local[16],
                                           bool invert)
{
  BoneParentTransform bpt;
  float offs_bone[4][4];
  float (*bone_arm_mat)[4] = reinterpret_cast<float (*)[4]>(const_cast<float *>(matrix_local));
  float (*parent_pose_mat)[4] = reinterpret_cast<float (*)[4]>(const_cast<float *>(parent_matrix));
  float (*parent_arm_mat)[4] = reinterpret_cast<float (*)[4]>(
      const_cast<float *>(parent_matrix_local));

  if (is_zero_m4(parent_pose_mat) || is_zero_m4(parent_arm_mat)) {
    /* No parent case. */
    BKE_bone_parent_transform_calc_from_matrices(
        bone->flag, bone->inherit_scale_mode, bone_arm_mat, nullptr, nullptr, &bpt);
  }
  else {
    invert_m4_m4(offs_bone, parent_arm_mat);
    mul_m4_m4m4(offs_bone, offs_bone, bone_arm_mat);

    BKE_bone_parent_transform_calc_from_matrices(
        bone->flag, bone->inherit_scale_mode, offs_bone, parent_arm_mat, parent_pose_mat, &bpt);
  }

  if (invert) {
    BKE_bone_parent_transform_invert(&bpt);
  }

  BKE_bone_parent_transform_apply(&bpt,
                                  reinterpret_cast<float (*)[4]>(const_cast<float *>(matrix)),
                                  reinterpret_cast<float (*)[4]>(r_matrix));
}

static void rna_Bone_MatrixFromAxisRoll(const float axis[3], float roll, float r_matrix[9])
{
  vec_roll_to_mat3(axis, roll, reinterpret_cast<float (*)[3]>(r_matrix));
}

static void rna_Bone_AxisRollFromMatrix(const float matrix[9],
                                        const float axis_override[3],
                                        float r_axis[3],
                                        float *r_roll)
{
  float mat[3][3];

  normalize_m3_m3(mat, reinterpret_cast<float (*)[3]>(const_cast<float *>(matrix)));

  if (normalize_v3_v3(r_axis, axis_override) != 0.0f) {
    mat3_vec_to_roll(mat, r_axis, r_roll);
  }
  else {
    mat3_to_vec_roll(mat, r_axis, r_roll);
  }
}

using bonecoll_assign_func_bone = bool (*)(BoneCollection *, Bone *);
using bonecoll_assign_func_ebone = bool (*)(BoneCollection *, EditBone *);

static bool rna_BoneCollection_assign_abstract(BoneCollection *bcoll,
                                               bContext *C,
                                               ReportList *reports,
                                               PointerRNA *bone_ptr,
                                               bonecoll_assign_func_bone assign_bone,
                                               bonecoll_assign_func_ebone assign_ebone)

{
  if (!*bone_ptr) {
    return false;
  }

  if (RNA_struct_is_a(bone_ptr->type, RNA_PoseBone)) {
    Object *ob = id_cast<Object *>(bone_ptr->owner_id);
    bPoseChannel *pchan = static_cast<bPoseChannel *>(bone_ptr->data);
    const bool made_any_change = assign_bone(bcoll, pchan->bone_get(*ob));
    if (made_any_change) {
      WM_event_add_notifier(C, NC_OBJECT | ND_BONE_COLLECTION, nullptr);
    }
    return made_any_change;
  }

  if (RNA_struct_is_a(bone_ptr->type, RNA_Bone)) {
    Bone *bone = static_cast<Bone *>(bone_ptr->data);
    const bool made_any_change = assign_bone(bcoll, bone);
    if (made_any_change) {
      WM_event_add_notifier(C, NC_OBJECT | ND_BONE_COLLECTION, nullptr);
    }
    return made_any_change;
  }

  if (RNA_struct_is_a(bone_ptr->type, RNA_EditBone)) {
    EditBone *ebone = static_cast<EditBone *>(bone_ptr->data);
    const bool made_any_change = assign_ebone(bcoll, ebone);
    if (made_any_change) {
      WM_event_add_notifier(C, NC_OBJECT | ND_BONE_COLLECTION, nullptr);
    }
    return made_any_change;
  }
  BKE_reportf(reports,
              RPT_ERROR,
              "%s is not supported, pass a Bone, PoseBone, or EditBone",
              RNA_struct_identifier(bone_ptr->type));
  return false;
}

static bool rna_BoneCollection_assign(BoneCollection *bcoll,
                                      bContext *C,
                                      ReportList *reports,
                                      PointerRNA *bone_ptr)
{
  return rna_BoneCollection_assign_abstract(bcoll,
                                            C,
                                            reports,
                                            bone_ptr,
                                            ANIM_armature_bonecoll_assign,
                                            ANIM_armature_bonecoll_assign_editbone);
}

static bool rna_BoneCollection_unassign(BoneCollection *bcoll,
                                        bContext *C,
                                        ReportList *reports,
                                        PointerRNA *bone_ptr)
{
  return rna_BoneCollection_assign_abstract(bcoll,
                                            C,
                                            reports,
                                            bone_ptr,
                                            ANIM_armature_bonecoll_unassign,
                                            ANIM_armature_bonecoll_unassign_editbone);
}

}  // namespace blender

#else

namespace blender {

void RNA_api_armature_edit_bone(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("align_roll", "rna_EditBone_align_roll");
  func.description(
      "Align the bone to a local-space roll so the Z axis "
      "points in the direction of the vector given");
  func.add_float_array("vector", 3, PROP_XYZ)
      .label("Vector")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .required();
}

void RNA_api_bone(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("evaluate_envelope", "rna_Bone_do_envelope");
  func.description("Calculate bone envelope at given point");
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

  func = srna.add_function("convert_local_to_pose", "rna_Bone_convert_local_to_pose");
  func.description(
      "Transform a matrix from Local to Pose space (or back), taking "
      "into account options like Inherit Scale and Local Location. "
      "Unlike Object.convert_space, this uses custom rest and pose "
      "matrices provided by the caller. If the parent matrices are "
      "omitted, the bone is assumed to have no parent.");
  func.add_float_array("matrix_return", {4, 4}, PROP_MATRIX)
      .label("")
      .description("The transformed matrix")
      .function_output();
  func.add_float_array("matrix", {4, 4}, PROP_MATRIX)
      .label("")
      .description("The matrix to transform")
      .required();
  func.add_float_array("matrix_local", {4, 4}, PROP_MATRIX)
      .label("")
      .description("The custom rest matrix of this bone (Bone.matrix_local)")
      .required();
  func.add_float_array("parent_matrix", {4, 4}, PROP_MATRIX)
      .label("")
      .description("The custom pose matrix of the parent bone (PoseBone.matrix)");
  func.add_float_array("parent_matrix_local", {4, 4}, PROP_MATRIX)
      .label("")
      .description("The custom rest matrix of the parent bone (Bone.matrix_local)");
  func.add_bool("invert").label("").description("Convert from Pose to Local space");

  /* Conversions between Matrix and Axis + Roll representations. */
  func = srna.add_function("MatrixFromAxisRoll", "rna_Bone_MatrixFromAxisRoll");
  func.description("Convert the axis + roll representation to a matrix").no_self();
  func.add_float_array("axis", 3, PROP_XYZ)
      .label("")
      .description("The main axis of the bone (tail - head)")
      .required();
  func.add_float("roll").label("").description("The roll of the bone").required();
  func.add_float_array("result_matrix", {3, 3}, PROP_MATRIX)
      .label("")
      .description("The resulting orientation matrix")
      .function_output();

  func = srna.add_function("AxisRollFromMatrix", "rna_Bone_AxisRollFromMatrix");
  func.description(
          "Convert a rotational matrix to the axis + roll representation. "
          "Note that the resulting value of the roll may not be as "
          "expected if the matrix has shear or negative determinant.")
      .no_self();
  func.add_float_array("matrix", {3, 3}, PROP_MATRIX)
      .label("")
      .description("The orientation matrix of the bone")
      .required();
  func.add_float_array("axis", 3, PROP_MATRIX)
      .label("")
      .description(
          "The optional override for the axis (finds closest approximation for the matrix)");
  func.add_float_array("result_axis", 3, PROP_XYZ)
      .label("")
      .description("The main axis of the bone")
      .function_output();
  func.add_float("result_roll").label("").description("The roll of the bone").function_output();
}

void RNA_api_bonecollection(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("assign", "rna_BoneCollection_assign");
  func.use_context().use_reports().description("Assign the given bone to this collection");
  func.add_pointer("bone")
      .struct_type("AnyType")
      .label("")
      .description("Bone, PoseBone, or EditBone to assign to this collection")
      .required()
      .rna_pointer();
  /* return value */
  func.add_bool("assigned")
      .label("Assigned")
      .description(
          "Whether the bone was actually assigned; will be false if the bone was "
          "already member of the collection")
      .function_return();

  func = srna.add_function("unassign", "rna_BoneCollection_unassign");
  func.use_context().use_reports().description("Remove the given bone from this collection");
  func.add_pointer("bone")
      .struct_type("AnyType")
      .label("")
      .description("Bone, PoseBone, or EditBone to remove from this collection")
      .required()
      .rna_pointer();
  /* return value */
  func.add_bool("assigned")
      .label("Unassigned")
      .description(
          "Whether the bone was actually removed; will be false if the bone was "
          "not a member of the collection to begin with")
      .function_return();
}

}  // namespace blender

#endif
