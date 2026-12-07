/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edarmature
 */

#include <cstring>

#include "DNA_action_types.h"
#include "DNA_anim_types.h"
#include "DNA_armature_types.h"
#include "DNA_constraint_types.h"
#include "DNA_object_types.h"
#include "DNA_scene_types.h"
#include "DNA_windowmanager_enums.h"

#include "BLI_assert.hh"
#include "BLI_listbase.hh"
#include "BLI_map.hh"
#include "BLI_math_matrix.hh"
#include "BLI_math_vector.hh"
#include "BLI_string.hh"

#include "BKE_action.hh"
#include "BKE_armature.hh"
#include "BKE_constraint.h"
#include "BKE_context.hh"
#include "BKE_layer.hh"
#include "BKE_modifier.hh"
#include "BKE_object.hh"
#include "BKE_pose.hh"
#include "BKE_report.hh"

#include "DEG_depsgraph.hh"

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_types.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#include "ED_armature.hh"
#include "ED_keyframing.hh"
#include "ED_mesh.hh"
#include "ED_object.hh"
#include "ED_object_vgroup.hh"
#include "ED_outliner.hh"
#include "ED_screen.hh"
#include "ED_select_utils.hh"
#include "ED_view3d.hh"

#include "ANIM_armature.hh"
#include "ANIM_bonecolor.hh"
#include "ANIM_keyingsets.hh"

#include "armature_intern.hh"

namespace blender {

/* ***************** Pose Select Utilities ********************* */

/* NOTE: SEL_TOGGLE is assumed to have already been handled! */
static void pose_do_bone_select(const bke::PChanBone pchanbone, const int select_mode)
{
  bPoseChannel *pchan = pchanbone.pchan;
  const Bone *bone = pchanbone.bone;

  /* select pchan only if selectable, but deselect works always */
  switch (select_mode) {
    case SEL_SELECT:
      if (!(bone->flag & BONE_UNSELECTABLE)) {
        animrig::bone_select(pchan);
      }
      break;
    case SEL_DESELECT:
      animrig::bone_deselect(pchan);
      break;
    case SEL_INVERT:
      if (pchan->flag & POSE_SELECTED) {
        animrig::bone_deselect(pchan);
      }
      else if (!(bone->flag & BONE_UNSELECTABLE)) {
        animrig::bone_select(pchan);
      }
      break;
  }
}

/* Useful to get the selection before modifying it. */
static Set<bPoseChannel *> get_selected_pose_bones(Object &pose_object)
{
  Set<bPoseChannel *> selected_pose_bones;
  bArmature *arm = id_cast<bArmature *>(pose_object.data);
  for (bPoseChannel &pchan : pose_object.pose->chanbase) {
    if (animrig::bone_is_selected(arm, {&pchan, pchan.bone_get(pose_object)})) {
      selected_pose_bones.add(&pchan);
    }
  }
  return selected_pose_bones;
}

/**
 * Returns true if any of the bones in the parent hierarchy of the bone is in `potential_parents`.
 * The bone itself is not checked.
 */
static bool pose_bone_is_below_one_of(bPoseChannel &bone,
                                      const Set<bPoseChannel *> &potential_parents)
{
  bPoseChannel *bone_iter = bone.parent;
  while (bone_iter) {
    if (potential_parents.contains(bone_iter)) {
      return true;
    }
    bone_iter = bone_iter->parent;
  }
  return false;
}

static void deselect_pose_bones(const Set<bPoseChannel *> &pose_bones)
{
  for (bPoseChannel *pose_bone : pose_bones) {
    if (!pose_bone) {
      /* There may be a nullptr in the set if selecting siblings of root bones. */
      continue;
    }
    animrig::bone_deselect(pose_bone);
  }
}

static bool any_parent_to_select(const Set<bPoseChannel *> &pose_bones)
{
  for (bPoseChannel *pose_bone : pose_bones) {
    if (pose_bone->parent != nullptr) {
      return true;
    }
  }
  return false;
}

/**
 * Returns true if at least one of the given bones has a child.
 */
static bool any_child_to_select(const Set<bPoseChannel *> &pose_bones, const bArmature &armature)
{
  for (bPoseChannel *pose_bone : pose_bones) {
    const Bone *bone = pose_bone->bone_get(armature);
    if (!bone->childbase.is_empty()) {
      return true;
    }
  }
  return false;
}

/**
 * Of all selected pose bones, select their parents.
 *
 * \param stop_at_root: If true, selection will remain unchanged if there are no parents to select.
 * \param modify_active: The active bone of an armature will be moved to the parent.
 */
static bool pose_select_parents(bContext *C,
                                const bool extend,
                                const bool stop_at_root,
                                const bool modify_active)
{
  Vector<Object *> objects = BKE_object_pose_array_get_unique(
      *CTX_data_main(C), CTX_data_scene(C), CTX_data_view_layer(C), CTX_wm_view3d(C));

  bool changed_any_selection = false;
  for (Object *pose_object : objects) {
    bArmature *arm = id_cast<bArmature *>(pose_object->data);
    BLI_assert(arm);
    Bone *active_bone = arm->act_bone;
    Set<bPoseChannel *> selected_pose_bones = get_selected_pose_bones(*pose_object);
    if (stop_at_root && !any_parent_to_select(selected_pose_bones)) {
      continue;
    }
    if (!extend) {
      deselect_pose_bones(selected_pose_bones);
    }
    for (bPoseChannel *pchan : selected_pose_bones) {
      if (!pchan->parent) {
        continue;
      }
      Bone *parent_bone = pchan->parent->bone_get(*arm);
      if (!animrig::bone_is_selectable(arm, parent_bone)) {
        continue;
      }
      pose_do_bone_select({pchan->parent, parent_bone}, SEL_SELECT);
      if (modify_active && pchan->bone_get(*arm) == active_bone) {
        arm->act_bone = parent_bone;
      }
      changed_any_selection = true;
    }
    ED_pose_bone_select_tag_update(pose_object);
  }
  return changed_any_selection;
}

/**
 * Returns the child bone that will be the new active bone when selecting children.
 * This is either the first connected, or the first bone if there are no connected.
 */
static Bone *get_new_active_child(Bone &parent_bone)
{
  for (Bone &child : parent_bone.childbase) {
    if (child.flag & BONE_CONNECTED) {
      return &child;
    }
  }
  return parent_bone.childbase.first();
}

/**
 * Selects children of currently selected bones in all objects in pose mode. If `all` is true, a
 * bone will be selected if any bone in its parent hierarchy is selected. If false, only bones
 * whose direct parent is selected are changed.
 *
 * \param stop_at_leaf: If true, selection will remain unchanged if there are no children to
 * select.
 * \param modify_active: The active bone of an armature will be moved to the first child.
 */
static bool pose_select_children(bContext *C,
                                 const bool all,
                                 const bool extend,
                                 const bool stop_at_leaf,
                                 const bool modify_active)
{
  Vector<Object *> objects = BKE_object_pose_array_get_unique(
      *CTX_data_main(C), CTX_data_scene(C), CTX_data_view_layer(C), CTX_wm_view3d(C));

  bool changed_any_selection = false;

  for (Object *pose_object : objects) {
    bArmature *arm = id_cast<bArmature *>(pose_object->data);
    BLI_assert(arm);
    Bone *active_bone = arm->act_bone;
    Set<bPoseChannel *> selected_pose_bones = get_selected_pose_bones(*pose_object);
    if (stop_at_leaf && !any_child_to_select(selected_pose_bones, *arm)) {
      continue;
    }
    if (!extend) {
      deselect_pose_bones(selected_pose_bones);
    }
    for (bPoseChannel &pchan : pose_object->pose->chanbase) {
      if (!animrig::bone_is_selectable(arm, &pchan)) {
        continue;
      }
      Bone *bone = pchan.bone_get(*arm);
      if (all) {
        if (pose_bone_is_below_one_of(pchan, selected_pose_bones)) {
          pose_do_bone_select({&pchan, bone}, SEL_SELECT);
          Bone *parent_bone = pchan.parent->bone_get(*arm);
          if (modify_active && parent_bone == active_bone) {
            arm->act_bone = get_new_active_child(*parent_bone);
          }
          changed_any_selection = true;
        }
      }
      else {
        if (selected_pose_bones.contains(pchan.parent)) {
          pose_do_bone_select({&pchan, bone}, SEL_SELECT);
          Bone *parent_bone = pchan.parent->bone_get(*arm);
          if (modify_active && parent_bone == active_bone) {
            arm->act_bone = get_new_active_child(*parent_bone);
          }
          changed_any_selection = true;
        }
      }
    }
    ED_pose_bone_select_tag_update(pose_object);
  }

  return changed_any_selection;
}

void ED_pose_bone_select_tag_update(Object *ob)
{
  BLI_assert(ob->type == OB_ARMATURE);
  bArmature *arm = id_cast<bArmature *>(ob->data);
  WM_main_add_notifier(NC_OBJECT | ND_BONE_SELECT, ob);
  WM_main_add_notifier(NC_GEOM | ND_DATA, ob);

  if (arm->flag & ARM_HAS_VIZ_DEPS) {
    /* mask modifier ('armature' mode), etc. */
    DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  }

  DEG_id_tag_update(&arm->id, ID_RECALC_SELECT);
}

void ED_pose_bone_select(Object *ob, bPoseChannel *pchan, bool select, bool change_active)
{
  bArmature *arm;

  /* sanity checks */
  if (ELEM(nullptr, ob, ob->pose, pchan)) {
    return;
  }

  Bone *bone = pchan->bone_get(*ob);
  if (!bone) {
    return;
  }

  arm = id_cast<bArmature *>(ob->data);

  /* can only change selection state if bone can be modified */
  if (animrig::bone_is_selectable(arm, {pchan, bone})) {
    /* change selection state - activate too if selected */
    if (select) {
      animrig::bone_select(pchan);
      if (change_active) {
        arm->act_bone = bone;
      }
    }
    else {
      animrig::bone_deselect(pchan);
      if (change_active) {
        arm->act_bone = nullptr;
      }
    }

    /* TODO: select and activate corresponding vgroup? */
    ED_pose_bone_select_tag_update(ob);
  }
}

bool ED_armature_pose_select_pick_bone(const Main &bmain,
                                       const Scene *scene,
                                       ViewLayer *view_layer,
                                       View3D *v3d,
                                       Object *ob,
                                       bPoseChannel *pchan,
                                       const SelectPick_Params &params)
{
  bool found = false;
  bool changed = false;

  if (ob->pose && pchan) {
    /* TODO: just use animrig::bone_is_selectable(). */
    const Bone *bone = pchan->bone_get(*ob);
    if (bone && ((bone->flag & BONE_UNSELECTABLE) == 0)) {
      found = true;
    }
  }

  if (params.sel_op == SEL_OP_SET) {
    if ((found && params.select_passthrough) && (pchan->flag & POSE_SELECTED)) {
      found = false;
    }
    else if (found || params.deselect_all) {
      /* Deselect everything. */
      /* Don't use #BKE_object_pose_base_array_get_unique
       * because we may be selecting from object mode. */
      FOREACH_VISIBLE_BASE_BEGIN (&bmain, scene, view_layer, v3d, base_iter) {
        Object *ob_iter = base_iter->object;
        if ((ob_iter->type == OB_ARMATURE) && (ob_iter->mode & OB_MODE_POSE)) {
          if (ED_pose_deselect_all(ob_iter, SEL_DESELECT, true)) {
            ED_pose_bone_select_tag_update(ob_iter);
          }
        }
      }
      FOREACH_VISIBLE_BASE_END;
      changed = true;
    }
  }

  if (found) {
    BKE_view_layer_synced_ensure(bmain, scene, view_layer);
    Object *ob_act = BKE_view_layer_active_object_get(view_layer);
    BLI_assert(BKE_view_layer_edit_object_get(view_layer) == nullptr);

    /* If the bone cannot be affected, don't do anything. */
    bArmature *arm = id_cast<bArmature *>(ob->data);

    /* Since we do unified select, we don't shift+select a bone if the
     * armature object was not active yet.
     * NOTE(@ideasman42): special exception for armature mode so we can do multi-select
     * we could check for multi-select explicitly but think its fine to
     * always give predictable behavior in weight paint mode. */
    if ((ob_act == nullptr) || ((ob_act != ob) && (ob_act->mode & OB_MODE_ALL_WEIGHT_PAINT) == 0))
    {
      /* When we are entering into posemode via toggle-select,
       * from another active object - always select the bone. */
      if (params.sel_op == SEL_OP_SET) {
        /* Re-select the bone again later in this function. */
        animrig::bone_deselect(pchan);
      }
    }

    Bone *pchan_bone = pchan->bone_get(*ob);
    switch (params.sel_op) {
      case SEL_OP_ADD: {
        animrig::bone_select(pchan);
        arm->act_bone = pchan_bone;
        break;
      }
      case SEL_OP_SUB: {
        animrig::bone_deselect(pchan);
        break;
      }
      case SEL_OP_XOR: {
        if (pchan->flag & POSE_SELECTED) {
          /* If not active, we make it active. */
          if (pchan_bone != arm->act_bone) {
            arm->act_bone = pchan_bone;
          }
          else {
            animrig::bone_deselect(pchan);
          }
        }
        else {
          animrig::bone_select(pchan);
          arm->act_bone = pchan_bone;
        }
        break;
      }
      case SEL_OP_SET: {
        animrig::bone_select(pchan);
        arm->act_bone = pchan_bone;
        break;
      }
      case SEL_OP_AND: {
        BLI_assert_unreachable(); /* Doesn't make sense for picking. */
        break;
      }
    }

    if (ob_act) {
      /* In weight-paint we select the associated vertex group too. */
      if (ob_act->mode & OB_MODE_ALL_WEIGHT_PAINT) {
        const Bone *bone = pchan->bone_get(*ob);
        if (bone && bone == arm->act_bone) {
          ed::object::vgroup_select_by_name(ob_act, bone->name);
          DEG_id_tag_update(&ob_act->id, ID_RECALC_GEOMETRY);
        }
      }
      /* If there are some dependencies for visualizing armature state
       * (e.g. Mask Modifier in 'Armature' mode), force update.
       */
      else if (arm->flag & ARM_HAS_VIZ_DEPS) {
        /* NOTE: ob not ob_act here is intentional - it's the source of the
         *       bones being selected [#37247].
         */
        DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
      }

      /* Tag armature for copy-on-evaluation update (since act_bone is in armature not object). */
      DEG_id_tag_update(&arm->id, ID_RECALC_SYNC_TO_EVAL);
    }

    changed = true;
  }

  return changed || found;
}

bool ED_armature_pose_select_pick_with_buffer(const Main &bmain,
                                              const Scene *scene,
                                              ViewLayer *view_layer,
                                              View3D *v3d,
                                              Base *base,
                                              const GPUSelectResult *hit_results,
                                              const int hits,
                                              const SelectPick_Params &params,
                                              bool do_nearest)
{
  Object *ob = base->object;
  bPoseChannel *nearBone;

  if (!ob || !ob->pose) {
    return false;
  }

  /* Callers happen to already get the active base */
  Base *base_dummy = nullptr;
  nearBone = ED_armature_pick_pchan_from_selectbuffer(
      {base}, hit_results, hits, true, do_nearest, &base_dummy);

  return ED_armature_pose_select_pick_bone(bmain, scene, view_layer, v3d, ob, nearBone, params);
}

void ED_armature_pose_select_in_wpaint_mode(const Main &bmain,
                                            const Scene *scene,
                                            ViewLayer *view_layer,
                                            Base *base_select)
{
  BLI_assert(base_select && (base_select->object->type == OB_ARMATURE));
  BKE_view_layer_synced_ensure(bmain, scene, view_layer);
  Object *ob_active = BKE_view_layer_active_object_get(view_layer);
  BLI_assert(ob_active && (ob_active->mode & OB_MODE_ALL_WEIGHT_PAINT));

  VirtualModifierData virtual_modifier_data;
  ModifierData *md = BKE_modifiers_get_virtual_modifierlist(ob_active, &virtual_modifier_data);
  for (; md; md = md->next) {
    if (md->type == eModifierType_Armature) {
      ArmatureModifierData *amd = reinterpret_cast<ArmatureModifierData *>(md);
      Object *ob_arm = amd->object;
      if (ob_arm != nullptr) {
        Base *base_arm = BKE_view_layer_base_find(view_layer, ob_arm);
        if ((base_arm != nullptr) && (base_arm != base_select) && (base_arm->flag & BASE_SELECTED))
        {
          ed::object::base_select(base_arm, ed::object::BA_DESELECT);
        }
      }
    }
  }
  if ((base_select->flag & BASE_SELECTED) == 0) {
    ed::object::base_select(base_select, ed::object::BA_SELECT);
  }
}

bool ED_pose_deselect_all(Object *ob, int select_mode, const bool ignore_visibility)
{
  bArmature *arm = id_cast<bArmature *>(ob->data);

  /* we call this from outliner too */
  if (ob->pose == nullptr) {
    return false;
  }

  /* Determine if we're selecting or deselecting */
  if (select_mode == SEL_TOGGLE) {
    select_mode = SEL_SELECT;
    for (bPoseChannel &pchan : ob->pose->chanbase) {
      if (ignore_visibility || animrig::bone_is_visible(arm, {&pchan, pchan.bone_get(*ob)})) {
        if (pchan.flag & POSE_SELECTED) {
          select_mode = SEL_DESELECT;
          break;
        }
      }
    }
  }

  /* Set the flags accordingly */
  bool changed = false;
  for (bPoseChannel &pchan : ob->pose->chanbase) {
    Bone *bone = pchan.bone_get(*ob);
    if (!bone) {
      /* Ignore the pchan if it doesn't have a corresponding bone. */
      continue;
    }
    /* ignore the pchan if it isn't visible or if its selection cannot be changed */
    if (ignore_visibility || animrig::bone_is_visible(arm, {&pchan, bone})) {
      int flag_prev = pchan.flag;
      pose_do_bone_select({&pchan, bone}, select_mode);
      changed = (changed || flag_prev != pchan.flag);
    }
  }
  return changed;
}

static bool ed_pose_is_any_selected(Object *ob, bool ignore_visibility)
{
  bArmature *arm = id_cast<bArmature *>(ob->data);
  for (bPoseChannel &pchan : ob->pose->chanbase) {
    if (ignore_visibility || animrig::bone_is_visible(arm, {&pchan, pchan.bone_get(*ob)})) {
      if (pchan.flag & POSE_SELECTED) {
        return true;
      }
    }
  }
  return false;
}

static bool ed_pose_is_any_selected_multi(const Span<Base *> bases, bool ignore_visibility)
{
  for (Base *base : bases) {
    Object *ob_iter = base->object;
    if (ed_pose_is_any_selected(ob_iter, ignore_visibility)) {
      return true;
    }
  }
  return false;
}

bool ED_pose_deselect_all_multi_ex(const Span<Base *> bases,
                                   int select_mode,
                                   const bool ignore_visibility)
{
  if (select_mode == SEL_TOGGLE) {
    select_mode = ed_pose_is_any_selected_multi(bases, ignore_visibility) ? SEL_DESELECT :
                                                                            SEL_SELECT;
  }

  bool changed_multi = false;
  for (Base *base : bases) {
    Object *ob_iter = base->object;
    if (ED_pose_deselect_all(ob_iter, select_mode, ignore_visibility)) {
      ED_pose_bone_select_tag_update(ob_iter);
      changed_multi = true;
    }
  }
  return changed_multi;
}

bool ED_pose_deselect_all_multi(bContext *C, int select_mode, const bool ignore_visibility)
{
  Depsgraph *depsgraph = CTX_data_ensure_evaluated_depsgraph(C);
  ViewContext vc = ED_view3d_viewcontext_init(C, depsgraph);

  Vector<Base *> bases = BKE_object_pose_base_array_get_unique(
      *vc.bmain, vc.scene, vc.view_layer, vc.v3d);
  return ED_pose_deselect_all_multi_ex(bases, select_mode, ignore_visibility);
}

/* ***************** Selections ********************** */

static void selectconnected_posebonechildren(Object &ob,
                                             bPoseChannel &pose_bone,
                                             const bool extend)
{
  animrig::pose_bone_descendent_depth_iterator(ob, pose_bone, [&](bPoseChannel &pose_child) {
    Bone *bone_child = pose_child.bone_get(ob);
    if (!bone_child) {
      BLI_assert_unreachable();
      return false;
    }
    /* pose_bone_descendent_depth_iterator also visits `pose_bone` itself, and that should
     * always be (de)selected, because it's always "connected" to itself. */
    const bool is_input_bone = (&pose_child == &pose_bone);
    const bool is_connected = is_input_bone || (bone_child->flag & BONE_CONNECTED);
    const bool is_selectable = (bone_child->flag & BONE_UNSELECTABLE) == 0;
    const bool is_ok = is_selectable && is_connected;
    if (!is_ok) {
      /* Stop when unconnected child or unselectable bone is encountered. */
      return false;
    }

    if (extend) {
      animrig::bone_deselect(&pose_child);
    }
    else {
      animrig::bone_select(&pose_child);
    }
    return true;
  });
}

/* within active object context */
/* previously known as "selectconnected_posearmature" */
static wmOperatorStatus pose_select_connected_invoke(bContext *C,
                                                     wmOperator *op,
                                                     const wmEvent *event)
{
  bPoseChannel *pchan, *curPChan, *next = nullptr;
  const bool extend = RNA_boolean_get(op->ptr, "extend");

  view3d_operator_needs_gpu(C);

  Base *base = nullptr;
  pchan = ED_armature_pick_pchan(C, event->mval, !extend, &base);

  if (!pchan) {
    return OPERATOR_CANCELLED;
  }

  /* Select parents */
  Object *ob = base->object;
  for (curPChan = pchan; curPChan; curPChan = next) {
    /* ignore bone if cannot be selected */
    Bone *curBone = curPChan->bone_get(*ob);
    if ((curBone->flag & BONE_UNSELECTABLE) == 0) {
      if (extend) {
        animrig::bone_deselect(curPChan);
      }
      else {
        animrig::bone_select(curPChan);
      }

      if (curBone->flag & BONE_CONNECTED) {
        next = curPChan->parent;
      }
      else {
        next = nullptr;
      }
    }
    else {
      next = nullptr;
    }
  }

  /* Select children */
  selectconnected_posebonechildren(*base->object, *pchan, extend);

  ED_outliner_select_sync_from_pose_bone_tag(C);

  ED_pose_bone_select_tag_update(base->object);

  return OPERATOR_FINISHED;
}

static bool pose_select_linked_pick_poll(bContext *C)
{
  return (ED_operator_view3d_active(C) && ED_operator_posemode(C));
}

void POSE_OT_select_linked_pick(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Select Connected";
  ot->idname = "POSE_OT_select_linked_pick";
  ot->description =
      "Select bones linked by connected parent/child relationships under the mouse cursor";

  /* callbacks */
  /* leave 'exec' unset */
  ot->invoke = pose_select_connected_invoke;
  ot->poll = pose_select_linked_pick_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* props */
  rna::StructBuilder srna = ot->srna;
  srna.add_bool("extend")
      .label("Extend")
      .description("Extend selection instead of deselecting everything first")
      .skip_save();
}

static wmOperatorStatus pose_select_linked_exec(bContext *C, wmOperator * /*op*/)
{
  bPoseChannel *curBone, *next = nullptr;

  CTX_DATA_BEGIN_WITH_ID (C, bPoseChannel *, pchan, visible_pose_bones, Object *, ob) {
    if ((pchan->flag & POSE_SELECTED) == 0) {
      continue;
    }

    bArmature *arm = id_cast<bArmature *>(ob->data);

    /* Select parents */
    for (curBone = pchan; curBone; curBone = next) {
      if (animrig::bone_is_selectable(arm, curBone)) {
        animrig::bone_select(curBone);

        if (curBone->bone_get(*ob)->flag & BONE_CONNECTED) {
          next = curBone->parent;
        }
        else {
          next = nullptr;
        }
      }
      else {
        next = nullptr;
      }
    }

    /* Select children */
    selectconnected_posebonechildren(*ob, *pchan, false);
    ED_pose_bone_select_tag_update(ob);
  }
  CTX_DATA_END;

  ED_outliner_select_sync_from_pose_bone_tag(C);

  return OPERATOR_FINISHED;
}

void POSE_OT_select_linked(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Select Connected";
  ot->idname = "POSE_OT_select_linked";
  ot->description =
      "Select all bones linked by connected parent/child relationships from the current selection";

  /* callbacks */
  ot->exec = pose_select_linked_exec;
  ot->poll = ED_operator_posemode;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/* -------------------------------------- */

static wmOperatorStatus pose_de_select_all_exec(bContext *C, wmOperator *op)
{
  int action = RNA_enum_get(op->ptr, "action");

  Scene *scene = CTX_data_scene(C);
  int multipaint = scene->toolsettings->multipaint;

  if (action == SEL_TOGGLE) {
    action = CTX_DATA_COUNT(C, selected_pose_bones) ? SEL_DESELECT : SEL_SELECT;
  }

  Object *ob_prev = nullptr;

  /* Set the flags. */
  CTX_DATA_BEGIN_WITH_ID (C, bPoseChannel *, pchan, visible_pose_bones, Object *, ob) {
    bArmature *arm = id_cast<bArmature *>(ob->data);
    Bone *bone = pchan->bone_get(*ob);
    pose_do_bone_select({pchan, bone}, action);

    if (ob_prev != ob) {
      /* Weight-paint or mask modifiers need depsgraph updates. */
      if (multipaint || (arm->flag & ARM_HAS_VIZ_DEPS)) {
        DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
      }
      /* need to tag armature for cow updates, or else selection doesn't update */
      DEG_id_tag_update(&arm->id, ID_RECALC_SYNC_TO_EVAL);
      ob_prev = ob;
    }
  }
  CTX_DATA_END;

  ED_outliner_select_sync_from_pose_bone_tag(C);

  WM_event_add_notifier(C, NC_OBJECT | ND_BONE_SELECT, nullptr);

  return OPERATOR_FINISHED;
}

void POSE_OT_select_all(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "(De)select All";
  ot->idname = "POSE_OT_select_all";
  ot->description = "Toggle selection status of all bones";

  /* API callbacks. */
  ot->exec = pose_de_select_all_exec;
  ot->poll = ED_operator_posemode;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  WM_operator_properties_select_all(ot);
}

/* -------------------------------------- */

static wmOperatorStatus pose_select_parent_exec(bContext *C, wmOperator * /*op*/)
{
  Object *ob = BKE_object_pose_armature_get(CTX_data_active_object(C));
  bArmature *arm = id_cast<bArmature *>(ob->data);
  bPoseChannel *pchan, *parent;

  /* Determine if there is an active bone */
  pchan = CTX_data_active_pose_bone(C);
  if (pchan) {
    parent = pchan->parent;
    if (!parent || (parent->drawflag & PCHAN_DRAW_HIDDEN)) {
      return OPERATOR_CANCELLED;
    }

    Bone *bone = pchan->bone_get(*ob);
    if (!(bone->flag & BONE_UNSELECTABLE)) {
      animrig::bone_select(parent);
      arm->act_bone = bone;
    }
    else {
      return OPERATOR_CANCELLED;
    }
  }
  else {
    return OPERATOR_CANCELLED;
  }

  ED_outliner_select_sync_from_pose_bone_tag(C);

  ED_pose_bone_select_tag_update(ob);
  return OPERATOR_FINISHED;
}

void POSE_OT_select_parent(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Select Parent Bone";
  ot->idname = "POSE_OT_select_parent";
  ot->description = "Select bones that are parents of the currently selected bones";

  /* API callbacks. */
  ot->exec = pose_select_parent_exec;
  ot->poll = ED_operator_posemode;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/* -------------------------------------- */
static bool is_constraint_target_selected(const bConstraintTarget &ct,
                                          const Set<bPoseChannel *> &selected_bones)
{
  if (!ct.tar || ct.subtarget[0] == '\0') {
    return false;
  }

  bPoseChannel *target_pchan = BKE_pose_channel_find_name(ct.tar->pose, ct.subtarget);

  return target_pchan && selected_bones.contains(target_pchan);
}

static wmOperatorStatus pose_select_constrained_by_selection_exec(bContext *C, wmOperator * /*op*/)
{
  bool found = false;

  const Main *bmain = CTX_data_main(C);
  const Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);

  Vector<Object *> objects = BKE_object_pose_array_get_unique(
      *bmain, scene, view_layer, CTX_wm_view3d(C));

  Set<bPoseChannel *> selected_bones;

  for (Object *ob : objects) {
    Set<bPoseChannel *> selected_pose_bones = get_selected_pose_bones(*ob);
    for (bPoseChannel *pchan : selected_pose_bones) {
      selected_bones.add(pchan);
    }
  }

  /* Loop through all the bone constraints looking for a match. */
  for (Object *pose_object : objects) {
    bool matched = false;
    bArmature *arm = id_cast<bArmature *>(pose_object->data);
    BLI_assert(arm);

    ED_pose_deselect_all(pose_object, SEL_DESELECT, false);

    for (bPoseChannel &pchan : pose_object->pose->chanbase) {
      if (!animrig::bone_is_selectable(arm, &pchan)) {
        continue;
      }

      for (bConstraint &con : pchan.constraints) {
        ListBaseT<bConstraintTarget> targets = {nullptr, nullptr};

        if (!BKE_constraint_targets_get(&con, &targets)) {
          continue;
        }

        for (bConstraintTarget &ct : targets) {
          if (is_constraint_target_selected(ct, selected_bones)) {
            animrig::bone_select(&pchan);
            found = true;
            matched = true;
            break;
          }
        }
        BKE_constraint_targets_flush(&con, &targets, true);
      }
    }
    if (matched) {
      ED_pose_bone_select_tag_update(pose_object);
    }
  }

  if (!found) {
    return OPERATOR_CANCELLED;
  }

  ED_outliner_select_sync_from_pose_bone_tag(C);

  return OPERATOR_FINISHED;
}

void POSE_OT_select_constrained_by_selection(wmOperatorType *ot)
{
  ot->name = "Select Constraint Owners";
  ot->idname = "POSE_OT_select_constrained_by_selection";
  ot->description = "Select owners of constraints that target the currently selected bones";

  ot->exec = pose_select_constrained_by_selection_exec;
  ot->poll = ED_operator_posemode;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/* -------------------------------------- */

static wmOperatorStatus pose_select_constraint_target_exec(bContext *C, wmOperator * /*op*/)
{
  bool found = false;

  CTX_DATA_BEGIN (C, bPoseChannel *, pchan, visible_pose_bones) {
    if (pchan->flag & POSE_SELECTED) {
      for (bConstraint &con : pchan->constraints) {
        ListBaseT<bConstraintTarget> targets = {nullptr, nullptr};
        if (BKE_constraint_targets_get(&con, &targets)) {
          for (bConstraintTarget &ct : targets) {
            Object *ob = ct.tar;

            /* Any armature that is also in pose mode should be selected. */
            if ((ct.subtarget[0] != '\0') && (ob != nullptr) && (ob->type == OB_ARMATURE) &&
                (ob->mode == OB_MODE_POSE))
            {
              bPoseChannel *pchanc = BKE_pose_channel_find_name(ob->pose, ct.subtarget);
              if ((pchanc) && !(pchanc->bone_get(*ob)->flag & BONE_UNSELECTABLE)) {
                animrig::bone_select(pchanc);
                ED_pose_bone_select_tag_update(ob);
                found = true;
              }
            }
          }

          BKE_constraint_targets_flush(&con, &targets, true);
        }
      }
    }
  }
  CTX_DATA_END;

  if (!found) {
    return OPERATOR_CANCELLED;
  }

  ED_outliner_select_sync_from_pose_bone_tag(C);

  return OPERATOR_FINISHED;
}

void POSE_OT_select_constraint_target(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Select Constraint Target";
  ot->idname = "POSE_OT_select_constraint_target";
  ot->description = "Select bones used as targets by the currently selected bones";

  /* API callbacks. */
  ot->exec = pose_select_constraint_target_exec;
  ot->poll = ED_operator_posemode;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/* -------------------------------------- */

enum class BoneScale { NON_UNIT = 0, NON_UNIFORM = 1 };

static wmOperatorStatus pose_select_scaled_exec(bContext *C, wmOperator *op)
{
  const Main *bmain = CTX_data_main(C);
  const Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  Vector<Object *> objects = BKE_object_pose_array_get_unique(
      *bmain, scene, view_layer, CTX_wm_view3d(C));

  const BoneScale scale_mode = RNA_enum_get<BoneScale>(op->ptr, "scale");

  for (Object *pose_object : objects) {
    bArmature *arm = id_cast<bArmature *>(pose_object->data);
    BLI_assert(arm);

    ED_pose_deselect_all(pose_object, SEL_DESELECT, false);

    for (bPoseChannel &pchan : pose_object->pose->chanbase) {
      Bone *bone = pchan.bone_get(*pose_object);
      if (!animrig::bone_is_selectable(arm, &pchan)) {
        continue;
      }
      const float epsilon = 1.0e-4f; /* Accounts for any rounding errors when the bones
                                      * are just slightly rotated (and not scaled).*/
      const float4x4 pbone_mat = float4x4(pchan.pose_mat);
      const float3 axis_scale = math::to_scale(pbone_mat);
      bool select = false;

      switch (scale_mode) {
        case BoneScale::NON_UNIT: {
          select = (fabsf(axis_scale.x - 1.0f) > epsilon) ||
                   (fabsf(axis_scale.y - 1.0f) > epsilon) ||
                   (fabsf(axis_scale.z - 1.0f) > epsilon);
          break;
        }

        case BoneScale::NON_UNIFORM: {
          select = (fabsf(axis_scale.x - axis_scale.y) > epsilon) ||
                   (fabsf(axis_scale.x - axis_scale.z) > epsilon) ||
                   (fabsf(axis_scale.y - axis_scale.z) > epsilon);
          break;
        }
      }

      if (select) {
        pose_do_bone_select({&pchan, bone}, SEL_SELECT);
      }
    }
    ED_pose_bone_select_tag_update(pose_object);
  }

  return OPERATOR_FINISHED;
}

void POSE_OT_select_scaled(wmOperatorType *ot)
{
  ot->name = "Select Scaled Bones";
  ot->idname = "POSE_OT_select_scaled";
  ot->description = "Select bones that have non-uniform or non-unit scale";

  ot->exec = pose_select_scaled_exec;
  ot->poll = ED_operator_posemode;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  static const EnumPropertyItem deform_items[] = {
      {int(BoneScale::NON_UNIFORM),
       "NON_UNIFORM",
       0,
       "Non-Uniform",
       "Select bones that have non-uniform scale on their final matrix.\n"
       "(Includes scale from parenting, constraints, and drivers)"},
      {int(BoneScale::NON_UNIT),
       "NON_UNIT",
       0,
       "Non-Unit",
       "Select bones that have non-unit scale on their final matrix.\n"
       "(Includes scale from parenting, constraints, and drivers)"},
      {0, nullptr, 0, nullptr, nullptr}};

  rna::StructBuilder srna = ot->srna;
  srna.add_enum("scale")
      .label("Scale")
      .items(deform_items)
      .default_value(int(BoneScale::NON_UNIFORM));
}

/** \} */
/* -------------------------------------------------------------------- */
/** \name Select Deform Operator
 * \{ */

enum class BoneDeform { DEFORM = 0, NO_DEFORM = 1 };

static wmOperatorStatus armature_select_deform_exec(bContext *C, wmOperator *op)
{
  const Main *bmain = CTX_data_main(C);
  const Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  Vector<Object *> objects = BKE_object_pose_array_get_unique(
      *bmain, scene, view_layer, CTX_wm_view3d(C));

  const BoneDeform mode = RNA_enum_get<BoneDeform>(op->ptr, "mode");

  for (Object *pose_object : objects) {
    bArmature *arm = id_cast<bArmature *>(pose_object->data);
    BLI_assert(arm);

    ED_pose_deselect_all(pose_object, SEL_DESELECT, false);

    for (bPoseChannel &pchan : pose_object->pose->chanbase) {
      Bone *bone = pchan.bone_get(*pose_object);
      if (!bone) {
        continue;
      }

      if (!animrig::bone_is_selectable(arm, &pchan)) {
        continue;
      }

      const bool is_deform = !(bone->flag & BONE_NO_DEFORM);
      const bool select = is_deform == (mode == BoneDeform::DEFORM);
      if (select) {
        pose_do_bone_select({&pchan, bone}, SEL_SELECT);
      }
    }
    ED_pose_bone_select_tag_update(pose_object);
  }

  return OPERATOR_FINISHED;
}

void POSE_OT_select_deform(wmOperatorType *ot)
{
  ot->name = "Select Deform Bones";
  ot->idname = "POSE_OT_select_deform";
  ot->description = "Select bones the have the deform option enabled (or disabled)";

  ot->exec = armature_select_deform_exec;
  ot->poll = ED_operator_posemode;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  static const EnumPropertyItem deform_items[] = {
      {int(BoneDeform::DEFORM),
       "DEFORM",
       0,
       "Enabled",
       "Select bones that have the 'deform' option enabled"},
      {int(BoneDeform::NO_DEFORM),
       "NO_DEFORM",
       0,
       "Disabled",
       "Select bones that have the 'deform' option disabled"},
      {0, nullptr, 0, nullptr, nullptr}};

  rna::StructBuilder srna = ot->srna;
  srna.add_enum("mode").label("Deform").items(deform_items).default_value(int(BoneDeform::DEFORM));
}

/* -------------------------------------- */

/* No need to convert to multi-objects. Just like we keep the non-active bones
 * selected we then keep the non-active objects untouched (selected/unselected). */
static wmOperatorStatus pose_select_hierarchy_exec(bContext *C, wmOperator *op)
{
  const int direction = RNA_enum_get(op->ptr, "direction");
  const bool extend = RNA_boolean_get(op->ptr, "extend");
  bool changed = false;

  if (direction == BONE_SELECT_PARENT) {
    changed = pose_select_parents(C, extend, /* stop_at_root= */ true, /* modify_active= */ true);
  }
  else { /* direction == BONE_SELECT_CHILD */
    changed = pose_select_children(C,
                                   /* all= */ false,
                                   extend,
                                   /* stop_at_leaf= */ true,
                                   /* modify_active= */ true);
  }

  if (changed == false) {
    return OPERATOR_CANCELLED;
  }

  ED_outliner_select_sync_from_pose_bone_tag(C);

  return OPERATOR_FINISHED;
}

void POSE_OT_select_hierarchy(wmOperatorType *ot)
{
  static const EnumPropertyItem direction_items[] = {
      {BONE_SELECT_PARENT, "PARENT", 0, "Select Parent", ""},
      {BONE_SELECT_CHILD, "CHILD", 0, "Select Child", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* identifiers */
  ot->name = "Select Hierarchy";
  ot->idname = "POSE_OT_select_hierarchy";
  ot->description = "Select immediate parent/children of selected bones";

  /* API callbacks. */
  ot->exec = pose_select_hierarchy_exec;
  ot->poll = ED_operator_posemode;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* props */
  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_enum("direction")
                 .label("Direction")
                 .items(direction_items)
                 .default_value(BONE_SELECT_PARENT);
  srna.add_bool("extend").label("Extend").description("Extend the selection");
}

/* -------------------------------------- */

/* Modes for the `select_grouped` operator. */
enum class SelectRelatedMode {
  SAME_COLLECTION = 0,
  SAME_COLOR,
  SAME_KEYINGSET,
  CHILDREN,
  IMMEDIATE_CHILDREN,
  PARENT,
  SIBLINGS,
};

static bool pose_select_same_color(bContext *C, const bool extend)
{
  /* Get a set of all the colors of the selected bones. */
  Set<animrig::BoneColor> used_colors;
  Set<Object *> updated_objects;
  bool changed_any_selection = false;

  /* Old approach that we may want to reinstate behind some option at some point. This will match
   * against the colors of all selected bones, instead of just the active one. It also explains why
   * there is a set of colors to begin with.
   *
   * CTX_DATA_BEGIN (C, bPoseChannel *, pchan, selected_pose_bones) {
   *   auto color = animrig::ANIM_bonecolor_posebone_get(pchan);
   *   used_colors.add(color);
   * }
   * CTX_DATA_END;
   */
  if (!extend) {
    CTX_DATA_BEGIN_WITH_ID (C, bPoseChannel *, pchan, selected_pose_bones, Object *, ob) {
      animrig::bone_deselect(pchan);
      updated_objects.add(ob);
      changed_any_selection = true;
    }
    CTX_DATA_END;
  }

  /* Use the color of the active pose bone. */
  PointerRNA active_pose_bone_ptr = CTX_data_active_pose_bone_ptr(C);
  Object *pose_ob = id_cast<Object *>(active_pose_bone_ptr.owner_id);
  bPoseChannel *active_pose_bone = active_pose_bone_ptr.data_as<bPoseChannel>();
  Bone *active_bone = active_pose_bone->bone_get(*pose_ob);
  auto color = animrig::ANIM_bonecolor_posebone_get({active_pose_bone, active_bone});
  used_colors.add(color);

  /* Select all visible bones that have the same color. */
  CTX_DATA_BEGIN_WITH_ID (C, bPoseChannel *, pchan, visible_pose_bones, Object *, ob) {
    Bone *bone = pchan->bone_get(*ob);
    if ((bone->flag & BONE_UNSELECTABLE) && (pchan->flag & POSE_SELECTED)) {
      /* Skip bones that are unselectable or already selected. */
      continue;
    }

    auto color = animrig::ANIM_bonecolor_posebone_get({pchan, bone});
    if (!used_colors.contains(color)) {
      continue;
    }

    animrig::bone_select(pchan);
    changed_any_selection = true;
    updated_objects.add(ob);
  }
  CTX_DATA_END;

  if (!changed_any_selection) {
    return false;
  }

  for (Object *ob : updated_objects) {
    ED_pose_bone_select_tag_update(ob);
  }
  return true;
}

static bool pose_select_same_collection(bContext *C, const bool extend)
{
  bool changed_any_selection = false;
  Set<Object *> updated_objects;

  /* Refuse to do anything if there is no active pose bone. */
  PointerRNA active_pchan_ptr = CTX_data_active_pose_bone_ptr(C);
  bPoseChannel *active_pchan = active_pchan_ptr.data_as<bPoseChannel>();
  if (!active_pchan) {
    return false;
  }

  if (!extend) {
    /* Deselect all the bones. */
    CTX_DATA_BEGIN_WITH_ID (C, bPoseChannel *, pchan, selected_pose_bones, Object *, ob) {
      animrig::bone_deselect(pchan);
      updated_objects.add(ob);
      changed_any_selection = true;
    }
    CTX_DATA_END;
  }

  /* Build a set of bone collection names, to allow cross-Armature selection. */
  Object *obpose = id_cast<Object *>(active_pchan_ptr.owner_id);
  Bone *active_bone = active_pchan->bone_get(*obpose);
  BLI_assert(active_bone);

  Set<std::string> collection_names;
  for (BoneCollectionReference &bcoll_ref : active_bone->runtime.collections) {
    collection_names.add(bcoll_ref.bcoll->name);
  }

  /* Select all bones that match any of the collection names. */
  CTX_DATA_BEGIN_WITH_ID (C, bPoseChannel *, pchan, visible_pose_bones, Object *, ob) {
    Bone *bone = pchan->bone_get(*ob);
    if ((pchan->flag & POSE_SELECTED) && bone->flag & BONE_UNSELECTABLE) {
      continue;
    }

    for (BoneCollectionReference &bcoll_ref : bone->runtime.collections) {
      if (!collection_names.contains(bcoll_ref.bcoll->name)) {
        continue;
      }

      animrig::bone_select(pchan);
      changed_any_selection = true;
      updated_objects.add(ob);
    }
  }
  CTX_DATA_END;

  for (Object *ob : updated_objects) {
    ED_pose_bone_select_tag_update(ob);
  }

  return changed_any_selection;
}

static bool pose_select_siblings(bContext *C, const bool extend)
{
  const Main *bmain = CTX_data_main(C);
  Vector<Object *> objects = BKE_object_pose_array_get_unique(
      *bmain, CTX_data_scene(C), CTX_data_view_layer(C), CTX_wm_view3d(C));

  bool changed_any_selection = false;
  for (Object *pose_object : objects) {
    bArmature *arm = id_cast<bArmature *>(pose_object->data);
    BLI_assert(arm);
    Set<bPoseChannel *> parents_of_selected;
    for (bPoseChannel &pchan : pose_object->pose->chanbase) {
      if (animrig::bone_is_selected(arm, {&pchan, pchan.bone_get(*pose_object)})) {
        parents_of_selected.add(pchan.parent);
      }
    }
    if (!extend) {
      deselect_pose_bones(parents_of_selected);
    }
    for (bPoseChannel &pchan : pose_object->pose->chanbase) {
      Bone *bone = pchan.bone_get(*pose_object);
      const bke::PChanBone pchanbone{&pchan, bone};

      if (!animrig::bone_is_selectable(arm, pchanbone)) {
        continue;
      }
      if (!pchan.parent || !parents_of_selected.contains(pchan.parent)) {
        continue;
      }
      /* Checking if the bone is already selected so `changed_any_selection` stays true to its
       * word. */
      if (!animrig::bone_is_selected(arm, pchanbone)) {
        pose_do_bone_select(pchanbone, SEL_SELECT);
        changed_any_selection = true;
      }
    }
    ED_pose_bone_select_tag_update(pose_object);
  }
  return changed_any_selection;
}

static bool pose_select_same_keyingset(bContext *C, ReportList *reports, bool extend)
{
  using namespace blender::animrig;
  const Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  bool changed_multi = false;
  KeyingSet *ks = scene_get_active_keyingset(CTX_data_scene(C));

  /* sanity checks: validate Keying Set and object */
  if (ks == nullptr) {
    BKE_report(reports, RPT_ERROR, "No active Keying Set to use");
    return false;
  }
  if (validate_keyingset(C, nullptr, ks) != ModifyKeyReturn::SUCCESS) {
    if (ks->paths.first_ == nullptr) {
      if ((ks->flag & KEYINGSET_ABSOLUTE) == 0) {
        BKE_report(reports,
                   RPT_ERROR,
                   "Use another Keying Set, as the active one depends on the currently "
                   "selected items or cannot find any targets due to unsuitable context");
      }
      else {
        BKE_report(reports, RPT_ERROR, "Keying Set does not contain any paths");
      }
    }
    return false;
  }

  /* if not extending selection, deselect all selected first */
  if (extend == false) {
    CTX_DATA_BEGIN_WITH_ID (C, bPoseChannel *, pchan, visible_pose_bones, Object *, pose_ob) {
      if ((pchan->bone_get(*pose_ob)->flag & BONE_UNSELECTABLE) == 0) {
        animrig::bone_deselect(pchan);
      }
    }
    CTX_DATA_END;
  }

  Vector<Object *> objects = BKE_object_pose_array_get_unique(
      *bmain, scene, view_layer, CTX_wm_view3d(C));

  for (const int ob_index : objects.index_range()) {
    Object *ob = BKE_object_pose_armature_get(objects[ob_index]);
    bArmature *arm = id_cast<bArmature *>((ob) ? ob->data : nullptr);
    bPose *pose = (ob) ? ob->pose : nullptr;
    bool changed = false;

    /* Sanity checks. */
    if (ELEM(nullptr, ob, pose, arm)) {
      continue;
    }

    /* iterate over elements in the Keying Set, setting selection depending on whether
     * that bone is visible or not...
     */
    for (KS_Path &ksp : ks->paths) {
      /* only items related to this object will be relevant */
      if ((ksp.id == &ob->id) && (ksp.rna_path != nullptr)) {
        bPoseChannel *pchan = nullptr;
        char boneName[sizeof(pchan->name)];
        if (!BLI_str_quoted_substr(ksp.rna_path, "bones[", boneName)) {
          continue;
        }
        pchan = BKE_pose_channel_find_name(pose, boneName);

        if (pchan) {
          /* select if bone is visible and can be affected */
          if (animrig::bone_is_selectable(arm, pchan)) {
            animrig::bone_select(pchan);
            changed = true;
          }
        }
      }
    }

    if (changed || !extend) {
      ED_pose_bone_select_tag_update(ob);
      changed_multi = true;
    }
  }

  return changed_multi;
}

static wmOperatorStatus pose_select_grouped_exec(bContext *C, wmOperator *op)
{
  Object *ob = BKE_object_pose_armature_get(CTX_data_active_object(C));
  const SelectRelatedMode mode = RNA_enum_get<SelectRelatedMode>(op->ptr, "type");
  const bool extend = RNA_boolean_get(op->ptr, "extend");
  bool changed = false;

  /* sanity check */
  if (ob->pose == nullptr) {
    return OPERATOR_CANCELLED;
  }

  /* selection types */
  switch (mode) {
    case SelectRelatedMode::SAME_COLLECTION:
      changed = pose_select_same_collection(C, extend);
      break;

    case SelectRelatedMode::SAME_COLOR:
      changed = pose_select_same_color(C, extend);
      break;

    case SelectRelatedMode::SAME_KEYINGSET:
      changed = pose_select_same_keyingset(C, op->reports, extend);
      break;

    case SelectRelatedMode::CHILDREN:
      changed = pose_select_children(
          C, /* all= */ true, extend, /* stop_at_leaf= */ false, /* modify_active= */ false);
      break;

    case SelectRelatedMode::IMMEDIATE_CHILDREN:
      changed = pose_select_children(
          C, /* all= */ false, extend, /* stop_at_leaf= */ false, /* modify_active= */ false);
      break;

    case SelectRelatedMode::PARENT:
      changed = pose_select_parents(
          C, extend, /* stop_at_root= */ false, /* modify_active= */ false);
      break;

    case SelectRelatedMode::SIBLINGS:
      changed = pose_select_siblings(C, extend);
      break;

    default:
      printf("pose_select_grouped() - Unknown selection type %d\n", int(mode));
      break;
  }

  /* report done status */
  if (changed) {
    ED_outliner_select_sync_from_pose_bone_tag(C);

    return OPERATOR_FINISHED;
  }
  return OPERATOR_CANCELLED;
}

void POSE_OT_select_grouped(wmOperatorType *ot)
{
  static const EnumPropertyItem prop_select_grouped_types[] = {
      {int(SelectRelatedMode::SAME_COLLECTION),
       "COLLECTION",
       0,
       "Collection",
       "Same collections as the active bone"},
      {int(SelectRelatedMode::SAME_COLOR), "COLOR", 0, "Color", "Same color as the active bone"},
      {int(SelectRelatedMode::SAME_KEYINGSET),
       "KEYINGSET",
       0,
       "Keying Set",
       "All bones affected by active Keying Set"},
      {int(SelectRelatedMode::CHILDREN),
       "CHILDREN",
       0,
       "Children",
       "Select all children of currently selected bones"},
      {int(SelectRelatedMode::IMMEDIATE_CHILDREN),
       "CHILDREN_IMMEDIATE",
       0,
       "Immediate Children",
       "Select direct children of currently selected bones"},
      {int(SelectRelatedMode::PARENT),
       "PARENT",
       0,
       "Parents",
       "Select the parents of currently selected bones"},
      {int(SelectRelatedMode::SIBLINGS),
       "SIBLINGS",
       0,
       "Siblings",
       "Select all bones that have the same parent as currently selected bones"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* identifiers */
  ot->name = "Select Grouped";
  ot->description = "Select all visible bones grouped by similar properties";
  ot->idname = "POSE_OT_select_grouped";

  /* API callbacks. */
  ot->invoke = WM_menu_invoke;
  ot->exec = pose_select_grouped_exec;
  ot->poll = ED_operator_posemode; /* TODO: expand to support edit mode as well. */

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* properties */
  rna::StructBuilder srna = ot->srna;
  srna.add_bool("extend").label("Extend").description(
      "Extend selection instead of deselecting everything first");
  ot->prop = srna.add_enum("type").label("Type").items(prop_select_grouped_types);
}

/* -------------------------------------- */

/* Add the given selection flags to the bone flags. */
static void bone_selection_flags_add(bPoseChannel *pchan, const ePchan_Flag new_selection_flags)
{
  pchan->flag |= (new_selection_flags & POSE_SELECTED_ALL);
}

/* Set the bone flags to the given selection flags. */
static void bone_selection_flags_set(bPoseChannel *pchan, const ePchan_Flag new_selection_flags)
{
  pchan->flag &= ~(POSE_SELECTED_ALL);
  pchan->flag |= (new_selection_flags & POSE_SELECTED_ALL);
}

/**
 * \note clone of #armature_select_mirror_exec keep in sync
 */
static wmOperatorStatus pose_select_mirror_exec(bContext *C, wmOperator *op)
{
  const Main *bmain = CTX_data_main(C);
  const Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  Object *ob_active = CTX_data_active_object(C);

  const bool is_weight_paint = (ob_active->mode & OB_MODE_WEIGHT_PAINT) != 0;
  const bool active_only = RNA_boolean_get(op->ptr, "only_active");
  const bool extend = RNA_boolean_get(op->ptr, "extend");

  const auto set_bone_selection_flags = extend ? bone_selection_flags_add :
                                                 bone_selection_flags_set;

  Vector<Object *> objects = BKE_object_pose_array_get_unique(
      *bmain, scene, view_layer, CTX_wm_view3d(C));
  for (Object *ob : objects) {
    bArmature *arm = id_cast<bArmature *>(ob->data);
    Bone *mirror_bone_act = nullptr;

    /* Remember the pre-mirroring selection flags of the bones. */
    Map<bPoseChannel *, ePchan_Flag> old_selection_flags;
    for (bPoseChannel &pchan : ob->pose->chanbase) {
      /* Treat invisible bones as deselected. */
      const int selection_flags = animrig::bone_is_visible(arm, {&pchan, pchan.bone_get(*ob)}) ?
                                      (pchan.flag & POSE_SELECTED_ALL) :
                                      0;
      old_selection_flags.add_new(&pchan, ePchan_Flag(selection_flags));
    }

    for (bPoseChannel &pchan : ob->pose->chanbase) {
      if (!animrig::bone_is_selectable(arm, &pchan)) {
        continue;
      }

      bPoseChannel *pchan_mirror = BKE_pose_channel_get_mirrored(ob->pose, pchan.name);
      if (!pchan_mirror) {
        /* If a bone cannot be mirrored, keep its flags as-is. This makes it possible to select
         * the spine and an arm, and still flip the selection to the other arm (without losing
         * the selection on the spine). */
        continue;
      }

      Bone *pchan_bone = pchan.bone_get(*ob);
      Bone *mirror_bone = pchan_mirror->bone_get(*ob);
      if (pchan_bone == arm->act_bone) {
        mirror_bone_act = mirror_bone;
      }

      /* If active-only, don't touch unrelated bones. */
      if (active_only && !ELEM(arm->act_bone, pchan_bone, mirror_bone)) {
        continue;
      }

      const ePchan_Flag selection_flags_mirror = old_selection_flags.lookup(pchan_mirror);
      set_bone_selection_flags(&pchan, selection_flags_mirror);
    }

    if (mirror_bone_act) {
      arm->act_bone = mirror_bone_act;

      /* In weight-paint we select the associated vertex group too. */
      if (is_weight_paint) {
        ed::object::vgroup_select_by_name(ob_active, mirror_bone_act->name);
        DEG_id_tag_update(&ob_active->id, ID_RECALC_GEOMETRY);
      }
    }

    WM_event_add_notifier(C, NC_OBJECT | ND_BONE_SELECT, ob);

    /* Need to tag armature for cow updates, or else selection doesn't update. */
    DEG_id_tag_update(&arm->id, ID_RECALC_SYNC_TO_EVAL);
  }

  ED_outliner_select_sync_from_pose_bone_tag(C);

  return OPERATOR_FINISHED;
}

void POSE_OT_select_mirror(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Select Mirror";
  ot->idname = "POSE_OT_select_mirror";
  ot->description = "Mirror the bone selection";

  /* API callbacks. */
  ot->exec = pose_select_mirror_exec;
  ot->poll = ED_operator_posemode;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* properties */
  rna::StructBuilder srna = ot->srna;
  srna.add_bool("only_active").label("Active Only").description("Only operate on the active bone");
  srna.add_bool("extend").label("Extend").description("Extend the selection");
}

}  // namespace blender
