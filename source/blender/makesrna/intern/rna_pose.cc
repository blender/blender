/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>
#include <cstring>

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "DNA_action_types.h"
#include "DNA_anim_types.h"
#include "DNA_object_types.h"

#include "BLI_math_base_c.hh"

#include "BLI_string_utf8_symbols.hh"

#include "UI_resources.hh"

#include "WM_types.hh"

#include "ANIM_rna.hh"

namespace blender {

/* Bone and Group Color Sets */
const EnumPropertyItem rna_enum_color_sets_items[] = {
    {0, "DEFAULT", 0, "Default Colors", ""},
    {1, "THEME01", ICON_COLORSET_01_VEC, "01 - Theme Color Set", ""},
    {2, "THEME02", ICON_COLORSET_02_VEC, "02 - Theme Color Set", ""},
    {3, "THEME03", ICON_COLORSET_03_VEC, "03 - Theme Color Set", ""},
    {4, "THEME04", ICON_COLORSET_04_VEC, "04 - Theme Color Set", ""},
    {5, "THEME05", ICON_COLORSET_05_VEC, "05 - Theme Color Set", ""},
    {6, "THEME06", ICON_COLORSET_06_VEC, "06 - Theme Color Set", ""},
    {7, "THEME07", ICON_COLORSET_07_VEC, "07 - Theme Color Set", ""},
    {8, "THEME08", ICON_COLORSET_08_VEC, "08 - Theme Color Set", ""},
    {9, "THEME09", ICON_COLORSET_09_VEC, "09 - Theme Color Set", ""},
    {10, "THEME10", ICON_COLORSET_10_VEC, "10 - Theme Color Set", ""},
    {11, "THEME11", ICON_COLORSET_11_VEC, "11 - Theme Color Set", ""},
    {12, "THEME12", ICON_COLORSET_12_VEC, "12 - Theme Color Set", ""},
    {13, "THEME13", ICON_COLORSET_13_VEC, "13 - Theme Color Set", ""},
    {14, "THEME14", ICON_COLORSET_14_VEC, "14 - Theme Color Set", ""},
    {15, "THEME15", ICON_COLORSET_15_VEC, "15 - Theme Color Set", ""},
    {16, "THEME16", ICON_COLORSET_16_VEC, "16 - Theme Color Set", ""},
    {17, "THEME17", ICON_COLORSET_17_VEC, "17 - Theme Color Set", ""},
    {18, "THEME18", ICON_COLORSET_18_VEC, "18 - Theme Color Set", ""},
    {19, "THEME19", ICON_COLORSET_19_VEC, "19 - Theme Color Set", ""},
    {20, "THEME20", ICON_COLORSET_20_VEC, "20 - Theme Color Set", ""},
    {-1, "CUSTOM", 0, "Custom Color Set", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <algorithm>

#  include <fmt/format.h>

#  include "BLI_listbase.hh"
#  include "BLI_math_vector_c.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

#  include "MEM_guardedalloc.h"

#  include "DNA_constraint_types.h"

#  include "BIK_api.h"

#  include "BKE_action.hh"
#  include "BKE_armature.hh"
#  include "BKE_constraint.h"
#  include "BKE_context.hh"
#  include "BKE_global.hh"
#  include "BKE_lib_id.hh"
#  include "BKE_main.hh"
#  include "BKE_report.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "ED_anim_api.hh"
#  include "ED_anim_transformable.hh"
#  include "ED_armature.hh"
#  include "ED_object.hh"

#  include "WM_api.hh"

#  include "RNA_access.hh"

namespace blender {

static void rna_Pose_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_POSE, ptr->owner_id);
}

static void rna_PoseBone_visibility_update(Main * /* bmain */,
                                           Scene * /* scene */,
                                           PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_BONE_SELECT, ptr->owner_id);
}

static void rna_Pose_dependency_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_relations_tag_update(bmain);

  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_POSE, ptr->owner_id);
}

static void rna_Pose_IK_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_POSE, ptr->owner_id);

  BIK_clear_data(ob->pose);
}

static std::optional<std::string> rna_Pose_path(const PointerRNA * /*ptr*/)
{
  return "pose";
}

static std::optional<std::string> rna_PoseBone_path(const PointerRNA *ptr)
{
  const bPoseChannel *pchan = static_cast<const bPoseChannel *>(ptr->data);
  return animrig::get_pose_bone_rna_path(*pchan);
}

/* shared for actions groups and bone groups */

static bool rna_bone_group_poll(Object *ob, ReportList *reports)
{
  if (ID_IS_OVERRIDE_LIBRARY(ob)) {
    BKE_report(reports, RPT_ERROR, "Cannot edit bone groups for library overrides");
    return false;
  }

  return true;
}

void rna_ActionGroup_colorset_set(PointerRNA *ptr, int value)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  if (!rna_bone_group_poll(ob, nullptr)) {
    return;
  }

  bActionGroup *grp = static_cast<bActionGroup *>(ptr->data);

  /* ensure only valid values get set */
  if ((value >= -1) && (value < 21)) {
    grp->customCol = value;

    /* sync colors stored with theme colors based on the index specified */
    action_group_colors_sync(grp);
  }
}

bool rna_ActionGroup_is_custom_colorset_get(PointerRNA *ptr)
{
  bActionGroup *grp = static_cast<bActionGroup *>(ptr->data);

  return (grp->customCol < 0);
}

static IDProperty **rna_PoseBone_idprops(PointerRNA *ptr)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);
  return &pchan->prop;
}

static IDProperty **rna_PoseBone_system_idprops(PointerRNA *ptr)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);
  return &pchan->system_properties;
}

static void rna_Pose_ik_solver_set(PointerRNA *ptr, int value)
{
  bPose *pose = static_cast<bPose *>(ptr->data);

  if (pose->iksolver != value) {
    /* the solver has changed, must clean any temporary structures */
    BIK_clear_data(pose);
    MEM_SAFE_DELETE(pose->ikparam);
    pose->iksolver = ePose_IKSolverType(value);
    BKE_pose_ikparam_init(pose);
  }
}

static void rna_Pose_ik_solver_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  bPose *pose = static_cast<bPose *>(ptr->data);
  BLI_assert(ob->pose == pose);

  BKE_pose_tag_recalc(bmain, pose); /* checks & sorts pose channels */
  DEG_relations_tag_update(bmain);

  BKE_pose_update_constraint_flags(*ob);

  ed::object::object_test_constraints(bmain, ob);

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY | ID_RECALC_TRANSFORM);
}

/* rotation - axis-angle */
static void rna_PoseChannel_rotation_axis_angle_get(PointerRNA *ptr, float *value)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);

  /* for now, assume that rotation mode is axis-angle */
  value[0] = pchan->rotAngle;
  copy_v3_v3(&value[1], pchan->rotAxis);
}

/* rotation - axis-angle */
static void rna_PoseChannel_rotation_axis_angle_set(PointerRNA *ptr, const float *value)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);

  /* for now, assume that rotation mode is axis-angle */
  pchan->rotAngle = value[0];
  copy_v3_v3(pchan->rotAxis, &value[1]);

  /* TODO: validate axis? */
}

static void rna_PoseChannel_rotation_mode_set(PointerRNA *ptr, int value)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);

  /* use API Method for conversions... */
  BKE_rotMode_change_values(pchan->quat,
                            pchan->eul,
                            pchan->rotAxis,
                            &pchan->rotAngle,
                            pchan->rotmode,
                            eRotationModes(value));

  /* finally, set the new rotation type */
  pchan->rotmode = eRotationModes(clamp_i(value, ROT_MODE_MIN, ROT_MODE_MAX));
}

static void rna_PoseChannel_convert_rotation_mode(
    ID *id, bPoseChannel *pchan, bContext *C, const short rotation_mode, const bool bake)
{
  if (rotation_mode < ROT_MODE_MIN || rotation_mode > ROT_MODE_MAX) {
    return;
  }

  Object *ob = id_cast<Object *>(id);
  ed::AnimTransformable transformable(*ob, *pchan);

  convert_to_rotation_mode(*C, transformable, eRotationModes(rotation_mode), bake);
}

static float rna_PoseChannel_length_get(PointerRNA *ptr)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);
  return len_v3v3(pchan->pose_head, pchan->pose_tail);
}

static void rna_PoseChannel_name_set(PointerRNA *ptr, const char *value)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);
  char oldname[sizeof(pchan->name)], newname[sizeof(pchan->name)];

  Main *bmain = ob->id.owner_bmain_for_write();
  if (!bmain) {
    return;
  }

  /* need to be on the stack */
  STRNCPY_UTF8(newname, value);
  STRNCPY(oldname, pchan->name); /* Allow non UTF8 encoding for the old name. */

  ED_armature_bone_rename(bmain, id_cast<bArmature *>(ob->data), oldname, newname);
}

/* See rna_Bone_update_renamed() */
static void rna_PoseChannel_name_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  /* Redraw Outliner / Dope-sheet. */
  WM_main_add_notifier(NC_GEOM | ND_DATA | NA_RENAME, id);

  /* update animation channels */
  WM_main_add_notifier(NC_ANIMATION | ND_ANIMCHAN, id);
}

static PointerRNA rna_PoseChannel_bone_get(PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);
  PointerRNA tmp_ptr = *ptr;

  /* Replace the id_data pointer with the Armature ID. */
  tmp_ptr.owner_id = ob->data;

  return RNA_pointer_create_with_parent(tmp_ptr, RNA_Bone, pchan->bone_get(*ob));
}

static bool rna_PoseChannel_has_ik_get(PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);

  return BKE_pose_channel_in_IK_chain(ob, pchan);
}

static StructRNA *rna_IKParam_refine(PointerRNA *ptr)
{
  bIKParam *param = static_cast<bIKParam *>(ptr->data);

  switch (param->iksolver) {
    case IKSOLVER_ITASC:
      return RNA_Itasc;
    default:
      return RNA_IKParam;
  }
}

static PointerRNA rna_Pose_ikparam_get(PointerRNA *ptr)
{
  bPose *pose = static_cast<bPose *>(ptr->data);
  return RNA_pointer_create_with_parent(*ptr, RNA_IKParam, pose->ikparam);
}

static StructRNA *rna_Pose_ikparam_typef(PointerRNA *ptr)
{
  bPose *pose = static_cast<bPose *>(ptr->data);

  switch (pose->iksolver) {
    case IKSOLVER_ITASC:
      return RNA_Itasc;
    default:
      return RNA_IKParam;
  }
}

static void rna_Itasc_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  bItasc *itasc = static_cast<bItasc *>(ptr->data);

  /* verify values */
  itasc->precision = std::max(itasc->precision, 0.0001f);
  itasc->minstep = std::max(itasc->minstep, 0.001f);
  itasc->maxstep = std::max(itasc->maxstep, itasc->minstep);
  itasc->feedback = std::max(itasc->feedback, 0.01f);
  itasc->feedback = std::min(itasc->feedback, 100.0f);
  itasc->maxvel = std::max(itasc->maxvel, 0.01f);
  itasc->maxvel = std::min(itasc->maxvel, 100.0f);
  BIK_update_param(ob->pose);

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
}

static void rna_Itasc_update_rebuild(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  bPose *pose = ob->pose;

  BKE_pose_tag_recalc(bmain, pose); /* checks & sorts pose channels */
  rna_Itasc_update(bmain, scene, ptr);
}

static PointerRNA rna_PoseChannel_active_constraint_get(PointerRNA *ptr)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);
  bConstraint *con = BKE_constraints_active_get(&pchan->constraints);
  return RNA_pointer_create_with_parent(*ptr, RNA_Constraint, con);
}

static void rna_PoseChannel_active_constraint_set(PointerRNA *ptr,
                                                  PointerRNA value,
                                                  ReportList * /*reports*/)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);
  BKE_constraints_active_set(&pchan->constraints, static_cast<bConstraint *>(value.data));
}

static bConstraint *rna_PoseChannel_constraints_new(
    ID *id, bPoseChannel *pchan, Main *main, int type, const char *name)
{
  Object *ob = id_cast<Object *>(id);
  bConstraint *new_con = BKE_constraint_add_for_pose(ob, pchan, name, eBConstraint_Types(type));

  ed::object::constraint_dependency_tag_update(main, ob, new_con);
  WM_main_add_notifier(NC_OBJECT | ND_CONSTRAINT | NA_ADDED, id);

  return new_con;
}

static void rna_PoseChannel_constraints_remove(
    ID *id, bPoseChannel *pchan, Main *bmain, ReportList *reports, PointerRNA *con_ptr)
{
  bConstraint *con = static_cast<bConstraint *>(con_ptr->data);
  const bool is_ik = ELEM(con->type, CONSTRAINT_TYPE_KINEMATIC, CONSTRAINT_TYPE_SPLINEIK);
  Object *ob = id_cast<Object *>(id);

  if (BLI_findindex(&pchan->constraints, con) == -1) {
    BKE_reportf(
        reports, RPT_ERROR, "Constraint '%s' not found in pose bone '%s'", con->name, pchan->name);
    return;
  }

  BKE_constraint_remove_ex(&pchan->constraints, ob, con);
  con_ptr->invalidate();

  ed::object::constraint_update(bmain, ob);
  DEG_relations_tag_update(bmain);

  /* XXX(@ideasman42): is this really needed? */
  BKE_constraints_active_set(&pchan->constraints, nullptr);

  WM_main_add_notifier(NC_OBJECT | ND_CONSTRAINT | NA_REMOVED, id);

  if (is_ik) {
    BIK_clear_data(ob->pose);
  }
}

static void rna_PoseChannel_constraints_remove_constraints(ID *id,
                                                           bPoseChannel *pchan,
                                                           Main *bmain,
                                                           ReportList *reports,
                                                           const int *indices_ptr,
                                                           const int indices_num)
{
  Object *ob = id_cast<Object *>(id);
  ListBaseT<bConstraint> *constraints = &pchan->constraints;

  if (!indices_ptr || indices_num == 0) {
    ed::object::constraint_remove_all(bmain, ob, constraints);
    return;
  }

  Span<int> indices(indices_ptr, indices_num);
  ed::object::constraint_remove(bmain, ob, constraints, reports, indices);
}

static void rna_PoseChannel_constraints_move(
    ID *id, bPoseChannel *pchan, Main *bmain, ReportList *reports, int from, int to)
{
  Object *ob = id_cast<Object *>(id);

  if (from == to) {
    return;
  }

  if (!BLI_listbase_move_index(&pchan->constraints, from, to)) {
    BKE_reportf(reports, RPT_ERROR, "Could not move constraint from index '%d' to '%d'", from, to);
    return;
  }

  ed::object::constraint_tag_update(bmain, ob, nullptr);
  WM_main_add_notifier(NC_OBJECT | ND_CONSTRAINT, ob);
}

static bConstraint *rna_PoseChannel_constraints_copy(ID *id,
                                                     bPoseChannel *pchan,
                                                     Main *bmain,
                                                     PointerRNA *con_ptr)
{
  Object *ob = id_cast<Object *>(id);
  bConstraint *con = static_cast<bConstraint *>(con_ptr->data);
  bConstraint *new_con = BKE_constraint_copy_for_pose(ob, pchan, con);
  new_con->flag |= CONSTRAINT_OVERRIDE_LIBRARY_LOCAL;

  ed::object::constraint_dependency_tag_update(bmain, ob, new_con);
  WM_main_add_notifier(NC_OBJECT | ND_CONSTRAINT | NA_ADDED, id);

  return new_con;
}

bool rna_PoseChannel_constraints_override_apply(Main *bmain,
                                                RNAPropertyOverrideApplyContext &rnaapply_ctx)
{
  PointerRNA *ptr_dst = &rnaapply_ctx.ptr_dst;
  PointerRNA *ptr_src = &rnaapply_ctx.ptr_src;
  PropertyRNA *prop_dst = rnaapply_ctx.prop_dst;
  IDOverrideLibraryPropertyOperation *opop = rnaapply_ctx.liboverride_operation;

  BLI_assert_msg(opop->operation == LIBOVERRIDE_OP_INSERT_AFTER,
                 "Unsupported RNA override operation on constraints collection");

  bPoseChannel *pchan_dst = static_cast<bPoseChannel *>(ptr_dst->data);
  bPoseChannel *pchan_src = static_cast<bPoseChannel *>(ptr_src->data);

  /* Remember that insertion operations are defined and stored in correct order, which means that
   * even if we insert several items in a row, we always insert first one, then second one, etc.
   * So we should always find 'anchor' constraint in both _src *and* _dst */
  const size_t name_offset = offsetof(bConstraint, name);
  bConstraint *con_anchor = static_cast<bConstraint *>(
      BLI_listbase_string_or_index_find(&pchan_dst->constraints,
                                        opop->subitem_reference_name,
                                        name_offset,
                                        opop->subitem_reference_index));
  /* If `con_anchor` is nullptr, `con_src` will be inserted in first position. */

  bConstraint *con_src = static_cast<bConstraint *>(BLI_listbase_string_or_index_find(
      &pchan_src->constraints, opop->subitem_local_name, name_offset, opop->subitem_local_index));

  if (con_src == nullptr) {
    BLI_assert(con_src != nullptr);
    return false;
  }

  bConstraint *con_dst = BKE_constraint_duplicate_ex(con_src, 0, true);

  /* This handles nullptr anchor as expected by adding at head of list. */
  BLI_insertlinkafter(&pchan_dst->constraints, con_anchor, con_dst);

  /* This should actually *not* be needed in typical cases.
   * However, if overridden source was edited,
   * we *may* have some new conflicting names. */
  BKE_constraint_unique_name(con_dst, &pchan_dst->constraints);

  //  printf("%s: We inserted a constraint...\n", __func__);
  if (bmain) {
    RNA_property_update_main(bmain, nullptr, ptr_dst, prop_dst);
  }
  return true;
}

static int rna_PoseChannel_proxy_editable(const PointerRNA * /*ptr*/, const char ** /*r_info*/)
{
#  if 0
  Object *ob = (Object *)ptr->owner_id;
  bArmature *arm = ob->data;
  bPoseChannel *pchan = (bPoseChannel *)ptr->data;
  Bone *bone = pchan->bone_get(*ob);
  if (bone && (bone->layer & arm->layer_protected)) {
    *r_info = "Can't edit property of a proxy on a protected layer";
    return 0;
  }
#  endif

  return PROP_EDITABLE;
}

static int rna_PoseChannel_location_editable(const PointerRNA *ptr, int index)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);

  /* only if the axis in question is locked, not editable... */
  if ((index == 0) && (pchan->protectflag & OB_LOCK_LOCX)) {
    return 0;
  }
  if ((index == 1) && (pchan->protectflag & OB_LOCK_LOCY)) {
    return 0;
  }
  if ((index == 2) && (pchan->protectflag & OB_LOCK_LOCZ)) {
    return 0;
  }
  return PROP_EDITABLE;
}

static int rna_PoseChannel_scale_editable(const PointerRNA *ptr, int index)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);

  /* only if the axis in question is locked, not editable... */
  if ((index == 0) && (pchan->protectflag & OB_LOCK_SCALEX)) {
    return 0;
  }
  if ((index == 1) && (pchan->protectflag & OB_LOCK_SCALEY)) {
    return 0;
  }
  if ((index == 2) && (pchan->protectflag & OB_LOCK_SCALEZ)) {
    return 0;
  }
  return PROP_EDITABLE;
}

static int rna_PoseChannel_rotation_euler_editable(const PointerRNA *ptr, int index)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);

  /* only if the axis in question is locked, not editable... */
  if ((index == 0) && (pchan->protectflag & OB_LOCK_ROTX)) {
    return 0;
  }
  if ((index == 1) && (pchan->protectflag & OB_LOCK_ROTY)) {
    return 0;
  }
  if ((index == 2) && (pchan->protectflag & OB_LOCK_ROTZ)) {
    return 0;
  }
  return PROP_EDITABLE;
}

static int rna_PoseChannel_rotation_4d_editable(const PointerRNA *ptr, int index)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);

  /* only consider locks if locking components individually... */
  if (pchan->protectflag & OB_LOCK_ROT4D) {
    /* only if the axis in question is locked, not editable... */
    if ((index == 0) && (pchan->protectflag & OB_LOCK_ROTW)) {
      return 0;
    }
    if ((index == 1) && (pchan->protectflag & OB_LOCK_ROTX)) {
      return 0;
    }
    if ((index == 2) && (pchan->protectflag & OB_LOCK_ROTY)) {
      return 0;
    }
    if ((index == 3) && (pchan->protectflag & OB_LOCK_ROTZ)) {
      return 0;
    }
  }

  return PROP_EDITABLE;
}

/* not essential, but much faster than the default lookup function */
static bool rna_PoseBones_lookup_string(PointerRNA *ptr, const char *key, PointerRNA *r_ptr)
{
  bPose *pose = static_cast<bPose *>(ptr->data);
  bPoseChannel *pchan = BKE_pose_channel_find_name(pose, key);
  if (pchan) {
    rna_pointer_create_with_ancestors(*ptr, RNA_PoseBone, pchan, *r_ptr);
    return true;
  }
  return false;
}

static void rna_PoseChannel_matrix_basis_get(PointerRNA *ptr, float *values)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);
  Object *ob = id_cast<Object *>(ptr->owner_id);
  BKE_pchan_to_mat4({pchan, pchan->bone_get(*ob)}, reinterpret_cast<float (*)[4]>(values));
}

static void rna_PoseChannel_matrix_basis_set(PointerRNA *ptr, const float *values)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);
  /* No compatibility for predictable result. */
  BKE_pchan_apply_mat4(pchan, reinterpret_cast<const float (*)[4]>(values), false);
}

static void rna_PoseChannel_matrix_set(PointerRNA *ptr, const float *values)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);
  Object *ob = id_cast<Object *>(ptr->owner_id);
  float tmat[4][4];

  BKE_armature_mat_pose_to_bone_ex(
      nullptr, ob, pchan, reinterpret_cast<const float (*)[4]>(values), tmat);

  /* No compatibility for predictable result. */
  BKE_pchan_apply_mat4(pchan, tmat, false);
}

static bPoseChannel *rna_PoseChannel_ensure_own_pchan(Object *ob,
                                                      Object *ref_ob,
                                                      bPoseChannel *ref_pchan)
{
  if (ref_ob != ob) {
    /* We are trying to set a pchan from another object! Forbidden,
     * try to find by name, or abort. */
    if (ref_pchan != nullptr) {
      ref_pchan = BKE_pose_channel_find_name(ob->pose, ref_pchan->name);
    }
  }
  return ref_pchan;
}

static void rna_PoseChannel_custom_shape_transform_set(PointerRNA *ptr,
                                                       PointerRNA value,
                                                       ReportList * /*reports*/)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);
  Object *ob = id_cast<Object *>(ptr->owner_id);

  pchan->custom_tx = rna_PoseChannel_ensure_own_pchan(
      ob, id_cast<Object *>(value.owner_id), static_cast<bPoseChannel *>(value.data));
}

void rna_Pose_custom_shape_set(PointerRNA *ptr, PointerRNA value, struct ReportList *reports)
{
  bPoseChannel *pchan = static_cast<bPoseChannel *>(ptr->data);
  Object *custom_shape = static_cast<Object *>(value.data);

  if (!custom_shape) {
    id_us_min(reinterpret_cast<ID *>(pchan->custom));
    pchan->custom = nullptr;
    return;
  }

  /* This should be ensured by the RNA property type. */
  BLI_assert(GS(custom_shape->id.name) == ID_OB);

  if (custom_shape->type == OB_ARMATURE) {
    BKE_report(reports, RPT_ERROR, "Cannot use armature object as custom bone shape");
    return;
  }

  id_us_min(reinterpret_cast<ID *>(pchan->custom));
  pchan->custom = custom_shape;
  id_us_plus(reinterpret_cast<ID *>(pchan->custom));
}

bool rna_Pose_custom_shape_object_poll(PointerRNA * /*ptr*/, PointerRNA value)
{
  return (reinterpret_cast<Object *>(value.owner_id))->type != OB_ARMATURE;
}

static void rna_Pose_select_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  if (!id) {
    /* There shouldn't be a pose bone without an object. */
    BLI_assert_unreachable();
    return;
  }
  BLI_assert(GS(id->name) == ID_OB);
  Object *ob = id_cast<Object *>(id);
  bArmature *arm = id_cast<bArmature *>(ob->data);

  if (arm->flag & ARM_HAS_VIZ_DEPS) {
    DEG_id_tag_update(id, ID_RECALC_GEOMETRY);
  }

  DEG_id_tag_update(&arm->id, ID_RECALC_SYNC_TO_EVAL);

  WM_main_add_notifier(NC_GEOM | ND_DATA, id);
  WM_main_add_notifier(NC_ANIMATION | ND_ANIMCHAN, id);
}

}  // namespace blender

#else

namespace blender {

void rna_def_actionbone_group_common(rna::StructBuilder srna,
                                     int update_flag,
                                     const char *update_cb)
{
  /* color set + colors */
  srna.add_enum("color_set")
      .sdna("customCol")
      .items(rna_enum_color_sets_items)
      .funcs(nullptr, "rna_ActionGroup_colorset_set")
      .label("Color Set")
      .description("Custom color set to use")
      .update(update_flag, update_cb);

  srna.add_bool("is_custom_color_set")
      .funcs("rna_ActionGroup_is_custom_colorset_get")
      .editable(false)
      .label("Custom Color Set")
      .description("Color set is user-defined instead of a fixed theme color set");

  /* TODO: editing the colors for this should result in changes to the color type... */
  srna.add_pointer("colors")
      .never_null()
      .struct_type("ThemeBoneColorSet")
      /* NOTE: the DNA data is not really a pointer, but this code works :) */
      .sdna("cs")
      .label("Colors")
      .description("Copy of the colors associated with the group's color set")
      .update(update_flag, update_cb);
}

static const EnumPropertyItem prop_iksolver_items[] = {
    {IKSOLVER_STANDARD, "LEGACY", 0, "Standard", "Original IK solver"},
    {IKSOLVER_ITASC, "ITASC", 0, "iTaSC", "Multi constraint, stateful IK solver"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem prop_solver_items[] = {
    {ITASC_SOLVER_SDLS, "SDLS", 0, "SDLS", "Selective Damped Least Square"},
    {ITASC_SOLVER_DLS, "DLS", 0, "DLS", "Damped Least Square with Numerical Filtering"},
    {0, nullptr, 0, nullptr, nullptr},
};

static void rna_def_pose_channel_constraints(BlenderRNA *brna,
                                             rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("PoseBoneConstraints");
  rna::StructBuilder srna = rna::add_struct(brna, "PoseBoneConstraints");
  srna.sdna("bPoseChannel")
      .label("PoseBone Constraints")
      .description("Collection of pose bone constraints");

  /* Collection active property */
  srna.add_pointer("active")
      .struct_type("Constraint")
      .funcs("rna_PoseChannel_active_constraint_get", "rna_PoseChannel_active_constraint_set")
      .editable()
      .label("Active Constraint")
      .description("Active PoseChannel constraint");

  /* Constraint collection */
  rna::FunctionBuilder func = srna.add_function("new", "rna_PoseChannel_constraints_new");
  func.description("Add a constraint to this object")
      .use_main()
      .use_self_id(); /* ID and Main needed for refresh */
  /* return type */
  func.add_pointer("constraint")
      .struct_type("Constraint")
      .label("")
      .description("New constraint")
      .never_null()
      .function_return();
  /* constraint to add */
  func.add_enum("type")
      .label("")
      .description("Constraint type to add")
      .items(rna_enum_constraint_type_items)
      .default_value(1)
      .required();
  func.add_string("name").label("").description(
      "Name of the new constraint. If empty, the name of the constraint type is used");

  func = srna.add_function("remove", "rna_PoseChannel_constraints_remove");
  func.description("Remove a constraint from this object")
      .use_self_id()
      .use_main()
      .use_reports(); /* ID needed for refresh */
  /* constraint to remove */
  func.add_pointer("constraint")
      .struct_type("Constraint")
      .label("")
      .description("Removed constraint")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("remove_constraints", "rna_PoseChannel_constraints_remove_constraints");
  func.description(
          "Remove multiple constraints from this object specified by "
          "indices. If no indices are provided, remove all constraints.")
      .use_self_id()
      .use_main()
      .use_reports();
  func.add_int_array("indices", 1)
      .dynamic()
      .label("Indices")
      .description("The indices of the constraints to remove")
      .range(INT_MIN, INT_MAX)
      .soft_range(0, INT_MAX);

  func = srna.add_function("move", "rna_PoseChannel_constraints_move");
  func.description("Move a constraint to a different position")
      .use_self_id()
      .use_main()
      .use_reports();
  func.add_int("from_index")
      .label("From Index")
      .description("Index to move")
      .default_value(-1)
      .range(INT_MIN, INT_MAX)
      .soft_range(0, 10000)
      .required();
  func.add_int("to_index")
      .label("To Index")
      .description("Target index")
      .default_value(-1)
      .range(INT_MIN, INT_MAX)
      .soft_range(0, 10000)
      .required();

  func = srna.add_function("copy", "rna_PoseChannel_constraints_copy");
  func.description("Add a new constraint that is a copy of the given one")
      .use_main()
      .use_self_id();
  /* constraint to copy */
  func.add_pointer("constraint")
      .struct_type("Constraint")
      .label("")
      .description("Constraint to copy - may belong to a different object")
      .never_null()
      .required()
      .rna_pointer_ref();
  /* return type */
  func.add_pointer("new_constraint")
      .struct_type("Constraint")
      .label("")
      .description("New constraint")
      .never_null()
      .function_return();
}

static void rna_def_pose_channel(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "PoseBone");
  srna.sdna("bPoseChannel")
      .label("Pose Bone")
      .description("Channel defining pose data for a bone in a Pose")
      .path_func("rna_PoseBone_path")
      .idprops_func("rna_PoseBone_idprops")
      .system_idprops_func("rna_PoseBone_system_idprops")
      .icon(ICON_BONE_DATA);

  /* Bone Constraints */
  prop = srna.add_collection("constraints")
             .struct_type("Constraint")
             .overridable_library()
             .override_library_insertion()
             .label("Constraints")
             .description("Constraints that act on this pose channel")
             .override_funcs(nullptr, nullptr, "rna_PoseChannel_constraints_override_apply");

  rna_def_pose_channel_constraints(brna, prop);

  /* Name + Selection Status */
  srna.add_string("name")
      .funcs(nullptr, nullptr, "rna_PoseChannel_name_set")
      .label("Name")
      .editable_func("rna_PoseChannel_proxy_editable")
      .name_property()
      .update("rna_PoseChannel_name_update");

  /* Baked Bone Path cache data */
  rna_def_motionpath_common(srna);

  /* Relationships to other bones */
  srna.add_pointer("bone")
      .never_null()
      .struct_type("Bone")
      .funcs("rna_PoseChannel_bone_get")
      .no_ownership()
      .editable(false)
      .label("Bone")
      .description("Bone associated with this PoseBone");

  srna.add_pointer("parent")
      .struct_type("PoseBone")
      .no_ownership()
      .editable(false)
      .label("Parent")
      .description("Parent of this pose bone");

  srna.add_pointer("child")
      .struct_type("PoseBone")
      .no_ownership()
      .editable(false)
      .label("Child")
      .description("Child of this pose bone");

  /* Transformation settings */
  srna.add_float_array("location", 3, PROP_TRANSLATION)
      .sdna("loc")
      .overridable_library()
      .editable_item_func("rna_PoseChannel_location_editable")
      .label("Location")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_float_array("scale", 3, PROP_XYZ)
      .proportional()
      .overridable_library()
      .editable_item_func("rna_PoseChannel_scale_editable")
      .label("Scale")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_float_array("rotation_quaternion", 4, PROP_QUATERNION)
      .sdna("quat")
      .overridable_library()
      .editable_item_func("rna_PoseChannel_rotation_4d_editable")
      .label("Quaternion Rotation")
      .description("Rotation in Quaternions")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  /* XXX: for axis-angle, it would have been nice to have 2 separate fields for UI purposes, but
   * having a single one is better for Keyframing and other property-management situations...
   */
  srna.add_float_array("rotation_axis_angle", 4, PROP_AXISANGLE)
      .overridable_library()
      .funcs("rna_PoseChannel_rotation_axis_angle_get", "rna_PoseChannel_rotation_axis_angle_set")
      .editable_item_func("rna_PoseChannel_rotation_4d_editable")
      .default_value(rna_default_axis_angle)
      .label("Axis-Angle Rotation")
      .description("Angle of Rotation for Axis-Angle rotation representation")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  srna.add_float_array("rotation_euler", 3, PROP_EULER)
      .sdna("eul")
      .overridable_library()
      .editable_item_func("rna_PoseChannel_rotation_euler_editable")
      .label("Euler Rotation")
      .description("Rotation in Eulers")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(100)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  srna.add_enum("rotation_mode")
      .sdna("rotmode")
      .overridable_library()
      .items(rna_enum_object_rotation_mode_items)
      .funcs(nullptr, "rna_PoseChannel_rotation_mode_set")
      /* XXX... disabled, since proxy-locked layers are currently
       * used for ensuring proxy-syncing too */
      .editable_func("rna_PoseChannel_proxy_editable")
      .label("Rotation Mode")
      /* This description is shared by other "rotation_mode" properties. */
      .description("The kind of rotation to apply, values from other rotation modes are not used")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  rna::FunctionBuilder func = srna.add_function("convert_rotation_mode",
                                                "rna_PoseChannel_convert_rotation_mode");
  func.description(
          "Changes the rotation mode and converts all actions used by "
          "that bone to match that new mode")
      .use_context()
      .use_self_id();
  func.add_enum("rotation_mode")
      .label("Rotation Mode")
      .description("The rotation mode to change to")
      .items(rna_enum_object_rotation_mode_items)
      .default_value(ROT_MODE_XYZ)
      .required();

  func.add_bool("bake").label("Bake").description(
      "Insert a key on every frame to ensure interpolation is preserved");

  /* Curved bones settings - Applied on top of rest-pose values. */
  rna_def_bone_curved_common(srna, true, false);

  /* Custom BBone next/prev sources */
  srna.add_pointer("bbone_custom_handle_start")
      .sdna("bbone_prev")
      .struct_type("PoseBone")
      .no_ownership()
      .override_no_comparison()
      .label("B-Bone Start Handle")
      .description("Bone that serves as the start handle for the B-Bone curve")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_dependency_update");

  srna.add_pointer("bbone_custom_handle_end")
      .sdna("bbone_next")
      .struct_type("PoseBone")
      .no_ownership()
      .override_no_comparison()
      .label("B-Bone End Handle")
      .description("Bone that serves as the end handle for the B-Bone curve")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_dependency_update");

  /* transform matrices - should be read-only since these are set directly by AnimSys evaluation */
  srna.add_float_array("matrix_channel", {4, 4}, PROP_MATRIX)
      .sdna("chan_mat")
      .editable(false)
      .label("Channel Matrix")
      .description("4" BLI_STR_UTF8_MULTIPLICATION_SIGN
                   "4 matrix of the bone's location/rotation/scale channels (including "
                   "animation and drivers) and the effect of bone constraints");

  /* writable because it touches loc/scale/rot directly */
  srna.add_float_array("matrix_basis", {4, 4}, PROP_MATRIX)
      .label("Basis Matrix")
      .description(
          "Alternative access to location/scale/rotation relative to the parent and own rest bone")
      .funcs("rna_PoseChannel_matrix_basis_get", "rna_PoseChannel_matrix_basis_set")
      .animatable(false)
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  /* final matrix */
  srna.add_float_array("matrix", {4, 4}, PROP_MATRIX)
      .sdna("pose_mat")
      .funcs(nullptr, "rna_PoseChannel_matrix_set")
      .label("Pose Matrix")
      .description("Final 4" BLI_STR_UTF8_MULTIPLICATION_SIGN
                   "4 matrix after constraints and drivers are applied, in "
                   "the armature object space")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  /* Head/Tail Coordinates (in Pose Space) - Automatically calculated... */
  srna.add_float_array("head", 3, PROP_TRANSLATION)
      .sdna("pose_head")
      .editable(false)
      .label("Pose Head Position")
      .description("Location of head of the channel's bone")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT);

  srna.add_float_array("tail", 3, PROP_TRANSLATION)
      .sdna("pose_tail")
      .editable(false)
      .label("Pose Tail Position")
      .description("Location of tail of the channel's bone")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT);

  srna.add_float("length", PROP_DISTANCE)
      .funcs("rna_PoseChannel_length_get")
      .editable(false)
      .label("Length")
      .description("Length of the bone");

  /* IK Settings */
  srna.add_bool("is_in_ik_chain")
      .funcs("rna_PoseChannel_has_ik_get")
      .editable(false)
      .override_no_comparison()
      .label("Has IK")
      .description("Is part of an IK chain")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_bool("lock_ik_x")
      .sdna("ikflag", BONE_IK_NO_XDOF)
      .icon(ICON_UNLOCKED, true)
      .label("IK X Lock")
      .description("Disallow movement around the X axis")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_bool("lock_ik_y")
      .sdna("ikflag", BONE_IK_NO_YDOF)
      .icon(ICON_UNLOCKED, true)
      .label("IK Y Lock")
      .description("Disallow movement around the Y axis")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_bool("lock_ik_z")
      .sdna("ikflag", BONE_IK_NO_ZDOF)
      .icon(ICON_UNLOCKED, true)
      .label("IK Z Lock")
      .description("Disallow movement around the Z axis")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_bool("use_ik_limit_x")
      .sdna("ikflag", BONE_IK_XLIMIT)
      .label("IK X Limit")
      .description("Limit movement around the X axis")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_bool("use_ik_limit_y")
      .sdna("ikflag", BONE_IK_YLIMIT)
      .label("IK Y Limit")
      .description("Limit movement around the Y axis")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_bool("use_ik_limit_z")
      .sdna("ikflag", BONE_IK_ZLIMIT)
      .label("IK Z Limit")
      .description("Limit movement around the Z axis")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_bool("use_ik_rotation_control")
      .sdna("ikflag", BONE_IK_ROTCTL)
      .label("IK Rotation Control")
      .description("Apply channel rotation as IK constraint")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_bool("use_ik_linear_control")
      .sdna("ikflag", BONE_IK_LINCTL)
      .label("IK Linear Control")
      .description("Apply channel size as IK constraint if stretching is enabled")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_float("ik_min_x", PROP_ANGLE)
      .sdna("limitmin[0]")
      .range(-M_PI, 0.0f)
      .default_value(-M_PI)
      .label("IK X Minimum")
      .description("Minimum angles for IK Limit")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_float("ik_max_x", PROP_ANGLE)
      .sdna("limitmax[0]")
      .range(0.0f, M_PI)
      .default_value(M_PI)
      .label("IK X Maximum")
      .description("Maximum angles for IK Limit")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_float("ik_min_y", PROP_ANGLE)
      .sdna("limitmin[1]")
      .range(-M_PI, 0.0f)
      .default_value(-M_PI)
      .label("IK Y Minimum")
      .description("Minimum angles for IK Limit")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_float("ik_max_y", PROP_ANGLE)
      .sdna("limitmax[1]")
      .range(0.0f, M_PI)
      .default_value(M_PI)
      .label("IK Y Maximum")
      .description("Maximum angles for IK Limit")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_float("ik_min_z", PROP_ANGLE)
      .sdna("limitmin[2]")
      .range(-M_PI, 0.0f)
      .default_value(-M_PI)
      .label("IK Z Minimum")
      .description("Minimum angles for IK Limit")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_float("ik_max_z", PROP_ANGLE)
      .sdna("limitmax[2]")
      .range(0.0f, M_PI)
      .default_value(M_PI)
      .label("IK Z Maximum")
      .description("Maximum angles for IK Limit")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_float("ik_stiffness_x")
      .sdna("stiffness[0]")
      .range(0.0f, 0.99f)
      .label("IK X Stiffness")
      .description("IK stiffness around the X axis")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_float("ik_stiffness_y")
      .sdna("stiffness[1]")
      .range(0.0f, 0.99f)
      .label("IK Y Stiffness")
      .description("IK stiffness around the Y axis")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_float("ik_stiffness_z")
      .sdna("stiffness[2]")
      .range(0.0f, 0.99f)
      .label("IK Z Stiffness")
      .description("IK stiffness around the Z axis")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_float("ik_stretch", PROP_FACTOR)
      .sdna("ikstretch")
      .range(0.0f, 1.0f)
      .label("IK Stretch")
      .description("Allow scaling of the bone for IK")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_IK_update");

  srna.add_float("ik_rotation_weight", PROP_FACTOR)
      .sdna("ikrotweight")
      .range(0.0f, 1.0f)
      .label("IK Rotation Weight")
      .description("Weight of rotation constraint for IK")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  srna.add_float("ik_linear_weight", PROP_FACTOR)
      .sdna("iklinweight")
      .range(0.0f, 1.0f)
      .label("IK Lin Weight")
      .description("Weight of scale constraint for IK")
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  /* custom bone shapes */
  srna.add_pointer("custom_shape")
      .sdna("custom")
      .struct_type("Object")
      .editable()
      .id_refcount()
      .overridable_library()
      .label("Custom Object")
      .description("Object that defines custom display shape for this bone")
      .editable_func("rna_PoseChannel_proxy_editable")
      .funcs(nullptr, "rna_Pose_custom_shape_set", nullptr, "rna_Pose_custom_shape_object_poll")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_dependency_update");

  srna.add_float_array("custom_shape_scale_xyz", 3, PROP_XYZ)
      .sdna("custom_scale_xyz")
      .proportional()
      .label("Custom Shape Scale")
      .description("Adjust the size of the custom shape")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  srna.add_float_array("custom_shape_translation", 3, PROP_XYZ)
      .sdna("custom_translation")
      .proportional()
      .label("Custom Shape Translation")
      .description("Adjust the location of the custom shape")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  srna.add_float_array("custom_shape_rotation_euler", 3, PROP_EULER)
      .sdna("custom_rotation_euler")
      .label("Custom Shape Rotation")
      .description("Adjust the rotation of the custom shape")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(100)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  srna.add_bool("use_transform_at_custom_shape")
      .sdna("flag", POSE_TRANSFORM_AT_CUSTOM_TX)
      .label("Affect Gizmo")
      .description(
          "The location and orientation of the Custom Shape Transform bone will be used for "
          "transform "
          "gizmos and for other transform operators in the 3D Viewport. When disabled, the 3D "
          "Viewport will still use the actual bone transform for these, even when the custom bone "
          "shape transform is overridden.")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  srna.add_bool("use_transform_around_custom_shape")
      .sdna("flag", POSE_TRANSFORM_AROUND_CUSTOM_TX)
      .label("Use As Pivot")
      .description(
          "Transform the bone as if it was a child of the Custom Shape Transform bone. This can "
          "be "
          "useful when combining shape-key and armature deformations.")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  srna.add_bool("use_custom_shape_bone_size")
      .sdna_negative("drawflag", PCHAN_DRAW_NO_CUSTOM_BONE_SIZE)
      .label("Scale to Bone Length")
      .description("Scale the custom object by the bone length")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  srna.add_bool("hide")
      .overridable_library()
      .sdna("drawflag", PCHAN_DRAW_HIDDEN)
      .label("Hide")
      .description("Bone is not visible except for Edit Mode")
      .icon(ICON_RESTRICT_VIEW_OFF, -1)
      .update(NC_OBJECT | ND_POSE, "rna_PoseBone_visibility_update");

  srna.add_bool("select")
      .overridable_library()
      .sdna("flag", POSE_SELECTED)
      .label("Select")
      .description("Bone is selected in Pose Mode")
      .icon(ICON_RESTRICT_VIEW_OFF, -1)
      .animatable(false)
      .update("rna_Pose_select_update");

  srna.add_pointer("custom_shape_transform")
      .sdna("custom_tx")
      .struct_type("PoseBone")
      .editable()
      .no_ownership()
      .override_no_comparison()
      .label("Custom Shape Transform")
      .description("Bone that defines the display transform of this custom shape")
      .editable_func("rna_PoseChannel_proxy_editable")
      .funcs(nullptr, "rna_PoseChannel_custom_shape_transform_set")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  srna.add_float("custom_shape_wire_width")
      .sdna("custom_shape_wire_width")
      .label("Wire Width")
      .description("Adjust the line thickness of custom shapes")
      /* When changing the upper limit of the range, also adjust the WIRE_WIDTH_COMPRESSION in
       * overlay_shader_shared.hh */
      .range(1.0f, 16.0f)
      .soft_range(1.0f, 10.0f)
      .step(1)
      .precision(2)
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  srna.add_pointer("color")
      .never_null()
      .struct_type("BoneColor")
      .editable(false)
      .overridable_library();

  /* transform locks */
  srna.add_bool_array("lock_location", 3)
      .sdna_bitset("protectflag", OB_LOCK_LOCX)
      .label("Lock Location")
      .description("Lock editing of location when transforming")
      .icon(ICON_UNLOCKED, 1)
      .overridable_library()
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  srna.add_bool_array("lock_rotation", 3)
      .sdna_bitset("protectflag", OB_LOCK_ROTX)
      .label("Lock Rotation")
      .description("Lock editing of rotation when transforming")
      .icon(ICON_UNLOCKED, 1)
      .overridable_library()
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  /* XXX this is sub-optimal - it really should be included above, but due to technical reasons
   *     we can't do this! */
  srna.add_bool("lock_rotation_w")
      .sdna("protectflag", OB_LOCK_ROTW)
      .label("Lock Rotation (4D Angle)")
      .description(
          "Lock editing of 'angle' component of four-component rotations when transforming")
      .icon(ICON_UNLOCKED, 1)
      .overridable_library()
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  /* XXX this needs a better name */
  srna.add_bool("lock_rotations_4d")
      .sdna("protectflag", OB_LOCK_ROT4D)
      .label("Lock Rotations (4D)")
      .description("Lock editing of four component rotations by components (instead of as Eulers)")
      .overridable_library()
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  srna.add_bool_array("lock_scale", 3)
      .sdna_bitset("protectflag", OB_LOCK_SCALEX)
      .label("Lock Scale")
      .description("Lock editing of scale when transforming")
      .icon(ICON_UNLOCKED, 1)
      .overridable_library()
      .editable_func("rna_PoseChannel_proxy_editable")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_update");

  RNA_api_pose_channel(srna);
}

static void rna_def_pose_itasc(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_itasc_mode_items[] = {
      {0,
       "ANIMATION",
       0,
       "Animation",
       "Stateless solver computing pose starting from current action and non-IK constraints"},
      {ITASC_SIMULATION,
       "SIMULATION",
       0,
       "Simulation",
       "State-full solver running in real-time context and ignoring actions "
       "and non-IK constraints"},
      {0, nullptr, 0, nullptr, nullptr},
  };
  static const EnumPropertyItem prop_itasc_reiteration_items[] = {
      {0,
       "NEVER",
       0,
       "Never",
       "The solver does not reiterate, not even on first frame (starts from rest pose)"},
      {ITASC_INITIAL_REITERATION,
       "INITIAL",
       0,
       "Initial",
       "The solver reiterates (converges) on the first frame but not on "
       "subsequent frame"},
      {ITASC_INITIAL_REITERATION | ITASC_REITERATION,
       "ALWAYS",
       0,
       "Always",
       "The solver reiterates (converges) on all frames"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Itasc", "IKParam");
  srna.sdna("bItasc").label("bItasc").description("Parameters for the iTaSC IK solver");

  srna.add_float("precision")
      .sdna("precision")
      .range(0.0f, 0.1f)
      .label("Precision")
      .description("Precision of convergence in case of reiteration")
      .update(NC_OBJECT | ND_POSE, "rna_Itasc_update");

  srna.add_int("iterations")
      .sdna("numiter")
      .range(0, 1000)
      .label("Iterations")
      .description("Maximum number of iterations for convergence in case of reiteration")
      .update(NC_OBJECT | ND_POSE, "rna_Itasc_update");

  srna.add_int("step_count")
      .sdna("numstep")
      .range(1.0f, 50.0f)
      .label("Num Steps")
      .description("Divide the frame interval into this many steps")
      .update(NC_OBJECT | ND_POSE, "rna_Itasc_update");

  srna.add_bool("translate_root_bones")
      .sdna("flag", ITASC_TRANSLATE_ROOT_BONES)
      .label("Translate Roots")
      .description("Translate root (i.e. parentless) bones to the armature origin")
      .update(NC_OBJECT | ND_POSE, "rna_Itasc_update");

  srna.add_enum("mode")
      .sdna_bitflag("flag")
      .items(prop_itasc_mode_items)
      .label("Mode")
      .description(nullptr)
      .update(NC_OBJECT | ND_POSE, "rna_Itasc_update_rebuild");

  srna.add_enum("reiteration_method")
      .sdna_bitflag("flag")
      .items(prop_itasc_reiteration_items)
      .default_value(ITASC_INITIAL_REITERATION)
      .label("Reiteration")
      .description(
          "Defines if the solver is allowed to reiterate (converge until "
          "precision is met) on none, first or all frames")
      .update(NC_OBJECT | ND_POSE, "rna_Itasc_update");

  srna.add_bool("use_auto_step")
      .sdna("flag", ITASC_AUTO_STEP)
      .label("Auto Step")
      .description(
          "Automatically determine the optimal number of steps for best "
          "performance/accuracy trade off")
      .update(NC_OBJECT | ND_POSE, "rna_Itasc_update");

  srna.add_float("step_min", PROP_FACTOR)
      .sdna("minstep")
      .range(0.0f, 0.1f)
      .label("Min Step")
      .description("Lower bound for timestep in second in case of automatic substeps")
      .update(NC_OBJECT | ND_POSE, "rna_Itasc_update");

  srna.add_float("step_max", PROP_FACTOR)
      .sdna("maxstep")
      .range(0.0f, 1.0f)
      .label("Max Step")
      .description("Higher bound for timestep in second in case of automatic substeps")
      .update(NC_OBJECT | ND_POSE, "rna_Itasc_update");

  srna.add_float("feedback")
      .sdna("feedback")
      .range(0.0f, 100.0f)
      .label("Feedback")
      .description(
          "Feedback coefficient for error correction, average response time is 1/feedback")
      .update(NC_OBJECT | ND_POSE, "rna_Itasc_update");

  srna.add_float("velocity_max")
      .sdna("maxvel")
      .range(0.0f, 100.0f)
      .label("Max Velocity")
      .description("Maximum joint velocity in radians/second")
      .update(NC_OBJECT | ND_POSE, "rna_Itasc_update");

  srna.add_enum("solver")
      .sdna("solver")
      .items(prop_solver_items)
      .label("Solver")
      .description("Solving method selection: automatic damping or manual damping")
      .update(NC_OBJECT | ND_POSE, "rna_Itasc_update_rebuild");

  srna.add_float("damping_max", PROP_FACTOR)
      .sdna("dampmax")
      .range(0.0f, 1.0f)
      .label("Damp")
      .description(
          "Maximum damping coefficient when singular value is nearly 0 "
          "(higher values produce results with more stability, less reactivity)")
      .update(NC_OBJECT | ND_POSE, "rna_Itasc_update");

  srna.add_float("damping_epsilon", PROP_FACTOR)
      .sdna("dampeps")
      .range(0.0f, 1.0f)
      .label("Epsilon")
      .description(
          "Singular value under which damping is progressively applied "
          "(higher values produce results with more stability, less reactivity)")
      .update(NC_OBJECT | ND_POSE, "rna_Itasc_update");
}

static void rna_def_pose_ikparam(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "IKParam");
  srna.sdna("bIKParam")
      .label("IKParam")
      .description("Base type for IK solver parameters")
      .refine_func("rna_IKParam_refine");

  srna.add_enum("ik_solver")
      .sdna("iksolver")
      .editable(false)
      .items(prop_iksolver_items)
      .label("IK Solver")
      .description("IK solver for which these parameters are defined");
}

static void rna_def_pose(BlenderRNA *brna)
{
  /* struct definition */
  rna::StructBuilder srna = rna::add_struct(brna, "Pose");
  srna.sdna("bPose").label("Pose").description(
      "A collection of pose channels, including settings for animating bones");

  /* pose channels */
  srna.add_collection("bones")
      .sdna("chanbase")
      .struct_type("PoseBone")
      .overridable_library()
      .label("Pose Bones")
      .description("Individual pose bones for the armature")
      /* can be removed, only for fast lookup */
      .funcs(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, "rna_PoseBones_lookup_string");

  /* ik solvers */
  srna.add_enum("ik_solver")
      .sdna("iksolver")
      .funcs(nullptr, "rna_Pose_ik_solver_set")
      .items(prop_iksolver_items)
      .label("IK Solver")
      .description("Selection of IK solver for IK chain")
      .update(NC_OBJECT | ND_POSE, "rna_Pose_ik_solver_update");

  srna.add_pointer("ik_param")
      .struct_type("IKParam")
      .funcs("rna_Pose_ikparam_get", nullptr, "rna_Pose_ikparam_typef")
      .editable(false)
      .label("IK Param")
      .description("Parameters for IK solver");

  RNA_define_lib_overridable(true);

  /* pose edit options */
  srna.add_bool("use_mirror_x")
      .sdna("flag", POSE_MIRROR_EDIT)
      .label("X-Axis Mirror")
      .description("Apply changes to matching bone on opposite side of X-Axis")
      .update("rna_Pose_update")
      .library_editable();
  srna.path_func("rna_Pose_path");

  srna.add_bool("use_mirror_relative")
      .sdna("flag", POSE_MIRROR_RELATIVE)
      .label("Relative Mirror")
      .description("Apply relative transformations in X-mirror mode (not supported with Auto IK)")
      .update("rna_Pose_update")
      .library_editable();
  srna.path_func("rna_Pose_path");

  srna.add_bool("use_auto_ik")
      .sdna("flag", POSE_AUTO_IK)
      .label("Auto IK")
      .description("Add temporary IK constraints while grabbing bones in Pose Mode")
      .update("rna_Pose_update")
      .library_editable();
  srna.path_func("rna_Pose_path");

  RNA_define_lib_overridable(false);

  /* animviz */
  rna_def_animviz_common(srna);

  RNA_api_pose(srna);
}

void RNA_def_pose(BlenderRNA *brna)
{
  rna_def_pose(brna);
  rna_def_pose_channel(brna);
  rna_def_pose_ikparam(brna);
  rna_def_pose_itasc(brna);
}

}  // namespace blender

#endif
