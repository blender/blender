/* SPDX-FileCopyrightText: 2023 Blender Authors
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

#include "DNA_windowmanager_types.h"
#include "DNA_workspace_types.h"

#include "RNA_enum_types.hh" /* own include */

#include "rna_internal.hh" /* own include */

#ifdef RNA_RUNTIME

#  include "BLI_string.hh"

#  include "BKE_paint.hh"
#  include "BKE_report.hh"

#  include "ED_screen.hh"

#  include "WM_api.hh"
#  include "WM_toolsystem.hh"

namespace blender {

static void rna_WorkSpaceTool_setup(ID *id,
                                    bToolRef *tref,
                                    bContext *C,
                                    const char *idname,
                                    /* Args for: 'bToolRef_Runtime'. */
                                    int cursor,
                                    const char *keymap,
                                    const char *gizmo_group,
                                    int brush_type,
                                    const char *data_block,
                                    const char *op_idname,
                                    int index,
                                    int options,
                                    const char *idname_fallback,
                                    const char *keymap_fallback)
{
  bToolRef_Runtime tref_rt = {0};

  tref_rt.cursor = cursor;
  STRNCPY(tref_rt.keymap, keymap);
  STRNCPY(tref_rt.gizmo_group, gizmo_group);
  STRNCPY(tref_rt.data_block, data_block);
  STRNCPY(tref_rt.op, op_idname);
  tref_rt.brush_type = brush_type;
  tref_rt.index = index;
  tref_rt.flag = ebToolRef_Runtime_Flag(options);

  /* While it's logical to assign both these values from setup,
   * it's useful to stored this in DNA for re-use, exceptional case: write to the 'tref'. */
  STRNCPY(tref->idname_fallback, idname_fallback);
  STRNCPY(tref_rt.keymap_fallback, keymap_fallback);

  WM_toolsystem_ref_set_from_runtime(C, id_cast<WorkSpace *>(id), tref, &tref_rt, idname);
}

static void rna_WorkSpaceTool_refresh_from_context(ID *id, bToolRef *tref, Main *bmain)
{
  WM_toolsystem_ref_sync_from_context(bmain, id_cast<WorkSpace *>(id), tref);
}

static PointerRNA rna_WorkSpaceTool_operator_properties(bToolRef *tref,
                                                        ReportList *reports,
                                                        const char *idname)
{
  wmOperatorType *ot = WM_operatortype_find(idname, true);

  if (ot != nullptr) {
    PointerRNA ptr;
    WM_toolsystem_ref_properties_ensure_from_operator(tref, ot, &ptr);
    return ptr;
  }

  BKE_reportf(reports, RPT_ERROR, "Operator '%s' not found!", idname);
  return {};
}

static PointerRNA rna_WorkSpaceTool_gizmo_group_properties(bToolRef *tref,
                                                           ReportList *reports,
                                                           const char *idname)
{
  wmGizmoGroupType *gzgt = WM_gizmogrouptype_find(idname, false);
  if (gzgt != nullptr) {
    PointerRNA ptr;
    WM_toolsystem_ref_properties_ensure_from_gizmo_group(tref, gzgt, &ptr);
    return ptr;
  }
  BKE_reportf(reports, RPT_ERROR, "Gizmo group '%s' not found!", idname);

  return {};
}

}  // namespace blender

#else

namespace blender {

void RNA_api_workspace(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("status_text_set_internal",
                                                "ED_workspace_status_text");
  func.use_context().no_self().description(
      "Set the status bar text, typically key shortcuts for modal operators");
  func.add_string("text")
      .label("Text")
      .description("New string for the status bar, None clears the text")
      .required()
      .never_null(false);
}

void RNA_api_workspace_tool(rna::StructBuilder srna)
{
  static const EnumPropertyItem options_items[] = {
      {TOOLREF_FLAG_FALLBACK_KEYMAP, "KEYMAP_FALLBACK", 0, "Fallback", ""},
      {TOOLREF_FLAG_USE_BRUSHES,
       "USE_BRUSHES",
       0,
       "Uses Brushes",
       "Allow this tool to use brushes via the asset system"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::FunctionBuilder func = srna.add_function("setup", "rna_WorkSpaceTool_setup");
  func.use_self_id().use_context().description("Set the tool settings");

  func.add_string("idname").label("Identifier").maxlength(MAX_NAME).required();

  /* 'bToolRef_Runtime' */
  func.add_enum("cursor").items(rna_enum_window_cursor_items);
  func.add_string("keymap").label("Key Map").maxlength(KMAP_MAX_NAME);
  func.add_string("gizmo_group").label("Gizmo Group").maxlength(MAX_NAME);
  func.add_enum("brush_type")
      .items(rna_enum_dummy_NULL_items)
      .funcs(nullptr, nullptr, "rna_WorkSpaceTool_brush_type_itemf")
      .default_value(-1)
      .label("Brush Type")
      .description("Limit this tool to a specific type of brush");
  func.add_string("data_block").label("Data Block").maxlength(MAX_NAME);
  func.add_string("operator").label("Operator").maxlength(MAX_NAME);
  func.add_int("index").label("Index").range(INT_MIN, INT_MAX);
  func.add_enum_flag("options").label("Tool Options").items(options_items);

  func.add_string("idname_fallback").label("Fallback Identifier").maxlength(MAX_NAME);
  func.add_string("keymap_fallback").label("Fallback Key Map").maxlength(KMAP_MAX_NAME);

  /* Access tool operator options (optionally create). */
  func = srna.add_function("operator_properties", "rna_WorkSpaceTool_operator_properties");
  func.use_reports();
  func.add_string("operator").label("").required();
  /* return */
  func.add_pointer("result")
      .struct_type("OperatorProperties")
      .label("")
      .never_null()
      .rna_pointer()
      .function_return();

  /* Access gizmo-group options (optionally create). */
  func = srna.add_function("gizmo_group_properties", "rna_WorkSpaceTool_gizmo_group_properties");
  func.use_reports();
  func.add_string("group").label("").required();
  /* return */
  func.add_pointer("result")
      .struct_type("GizmoGroupProperties")
      .label("")
      .never_null()
      .rna_pointer()
      .function_return();

  func = srna.add_function("refresh_from_context", "rna_WorkSpaceTool_refresh_from_context");
  func.use_self_id().use_main();
}

}  // namespace blender

#endif
