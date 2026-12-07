/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_curve_types.h"
#include "DNA_curveprofile_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "rna_internal.hh"

#include "BLT_translation.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#ifdef RNA_RUNTIME

#  include "RNA_access.hh"

#  include "BKE_curveprofile.h"

namespace blender {

/**
 * Set both handle types for all selected points in the profile-- faster than changing types
 * for many points individually. Also set both handles for the points.
 */
static void rna_CurveProfilePoint_handle_type_set(PointerRNA *ptr, int value)
{
  CurveProfilePoint *point = static_cast<CurveProfilePoint *>(ptr->data);
  CurveProfile *profile = point->profile;

  if (profile) {
    BKE_curveprofile_selected_handle_set(profile, value, value);
    BKE_curveprofile_update(profile, PROF_UPDATE_NONE);
    WM_main_add_notifier(NC_GEOM | ND_DATA, nullptr);
  }
}

static void rna_CurveProfile_clip_set(PointerRNA *ptr, bool value)
{
  CurveProfile *profile = static_cast<CurveProfile *>(ptr->data);

  if (value) {
    profile->flag |= PROF_USE_CLIP;
  }
  else {
    profile->flag &= ~PROF_USE_CLIP;
  }

  BKE_curveprofile_update(profile, PROF_UPDATE_CLIP);
}

static void rna_CurveProfile_sample_straight_set(PointerRNA *ptr, bool value)
{
  CurveProfile *profile = static_cast<CurveProfile *>(ptr->data);

  if (value) {
    profile->flag |= PROF_SAMPLE_STRAIGHT_EDGES;
  }
  else {
    profile->flag &= ~PROF_SAMPLE_STRAIGHT_EDGES;
  }

  BKE_curveprofile_update(profile, PROF_UPDATE_NONE);
}

static void rna_CurveProfile_sample_even_set(PointerRNA *ptr, bool value)
{
  CurveProfile *profile = static_cast<CurveProfile *>(ptr->data);

  if (value) {
    profile->flag |= PROF_SAMPLE_EVEN_LENGTHS;
  }
  else {
    profile->flag &= ~PROF_SAMPLE_EVEN_LENGTHS;
  }

  BKE_curveprofile_update(profile, PROF_UPDATE_NONE);
}

static void rna_CurveProfile_remove_point(CurveProfile *profile,
                                          ReportList *reports,
                                          PointerRNA *point_ptr)
{
  CurveProfilePoint *point = static_cast<CurveProfilePoint *>(point_ptr->data);
  if (BKE_curveprofile_remove_point(profile, point) == false) {
    BKE_report(reports, RPT_ERROR, "Unable to remove path point");
    return;
  }

  point_ptr->invalidate();
}

static void rna_CurveProfile_evaluate(CurveProfile *profile,
                                      ReportList *reports,
                                      float length_portion,
                                      float location[2])
{
  if (!profile->table) {
    BKE_report(reports, RPT_ERROR, "CurveProfile table not initialized, call initialize()");
  }
  BKE_curveprofile_evaluate_length_portion(profile, length_portion, &location[0], &location[1]);
}

static void rna_CurveProfile_initialize(CurveProfile *profile, int segments_len)
{
  BKE_curveprofile_init(profile, short(segments_len));
}

static void rna_CurveProfile_update(CurveProfile *profile)
{
  BKE_curveprofile_update(profile, PROF_UPDATE_REMOVE_DOUBLES | PROF_UPDATE_CLIP);
}

}  // namespace blender

#else

namespace blender {

static const EnumPropertyItem prop_handle_type_items[] = {
    {HD_AUTO, "AUTO", ICON_HANDLE_AUTO, "Auto Handle", ""},
    {HD_VECT, "VECTOR", ICON_HANDLE_VECTOR, "Vector Handle", ""},
    {HD_FREE, "FREE", ICON_HANDLE_FREE, "Free Handle", ""},
    {HD_ALIGN, "ALIGN", ICON_HANDLE_ALIGNED, "Aligned Free Handles", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static void rna_def_curveprofilepoint(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CurveProfilePoint");
  srna.label("CurveProfilePoint").description("Point of a path used to define a profile");

  srna.add_float_array("location", 2, PROP_XYZ)
      .sdna("x")
      .label("Location")
      .description("X/Y coordinates of the path point");

  srna.add_enum("handle_type_1")
      .sdna("h1")
      .items(prop_handle_type_items)
      .funcs(nullptr, "rna_CurveProfilePoint_handle_type_set")
      .label("First Handle Type")
      .description("Path interpolation at this point");

  srna.add_enum("handle_type_2")
      .sdna("h2")
      .items(prop_handle_type_items)
      .funcs(nullptr, "rna_CurveProfilePoint_handle_type_set")
      .label("Second Handle Type")
      .description("Path interpolation at this point");

  srna.add_bool("select")
      .sdna("flag", PROF_SELECT)
      .label("Select")
      .description("Selection state of the path point");
}

static void rna_def_curveprofile_points_api(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("CurveProfilePoints");
  rna::StructBuilder srna = rna::add_struct(brna, "CurveProfilePoints");
  srna.sdna("CurveProfile").label("Profile Point").description("Collection of Profile Points");

  rna::FunctionBuilder func = srna.add_function("add", "BKE_curveprofile_insert");
  func.description("Add point to the profile");
  func.add_float("x")
      .label("X Position")
      .description("X Position for new point")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .required();
  func.add_float("y")
      .label("Y Position")
      .description("Y Position for new point")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .required();
  func.add_pointer("point")
      .struct_type("CurveProfilePoint")
      .label("")
      .description("New point")
      .function_return();

  func = srna.add_function("remove", "rna_CurveProfile_remove_point");
  func.use_reports().description("Delete point from the profile");
  func.add_pointer("point")
      .struct_type("CurveProfilePoint")
      .label("")
      .description("Point to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_curveprofile(BlenderRNA *brna)
{
  PropertyRNA *prop;

  static const EnumPropertyItem rna_enum_curveprofile_preset_items[] = {
      {PROF_PRESET_LINE, "LINE", 0, "Line", "Default"},
      {PROF_PRESET_SUPPORTS, "SUPPORTS", 0, "Support Loops", "Loops on each side of the profile"},
      {PROF_PRESET_CORNICE, "CORNICE", 0, "Cornice Molding", ""},
      {PROF_PRESET_CROWN, "CROWN", 0, "Crown Molding", ""},
      {PROF_PRESET_STEPS, "STEPS", 0, "Steps", "A number of steps defined by the segments"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "CurveProfile");
  srna.label("CurveProfile").description("Profile Path editor used to build a profile path");

  srna.add_enum("preset")
      .sdna("preset")
      .items(rna_enum_curveprofile_preset_items)
      .translation_context(BLT_I18NCONTEXT_ID_MESH)
      .label("Preset");

  srna.add_bool("use_clip")
      .sdna("flag", PROF_USE_CLIP)
      .label("Clip")
      .description("Force the path view to fit a defined boundary")
      .funcs(nullptr, "rna_CurveProfile_clip_set");

  srna.add_bool("use_sample_straight_edges")
      .sdna("flag", PROF_SAMPLE_STRAIGHT_EDGES)
      .label("Sample Straight Edges")
      .description("Sample edges with vector handles")
      .funcs(nullptr, "rna_CurveProfile_sample_straight_set");

  srna.add_bool("use_sample_even_lengths")
      .sdna("flag", PROF_SAMPLE_EVEN_LENGTHS)
      .label("Sample Even Lengths")
      .description("Sample edges with even lengths")
      .funcs(nullptr, "rna_CurveProfile_sample_even_set");

  rna::FunctionBuilder func = srna.add_function("update", "rna_CurveProfile_update");
  func.description("Refresh internal data, remove doubles and clip points");

  func = srna.add_function("reset_view", "BKE_curveprofile_reset_view");
  func.description("Reset the curve profile grid to its clipping size");

  func = srna.add_function("initialize", "rna_CurveProfile_initialize");
  func.add_int("totsegments")
      .label("")
      .description(
          "The number of segment values to"
          " initialize the segments table with")
      .default_value(1)
      .range(1, 1000)
      .soft_range(1, 100)
      .required();
  func.description("Set the number of display segments and fill tables");

  prop = srna.add_collection("points")
             .sdna("path", "path_len")
             .struct_type("CurveProfilePoint")
             .label("Points")
             .description("Profile control points");
  rna_def_curveprofile_points_api(brna, prop);

  srna.add_collection("segments")
      .sdna("segments", "segments_len")
      .struct_type("CurveProfilePoint")
      .label("Segments")
      .description("Segments sampled from control points");

  func = srna.add_function("evaluate", "rna_CurveProfile_evaluate");
  func.use_reports().description("Evaluate the at the given portion of the path length");
  func.add_float("length_portion")
      .label("Length Portion")
      .description("Portion of the path length to travel before evaluation")
      .range(0.0f, 1.0f)
      .step(1)
      .required();
  func.add_float_array("location", 2, PROP_XYZ)
      .label("Location")
      .description("The location at the given portion of the profile")
      .range(-100.0f, 100.0f)
      .step(1)
      .function_output();
}

void RNA_def_profile(BlenderRNA *brna)
{
  rna_def_curveprofilepoint(brna);
  rna_def_curveprofile(brna);
}

}  // namespace blender

#endif
