/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "BLT_translation.hh"

#include "DNA_windowmanager_types.h"
#include "DNA_xr_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "WM_types.hh"

#include "rna_internal.hh"

#ifdef RNA_RUNTIME

#  include "BLI_listbase.hh"
#  include "BLI_math_rotation_c.hh"
#  include "BLI_math_vector_c.hh"
#  include "BLI_string.hh"

#  include "BKE_context.hh"
#  include "BKE_main.hh"

#  include "WM_api.hh"

namespace blender {

/* -------------------------------------------------------------------- */

#  ifdef WITH_XR_OPENXR
static wmXrData *rna_XrSession_wm_xr_data_get(PointerRNA *ptr)
{
  /* Callers could also get XrSessionState pointer through ptr->data, but prefer if we just
   * consistently pass wmXrData pointers to the WM_xr_xxx() API. */

  BLI_assert(ELEM(ptr->type, RNA_XrSessionSettings, RNA_XrSessionState, RNA_XrViewfinderState));

  wmWindowManager *wm = (wmWindowManager *)ptr->owner_id;
  BLI_assert(wm && (GS(wm->id.name) == ID_WM));

  return &wm->xr;
}
#  endif

/* -------------------------------------------------------------------- */
/** \name XR Action Map
 * \{ */

static XrComponentPath *rna_XrComponentPath_new(XrActionMapBinding *amb, const char *path_str)
{
#  ifdef WITH_XR_OPENXR
  XrComponentPath *component_path = MEM_new<XrComponentPath>(__func__);
  STRNCPY(component_path->path, path_str);
  BLI_addtail(&amb->component_paths, component_path);
  return component_path;
#  else
  UNUSED_VARS(amb, path_str);
  return nullptr;
#  endif
}

static void rna_XrComponentPath_remove(XrActionMapBinding *amb, PointerRNA *component_path_ptr)
{
#  ifdef WITH_XR_OPENXR
  XrComponentPath *component_path = static_cast<XrComponentPath *>(component_path_ptr->data);
  int idx = BLI_findindex(&amb->component_paths, component_path);
  if (idx != -1) {
    BLI_freelinkN(&amb->component_paths, component_path);
  }
  component_path_ptr->invalidate();
#  else
  UNUSED_VARS(amb, component_path_ptr);
#  endif
}

static XrComponentPath *rna_XrComponentPath_find(XrActionMapBinding *amb, const char *path_str)
{
#  ifdef WITH_XR_OPENXR
  return static_cast<XrComponentPath *>(
      BLI_findstring(&amb->component_paths, path_str, offsetof(XrComponentPath, path)));
#  else
  UNUSED_VARS(amb, path_str);
  return nullptr;
#  endif
}

static XrActionMapBinding *rna_XrActionMapBinding_new(XrActionMapItem *ami,
                                                      const char *name,
                                                      bool replace_existing)
{
#  ifdef WITH_XR_OPENXR
  return WM_xr_actionmap_binding_new(ami, name, replace_existing);
#  else
  UNUSED_VARS(ami, name, replace_existing);
  return nullptr;
#  endif
}

static XrActionMapBinding *rna_XrActionMapBinding_new_from_binding(XrActionMapItem *ami,
                                                                   XrActionMapBinding *amb_src)
{
#  ifdef WITH_XR_OPENXR
  return WM_xr_actionmap_binding_add_copy(ami, amb_src);
#  else
  UNUSED_VARS(ami, amb_src);
  return nullptr;
#  endif
}

static void rna_XrActionMapBinding_remove(XrActionMapItem *ami,
                                          ReportList *reports,
                                          PointerRNA *amb_ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapBinding *amb = static_cast<XrActionMapBinding *>(amb_ptr->data);
  if (WM_xr_actionmap_binding_remove(ami, amb) == false) {
    BKE_reportf(reports,
                RPT_ERROR,
                "ActionMapBinding '%s' cannot be removed from '%s'",
                amb->name,
                ami->name);
    return;
  }
  amb_ptr->invalidate();
#  else
  UNUSED_VARS(ami, reports, amb_ptr);
#  endif
}

static XrActionMapBinding *rna_XrActionMapBinding_find(XrActionMapItem *ami, const char *name)
{
#  ifdef WITH_XR_OPENXR
  return WM_xr_actionmap_binding_find(ami, name);
#  else
  UNUSED_VARS(ami, name);
  return nullptr;
#  endif
}

static void rna_XrActionMapBinding_component_paths_begin(CollectionPropertyIterator *iter,
                                                         PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapBinding *amb = (XrActionMapBinding *)ptr->data;
  rna_iterator_listbase_begin(iter, ptr, &amb->component_paths, nullptr);
#  else
  UNUSED_VARS(iter, ptr);
#  endif
}

static int rna_XrActionMapBinding_component_paths_length(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapBinding *amb = (XrActionMapBinding *)ptr->data;
  return amb->component_paths.count();
#  else
  UNUSED_VARS(ptr);
  return 0;
#  endif
}

static int rna_XrActionMapBinding_axis0_region_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapBinding *amb = static_cast<XrActionMapBinding *>(ptr->data);
  if ((amb->axis_flag & XR_AXIS0_POS) != 0) {
    return XR_AXIS0_POS;
  }
  if ((amb->axis_flag & XR_AXIS0_NEG) != 0) {
    return XR_AXIS0_NEG;
  }
#  else
  UNUSED_VARS(ptr);
#  endif
  return 0;
}

static void rna_XrActionMapBinding_axis0_region_set(PointerRNA *ptr, int value)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapBinding *amb = static_cast<XrActionMapBinding *>(ptr->data);
  amb->axis_flag &= ~(XR_AXIS0_POS | XR_AXIS0_NEG);
  amb->axis_flag |= eXrAxisFlag(value);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static int rna_XrActionMapBinding_axis1_region_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapBinding *amb = static_cast<XrActionMapBinding *>(ptr->data);
  if ((amb->axis_flag & XR_AXIS1_POS) != 0) {
    return XR_AXIS1_POS;
  }
  if ((amb->axis_flag & XR_AXIS1_NEG) != 0) {
    return XR_AXIS1_NEG;
  }
#  else
  UNUSED_VARS(ptr);
#  endif
  return 0;
}

static void rna_XrActionMapBinding_axis1_region_set(PointerRNA *ptr, int value)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapBinding *amb = static_cast<XrActionMapBinding *>(ptr->data);
  amb->axis_flag &= ~(XR_AXIS1_POS | XR_AXIS1_NEG);
  amb->axis_flag |= eXrAxisFlag(value);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static void rna_XrActionMapBinding_name_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  wmWindowManager *wm = bmain->wm.first();
  if (wm && wm->xr.runtime) {
    ListBaseT<XrActionMap> *actionmaps = WM_xr_actionmaps_get(wm->xr.runtime);
    short idx = WM_xr_actionmap_selected_index_get(wm->xr.runtime);
    XrActionMap *actionmap = static_cast<XrActionMap *>(BLI_findlink(actionmaps, idx));
    if (actionmap) {
      XrActionMapItem *ami = static_cast<XrActionMapItem *>(
          BLI_findlink(&actionmap->items, actionmap->selitem));
      if (ami) {
        XrActionMapBinding *amb = static_cast<XrActionMapBinding *>(ptr->data);
        WM_xr_actionmap_binding_ensure_unique(ami, amb);
      }
    }
  }
#  else
  UNUSED_VARS(bmain, ptr);
#  endif
}

static XrUserPath *rna_XrUserPath_new(XrActionMapItem *ami, const char *path_str)
{
#  ifdef WITH_XR_OPENXR
  XrUserPath *user_path = MEM_new<XrUserPath>(__func__);
  STRNCPY(user_path->path, path_str);
  BLI_addtail(&ami->user_paths, user_path);
  return user_path;
#  else
  UNUSED_VARS(ami, path_str);
  return nullptr;
#  endif
}

static void rna_XrUserPath_remove(XrActionMapItem *ami, PointerRNA *user_path_ptr)
{
#  ifdef WITH_XR_OPENXR
  XrUserPath *user_path = static_cast<XrUserPath *>(user_path_ptr->data);
  int idx = BLI_findindex(&ami->user_paths, user_path);
  if (idx != -1) {
    BLI_freelinkN(&ami->user_paths, user_path);
  }
  user_path_ptr->invalidate();
#  else
  UNUSED_VARS(ami, user_path_ptr);
#  endif
}

static XrUserPath *rna_XrUserPath_find(XrActionMapItem *ami, const char *path_str)
{
#  ifdef WITH_XR_OPENXR
  return static_cast<XrUserPath *>(
      BLI_findstring(&ami->user_paths, path_str, offsetof(XrUserPath, path)));
#  else
  UNUSED_VARS(ami, path_str);
  return nullptr;
#  endif
}

static XrActionMapItem *rna_XrActionMapItem_new(XrActionMap *am,
                                                const char *name,
                                                bool replace_existing)
{
#  ifdef WITH_XR_OPENXR
  return WM_xr_actionmap_item_new(am, name, replace_existing);
#  else
  UNUSED_VARS(am, name, replace_existing);
  return nullptr;
#  endif
}

static XrActionMapItem *rna_XrActionMapItem_new_from_item(XrActionMap *am,
                                                          XrActionMapItem *ami_src)
{
#  ifdef WITH_XR_OPENXR
  return WM_xr_actionmap_item_add_copy(am, ami_src);
#  else
  UNUSED_VARS(am, ami_src);
  return nullptr;
#  endif
}

static void rna_XrActionMapItem_remove(XrActionMap *am, ReportList *reports, PointerRNA *ami_ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = static_cast<XrActionMapItem *>(ami_ptr->data);
  if (WM_xr_actionmap_item_remove(am, ami) == false) {
    BKE_reportf(
        reports, RPT_ERROR, "ActionMapItem '%s' cannot be removed from '%s'", ami->name, am->name);
    return;
  }
  ami_ptr->invalidate();
#  else
  UNUSED_VARS(am, reports, ami_ptr);
#  endif
}

static XrActionMapItem *rna_XrActionMapItem_find(XrActionMap *am, const char *name)
{
#  ifdef WITH_XR_OPENXR
  return WM_xr_actionmap_item_find(am, name);
#  else
  UNUSED_VARS(am, name);
  return nullptr;
#  endif
}

static void rna_XrActionMapItem_user_paths_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = (XrActionMapItem *)ptr->data;
  rna_iterator_listbase_begin(iter, ptr, &ami->user_paths, nullptr);
#  else
  UNUSED_VARS(iter, ptr);
#  endif
}

static int rna_XrActionMapItem_user_paths_length(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = (XrActionMapItem *)ptr->data;
  return ami->user_paths.count();
#  else
  UNUSED_VARS(ptr);
  return 0;
#  endif
}

static void rna_XrActionMapItem_op_name_get(PointerRNA *ptr, char *value)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = static_cast<XrActionMapItem *>(ptr->data);
  if (ami->op[0]) {
    if (ami->op_properties_ptr) {
      wmOperatorType *ot = WM_operatortype_find(ami->op, 1);
      if (ot) {
        strcpy(value, WM_operatortype_name(ot, ami->op_properties_ptr).c_str());
        return;
      }
    }
    strcpy(value, ami->op);
    return;
  }
#  else
  UNUSED_VARS(ptr);
#  endif
  value[0] = '\0';
}

static int rna_XrActionMapItem_op_name_length(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = static_cast<XrActionMapItem *>(ptr->data);
  if (ami->op[0]) {
    if (ami->op_properties_ptr) {
      wmOperatorType *ot = WM_operatortype_find(ami->op, 1);
      if (ot) {
        return strlen(WM_operatortype_name(ot, ami->op_properties_ptr).c_str());
      }
    }
    return strlen(ami->op);
  }
#  else
  UNUSED_VARS(ptr);
#  endif
  return 0;
}

static PointerRNA rna_XrActionMapItem_op_properties_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = static_cast<XrActionMapItem *>(ptr->data);
  if (ami->op_properties_ptr) {
    return *(ami->op_properties_ptr);
  }
#  else
  UNUSED_VARS(ptr);
#  endif
  return {};
}

static bool rna_XrActionMapItem_bimanual_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = static_cast<XrActionMapItem *>(ptr->data);
  if ((ami->action_flag & XR_ACTION_BIMANUAL) != 0) {
    return true;
  }
#  else
  UNUSED_VARS(ptr);
#  endif
  return false;
}

static void rna_XrActionMapItem_bimanual_set(PointerRNA *ptr, bool value)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = static_cast<XrActionMapItem *>(ptr->data);
  SET_FLAG_FROM_TEST(ami->action_flag, value, XR_ACTION_BIMANUAL);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static bool rna_XrActionMapItem_haptic_match_user_paths_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = static_cast<XrActionMapItem *>(ptr->data);
  if ((ami->haptic_flag & XR_HAPTIC_MATCHUSERPATHS) != 0) {
    return true;
  }
#  else
  UNUSED_VARS(ptr);
#  endif
  return false;
}

static void rna_XrActionMapItem_haptic_match_user_paths_set(PointerRNA *ptr, bool value)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = static_cast<XrActionMapItem *>(ptr->data);
  SET_FLAG_FROM_TEST(ami->haptic_flag, value, XR_HAPTIC_MATCHUSERPATHS);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static int rna_XrActionMapItem_haptic_mode_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = static_cast<XrActionMapItem *>(ptr->data);
  if ((ami->haptic_flag & XR_HAPTIC_RELEASE) != 0) {
    return ((ami->haptic_flag & XR_HAPTIC_PRESS) != 0) ? (XR_HAPTIC_PRESS | XR_HAPTIC_RELEASE) :
                                                         XR_HAPTIC_RELEASE;
  }
  if ((ami->haptic_flag & XR_HAPTIC_REPEAT) != 0) {
    return XR_HAPTIC_REPEAT;
  }
#  else
  UNUSED_VARS(ptr);
#  endif
  return XR_HAPTIC_PRESS;
}

static void rna_XrActionMapItem_haptic_mode_set(PointerRNA *ptr, int value)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = static_cast<XrActionMapItem *>(ptr->data);
  ami->haptic_flag &= ~(XR_HAPTIC_PRESS | XR_HAPTIC_RELEASE | XR_HAPTIC_REPEAT);
  ami->haptic_flag |= eXrHapticFlag(value);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static bool rna_XrActionMapItem_pose_is_controller_grip_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = static_cast<XrActionMapItem *>(ptr->data);
  if ((ami->pose_flag & XR_POSE_GRIP) != 0) {
    return true;
  }
#  else
  UNUSED_VARS(ptr);
#  endif
  return false;
}

static void rna_XrActionMapItem_pose_is_controller_grip_set(PointerRNA *ptr, bool value)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = static_cast<XrActionMapItem *>(ptr->data);
  SET_FLAG_FROM_TEST(ami->pose_flag, value, XR_POSE_GRIP);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static bool rna_XrActionMapItem_pose_is_controller_aim_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = static_cast<XrActionMapItem *>(ptr->data);
  if ((ami->pose_flag & XR_POSE_AIM) != 0) {
    return true;
  }
#  else
  UNUSED_VARS(ptr);
#  endif
  return false;
}

static void rna_XrActionMapItem_pose_is_controller_aim_set(PointerRNA *ptr, bool value)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = static_cast<XrActionMapItem *>(ptr->data);
  SET_FLAG_FROM_TEST(ami->pose_flag, value, XR_POSE_AIM);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static void rna_XrActionMapItem_bindings_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = (XrActionMapItem *)ptr->data;
  rna_iterator_listbase_begin(iter, ptr, &ami->bindings, nullptr);
#  else
  UNUSED_VARS(iter, ptr);
#  endif
}

static int rna_XrActionMapItem_bindings_length(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = (XrActionMapItem *)ptr->data;
  return ami->bindings.count();
#  else
  UNUSED_VARS(ptr);
  return 0;
#  endif
}

static void rna_XrActionMapItem_name_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  wmWindowManager *wm = bmain->wm.first();
  if (wm && wm->xr.runtime) {
    ListBaseT<XrActionMap> *actionmaps = WM_xr_actionmaps_get(wm->xr.runtime);
    short idx = WM_xr_actionmap_selected_index_get(wm->xr.runtime);
    XrActionMap *actionmap = static_cast<XrActionMap *>(BLI_findlink(actionmaps, idx));
    if (actionmap) {
      XrActionMapItem *ami = static_cast<XrActionMapItem *>(ptr->data);
      WM_xr_actionmap_item_ensure_unique(actionmap, ami);
    }
  }
#  else
  UNUSED_VARS(bmain, ptr);
#  endif
}

static void rna_XrActionMapItem_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMapItem *ami = static_cast<XrActionMapItem *>(ptr->data);
  WM_xr_actionmap_item_properties_update_ot(ami);
#  else
  UNUSED_VARS(ptr);
#  endif
}

static XrActionMap *rna_XrActionMap_new(PointerRNA *ptr, const char *name, bool replace_existing)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  return WM_xr_actionmap_new(xr->runtime, name, replace_existing);
#  else
  UNUSED_VARS(ptr, name, replace_existing);
  return nullptr;
#  endif
}

static XrActionMap *rna_XrActionMap_new_from_actionmap(PointerRNA *ptr, XrActionMap *am_src)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  return WM_xr_actionmap_add_copy(xr->runtime, am_src);
#  else
  UNUSED_VARS(ptr, am_src);
  return nullptr;
#  endif
}

static void rna_XrActionMap_remove(ReportList *reports, PointerRNA *ptr, PointerRNA *actionmap_ptr)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  XrActionMap *actionmap = static_cast<XrActionMap *>(actionmap_ptr->data);
  if (WM_xr_actionmap_remove(xr->runtime, actionmap) == false) {
    BKE_reportf(reports, RPT_ERROR, "ActionMap '%s' cannot be removed", actionmap->name);
    return;
  }
  actionmap_ptr->invalidate();
#  else
  UNUSED_VARS(ptr, reports, actionmap_ptr);
#  endif
}

static XrActionMap *rna_XrActionMap_find(PointerRNA *ptr, const char *name)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  return WM_xr_actionmap_find(xr->runtime, name);
#  else
  UNUSED_VARS(ptr, name);
  return nullptr;
#  endif
}

static void rna_XrActionMap_items_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMap *actionmap = (XrActionMap *)ptr->data;
  rna_iterator_listbase_begin(iter, ptr, &actionmap->items, nullptr);
#  else
  UNUSED_VARS(iter, ptr);
#  endif
}

static int rna_XrActionMap_items_length(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  XrActionMap *actionmap = (XrActionMap *)ptr->data;
  return actionmap->items.count();
#  else
  UNUSED_VARS(ptr);
  return 0;
#  endif
}

static void rna_XrActionMap_name_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  wmWindowManager *wm = bmain->wm.first();
  if (wm && wm->xr.runtime) {
    XrActionMap *actionmap = static_cast<XrActionMap *>(ptr->data);
    WM_xr_actionmap_ensure_unique(wm->xr.runtime, actionmap);
  }
#  else
  UNUSED_VARS(bmain, ptr);
#  endif
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name XR Session Settings
 * \{ */

static bool rna_XrSessionSettings_use_positional_tracking_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  return (xr->session_settings.flag & XR_SESSION_USE_POSITION_TRACKING) != 0;
#  else
  UNUSED_VARS(ptr);
  return false;
#  endif
}

static void rna_XrSessionSettings_use_positional_tracking_set(PointerRNA *ptr, bool value)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  SET_FLAG_FROM_TEST(xr->session_settings.flag, value, XR_SESSION_USE_POSITION_TRACKING);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static bool rna_XrSessionSettings_use_absolute_tracking_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  return (xr->session_settings.flag & XR_SESSION_USE_ABSOLUTE_TRACKING) != 0;
#  else
  UNUSED_VARS(ptr);
  return false;
#  endif
}

static void rna_XrSessionSettings_use_absolute_tracking_set(PointerRNA *ptr, bool value)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  SET_FLAG_FROM_TEST(xr->session_settings.flag, value, XR_SESSION_USE_ABSOLUTE_TRACKING);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static int rna_XrSessionSettings_icon_from_show_object_viewport_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  return rna_object_type_visibility_icon_get_common(
      xr->session_settings.object_type_exclude_viewport,
#    if 0
      /* For the future when selection in VR is reliably supported. */
      &xr->session_settings.object_type_exclude_select
#    else
      nullptr
#    endif
  );
#  else
  UNUSED_VARS(ptr);
  return ICON_NONE;
#  endif
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name XR Session State
 * \{ */

static bool rna_XrSessionState_is_running(bContext *C)
{
#  ifdef WITH_XR_OPENXR
  const wmWindowManager *wm = CTX_wm_manager(C);
  return WM_xr_session_exists(&wm->xr);
#  else
  UNUSED_VARS(C);
  return false;
#  endif
}

static void rna_XrSessionState_runtime_name_get(PointerRNA *ptr, char *r_value)
{
#  ifdef WITH_XR_OPENXR
  /* The RNA buffer is only sized for the string, not XR_MAX_RUNTIME_NAME_SIZE. */
  char name[128]; /* XR_MAX_RUNTIME_NAME_SIZE */
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_runtime_name_get(xr, name);
  strcpy(r_value, name);
#  else
  UNUSED_VARS(ptr);
  r_value[0] = '\0';
#  endif
}

static int rna_XrSessionState_runtime_name_length(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  char name[128]; /* XR_MAX_RUNTIME_NAME_SIZE */
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_runtime_name_get(xr, name);
  return strlen(name);
#  else
  UNUSED_VARS(ptr);
  return 0;
#  endif
}

static void rna_XrSessionState_reset_to_base_pose(bContext *C)
{
#  ifdef WITH_XR_OPENXR
  wmWindowManager *wm = CTX_wm_manager(C);
  WM_xr_session_base_pose_reset(&wm->xr);
#  else
  UNUSED_VARS(C);
#  endif
}

static bool rna_XrSessionState_action_set_create(bContext *C, XrActionMap *actionmap)
{
#  ifdef WITH_XR_OPENXR
  wmWindowManager *wm = CTX_wm_manager(C);
  return WM_xr_action_set_create(&wm->xr, actionmap->name);
#  else
  UNUSED_VARS(C, actionmap);
  return false;
#  endif
}

static bool rna_XrSessionState_action_create(bContext *C,
                                             XrActionMap *actionmap,
                                             XrActionMapItem *ami)
{
#  ifdef WITH_XR_OPENXR
  wmWindowManager *wm = CTX_wm_manager(C);
  if (ami->user_paths.is_empty()) {
    return false;
  }

  const bool is_float_action = ELEM(ami->type, XR_FLOAT_INPUT, XR_VECTOR2F_INPUT);
  const bool is_button_action = (is_float_action || ami->type == XR_BOOLEAN_INPUT);
  wmOperatorType *ot = nullptr;
  IDProperty *op_properties = nullptr;
  int64_t haptic_duration_msec;

  if (is_button_action) {
    if (ami->op[0]) {
      char idname[OP_MAX_TYPENAME];
      WM_operator_bl_idname(idname, ami->op);
      ot = WM_operatortype_find(idname, true);
      if (ot) {
        op_properties = ami->op_properties;
      }
    }

    haptic_duration_msec = int64_t(ami->haptic_duration * 1000.0f);
  }

  return WM_xr_action_create(&wm->xr,
                             actionmap->name,
                             ami->name,
                             eXrActionType(ami->type),
                             &ami->user_paths,
                             ot,
                             op_properties,
                             is_button_action ? ami->haptic_name : nullptr,
                             is_button_action ? &haptic_duration_msec : nullptr,
                             is_button_action ? &ami->haptic_frequency : nullptr,
                             is_button_action ? &ami->haptic_amplitude : nullptr,
                             eXrOpFlag(ami->op_flag),
                             eXrActionFlag(ami->action_flag),
                             eXrHapticFlag(ami->haptic_flag));
#  else
  UNUSED_VARS(C, actionmap, ami);
  return false;
#  endif
}

static bool rna_XrSessionState_action_binding_create(bContext *C,
                                                     XrActionMap *actionmap,
                                                     XrActionMapItem *ami,
                                                     XrActionMapBinding *amb)
{
#  ifdef WITH_XR_OPENXR
  wmWindowManager *wm = CTX_wm_manager(C);
  const int count_user_paths = ami->user_paths.count();
  const int count_component_paths = amb->component_paths.count();
  if (count_user_paths < 1 || (count_user_paths != count_component_paths)) {
    return false;
  }

  const bool is_float_action = ELEM(ami->type, XR_FLOAT_INPUT, XR_VECTOR2F_INPUT);
  const bool is_button_action = (is_float_action || ami->type == XR_BOOLEAN_INPUT);
  const bool is_pose_action = (ami->type == XR_POSE_INPUT);
  float float_threshold = 0.0f;
  eXrAxisFlag axis_flag = eXrAxisFlag(0);
  wmXrPose pose = {};

  if (is_float_action) {
    float_threshold = amb->float_threshold;
  }
  if (is_button_action) {
    axis_flag = eXrAxisFlag(amb->axis_flag);
  }
  if (is_pose_action) {
    copy_v3_v3(pose.position, amb->pose_location);
    eul_to_quat(pose.orientation_quat, amb->pose_rotation);
    normalize_qt(pose.orientation_quat);
  }

  return WM_xr_action_binding_create(&wm->xr,
                                     actionmap->name,
                                     ami->name,
                                     amb->profile,
                                     &ami->user_paths,
                                     &amb->component_paths,
                                     float_threshold,
                                     axis_flag,
                                     pose);
#  else
  UNUSED_VARS(C, actionmap, ami, amb);
  return false;
#  endif
}

bool rna_XrSessionState_active_action_set_set(bContext *C, const char *action_set_name)
{
#  ifdef WITH_XR_OPENXR
  wmWindowManager *wm = CTX_wm_manager(C);
  return WM_xr_active_action_set_set(&wm->xr, action_set_name, true);
#  else
  UNUSED_VARS(C, action_set_name);
  return false;
#  endif
}

bool rna_XrSessionState_controller_pose_actions_set(bContext *C,
                                                    const char *action_set_name,
                                                    const char *grip_action_name,
                                                    const char *aim_action_name)
{
#  ifdef WITH_XR_OPENXR
  wmWindowManager *wm = CTX_wm_manager(C);
  return WM_xr_controller_pose_actions_set(
      &wm->xr, action_set_name, grip_action_name, aim_action_name);
#  else
  UNUSED_VARS(C, action_set_name, grip_action_name, aim_action_name);
  return false;
#  endif
}

void rna_XrSessionState_action_state_get(bContext *C,
                                         const char *action_set_name,
                                         const char *action_name,
                                         const char *user_path,
                                         float r_state[2])
{
#  ifdef WITH_XR_OPENXR
  wmWindowManager *wm = CTX_wm_manager(C);
  wmXrActionState state;
  if (WM_xr_action_state_get(&wm->xr, action_set_name, action_name, user_path, &state)) {
    switch (state.type) {
      case XR_BOOLEAN_INPUT:
        r_state[0] = float(state.state_boolean);
        r_state[1] = 0.0f;
        return;
      case XR_FLOAT_INPUT:
        r_state[0] = state.state_float;
        r_state[1] = 0.0f;
        return;
      case XR_VECTOR2F_INPUT:
        copy_v2_v2(r_state, state.state_vector2f);
        return;
      case XR_POSE_INPUT:
      case XR_VIBRATION_OUTPUT:
        BLI_assert_unreachable();
        break;
    }
  }
#  else
  UNUSED_VARS(C, action_set_name, action_name, user_path);
#  endif
  zero_v2(r_state);
}

bool rna_XrSessionState_haptic_action_apply(bContext *C,
                                            const char *action_set_name,
                                            const char *action_name,
                                            const char *user_path,
                                            float duration,
                                            float frequency,
                                            float amplitude)
{
#  ifdef WITH_XR_OPENXR
  wmWindowManager *wm = CTX_wm_manager(C);
  int64_t duration_msec = int64_t(duration * 1000.0f);
  return WM_xr_haptic_action_apply(&wm->xr,
                                   action_set_name,
                                   action_name,
                                   user_path[0] ? user_path : nullptr,
                                   &duration_msec,
                                   &frequency,
                                   &amplitude);
#  else
  UNUSED_VARS(C, action_set_name, action_name, user_path, duration, frequency, amplitude);
  return false;
#  endif
}

void rna_XrSessionState_haptic_action_stop(bContext *C,
                                           const char *action_set_name,
                                           const char *action_name,
                                           const char *user_path)
{
#  ifdef WITH_XR_OPENXR
  wmWindowManager *wm = CTX_wm_manager(C);
  WM_xr_haptic_action_stop(
      &wm->xr, action_set_name, action_name, user_path[0] ? user_path : nullptr);
#  else
  UNUSED_VARS(C, action_set_name, action_name, user_path);
#  endif
}

static void rna_XrSessionState_controller_grip_location_get(bContext *C,
                                                            int index,
                                                            float r_values[3])
{
#  ifdef WITH_XR_OPENXR
  const wmWindowManager *wm = CTX_wm_manager(C);
  WM_xr_session_state_controller_grip_location_get(&wm->xr, index, r_values);
#  else
  UNUSED_VARS(C, index);
  zero_v3(r_values);
#  endif
}

static void rna_XrSessionState_controller_grip_rotation_get(bContext *C,
                                                            int index,
                                                            float r_values[4])
{
#  ifdef WITH_XR_OPENXR
  const wmWindowManager *wm = CTX_wm_manager(C);
  WM_xr_session_state_controller_grip_rotation_get(&wm->xr, index, r_values);
#  else
  UNUSED_VARS(C, index);
  unit_qt(r_values);
#  endif
}

static void rna_XrSessionState_controller_aim_location_get(bContext *C,
                                                           int index,
                                                           float r_values[3])
{
#  ifdef WITH_XR_OPENXR
  const wmWindowManager *wm = CTX_wm_manager(C);
  WM_xr_session_state_controller_aim_location_get(&wm->xr, index, r_values);
#  else
  UNUSED_VARS(C, index);
  zero_v3(r_values);
#  endif
}

static void rna_XrSessionState_controller_aim_rotation_get(bContext *C,
                                                           int index,
                                                           float r_values[4])
{
#  ifdef WITH_XR_OPENXR
  const wmWindowManager *wm = CTX_wm_manager(C);
  WM_xr_session_state_controller_aim_rotation_get(&wm->xr, index, r_values);
#  else
  UNUSED_VARS(C, index);
  unit_qt(r_values);
#  endif
}

static void rna_XrSessionState_viewer_pose_location_get(PointerRNA *ptr, float *r_values)
{
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_viewer_pose_location_get(xr, r_values);
#  else
  UNUSED_VARS(ptr);
  zero_v3(r_values);
#  endif
}

static void rna_XrSessionState_viewer_pose_rotation_get(PointerRNA *ptr, float *r_values)
{
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_viewer_pose_rotation_get(xr, r_values);
#  else
  UNUSED_VARS(ptr);
  unit_qt(r_values);
#  endif
}

static PointerRNA rna_XrSessionState_viewfinder_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  wmXrViewfinderState *viewfinder = WM_xr_session_state_viewfinder_handle_get(xr);
  return RNA_pointer_create_discrete(ptr->owner_id, RNA_XrViewfinderState, viewfinder);
#  else
  UNUSED_VARS(ptr);
  return {};
#  endif
}

static void rna_XrSessionState_viewfinder_location_get(PointerRNA *ptr, float *r_values)
{
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_viewfinder_location_get(xr, r_values);
#  else
  UNUSED_VARS(ptr);
  zero_v3(r_values);
#  endif
}

static void rna_XrSessionState_viewfinder_orientation_get(PointerRNA *ptr, float *r_values)
{
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_viewfinder_orientation_get(xr, r_values);
#  else
  UNUSED_VARS(ptr);
  unit_qt(r_values);
#  endif
}

static void rna_XrSessionState_viewfinder_trigger_flash(PointerRNA ptr)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(&ptr);
  WM_xr_session_state_viewfinder_trigger_flash(xr);
#  else
  UNUSED_VARS(ptr);
#  endif
}

static void rna_XrSessionState_viewfinder_trigger_focus_indicator(PointerRNA ptr, bool hit_success)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(&ptr);
  WM_xr_session_state_viewfinder_trigger_focus_indicator(xr, hit_success);
#  else
  UNUSED_VARS(ptr, hit_success);
#  endif
}

static void rna_XrSessionState_viewfinder_reset_view_smoothing(PointerRNA ptr)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(&ptr);
  WM_xr_session_state_viewfinder_reset_view_smoothing(xr);
#  else
  UNUSED_VARS(ptr);
#  endif
}

static bool rna_XrSessionState_viewfinder_capture_dof_enabled_get(PointerRNA *ptr)
{
  bool value;
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_viewfinder_capture_dof_enabled_get(xr, &value);
#  else
  UNUSED_VARS(ptr);
  value = 1.0f;
#  endif
  return value;
}

static void rna_XrSessionState_viewfinder_capture_dof_enabled_set(PointerRNA *ptr, bool value)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_viewfinder_capture_dof_enabled_set(xr, value);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static float rna_XrSessionState_viewfinder_capture_lens_focal_get(PointerRNA *ptr)
{
  float value;
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_viewfinder_capture_lens_focal_get(xr, &value);
#  else
  UNUSED_VARS(ptr);
  value = 1.0f;
#  endif
  return value;
}

static void rna_XrSessionState_viewfinder_capture_lens_focal_set(PointerRNA *ptr, float value)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_viewfinder_capture_lens_focal_set(xr, value);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static float rna_XrSessionState_viewfinder_capture_dof_fstop_get(PointerRNA *ptr)
{
  float value;
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_viewfinder_capture_dof_fstop_get(xr, &value);
#  else
  UNUSED_VARS(ptr);
  value = 1.0f;
#  endif
  return value;
}

static void rna_XrSessionState_viewfinder_capture_dof_fstop_set(PointerRNA *ptr, float value)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_viewfinder_capture_dof_fstop_set(xr, value);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static float rna_XrSessionState_viewfinder_capture_dof_distance_get(PointerRNA *ptr)
{
  float value;
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_viewfinder_capture_dof_distance_get(xr, &value);
#  else
  UNUSED_VARS(ptr);
  value = 1.0f;
#  endif
  return value;
}

static void rna_XrSessionState_viewfinder_capture_dof_distance_set(PointerRNA *ptr, float value)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_viewfinder_capture_dof_distance_set(xr, value);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static bool rna_XrSessionState_viewfinder_playback_show_active_capture_in_space_enabled_get(
    PointerRNA *ptr)
{
  bool value;
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_viewfinder_playback_show_active_capture_in_space_enabled_get(xr, &value);
#  else
  UNUSED_VARS(ptr);
  value = 1.0f;
#  endif
  return value;
}

static void rna_XrSessionState_viewfinder_playback_show_active_capture_in_space_enabled_set(
    PointerRNA *ptr, bool value)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_viewfinder_playback_show_active_capture_in_space_enabled_set(xr, value);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static int rna_XrSessionState_viewfinder_active_mode_get(PointerRNA *ptr)
{
  int value;
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  eXrViewfinderMode enum_value;
  WM_xr_session_state_viewfinder_active_mode_get(xr, &enum_value);
  value = static_cast<int>(enum_value);
#  else
  UNUSED_VARS(ptr);
  value = 0;
#  endif
  return value;
}

static void rna_XrSessionState_viewfinder_active_mode_set(PointerRNA *ptr, int value)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  const eXrViewfinderMode enum_value = static_cast<eXrViewfinderMode>(value);
  WM_xr_session_state_viewfinder_active_mode_set(xr, enum_value);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static int rna_XrSessionState_viewfinder_active_action_live_get(PointerRNA *ptr)
{
  int value;
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  eXrViewfinderLiveAction enum_value;
  WM_xr_session_state_viewfinder_active_action_live_get(xr, &enum_value);
  value = static_cast<int>(enum_value);
#  else
  UNUSED_VARS(ptr);
  value = 0;
#  endif
  return value;
}

static void rna_XrSessionState_viewfinder_active_action_live_set(PointerRNA *ptr, int value)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  const eXrViewfinderLiveAction enum_value = static_cast<eXrViewfinderLiveAction>(value);
  WM_xr_session_state_viewfinder_active_action_live_set(xr, enum_value);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static int rna_XrSessionState_viewfinder_active_action_playback_get(PointerRNA *ptr)
{
  int value;
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  eXrViewfinderPlaybackAction enum_value;
  WM_xr_session_state_viewfinder_active_action_playback_get(xr, &enum_value);
  value = static_cast<int>(enum_value);
#  else
  UNUSED_VARS(ptr);
  value = 0;
#  endif
  return value;
}

static void rna_XrSessionState_viewfinder_active_action_playback_set(PointerRNA *ptr, int value)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  const eXrViewfinderPlaybackAction enum_value = static_cast<eXrViewfinderPlaybackAction>(value);
  WM_xr_session_state_viewfinder_active_action_playback_set(xr, enum_value);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static int rna_XrSessionState_viewfinder_active_action_confirm_get(PointerRNA *ptr)
{
  int value;
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  eXrViewfinderConfirmAction enum_value;
  WM_xr_session_state_viewfinder_active_action_confirm_get(xr, &enum_value);
  value = static_cast<int>(enum_value);
#  else
  UNUSED_VARS(ptr);
  value = 0;
#  endif
  return value;
}

static void rna_XrSessionState_viewfinder_active_action_confirm_set(PointerRNA *ptr, int value)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  const eXrViewfinderConfirmAction enum_value = static_cast<eXrViewfinderConfirmAction>(value);
  WM_xr_session_state_viewfinder_active_action_confirm_set(xr, enum_value);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static void rna_XrSessionState_nav_location_get(PointerRNA *ptr, float *r_values)
{
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_nav_location_get(xr, r_values);
#  else
  UNUSED_VARS(ptr);
  zero_v3(r_values);
#  endif
}

static void rna_XrSessionState_nav_location_set(PointerRNA *ptr, const float *values)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_nav_location_set(xr, values);
#  else
  UNUSED_VARS(ptr, values);
#  endif
}

static void rna_XrSessionState_nav_rotation_get(PointerRNA *ptr, float *r_values)
{
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_nav_rotation_get(xr, r_values);
#  else
  UNUSED_VARS(ptr);
  unit_qt(r_values);
#  endif
}

static void rna_XrSessionState_nav_rotation_set(PointerRNA *ptr, const float *values)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_nav_rotation_set(xr, values);
#  else
  UNUSED_VARS(ptr, values);
#  endif
}

static float rna_XrSessionState_nav_scale_get(PointerRNA *ptr)
{
  float value;
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_nav_scale_get(xr, &value);
#  else
  UNUSED_VARS(ptr);
  value = 1.0f;
#  endif
  return value;
}

static void rna_XrSessionState_nav_scale_set(PointerRNA *ptr, float value)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_nav_scale_set(xr, value);
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static float rna_XrSessionState_viewer_scale_get(PointerRNA *ptr)
{
  float value;
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_session_state_viewer_scale_get(xr, &value);
#  else
  UNUSED_VARS(ptr);
  value = 1.0f;
#  endif
  return value;
}

static void rna_XrSessionState_actionmaps_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  ListBaseT<XrActionMap> *lb = WM_xr_actionmaps_get(xr->runtime);
  rna_iterator_listbase_begin(iter, ptr, lb, nullptr);
#  else
  UNUSED_VARS(iter, ptr);
#  endif
}

static int rna_XrSessionState_actionmaps_length(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  ListBaseT<XrActionMap> *lb = WM_xr_actionmaps_get(xr->runtime);
  return lb->count();
#  else
  UNUSED_VARS(ptr);
  return 0;
#  endif
}

static int rna_XrSessionState_active_actionmap_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  return WM_xr_actionmap_active_index_get(xr->runtime);
#  else
  UNUSED_VARS(ptr);
  return -1;
#  endif
}

static void rna_XrSessionState_active_actionmap_set(PointerRNA *ptr, int value)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_actionmap_active_index_set(xr->runtime, short(value));
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

static int rna_XrSessionState_selected_actionmap_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  const wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  return WM_xr_actionmap_selected_index_get(xr->runtime);
#  else
  UNUSED_VARS(ptr);
  return -1;
#  endif
}

static void rna_XrSessionState_selected_actionmap_set(PointerRNA *ptr, int value)
{
#  ifdef WITH_XR_OPENXR
  wmXrData *xr = rna_XrSession_wm_xr_data_get(ptr);
  WM_xr_actionmap_selected_index_set(xr->runtime, short(value));
#  else
  UNUSED_VARS(ptr, value);
#  endif
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name XR Event Data
 * \{ */

static void rna_XrEventData_action_set_get(PointerRNA *ptr, char *r_value)
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  strcpy(r_value, data->action_set);
#  else
  UNUSED_VARS(ptr);
  r_value[0] = '\0';
#  endif
}

static int rna_XrEventData_action_set_length(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  return strlen(data->action_set);
#  else
  UNUSED_VARS(ptr);
  return 0;
#  endif
}

static void rna_XrEventData_action_get(PointerRNA *ptr, char *r_value)
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  strcpy(r_value, data->action);
#  else
  UNUSED_VARS(ptr);
  r_value[0] = '\0';
#  endif
}

static int rna_XrEventData_action_length(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  return strlen(data->action);
#  else
  UNUSED_VARS(ptr);
  return 0;
#  endif
}

static void rna_XrEventData_user_path_get(PointerRNA *ptr, char *r_value)
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  strcpy(r_value, data->user_path);
#  else
  UNUSED_VARS(ptr);
  r_value[0] = '\0';
#  endif
}

static int rna_XrEventData_user_path_length(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  return strlen(data->user_path);
#  else
  UNUSED_VARS(ptr);
  return 0;
#  endif
}

static void rna_XrEventData_user_path_other_get(PointerRNA *ptr, char *r_value)
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  strcpy(r_value, data->user_path_other);
#  else
  UNUSED_VARS(ptr);
  r_value[0] = '\0';
#  endif
}

static int rna_XrEventData_user_path_other_length(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  return strlen(data->user_path_other);
#  else
  UNUSED_VARS(ptr);
  return 0;
#  endif
}

static int rna_XrEventData_type_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  return data->type;
#  else
  UNUSED_VARS(ptr);
  return 0;
#  endif
}

static void rna_XrEventData_state_get(PointerRNA *ptr, float r_values[2])
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  copy_v2_v2(r_values, data->state);
#  else
  UNUSED_VARS(ptr);
  zero_v2(r_values);
#  endif
}

static void rna_XrEventData_state_other_get(PointerRNA *ptr, float r_values[2])
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  copy_v2_v2(r_values, data->state_other);
#  else
  UNUSED_VARS(ptr);
  zero_v2(r_values);
#  endif
}

static float rna_XrEventData_float_threshold_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  return data->float_threshold;
#  else
  UNUSED_VARS(ptr);
  return 0.0f;
#  endif
}

static void rna_XrEventData_controller_location_get(PointerRNA *ptr, float r_values[3])
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  copy_v3_v3(r_values, data->controller_loc);
#  else
  UNUSED_VARS(ptr);
  zero_v3(r_values);
#  endif
}

static void rna_XrEventData_controller_rotation_get(PointerRNA *ptr, float r_values[4])
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  copy_qt_qt(r_values, data->controller_rot);
#  else
  UNUSED_VARS(ptr);
  unit_qt(r_values);
#  endif
}

static void rna_XrEventData_controller_location_other_get(PointerRNA *ptr, float r_values[3])
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  copy_v3_v3(r_values, data->controller_loc_other);
#  else
  UNUSED_VARS(ptr);
  zero_v3(r_values);
#  endif
}

static void rna_XrEventData_controller_rotation_other_get(PointerRNA *ptr, float r_values[4])
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  copy_qt_qt(r_values, data->controller_rot_other);
#  else
  UNUSED_VARS(ptr);
  unit_qt(r_values);
#  endif
}

static bool rna_XrEventData_bimanual_get(PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  const wmXrActionData *data = static_cast<const wmXrActionData *>(ptr->data);
  return data->bimanual;
#  else
  UNUSED_VARS(ptr);
  return false;
#  endif
}

/** \} */

}  // namespace blender

#else /* RNA_RUNTIME */

namespace blender {

/* -------------------------------------------------------------------- */

static const EnumPropertyItem rna_enum_xr_action_types[] = {
    {XR_FLOAT_INPUT,
     "FLOAT",
     0,
     "Float",
     "Float action, representing either a digital or analog button"},
    {XR_VECTOR2F_INPUT,
     "VECTOR2D",
     0,
     "Vector2D",
     "2D float vector action, representing a thumbstick or trackpad"},
    {XR_POSE_INPUT,
     "POSE",
     0,
     "Pose",
     "3D pose action, representing a controller's location and rotation"},
    {XR_VIBRATION_OUTPUT,
     "VIBRATION",
     0,
     "Vibration",
     "Haptic vibration output action, to be applied with a duration, frequency, and amplitude"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_enum_xr_op_flags[] = {
    {XR_OP_PRESS,
     "PRESS",
     0,
     "Press",
     "Execute operator on button press (non-modal operators only)"},
    {XR_OP_RELEASE,
     "RELEASE",
     0,
     "Release",
     "Execute operator on button release (non-modal operators only)"},
    {XR_OP_MODAL, "MODAL", 0, "Modal", "Use modal execution (modal operators only)"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_enum_xr_haptic_flags[] = {
    {XR_HAPTIC_PRESS, "PRESS", 0, "Press", "Apply haptics on button press"},
    {XR_HAPTIC_RELEASE, "RELEASE", 0, "Release", "Apply haptics on button release"},
    {XR_HAPTIC_PRESS | XR_HAPTIC_RELEASE,
     "PRESS_RELEASE",
     0,
     "Press Release",
     "Apply haptics on button press and release"},
    {XR_HAPTIC_REPEAT,
     "REPEAT",
     0,
     "Repeat",
     "Apply haptics repeatedly for the duration of the button press"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_enum_xr_axis0_flags[] = {
    {0, "ANY", 0, "Any", "Use any axis region for operator execution"},
    {XR_AXIS0_POS,
     "POSITIVE",
     0,
     "Positive",
     "Use positive axis region only for operator execution"},
    {XR_AXIS0_NEG,
     "NEGATIVE",
     0,
     "Negative",
     "Use negative axis region only for operator execution"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_enum_xr_axis1_flags[] = {
    {0, "ANY", 0, "Any", "Use any axis region for operator execution"},
    {XR_AXIS1_POS,
     "POSITIVE",
     0,
     "Positive",
     "Use positive axis region only for operator execution"},
    {XR_AXIS1_NEG,
     "NEGATIVE",
     0,
     "Negative",
     "Use negative axis region only for operator execution"},
    {0, nullptr, 0, nullptr, nullptr},
};

/* -------------------------------------------------------------------- */
/** \name XR Action Map
 * \{ */

static void rna_def_xr_component_paths(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("XrComponentPaths");
  rna::StructBuilder srna = rna::add_struct(brna, "XrComponentPaths");
  srna.sdna("XrActionMapBinding")
      .label("XR Component Paths")
      .description("Collection of OpenXR component paths");

  rna::FunctionBuilder func = srna.add_function("new", "rna_XrComponentPath_new");
  func.add_string("path")
      .label("Path")
      .description("OpenXR component path")
      .maxlength(XR_MAX_COMPONENT_PATH_LENGTH)
      .required();
  func.add_pointer("component_path")
      .struct_type("XrComponentPath")
      .label("Component Path")
      .description("Added component path")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_XrComponentPath_remove");
  func.add_pointer("component_path")
      .struct_type("XrComponentPath")
      .label("Component Path")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("find", "rna_XrComponentPath_find");
  func.add_string("path")
      .label("Path")
      .description("OpenXR component path")
      .maxlength(XR_MAX_COMPONENT_PATH_LENGTH)
      .required();
  func.add_pointer("component_path")
      .struct_type("XrComponentPath")
      .label("Component Path")
      .description("The component path with the given path")
      .function_return();
}

static void rna_def_xr_actionmap_bindings(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("XrActionMapBindings");
  rna::StructBuilder srna = rna::add_struct(brna, "XrActionMapBindings");
  srna.sdna("XrActionMapItem")
      .label("XR Action Map Bindings")
      .description("Collection of XR action map bindings");

  rna::FunctionBuilder func = srna.add_function("new", "rna_XrActionMapBinding_new");
  func.add_string("name").label("Name of the action map binding").maxlength(MAX_NAME).required();
  func.add_bool("replace_existing")
      .label("Replace Existing")
      .description("Replace any existing binding with the same name")
      .default_value(true)
      .required();
  func.add_pointer("binding")
      .struct_type("XrActionMapBinding")
      .label("Binding")
      .description("Added action map binding")
      .never_null()
      .function_return();

  func = srna.add_function("new_from_binding", "rna_XrActionMapBinding_new_from_binding");
  func.add_pointer("binding")
      .struct_type("XrActionMapBinding")
      .label("Binding")
      .description("Binding to use as a reference")
      .never_null()
      .required();
  func.add_pointer("result")
      .struct_type("XrActionMapBinding")
      .label("Binding")
      .description("Added action map binding")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_XrActionMapBinding_remove");
  func.use_reports();
  func.add_pointer("binding")
      .struct_type("XrActionMapBinding")
      .label("Binding")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("find", "rna_XrActionMapBinding_find");
  func.add_string("name").label("Name").maxlength(MAX_NAME).required();
  func.add_pointer("binding")
      .struct_type("XrActionMapBinding")
      .label("Binding")
      .description("The action map binding with the given name")
      .function_return();
}

static void rna_def_xr_user_paths(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("XrUserPaths");
  rna::StructBuilder srna = rna::add_struct(brna, "XrUserPaths");
  srna.sdna("XrActionMapItem")
      .label("XR User Paths")
      .description("Collection of OpenXR user paths");

  rna::FunctionBuilder func = srna.add_function("new", "rna_XrUserPath_new");
  func.add_string("path")
      .label("Path")
      .description("OpenXR user path")
      .maxlength(XR_MAX_USER_PATH_LENGTH)
      .required();
  func.add_pointer("user_path")
      .struct_type("XrUserPath")
      .label("User Path")
      .description("Added user path")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_XrUserPath_remove");
  func.add_pointer("user_path")
      .struct_type("XrUserPath")
      .label("User Path")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("find", "rna_XrUserPath_find");
  func.add_string("path")
      .label("Path")
      .description("OpenXR user path")
      .maxlength(XR_MAX_USER_PATH_LENGTH)
      .required();
  func.add_pointer("user_path")
      .struct_type("XrUserPath")
      .label("User Path")
      .description("The user path with the given path")
      .function_return();
}

static void rna_def_xr_actionmap_items(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("XrActionMapItems");
  rna::StructBuilder srna = rna::add_struct(brna, "XrActionMapItems");
  srna.sdna("XrActionMap")
      .label("XR Action Map Items")
      .description("Collection of XR action map items");

  rna::FunctionBuilder func = srna.add_function("new", "rna_XrActionMapItem_new");
  func.add_string("name").label("Name of the action map item").maxlength(MAX_NAME).required();
  func.add_bool("replace_existing")
      .label("Replace Existing")
      .description("Replace any existing item with the same name")
      .default_value(true)
      .required();
  func.add_pointer("item")
      .struct_type("XrActionMapItem")
      .label("Item")
      .description("Added action map item")
      .never_null()
      .function_return();

  func = srna.add_function("new_from_item", "rna_XrActionMapItem_new_from_item");
  func.add_pointer("item")
      .struct_type("XrActionMapItem")
      .label("Item")
      .description("Item to use as a reference")
      .never_null()
      .required();
  func.add_pointer("result")
      .struct_type("XrActionMapItem")
      .label("Item")
      .description("Added action map item")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_XrActionMapItem_remove");
  func.use_reports();
  func.add_pointer("item")
      .struct_type("XrActionMapItem")
      .label("Item")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("find", "rna_XrActionMapItem_find");
  func.add_string("name").label("Name").maxlength(MAX_NAME).required();
  func.add_pointer("item")
      .struct_type("XrActionMapItem")
      .label("Item")
      .description("The action map item with the given name")
      .function_return();
}

static void rna_def_xr_actionmaps(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("XrActionMaps");
  rna::StructBuilder srna = rna::add_struct(brna, "XrActionMaps");
  srna.label("XR Action Maps").description("Collection of XR action maps");

  rna::FunctionBuilder func = srna.add_function("new", "rna_XrActionMap_new");
  func.no_self();
  func.add_pointer("xr_session_state")
      .struct_type("XrSessionState")
      .label("XR Session State")
      .never_null()
      .required()
      .rna_pointer();
  func.add_string("name").label("Name").maxlength(MAX_NAME).required();
  func.add_bool("replace_existing")
      .label("Replace Existing")
      .description("Replace any existing actionmap with the same name")
      .default_value(true)
      .required();
  func.add_pointer("actionmap")
      .struct_type("XrActionMap")
      .label("Action Map")
      .description("Added action map")
      .never_null()
      .function_return();

  func = srna.add_function("new_from_actionmap", "rna_XrActionMap_new_from_actionmap");
  func.no_self();
  func.add_pointer("xr_session_state")
      .struct_type("XrSessionState")
      .label("XR Session State")
      .never_null()
      .required()
      .rna_pointer();
  func.add_pointer("actionmap")
      .struct_type("XrActionMap")
      .label("Action Map")
      .description("Action map to use as a reference")
      .never_null()
      .required();
  func.add_pointer("result")
      .struct_type("XrActionMap")
      .label("Action Map")
      .description("Added action map")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_XrActionMap_remove");
  func.use_reports().no_self();
  func.add_pointer("xr_session_state")
      .struct_type("XrSessionState")
      .label("XR Session State")
      .never_null()
      .required()
      .rna_pointer();
  func.add_pointer("actionmap")
      .struct_type("XrActionMap")
      .label("Action Map")
      .description("Removed action map")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("find", "rna_XrActionMap_find");
  func.no_self();
  func.add_pointer("xr_session_state")
      .struct_type("XrSessionState")
      .label("XR Session State")
      .never_null()
      .required()
      .rna_pointer();
  func.add_string("name").label("Name").maxlength(MAX_NAME).required();
  func.add_pointer("actionmap")
      .struct_type("XrActionMap")
      .label("Action Map")
      .description("The action map with the given name")
      .function_return();
}

static void rna_def_xr_actionmap(BlenderRNA *brna)
{
  PropertyRNA *prop;

  /* XrActionMap */
  rna::StructBuilder srna = rna::add_struct(brna, "XrActionMap");
  srna.sdna("XrActionMap").label("XR Action Map");

  srna.add_string("name")
      .label("Name")
      .description("Name of the action map")
      .update("rna_XrActionMap_name_update")
      .name_property();

  prop = srna.add_collection("actionmap_items")
             .sdna("items")
             .struct_type("XrActionMapItem")
             .funcs("rna_XrActionMap_items_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_iterator_listbase_get",
                    "rna_XrActionMap_items_length")
             .label("Items")
             .description(
                 "Items in the action map, mapping an XR event to an operator, pose, or haptic "
                 "output");
  rna_def_xr_actionmap_items(brna, prop);

  srna.add_int("selected_item").sdna("selitem").label("Selected Item");

  /* XrUserPath */
  srna = rna::add_struct(brna, "XrUserPath");
  srna.sdna("XrUserPath").label("XR User Path");

  srna.add_string("path")
      .maxlength(XR_MAX_USER_PATH_LENGTH)
      .label("Path")
      .description("OpenXR user path");

  /* XrActionMapItem */
  srna = rna::add_struct(brna, "XrActionMapItem");
  srna.sdna("XrActionMapItem").label("XR Action Map Item");

  srna.add_string("name")
      .label("Name")
      .description("Name of the action map item")
      .update("rna_XrActionMapItem_name_update")
      .name_property();

  srna.add_enum("type")
      .items(rna_enum_xr_action_types)
      .label("Type")
      .description("Action type")
      .update("rna_XrActionMapItem_update");

  prop = srna.add_collection("user_paths")
             .struct_type("XrUserPath")
             .funcs("rna_XrActionMapItem_user_paths_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_iterator_listbase_get",
                    "rna_XrActionMapItem_user_paths_length")
             .label("User Paths")
             .description("OpenXR user paths");
  rna_def_xr_user_paths(brna, prop);

  srna.add_string("op")
      .maxlength(OP_MAX_TYPENAME)
      .label("Operator")
      .description("Identifier of operator to call on action event")
      .update("rna_XrActionMapItem_update");

  srna.add_string("op_name")
      .editable(false)
      .label("Operator Name")
      .description("Name of operator (translated) to call on action event")
      .funcs("rna_XrActionMapItem_op_name_get", "rna_XrActionMapItem_op_name_length");

  srna.add_pointer("op_properties")
      .struct_type("OperatorProperties")
      .funcs("rna_XrActionMapItem_op_properties_get")
      .label("Operator Properties")
      .description("Properties to set when the operator is called")
      .update("rna_XrActionMapItem_update");

  srna.add_enum("op_mode")
      .sdna("op_flag")
      .items(rna_enum_xr_op_flags)
      .label("Operator Mode")
      .description("Operator execution mode");

  srna.add_bool("bimanual")
      .funcs("rna_XrActionMapItem_bimanual_get", "rna_XrActionMapItem_bimanual_set")
      .label("Bimanual")
      .description("The action depends on the states/poses of both user paths");

  srna.add_bool("pose_is_controller_grip")
      .funcs("rna_XrActionMapItem_pose_is_controller_grip_get",
             "rna_XrActionMapItem_pose_is_controller_grip_set")
      .label("Is Controller Grip")
      .description("The action poses will be used for the VR controller grips");

  srna.add_bool("pose_is_controller_aim")
      .funcs("rna_XrActionMapItem_pose_is_controller_aim_get",
             "rna_XrActionMapItem_pose_is_controller_aim_set")
      .label("Is Controller Aim")
      .description("The action poses will be used for the VR controller aims");

  srna.add_string("haptic_name")
      .label("Haptic Name")
      .description("Name of the haptic action to apply when executing this action");

  srna.add_bool("haptic_match_user_paths")
      .funcs("rna_XrActionMapItem_haptic_match_user_paths_get",
             "rna_XrActionMapItem_haptic_match_user_paths_set")
      .label("Haptic Match User Paths")
      .description("Apply haptics to the same user paths for the haptic action and this action");

  srna.add_float("haptic_duration")
      .range(0.0, FLT_MAX)
      .label("Haptic Duration")
      .description("Haptic duration in seconds. 0.0 is the minimum supported duration.");

  srna.add_float("haptic_frequency")
      .range(0.0, FLT_MAX)
      .label("Haptic Frequency")
      .description(
          "Frequency of the haptic vibration in hertz. 0.0 specifies the OpenXR "
          "runtime's default frequency.");

  srna.add_float("haptic_amplitude")
      .range(0.0, 1.0)
      .label("Haptic Amplitude")
      .description("Intensity of the haptic vibration, ranging from 0.0 to 1.0");

  srna.add_enum("haptic_mode")
      .items(rna_enum_xr_haptic_flags)
      .funcs("rna_XrActionMapItem_haptic_mode_get", "rna_XrActionMapItem_haptic_mode_set")
      .label("Haptic mode")
      .description("Haptic application mode");

  prop = srna.add_collection("bindings")
             .struct_type("XrActionMapBinding")
             .funcs("rna_XrActionMapItem_bindings_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_iterator_listbase_get",
                    "rna_XrActionMapItem_bindings_length")
             .label("Bindings")
             .description("Bindings for the action map item, mapping the action to an XR input");
  rna_def_xr_actionmap_bindings(brna, prop);

  srna.add_int("selected_binding")
      .sdna("selbinding")
      .label("Selected Binding")
      .description("Currently selected binding");

  /* XrComponentPath */
  srna = rna::add_struct(brna, "XrComponentPath");
  srna.sdna("XrComponentPath").label("XR Component Path");

  srna.add_string("path")
      .maxlength(XR_MAX_COMPONENT_PATH_LENGTH)
      .label("Path")
      .description("OpenXR component path");

  /* XrActionMapBinding */
  srna = rna::add_struct(brna, "XrActionMapBinding");
  srna.sdna("XrActionMapBinding")
      .label("XR Action Map Binding")
      .description("Binding in an XR action map item");

  srna.add_string("name")
      .label("Name")
      .description("Name of the action map binding")
      .update("rna_XrActionMapBinding_name_update")
      .name_property();

  srna.add_string("profile").maxlength(256).label("Profile").description(
      "OpenXR interaction profile path");

  prop = srna.add_collection("component_paths")
             .struct_type("XrComponentPath")
             .funcs("rna_XrActionMapBinding_component_paths_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_iterator_listbase_get",
                    "rna_XrActionMapBinding_component_paths_length")
             .label("Component Paths")
             .description("OpenXR component paths");
  rna_def_xr_component_paths(brna, prop);

  srna.add_float("threshold")
      .sdna("float_threshold")
      .range(0.0, 1.0)
      .label("Threshold")
      .description("Input threshold for button/axis actions");

  srna.add_enum("axis0_region")
      .items(rna_enum_xr_axis0_flags)
      .funcs("rna_XrActionMapBinding_axis0_region_get", "rna_XrActionMapBinding_axis0_region_set")
      .label("Axis 0 Region")
      .description("Action execution region for the first input axis");

  srna.add_enum("axis1_region")
      .items(rna_enum_xr_axis1_flags)
      .funcs("rna_XrActionMapBinding_axis1_region_get", "rna_XrActionMapBinding_axis1_region_set")
      .label("Axis 1 Region")
      .description("Action execution region for the second input axis");

  srna.add_float_array("pose_location", 3, PROP_TRANSLATION).label("Pose Location Offset");

  srna.add_float_array("pose_rotation", 3, PROP_EULER).label("Pose Rotation Offset");
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name XR Session Settings
 * \{ */

static void rna_def_xr_session_settings(BlenderRNA *brna)
{
  static const EnumPropertyItem base_pose_types[] = {
      {XR_BASE_POSE_SCENE_CAMERA,
       "SCENE_CAMERA",
       0,
       "Scene Camera",
       "Follow the active scene camera to define the VR view's base pose"},
      {XR_BASE_POSE_OBJECT,
       "OBJECT",
       0,
       "Object",
       "Follow the transformation of an object to define the VR view's base pose"},
      {XR_BASE_POSE_CUSTOM,
       "CUSTOM",
       0,
       "Custom",
       "Follow a custom transformation to define the VR view's base pose"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem controller_draw_styles[] = {
      {XR_CONTROLLER_DRAW_DARK, "DARK", 0, "Dark", "Draw dark controller"},
      {XR_CONTROLLER_DRAW_LIGHT, "LIGHT", 0, "Light", "Draw light controller"},
      {XR_CONTROLLER_DRAW_DARK_RAY,
       "DARK_RAY",
       0,
       "Dark + Ray",
       "Draw dark controller with aiming axis ray"},
      {XR_CONTROLLER_DRAW_LIGHT_RAY,
       "LIGHT_RAY",
       0,
       "Light + Ray",
       "Draw light controller with aiming axis ray"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem viewfinder_hands[] = {
      {XR_VIEWFINDER_HAND_LEFT,
       "LEFT",
       0,
       "Left",
       "Place the viewfinder on the left hand controller"},
      {XR_VIEWFINDER_HAND_RIGHT,
       "RIGHT",
       0,
       "Right",
       "Place the viewfinder on the right hand controller"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "XrSessionSettings");
  srna.label("XR Session Settings");

  srna.add_pointer("shading").never_null().label("Shading Settings").editable(false);

  srna.add_enum("base_pose_type")
      .animatable(false)
      .items(base_pose_types)
      .label("Base Pose Type")
      .description(
          "Define where the location and rotation for the VR view come from, to which "
          "translation and rotation deltas from the VR headset will be applied to")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_pointer("base_pose_object")
      .editable()
      .label("Base Pose Object")
      .description(
          "Object to take the location and rotation to which translation and "
          "rotation deltas from the VR headset will be applied to")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_float_array("base_pose_location", 3, PROP_TRANSLATION)
      .label("Base Pose Location")
      .description("Coordinates to apply translation deltas from the VR headset to")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_float("base_pose_angle", PROP_AXISANGLE)
      .label("Base Pose Angle")
      .description(
          "Rotation angle around the Z-Axis to apply the rotation deltas from the VR headset to")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_float("base_scale")
      .label("Base Scale")
      .description("Uniform base pose scale to apply to VR view")
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .default_value(1.0f)
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_bool("show_floor")
      .sdna("draw_flags", V3D_OFSDRAW_SHOW_GRIDFLOOR)
      .label("Display Grid Floor")
      .description("Show the ground plane grid")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_bool("show_passthrough")
      .sdna("draw_flags", V3D_OFSDRAW_XR_SHOW_PASSTHROUGH)
      .label("Show Passthrough")
      .description("Show the passthrough view")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_bool("show_annotation")
      .sdna("draw_flags", V3D_OFSDRAW_SHOW_ANNOTATION)
      .label("Show Annotation")
      .description("Show annotations for this view")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_bool("show_selection")
      .sdna("draw_flags", V3D_OFSDRAW_SHOW_SELECTION)
      .label("Show Selection")
      .description("Show selection outlines")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_bool("show_controllers")
      .sdna("draw_flags", V3D_OFSDRAW_XR_SHOW_CONTROLLERS)
      .label("Show Controllers")
      .description("Show VR controllers (requires VR actions for controller poses)")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_bool("show_custom_overlays")
      .sdna("draw_flags", V3D_OFSDRAW_XR_SHOW_CUSTOM_OVERLAYS)
      .label("Show Custom Overlays")
      .description("Show custom VR overlays")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_bool("show_object_extras")
      .sdna("draw_flags", V3D_OFSDRAW_SHOW_OBJECT_EXTRAS)
      .label("Show Object Extras")
      .description("Show object extras, including empties, lights, and cameras")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_enum("controller_draw_style")
      .animatable(false)
      .items(controller_draw_styles)
      .label("Controller Draw Style")
      .description("Style to use when drawing VR controllers")
      .translation_context(BLT_I18NCONTEXT_COLOR)
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_bool("viewfinder_enabled")
      .animatable(false)
      .default_value(true)
      .label("Viewfinder Enabled")
      .description("Enable the Location Scouting Viewfinder")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_enum("viewfinder_hand")
      .animatable(false)
      .default_value(XR_VIEWFINDER_HAND_LEFT)
      .items(viewfinder_hands)
      .label("Viewfinder Hand")
      .description("Hand on which to place the Location Scouting Viewfinder")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_float("viewfinder_scale")
      .animatable(false)
      .range(-3.0f, FLT_MAX)
      .soft_range(0.001f, 3.0f)
      .step(0.01 * 100)
      .label("Viewfinder Scale")
      .description("Location Scouting Viewfinder size scale")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_bool("viewfinder_crosshair_enabled")
      .animatable(false)
      .default_value(true)
      .label("Viewfinder Crosshair Enabled")
      .description("Enable the Viewfinder Crosshair")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_float("viewfinder_passepartout_overscan", PROP_FACTOR)
      .animatable(false)
      .label("Viewfinder Passepartout Overscan")
      .description("Border size of the Viewfinder Passepartout overlay")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_float("viewfinder_passepartout_opacity", PROP_FACTOR)
      .animatable(false)
      .label("Viewfinder Passepartout Opacity")
      .description("Opacity of the darkened Viewfinder Passepartout overlay")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_float("clip_start", PROP_DISTANCE)
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .step(0.1 * 100)
      .label("Clip Start")
      .description("VR viewport near clipping distance")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_float("clip_end", PROP_DISTANCE)
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .step(10 * 100)
      .label("Clip End")
      .description("VR viewport far clipping distance")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_float("fly_speed")
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .step(0.5 * 100)
      .label("Fly Speed")
      .description("Fly speed in meters per second")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_float("view_scale")
      .label("View Scale")
      .description(
          "Scaling factor applied to the VR view for fine adjustments. "
          "Modifying this value will keep the viewer at the same world relative position")
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, 100.0f)
      .step(0.1f)
      .precision(4)
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_bool("use_positional_tracking")
      .funcs("rna_XrSessionSettings_use_positional_tracking_get",
             "rna_XrSessionSettings_use_positional_tracking_set")
      .label("Positional Tracking")
      .description(
          "Allow VR headsets to affect the location in virtual space, in addition to the rotation")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_bool("use_absolute_tracking")
      .funcs("rna_XrSessionSettings_use_absolute_tracking_get",
             "rna_XrSessionSettings_use_absolute_tracking_set")
      .label("Absolute Tracking")
      .description(
          "Allow the VR tracking origin to be defined independently of the headset location")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  rna_def_object_type_visibility_flags_common(srna, NC_WM | ND_XR_DATA_CHANGED, nullptr);

  /* Helper for drawing the icon. */
  srna.add_int("icon_from_show_object_viewport")
      .funcs("rna_XrSessionSettings_icon_from_show_object_viewport_get")
      .editable(false)
      .label("Visibility Icon");
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name XR Session State
 * \{ */

static void rna_def_xr_session_state(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "XrSessionState");
  srna.label("Session State").description("Runtime state information about the VR session");

  /* XrViewfinderState */
  srna.add_pointer("viewfinder")
      .struct_type("XrViewfinderState")
      .label("Viewfinder")
      .description("Viewfinder State")
      .funcs("rna_XrSessionState_viewfinder_get");

  rna::FunctionBuilder func = srna.add_function("is_running", "rna_XrSessionState_is_running");
  func.description("Query if the VR session is currently running").no_self();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_bool("result").label("Result").function_return();

  srna.add_string("runtime_name")
      .funcs("rna_XrSessionState_runtime_name_get", "rna_XrSessionState_runtime_name_length")
      .editable(false)
      .label("Runtime Name")
      .description("OpenXR runtime name");

  func = srna.add_function("reset_to_base_pose", "rna_XrSessionState_reset_to_base_pose");
  func.description("Force resetting of position and rotation deltas").no_self();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();

  func = srna.add_function("action_set_create", "rna_XrSessionState_action_set_create");
  func.description("Create a VR action set").no_self();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_pointer("actionmap").struct_type("XrActionMap").label("").never_null().required();
  func.add_bool("result").label("Result").function_return();

  func = srna.add_function("action_create", "rna_XrSessionState_action_create");
  func.description("Create a VR action").no_self();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_pointer("actionmap").struct_type("XrActionMap").label("").never_null().required();
  func.add_pointer("actionmap_item")
      .struct_type("XrActionMapItem")
      .label("")
      .never_null()
      .required();
  func.add_bool("result").label("Result").function_return();

  func = srna.add_function("action_binding_create", "rna_XrSessionState_action_binding_create");
  func.description("Create a VR action binding").no_self();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_pointer("actionmap").struct_type("XrActionMap").label("").never_null().required();
  func.add_pointer("actionmap_item")
      .struct_type("XrActionMapItem")
      .label("")
      .never_null()
      .required();
  func.add_pointer("actionmap_binding")
      .struct_type("XrActionMapBinding")
      .label("")
      .never_null()
      .required();
  func.add_bool("result").label("Result").function_return();

  func = srna.add_function("active_action_set_set", "rna_XrSessionState_active_action_set_set");
  func.description("Set the active VR action set").no_self();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_string("action_set")
      .label("Action Set")
      .description("Action set name")
      .maxlength(MAX_NAME)
      .never_null()
      .required();
  func.add_bool("result").label("Result").function_return();

  func = srna.add_function("controller_pose_actions_set",
                           "rna_XrSessionState_controller_pose_actions_set");
  func.description("Set the actions that determine the VR controller poses").no_self();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_string("action_set")
      .label("Action Set")
      .description("Action set name")
      .maxlength(MAX_NAME)
      .never_null()
      .required();
  func.add_string("grip_action")
      .label("Grip Action")
      .description("Name of the action representing the controller grips")
      .maxlength(MAX_NAME)
      .never_null()
      .required();
  func.add_string("aim_action")
      .label("Aim Action")
      .description("Name of the action representing the controller aims")
      .maxlength(MAX_NAME)
      .never_null()
      .required();
  func.add_bool("result").label("Result").function_return();

  func = srna.add_function("action_state_get", "rna_XrSessionState_action_state_get");
  func.description("Get the current state of a VR action").no_self();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_string("action_set_name")
      .label("Action Set")
      .description("Action set name")
      .maxlength(MAX_NAME)
      .never_null()
      .required();
  func.add_string("action_name")
      .label("Action")
      .description("Action name")
      .maxlength(MAX_NAME)
      .never_null()
      .required();
  func.add_string("user_path")
      .label("User Path")
      .description("OpenXR user path")
      .maxlength(XR_MAX_USER_PATH_LENGTH)
      .never_null()
      .required();
  func.add_float_array("state", 2)
      .label("Action State")
      .description(
          "Current state of the VR action. Second float value is only set for 2D vector type "
          "actions.")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .output();

  func = srna.add_function("haptic_action_apply", "rna_XrSessionState_haptic_action_apply");
  func.description("Apply a VR haptic action").no_self();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_string("action_set_name")
      .label("Action Set")
      .description("Action set name")
      .maxlength(MAX_NAME)
      .never_null()
      .required();
  func.add_string("action_name")
      .label("Action")
      .description("Action name")
      .maxlength(MAX_NAME)
      .never_null()
      .required();
  func.add_string("user_path")
      .label("User Path")
      .description(
          "Optional OpenXR user path. If not set, the action will be applied to all paths.")
      .maxlength(XR_MAX_USER_PATH_LENGTH)
      .never_null()
      .required();
  func.add_float("duration")
      .label("Duration")
      .description("Haptic duration in seconds. 0.0 is the minimum supported duration.")
      .range(0.0f, FLT_MAX)
      .step(1)
      .required();
  func.add_float("frequency")
      .label("Frequency")
      .description(
          "Frequency of the haptic vibration in hertz. 0.0 specifies the OpenXR "
          "runtime's default frequency.")
      .range(0.0f, FLT_MAX)
      .step(1)
      .required();
  func.add_float("amplitude")
      .label("Amplitude")
      .description("Haptic amplitude, ranging from 0.0 to 1.0")
      .default_value(1.0f)
      .range(0.0f, 1.0f)
      .step(1)
      .required();
  func.add_bool("result").label("Result").function_return();

  func = srna.add_function("haptic_action_stop", "rna_XrSessionState_haptic_action_stop");
  func.description("Stop a VR haptic action").no_self();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_string("action_set_name")
      .label("Action Set")
      .description("Action set name")
      .maxlength(MAX_NAME)
      .never_null()
      .required();
  func.add_string("action_name")
      .label("Action")
      .description("Action name")
      .maxlength(MAX_NAME)
      .never_null()
      .required();
  func.add_string("user_path")
      .label("User Path")
      .description(
          "Optional OpenXR user path. If not set, the action will be stopped for all paths.")
      .maxlength(XR_MAX_USER_PATH_LENGTH)
      .never_null()
      .required();

  func = srna.add_function("controller_grip_location_get",
                           "rna_XrSessionState_controller_grip_location_get");
  func.description("Get the last known controller grip location in world space").no_self();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_int("index").label("Index").description("Controller index").range(0, 255).required();
  func.add_float_array("location", 3, PROP_TRANSLATION)
      .label("Location")
      .description("Controller grip location")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .output();

  func = srna.add_function("controller_grip_rotation_get",
                           "rna_XrSessionState_controller_grip_rotation_get");
  func.description("Get the last known controller grip rotation (quaternion) in world space")
      .no_self();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_int("index").label("Index").description("Controller index").range(0, 255).required();
  func.add_float_array("rotation", 4, PROP_XYZ)
      .label("Rotation")
      .description("Controller grip quaternion rotation")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .subtype(PROP_QUATERNION)
      .soft_range(-FLT_MAX, FLT_MAX)
      .precision(5)
      .output();

  func = srna.add_function("controller_aim_location_get",
                           "rna_XrSessionState_controller_aim_location_get");
  func.description("Get the last known controller aim location in world space").no_self();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_int("index").label("Index").description("Controller index").range(0, 255).required();
  func.add_float_array("location", 3, PROP_TRANSLATION)
      .label("Location")
      .description("Controller aim location")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .output();

  func = srna.add_function("controller_aim_rotation_get",
                           "rna_XrSessionState_controller_aim_rotation_get");
  func.description("Get the last known controller aim rotation (quaternion) in world space")
      .no_self();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_int("index").label("Index").description("Controller index").range(0, 255).required();
  func.add_float_array("rotation", 4, PROP_XYZ)
      .label("Rotation")
      .description("Controller aim quaternion rotation")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .subtype(PROP_QUATERNION)
      .soft_range(-FLT_MAX, FLT_MAX)
      .precision(5)
      .output();

  srna.add_float_array("viewer_pose_location", 3, PROP_TRANSLATION)
      .funcs("rna_XrSessionState_viewer_pose_location_get")
      .editable(false)
      .label("Viewer Pose Location")
      .description(
          "Last known location of the viewer pose (center between the eyes) in world space");

  srna.add_float_array("viewer_pose_rotation", 4, PROP_QUATERNION)
      .funcs("rna_XrSessionState_viewer_pose_rotation_get")
      .editable(false)
      .label("Viewer Pose Rotation")
      .description(
          "Last known rotation of the viewer pose (center between the eyes) in world space");

  srna.add_float_array("navigation_location", 3, PROP_TRANSLATION)
      .funcs("rna_XrSessionState_nav_location_get", "rna_XrSessionState_nav_location_set")
      .label("Navigation Location")
      .description("Location offset to apply to base pose when determining viewer location");

  srna.add_float_array("navigation_rotation", 4, PROP_QUATERNION)
      .funcs("rna_XrSessionState_nav_rotation_get", "rna_XrSessionState_nav_rotation_set")
      .label("Navigation Rotation")
      .description("Rotation offset to apply to base pose when determining viewer rotation");

  srna.add_float("navigation_scale")
      .funcs("rna_XrSessionState_nav_scale_get", "rna_XrSessionState_nav_scale_set")
      .label("Navigation Scale")
      .description("Navigation scale multiplier applied when determining viewer scale");

  srna.add_float("viewer_scale")
      .funcs("rna_XrSessionState_viewer_scale_get")
      .editable(false)
      .label("Viewer Scale")
      .description(
          "Viewer XR scale factor, computed from the navigation scale, "
          "view scale session setting, and active scene unit scale");

  prop = srna.add_collection("actionmaps")
             .struct_type("XrActionMap")
             .funcs("rna_XrSessionState_actionmaps_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_iterator_listbase_get",
                    "rna_XrSessionState_actionmaps_length")
             .label("XR Action Maps");
  rna_def_xr_actionmaps(brna, prop);

  srna.add_int("active_actionmap")
      .funcs("rna_XrSessionState_active_actionmap_get", "rna_XrSessionState_active_actionmap_set")
      .label("Active Action Map");

  srna.add_int("selected_actionmap")
      .funcs("rna_XrSessionState_selected_actionmap_get",
             "rna_XrSessionState_selected_actionmap_set")
      .label("Selected Action Map");
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name XR Session State Viewfinder
 * \{ */

static void rna_def_xr_session_state_viewfinder(BlenderRNA *brna)
{
  static const EnumPropertyItem viewfinder_modes[] = {
      {XR_VIEWFINDER_MODE_LIVE,
       "LIVE",
       ICON_RESTRICT_RENDER_OFF,
       "Live Mode",
       "Capture a shot using the viewfinder"},
      {XR_VIEWFINDER_MODE_PLAYBACK,
       "PLAYBACK",
       ICON_IMAGE_DATA,
       "Playback Mode",
       "Preview and playback captured shots in the viewfinder"},
      {XR_VIEWFINDER_MODE_CONFIRM,
       "CONFIRM",
       ICON_CHECKMARK,
       "Confirmation Mode",
       "Confirm user action"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem viewfinder_live_actions[] = {
      {XR_VIEWFINDER_ACTION_LIVE_LENS, "LENS", ICON_VIEW_ZOOM, "Focal Length Control", nullptr},
      {XR_VIEWFINDER_ACTION_LIVE_DOF, "DOF", ICON_COMMUNITY, "Toggle Depth of Field", nullptr},
      {XR_VIEWFINDER_ACTION_LIVE_FOCUS, "FOCUS", ICON_PIVOT_BOUNDBOX, "Set Focus Point", nullptr},
      {XR_VIEWFINDER_ACTION_LIVE_APERTURE, "APERTURE", ICON_PROP_CON, "Aperture Control", nullptr},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem viewfinder_playback_actions[] = {
      {XR_VIEWFINDER_ACTION_PB_BROWSE,
       "BROWSE",
       ICON_RENDERLAYERS,
       "Browse Captured Shots",
       nullptr},
      {XR_VIEWFINDER_ACTION_PB_PREVIEW,
       "PREVIEW",
       ICON_OUTLINER_OB_CAMERA,
       "Preview Active Shot in Space"},
      {XR_VIEWFINDER_ACTION_PB_DELETE, "DELETE", ICON_TRASH, "Delete Active Shot"},
      {0, nullptr, 0, nullptr, nullptr}};

  static const EnumPropertyItem viewfinder_confirm_actions[] = {
      {XR_VIEWFINDER_ACTION_CF_CANCEL, "CANCEL", ICON_X, "Cancel", nullptr},
      {XR_VIEWFINDER_ACTION_CF_CONFIRM, "CONFIRM", ICON_CHECKMARK, "Confirm", nullptr},
      {0, nullptr, 0, nullptr, nullptr}};

  rna::StructBuilder srna = rna::add_struct(brna, "XrViewfinderState");
  srna.label("Viewfinder State")
      .description("Runtime state information about the VR Location Scouting Viewfinder");

  srna.add_float_array("location", 3, PROP_TRANSLATION)
      .funcs("rna_XrSessionState_viewfinder_location_get")
      .editable(false)
      .label("Viewfinder Location")
      .description("Last known location of the viewfinder in world space");

  srna.add_float_array("orientation", 4, PROP_QUATERNION)
      .funcs("rna_XrSessionState_viewfinder_orientation_get")
      .editable(false)
      .label("Viewfinder Rotation")
      .description("Last known orientation of the viewfinder in world space");

  rna::FunctionBuilder func = srna.add_function("trigger_flash",
                                                "rna_XrSessionState_viewfinder_trigger_flash");
  func.description("Trigger the Viewfinder flash to indicate a shot was captured").self_as_rna();

  func = srna.add_function("trigger_focus_indicator",
                           "rna_XrSessionState_viewfinder_trigger_focus_indicator");
  func.description(
          "Blink the Viewfinder crosshair to indicate whether a focus action hit a target")
      .self_as_rna();
  func.add_bool("hit_success")
      .label("Hit success")
      .description("True to blink the success color, False to blink the miss color")
      .required();

  func = srna.add_function("reset_view_smoothing",
                           "rna_XrSessionState_viewfinder_reset_view_smoothing");
  func.description("Reset the Viewfinder continuous view smoothing").self_as_rna();

  srna.add_bool("capture_dof_enabled")
      .animatable(false)
      .funcs("rna_XrSessionState_viewfinder_capture_dof_enabled_get",
             "rna_XrSessionState_viewfinder_capture_dof_enabled_set")
      .label("Viewfinder Capture Depth of Field Enabled")
      .description("Enable viewfinder capture depth of field")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_float("capture_lens_focal")
      .animatable(false)
      .funcs("rna_XrSessionState_viewfinder_capture_lens_focal_get",
             "rna_XrSessionState_viewfinder_capture_lens_focal_set")
      .label("Viewfinder Capture Focal Length")
      .description("Viewfinder capture focal length value in millimeters")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_float("capture_dof_distance")
      .animatable(false)
      .funcs("rna_XrSessionState_viewfinder_capture_dof_distance_get",
             "rna_XrSessionState_viewfinder_capture_dof_distance_set")
      .label("Viewfinder Capture Focus Distance")
      .description("Viewfinder capture distance to the focus point for depth of field")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_float("capture_dof_fstop")
      .animatable(false)
      .funcs("rna_XrSessionState_viewfinder_capture_dof_fstop_get",
             "rna_XrSessionState_viewfinder_capture_dof_fstop_set")
      .label("Viewfinder Capture F-Stop")
      .description("Viewfinder capture f-stop ratio")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_bool("playback_show_active_capture_in_space_enabled")
      .animatable(false)
      .funcs("rna_XrSessionState_viewfinder_playback_show_active_capture_in_space_enabled_get",
             "rna_XrSessionState_viewfinder_playback_show_active_capture_in_space_enabled_set")
      .label("Viewfinder Playback Show Active Capture in Space Enabled")
      .description("Display active capture in space when in Viewfinder Playback mode")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_enum("active_mode")
      .animatable(false)
      .funcs("rna_XrSessionState_viewfinder_active_mode_get",
             "rna_XrSessionState_viewfinder_active_mode_set")
      .items(viewfinder_modes)
      .label("Viewfinder Mode")
      .description("Active viewfinder mode, live or playback")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_enum("active_action_live")
      .animatable(false)
      .funcs("rna_XrSessionState_viewfinder_active_action_live_get",
             "rna_XrSessionState_viewfinder_active_action_live_set")
      .items(viewfinder_live_actions)
      .label("Viewfinder Live Action")
      .description("Active viewfinder live action")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_enum("active_action_playback")
      .animatable(false)
      .funcs("rna_XrSessionState_viewfinder_active_action_playback_get",
             "rna_XrSessionState_viewfinder_active_action_playback_set")
      .items(viewfinder_playback_actions)
      .label("Viewfinder Playback Action")
      .description("Active viewfinder playback action")
      .update(NC_WM | ND_XR_DATA_CHANGED);

  srna.add_enum("active_action_confirm")
      .animatable(false)
      .funcs("rna_XrSessionState_viewfinder_active_action_confirm_get",
             "rna_XrSessionState_viewfinder_active_action_confirm_set")
      .items(viewfinder_confirm_actions)
      .label("Viewfinder Confirm Action")
      .description("Active viewfinder confirm action")
      .update(NC_WM | ND_XR_DATA_CHANGED);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name XR Event Data
 * \{ */

static void rna_def_xr_eventdata(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "XrEventData");
  srna.label("XrEventData").description("XR Data for Window Manager Event");

  srna.add_string("action_set")
      .editable(false)
      .funcs("rna_XrEventData_action_set_get", "rna_XrEventData_action_set_length")
      .label("Action Set")
      .description("XR action set name");

  srna.add_string("action")
      .editable(false)
      .funcs("rna_XrEventData_action_get", "rna_XrEventData_action_length")
      .label("Action")
      .description("XR action name");

  srna.add_string("user_path")
      .editable(false)
      .funcs("rna_XrEventData_user_path_get", "rna_XrEventData_user_path_length")
      .label("User Path")
      .description("User path of the action. E.g. \"/user/hand/left\"");

  srna.add_string("user_path_other")
      .editable(false)
      .funcs("rna_XrEventData_user_path_other_get", "rna_XrEventData_user_path_other_length")
      .label("User Path Other")
      .description("Other user path, for bimanual actions. E.g. \"/user/hand/right\"");

  srna.add_enum("type")
      .editable(false)
      .items(rna_enum_xr_action_types)
      .funcs("rna_XrEventData_type_get")
      .label("Type")
      .description("XR action type");

  srna.add_float_array("state", 2)
      .editable(false)
      .funcs("rna_XrEventData_state_get")
      .label("State")
      .description("XR action values corresponding to type");

  srna.add_float_array("state_other", 2)
      .editable(false)
      .funcs("rna_XrEventData_state_other_get")
      .label("State Other")
      .description("State of the other user path for bimanual actions");

  srna.add_float("float_threshold")
      .editable(false)
      .funcs("rna_XrEventData_float_threshold_get")
      .label("Float Threshold")
      .description("Input threshold for float/2D vector actions");

  srna.add_float_array("controller_location", 3, PROP_TRANSLATION)
      .editable(false)
      .funcs("rna_XrEventData_controller_location_get")
      .label("Controller Location")
      .description("Location of the action's corresponding controller aim in world space");

  srna.add_float_array("controller_rotation", 4, PROP_QUATERNION)
      .editable(false)
      .funcs("rna_XrEventData_controller_rotation_get")
      .label("Controller Rotation")
      .description("Rotation of the action's corresponding controller aim in world space");

  srna.add_float_array("controller_location_other", 3, PROP_TRANSLATION)
      .editable(false)
      .funcs("rna_XrEventData_controller_location_other_get")
      .label("Controller Location Other")
      .description("Controller aim location of the other user path for bimanual actions");

  srna.add_float_array("controller_rotation_other", 4, PROP_QUATERNION)
      .editable(false)
      .funcs("rna_XrEventData_controller_rotation_other_get")
      .label("Controller Rotation Other")
      .description("Controller aim rotation of the other user path for bimanual actions");

  srna.add_bool("bimanual")
      .editable(false)
      .funcs("rna_XrEventData_bimanual_get")
      .label("Bimanual")
      .description("Whether bimanual interaction is occurring");
}

/** \} */

void RNA_def_xr(BlenderRNA *brna)
{
  RNA_define_animate_sdna(false);

  rna_def_xr_actionmap(brna);
  rna_def_xr_session_settings(brna);
  rna_def_xr_session_state(brna);
  rna_def_xr_session_state_viewfinder(brna);
  rna_def_xr_eventdata(brna);

  RNA_define_animate_sdna(true);
}

}  // namespace blender

#endif /* RNA_RUNTIME */
