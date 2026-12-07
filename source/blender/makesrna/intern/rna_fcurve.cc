/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <algorithm>
#include <cstdlib>

#include "DNA_anim_types.h"
#include "DNA_curve_types.h"
#include "DNA_object_types.h"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "WM_types.hh"

#include "ED_keyframing.hh"

#include <fmt/format.h>

namespace blender {

const EnumPropertyItem rna_enum_fmodifier_type_items[] = {
    {FMODIFIER_TYPE_NULL, "NULL", 0, "Invalid", ""},
    {FMODIFIER_TYPE_GENERATOR,
     "GENERATOR",
     0,
     "Generator",
     "Generate a curve using a factorized or expanded polynomial"},
    {FMODIFIER_TYPE_FN_GENERATOR,
     "FNGENERATOR",
     0,
     "Built-In Function",
     "Generate a curve using standard math functions such as sin and cos"},
    {FMODIFIER_TYPE_ENVELOPE,
     "ENVELOPE",
     0,
     "Envelope",
     "Reshape F-Curve values, e.g. change amplitude of movements"},
    {FMODIFIER_TYPE_CYCLES, "CYCLES", 0, "Cycles", "Cyclic extend/repeat keyframe sequence"},
    {FMODIFIER_TYPE_NOISE, "NOISE", 0, "Noise", "Add pseudo-random noise on top of F-Curves"},
    {FMODIFIER_TYPE_LIMITS,
     "LIMITS",
     0,
     "Limits",
     "Restrict maximum and minimum values of F-Curve"},
    {FMODIFIER_TYPE_STEPPED,
     "STEPPED",
     0,
     "Stepped Interpolation",
     "Snap values to nearest grid step, e.g. for a stop-motion look"},
    {FMODIFIER_TYPE_SMOOTH,
     "SMOOTH",
     0,
     "Smooth (Gaussian)",
     "Smooth curve using Gaussian smoothing"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_fcurve_auto_smoothing_items[] = {
    {FCURVE_SMOOTH_NONE,
     "NONE",
     0,
     "None",
     "Automatic handles only take immediately adjacent keys into account"},
    {FCURVE_SMOOTH_CONT_ACCEL,
     "CONT_ACCEL",
     0,
     "Continuous Acceleration",
     "Automatic handles are adjusted to avoid jumps in acceleration, resulting "
     "in smoother curves. However, key changes may affect interpolation over a "
     "larger stretch of the curve."},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_beztriple_keyframe_type_items[] = {
    {BEZT_KEYTYPE_KEYFRAME,
     "KEYFRAME",
     ICON_KEYTYPE_KEYFRAME_VEC,
     "Keyframe",
     "Normal keyframe, e.g. for key poses"},
    {BEZT_KEYTYPE_BREAKDOWN,
     "BREAKDOWN",
     ICON_KEYTYPE_BREAKDOWN_VEC,
     "Breakdown",
     "A breakdown pose, e.g. for transitions between key poses"},
    {BEZT_KEYTYPE_MOVEHOLD,
     "MOVING_HOLD",
     ICON_KEYTYPE_MOVING_HOLD_VEC,
     "Moving Hold",
     "A keyframe that is part of a moving hold"},
    {BEZT_KEYTYPE_EXTREME,
     "EXTREME",
     ICON_KEYTYPE_EXTREME_VEC,
     "Extreme",
     "An \"extreme\" pose, or some other purpose as needed"},
    {BEZT_KEYTYPE_JITTER,
     "JITTER",
     ICON_KEYTYPE_JITTER_VEC,
     "Jitter",
     "A filler or baked keyframe for keying on ones, or some other purpose as needed"},
    {BEZT_KEYTYPE_GENERATED,
     "GENERATED",
     ICON_KEYTYPE_GENERATED_VEC,
     "Generated",
     "A key generated automatically by a tool, not manually created"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_beztriple_interpolation_easing_items[] = {
    /* XXX: auto-easing is currently using a placeholder icon... */
    {BEZT_IPO_EASE_AUTO,
     "AUTO",
     ICON_IPO_EASE_IN_OUT,
     "Automatic Easing",
     "Easing type is chosen automatically based on what the type of interpolation used "
     "(e.g. Ease In for transitional types, and Ease Out for dynamic effects)"},

    {BEZT_IPO_EASE_IN,
     "EASE_IN",
     ICON_IPO_EASE_IN,
     "Ease In",
     "Only on the end closest to the next keyframe"},
    {BEZT_IPO_EASE_OUT,
     "EASE_OUT",
     ICON_IPO_EASE_OUT,
     "Ease Out",
     "Only on the end closest to the first keyframe"},
    {BEZT_IPO_EASE_IN_OUT,
     "EASE_IN_OUT",
     ICON_IPO_EASE_IN_OUT,
     "Ease In and Out",
     "Segment between both keyframes"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_driver_target_rotation_mode_items[] = {
    {DTAR_ROTMODE_AUTO, "AUTO", 0, "Auto Euler", "Euler using the rotation order of the target"},
    {DTAR_ROTMODE_EULER_XYZ, "XYZ", 0, "XYZ Euler", "Euler using the XYZ rotation order"},
    {DTAR_ROTMODE_EULER_XZY, "XZY", 0, "XZY Euler", "Euler using the XZY rotation order"},
    {DTAR_ROTMODE_EULER_YXZ, "YXZ", 0, "YXZ Euler", "Euler using the YXZ rotation order"},
    {DTAR_ROTMODE_EULER_YZX, "YZX", 0, "YZX Euler", "Euler using the YZX rotation order"},
    {DTAR_ROTMODE_EULER_ZXY, "ZXY", 0, "ZXY Euler", "Euler using the ZXY rotation order"},
    {DTAR_ROTMODE_EULER_ZYX, "ZYX", 0, "ZYX Euler", "Euler using the ZYX rotation order"},
    {DTAR_ROTMODE_QUATERNION, "QUATERNION", 0, "Quaternion", "Quaternion rotation"},
    {DTAR_ROTMODE_SWING_TWIST_X,
     "SWING_TWIST_X",
     0,
     "Swing and X Twist",
     "Decompose into a swing rotation to aim the X axis, followed by twist around it"},
    {DTAR_ROTMODE_SWING_TWIST_Y,
     "SWING_TWIST_Y",
     0,
     "Swing and Y Twist",
     "Decompose into a swing rotation to aim the Y axis, followed by twist around it"},
    {DTAR_ROTMODE_SWING_TWIST_Z,
     "SWING_TWIST_Z",
     0,
     "Swing and Z Twist",
     "Decompose into a swing rotation to aim the Z axis, followed by twist around it"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_enum_driver_target_context_property_items[] = {
    {DTAR_CONTEXT_PROPERTY_ACTIVE_SCENE,
     "ACTIVE_SCENE",
     ICON_NONE,
     "Active Scene",
     "Currently evaluating scene"},
    {DTAR_CONTEXT_PROPERTY_ACTIVE_VIEW_LAYER,
     "ACTIVE_VIEW_LAYER",
     ICON_NONE,
     "Active View Layer",
     "Currently evaluating view layer"},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <algorithm>

#  include "DNA_scene_types.h"

#  include "BLI_listbase.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

#  include "ANIM_action.hh"
#  include "ANIM_fcurve.hh"

#  include "BKE_anim_data.hh"
#  include "BKE_fcurve.hh"
#  include "BKE_fcurve_driver.h"
#  include "BKE_idtype.hh"
#  include "BKE_lib_id.hh"
#  include "BKE_report.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "WM_api.hh"

namespace blender {

static StructRNA *rna_FModifierType_refine(PointerRNA *ptr)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);

  switch (fcm->type) {
    case FMODIFIER_TYPE_GENERATOR:
      return RNA_FModifierGenerator;
    case FMODIFIER_TYPE_FN_GENERATOR:
      return RNA_FModifierFunctionGenerator;
    case FMODIFIER_TYPE_ENVELOPE:
      return RNA_FModifierEnvelope;
    case FMODIFIER_TYPE_CYCLES:
      return RNA_FModifierCycles;
    case FMODIFIER_TYPE_NOISE:
      return RNA_FModifierNoise;
    case FMODIFIER_TYPE_LIMITS:
      return RNA_FModifierLimits;
    case FMODIFIER_TYPE_STEPPED:
      return RNA_FModifierStepped;
    case FMODIFIER_TYPE_SMOOTH:
      return RNA_FModifierSmooth;
    default:
      return RNA_UnknownType;
  }
}

/**
 * \warning this isn't efficient but it's unavoidable
 * when only the #ID and the #DriverVar are known.
 */
static FCurve *rna_FCurve_find_driver_by_variable(ID *owner_id, DriverVar *dvar)
{
  AnimData *adt = BKE_animdata_from_id(owner_id);
  BLI_assert(adt != nullptr);
  for (FCurve &fcu : adt->drivers) {
    ChannelDriver *driver = fcu.driver;
    if (driver == nullptr) {
      continue;
    }
    if (BLI_findindex(&driver->variables, dvar) != -1) {
      return &fcu;
    }
  }
  return nullptr;
}

/**
 * \warning this isn't efficient but it's unavoidable
 * when only the #ID and the #DriverTarget are known.
 */
static FCurve *rna_FCurve_find_driver_by_target(ID *owner_id, DriverTarget *dtar)
{
  AnimData *adt = BKE_animdata_from_id(owner_id);
  BLI_assert(adt != nullptr);
  for (FCurve &fcu : adt->drivers) {
    ChannelDriver *driver = fcu.driver;
    if (driver == nullptr) {
      continue;
    }
    for (DriverVar &dvar : driver->variables) {
      /* NOTE: Use #MAX_DRIVER_TARGETS instead of `dvar->num_targets` because
       * it's possible RNA holds a reference to a target that has been removed.
       * In this case it's best to return the #FCurve it belongs to instead of nothing. */
      if (ARRAY_HAS_ITEM(dtar, &dvar.targets[0], MAX_DRIVER_TARGETS)) {
        return &fcu;
      }
    }
  }
  return nullptr;
}

static bool rna_ChannelDriver_is_simple_expression_get(PointerRNA *ptr)
{
  ChannelDriver *driver = static_cast<ChannelDriver *>(ptr->data);

  return BKE_driver_has_simple_expression(driver);
}

static void rna_ChannelDriver_update_data_impl(Main *bmain,
                                               Scene *scene,
                                               ID *owner_id,
                                               ChannelDriver *driver)
{
  driver->flag &= ~DRIVER_FLAG_INVALID;

  /* TODO: this really needs an update guard... */
  DEG_relations_tag_update(bmain);
  DEG_id_tag_update(owner_id, ID_RECALC_TRANSFORM | ID_RECALC_GEOMETRY);

  WM_main_add_notifier(NC_SCENE | ND_FRAME, scene);
}

static void rna_ChannelDriver_update_data(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;
  ChannelDriver *driver = static_cast<ChannelDriver *>(ptr->data);
  rna_ChannelDriver_update_data_impl(bmain, scene, id, driver);
}

static void rna_ChannelDriver_update_expr(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  ChannelDriver *driver = static_cast<ChannelDriver *>(ptr->data);

  /* tag driver as needing to be recompiled */
  BKE_driver_invalidate_expression(driver, true, false);

  /* update_data() clears invalid flag and schedules for updates */
  rna_ChannelDriver_update_data(bmain, scene, ptr);
}

static void rna_DriverTarget_update_data(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  DriverTarget *dtar = static_cast<DriverTarget *>(ptr->data);
  FCurve *fcu = rna_FCurve_find_driver_by_target(ptr->owner_id, dtar);
  BLI_assert(fcu); /* This hints at an internal error, data may be corrupt. */
  if (fcu == nullptr) [[unlikely]] {
    return;
  }
  /* Find function ensures it's never nullptr. */
  ChannelDriver *driver = fcu->driver;
  rna_ChannelDriver_update_data_impl(bmain, scene, ptr->owner_id, driver);
}

static void rna_DriverVariable_update_name(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  DriverVar *dvar = static_cast<DriverVar *>(ptr->data);
  FCurve *fcu = rna_FCurve_find_driver_by_variable(ptr->owner_id, dvar);
  BLI_assert(fcu); /* This hints at an internal error, data may be corrupt. */
  if (fcu == nullptr) [[unlikely]] {
    return;
  }
  /* Find function ensures it's never nullptr. */
  ChannelDriver *driver = fcu->driver;
  rna_ChannelDriver_update_data_impl(bmain, scene, ptr->owner_id, driver);
  BKE_driver_invalidate_expression(driver, false, true);
}

static void rna_DriverVariable_update_data(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  DriverVar *dvar = static_cast<DriverVar *>(ptr->data);
  FCurve *fcu = rna_FCurve_find_driver_by_variable(ptr->owner_id, dvar);
  BLI_assert(fcu); /* This hints at an internal error, data may be corrupt. */
  if (fcu == nullptr) [[unlikely]] {
    return;
  }
  /* Find function ensures it's never nullptr. */
  ChannelDriver *driver = fcu->driver;
  rna_ChannelDriver_update_data_impl(bmain, scene, ptr->owner_id, driver);
}

/* ----------- */

void rna_DriverTarget_id_set(PointerRNA *ptr, PointerRNA value, struct ReportList * /*reports*/)
{
  DriverTarget *data = ptr->data_as<DriverTarget>();

  /* Note that value.owner_id may be nullptr, for example when called from #button_string_set() in
   * interface.cc. This path is hit when a linked datablock is selected from a drop-down selector,
   * for example in the Driver editor's variable definition UI. This means that `value` should not
   * be passed as-is to other code. */
  ID *id = value.data_as<ID>();

  if (!id) {
    data->id = nullptr;
    return;
  }
  if (ptr->owner_id && !BKE_id_can_use_id(*ptr->owner_id, *id)) {
    return;
  }
  /* Driver targets may be local data referencing unlinkable data like shape keys. These cannot be
   * directly linked.
   * FIXME: Band-aid, find a better way to handle this. */
  if (BKE_idtype_idcode_is_linkable(GS(id->name))) {
    id_lib_extern(id);
  }
  data->id = id;
}

static StructRNA *rna_DriverTarget_id_typef(PointerRNA *ptr)
{
  DriverTarget *dtar = static_cast<DriverTarget *>(ptr->data);
  return ID_code_to_RNA_type(dtar->idtype);
}

static int rna_DriverTarget_id_editable(const PointerRNA *ptr, const char ** /*r_info*/)
{
  DriverTarget *dtar = static_cast<DriverTarget *>(ptr->data);
  return (dtar->idtype) ? PROP_EDITABLE : PropertyFlag(0);
}

static int rna_DriverTarget_id_type_editable(const PointerRNA *ptr, const char ** /*r_info*/)
{
  DriverTarget *dtar = static_cast<DriverTarget *>(ptr->data);

  /* when the id-type can only be object, don't allow editing
   * otherwise, there may be strange crashes
   */
  return ((dtar->flag & DTAR_FLAG_ID_OB_ONLY) == 0);
}

static void rna_DriverTarget_id_type_set(PointerRNA *ptr, int value)
{
  DriverTarget *data = static_cast<DriverTarget *>(ptr->data);

  /* check if ID-type is settable */
  if ((data->flag & DTAR_FLAG_ID_OB_ONLY) == 0) {
    /* change ID-type to the new type */
    data->idtype = value;
  }
  else {
    /* make sure ID-type is Object */
    data->idtype = ID_OB;
  }

  /* clear the id-block if the type is invalid */
  if ((data->id) && (GS(data->id->name) != data->idtype)) {
    data->id = nullptr;
  }
}

static void rna_DriverTarget_RnaPath_get(PointerRNA *ptr, char *value)
{
  DriverTarget *dtar = static_cast<DriverTarget *>(ptr->data);

  if (dtar->rna_path) {
    strcpy(value, dtar->rna_path);
  }
  else {
    value[0] = '\0';
  }
}

static int rna_DriverTarget_RnaPath_length(PointerRNA *ptr)
{
  DriverTarget *dtar = static_cast<DriverTarget *>(ptr->data);

  if (dtar->rna_path) {
    return strlen(dtar->rna_path);
  }
  return 0;
}

static void rna_DriverTarget_RnaPath_set(PointerRNA *ptr, const char *value)
{
  DriverTarget *dtar = static_cast<DriverTarget *>(ptr->data);

  /* XXX in this case we need to be very careful,
   * as this will require some new dependencies to be added! */
  if (dtar->rna_path) {
    MEM_delete(dtar->rna_path);
  }

  if (value[0]) {
    dtar->rna_path = BLI_strdup(value);
  }
  else {
    dtar->rna_path = nullptr;
  }
}

static void rna_DriverVariable_type_set(PointerRNA *ptr, int value)
{
  DriverVar *dvar = static_cast<DriverVar *>(ptr->data);

  /* call the API function for this */
  driver_change_variable_type(dvar, eDriverVar_Types(value));
}

void rna_DriverVariable_name_set(PointerRNA *ptr, const char *value)
{
  DriverVar *data = static_cast<DriverVar *>(ptr->data);

  STRNCPY_UTF8(data->name, value);
  driver_variable_name_validate(data);
  driver_variable_unique_name(data);
}

/* ----------- */

static DriverVar *rna_Driver_new_variable(ChannelDriver *driver)
{
  /* call the API function for this */
  return driver_add_new_variable(driver);
}

static void rna_Driver_remove_variable(ChannelDriver *driver,
                                       ReportList *reports,
                                       PointerRNA *dvar_ptr)
{
  DriverVar *dvar = static_cast<DriverVar *>(dvar_ptr->data);
  if (BLI_findindex(&driver->variables, dvar) == -1) {
    BKE_report(reports, RPT_ERROR, "Variable does not exist in this driver");
    return;
  }

  driver_free_variable_ex(driver, dvar);
  dvar_ptr->invalidate();
}

/* ****************************** */

static void rna_FKeyframe_handle1_get(PointerRNA *ptr, float *values)
{
  BezTriple *bezt = static_cast<BezTriple *>(ptr->data);

  values[0] = bezt->vec[0][0];
  values[1] = bezt->vec[0][1];
}

static void rna_FKeyframe_handle1_set(PointerRNA *ptr, const float *values)
{
  BezTriple *bezt = static_cast<BezTriple *>(ptr->data);

  bezt->vec[0][0] = values[0];
  bezt->vec[0][1] = values[1];
}

static void rna_FKeyframe_handle2_get(PointerRNA *ptr, float *values)
{
  BezTriple *bezt = static_cast<BezTriple *>(ptr->data);

  values[0] = bezt->vec[2][0];
  values[1] = bezt->vec[2][1];
}

static void rna_FKeyframe_handle2_set(PointerRNA *ptr, const float *values)
{
  BezTriple *bezt = static_cast<BezTriple *>(ptr->data);

  bezt->vec[2][0] = values[0];
  bezt->vec[2][1] = values[1];
}

static void rna_FKeyframe_ctrlpoint_get(PointerRNA *ptr, float *values)
{
  BezTriple *bezt = static_cast<BezTriple *>(ptr->data);

  values[0] = bezt->vec[1][0];
  values[1] = bezt->vec[1][1];
}

static void rna_FKeyframe_ctrlpoint_set(PointerRNA *ptr, const float *values)
{
  BezTriple *bezt = static_cast<BezTriple *>(ptr->data);

  bezt->vec[1][0] = values[0];
  bezt->vec[1][1] = values[1];
}

static void rna_FKeyframe_ctrlpoint_ui_set(PointerRNA *ptr, const float *values)
{
  BezTriple *bezt = static_cast<BezTriple *>(ptr->data);

  const float frame_delta = values[0] - bezt->vec[1][0];
  const float value_delta = values[1] - bezt->vec[1][1];

  /* To match the behavior of transforming the keyframe Co using the Graph Editor
   * (`transform_convert_graph.cc`) flushTransGraphData(), we will also move the handles by
   * the same amount as the Co delta. */

  bezt->vec[0][0] += frame_delta;
  bezt->vec[0][1] += value_delta;

  bezt->vec[1][0] = values[0];
  bezt->vec[1][1] = values[1];

  bezt->vec[2][0] += frame_delta;
  bezt->vec[2][1] += value_delta;
}

/* ****************************** */

static std::optional<std::string> rna_FCurve_path(const PointerRNA *ptr)
{
  FCurve *fcurve = reinterpret_cast<FCurve *>(ptr->data);

  /* If the F-Curve is not owned by an Action, bail out early. It could be a driver, NLA control
   * curve, or stored in some place that's yet unknown at the time of writing of this code. */
  if (GS(ptr->owner_id->name) != ID_AC) {
    return {};
  }

  animrig::Action &action = reinterpret_cast<bAction *>(ptr->owner_id)->wrap();

  if (std::optional<AncestorPointerRNA> channelbag_ancestor_ptr =
          RNA_struct_search_closest_ancestor_by_type(ptr, RNA_ActionChannelbag))
  {
    /* Pass the FCurve ancestors to the Channelbag pointer as well, to give the
     * rna_Channelbag_path() direct access to the containing ActionLayer. */
    const PointerRNA channelbag_ptr = {
        &action.id, channelbag_ancestor_ptr->type, channelbag_ancestor_ptr->data, ptr->ancestors};
    BLI_assert_msg(channelbag_ptr.has_data(), "PointerRNA ancestors should not be nullptr");

    const animrig::Channelbag *channelbag = channelbag_ptr.data_as<animrig::Channelbag>();
    std::optional<std::string> channelbag_path = rna_Channelbag_path(&channelbag_ptr);
    BLI_assert_msg(channelbag_path, "ActionChannelbag instances should have an RNA path");

    /* Find the F-Curve index. */
    const int64_t index = channelbag->fcurves().first_index(fcurve);
    if (index >= 0) {
      return fmt::format("{}.fcurves[{}]", *channelbag_path, index);
    }
  }

  for (animrig::Layer *layer : action.layers()) {
    for (animrig::Strip *strip : layer->strips()) {
      if (strip->type() != animrig::Strip::Type::Keyframe) {
        continue;
      }

      animrig::StripKeyframeData &strip_data = strip->data<animrig::StripKeyframeData>(action);
      for (animrig::Channelbag *channelbag : strip_data.channelbags()) {
        const int fcurve_index = channelbag->fcurves().first_index_try(fcurve);
        if (fcurve_index != -1) {
          const PointerRNA layer_ptr = RNA_pointer_create_id_subdata(
              action.id, RNA_ActionLayer, layer);
          const PointerRNA strip_ptr = RNA_pointer_create_with_parent(
              layer_ptr, RNA_ActionStrip, strip);
          const PointerRNA channelbag_ptr = RNA_pointer_create_with_parent(
              layer_ptr, RNA_ActionChannelbag, channelbag);
          const std::optional<std::string> channelbag_path = rna_Channelbag_path(&channelbag_ptr);
          return fmt::format("{}.fcurves[{}]", *channelbag_path, fcurve_index);
        }
      }
    }
  }

  return std::nullopt;
}

static void rna_FCurve_RnaPath_get(PointerRNA *ptr, char *value)
{
  FCurve *fcu = static_cast<FCurve *>(ptr->data);

  strcpy(value, fcu->rna_path().c_str());
}

static int rna_FCurve_RnaPath_length(PointerRNA *ptr)
{
  FCurve *fcu = static_cast<FCurve *>(ptr->data);
  return fcu->rna_path().size();
}

static void rna_FCurve_RnaPath_set(PointerRNA *ptr, const char *value)
{
  FCurve *fcu = static_cast<FCurve *>(ptr->data);

  if (value[0]) {
    fcu->rna_path_set(value);
  }
  else {
    fcu->rna_path_set("");
  }
}

static void rna_FCurve_group_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  ID *pid = ptr->owner_id;
  ID *vid = value.owner_id;
  FCurve *fcu = static_cast<FCurve *>(ptr->data);
  bAction *act = nullptr;

  /* get action */
  if (ELEM(nullptr, pid, vid)) {
    printf("ERROR: one of the ID's for the groups to assign to is invalid (ptr=%p, val=%p)\n",
           pid,
           vid);
    return;
  }
  if (value && (pid != vid)) {
    /* ids differ, can't do this, should raise an error */
    printf("ERROR: IDs differ - ptr=%p vs value=%p\n", pid, vid);
    return;
  }

  if (GS(pid->name) == ID_AC && GS(vid->name) == ID_AC) {
    /* The ID given is the action already -
     * usually when F-Curve is obtained from an action's pointer. */
    act = id_cast<bAction *>(pid);
  }
  else {
    /* the ID given is the owner of the F-Curve (for drivers) */
    AnimData *adt = BKE_animdata_from_id(ptr->owner_id);
    act = (adt) ? adt->action : nullptr;
  }

  /* already belongs to group? */
  if (fcu->grp == value.data) {
    /* nothing to do */
    printf("ERROR: F-Curve already belongs to this group\n");
    return;
  }

  /* can only change group if we have info about the action the F-Curve is in
   * (i.e. for drivers or random F-Curves, this cannot be done)
   */
  if (act == nullptr) {
    /* can't change the grouping of F-Curve when it doesn't belong to an action */
    printf("ERROR: cannot assign F-Curve to group, since F-Curve is not attached to any ID\n");
    return;
  }

  bActionGroup *group = static_cast<bActionGroup *>(value.data);

  BLI_assert(group->channelbag != nullptr);
  animrig::Channelbag &channelbag = group->channelbag->wrap();

  if (!channelbag.fcurve_assign_to_channel_group(*fcu, *group)) {
    printf(
        "ERROR: F-Curve (datapath: '%s') doesn't belong to the same channel bag as "
        "channel group '%s'\n",
        fcu->rna_path().c_str(),
        group->name);
    return;
  }
}

/* calculate time extents of F-Curve */
static void rna_FCurve_range(FCurve *fcu, float range[2])
{
  BKE_fcurve_calc_range(fcu, range, range + 1, false);
}

static bool has_shown_is_valid_warning = false;

static void rna_FCurve_is_valid_warn()
{
  if (!has_shown_is_valid_warning) {
    /* This function comes from a time where the FCurve stored a flag that determined if it's path
     * can be resolved. Conceptually that is not the correct approach since an FCurve can be used
     * by 2 different objects and it may resolve only on one of them. The flag has since been
     * removed, but the property is kept around for compatibility reasons. */
    printf("WARNING: `is_valid` is deprecated and will always return true\n");
    has_shown_is_valid_warning = true;
  }
}

static bool rna_FCurve_is_valid_get(PointerRNA * /* ptr */)
{
  rna_FCurve_is_valid_warn();
  return true;
}

/* No-op, so scripts setting it to re-enable an F-Curve keep working. */
static void rna_FCurve_is_valid_set(PointerRNA * /* ptr */, bool /* value */)
{
  rna_FCurve_is_valid_warn();
}

static bool rna_FCurve_is_empty_get(PointerRNA *ptr)
{
  FCurve *fcu = static_cast<FCurve *>(ptr->data);
  return BKE_fcurve_is_empty(fcu);
}

static void rna_tag_animation_update(Main *bmain, ID *id)
{
  const int tags = ID_RECALC_ANIMATION;
  AnimData *adt = BKE_animdata_from_id(id);

  if (adt && adt->action) {
    /* Action is separate datablock, needs separate tag. */
    DEG_id_tag_update_ex(bmain, &adt->action->id, tags);
  }

  DEG_id_tag_update_ex(bmain, id, tags);
}

/* allow scripts to update curve after editing manually */
static void rna_FCurve_update_data_ex(ID *id, FCurve *fcu, Main *bmain)
{
  sort_time_fcurve(*fcu);
  BKE_fcurve_deduplicate_keys(fcu);
  BKE_fcurve_handles_recalc(*fcu);

  rna_tag_animation_update(bmain, id);
}

/* RNA update callback for F-Curves after curve shape changes */
static void rna_FCurve_update_data(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  BLI_assert(ptr->type == RNA_FCurve);
  rna_FCurve_update_data_ex(ptr->owner_id, static_cast<FCurve *>(ptr->data), bmain);
}

static void rna_FCurve_update_data_relations(Main *bmain, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  DEG_relations_tag_update(bmain);
}

/* RNA update callback for F-Curves to indicate that there are copy-on-evaluation
 * tagging/flushing needed (e.g. for properties that affect how animation gets evaluated).
 */
static void rna_FCurve_update_eval(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  rna_tag_animation_update(bmain, ptr->owner_id);
}

static PointerRNA rna_FCurve_active_modifier_get(PointerRNA *ptr)
{
  FCurve *fcu = static_cast<FCurve *>(ptr->data);
  FModifier *fcm = find_active_fmodifier(&fcu->modifiers);
  return RNA_pointer_create_with_parent(*ptr, RNA_FModifier, fcm);
}

static void rna_FCurve_active_modifier_set(PointerRNA *ptr,
                                           PointerRNA value,
                                           ReportList * /*reports*/)
{
  FCurve *fcu = static_cast<FCurve *>(ptr->data);
  set_active_fmodifier(&fcu->modifiers, static_cast<FModifier *>(value.data));
}

static FModifier *rna_FCurve_modifiers_new(FCurve *fcu, int type)
{
  return add_fmodifier(&fcu->modifiers, type, fcu);
}

static void rna_FCurve_modifiers_remove(FCurve *fcu, ReportList *reports, PointerRNA *fcm_ptr)
{
  FModifier *fcm = static_cast<FModifier *>(fcm_ptr->data);
  if (BLI_findindex(&fcu->modifiers, fcm) == -1) {
    BKE_reportf(reports, RPT_ERROR, "F-Curve modifier '%s' not found in F-Curve", fcm->name);
    return;
  }

  remove_fmodifier(&fcu->modifiers, fcm);
  DEG_id_tag_update(fcm_ptr->owner_id, ID_RECALC_ANIMATION);
  fcm_ptr->invalidate();
}

static void rna_FModifier_active_set(PointerRNA *ptr, bool /*value*/)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);

  /* don't toggle, always switch on */
  fcm->flag |= FMODIFIER_FLAG_ACTIVE;
}

static void rna_FModifier_start_frame_set(PointerRNA *ptr, float value)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);

  CLAMP(value, MINAFRAMEF, MAXFRAMEF);
  fcm->sfra = value;

  /* XXX: maintain old offset? */
  fcm->efra = std::max(fcm->sfra, fcm->efra);
}

static void rna_FModifier_end_frame_set(PointerRNA *ptr, float value)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);

  CLAMP(value, MINAFRAMEF, MAXFRAMEF);
  fcm->efra = value;

  /* XXX: maintain old offset? */
  fcm->sfra = std::min(fcm->efra, fcm->sfra);
}

static void rna_FModifier_start_frame_range(
    PointerRNA * /*ptr*/, float *min, float *max, float * /*softmin*/, float * /*softmax*/)
{
  // FModifier *fcm = (FModifier *)ptr->data;

  /* Technically, "sfra <= efra" must hold; however, we can't strictly enforce that,
   * or else it becomes tricky to adjust the range, see: #36844.
   *
   * NOTE: we do not set soft-limits on lower bounds, as it's too confusing when you
   *       can't easily use the slider to set things here
   */
  *min = MINAFRAMEF;
  *max = MAXFRAMEF;
}

static void rna_FModifier_end_frame_range(
    PointerRNA *ptr, float *min, float *max, float *softmin, float *softmax)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);

  /* Technically, "sfra <= efra" must hold; however, we can't strictly enforce that,
   * or else it becomes tricky to adjust the range, see: #36844. */
  *min = MINAFRAMEF;
  *softmin = (fcm->flag & FMODIFIER_FLAG_RANGERESTRICT) ? fcm->sfra : MINAFRAMEF;

  *softmax = MAXFRAMEF;
  *max = MAXFRAMEF;
}

static void rna_FModifier_blending_range(
    PointerRNA *ptr, float *min, float *max, float * /*softmin*/, float * /*softmax*/)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);

  *min = 0.0f;
  *max = fcm->efra - fcm->sfra;
}

static void rna_FModifier_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;
  FModifier *fcm = static_cast<FModifier *>(ptr->data);

  if (fcm->curve && fcm->type == FMODIFIER_TYPE_CYCLES) {
    BKE_fcurve_handles_recalc(*fcm->curve);
  }

  rna_tag_animation_update(bmain, id);
}

static void rna_fModifier_name_set(PointerRNA *ptr, const char *value)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);
  BKE_fmodifier_name_set(fcm, value);
}

static void rna_FModifier_verify_data_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);
  const FModifierTypeInfo *fmi = fmodifier_get_typeinfo(fcm);

  /* call the verify callback on the modifier if applicable */
  if (fmi && fmi->verify_data) {
    fmi->verify_data(fcm);
  }

  rna_FModifier_update(bmain, scene, ptr);
}

static void rna_FModifier_active_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  FModifier *fm, *fmo = static_cast<FModifier *>(ptr->data);

  /* clear active state of other FModifiers in this list */
  for (fm = fmo->prev; fm; fm = fm->prev) {
    fm->flag &= ~FMODIFIER_FLAG_ACTIVE;
  }
  for (fm = fmo->next; fm; fm = fm->next) {
    fm->flag &= ~FMODIFIER_FLAG_ACTIVE;
  }

  rna_FModifier_update(bmain, scene, ptr);
}

static int rna_FModifierGenerator_coefficients_get_length(const PointerRNA *ptr,
                                                          int length[RNA_MAX_ARRAY_DIMENSION])
{
  const FModifier *fcm = static_cast<FModifier *>(ptr->data);
  const FMod_Generator *gen = static_cast<const FMod_Generator *>(fcm->data);

  if (gen) {
    length[0] = gen->arraysize;
  }
  else {
    length[0] = 0;
  }

  return length[0];
}

static void rna_FModifierGenerator_coefficients_get(PointerRNA *ptr, float *values)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);
  FMod_Generator *gen = static_cast<FMod_Generator *>(fcm->data);
  memcpy(values, gen->coefficients, gen->arraysize * sizeof(float));
}

static void rna_FModifierGenerator_coefficients_set(PointerRNA *ptr, const float *values)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);
  FMod_Generator *gen = static_cast<FMod_Generator *>(fcm->data);
  memcpy(gen->coefficients, values, gen->arraysize * sizeof(float));
}

static void rna_FModifierLimits_minx_set(PointerRNA *ptr, float value)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);
  FMod_Limits *data = static_cast<FMod_Limits *>(fcm->data);

  data->rect.xmin = value;

  data->rect.xmax = std::max(data->rect.xmin, data->rect.xmax);
}

static void rna_FModifierLimits_maxx_set(PointerRNA *ptr, float value)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);
  FMod_Limits *data = static_cast<FMod_Limits *>(fcm->data);

  data->rect.xmax = value;

  data->rect.xmin = std::min(data->rect.xmax, data->rect.xmin);
}

static void rna_FModifierLimits_miny_set(PointerRNA *ptr, float value)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);
  FMod_Limits *data = static_cast<FMod_Limits *>(fcm->data);

  data->rect.ymin = value;

  data->rect.ymax = std::max(data->rect.ymin, data->rect.ymax);
}

static void rna_FModifierLimits_maxy_set(PointerRNA *ptr, float value)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);
  FMod_Limits *data = static_cast<FMod_Limits *>(fcm->data);

  data->rect.ymax = value;

  data->rect.ymin = std::min(data->rect.ymax, data->rect.ymin);
}

static void rna_FModifierLimits_minx_range(
    PointerRNA * /*ptr*/, float *min, float *max, float * /*softmin*/, float * /*softmax*/)
{
  // FModifier *fcm = (FModifier *)ptr->data;
  // FMod_Limits *data = fcm->data;

  /* No soft-limits on lower bound -
   * it's too confusing when you can't easily use the slider to set things here. */
  *min = MINAFRAMEF;
  *max = MAXFRAMEF;
}

static void rna_FModifierLimits_maxx_range(
    PointerRNA *ptr, float *min, float *max, float *softmin, float *softmax)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);
  FMod_Limits *data = static_cast<FMod_Limits *>(fcm->data);

  *min = MINAFRAMEF;
  *softmin = (data->flag & FCM_LIMIT_XMIN) ? data->rect.xmin : MINAFRAMEF;

  *softmax = MAXFRAMEF;
  *max = MAXFRAMEF;
}

static void rna_FModifierLimits_miny_range(
    PointerRNA * /*ptr*/, float *min, float *max, float * /*softmin*/, float * /*softmax*/)
{
  // FModifier *fcm = (FModifier *)ptr->data;
  // FMod_Limits *data = fcm->data;

  /* No soft-limits on lower bound -
   * it's too confusing when you can't easily use the slider to set things here. */
  *min = -FLT_MAX;
  *max = FLT_MAX;
}

static void rna_FModifierLimits_maxy_range(
    PointerRNA *ptr, float *min, float *max, float *softmin, float *softmax)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);
  FMod_Limits *data = static_cast<FMod_Limits *>(fcm->data);

  *min = -FLT_MAX;
  *softmin = (data->flag & FCM_LIMIT_YMIN) ? data->rect.ymin : -FLT_MAX;

  *softmax = FLT_MAX;
  *max = FLT_MAX;
}

static void rna_FModifierStepped_start_frame_range(
    PointerRNA *ptr, float *min, float *max, float * /*softmin*/, float * /*softmax*/)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);
  FMod_Stepped *data = static_cast<FMod_Stepped *>(fcm->data);

  *min = MINAFRAMEF;
  *max = (data->flag & FCM_STEPPED_NO_AFTER) ? data->end_frame : MAXFRAMEF;
}

static void rna_FModifierStepped_end_frame_range(
    PointerRNA *ptr, float *min, float *max, float * /*softmin*/, float * /*softmax*/)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);
  FMod_Stepped *data = static_cast<FMod_Stepped *>(fcm->data);

  *min = (data->flag & FCM_STEPPED_NO_BEFORE) ? data->start_frame : MINAFRAMEF;
  *max = MAXFRAMEF;
}

static void rna_FModifierStepped_frame_start_set(PointerRNA *ptr, float value)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);
  FMod_Stepped *data = static_cast<FMod_Stepped *>(fcm->data);

  float prop_clamp_min = -FLT_MAX, prop_clamp_max = FLT_MAX, prop_soft_min, prop_soft_max;
  rna_FModifierStepped_start_frame_range(
      ptr, &prop_clamp_min, &prop_clamp_max, &prop_soft_min, &prop_soft_max);
  value = std::clamp(value, prop_clamp_min, prop_clamp_max);

  /* Need to set both step-data's start/end and the start/end on the base-data,
   * or else Restrict-Range doesn't work due to RNA-property shadowing (#52009)
   */
  data->start_frame = value;
  fcm->sfra = value;
}

static void rna_FModifierStepped_frame_end_set(PointerRNA *ptr, float value)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);
  FMod_Stepped *data = static_cast<FMod_Stepped *>(fcm->data);

  float prop_clamp_min = -FLT_MAX, prop_clamp_max = FLT_MAX, prop_soft_min, prop_soft_max;
  rna_FModifierStepped_end_frame_range(
      ptr, &prop_clamp_min, &prop_clamp_max, &prop_soft_min, &prop_soft_max);
  value = std::clamp(value, prop_clamp_min, prop_clamp_max);

  /* Need to set both step-data's start/end and the start/end on the base-data,
   * or else Restrict-Range doesn't work due to RNA-property shadowing (#52009)
   */
  data->end_frame = value;
  fcm->efra = value;
}

static BezTriple *rna_FKeyframe_points_insert(
    ID *id, FCurve *fcu, Main *bmain, float frame, float value, int flag, int keyframe_type)
{
  using namespace animrig;
  KeyframeSettings settings = get_keyframe_settings(false);
  settings.keyframe_type = eBezTriple_KeyframeType(keyframe_type);
  const SingleKeyingResult result = insert_vert_fcurve(
      fcu, {frame, value}, settings, eInsertKeyFlags(flag));

  if ((fcu->bezt) && (result == SingleKeyingResult::SUCCESS)) {
    rna_tag_animation_update(bmain, id);

    bool replace;
    const int index = BKE_fcurve_bezt_binarysearch_index(fcu->bezt, frame, fcu->totvert, &replace);

    return fcu->bezt + index;
  }

  return nullptr;
}

static void rna_FKeyframe_points_add(ID *id, FCurve *fcu, Main *bmain, int tot)
{
  if (tot <= 0) {
    return;
  }

  ED_keyframes_add(fcu, tot);
  rna_tag_animation_update(bmain, id);
}

static void rna_FKeyframe_points_remove(
    ID *id, FCurve *fcu, Main *bmain, ReportList *reports, PointerRNA *bezt_ptr, bool do_fast)
{
  BezTriple *bezt = static_cast<BezTriple *>(bezt_ptr->data);
  int index = int(bezt - fcu->bezt);
  if (index < 0 || index >= fcu->totvert) {
    BKE_report(reports, RPT_ERROR, "Keyframe not in F-Curve");
    return;
  }

  BKE_fcurve_delete_key(fcu, index);
  bezt_ptr->invalidate();

  if (!do_fast) {
    BKE_fcurve_handles_recalc(*fcu);
  }

  rna_tag_animation_update(bmain, id);
}

static void rna_FKeyframe_points_clear(ID *id, FCurve *fcu, Main *bmain)
{
  if (fcu) {
    BKE_fcurve_delete_keys_all(*fcu);
  }

  rna_tag_animation_update(bmain, id);
}

static void rna_FKeyframe_points_sort(ID *id, FCurve *fcu, Main *bmain)
{
  sort_time_fcurve(*fcu);
  rna_tag_animation_update(bmain, id);
}

static void rna_FKeyframe_points_deduplicate(ID *id, FCurve *fcu, Main *bmain)
{
  BKE_fcurve_deduplicate_keys(fcu);
  rna_tag_animation_update(bmain, id);
}

static void rna_FKeyframe_points_handles_recalc(ID *id, FCurve *fcu, Main *bmain)
{
  BKE_fcurve_handles_recalc(*fcu);
  rna_tag_animation_update(bmain, id);
}

static FCM_EnvelopeData *rna_FModifierEnvelope_points_add(
    ID *id, FModifier *fmod, Main *bmain, ReportList *reports, float frame)
{
  FCM_EnvelopeData fed;
  FMod_Envelope *env = static_cast<FMod_Envelope *>(fmod->data);
  int i;

  rna_tag_animation_update(bmain, id);

  /* init template data */
  fed.min = -1.0f;
  fed.max = 1.0f;
  fed.time = frame;
  fed.f1 = fed.f2 = 0;

  if (env->data) {
    bool exists;
    i = BKE_fcm_envelope_find_index(env->data, frame, env->totvert, &exists);
    if (exists) {
      BKE_reportf(reports, RPT_ERROR, "Already a control point at frame %.6f", frame);
      return nullptr;
    }

    /* Allocate memory for extra point, leaving space for it at index i. */
    FCM_EnvelopeData *new_data = MEM_new_array<FCM_EnvelopeData>(env->totvert + 1, __func__);
    std::copy_n(env->data, i, new_data);
    std::copy(env->data + i, env->data + env->totvert, new_data + i + 1);
    MEM_delete(env->data);
    env->data = new_data;
    env->totvert++;
  }
  else {
    env->data = MEM_new<FCM_EnvelopeData>("FCM_EnvelopeData");
    env->totvert = 1;
    i = 0;
  }

  /* add point to paste at index i */
  *(env->data + i) = fed;
  return (env->data + i);
}

static void rna_FModifierEnvelope_points_remove(
    ID *id, FModifier *fmod, Main *bmain, ReportList *reports, PointerRNA *point)
{
  FCM_EnvelopeData *cp = static_cast<FCM_EnvelopeData *>(point->data);
  FMod_Envelope *env = static_cast<FMod_Envelope *>(fmod->data);

  int index = int(cp - env->data);

  /* test point is in range */
  if (index < 0 || index >= env->totvert) {
    BKE_report(reports, RPT_ERROR, "Control point not in Envelope F-Modifier");
    return;
  }

  rna_tag_animation_update(bmain, id);

  if (env->totvert > 1) {
    /* Copy the data around the removed point to a smaller array. */
    FCM_EnvelopeData *new_data = MEM_new_array<FCM_EnvelopeData>(env->totvert - 1, __func__);
    std::copy_n(env->data, index, new_data);
    std::copy(env->data + index + 1, env->data + env->totvert, new_data + index);
    MEM_delete(env->data);
    env->data = new_data;
    env->totvert--;
  }
  else {
    /* just free array, since the only vert was deleted */
    if (env->data) {
      MEM_delete(env->data);
      env->data = nullptr;
    }
    env->totvert = 0;
  }
  point->invalidate();
}

static void rna_Keyframe_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  rna_tag_animation_update(bmain, ptr->owner_id);
}

static void rna_FModifier_show_expanded_set(PointerRNA *ptr, bool value)
{
  FModifier *fcm = static_cast<FModifier *>(ptr->data);
  SET_FLAG_FROM_TEST(fcm->ui_expand_flag, value, UI_PANEL_DATA_EXPAND_ROOT);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_fmodifier_generator(BlenderRNA *brna)
{
  static const EnumPropertyItem generator_mode_items[] = {
      {FCM_GENERATOR_POLYNOMIAL, "POLYNOMIAL", 0, "Expanded Polynomial", ""},
      {FCM_GENERATOR_POLYNOMIAL_FACTORISED,
       "POLYNOMIAL_FACTORISED",
       0,
       "Factorized Polynomial",
       ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "FModifierGenerator", "FModifier");
  srna.label("Generator F-Modifier")
      .description("Deterministically generate values for the modified F-Curve")
      .sdna_from("FMod_Generator", "data");

  /* define common props */
  srna.add_bool("use_additive")
      .sdna("flag", FCM_GENERATOR_ADDITIVE)
      .overridable_library()
      .label("Additive")
      .description(
          "Values generated by this modifier are applied on top of "
          "the existing values instead of overwriting them")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_enum("mode")
      .items(generator_mode_items)
      .overridable_library()
      .label("Mode")
      .description("Type of generator to use")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_verify_data_update");

  /* order of the polynomial */
  srna.add_int("poly_order")
      .overridable_library()
      .label("Polynomial Order")
      .description("The highest power of 'x' for this polynomial (number of coefficients - 1)")
      .range(1, 100)
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_verify_data_update");

  /* coefficients array */
  srna.add_float_array("coefficients", 32)
      .overridable_library()
      .dynamic("rna_FModifierGenerator_coefficients_get_length")
      .funcs("rna_FModifierGenerator_coefficients_get", "rna_FModifierGenerator_coefficients_set")
      .label("Coefficients")
      .description("Coefficients for 'x' (starting from lowest power of x^0)")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_verify_data_update");
}

/* --------- */

static void rna_def_fmodifier_function_generator(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_type_items[] = {
      {0, "SIN", 0, "Sine", ""},
      {1, "COS", 0, "Cosine", ""},
      {2, "TAN", 0, "Tangent", ""},
      {3, "SQRT", 0, "Square Root", ""},
      {4, "LN", 0, "Natural Logarithm", ""},
      {5, "SINC", 0, "Normalized Sine", "sin(x) / x"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "FModifierFunctionGenerator", "FModifier");
  srna.label("Built-In Function F-Modifier")
      .description("Generate values using a built-in function")
      .sdna_from("FMod_FunctionGenerator", "data");

  /* coefficients */
  srna.add_float("amplitude")
      .overridable_library()
      .label("Amplitude")
      .description("Scale factor determining the maximum/minimum values")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update")
      .default_value(1.0);

  srna.add_float("phase_multiplier")
      .overridable_library()
      .label("Phase Multiplier")
      .description("Scale factor determining the 'speed' of the function")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update")
      .default_value(1.0);

  srna.add_float("phase_offset")
      .overridable_library()
      .label("Phase Offset")
      .description("Constant factor to offset time by for function")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_float("value_offset")
      .overridable_library()
      .label("Value Offset")
      .description("Constant factor to offset values by")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  /* flags */
  srna.add_bool("use_additive")
      .overridable_library()
      .sdna("flag", FCM_GENERATOR_ADDITIVE)
      .label("Additive")
      .description(
          "Values generated by this modifier are applied on top of "
          "the existing values instead of overwriting them")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_enum("function_type")
      .overridable_library()
      .sdna("type")
      .items(prop_type_items)
      .label("Type")
      .description("Type of built-in function to use")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");
}

/* --------- */

static void rna_def_fmodifier_envelope_ctrl(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "FModifierEnvelopeControlPoint");
  srna.label("Envelope Control Point")
      .description("Control point for envelope F-Modifier")
      .sdna("FCM_EnvelopeData");

  /* min/max extents
   * - for now, these are allowed to go past each other, so that we can have inverted action
   * - technically, the range is limited by the settings in the envelope-modifier data, not here...
   */
  srna.add_float("min")
      .sdna("min")
      .overridable_library()
      .label("Minimum Value")
      .description("Lower bound of envelope at this control-point")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_float("max")
      .sdna("max")
      .overridable_library()
      .label("Maximum Value")
      .description("Upper bound of envelope at this control-point")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  /* Frame */
  srna.add_float("frame", PROP_TIME)
      .sdna("time")
      .overridable_library()
      .label("Frame")
      .description("Frame this control-point occurs on")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  /* TODO: */
  /* - selection flags (not implemented in UI yet though) */
}

static void rna_def_fmodifier_envelope_control_points(BlenderRNA *brna,
                                                      rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("FModifierEnvelopeControlPoints");
  rna::StructBuilder srna = rna::add_struct(brna, "FModifierEnvelopeControlPoints");
  srna.sdna("FModifier")
      .label("Control Points")
      .description("Control points defining the shape of the envelope");

  rna::FunctionBuilder func = srna.add_function("add", "rna_FModifierEnvelope_points_add");
  func.description("Add a control point to a FModifierEnvelope")
      .use_self_id()
      .use_main()
      .use_reports();
  func.add_float("frame")
      .label("")
      .description("Frame to add this control-point")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .required();
  func.add_pointer("point")
      .struct_type("FModifierEnvelopeControlPoint")
      .label("")
      .description("Newly created control-point")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_FModifierEnvelope_points_remove");
  func.description("Remove a control-point from an FModifierEnvelope")
      .use_self_id()
      .use_main()
      .use_reports();
  func.add_pointer("point")
      .struct_type("FModifierEnvelopeControlPoint")
      .label("")
      .description("Control-point to remove")
      .never_null()
      .required()
      .rna_pointer();
}

static void rna_def_fmodifier_envelope(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "FModifierEnvelope", "FModifier");
  srna.label("Envelope F-Modifier")
      .description("Scale the values of the modified F-Curve")
      .sdna_from("FMod_Envelope", "data");

  /* Collections */
  prop = srna.add_collection("control_points")
             .sdna("data", "totvert")
             .overridable_library()
             .struct_type("FModifierEnvelopeControlPoint")
             .label("Control Points")
             .description("Control points defining the shape of the envelope");
  rna_def_fmodifier_envelope_control_points(brna, prop);

  /* Range Settings */
  srna.add_float("reference_value")
      .sdna("midval")
      .overridable_library()
      .label("Reference Value")
      .description("Value that envelope's influence is centered around / based on")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_float("default_min")
      .sdna("min")
      .overridable_library()
      .label("Default Minimum")
      .description("Lower distance from Reference Value for 1:1 default influence")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update")
      .default_value(-1.0);

  srna.add_float("default_max")
      .sdna("max")
      .overridable_library()
      .label("Default Maximum")
      .description("Upper distance from Reference Value for 1:1 default influence")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update")
      .default_value(1.0);
}

/* --------- */

static void rna_def_fmodifier_cycles(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_type_items[] = {
      {FCM_EXTRAPOLATE_NONE, "NONE", 0, "No Cycles", "Don't do anything"},
      {FCM_EXTRAPOLATE_CYCLIC, "REPEAT", 0, "Repeat Motion", "Repeat keyframe range as-is"},
      {FCM_EXTRAPOLATE_CYCLIC_OFFSET,
       "REPEAT_OFFSET",
       0,
       "Repeat with Offset",
       "Repeat keyframe range, but with offset based on gradient between "
       "start and end values"},
      {FCM_EXTRAPOLATE_MIRROR,
       "MIRROR",
       0,
       "Repeat Mirrored",
       "Alternate between forward and reverse playback of keyframe range"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "FModifierCycles", "FModifier");
  srna.label("Cycles F-Modifier")
      .description("Repeat the values of the modified F-Curve")
      .sdna_from("FMod_Cycles", "data");

  /* before */
  srna.add_enum("mode_before")
      .overridable_library()
      .sdna("before_mode")
      .items(prop_type_items)
      .label("Before Mode")
      .description("Cycling mode to use before first keyframe")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_int("cycles_before")
      .overridable_library()
      .sdna("before_cycles")
      .label("Before Cycles")
      .description("Maximum number of cycles to allow before first keyframe (0 = infinite)")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  /* after */
  srna.add_enum("mode_after")
      .overridable_library()
      .sdna("after_mode")
      .items(prop_type_items)
      .label("After Mode")
      .description("Cycling mode to use after last keyframe")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_int("cycles_after")
      .overridable_library()
      .sdna("after_cycles")
      .label("After Cycles")
      .description("Maximum number of cycles to allow after last keyframe (0 = infinite)")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");
}

/* --------- */

static void rna_def_fmodifier_limits(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "FModifierLimits", "FModifier");
  srna.label("Limit F-Modifier")
      .description("Limit the time/value ranges of the modified F-Curve")
      .sdna_from("FMod_Limits", "data");

  srna.add_bool("use_min_x")
      .sdna("flag", FCM_LIMIT_XMIN)
      .overridable_library()
      .label("Minimum X")
      .description("Use the minimum X value")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_bool("use_min_y")
      .sdna("flag", FCM_LIMIT_YMIN)
      .overridable_library()
      .label("Minimum Y")
      .description("Use the minimum Y value")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_bool("use_max_x")
      .sdna("flag", FCM_LIMIT_XMAX)
      .overridable_library()
      .label("Maximum X")
      .description("Use the maximum X value")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_bool("use_max_y")
      .sdna("flag", FCM_LIMIT_YMAX)
      .overridable_library()
      .label("Maximum Y")
      .description("Use the maximum Y value")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_float("min_x")
      .sdna("rect.xmin")
      .overridable_library()
      .funcs(nullptr, "rna_FModifierLimits_minx_set", "rna_FModifierLimits_minx_range")
      .label("Minimum X")
      .description("Lowest X value to allow")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_float("min_y")
      .sdna("rect.ymin")
      .overridable_library()
      .funcs(nullptr, "rna_FModifierLimits_miny_set", "rna_FModifierLimits_miny_range")
      .label("Minimum Y")
      .description("Lowest Y value to allow")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_float("max_x")
      .sdna("rect.xmax")
      .overridable_library()
      .funcs(nullptr, "rna_FModifierLimits_maxx_set", "rna_FModifierLimits_maxx_range")
      .label("Maximum X")
      .description("Highest X value to allow")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_float("max_y")
      .sdna("rect.ymax")
      .overridable_library()
      .funcs(nullptr, "rna_FModifierLimits_maxy_set", "rna_FModifierLimits_maxy_range")
      .label("Maximum Y")
      .description("Highest Y value to allow")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");
}

/* --------- */

static void rna_def_fmodifier_noise(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_modification_items[] = {
      {FCM_NOISE_MODIF_REPLACE, "REPLACE", 0, "Replace", ""},
      {FCM_NOISE_MODIF_ADD, "ADD", 0, "Add", ""},
      {FCM_NOISE_MODIF_SUBTRACT, "SUBTRACT", 0, "Subtract", ""},
      {FCM_NOISE_MODIF_MULTIPLY, "MULTIPLY", 0, "Multiply", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "FModifierNoise", "FModifier");
  srna.label("Noise F-Modifier")
      .description("Give randomness to the modified F-Curve")
      .sdna_from("FMod_Noise", "data");

  srna.add_enum("blend_type")
      .sdna("modification")
      .items(prop_modification_items)
      .overridable_library()
      .label("Blend Type")
      .description("Method of modifying the existing F-Curve")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_float("scale")
      .sdna("size")
      .overridable_library()
      .label("Scale")
      .description("Scaling (in time) of the noise")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update")
      .default_value(1.0);

  srna.add_float("strength")
      .sdna("strength")
      .overridable_library()
      .label("Strength")
      .description("Amplitude of the noise - the amount that it modifies the underlying curve")
      .translation_context(BLT_I18NCONTEXT_AMOUNT)
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update")
      .default_value(1.0);

  srna.add_float("phase")
      .sdna("phase")
      .overridable_library()
      .label("Phase")
      .description("A random seed for the noise effect")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update")
      .default_value(1.0);

  srna.add_float("offset")
      .sdna("offset")
      .overridable_library()
      .label("Offset")
      .description("Time offset for the noise effect")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update")
      .default_value(0.0);

  srna.add_float("lacunarity")
      .sdna("lacunarity")
      .default_value(2.0)
      .overridable_library()
      .label("Lacunarity")
      .description(
          "Gap between successive frequencies. Depth needs to be greater than 0 "
          "for this to have an effect")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_float("roughness")
      .sdna("roughness")
      .default_value(0.5)
      .overridable_library()
      .label("Roughness")
      .description(
          "Amount of high frequency detail. Depth needs to be greater than 0 for "
          "this to have an effect")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_int("depth", PROP_UNSIGNED)
      .sdna("depth")
      .overridable_library()
      .label("Depth")
      .description("Amount of fine level detail present in the noise")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_bool("use_legacy_noise")
      .sdna("legacy_noise", 1)
      .overridable_library()
      .label("Legacy Noise")
      .description(
          "Use the legacy way of generating noise. Has the issue that it can "
          "produce values outside of -1/1")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");
}

/* --------- */

static void rna_def_fmodifier_stepped(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "FModifierStepped", "FModifier");
  srna.label("Stepped Interpolation F-Modifier")
      .description(
          "Hold each interpolated value from the F-Curve for several frames without "
          "changing the timing")
      .sdna_from("FMod_Stepped", "data");

  /* properties */
  srna.add_float("frame_step")
      .sdna("step_size")
      .overridable_library()
      .label("Step Size")
      .description("Number of frames to hold each value")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update")
      .default_value(2.0);

  srna.add_float("frame_offset")
      .sdna("offset")
      .overridable_library()
      .label("Offset")
      .description(
          "Reference number of frames before frames get held "
          "(use to get hold for '1-3' vs '5-7' holding patterns)")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_bool("use_frame_start")
      .sdna("flag", FCM_STEPPED_NO_BEFORE)
      .overridable_library()
      .label("Use Start Frame")
      .description("Restrict modifier to only act after its 'start' frame")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_bool("use_frame_end")
      .sdna("flag", FCM_STEPPED_NO_AFTER)
      .overridable_library()
      .label("Use End Frame")
      .description("Restrict modifier to only act before its 'end' frame")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_float("frame_start")
      .sdna("start_frame")
      .overridable_library()
      .funcs(nullptr,
             "rna_FModifierStepped_frame_start_set",
             "rna_FModifierStepped_start_frame_range")
      .label("Start Frame")
      .description("Frame that modifier's influence starts (if applicable)")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_float("frame_end")
      .sdna("end_frame")
      .overridable_library()
      .funcs(nullptr, "rna_FModifierStepped_frame_end_set", "rna_FModifierStepped_end_frame_range")
      .label("End Frame")
      .description("Frame that modifier's influence ends (if applicable)")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");
}

/* --------- */

static void rna_def_fmodifier_smooth(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "FModifierSmooth", "FModifier");
  srna.label("Smooth F-Modifier")
      .description("Smooth curve using Gaussian smoothing")
      .sdna_from("FMod_Smooth", "data");

  srna.add_float("sigma", PROP_TIME)
      .sdna("sigma")
      .overridable_library()
      .range(0.1, 100.0)
      .soft_range(0.1, 2.0)
      .step(0.05)
      .label("Sigma")
      .description(
          "The shape of the Gaussian distribution in frames. Lower values will "
          "increase sharpness across the Filter Width.")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");

  srna.add_int("filter_width", PROP_TIME)
      .sdna("filter_width")
      .overridable_library()
      .range(1, 32)
      .label("Filter Width")
      .description(
          "The number of frames to average around each keyframe. Higher values "
          "allow more smoothing, but will decrease performance.")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FModifier_update");
}

/* --------- */

static void rna_def_fmodifier(BlenderRNA *brna)
{
  /* base struct definition */
  rna::StructBuilder srna = rna::add_struct(brna, "FModifier");
  srna.refine_func("rna_FModifierType_refine")
      .label("F-Modifier")
      .description("Modifier for values of F-Curve");

  /* name */
  srna.add_string("name")
      .funcs(nullptr, nullptr, "rna_fModifier_name_set")
      .label("Name")
      .description("F-Curve Modifier name")
      .update(NC_OBJECT | ND_MODIFIER | NA_RENAME)
      .name_property();

  /* type */
  srna.add_enum("type")
      .editable(false)
      .items(rna_enum_fmodifier_type_items)
      .translation_context(BLT_I18NCONTEXT_ID_ACTION)
      .label("Type")
      .description("F-Curve Modifier Type");

  /* settings */
  srna.add_bool("show_expanded")
      .no_deg_update()
      .sdna("ui_expand_flag")
      // .overridable_library()
      .funcs(nullptr, "rna_FModifier_show_expanded_set")
      .label("Expanded")
      .description("F-Curve Modifier's panel is expanded in UI")
      .icon(ICON_RIGHTARROW, 1);

  srna.add_bool("mute")
      .sdna("flag", FMODIFIER_FLAG_MUTED)
      .overridable_library()
      .label("Enabled")
      .description("Enable F-Curve modifier evaluation")
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_FModifier_update")
      .icon(ICON_CHECKBOX_HLT, -1);

  srna.add_bool("is_valid")
      .editable(false)
      .sdna_negative("flag", FMODIFIER_FLAG_DISABLED)
      // .overridable_library()
      .label("Disabled")
      .description("F-Curve Modifier has invalid settings and will not be evaluated")
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_FModifier_update");

  /* TODO: setting this to true must ensure that all others in stack are turned off too... */
  srna.add_bool("active")
      .sdna("flag", FMODIFIER_FLAG_ACTIVE)
      .overridable_library()
      .label("Active")
      .description("F-Curve modifier will show settings in the editor")
      .funcs(nullptr, "rna_FModifier_active_set")
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_FModifier_active_update")
      .icon(ICON_RADIOBUT_OFF, 1);

  /* restricted range */
  srna.add_bool("use_restricted_range")
      .sdna("flag", FMODIFIER_FLAG_RANGERESTRICT)
      .overridable_library()
      .label("Restrict Frame Range")
      .description(
          "F-Curve Modifier is only applied for the specified frame range to help "
          "mask off effects in order to chain them")
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_FModifier_update");

  srna.add_float("frame_start")
      .sdna("sfra")
      .overridable_library()
      .funcs(nullptr, "rna_FModifier_start_frame_set", "rna_FModifier_start_frame_range")
      .label("Start Frame")
      .description("Frame that modifier's influence starts (if Restrict Frame Range is in use)")
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_FModifier_update");

  srna.add_float("frame_end")
      .sdna("efra")
      .overridable_library()
      .funcs(nullptr, "rna_FModifier_end_frame_set", "rna_FModifier_end_frame_range")
      .label("End Frame")
      .description("Frame that modifier's influence ends (if Restrict Frame Range is in use)")
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_FModifier_update");

  srna.add_float("blend_in")
      .sdna("blendin")
      .overridable_library()
      .funcs(nullptr, nullptr, "rna_FModifier_blending_range")
      .label("Blend In")
      .description("Number of frames from start frame for influence to take effect")
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_FModifier_update");

  srna.add_float("blend_out")
      .sdna("blendout")
      .overridable_library()
      .funcs(nullptr, nullptr, "rna_FModifier_blending_range")
      .label("Blend Out")
      .description("Number of frames from end frame for influence to fade out")
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_FModifier_update");

  /* influence */
  srna.add_bool("use_influence")
      .sdna("flag", FMODIFIER_FLAG_USEINFLUENCE)
      .overridable_library()
      .label("Use Influence")
      .description("F-Curve Modifier's effects will be tempered by a default factor")
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_FModifier_update");

  srna.add_float("influence", PROP_FACTOR)
      .sdna("influence")
      .overridable_library()
      .range(0.0f, 1.0f)
      .default_value(1.0f)
      .label("Influence")
      .description("Amount of influence F-Curve Modifier will have when not fading in/out")
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_FModifier_update");
}

/* *********************** */

static void rna_def_drivertarget(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_trans_chan_items[] = {
      {DTAR_TRANSCHAN_LOCX, "LOC_X", 0, "X Location", ""},
      {DTAR_TRANSCHAN_LOCY, "LOC_Y", 0, "Y Location", ""},
      {DTAR_TRANSCHAN_LOCZ, "LOC_Z", 0, "Z Location", ""},
      RNA_ENUM_ITEM_SEPR,
      {DTAR_TRANSCHAN_ROTX, "ROT_X", 0, "X Rotation", ""},
      {DTAR_TRANSCHAN_ROTY, "ROT_Y", 0, "Y Rotation", ""},
      {DTAR_TRANSCHAN_ROTZ, "ROT_Z", 0, "Z Rotation", ""},
      {DTAR_TRANSCHAN_ROTW, "ROT_W", 0, "W Rotation", ""},
      RNA_ENUM_ITEM_SEPR,
      {DTAR_TRANSCHAN_SCALEX, "SCALE_X", 0, "X Scale", ""},
      {DTAR_TRANSCHAN_SCALEY, "SCALE_Y", 0, "Y Scale", ""},
      {DTAR_TRANSCHAN_SCALEZ, "SCALE_Z", 0, "Z Scale", ""},
      {DTAR_TRANSCHAN_SCALE_AVG, "SCALE_AVG", 0, "Average Scale", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_local_space_items[] = {
      {0,
       "WORLD_SPACE",
       0,
       "World Space",
       "Transforms include effects of parenting/restpose and constraints"},
      {DTAR_FLAG_LOCALSPACE,
       "TRANSFORM_SPACE",
       0,
       "Transform Space",
       "Transforms don't include parenting/restpose or constraints"},
      {DTAR_FLAG_LOCALSPACE | DTAR_FLAG_LOCAL_CONSTS,
       "LOCAL_SPACE",
       0,
       "Local Space",
       "Transforms include effects of constraints but not "
       "parenting/restpose"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "DriverTarget");
  srna.label("Driver Target").description("Source of input values for driver variables");

  /* Target Properties - ID-block to Drive */
  srna.add_pointer("id")
      .struct_type("ID")
      .editable()
      .id_refcount(false)
      .overridable_library()
      .editable_func("rna_DriverTarget_id_editable")
      .funcs(nullptr, "rna_DriverTarget_id_set", "rna_DriverTarget_id_typef")
      .label("ID")
      .description(
          "ID-block that the specific property used can be found from "
          "(id_type property must be set first)")
      .update("rna_DriverTarget_update_data");

  srna.add_enum("id_type")
      .sdna("idtype")
      .items(rna_enum_id_type_items)
      .default_value(ID_OB)
      .funcs(nullptr, "rna_DriverTarget_id_type_set")
      .editable_func("rna_DriverTarget_id_type_editable")
      .label("ID Type")
      .description("Type of ID-block that can be used")
      .translation_context(BLT_I18NCONTEXT_ID_ID)
      .update("rna_DriverTarget_update_data");

  /* Target Properties - Property to Drive */
  srna.add_string("data_path")
      .funcs("rna_DriverTarget_RnaPath_get",
             "rna_DriverTarget_RnaPath_length",
             "rna_DriverTarget_RnaPath_set")
      .label("Data Path")
      .description("RNA Path (from ID-block) to property used")
      .update("rna_DriverTarget_update_data");

  srna.add_string("bone_target")
      .sdna("pchan_name")
      .label("Bone Name")
      .description("Name of PoseBone to use as target")
      .update("rna_DriverTarget_update_data");

  srna.add_enum("transform_type")
      .sdna("transChan")
      .items(prop_trans_chan_items)
      .label("Type")
      .description("Driver variable type")
      .update("rna_DriverTarget_update_data");

  srna.add_enum("rotation_mode")
      .sdna("rotation_mode")
      .items(rna_enum_driver_target_rotation_mode_items)
      .label("Rotation Mode")
      .description("Mode for calculating rotation channel values")
      .update("rna_DriverTarget_update_data");

  srna.add_enum("transform_space")
      .sdna_bitflag("flag")
      .items(prop_local_space_items)
      .label("Transform Space")
      .description("Space in which transforms are used")
      .update("rna_DriverTarget_update_data");

  srna.add_enum("context_property")
      .sdna("context_property")
      .items(rna_enum_driver_target_context_property_items)
      .default_value(DTAR_CONTEXT_PROPERTY_ACTIVE_SCENE)
      .label("Context Property")
      .description("Type of a context-dependent data-block to access property from")
      .update("rna_DriverTarget_update_data");

  srna.add_bool("use_fallback_value")
      .sdna("options", DTAR_OPTION_USE_FALLBACK)
      .label("Use Fallback")
      .description(
          "Use the fallback value if the data path cannot be resolved, instead "
          "of failing to evaluate the driver")
      .update("rna_DriverTarget_update_data");

  srna.add_float("fallback_value")
      .sdna("fallback_value")
      .label("Fallback")
      .description("The value to use if the data path cannot be resolved")
      .update("rna_DriverTarget_update_data");

  srna.add_bool("is_fallback_used")
      .sdna("flag", DTAR_FLAG_FALLBACK_USED)
      .editable(false)
      .label("Is Fallback Used")
      .description("Indicates that the most recent variable evaluation used the fallback value");
}

static void rna_def_drivervar(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_type_items[] = {
      {DVAR_TYPE_SINGLE_PROP,
       "SINGLE_PROP",
       ICON_RNA,
       "Single Property",
       "Use the value from some RNA property"},
      {DVAR_TYPE_TRANSFORM_CHAN,
       "TRANSFORMS",
       ICON_DRIVER_TRANSFORM,
       "Transform Channel",
       "Final transformation value of object or bone"},
      {DVAR_TYPE_ROT_DIFF,
       "ROTATION_DIFF",
       ICON_DRIVER_ROTATIONAL_DIFFERENCE,
       "Rotational Difference",
       "Use the angle between two bones"},
      {DVAR_TYPE_LOC_DIFF,
       "LOC_DIFF",
       ICON_DRIVER_DISTANCE,
       "Distance",
       "Distance between two bones or objects"},
      {DVAR_TYPE_CONTEXT_PROP,
       "CONTEXT_PROP",
       ICON_RNA,
       "Context Property",
       "Use the value from some RNA property within the current evaluation context"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "DriverVariable");
  srna.sdna("DriverVar")
      .label("Driver Variable")
      .description("Variable from some source/target for driver relationship");

  /* Variable Name */
  srna.add_string("name")
      .name_property()
      .funcs(nullptr, nullptr, "rna_DriverVariable_name_set")
      .label("Name")
      .description(
          "Name to use in scripted expressions/functions (no spaces or dots are allowed, "
          "and must start with a letter)")
      .update("rna_DriverVariable_update_name");

  /* Enums */
  srna.add_enum("type")
      .items(prop_type_items)
      .funcs(nullptr, "rna_DriverVariable_type_set")
      .label("Type")
      .description("Driver variable type")
      .update("rna_DriverVariable_update_data");

  /* Targets */
  /* TODO: for nicer API, only expose the relevant props via subclassing,
   *       instead of exposing the collection of targets */
  srna.add_collection("targets")
      .sdna("targets", "num_targets")
      .struct_type("DriverTarget")
      .overridable_library()
      .label("Targets")
      .description("Sources of input data for evaluating this variable");

  /* Name Validity Flags */
  srna.add_bool("is_name_valid")
      .sdna_negative("flag", DVAR_FLAG_INVALID_NAME)
      .editable(false)
      .label("Is Name Valid")
      .description("Is this a valid name for a driver variable");
}

/* channeldriver.variables.* */
static void rna_def_channeldriver_variables(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  // PropertyRNA *prop;

  cprop.srna("ChannelDriverVariables");
  rna::StructBuilder srna = rna::add_struct(brna, "ChannelDriverVariables");
  srna.sdna("ChannelDriver")
      .label("ChannelDriver Variables")
      .description("Collection of channel driver Variables");

  /* add variable */
  rna::FunctionBuilder func = srna.add_function("new", "rna_Driver_new_variable");
  func.description("Add a new variable for the driver");
  /* return type */
  func.add_pointer("var")
      .struct_type("DriverVariable")
      .label("")
      .description("Newly created Driver Variable")
      .never_null()
      .function_return();

  /* remove variable */
  func = srna.add_function("remove", "rna_Driver_remove_variable");
  func.description("Remove an existing variable from the driver").use_reports();
  /* target to remove */
  func.add_pointer("variable")
      .struct_type("DriverVariable")
      .label("")
      .description("Variable to remove from the driver")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_channeldriver(BlenderRNA *brna)
{
  PropertyRNA *prop;

  static const EnumPropertyItem prop_type_items[] = {
      {DRIVER_TYPE_AVERAGE, "AVERAGE", 0, "Averaged Value", ""},
      {DRIVER_TYPE_SUM, "SUM", 0, "Sum Values", ""},
      {DRIVER_TYPE_PYTHON, "SCRIPTED", 0, "Scripted Expression", ""},
      {DRIVER_TYPE_MIN, "MIN", 0, "Minimum Value", ""},
      {DRIVER_TYPE_MAX, "MAX", 0, "Maximum Value", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Driver");
  srna.sdna("ChannelDriver")
      .label("Driver")
      .description("Driver for the value of a setting based on an external value")
      .icon(ICON_DRIVER);

  /* Enums */
  srna.add_enum("type")
      .items(prop_type_items)
      .label("Type")
      .description("Driver type")
      .update("rna_ChannelDriver_update_data");

  /* String values */
  srna.add_string("expression")
      .label("Expression")
      .description("Expression to use for Scripted Expression")
      .update("rna_ChannelDriver_update_expr");

  /* Collections */
  prop = srna.add_collection("variables")
             .sdna("variables")
             .struct_type("DriverVariable")
             .overridable_library()
             .label("Variables")
             .description("Properties acting as inputs for this driver");
  rna_def_channeldriver_variables(brna, prop);

  /* Settings */
  srna.add_bool("use_self")
      .sdna("flag", DRIVER_FLAG_USE_SELF)
      .label("Use Self")
      .description(
          "Include a 'self' variable in the name-space, "
          "so drivers can easily reference the data being modified (object, bone, etc...)");

  /* State Info (for Debugging) */
  srna.add_bool("is_valid")
      .sdna_negative("flag", DRIVER_FLAG_INVALID)
      .label("Invalid")
      .description("Driver could not be evaluated in past, so should be skipped");

  srna.add_bool("is_simple_expression")
      .editable(false)
      .funcs("rna_ChannelDriver_is_simple_expression_get")
      .label("Simple Expression")
      .description(
          "The scripted expression can be evaluated without using the full Python interpreter");

  /* Functions */
  RNA_api_drivers(srna);
}

/* *********************** */

static void rna_def_fpoint(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "FCurveSample");
  srna.sdna("FPoint").label("F-Curve Sample").description("Sample point for F-Curve");

  /* Boolean values */
  srna.add_bool("select")
      .sdna("flag", 1)
      .label("Select")
      .description("Selection status")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_SELECTED);

  /* Vector value */
  srna.add_float_array("co", 2, PROP_COORDS) /* keyframes are dimensionless */
      .sdna("vec")
      .label("Point")
      .description("Point coordinates")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED);
}

/**
 * Duplicate of #BezTriple in `rna_curve.cc`
 * but with F-Curve specific options updates/functionality.
 */
static void rna_def_fkeyframe(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "Keyframe");
  srna.sdna("BezTriple")
      .label("Keyframe")
      .description("Bézier curve point with two handles defining a Keyframe on an F-Curve");

  /* Boolean values */
  srna.add_bool("select_left_handle")
      .sdna("f1", SELECT)
      .label("Handle 1 selected")
      .description("Left handle selection status")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_SELECTED);

  srna.add_bool("select_right_handle")
      .sdna("f3", SELECT)
      .label("Handle 2 selected")
      .description("Right handle selection status")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_SELECTED);

  srna.add_bool("select_control_point")
      .sdna("f2", SELECT)
      .label("Select")
      .description("Control point selection status")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_SELECTED);

  /* Enums */
  srna.add_enum("handle_left_type")
      .sdna("h1")
      .items(rna_enum_keyframe_handle_type_items)
      .label("Left Handle Type")
      .description("Handle types")
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_Keyframe_update");

  srna.add_enum("handle_right_type")
      .sdna("h2")
      .items(rna_enum_keyframe_handle_type_items)
      .label("Right Handle Type")
      .description("Handle types")
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_Keyframe_update");

  srna.add_enum("interpolation")
      .sdna("ipo")
      .items(rna_enum_beztriple_interpolation_mode_items)
      .label("Interpolation")
      .description(
          "Interpolation method to use for segment of the F-Curve from "
          "this Keyframe until the next Keyframe")
      .translation_context(BLT_I18NCONTEXT_ID_ACTION)
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_Keyframe_update");

  srna.add_enum("type")
      .sdna("hide")
      .items(rna_enum_beztriple_keyframe_type_items)
      .label("Type")
      .description("Type of keyframe (for visual purposes only)")
      .translation_context(BLT_I18NCONTEXT_ID_ACTION)
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_Keyframe_update");

  srna.add_enum("easing")
      .sdna("easing")
      .items(rna_enum_beztriple_interpolation_easing_items)
      .label("Easing")
      .description(
          "Which ends of the segment between this and the next keyframe easing "
          "interpolation is applied to")
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_Keyframe_update");

  srna.add_float("back")
      .sdna("back")
      .label("Back")
      .description("Amount of overshoot for 'back' easing")
      .translation_context(BLT_I18NCONTEXT_ID_ACTION)
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_Keyframe_update");

  srna.add_float("amplitude")
      .sdna("amplitude")
      .range(0.0f, FLT_MAX) /* only positive values... */
      .label("Amplitude")
      .description("Amount to boost elastic bounces for 'elastic' easing")
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_Keyframe_update");

  srna.add_float("period")
      .sdna("period")
      .label("Period")
      .description("Time between bounces for elastic easing")
      .update(NC_ANIMATION | ND_KEYFRAME_PROP, "rna_Keyframe_update");

  /* Vector values */
  srna.add_float_array("handle_left", 2, PROP_COORDS) /* keyframes are dimensionless */
      .funcs("rna_FKeyframe_handle1_get", "rna_FKeyframe_handle1_set")
      .label("Left Handle")
      .description("Coordinates of the left handle (before the control point)")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_Keyframe_update");

  srna.add_float_array("co", 2, PROP_COORDS) /* keyframes are dimensionless */
      .funcs("rna_FKeyframe_ctrlpoint_get", "rna_FKeyframe_ctrlpoint_set")
      .label("Control Point")
      .description("Coordinates of the control point")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_Keyframe_update");

  srna.add_float_array("co_ui", 2, PROP_COORDS) /* keyframes are dimensionless */
      .funcs("rna_FKeyframe_ctrlpoint_get", "rna_FKeyframe_ctrlpoint_ui_set")
      .label("Control Point")
      .description(
          "Coordinates of the control point. Note: Changing this value also updates the handles "
          "similar to using the graph editor transform operator")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_Keyframe_update");

  srna.add_float_array("handle_right", 2, PROP_COORDS) /* keyframes are dimensionless */
      .funcs("rna_FKeyframe_handle2_get", "rna_FKeyframe_handle2_set")
      .label("Right Handle")
      .description("Coordinates of the right handle (after the control point)")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_Keyframe_update");
}

static void rna_def_fcurve_modifiers(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  /* add modifiers */

  cprop.srna("FCurveModifiers");
  rna::StructBuilder srna = rna::add_struct(brna, "FCurveModifiers");
  srna.sdna("FCurve").label("F-Curve Modifiers").description("Collection of F-Curve Modifiers");

  /* Collection active property */
  srna.add_pointer("active")
      .struct_type("FModifier")
      .overridable_library()
      .funcs("rna_FCurve_active_modifier_get", "rna_FCurve_active_modifier_set")
      .editable()
      .label("Active F-Curve Modifier")
      .description("Active F-Curve Modifier");

  /* Constraint collection */
  rna::FunctionBuilder func = srna.add_function("new", "rna_FCurve_modifiers_new");
  func.description("Add a constraint to this object");
  /* return type */
  func.add_pointer("fmodifier")
      .struct_type("FModifier")
      .label("")
      .description("New fmodifier")
      .function_return();
  /* object to add */
  func.add_enum("type")
      .label("")
      .description("Constraint type to add")
      .items(rna_enum_fmodifier_type_items)
      .default_value(1)
      .required();

  func = srna.add_function("remove", "rna_FCurve_modifiers_remove");
  func.use_reports().description("Remove a modifier from this F-Curve");
  /* modifier to remove */
  func.add_pointer("modifier")
      .struct_type("FModifier")
      .label("")
      .description("Removed modifier")
      .never_null()
      .required()
      .rna_pointer_ref();
}

/* fcurve.keyframe_points */
static void rna_def_fcurve_keyframe_points(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  static const EnumPropertyItem keyframe_flag_items[] = {
      {INSERTKEY_REPLACE,
       "REPLACE",
       0,
       "Replace",
       "Don't add any new keyframes, but just replace existing ones"},
      {INSERTKEY_NEEDED, "NEEDED", 0, "Needed", "Only adds keyframes that are needed"},
      {INSERTKEY_FAST,
       "FAST",
       0,
       "Fast",
       "Fast keyframe insertion to avoid recalculating the curve each time"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  cprop.srna("FCurveKeyframePoints");
  rna::StructBuilder srna = rna::add_struct(brna, "FCurveKeyframePoints");
  srna.sdna("FCurve").label("Keyframe Points").description("Collection of keyframe points");

  rna::FunctionBuilder func = srna.add_function("insert", "rna_FKeyframe_points_insert");
  func.description("Add a keyframe point to a F-Curve").use_self_id().use_main();
  func.add_float("frame")
      .label("")
      .description("X Value of this keyframe point")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .required();
  func.add_float("value")
      .label("")
      .description("Y Value of this keyframe point")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .required();
  func.add_enum_flag("options")
      .label("")
      .description("Keyframe options")
      .items(keyframe_flag_items);
  func.add_enum("keyframe_type")
      .label("")
      .description("Type of keyframe to insert")
      .items(rna_enum_beztriple_keyframe_type_items)
      .default_value(BEZT_KEYTYPE_KEYFRAME);
  func.add_pointer("keyframe")
      .struct_type("Keyframe")
      .label("")
      .description("Newly created keyframe")
      .function_return();

  func = srna.add_function("add", "rna_FKeyframe_points_add");
  func.description("Add a keyframe point to a F-Curve").use_self_id().use_main();
  func.add_int("count")
      .label("Number")
      .description("Number of points to add to the spline")
      .default_value(1)
      .range(0, INT_MAX)
      .required();

  func = srna.add_function("remove", "rna_FKeyframe_points_remove");
  func.description("Remove keyframe from an F-Curve").use_self_id().use_main().use_reports();
  func.add_pointer("keyframe")
      .struct_type("Keyframe")
      .label("")
      .description("Keyframe to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  /* optional */
  func.add_bool("fast").label("Fast").description(
      "Fast keyframe removal to avoid recalculating the curve each time");

  func = srna.add_function("clear", "rna_FKeyframe_points_clear");
  func.description("Remove all keyframes from an F-Curve").use_self_id().use_main();

  func = srna.add_function("sort", "rna_FKeyframe_points_sort");
  func.description("Ensure all keyframe points are chronologically sorted")
      .use_self_id()
      .use_main();

  func = srna.add_function("deduplicate", "rna_FKeyframe_points_deduplicate");
  func.description(
          "Ensure there are no duplicate keys. Assumes that the points have already been sorted")
      .use_self_id()
      .use_main();

  func = srna.add_function("handles_recalc", "rna_FKeyframe_points_handles_recalc");
  func.description(
          "Update handles after modifications to the keyframe points, to "
          "update things like auto-clamping")
      .use_self_id()
      .use_main();
}

static void rna_def_fcurve(BlenderRNA *brna)
{
  PropertyRNA *prop;

  static const EnumPropertyItem prop_mode_extend_items[] = {
      {FCURVE_EXTRAPOLATE_CONSTANT,
       "CONSTANT",
       0,
       "Constant",
       "Hold values of endpoint keyframes"},
      {FCURVE_EXTRAPOLATE_LINEAR,
       "LINEAR",
       0,
       "Linear",
       "Use slope of curve leading in/out of endpoint keyframes"},
      {0, nullptr, 0, nullptr, nullptr},
  };
  static const EnumPropertyItem prop_mode_color_items[] = {
      {FCURVE_COLOR_AUTO_RAINBOW,
       "AUTO_RAINBOW",
       0,
       "Auto Rainbow",
       "Cycle through the rainbow, trying to give each curve a unique color"},
      {FCURVE_COLOR_AUTO_RGB,
       "AUTO_RGB",
       0,
       "Auto XYZ to RGB",
       "Use axis colors for transform and color properties, and auto-rainbow for the rest"},
      {FCURVE_COLOR_AUTO_YRGB,
       "AUTO_YRGB",
       0,
       "Auto WXYZ to YRGB",
       "Use WXYZ axis colors for quaternion/axis-angle rotations, XYZ axis colors for other "
       "transform and color properties, and auto-rainbow for the rest"},
      {FCURVE_COLOR_CUSTOM,
       "CUSTOM",
       0,
       "User Defined",
       "Use custom hand-picked color for F-Curve"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "FCurve");
  srna.label("F-Curve")
      .description("F-Curve defining values of a period of time")
      .icon(ICON_ANIM_DATA)
      .path_func("rna_FCurve_path");

  /* Enums */
  srna.add_enum("extrapolation")
      .sdna("extend")
      .items(prop_mode_extend_items)
      .label("Extrapolation")
      .description("Method used for evaluating value of F-Curve outside first and last keyframes")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FCurve_update_data");

  /* Pointers */
  srna.add_pointer("driver").overridable_library().editable(false).label("Driver").description(
      "Channel Driver (only set for Driver F-Curves)");

  srna.add_pointer("group")
      .sdna("grp")
      .editable()
      .no_ownership()
      .label("Group")
      .description("Action Group that this F-Curve belongs to")
      .funcs(nullptr, "rna_FCurve_group_set")
      .update(NC_ANIMATION);

  /* Path + Array Index */
  srna.add_string("data_path")
      .funcs("rna_FCurve_RnaPath_get", "rna_FCurve_RnaPath_length", "rna_FCurve_RnaPath_set")
      .label("Data Path")
      .description("RNA Path to property affected by F-Curve")
      /* XXX need an update callback for this to that animation gets evaluated */
      .update(NC_ANIMATION, "rna_FCurve_update_data_relations");

  /* called 'index' when given as function arg */
  srna.add_int("array_index", PROP_UNSIGNED)
      .label("RNA Array Index")
      .description("Index to the specific property affected by F-Curve if applicable")
      /* XXX need an update callback for this so that animation gets evaluated */
      .update(NC_ANIMATION, "rna_FCurve_update_data_relations");

  /* Color */
  srna.add_enum("color_mode")
      .items(prop_mode_color_items)
      .label("Color Mode")
      .description("Method used to determine color of F-Curve in Graph Editor")
      .update(NC_ANIMATION);

  srna.add_float_array("color", 3, PROP_COLOR_GAMMA)
      .range(0.0f, 1.0f)
      .label("Color")
      .description("Color of the F-Curve in the Graph Editor")
      .update(NC_ANIMATION);

  /* Flags */
  srna.add_bool("select")
      .sdna("flag", FCURVE_SELECTED)
      .label("Select")
      .description("F-Curve is selected for editing")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_SELECTED);

  srna.add_bool("lock")
      .sdna("flag", FCURVE_PROTECTED)
      .label("Lock")
      .description("F-Curve's settings cannot be edited")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED)
      .icon(ICON_UNLOCKED, 1);

  srna.add_bool("mute")
      .sdna("flag", FCURVE_MUTED)
      .overridable_library()
      .label("Muted")
      .description("Disable F-Curve evaluation")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, "rna_FCurve_update_eval")
      .icon(ICON_CHECKBOX_HLT, -1);

  srna.add_bool("use_modifiers")
      .sdna_negative("flag", FCURVE_MOD_OFF)
      .overridable_library()
      .label("Use Modifiers")
      .description("Enable F-Curve modifier evaluation for the whole F-Curve")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, "rna_FCurve_update_eval")
      .icon(ICON_MODIFIER_OFF, 1);

  srna.add_bool("hide")
      .sdna_negative("flag", FCURVE_VISIBLE)
      .label("Hide")
      .description("F-Curve and its keyframes are hidden in the Graph Editor graphs")
      .update(NC_SPACE | ND_SPACE_GRAPH)
      .icon(ICON_HIDE_ON, -1);

  srna.add_enum("auto_smoothing")
      .items(rna_enum_fcurve_auto_smoothing_items)
      .label("Auto Handle Smoothing")
      .description("Algorithm used to compute automatic handles")
      .update(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, "rna_FCurve_update_data");

  /* State Info (for Debugging) */
  srna.add_bool("is_valid")
      .funcs("rna_FCurve_is_valid_get", "rna_FCurve_is_valid_set")
      .label("Valid")
      .description("Deprecated, always true (resolve the data path to check if it is valid)");

  srna.add_bool("is_empty")
      .funcs("rna_FCurve_is_empty_get")
      .editable(false)
      .label("Empty")
      .description(
          "True if the curve contributes no animation due to lack of "
          "keyframes or useful modifiers, and should be deleted");

  /* Collections */
  srna.add_collection("sampled_points")
      .sdna("fpt", "totvert")
      .struct_type("FCurveSample")
      .label("Sampled Points")
      .description("Sampled animation data");

  prop = srna.add_collection("keyframe_points")
             .sdna("bezt", "totvert")
             .struct_type("Keyframe")
             .label("Keyframes")
             .description("User-editable keyframes");
  rna_def_fcurve_keyframe_points(brna, prop);

  prop = srna.add_collection("modifiers")
             .struct_type("FModifier")
             .label("Modifiers")
             .description("Modifiers affecting the shape of the F-Curve");
  rna_def_fcurve_modifiers(brna, prop);

  /* Functions */
  /* -- evaluate -- */
  rna::FunctionBuilder func = srna.add_function("evaluate", "evaluate_fcurve");
  func
      /* calls the C/API direct */
      .description("Evaluate F-Curve");
  func.add_float("frame")
      .label("Frame")
      .description("Evaluate F-Curve at given frame")
      .default_value(1.0f)
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .required();
  /* return value */
  func.add_float("value")
      .label("Value")
      .description("Value of F-Curve specific frame")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .function_return();

  /* -- update / recalculate -- */
  func = srna.add_function("update", "rna_FCurve_update_data_ex");
  func.use_self_id().use_main().description(
      "Ensure keyframes are sorted in chronological order and handles are set correctly");

  /* -- time extents/range -- */
  func = srna.add_function("range", "rna_FCurve_range");
  func.description("Get the time extents for F-Curve");
  /* return value */
  func.add_float_array("range", 2, PROP_XYZ)
      .label("Range")
      .description("Min/Max values")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .function_output();

  /* -- auto-flag validity (ensures valid handling for data type) -- */
  func = srna.add_function("update_autoflags", "update_autoflags_fcurve");
  func
      /* calls the C/API direct */
      .description(
          "Update FCurve flags set automatically from affected property "
          "(currently, integer/discrete flags set when the property is not a float)")
      .use_context()
      .use_reports();
  func.add_pointer("data")
      .struct_type("AnyType")
      .label("Data")
      .description("Data containing the property controlled by given FCurve")
      .never_null()
      .required()
      .rna_pointer();

  /* Functions */
  RNA_api_fcurves(srna);
}

/* *********************** */

void RNA_def_fcurve(BlenderRNA *brna)
{
  rna_def_fcurve(brna);
  rna_def_fkeyframe(brna);
  rna_def_fpoint(brna);

  rna_def_drivertarget(brna);
  rna_def_drivervar(brna);
  rna_def_channeldriver(brna);

  rna_def_fmodifier(brna);

  rna_def_fmodifier_generator(brna);
  rna_def_fmodifier_function_generator(brna);

  rna_def_fmodifier_envelope(brna);
  rna_def_fmodifier_envelope_ctrl(brna);

  rna_def_fmodifier_cycles(brna);
  rna_def_fmodifier_limits(brna);
  rna_def_fmodifier_noise(brna);
  rna_def_fmodifier_stepped(brna);
  rna_def_fmodifier_smooth(brna);
}

}  // namespace blender

#endif
