/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "BLI_math_constants.hh"
#include "BLI_string_utf8_symbols.hh"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh"

#include "DNA_armature_types.h"

#include "ED_anim_api.hh"

#include "WM_api.hh"
#include "WM_types.hh"

namespace blender {

/* Bone Collection Color Sets */
const EnumPropertyItem rna_enum_color_palettes_items[] = {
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
};
#ifdef RNA_RUNTIME
constexpr int COLOR_SETS_MAX_THEMED_INDEX = 20;
#endif

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "BLI_math_vector_c.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

#  include "BKE_action.hh"
#  include "BKE_context.hh"
#  include "BKE_global.hh"
#  include "BKE_idprop.hh"
#  include "BKE_lib_id.hh"
#  include "BKE_main.hh"
#  include "BKE_report.hh"

#  include "BKE_armature.hh"
#  include "ED_armature.hh"

#  include "ANIM_bone_collections.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  ifndef NDEBUG
#    include "ANIM_armature_iter.hh"
#  endif

namespace blender {

static void rna_Armature_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  DEG_id_tag_update(id, ID_RECALC_SYNC_TO_EVAL);
}

static void rna_Armature_update_data(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  DEG_id_tag_update(id, 0);
  WM_main_add_notifier(NC_GEOM | ND_DATA, id);
  // WM_main_add_notifier(NC_OBJECT|ND_POSE, nullptr);
}

static void rna_Armature_dependency_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  DEG_relations_tag_update(bmain);

  DEG_id_tag_update(id, 0);
  WM_main_add_notifier(NC_GEOM | ND_DATA, id);
}

static void rna_Armature_act_bone_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  bArmature *arm = static_cast<bArmature *>(ptr->data);

  if (!value) {
    arm->act_bone = nullptr;
  }
  else {
    if (value.owner_id != &arm->id) {
      Object *ob = id_cast<Object *>(value.owner_id);

      if (GS(ob->id.name) != ID_OB || (ob->data != id_cast<const ID *>(arm))) {
        printf("ERROR: armature set active bone - new active does not come from this armature\n");
        return;
      }
    }

    arm->act_bone = static_cast<Bone *>(value.data);
    arm->act_bone->flag |= BONE_SELECTED;
  }
}

static void rna_Armature_act_edit_bone_set(PointerRNA *ptr,
                                           PointerRNA value,
                                           ReportList * /*reports*/)
{
  bArmature *arm = static_cast<bArmature *>(ptr->data);

  if (!value) {
    arm->act_edbone = nullptr;
  }
  else {
    if (value.owner_id != &arm->id) {
      /* raise an error! */
    }
    else {
      arm->act_edbone = static_cast<EditBone *>(value.data);
      (static_cast<EditBone *>(arm->act_edbone))->flag |= BONE_SELECTED;
    }
  }
}

static EditBone *rna_Armature_edit_bone_new(bArmature *arm, ReportList *reports, const char *name)
{
  if (arm->edbo == nullptr) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Armature '%s' not in edit mode, cannot add an editbone",
                arm->id.name + 2);
    return nullptr;
  }
  return ED_armature_ebone_add(arm, name);
}

static void rna_Armature_edit_bone_remove(bArmature *arm,
                                          ReportList *reports,
                                          PointerRNA *ebone_ptr)
{
  EditBone *ebone = static_cast<EditBone *>(ebone_ptr->data);
  if (arm->edbo == nullptr) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Armature '%s' not in edit mode, cannot remove an editbone",
                arm->id.name + 2);
    return;
  }

  if (BLI_findindex(arm->edbo, ebone) == -1) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Armature '%s' does not contain bone '%s'",
                arm->id.name + 2,
                ebone->name);
    return;
  }

  ED_armature_ebone_remove(arm, ebone);
  ebone_ptr->invalidate();
}

static void rna_Armature_edit_bone_clear(bArmature *arm, ReportList *reports)
{
  if (arm->edbo == nullptr) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Armature '%s' not in edit mode, cannot clear editbone",
                arm->id.name + 2);
    return;
  }

  arm->act_edbone = nullptr;
  ED_armature_ebone_listbase_free(arm->edbo, true);

  DEG_id_tag_update(&arm->id, ID_RECALC_SYNC_TO_EVAL);
  WM_main_add_notifier(NC_GEOM | ND_DATA, &arm->id);
  WM_main_add_notifier(NC_SPACE | ND_SPACE_OUTLINER, nullptr);
}

static void rna_iterator_bone_collections_all_begin(CollectionPropertyIterator *iter,
                                                    PointerRNA *ptr)
{
  bArmature *arm = static_cast<bArmature *>(ptr->data);
  rna_iterator_array_begin(iter,
                           ptr,
                           arm->collection_array,
                           sizeof(BoneCollection *),
                           arm->collection_array_num,
                           false,
                           nullptr);
}
static int rna_iterator_bone_collections_all_length(PointerRNA *ptr)
{
  bArmature *arm = static_cast<bArmature *>(ptr->data);
  return arm->collection_array_num;
}

static void rna_iterator_bone_collections_roots_begin(CollectionPropertyIterator *iter,
                                                      PointerRNA *ptr)
{
  bArmature *arm = static_cast<bArmature *>(ptr->data);
  rna_iterator_array_begin(iter,
                           ptr,
                           arm->collection_array,
                           sizeof(BoneCollection *),
                           arm->collection_root_count,
                           false,
                           nullptr);
}
static int rna_iterator_bone_collections_roots_length(PointerRNA *ptr)
{
  bArmature *arm = static_cast<bArmature *>(ptr->data);
  return arm->collection_root_count;
}

static PointerRNA rna_BoneCollections_active_get(PointerRNA *ptr)
{
  bArmature *arm = static_cast<bArmature *>(ptr->data);
  BoneCollection *bcoll = arm->runtime->active_collection;
  /* Work around an issue in the RNA code generator. Or my (Sybren) understanding of it. In any
   * case, without this hand-written getter, the generated getter will actually use &bcoll instead
   * of bcoll, resulting in the wrong pointer value. */
  return RNA_pointer_create_with_parent(*ptr, RNA_BoneCollection, bcoll);
}
static void rna_BoneCollections_active_set(PointerRNA *ptr,
                                           PointerRNA value,
                                           struct ReportList * /*reports*/)
{
  bArmature *arm = static_cast<bArmature *>(ptr->data);
  BoneCollection *bcoll = static_cast<BoneCollection *>(value.data);
  ANIM_armature_bonecoll_active_set(arm, bcoll);
}

static void rna_iterator_bone_collection_children_begin(CollectionPropertyIterator *iter,
                                                        PointerRNA *ptr)
{
  bArmature *arm = id_cast<bArmature *>(ptr->owner_id);
  const BoneCollection *bcoll = static_cast<BoneCollection *>(ptr->data);
  rna_iterator_array_begin(iter,
                           ptr,
                           arm->collection_array + bcoll->child_index,
                           sizeof(BoneCollection *),
                           bcoll->child_count,
                           false,
                           nullptr);
}
static int rna_iterator_bone_collection_children_length(PointerRNA *ptr)
{
  const BoneCollection *bcoll = static_cast<BoneCollection *>(ptr->data);
  return bcoll->child_count;
}

static PointerRNA rna_BoneCollection_parent_get(PointerRNA *ptr)
{
  bArmature *arm = id_cast<bArmature *>(ptr->owner_id);
  const BoneCollection *bcoll = static_cast<BoneCollection *>(ptr->data);

  /* Note that this performs two scans of the array. This might look bad, but as
   * long as `Object.children` still loops in Python over all of
   * `bpy.data.objects`, this should also be acceptable. */
  using namespace animrig;
  const int bcoll_index = armature_bonecoll_find_index(arm, bcoll);
  const int parent_index = armature_bonecoll_find_parent_index(arm, bcoll_index);

  if (parent_index < 0) {
    return {};
  }

  BoneCollection *parent = arm->collection_array[parent_index];
  return RNA_pointer_create_discrete(&arm->id, RNA_BoneCollection, parent);
}

static void rna_BoneCollection_parent_set(PointerRNA *ptr,
                                          PointerRNA value,
                                          struct ReportList *reports)
{
  using namespace animrig;

  BoneCollection *self = static_cast<BoneCollection *>(ptr->data);
  BoneCollection *to_parent = static_cast<BoneCollection *>(value.data);

  bArmature *armature = id_cast<bArmature *>(ptr->owner_id);

  const int from_bcoll_index = armature_bonecoll_find_index(armature, self);
  const int from_parent_index = armature_bonecoll_find_parent_index(armature, from_bcoll_index);
  const int to_parent_index = armature_bonecoll_find_index(armature, to_parent);

  if (to_parent_index >= 0) {
    /* No need to check for parenthood cycles when the bone collection is turned into a root. */
    if (to_parent_index == from_bcoll_index ||
        armature_bonecoll_is_descendant_of(armature, from_bcoll_index, to_parent_index))
    {
      BKE_report(reports, RPT_ERROR, "Cannot make a bone collection a descendant of itself");
      return;
    }
  }

  armature_bonecoll_move_to_parent(
      armature, from_bcoll_index, -1, from_parent_index, to_parent_index);

  WM_main_add_notifier(NC_OBJECT | ND_BONE_COLLECTION, nullptr);
}

static int rna_BoneCollections_active_index_get(PointerRNA *ptr)
{
  bArmature *arm = static_cast<bArmature *>(ptr->data);
  return arm->runtime->active_collection_index;
}

static void rna_BoneCollections_active_index_set(PointerRNA *ptr, const int bone_collection_index)
{
  bArmature *arm = static_cast<bArmature *>(ptr->data);
  ANIM_armature_bonecoll_active_index_set(arm, bone_collection_index);

  WM_main_add_notifier(NC_OBJECT | ND_BONE_COLLECTION, ptr->data);
}

static void rna_BoneCollections_active_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  bArmature *arm = static_cast<bArmature *>(ptr->data);

  /* TODO: Figure out what this function actually is used for, as we may want to protect the first
   * collection (i.e. the default collection that should remain first). */
  *min = 0;
  *max = max_ii(0, arm->collection_array_num - 1);
}

static BoneCollection *rna_BoneCollections_new(bArmature *armature,
                                               ReportList *reports,
                                               const char *name,
                                               BoneCollection *parent)
{
  if (parent == nullptr) {
    BoneCollection *bcoll = ANIM_armature_bonecoll_new(armature, name);
    WM_main_add_notifier(NC_OBJECT | ND_BONE_COLLECTION, armature);
    return bcoll;
  }

  const int32_t parent_index = animrig::armature_bonecoll_find_index(armature, parent);
  if (parent_index < 0) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Bone collection '%s' not found in Armature '%s'",
                parent->name,
                armature->id.name + 2);
    return nullptr;
  }

  BoneCollection *bcoll = ANIM_armature_bonecoll_new(armature, name, parent_index);
  WM_main_add_notifier(NC_OBJECT | ND_BONE_COLLECTION, armature);
  return bcoll;
}

static void rna_BoneCollections_active_name_set(PointerRNA *ptr, const char *name)
{
  bArmature *arm = static_cast<bArmature *>(ptr->data);
  ANIM_armature_bonecoll_active_name_set(arm, name);
}

static void rna_BoneCollections_move(bArmature *arm, ReportList *reports, int from, int to)
{
  const int count = arm->collection_array_num;
  if (from < 0 || from >= count || to < 0 || to >= count ||
      (from != to && !ANIM_armature_bonecoll_move_to_index(arm, from, to)))
  {
    BKE_reportf(reports, RPT_ERROR, "Cannot move collection from index '%d' to '%d'", from, to);
  }

  WM_main_add_notifier(NC_OBJECT | ND_BONE_COLLECTION, &arm->id);
}

static void rna_BoneCollection_name_set(PointerRNA *ptr, const char *name)
{
  bArmature *arm = id_cast<bArmature *>(ptr->owner_id);
  BoneCollection *bcoll = static_cast<BoneCollection *>(ptr->data);

  ANIM_armature_bonecoll_name_set(*arm->id.owner_bmain_for_write(), arm, bcoll, name);
}

static void rna_BoneCollection_is_visible_set(PointerRNA *ptr, const bool is_visible)
{
  bArmature *arm = id_cast<bArmature *>(ptr->owner_id);
  BoneCollection *bcoll = static_cast<BoneCollection *>(ptr->data);

  ANIM_armature_bonecoll_is_visible_set(arm, bcoll, is_visible);
}

static bool rna_BoneCollection_is_visible_effectively_get(PointerRNA *ptr)
{
  const bArmature *arm = id_cast<bArmature *>(ptr->owner_id);
  const BoneCollection *bcoll = static_cast<BoneCollection *>(ptr->data);
  return ANIM_armature_bonecoll_is_visible_effectively(arm, bcoll);
}

static void rna_BoneCollection_is_solo_set(PointerRNA *ptr, const bool is_solo)
{
  bArmature *arm = id_cast<bArmature *>(ptr->owner_id);
  BoneCollection *bcoll = static_cast<BoneCollection *>(ptr->data);

  ANIM_armature_bonecoll_solo_set(arm, bcoll, is_solo);
}

static void rna_BoneCollection_is_expanded_set(PointerRNA *ptr, const bool is_expanded)
{
  BoneCollection *bcoll = static_cast<BoneCollection *>(ptr->data);
  ANIM_armature_bonecoll_is_expanded_set(bcoll, is_expanded);
}

static std::optional<std::string> rna_BoneCollection_path(const PointerRNA *ptr)
{
  const BoneCollection *bcoll = static_cast<const BoneCollection *>(ptr->data);
  char name_esc[sizeof(bcoll->name) * 2];
  BLI_str_escape(name_esc, bcoll->name);
  return fmt::format("collections_all[\"{}\"]", name_esc);
}

static IDProperty **rna_BoneCollection_idprops(PointerRNA *ptr)
{
  BoneCollection *bcoll = static_cast<BoneCollection *>(ptr->data);
  return &bcoll->prop;
}

static IDProperty **rna_BoneCollection_system_idprops(PointerRNA *ptr)
{
  BoneCollection *bcoll = static_cast<BoneCollection *>(ptr->data);
  return &bcoll->system_properties;
}

static void rna_BoneCollectionMemberships_clear(Bone *bone)
{
  ANIM_armature_bonecoll_unassign_all(bone);
  WM_main_add_notifier(NC_OBJECT | ND_BONE_COLLECTION, nullptr);
}

static bool rna_BoneCollection_is_editable_get(PointerRNA *ptr)
{
  bArmature *arm = reinterpret_cast<bArmature *>(ptr->owner_id);
  BoneCollection *bcoll = static_cast<BoneCollection *>(ptr->data);
  return ANIM_armature_bonecoll_is_editable(arm, bcoll);
}

static int rna_BoneCollection_index_get(PointerRNA *ptr)
{
  bArmature *arm = reinterpret_cast<bArmature *>(ptr->owner_id);
  BoneCollection *bcoll = static_cast<BoneCollection *>(ptr->data);
  return animrig::armature_bonecoll_find_index(arm, bcoll);
}

static int rna_BoneCollection_child_number_get(PointerRNA *ptr)
{
  bArmature *arm = reinterpret_cast<bArmature *>(ptr->owner_id);
  BoneCollection *bcoll = static_cast<BoneCollection *>(ptr->data);
  return animrig::armature_bonecoll_child_number_find(arm, bcoll);
}
static void rna_BoneCollection_child_number_set(PointerRNA *ptr, const int new_child_number)
{
  bArmature *arm = reinterpret_cast<bArmature *>(ptr->owner_id);
  BoneCollection *bcoll = static_cast<BoneCollection *>(ptr->data);
  animrig::armature_bonecoll_child_number_set(arm, bcoll, new_child_number);
  WM_main_add_notifier(NC_OBJECT | ND_BONE_COLLECTION, nullptr);
}

/* BoneCollection.bones iterator functions. */

static void rna_BoneCollection_bones_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  bArmature *arm = id_cast<bArmature *>(ptr->owner_id);
  if (arm->edbo) {
    iter->valid = false;
    BKE_reportf(nullptr, RPT_WARNING, "`Collection.bones` is not available in armature edit mode");
    return;
  }

  BoneCollection *bcoll = static_cast<BoneCollection *>(ptr->data);
  rna_iterator_listbase_begin(iter, ptr, &bcoll->bones, nullptr);
}

static PointerRNA rna_BoneCollection_bones_get(CollectionPropertyIterator *iter)
{
  ListBaseIterator *lb_iter = &iter->internal.listbase;
  BoneCollectionMember *member = reinterpret_cast<BoneCollectionMember *>(lb_iter->link);
  return RNA_pointer_create_with_parent(iter->parent, RNA_Bone, member->bone);
}

/* Bone.collections iterator functions. */

static void rna_Bone_collections_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Bone *bone = static_cast<Bone *>(ptr->data);
  ListBaseT<BoneCollectionReference> bone_collection_refs = bone->runtime.collections;
  rna_iterator_listbase_begin(iter, ptr, &bone_collection_refs, nullptr);
}

static PointerRNA rna_Bone_collections_get(CollectionPropertyIterator *iter)
{
  ListBaseIterator *lb_iter = &iter->internal.listbase;
  BoneCollectionReference *bcoll_ref = reinterpret_cast<BoneCollectionReference *>(lb_iter->link);
  return RNA_pointer_create_with_parent(iter->parent, RNA_BoneCollection, bcoll_ref->bcoll);
}

/* EditBone.collections iterator functions. */

static void rna_EditBone_collections_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  EditBone *ebone = static_cast<EditBone *>(ptr->data);
  ListBaseT<BoneCollectionReference> bone_collection_refs = ebone->bone_collections;
  rna_iterator_listbase_begin(iter, ptr, &bone_collection_refs, nullptr);
}

/* Armature.collections library override support. */
static bool rna_Armature_collections_override_apply(Main *bmain,
                                                    RNAPropertyOverrideApplyContext &rnaapply_ctx)
{
  PointerRNA *ptr_src = &rnaapply_ctx.ptr_src;
  PointerRNA *ptr_dst = &rnaapply_ctx.ptr_dst;
  PropertyRNA *prop_dst = rnaapply_ctx.prop_dst;
  PointerRNA *ptr_item_dst = &rnaapply_ctx.ptr_item_dst;
  PointerRNA *ptr_item_src = &rnaapply_ctx.ptr_item_src;
  IDOverrideLibraryPropertyOperation *opop = rnaapply_ctx.liboverride_operation;

  switch (opop->operation) {
    case LIBOVERRIDE_OP_INSERT_AFTER:
      /* This is the case this function was written for: adding new bone collections. It will be
       * handled below this switch. */
      break;
    case LIBOVERRIDE_OP_REPLACE:
      /* NOTE(@sybren): These are stored by Blender when overridable properties are changed on the
       * root collections, However, these are *also* created on the `armature.collections_all`
       * property, which is actually where these per-collection overrides are handled.
       * This doesn't seem to be proper behavior, but I also don't want to spam the console about
       * this as this is not something a user could fix. */
      return false;
    default:
      /* Any other operation is simply not supported, and also not expected to exist. */
      printf("Unsupported RNA override operation on armature collections, ignoring\n");
      return false;
  }

  const bArmature *arm_src = id_cast<bArmature *>(ptr_src->owner_id);
  bArmature *arm_dst = id_cast<bArmature *>(ptr_dst->owner_id);
  BoneCollection *bcoll_anchor = static_cast<BoneCollection *>(ptr_item_dst->data);
  BoneCollection *bcoll_src = static_cast<BoneCollection *>(ptr_item_src->data);
  BoneCollection *bcoll = ANIM_armature_bonecoll_insert_copy_after(
      arm_dst, arm_src, bcoll_anchor, bcoll_src);

  if (!ID_IS_LINKED(&arm_dst->id)) {
    /* Mark this bone collection as local override, so that certain operations can be allowed. */
    bcoll->flags |= BONE_COLLECTION_OVERRIDE_LIBRARY_LOCAL;
  }

  if (bmain) {
    RNA_property_update_main(bmain, nullptr, ptr_dst, prop_dst);
  }
  return true;
}

static std::optional<std::string> rna_BoneColor_path_posebone(const PointerRNA *ptr)
{
  /* Find the bPoseChan that owns this BoneColor. */
  const uint8_t *bcolor_ptr = static_cast<const uint8_t *>(ptr->data);
  const uint8_t *bone_ptr = bcolor_ptr - offsetof(bPoseChannel, color);
  const bPoseChannel *bone = reinterpret_cast<const bPoseChannel *>(bone_ptr);

#  ifndef NDEBUG
  /* Sanity check that the above pointer magic actually worked. */
  BLI_assert(GS(ptr->owner_id->name) == ID_OB);
  const Object *ob = reinterpret_cast<const Object *>(ptr->owner_id);
  bool found = false;
  for (bPoseChannel &checkBone : ob->pose->chanbase) {
    if (&checkBone.color == ptr->data) {
      BLI_assert_msg(&checkBone == bone,
                     "pointer magic to find the pose bone failed (found the wrong bone)");
      found = true;
      break;
    }
  }
  BLI_assert_msg(found, "pointer magic to find the pose bone failed (did not find the bone)");
#  endif

  char name_esc[sizeof(bone->name) * 2];
  BLI_str_escape(name_esc, bone->name);
  return fmt::format("pose.bones[\"{}\"].color", name_esc);
}

static std::optional<std::string> rna_BoneColor_path_bone(const PointerRNA *ptr)
{
  /* Find the Bone that owns this BoneColor. */
  const uint8_t *bcolor_ptr = static_cast<const uint8_t *>(ptr->data);
  const uint8_t *bone_ptr = bcolor_ptr - offsetof(Bone, color);
  const Bone *bone = reinterpret_cast<const Bone *>(bone_ptr);

#  ifndef NDEBUG
  /* Sanity check that the above pointer magic actually worked. */
  BLI_assert(GS(ptr->owner_id->name) == ID_AR);
  const bArmature *arm = reinterpret_cast<const bArmature *>(ptr->owner_id);

  bool found = false;
  animrig::ANIM_armature_foreach_bone(&arm->bonebase, [&](const Bone *checkBone) {
    if (&checkBone->color == ptr->data) {
      BLI_assert_msg(checkBone == bone,
                     "pointer magic to find the pose bone failed (found the wrong bone)");
      found = true;
    }
  });
  BLI_assert_msg(found, "pointer magic to find the pose bone failed (did not find the bone)");
#  endif

  char name_esc[sizeof(bone->name) * 2];
  BLI_str_escape(name_esc, bone->name);
  return fmt::format("bones[\"{}\"].color", name_esc);
}

static std::optional<std::string> rna_BoneColor_path_editbone(const PointerRNA *ptr)
{
  /* Find the Bone that owns this BoneColor. */
  const uint8_t *bcolor_ptr = static_cast<const uint8_t *>(ptr->data);
  const uint8_t *bone_ptr = bcolor_ptr - offsetof(EditBone, color);
  const EditBone *bone = reinterpret_cast<const EditBone *>(bone_ptr);

#  ifndef NDEBUG
  /* Sanity check that the above pointer magic actually worked. */
  BLI_assert(GS(ptr->owner_id->name) == ID_AR);
  const bArmature *arm = reinterpret_cast<const bArmature *>(ptr->owner_id);

  bool found = false;
  for (const EditBone &checkBone : *arm->edbo) {
    if (&checkBone.color == ptr->data) {
      BLI_assert_msg(&checkBone == bone,
                     "pointer magic to find the pose bone failed (found the wrong bone)");
      found = true;
      break;
    }
  }
  BLI_assert_msg(found, "pointer magic to find the pose bone failed (did not find the bone)");
#  endif

  char name_esc[sizeof(bone->name) * 2];
  BLI_str_escape(name_esc, bone->name);
  return fmt::format("bones[\"{}\"].color", name_esc);
}

static std::optional<std::string> rna_BoneColor_path(const PointerRNA *ptr)
{
  const ID *owner = ptr->owner_id;
  BLI_assert_msg(owner, "expecting all bone colors to have an owner");

  switch (GS(owner->name)) {
    case ID_OB:
      return rna_BoneColor_path_posebone(ptr);
    case ID_AR: {
      const bArmature *arm = reinterpret_cast<const bArmature *>(owner);
      if (arm->edbo == nullptr) {
        return rna_BoneColor_path_bone(ptr);
      }
      return rna_BoneColor_path_editbone(ptr);
    }
    default:
      BLI_assert_msg(false, "expected object or armature");
      return std::nullopt;
  }
}

void rna_BoneColor_palette_index_set(PointerRNA *ptr, const int new_palette_index)
{
  if (new_palette_index < -1 || new_palette_index > COLOR_SETS_MAX_THEMED_INDEX) {
    BKE_reportf(nullptr, RPT_ERROR, "Invalid color palette index: %d", new_palette_index);
    return;
  }

  BoneColor *bcolor = static_cast<BoneColor *>(ptr->data);
  bcolor->palette_index = new_palette_index;

  ID *id = ptr->owner_id;
  DEG_id_tag_update(id, ID_RECALC_SYNC_TO_EVAL);
  WM_main_add_notifier(NC_GEOM | ND_DATA, id);
}

bool rna_BoneColor_is_custom_get(PointerRNA *ptr)
{
  BoneColor *bcolor = static_cast<BoneColor *>(ptr->data);
  return bcolor->palette_index < 0;
}

static void rna_BoneColor_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  /* Ugly hack to trigger the setting of the SACTION_RUNTIME_FLAG_NEED_CHAN_SYNC flag on the
   * animation editors, which in turn calls ANIM_sync_animchannels_to_data(C) with the right
   * context.
   *
   * Without this, changes to the bone colors are not reflected on the bActionGroup colors.
   */
  WM_main_add_notifier(NC_OBJECT | ND_BONE_SELECT, ptr->data);
}

static void rna_Armature_redraw_data(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  DEG_id_tag_update(id, ID_RECALC_SYNC_TO_EVAL);
  WM_main_add_notifier(NC_GEOM | ND_DATA, id);
  WM_main_add_notifier(NC_SPACE | ND_SPACE_OUTLINER, nullptr);
}

/* Unselect bones when hidden or not selectable. */
static void rna_EditBone_hide_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  bArmature *arm = id_cast<bArmature *>(ptr->owner_id);
  EditBone *ebone = static_cast<EditBone *>(ptr->data);

  if (ebone->flag & (BONE_HIDDEN_A | BONE_UNSELECTABLE)) {
    ebone->flag &= ~(BONE_SELECTED | BONE_TIPSEL | BONE_ROOTSEL);
  }

  WM_main_add_notifier(NC_OBJECT | ND_BONE_SELECT, arm);
  DEG_id_tag_update(&arm->id, ID_RECALC_SYNC_TO_EVAL);
}

/* Unselect bones when hidden or not selectable. */
static void rna_Bone_hide_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  bArmature *arm = id_cast<bArmature *>(ptr->owner_id);
  Bone *bone = static_cast<Bone *>(ptr->data);
  if (bone->flag & (BONE_HIDDEN_A | BONE_UNSELECTABLE)) {
    bone->flag &= ~(BONE_SELECTED | BONE_TIPSEL | BONE_ROOTSEL);
  }

  WM_main_add_notifier(NC_OBJECT | ND_BONE_SELECT, arm);
  DEG_id_tag_update(&arm->id, ID_RECALC_SYNC_TO_EVAL);
}

/* called whenever a bone is renamed */
static void rna_Bone_update_renamed(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  /* Redraw Outliner / Dope-sheet. */
  WM_main_add_notifier(NC_GEOM | ND_DATA | NA_RENAME, id);

  /* update animation channels */
  WM_main_add_notifier(NC_ANIMATION | ND_ANIMCHAN, id);
}

static std::optional<std::string> rna_Bone_path(const PointerRNA *ptr)
{
  const ID *id = ptr->owner_id;
  const Bone *bone = static_cast<const Bone *>(ptr->data);
  char name_esc[sizeof(bone->name) * 2];

  BLI_str_escape(name_esc, bone->name);

  /* special exception for trying to get the path where ID-block is Object
   * - this will be assumed to be from a Pose Bone...
   */
  if (id) {
    if (GS(id->name) == ID_OB) {
      return fmt::format("pose.bones[\"{}\"].bone", name_esc);
    }
  }

  /* from armature... */
  return fmt::format("bones[\"{}\"]", name_esc);
}

static IDProperty **rna_Bone_idprops(PointerRNA *ptr)
{
  Bone *bone = static_cast<Bone *>(ptr->data);
  return &bone->prop;
}

static IDProperty **rna_Bone_system_idprops(PointerRNA *ptr)
{
  Bone *bone = static_cast<Bone *>(ptr->data);
  return &bone->system_properties;
}

static std::optional<std::string> rna_EditBone_path(const PointerRNA *ptr)
{
  EditBone *ebone = static_cast<EditBone *>(ptr->data);
  char name_esc[sizeof(ebone->name) * 2];

  BLI_str_escape(name_esc, ebone->name);
  return fmt::format("edit_bones[\"{}\"]", name_esc);
}

static IDProperty **rna_EditBone_idprops(PointerRNA *ptr)
{
  EditBone *ebone = static_cast<EditBone *>(ptr->data);
  return &ebone->prop;
}

static IDProperty **rna_EditBone_system_idprops(PointerRNA *ptr)
{
  EditBone *ebone = static_cast<EditBone *>(ptr->data);
  return &ebone->system_properties;
}

static void rna_EditBone_name_set(PointerRNA *ptr, const char *value)
{
  bArmature *arm = id_cast<bArmature *>(ptr->owner_id);
  EditBone *ebone = static_cast<EditBone *>(ptr->data);
  char oldname[sizeof(ebone->name)], newname[sizeof(ebone->name)];

  /* need to be on the stack */
  STRNCPY_UTF8(newname, value);
  STRNCPY(oldname, ebone->name);

  ED_armature_bone_rename(arm->id.owner_bmain_for_write(), arm, oldname, newname);
}

static void rna_Bone_name_set(PointerRNA *ptr, const char *value)
{
  bArmature *arm = id_cast<bArmature *>(ptr->owner_id);
  Bone *bone = static_cast<Bone *>(ptr->data);
  char oldname[sizeof(bone->name)], newname[sizeof(bone->name)];

  /* need to be on the stack */
  STRNCPY_UTF8(newname, value);
  STRNCPY(oldname, bone->name);

  ED_armature_bone_rename(arm->id.owner_bmain_for_write(), arm, oldname, newname);
}

static void rna_EditBone_connected_check(EditBone *ebone)
{
  if (ebone->parent) {
    if (ebone->flag & BONE_CONNECTED) {
      /* Attach this bone to its parent */
      copy_v3_v3(ebone->head, ebone->parent->tail);

      if (ebone->flag & BONE_ROOTSEL) {
        ebone->parent->flag |= BONE_TIPSEL;
      }
    }
    else if (!(ebone->parent->flag & BONE_ROOTSEL)) {
      ebone->parent->flag &= ~BONE_TIPSEL;
    }
  }
}

static void rna_EditBone_connected_set(PointerRNA *ptr, bool value)
{
  EditBone *ebone = static_cast<EditBone *>(ptr->data);

  if (value) {
    ebone->flag |= BONE_CONNECTED;
  }
  else {
    ebone->flag &= ~BONE_CONNECTED;
  }

  rna_EditBone_connected_check(ebone);
}

static PointerRNA rna_EditBone_parent_get(PointerRNA *ptr)
{
  EditBone *data = static_cast<EditBone *>(ptr->data);
  return RNA_pointer_create_with_parent(*ptr, RNA_EditBone, data->parent);
}

static void rna_EditBone_parent_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  EditBone *ebone = static_cast<EditBone *>(ptr->data);
  EditBone *pbone, *parbone = static_cast<EditBone *>(value.data);

  if (parbone == nullptr) {
    if (ebone->parent && !(ebone->parent->flag & BONE_ROOTSEL)) {
      ebone->parent->flag &= ~BONE_TIPSEL;
    }

    ebone->parent = nullptr;
    ebone->flag &= ~BONE_CONNECTED;
  }
  else {
    /* within same armature */
    if (value.owner_id != ptr->owner_id) {
      return;
    }

    /* make sure this is a valid child */
    if (parbone == ebone) {
      return;
    }

    for (pbone = parbone->parent; pbone; pbone = pbone->parent) {
      if (pbone == ebone) {
        return;
      }
    }

    ebone->parent = parbone;
    rna_EditBone_connected_check(ebone);
  }
}

static void rna_EditBone_matrix_get(PointerRNA *ptr, float *values)
{
  EditBone *ebone = static_cast<EditBone *>(ptr->data);
  ED_armature_ebone_to_mat4(ebone, reinterpret_cast<float (*)[4]>(values));
}

static void rna_EditBone_matrix_set(PointerRNA *ptr, const float *values)
{
  EditBone *ebone = static_cast<EditBone *>(ptr->data);
  ED_armature_ebone_from_mat4(ebone, reinterpret_cast<float (*)[4]>(const_cast<float *>(values)));
}

static float rna_EditBone_length_get(PointerRNA *ptr)
{
  EditBone *ebone = static_cast<EditBone *>(ptr->data);
  return len_v3v3(ebone->head, ebone->tail);
}

static void rna_EditBone_length_set(PointerRNA *ptr, float length)
{
  EditBone *ebone = static_cast<EditBone *>(ptr->data);
  float delta[3];

  sub_v3_v3v3(delta, ebone->tail, ebone->head);
  if (normalize_v3(delta) == 0.0f) {
    /* Zero length means directional information is lost. Choose arbitrary direction to avoid
     * getting stuck. */
    delta[2] = 1.0f;
  }

  madd_v3_v3v3fl(ebone->tail, ebone->head, delta, length);
}

static void rna_Bone_bbone_handle_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  bArmature *arm = id_cast<bArmature *>(ptr->owner_id);
  Bone *bone = static_cast<Bone *>(ptr->data);

  /* Update all users of this armature after changing B-Bone handles. */
  for (Object *obt = bmain->objects.first(); obt; obt = static_cast<Object *>(obt->id.next)) {
    if (obt->data == id_cast<ID *>(arm) && obt->pose) {
      bPoseChannel *pchan = BKE_pose_channel_find_name(obt->pose, bone->name);

      if (pchan && pchan->bone_get(*obt) == bone) {
        BKE_pchan_rebuild_bbone_handles(obt->pose, {pchan, bone});
        DEG_id_tag_update(&obt->id, ID_RECALC_SYNC_TO_EVAL);
      }
    }
  }

  rna_Armature_dependency_update(bmain, scene, ptr);
}

static PointerRNA rna_EditBone_bbone_prev_get(PointerRNA *ptr)
{
  EditBone *data = static_cast<EditBone *>(ptr->data);
  return RNA_pointer_create_with_parent(*ptr, RNA_EditBone, data->bbone_prev);
}

static void rna_EditBone_bbone_prev_set(PointerRNA *ptr,
                                        PointerRNA value,
                                        ReportList * /*reports*/)
{
  EditBone *ebone = static_cast<EditBone *>(ptr->data);
  EditBone *hbone = static_cast<EditBone *>(value.data);

  /* Within the same armature? */
  if (hbone == nullptr || value.owner_id == ptr->owner_id) {
    ebone->bbone_prev = hbone;
  }
}

static void rna_Bone_bbone_prev_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  Bone *bone = static_cast<Bone *>(ptr->data);
  Bone *hbone = static_cast<Bone *>(value.data);

  /* Within the same armature? */
  if (hbone == nullptr || value.owner_id == ptr->owner_id) {
    bone->bbone_prev = hbone;
  }
}

static PointerRNA rna_EditBone_bbone_next_get(PointerRNA *ptr)
{
  EditBone *data = static_cast<EditBone *>(ptr->data);
  return RNA_pointer_create_with_parent(*ptr, RNA_EditBone, data->bbone_next);
}

static void rna_EditBone_bbone_next_set(PointerRNA *ptr,
                                        PointerRNA value,
                                        ReportList * /*reports*/)
{
  EditBone *ebone = static_cast<EditBone *>(ptr->data);
  EditBone *hbone = static_cast<EditBone *>(value.data);

  /* Within the same armature? */
  if (hbone == nullptr || value.owner_id == ptr->owner_id) {
    ebone->bbone_next = hbone;
  }
}

static void rna_Bone_bbone_next_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  Bone *bone = static_cast<Bone *>(ptr->data);
  Bone *hbone = static_cast<Bone *>(value.data);

  /* Within the same armature? */
  if (hbone == nullptr || value.owner_id == ptr->owner_id) {
    bone->bbone_next = hbone;
  }
}

static PointerRNA rna_EditBone_color_get(PointerRNA *ptr)
{
  EditBone *data = static_cast<EditBone *>(ptr->data);
  return RNA_pointer_create_with_parent(*ptr, RNA_BoneColor, &data->color);
}

static void rna_Armature_editbone_transform_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  bArmature *arm = id_cast<bArmature *>(ptr->owner_id);
  EditBone *ebone = static_cast<EditBone *>(ptr->data);
  EditBone *child;

  /* update our parent */
  if (ebone->parent && ebone->flag & BONE_CONNECTED) {
    copy_v3_v3(ebone->parent->tail, ebone->head);
    ebone->parent->rad_tail = ebone->rad_head;
  }

  /* update our children if necessary */
  for (child = arm->edbo->first(); child; child = child->next) {
    if (child->parent == ebone && (child->flag & BONE_CONNECTED)) {
      copy_v3_v3(child->head, ebone->tail);
      child->rad_head = ebone->rad_tail;
    }
  }

  if (arm->flag & ARM_MIRROR_EDIT) {
    ED_armature_ebone_transform_mirror_update(arm, ebone, false);
  }

  rna_Armature_update_data(bmain, scene, ptr);
}

static void rna_Armature_bones_next(CollectionPropertyIterator *iter)
{
  ListBaseIterator *internal = &iter->internal.listbase;
  Bone *bone = reinterpret_cast<Bone *>(internal->link);

  if (bone->childbase.first()) {
    internal->link = bone->childbase.first_as<Link>();
  }
  else if (bone->next) {
    internal->link = reinterpret_cast<Link *>(bone->next);
  }
  else {
    internal->link = nullptr;

    do {
      bone = bone->parent;
      if (bone && bone->next) {
        internal->link = reinterpret_cast<Link *>(bone->next);
        break;
      }
    } while (bone);
  }

  iter->valid = (internal->link != nullptr);
}

/* not essential, but much faster than the default lookup function */
static bool rna_Armature_bones_lookup_string(PointerRNA *ptr, const char *key, PointerRNA *r_ptr)
{
  bArmature *arm = static_cast<bArmature *>(ptr->data);
  Bone *bone = BKE_armature_find_bone_name(arm, key);
  if (bone) {
    rna_pointer_create_with_ancestors(*ptr, RNA_Bone, bone, *r_ptr);
    return true;
  }
  else {
    return false;
  }
}

static bool rna_Armature_is_editmode_get(PointerRNA *ptr)
{
  bArmature *arm = id_cast<bArmature *>(ptr->owner_id);
  return (arm->edbo != nullptr);
}

static void rna_Armature_transform(bArmature *arm, const float mat[16])
{
  ED_armature_transform(arm, reinterpret_cast<const float (*)[4]>(mat), true);
}

static int rna_Armature_relation_line_position_get(PointerRNA *ptr)
{
  bArmature *arm = static_cast<bArmature *>(ptr->data);
  /* Translate the bitflag to an EnumPropertyItem prop_relation_lines_items item ID. */
  return (arm->flag & ARM_DRAW_RELATION_FROM_HEAD) ? 1 : 0;
}

static void rna_Armature_relation_line_position_set(PointerRNA *ptr, const int value)
{
  bArmature *arm = static_cast<bArmature *>(ptr->data);

  /* Translate the EnumPropertyItem prop_relation_lines_items item ID to a bitflag */
  switch (value) {
    case 0:
      arm->flag &= ~ARM_DRAW_RELATION_FROM_HEAD;
      break;
    case 1:
      arm->flag |= ARM_DRAW_RELATION_FROM_HEAD;
      break;
    default:
      return;
  }
}

}  // namespace blender

#else

namespace blender {

static void rna_def_bonecolor(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BoneColor");
  srna.label("BoneColor")
      .description("Theme color or custom color of a bone")
      .icon(ICON_BONE_DATA)
      .path_func("rna_BoneColor_path");

  srna.add_enum("palette")
      .sdna("palette_index")
      .items(rna_enum_color_palettes_items)
      .funcs(nullptr, "rna_BoneColor_palette_index_set")
      .animatable(false)
      .overridable_library()
      .label("Color Set")
      .description("Color palette to use")
      .update("rna_BoneColor_update");

  srna.add_bool("is_custom")
      .funcs("rna_BoneColor_is_custom_get")
      .editable(false)
      .label("Use Custom Color")
      .description("A color palette is user-defined, instead of using a theme-defined one");

  srna.add_pointer("custom")
      .never_null()
      .struct_type("ThemeBoneColorSet")
      .animatable(false)
      .overridable_library()
      .label("Custom")
      .description("The custom bone colors, used when palette is 'CUSTOM'")
      .update("rna_BoneColor_update");
}

void rna_def_bone_curved_common(rna::StructBuilder srna, bool is_posebone, bool is_editbone)
{
  /* NOTE: The pose-mode values get applied over the top of the edit-mode ones. */

#  define RNA_DEF_CURVEBONE_UPDATE(prop, is_posebone, is_editbone) \
    { \
      if (is_posebone) { \
        rna::PropertyBuilder(prop).update(NC_OBJECT | ND_POSE, "rna_Pose_update"); \
      } \
      else if (is_editbone) { \
        rna::PropertyBuilder(prop).update("rna_Armature_editbone_transform_update"); \
      } \
      else { \
        rna::PropertyBuilder(prop).update("rna_Armature_update_data"); \
      } \
    } \
    ((void)0)

  PropertyRNA *prop;

  /* Roll In/Out */
  prop = srna.add_float("bbone_rollin", PROP_ANGLE)
             .sdna("roll1")
             .soft_range(-M_PI * 2, M_PI * 2)
             .precision(2)
             .label("Roll In")
             .description("Roll offset for the start of the B-Bone, adjusts twist");
  RNA_DEF_CURVEBONE_UPDATE(prop, is_posebone, is_editbone);

  prop = srna.add_float("bbone_rollout", PROP_ANGLE)
             .sdna("roll2")
             .soft_range(-M_PI * 2, M_PI * 2)
             .precision(2)
             .label("Roll Out")
             .description("Roll offset for the end of the B-Bone, adjusts twist");
  RNA_DEF_CURVEBONE_UPDATE(prop, is_posebone, is_editbone);

  if (is_posebone == false) {
    prop = srna.add_bool("use_endroll_as_inroll")
               .label("Inherit End Roll")
               .description("Add Roll Out of the Start Handle bone to the Roll In value")
               .sdna("bbone_flag", BBONE_ADD_PARENT_END_ROLL)
               .animatable(false)
               .update("rna_Armature_dependency_update");
  }

  /* Curve X/Y Offsets */
  prop = srna.add_float("bbone_curveinx")
             .sdna("curve_in_x")
             .soft_range(-FLT_MAX, FLT_MAX)
             .step(1)
             .precision(RNA_TRANSLATION_PREC_DEFAULT)
             .label("In X")
             .description(
                 "X-axis handle offset for start of the B-Bone's curve, adjusts curvature");
  RNA_DEF_CURVEBONE_UPDATE(prop, is_posebone, is_editbone);

  prop = srna.add_float("bbone_curveinz")
             .sdna("curve_in_z")
             .soft_range(-FLT_MAX, FLT_MAX)
             .step(1)
             .precision(RNA_TRANSLATION_PREC_DEFAULT)
             .label("In Z")
             .description(
                 "Z-axis handle offset for start of the B-Bone's curve, adjusts curvature");
  RNA_DEF_CURVEBONE_UPDATE(prop, is_posebone, is_editbone);

  prop = srna.add_float("bbone_curveoutx")
             .sdna("curve_out_x")
             .soft_range(-FLT_MAX, FLT_MAX)
             .step(1)
             .precision(RNA_TRANSLATION_PREC_DEFAULT)
             .label("Out X")
             .description("X-axis handle offset for end of the B-Bone's curve, adjusts curvature");
  RNA_DEF_CURVEBONE_UPDATE(prop, is_posebone, is_editbone);

  prop = srna.add_float("bbone_curveoutz")
             .sdna("curve_out_z")
             .soft_range(-FLT_MAX, FLT_MAX)
             .step(1)
             .precision(RNA_TRANSLATION_PREC_DEFAULT)
             .label("Out Z")
             .description("Z-axis handle offset for end of the B-Bone's curve, adjusts curvature");
  RNA_DEF_CURVEBONE_UPDATE(prop, is_posebone, is_editbone);

  /* Ease In/Out */
  prop = srna.add_float("bbone_easein")
             .sdna("ease1")
             .soft_range(-5.0f, 5.0f)
             .step(1)
             .default_value(is_posebone ? 0.0f : 1.0f)
             .label("Ease In")
             .description("Length of first Bézier Handle (for B-Bones only)")
             .translation_context(BLT_I18NCONTEXT_ID_ARMATURE);
  RNA_DEF_CURVEBONE_UPDATE(prop, is_posebone, is_editbone);

  prop = srna.add_float("bbone_easeout")
             .sdna("ease2")
             .soft_range(-5.0f, 5.0f)
             .step(1)
             .default_value(is_posebone ? 0.0f : 1.0f)
             .label("Ease Out")
             .description("Length of second Bézier Handle (for B-Bones only)")
             .translation_context(BLT_I18NCONTEXT_ID_ARMATURE);
  RNA_DEF_CURVEBONE_UPDATE(prop, is_posebone, is_editbone);

  if (is_posebone == false) {
    prop = srna.add_bool("use_scale_easing")
               .label("Scale Easing")
               .description("Multiply the final easing values by the Scale In/Out Y factors")
               .sdna("bbone_flag", BBONE_SCALE_EASING);
    RNA_DEF_CURVEBONE_UPDATE(prop, is_posebone, is_editbone);
  }

  /* Scale In/Out */
  prop = srna.add_float_array("bbone_scalein", 3, PROP_XYZ)
             .sdna("scale_in")
             .proportional()
             .soft_range(0.0f, FLT_MAX)
             .step(1)
             .default_value(1.0f)
             .label("Scale In")
             .description(
                 "Scale factors for the start of the B-Bone, adjusts thickness (for tapering "
                 "effects)");
  RNA_DEF_CURVEBONE_UPDATE(prop, is_posebone, is_editbone);

  prop =
      srna.add_float_array("bbone_scaleout", 3, PROP_XYZ)
          .sdna("scale_out")
          .proportional()
          .soft_range(0.0f, FLT_MAX)
          .step(1)
          .default_value(1.0f)
          .label("Scale Out")
          .description(
              "Scale factors for the end of the B-Bone, adjusts thickness (for tapering effects)");
  RNA_DEF_CURVEBONE_UPDATE(prop, is_posebone, is_editbone);

#  undef RNA_DEF_CURVEBONE_UPDATE
}

static void rna_def_bone_common(rna::StructBuilder srna, int editbone)
{
  static const EnumPropertyItem prop_bbone_handle_type[] = {
      {BBONE_HANDLE_AUTO,
       "AUTO",
       0,
       "Automatic",
       "Use connected parent and children to compute the handle"},
      {BBONE_HANDLE_ABSOLUTE,
       "ABSOLUTE",
       0,
       "Absolute",
       "Use the position of the specified bone to compute the handle"},
      {BBONE_HANDLE_RELATIVE,
       "RELATIVE",
       0,
       "Relative",
       "Use the offset of the specified bone from rest pose to compute the handle"},
      {BBONE_HANDLE_TANGENT,
       "TANGENT",
       0,
       "Tangent",
       "Use the orientation of the specified bone to compute the handle, ignoring the location"},
  };

  static const EnumPropertyItem prop_bbone_mapping_mode[] = {
      {BBONE_MAPPING_STRAIGHT,
       "STRAIGHT",
       0,
       "Straight",
       "Fast mapping that is good for most situations, but ignores the rest pose "
       "curvature of the B-Bone"},
      {BBONE_MAPPING_CURVED,
       "CURVED",
       0,
       "Curved",
       "Slower mapping that gives better deformation for B-Bones that are sharply "
       "curved in rest pose"},
  };

  static const EnumPropertyItem prop_inherit_scale_mode[] = {
      {BONE_INHERIT_SCALE_FULL, "FULL", 0, "Full", "Inherit all effects of parent scaling"},
      {BONE_INHERIT_SCALE_FIX_SHEAR,
       "FIX_SHEAR",
       0,
       "Fix Shear",
       "Inherit scaling, but remove shearing of the child in the rest orientation"},
      {BONE_INHERIT_SCALE_ALIGNED,
       "ALIGNED",
       0,
       "Aligned",
       "Rotate non-uniform parent scaling to align with the child, applying parent X "
       "scale to child X axis, and so forth"},
      {BONE_INHERIT_SCALE_AVERAGE,
       "AVERAGE",
       0,
       "Average",
       "Inherit uniform scaling representing the overall change in the volume of the parent"},
      {BONE_INHERIT_SCALE_NONE, "NONE", 0, "None", "Completely ignore parent scaling"},
      {BONE_INHERIT_SCALE_NONE_LEGACY,
       "NONE_LEGACY",
       0,
       "None (Legacy)",
       "Ignore parent scaling without compensating for parent shear. "
       "Replicates the effect of disabling the original Inherit Scale checkbox."},
  };

  static const EnumPropertyItem prop_drawtype_items[] = {
      {ARM_DRAW_TYPE_ARMATURE_DEFINED,
       "ARMATURE_DEFINED",
       0,
       "Armature Defined",
       "Use display mode from armature (default)"},
      {ARM_DRAW_TYPE_OCTA, "OCTAHEDRAL", 0, "Octahedral", "Display bones as octahedral shape"},
      {ARM_DRAW_TYPE_STICK, "STICK", 0, "Stick", "Display bones as simple 2D lines with dots"},
      {ARM_DRAW_TYPE_B_BONE,
       "BBONE",
       0,
       "B-Bone",
       "Display bones as boxes, showing subdivision and B-Splines"},
      {ARM_DRAW_TYPE_ENVELOPE,
       "ENVELOPE",
       0,
       "Envelope",
       "Display bones as extruded spheres, showing deformation influence volume"},
      {ARM_DRAW_TYPE_WIRE,
       "WIRE",
       0,
       "Wire",
       "Display bones as thin wires, showing subdivision and B-Splines"},
  };

  /* strings */
  srna.add_string("name")
      .sdna("name")
      .label("Name")
      .name_property()
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .funcs(nullptr, nullptr, editbone ? "rna_EditBone_name_set" : "rna_Bone_name_set")
      .update("rna_Bone_update_renamed");

  RNA_define_lib_overridable(true);

  rna::PointerPropertyBuilder prop_color =
      srna.add_pointer("color").never_null().struct_type("BoneColor").editable(false);
  if (editbone) {
    prop_color.funcs("rna_EditBone_color_get");
  }

  srna.add_enum("display_type")
      .sdna("drawtype")
      .items(prop_drawtype_items)
      .label("Display Type")
      .update("rna_Armature_redraw_data")
      .library_editable();

  /* flags */
  rna::BoolPropertyBuilder prop_connect =
      srna.add_bool("use_connect").sdna("flag", BONE_CONNECTED);
  if (editbone) {
    prop_connect.funcs(nullptr, "rna_EditBone_connected_set");
  }
  else {
    prop_connect.editable(false);
  }
  prop_connect.label("Connected")
      .description("When bone has a parent, bone's head is stuck to the parent's tail")
      .update("rna_Armature_update_data");

  srna.add_bool("use_inherit_rotation")
      .default_value(true)
      .sdna_negative("flag", BONE_HINGE)
      .label("Inherit Rotation")
      .description("Bone inherits rotation or scale from parent bone")
      .update("rna_Armature_update_data");

  srna.add_bool("use_envelope_multiply")
      .sdna("flag", BONE_MULT_VG_ENV)
      .label("Multiply Vertex Group with Envelope")
      .description(
          "When deforming bone, multiply effects of Vertex Group weights with Envelope influence")
      .update("rna_Armature_update_data");

  srna.add_bool("use_deform")
      .sdna_negative("flag", BONE_NO_DEFORM)
      .label("Deform")
      .description("Enable Bone to deform geometry")
      .update("rna_Armature_update_data");

  srna.add_enum("inherit_scale")
      .label("Inherit Scale")
      .description("Specifies how the bone inherits scaling from the parent bone")
      .sdna("inherit_scale_mode")
      .items(prop_inherit_scale_mode)
      .update("rna_Armature_update_data");

  srna.add_bool("use_local_location")
      .default_value(true)
      .label("Local Location")
      .description("Bone location is set in local space")
      .sdna_negative("flag", BONE_NO_LOCAL_LOCATION)
      .update("rna_Armature_update_data");

  srna.add_bool("use_relative_parent")
      .label("Relative Parenting")
      .description("Object children will use relative transform, like deform")
      .sdna("flag", BONE_RELATIVE_PARENTING)
      .update("rna_Armature_update_data");

  srna.add_bool("show_wire")
      .sdna("flag", BONE_DRAWWIRE)
      .label("Display Wire")
      .description(
          "Bone is always displayed in wireframe regardless of viewport shading mode "
          "(useful for non-obstructive custom bone shapes)")
      .update("rna_Armature_redraw_data");

  /* XXX: use_cyclic_offset is deprecated in 2.5. May/may not return */
  srna.add_bool("use_cyclic_offset")
      .sdna_negative("flag", BONE_NO_CYCLICOFFSET)
      .label("Cyclic Offset")
      .description(
          "When bone does not have a parent, it receives cyclic offset effects (Deprecated)")
      .update("rna_Armature_update_data");

  srna.add_bool("hide_select")
      .sdna("flag", BONE_UNSELECTABLE)
      .label("Selectable")
      .description("Bone is able to be selected")
      .update(editbone ? "rna_EditBone_hide_update" : "rna_Bone_hide_update");

  /* Number values */
  /* envelope deform settings */
  srna.add_float("envelope_distance", PROP_DISTANCE)
      .update(editbone ? "rna_Armature_editbone_transform_update" : "rna_Armature_update_data")
      .sdna("dist")
      .range(0.0f, 1000.0f)
      .label("Envelope Deform Distance")
      .description("Bone deformation distance (for Envelope deform only)");

  srna.add_float("envelope_weight")
      .sdna("weight")
      .range(0.0f, 1000.0f)
      .label("Envelope Deform Weight")
      .description("Bone deformation weight (for Envelope deform only)")
      .update("rna_Armature_update_data");

  /* XXX: range is 0 to limit, where `limit = 10000.0f * std::max(1.0, view3d->grid)`. */
  // .range(0, 1000)
  srna.add_float("head_radius", PROP_DISTANCE)
      .update(editbone ? "rna_Armature_editbone_transform_update" : "rna_Armature_update_data")
      .sdna("rad_head")
      .soft_range(0.01, 100)
      .step(0.1)
      .label("Envelope Head Radius")
      .description("Radius of head of bone (for Envelope deform only)");

  /* XXX range is 0 to limit, where limit = `10000.0f * std::max(1.0, view3d->grid)`. */
  // .range(0, 1000)
  srna.add_float("tail_radius", PROP_DISTANCE)
      .update(editbone ? "rna_Armature_editbone_transform_update" : "rna_Armature_update_data")
      .sdna("rad_tail")
      .soft_range(0.01, 100)
      .step(0.1)
      .label("Envelope Tail Radius")
      .description("Radius of tail of bone (for Envelope deform only)");

  /* b-bones deform settings */
  srna.add_int("bbone_segments")
      .update(editbone ? "rna_Armature_editbone_transform_update" :
                         "rna_Armature_dependency_update")
      .sdna("segments")
      .range(1, 32)
      .label("B-Bone Segments")
      .description("Number of subdivisions of bone (for B-Bones only)");

  srna.add_enum("bbone_mapping_mode")
      .sdna("bbone_mapping_mode")
      .items(prop_bbone_mapping_mode)
      .animatable(false)
      .label("B-Bone Vertex Mapping Mode")
      .description(
          "Selects how the vertices are mapped to B-Bone segments based on their position")
      .update("rna_Armature_update_data");

  srna.add_float("bbone_x")
      .update(editbone ? "rna_Armature_editbone_transform_update" : "rna_Armature_update_data")
      .sdna("xwidth")
      .soft_range(0.0f, 1000.0f)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .default_value(0.1f)
      .label("B-Bone Display X Width")
      .description("B-Bone X size");

  srna.add_float("bbone_z")
      .update(editbone ? "rna_Armature_editbone_transform_update" : "rna_Armature_update_data")
      .sdna("zwidth")
      .soft_range(0.0f, 1000.0f)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .default_value(0.1f)
      .label("B-Bone Display Z Width")
      .description("B-Bone Z size");

  /* B-Bone Start Handle settings. */
  srna.add_enum("bbone_handle_type_start")
      .sdna("bbone_prev_type")
      .items(prop_bbone_handle_type)
      .animatable(false)
      .label("B-Bone Start Handle Type")
      .description("Selects how the start handle of the B-Bone is computed")
      .update("rna_Armature_dependency_update");

  rna::PointerPropertyBuilder prop_handle_start = srna.add_pointer("bbone_custom_handle_start")
                                                      .sdna("bbone_prev")
                                                      .struct_type(editbone ? "EditBone" : "Bone");
  if (editbone) {
    prop_handle_start.funcs("rna_EditBone_bbone_prev_get", "rna_EditBone_bbone_prev_set")
        .update("rna_Armature_dependency_update");
  }
  else {
    prop_handle_start.funcs(nullptr, "rna_Bone_bbone_prev_set")
        .update("rna_Bone_bbone_handle_update");
  }
  prop_handle_start.editable()
      .no_ownership()
      .override_no_comparison()
      .label("B-Bone Start Handle")
      .description("Bone that serves as the start handle for the B-Bone curve");

  srna.add_bool_array("bbone_handle_use_scale_start", 3)
      .label("Start Handle Scale")
      .description(
          "Multiply B-Bone Scale In channels by the local scale values of the start handle. "
          "This is done after the Scale Easing option and isn't affected by it.")
      .sdna_bitset("bbone_prev_flag", BBONE_HANDLE_SCALE_X)
      .update("rna_Armature_update_data");

  srna.add_bool("bbone_handle_use_ease_start")
      .label("Start Handle Ease")
      .description(
          "Multiply the B-Bone Ease In channel by the local Y scale value of the start handle. "
          "This is done after the Scale Easing option and isn't affected by it.")
      .sdna("bbone_prev_flag", BBONE_HANDLE_SCALE_EASE)
      .update("rna_Armature_update_data");

  /* B-Bone End Handle settings. */
  srna.add_enum("bbone_handle_type_end")
      .sdna("bbone_next_type")
      .items(prop_bbone_handle_type)
      .animatable(false)
      .label("B-Bone End Handle Type")
      .description("Selects how the end handle of the B-Bone is computed")
      .update("rna_Armature_dependency_update");

  rna::PointerPropertyBuilder prop_handle_end = srna.add_pointer("bbone_custom_handle_end")
                                                    .sdna("bbone_next")
                                                    .struct_type(editbone ? "EditBone" : "Bone");
  if (editbone) {
    prop_handle_end.funcs("rna_EditBone_bbone_next_get", "rna_EditBone_bbone_next_set")
        .update("rna_Armature_dependency_update");
  }
  else {
    prop_handle_end.funcs(nullptr, "rna_Bone_bbone_next_set")
        .update("rna_Bone_bbone_handle_update");
  }
  prop_handle_end.editable()
      .no_ownership()
      .override_no_comparison()
      .label("B-Bone End Handle")
      .description("Bone that serves as the end handle for the B-Bone curve");

  srna.add_bool_array("bbone_handle_use_scale_end", 3)
      .label("End Handle Scale")
      .description(
          "Multiply B-Bone Scale Out channels by the local scale values of the end handle. "
          "This is done after the Scale Easing option and isn't affected by it.")
      .sdna_bitset("bbone_next_flag", BBONE_HANDLE_SCALE_X)
      .update("rna_Armature_update_data");

  srna.add_bool("bbone_handle_use_ease_end")
      .label("End Handle Ease")
      .description(
          "Multiply the B-Bone Ease Out channel by the local Y scale value of the end handle. "
          "This is done after the Scale Easing option and isn't affected by it.")
      .sdna("bbone_next_flag", BBONE_HANDLE_SCALE_EASE)
      .update("rna_Armature_update_data");

  RNA_define_lib_overridable(false);
}

/** Bone.collections collection-of-bone-collections interface. */
static void rna_def_bone_collection_memberships(BlenderRNA *brna,
                                                rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BoneCollectionMemberships");
  rna::StructBuilder srna = rna::add_struct(brna, "BoneCollectionMemberships");
  srna.sdna("Bone")
      .label("Bone Collection Memberships")
      .description("The Bone Collections that contain this Bone");

  /* Bone.collections.clear(...) */
  rna::FunctionBuilder func = srna.add_function("clear", "rna_BoneCollectionMemberships_clear");
  func.description("Remove this bone from all bone collections");
}

/* Err... bones should not be directly edited (only edit-bones should be...). */
static void rna_def_bone(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "Bone");
  srna.label("Bone")
      .description("Bone in an Armature data-block")
      .icon(ICON_BONE_DATA)
      .path_func("rna_Bone_path")
      .idprops_func("rna_Bone_idprops")
      .system_idprops_func("rna_Bone_system_idprops");

  /* pointers/collections */
  /* parent (pointer) */
  srna.add_pointer("parent")
      .struct_type("Bone")
      .sdna("parent")
      .no_ownership()
      .label("Parent")
      .description("Parent bone (in same Armature)")
      .update("rna_Armature_redraw_data");

  /* children (collection) */
  srna.add_collection("children")
      .sdna("childbase")
      .struct_type("Bone")
      .no_ownership()
      .label("Children")
      .description("Bones which are children of this bone");

  prop = srna.add_collection("collections")
             .struct_type("BoneCollection")
             .funcs("rna_Bone_collections_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_Bone_collections_get")
             .no_ownership()
             .label("Collections")
             .description("Bone Collections that contain this bone");
  rna_def_bone_collection_memberships(brna, prop);

  rna_def_bone_common(srna, 0);
  rna_def_bone_curved_common(srna, false, false);

  RNA_define_lib_overridable(true);

  srna.add_bool("hide")
      .sdna("flag", BONE_HIDDEN_A)
      .label("Hide")
      .description("Bone is not visible when it is in Edit Mode")
      .icon(ICON_RESTRICT_VIEW_OFF, -1)
      .update("rna_Bone_hide_update");

  /* XXX better matrix descriptions possible (Arystan) */
  srna.add_float_array("matrix", {3, 3}, PROP_MATRIX)
      .sdna("bone_mat")
      .editable(false)
      .label("Bone Matrix")
      .description("3" BLI_STR_UTF8_MULTIPLICATION_SIGN "3 bone matrix");

  srna.add_float_array("matrix_local", {4, 4}, PROP_MATRIX)
      .sdna("arm_mat")
      .editable(false)
      .label("Bone Armature-Relative Matrix")
      .description("4" BLI_STR_UTF8_MULTIPLICATION_SIGN "4 bone matrix relative to armature");

  srna.add_float_array("tail", 3, PROP_TRANSLATION)
      .sdna("tail")
      .editable(false)
      .label("Tail")
      .description("Location of tail end of the bone relative to its parent")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT);

  srna.add_float_array("tail_local", 3, PROP_TRANSLATION)
      .sdna("arm_tail")
      .editable(false)
      .label("Armature-Relative Tail")
      .description("Location of tail end of the bone relative to armature")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT);

  srna.add_float_array("head", 3, PROP_TRANSLATION)
      .sdna("head")
      .editable(false)
      .label("Head")
      .description("Location of head end of the bone relative to its parent")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT);

  srna.add_float_array("head_local", 3, PROP_TRANSLATION)
      .sdna("arm_head")
      .editable(false)
      .label("Armature-Relative Head")
      .description("Location of head end of the bone relative to armature")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT);

  srna.add_float("length", PROP_DISTANCE)
      .sdna("length")
      .editable(false)
      .label("Length")
      .description("Length of the bone");

  RNA_define_lib_overridable(false);

  RNA_api_bone(srna);
}

static void rna_def_edit_bone(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "EditBone");
  srna.sdna("EditBone")
      .path_func("rna_EditBone_path")
      .idprops_func("rna_EditBone_idprops")
      .system_idprops_func("rna_EditBone_system_idprops")
      .label("Edit Bone")
      .description("Edit mode bone in an armature data-block")
      .icon(ICON_BONE_DATA);

  srna.add_collection("collections")
      .struct_type("BoneCollection")
      .funcs("rna_EditBone_collections_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_Bone_collections_get")
      .no_ownership()
      .editable(false)
      .label("Collections")
      .description("Bone Collections that contain this bone");

  RNA_define_verify_sdna(false); /* not in sdna */

  srna.add_pointer("parent")
      .struct_type("EditBone")
      .funcs("rna_EditBone_parent_get", "rna_EditBone_parent_set")
      .editable()
      .label("Parent")
      .description("Parent edit bone (in same Armature)")
      .update("rna_Armature_redraw_data");

  srna.add_float("roll", PROP_ANGLE)
      .sdna("roll")
      .soft_range(-M_PI * 2, M_PI * 2)
      .precision(2)
      .label("Roll")
      .description("Bone rotation around head-tail axis")
      .animatable(false)
      .update("rna_Armature_editbone_transform_update");

  srna.add_float_array("head", 3, PROP_TRANSLATION)
      .sdna("head")
      .soft_range(-FLT_MAX, FLT_MAX)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Head")
      .description("Location of head end of the bone")
      .animatable(false)
      .update("rna_Armature_editbone_transform_update");

  srna.add_float_array("tail", 3, PROP_TRANSLATION)
      .sdna("tail")
      .soft_range(-FLT_MAX, FLT_MAX)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Tail")
      .description("Location of tail end of the bone")
      .animatable(false)
      .update("rna_Armature_editbone_transform_update");

  srna.add_float("length", PROP_DISTANCE)
      .funcs("rna_EditBone_length_get", "rna_EditBone_length_set")
      .range(0, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Length")
      .description("Length of the bone. Changing moves the tail end.")
      .animatable(false)
      .update("rna_Armature_editbone_transform_update");

  rna_def_bone_common(srna, 1);
  rna_def_bone_curved_common(srna, false, true);

  srna.add_bool("hide")
      .sdna("flag", BONE_HIDDEN_A)
      .label("Hide")
      .description("Bone is not visible when in Edit Mode")
      .animatable(false)
      .update("rna_EditBone_hide_update");

  srna.add_bool("lock")
      .sdna("flag", BONE_EDITMODE_LOCKED)
      .label("Lock")
      .description("Bone is not able to be transformed when in Edit Mode")
      .animatable(false)
      .update("rna_Armature_redraw_data");

  srna.add_bool("select")
      .sdna("flag", BONE_SELECTED)
      .label("Select")
      .animatable(false)
      .update("rna_Armature_redraw_data");

  srna.add_bool("select_head")
      .sdna("flag", BONE_ROOTSEL)
      .label("Head Select")
      .animatable(false)
      .update("rna_Armature_redraw_data");

  srna.add_bool("select_tail")
      .sdna("flag", BONE_TIPSEL)
      .label("Tail Select")
      .animatable(false)
      .update("rna_Armature_redraw_data");

  /* calculated and read only, not actual data access */
  srna.add_float_array("matrix", {4, 4}, PROP_MATRIX)
      // .sdna("") /* Doesn't access any real data. */
      // .editable(false)
      .py_copy() /* no reference to original data */
      .label("Edit Bone Matrix")
      .description(
          "Matrix combining location and rotation of the bone (head position, direction and "
          "roll), "
          "in armature space (does not include/support bone's length/size)")
      .funcs("rna_EditBone_matrix_get", "rna_EditBone_matrix_set");

  RNA_api_armature_edit_bone(srna);

  RNA_define_verify_sdna(true);
}

/* `armature.bones.*`. */
static void rna_def_armature_bones(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  // FunctionRNA *func;
  // PropertyRNA *parm;

  cprop.srna("ArmatureBones");
  rna::StructBuilder srna = rna::add_struct(brna, "ArmatureBones");
  srna.sdna("bArmature").label("Armature Bones").description("Collection of armature bones");

  srna.add_pointer("active")
      .struct_type("Bone")
      .sdna("act_bone")
      .editable()
      .label("Active Bone")
      .description("Armature's active bone")
      .funcs(nullptr, "rna_Armature_act_bone_set")
      .update("rna_Armature_update");

  /* TODO: redraw. */
  // RNA_def_property_collection_active(prop, prop_act);
}

/* `armature.bones.*`. */
static void rna_def_armature_edit_bones(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("ArmatureEditBones");
  rna::StructBuilder srna = rna::add_struct(brna, "ArmatureEditBones");
  srna.sdna("bArmature")
      .label("Armature EditBones")
      .description("Collection of armature edit bones");

  srna.add_pointer("active")
      .struct_type("EditBone")
      .sdna("act_edbone")
      .editable()
      .label("Active EditBone")
      .description("Armatures active edit bone")
      .update("rna_Armature_update")
      .funcs(nullptr, "rna_Armature_act_edit_bone_set");

  /* TODO: redraw. */
  // RNA_def_property_collection_active(prop, prop_act);

  /* add target */
  rna::FunctionBuilder func = srna.add_function("new", "rna_Armature_edit_bone_new");
  func.use_reports().description("Add a new bone");
  func.add_string("name")
      .label("")
      .description("New name for the bone")
      .default_value("Object")
      .required();
  /* return type */
  func.add_pointer("bone")
      .struct_type("EditBone")
      .label("")
      .description("Newly created edit bone")
      .never_null()
      .function_return();

  /* remove target */
  func = srna.add_function("remove", "rna_Armature_edit_bone_remove");
  func.use_reports().description("Remove an existing bone from the armature");
  /* Target to remove. */
  func.add_pointer("bone")
      .struct_type("EditBone")
      .label("")
      .description("EditBone to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("clear", "rna_Armature_edit_bone_clear");
  func.use_reports().description("Remove all EditBones from the armature");
}

/** Armature.collections collection-of-bone-collections interface. */
static void rna_def_armature_collections(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("BoneCollections");
  rna::StructBuilder srna = rna::add_struct(brna, "BoneCollections");
  srna.sdna("bArmature")
      .label("Armature Bone Collections")
      .description("The Bone Collections of this Armature");

  srna.add_pointer("active")
      .struct_type("BoneCollection")
      .sdna("runtime->active_collection")
      .override_ignore()
      .editable()
      .funcs("rna_BoneCollections_active_get", "rna_BoneCollections_active_set")
      .label("Active Collection")
      .description("Armature's active bone collection")
      .update(NC_OBJECT | ND_BONE_COLLECTION);

  srna.add_int("active_index")
      .sdna("runtime->active_collection_index")
      .override_ignore()
      .library_editable()
      .label("Active Collection Index")
      .description(
          "The index of the Armature's active bone collection; -1 when there "
          "is no active collection. Note that this is indexing the underlying array of bone "
          "collections, which may not be in the order you expect. Root collections are listed "
          "first, "
          "and siblings are always sequential. Apart from that, bone collections can be in any "
          "order, "
          "and thus incrementing or decrementing this index can make the active bone collection "
          "jump "
          "around in unexpected ways. For a more predictable interface, use ``active`` or "
          "``active_name``.")
      .funcs("rna_BoneCollections_active_index_get",
             "rna_BoneCollections_active_index_set",
             "rna_BoneCollections_active_index_range")
      .update(NC_OBJECT | ND_BONE_COLLECTION);

  srna.add_string("active_name")
      .sdna("active_collection_name")
      /* TODO: For some reason the overrides system doesn't register a new operation when this
       * property changes. Needs further investigation to figure out why & fix it. */
      .overridable_library()
      .label("Active Collection Name")
      .description(
          "The name of the Armature's active bone collection; empty when there "
          "is no active collection")
      .funcs(nullptr, nullptr, "rna_BoneCollections_active_name_set")
      .update(NC_OBJECT | ND_BONE_COLLECTION);

  srna.add_bool("is_solo_active")
      .sdna("flag", ARM_BCOLL_SOLO_ACTIVE)
      .label("Solo Active")
      .description(
          "Read-only flag that indicates there is at least one bone collection marked as 'solo'")
      .editable(false);

  /* Armature.collections.new(...) */
  rna::FunctionBuilder func = srna.add_function("new", "rna_BoneCollections_new");
  func.description("Add a new empty bone collection to the armature").use_reports();
  func.add_string("name")
      .label("Name")
      .description(
          "Name of the new collection. Blender will ensure it is unique within the "
          "collections of the Armature.")
      .required();
  func.add_pointer("parent")
      .struct_type("BoneCollection")
      .label("Parent Collection")
      .description("If not None, the new bone collection becomes a child of this collection");
  /* Return value. */
  func.add_pointer("bonecollection")
      .struct_type("BoneCollection")
      .label("")
      .description("Newly created bone collection")
      .never_null()
      .function_return();

  /* Armature.collections.remove(...) */
  func = srna.add_function("remove", "ANIM_armature_bonecoll_remove");
  func.description(
      "Remove the bone collection from the armature. If this bone collection has any children, "
      "they will be reassigned to their grandparent; in other words, the children will take the "
      "place of the removed bone collection.");
  func.add_pointer("bone_collection")
      .struct_type("BoneCollection")
      .label("Bone Collection")
      .description("The bone collection to remove")
      .required();

  /* Armature.collections.move(...) */
  func = srna.add_function("move", "rna_BoneCollections_move");
  func.description(
          "Move a bone collection to a different position in the "
          "collection list. This can only be used to reorder siblings, "
          "and not to change parent-child relationships.")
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
}

static void rna_def_armature(BlenderRNA *brna)
{
  PropertyRNA *prop;

  static const EnumPropertyItem prop_drawtype_items[] = {
      {ARM_DRAW_TYPE_OCTA,
       "OCTAHEDRAL",
       0,
       "Octahedral",
       "Display bones as octahedral shape (default)"},
      {ARM_DRAW_TYPE_STICK, "STICK", 0, "Stick", "Display bones as simple 2D lines with dots"},
      {ARM_DRAW_TYPE_B_BONE,
       "BBONE",
       0,
       "B-Bone",
       "Display bones as boxes, showing subdivision and B-Splines"},
      {ARM_DRAW_TYPE_ENVELOPE,
       "ENVELOPE",
       0,
       "Envelope",
       "Display bones as extruded spheres, showing deformation influence volume"},
      {ARM_DRAW_TYPE_WIRE,
       "WIRE",
       0,
       "Wire",
       "Display bones as thin wires, showing subdivision and B-Splines"},
  };

  static const EnumPropertyItem prop_pose_position_items[] = {
      {0, "POSE", 0, "Pose Position", "Show armature in posed state"},
      {ARM_RESTPOS,
       "REST",
       0,
       "Rest Position",
       "Show Armature in binding pose state (no posing possible)"},
  };
  static const EnumPropertyItem prop_relation_lines_items[] = {
      {0, "TAIL", 0, "Tail", "Draw the relationship line from the parent tail to the child head"},
      {1, "HEAD", 0, "Head", "Draw the relationship line from the parent head to the child head"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Armature", "ID");
  srna.label("Armature")
      .description(
          "Armature data-block containing a hierarchy of bones, usually used for rigging "
          "characters")
      .icon(ICON_ARMATURE_DATA)
      .sdna("bArmature");

  rna::FunctionBuilder func = srna.add_function("transform", "rna_Armature_transform");
  func.description("Transform armature bones by a matrix");
  func.add_float_array("matrix", {4, 4}, PROP_MATRIX)
      .label("")
      .description("Matrix")
      .soft_range(0.0f, 0.0f)
      .step(1)
      .required();

  /* Animation Data */
  rna_def_animdata_common(srna);

  RNA_define_lib_overridable(true);

  /* Collection Properties */
  prop = srna.add_collection("bones")
             .sdna("bonebase")
             .funcs(nullptr,
                    "rna_Armature_bones_next",
                    nullptr,
                    nullptr,
                    nullptr,
                    nullptr,
                    "rna_Armature_bones_lookup_string")
             .struct_type("Bone")
             .label("Bones");
  rna_def_armature_bones(brna, prop);

  prop =
      srna.add_collection("edit_bones").sdna("edbo").struct_type("EditBone").label("Edit Bones");
  rna_def_armature_edit_bones(brna, prop);

  /* Bone Collection properties. */
  prop = srna.add_collection("collections")
             .struct_type("BoneCollection")
             .funcs("rna_iterator_bone_collections_roots_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_iterator_array_dereference_get",
                    "rna_iterator_bone_collections_roots_length",
                    nullptr, /* TODO */
                    nullptr /* TODO */)
             .label("Bone Collections (Roots)")
             .editable()
             .override_funcs(nullptr, nullptr, "rna_Armature_collections_override_apply")
             .overridable_library()
             .override_library_insertion();
  rna_def_armature_collections(brna, prop);

  srna.add_collection("collections_all")
      .struct_type("BoneCollection")
      .funcs("rna_iterator_bone_collections_all_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_dereference_get",
             "rna_iterator_bone_collections_all_length",
             nullptr, /* TODO */
             nullptr /* TODO */)
      .label("Bone Collections (All)")
      .description("List of all bone collections of the armature")
      .editable(false)
      /* Overrides on `armature.collections_all` are only there to override specific properties,
       * like is_visible.
       *
       * New Bone collections are added as overrides via the `armature.collections` (the roots)
       * property. It's up to its 'apply' function to also copy the children of a
       * library-override-added root. */
      .overridable_library();

  /* Enum values */
  srna.add_enum("pose_position")
      .sdna_bitflag("flag")
      .items(prop_pose_position_items)
      .label("Pose Position")
      .description("Show armature in binding pose or final posed state")
      .update("rna_Armature_update_data")
      .library_editable();

  srna.add_enum("display_type")
      .sdna("drawtype")
      .items(prop_drawtype_items)
      .label("Display Type")
      .update("rna_Armature_redraw_data")
      .library_editable();

  /* flag */
  srna.add_bool("show_axes")
      .sdna("flag", ARM_DRAWAXES)
      .label("Display Axes")
      .description("Display bone axes")
      .update("rna_Armature_redraw_data")
      .library_editable();

  srna.add_float("axes_position", PROP_FACTOR)
      .sdna("axes_position")
      .range(0.0, 1.0)
      .precision(1)
      .label("Axes Position")
      .description(
          "The position for the axes on the bone. Increasing the value moves it "
          "closer to the tip; decreasing moves it closer to the root.")
      .update("rna_Armature_redraw_data");

  RNA_define_verify_sdna(false); /* This property does not live in DNA. */
  srna.add_enum("relation_line_position")
      .items(prop_relation_lines_items)
      .label("Relation Line Position")
      .description("The start position of the relation lines from parent to child bones")
      .update("rna_Armature_redraw_data")
      .library_editable()
      .funcs("rna_Armature_relation_line_position_get", "rna_Armature_relation_line_position_set");
  RNA_define_verify_sdna(true); /* Restore default. */

  srna.add_bool("show_names")
      .sdna("flag", ARM_DRAWNAMES)
      .label("Display Names")
      .description("Display bone names")
      .update("rna_Armature_redraw_data")
      .library_editable();

  srna.add_bool("use_mirror_x")
      .sdna("flag", ARM_MIRROR_EDIT)
      .label("X-Axis Mirror")
      .description("Apply changes to matching bone on opposite side of X-Axis")
      .update("rna_Armature_redraw_data")
      .library_editable();

  srna.add_bool("show_bone_custom_shapes")
      .sdna_negative("flag", ARM_NO_CUSTOM)
      .label("Display Custom Bone Shapes")
      .description("Display bones with their custom shapes")
      .update("rna_Armature_redraw_data");

  srna.add_bool("show_bone_colors")
      .sdna("flag", ARM_COL_CUSTOM)
      .label("Display Bone Colors")
      .description("Display bone colors")
      .update("rna_Armature_redraw_data");

  srna.add_bool("is_editmode")
      .funcs("rna_Armature_is_editmode_get")
      .editable(false)
      .label("Is Editmode")
      .description("True when used in editmode");

  RNA_define_lib_overridable(false);
}

static void rna_def_bonecollection(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BoneCollection");
  srna.label("BoneCollection")
      .description("Bone collection in an Armature data-block")
      .path_func("rna_BoneCollection_path")
      .idprops_func("rna_BoneCollection_idprops")
      .system_idprops_func("rna_BoneCollection_system_idprops");

  srna.add_string("name")
      .sdna("name")
      .label("Name")
      .description("Unique within the Armature")
      .name_property()
      .funcs(nullptr, nullptr, "rna_BoneCollection_name_set")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .update(NC_OBJECT | ND_BONE_COLLECTION);

  srna.add_bool("is_expanded")
      .sdna("flags", BONE_COLLECTION_EXPANDED)
      .label("Expanded")
      .description("This bone collection is expanded in the bone collections tree view")
      .library_editable()
      .overridable_library()
      .funcs(nullptr, "rna_BoneCollection_is_expanded_set")
      .update(NC_OBJECT | ND_BONE_COLLECTION);

  srna.add_bool("is_visible")
      .default_value(true)
      .sdna("flags", BONE_COLLECTION_VISIBLE)
      .label("Visible")
      .description("Bones in this collection will be visible in pose/object mode")
      .library_editable()
      .overridable_library()
      .funcs(nullptr, "rna_BoneCollection_is_visible_set")
      .update(NC_OBJECT | ND_BONE_COLLECTION);

  srna.add_bool("is_visible_ancestors")
      .sdna("flags", BONE_COLLECTION_ANCESTORS_VISIBLE)
      .label("Ancestors Effectively Visible")
      .description(
          "True when all of the ancestors of this bone collection are marked as "
          "visible; always True for root bone collections")
      .editable(false);

  srna.add_bool("is_visible_effectively")
      .funcs("rna_BoneCollection_is_visible_effectively_get")
      .label("Effective Visibility")
      .description(
          "Whether this bone collection is effectively visible in the viewport. This is True when "
          "this bone collection and all of its ancestors are visible, or when it is marked as "
          "'solo'.")
      .editable(false);

  srna.add_bool("is_solo")
      .sdna("flags", BONE_COLLECTION_SOLO)
      .label("Solo")
      .description("Show only this bone collection, and others also marked as 'solo'")
      .library_editable()
      .overridable_library()
      .funcs(nullptr, "rna_BoneCollection_is_solo_set")
      .update(NC_OBJECT | ND_BONE_COLLECTION);

  srna.add_bool("is_local_override")
      .sdna("flags", BONE_COLLECTION_OVERRIDE_LIBRARY_LOCAL)
      .label("Is Local Override")
      .description("This collection was added via a library override in the current blend file")
      .editable(false);

  srna.add_bool("is_editable")
      .funcs("rna_BoneCollection_is_editable_get")
      .label("Is Editable")
      .description(
          "This collection is owned by a local Armature, or was added via a "
          "library override in the current blend file")
      .editable(false);

  srna.add_collection("bones")
      .struct_type("Bone")
      .funcs("rna_BoneCollection_bones_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_BoneCollection_bones_get")
      .no_ownership()
      .editable(false)
      .label("Bones")
      .description(
          "Bones assigned to this bone collection. In armature edit mode this "
          "will always return an empty list of bones, as the bone collection "
          "memberships are only synchronized when exiting edit mode.");

  srna.add_collection("children")
      .struct_type("BoneCollection")
      .funcs("rna_iterator_bone_collection_children_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_dereference_get",
             "rna_iterator_bone_collection_children_length",
             nullptr, /* TODO */
             nullptr /* TODO */)
      .editable(false)
      .override_no_comparison();

  srna.add_pointer("parent")
      .struct_type("BoneCollection")
      .editable()
      .override_no_comparison()
      .funcs("rna_BoneCollection_parent_get", "rna_BoneCollection_parent_set")
      .label("Parent")
      .description(
          "Parent bone collection. Note that accessing this requires a scan of "
          "all the bone collections to find the parent.");

  srna.add_int("index")
      .funcs("rna_BoneCollection_index_get")
      .editable(false)
      .override_no_comparison()
      .label("Index")
      .description(
          "Index of this bone collection in the armature.collections_all array. Note that finding "
          "this index requires a scan of all the bone collections, so do access this with care.");

  srna.add_int("child_number")
      .override_no_comparison()
      .funcs("rna_BoneCollection_child_number_get", "rna_BoneCollection_child_number_set")
      .label("Child Number")
      .description(
          "Index of this collection into its parent's list of children. Note that finding "
          "this index requires a scan of all the bone collections, so do access this with care.");

  RNA_api_bonecollection(srna);
}

void RNA_def_armature(BlenderRNA *brna)
{
  rna_def_bonecolor(brna);
  rna_def_bonecollection(brna);
  rna_def_armature(brna);
  rna_def_bone(brna);
  rna_def_edit_bone(brna);
}

}  // namespace blender

#endif
