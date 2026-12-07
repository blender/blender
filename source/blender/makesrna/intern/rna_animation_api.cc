/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "DNA_scene_types.h"

#include "rna_internal.hh" /* own include */

#ifdef RNA_RUNTIME

#  include "BKE_animsys.hh"
#  include "BKE_context.hh"
#  include "BKE_nla.hh"
#  include "BKE_report.hh"

#  include "ANIM_keyingsets.hh"
#  include "ED_keyframing.hh"

namespace blender {

static void rna_KeyingSet_context_refresh(KeyingSet *ks, bContext *C, ReportList *reports)
{
  using namespace animrig;
  /* TODO: enable access to providing a list of overrides (dsources)? */
  const ModifyKeyReturn error = validate_keyingset(C, nullptr, ks);

  if (error == ModifyKeyReturn::SUCCESS) {
    return;
  }

  switch (error) {
    case ModifyKeyReturn::INVALID_CONTEXT:
      BKE_report(reports, RPT_ERROR, "Invalid context for keying set");
      break;

    case ModifyKeyReturn::MISSING_TYPEINFO:
      BKE_report(
          reports, RPT_ERROR, "Incomplete built-in keying set, appears to be missing type info");
      break;

    default:
      break;
  }
}

static float rna_AnimData_nla_tweak_strip_time_to_scene(AnimData *adt, float frame, bool invert)
{
  return BKE_nla_tweakedit_remap(adt, frame, invert ? NLATIME_CONVERT_UNMAP : NLATIME_CONVERT_MAP);
}

void rna_id_animdata_fix_paths_rename_all(ID *id,
                                          AnimData * /*adt*/,
                                          Main *bmain,
                                          const char *prefix,
                                          const char *oldName,
                                          const char *newName)
{
  BKE_animdata_fix_paths(*id,
                         prefix,
                         RNA_path_name_to_infix(oldName),
                         RNA_path_name_to_infix(newName),
                         /*verify_paths=*/true,
                         *bmain);
}

}  // namespace blender

#else

namespace blender {

void RNA_api_keyingset(rna::StructBuilder srna)
{
  // PropertyRNA *parm;

  /* validate relative Keying Set (used to ensure paths are ok for context) */
  rna::FunctionBuilder func = srna.add_function("refresh", "rna_KeyingSet_context_refresh");
  func.description(
          "Refresh Keying Set to ensure that it is valid for the current context "
          "(call before each use of one)")
      .use_context()
      .use_reports();
}

void RNA_api_animdata(rna::StructBuilder srna)
{
  /* Convert between action time and scene time when tweaking a NLA strip. */
  rna::FunctionBuilder func = srna.add_function("nla_tweak_strip_time_to_scene",
                                                "rna_AnimData_nla_tweak_strip_time_to_scene");
  func.description(
      "Convert a time value from the local time of the tweaked strip "
      "to scene time, exactly as done by built-in key editing tools. "
      "Returns the input time unchanged if not tweaking.");
  func.add_float("frame")
      .label("")
      .description("Input time")
      .range(MINAFRAME, MAXFRAME)
      .step(1)
      .required();
  func.add_bool("invert").label("Invert").description("Convert scene time to action time");
  func.add_float("result")
      .label("")
      .description("Converted time")
      .range(MINAFRAME, MAXFRAME)
      .step(1)
      .function_return();

  func = srna.add_function("fix_paths_rename_all", "rna_id_animdata_fix_paths_rename_all");
  func.add_string("prefix").label("Prefix").description("Name prefix").maxlength(MAX_IDPROP_NAME);
  func.add_string("old_name").label("Old Name").description("Old name").maxlength(MAX_IDPROP_NAME);
  func.add_string("new_name").label("New Name").description("New name").maxlength(MAX_IDPROP_NAME);
  func.description(
          "Rename the property paths in the animation system, since properties are animated via "
          "string paths, it's needed to keep them valid after properties has been renamed")
      .use_main()
      .use_self_id();
}

}  // namespace blender

#endif
