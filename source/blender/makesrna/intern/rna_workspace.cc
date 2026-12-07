/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "RNA_types.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#include "rna_internal.hh"

#include "DNA_workspace_types.h"

#ifdef RNA_RUNTIME

#  include "BLI_listbase.hh"
#  include "BLI_string.hh"

#  include "BKE_context.hh"
#  include "BKE_global.hh"
#  include "BKE_paint.hh"
#  include "BKE_paint_types.hh"
#  include "BKE_report.hh"
#  include "BKE_workspace.hh"

#  include "DNA_screen_types.h"
#  include "DNA_space_types.h"

#  include "ED_asset.hh"
#  include "ED_paint.hh"
#  include "ED_sequencer.hh"

#  include "RNA_access.hh"

#  include "WM_toolsystem.hh"

namespace blender {

static void rna_window_update_all(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  WM_main_add_notifier(NC_WINDOW, nullptr);
}

void rna_workspace_screens_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  WorkSpace *workspace = id_cast<WorkSpace *>(ptr->owner_id);
  rna_iterator_listbase_begin(iter, ptr, &workspace->layouts, nullptr);
}

static PointerRNA rna_workspace_screens_item_get(CollectionPropertyIterator *iter)
{
  WorkSpaceLayout *layout = static_cast<WorkSpaceLayout *>(rna_iterator_listbase_get(iter));
  bScreen *screen = BKE_workspace_layout_screen_get(layout);

  return RNA_id_pointer_create(reinterpret_cast<ID *>(screen));
}

/* workspace.owner_ids */

static wmOwnerID *rna_WorkSpace_owner_ids_new(WorkSpace *workspace, const char *name)
{
  wmOwnerID *owner_id = MEM_new<wmOwnerID>(__func__);
  BLI_addtail(&workspace->owner_ids, owner_id);
  STRNCPY(owner_id->name, name);
  WM_main_add_notifier(NC_WINDOW, nullptr);
  return owner_id;
}

static void rna_WorkSpace_owner_ids_remove(WorkSpace *workspace,
                                           ReportList *reports,
                                           PointerRNA *wstag_ptr)
{
  wmOwnerID *owner_id = static_cast<wmOwnerID *>(wstag_ptr->data);
  if (BLI_remlink_safe(&workspace->owner_ids, owner_id) == false) {
    BKE_reportf(reports,
                RPT_ERROR,
                "wmOwnerID '%s' not in workspace '%s'",
                owner_id->name,
                workspace->id.name + 2);
    return;
  }

  MEM_delete(owner_id);
  wstag_ptr->invalidate();

  WM_main_add_notifier(NC_WINDOW, nullptr);
}

static void rna_WorkSpace_owner_ids_clear(WorkSpace *workspace)
{
  workspace->owner_ids.free_no_destruct();
  WM_main_add_notifier(NC_OBJECT | ND_MODIFIER | NA_REMOVED, workspace);
}

static int rna_WorkSpace_asset_library_get(PointerRNA *ptr)
{
  const WorkSpace *workspace = static_cast<WorkSpace *>(ptr->data);
  return ed::asset::library_reference_to_enum_value(&workspace->asset_library_ref);
}

static void rna_WorkSpace_asset_library_set(PointerRNA *ptr, int value)
{
  WorkSpace *workspace = static_cast<WorkSpace *>(ptr->data);
  workspace->asset_library_ref = ed::asset::library_reference_from_enum_value(value);
}

static bToolRef *rna_WorkSpace_tools_from_tkey(WorkSpace *workspace,
                                               const bToolKey *tkey,
                                               bool create)
{
  if (create) {
    bToolRef *tref;
    WM_toolsystem_ref_ensure(workspace, tkey, &tref);
    return tref;
  }
  return WM_toolsystem_ref_find(workspace, tkey);
}

static bToolRef *rna_WorkSpace_tools_from_space_view3d_mode(WorkSpace *workspace,
                                                            int mode,
                                                            bool create)
{
  bToolKey key{};
  key.space_type = SPACE_VIEW3D;
  key.mode = mode;
  return rna_WorkSpace_tools_from_tkey(workspace, &key, create);
}

static bToolRef *rna_WorkSpace_tools_from_space_image_mode(WorkSpace *workspace,
                                                           int mode,
                                                           bool create)
{
  bToolKey key{};
  key.space_type = SPACE_IMAGE;
  key.mode = mode;
  return rna_WorkSpace_tools_from_tkey(workspace, &key, create);
}

static bToolRef *rna_WorkSpace_tools_from_space_node(WorkSpace *workspace, bool create)
{
  bToolKey key{};
  key.space_type = SPACE_NODE;
  key.mode = 0;
  return rna_WorkSpace_tools_from_tkey(workspace, &key, create);
}
static bToolRef *rna_WorkSpace_tools_from_space_sequencer(WorkSpace *workspace,
                                                          int mode,
                                                          bool create)
{
  bToolKey key{};
  key.space_type = SPACE_SEQ;
  key.mode = mode;
  return rna_WorkSpace_tools_from_tkey(workspace, &key, create);
}
const EnumPropertyItem *rna_WorkSpace_tools_mode_itemf(bContext * /*C*/,
                                                       PointerRNA *ptr,
                                                       PropertyRNA * /*prop*/,
                                                       bool * /*r_free*/)
{
  bToolRef *tref = static_cast<bToolRef *>(ptr->data);
  switch (tref->space_type) {
    case SPACE_VIEW3D:
      return rna_enum_context_mode_items;
    case SPACE_IMAGE:
      return rna_enum_space_image_mode_all_items;
    case SPACE_SEQ:
      return rna_enum_space_sequencer_view_type_items;
  }
  return rna_enum_dummy_DEFAULT_items;
}

static bool rna_WorkSpaceTool_use_paint_canvas_get(PointerRNA *ptr)
{
  bToolRef *tref = static_cast<bToolRef *>(ptr->data);
  return ED_paint_brush_type_use_canvas(nullptr, tref);
}

static int rna_WorkSpaceTool_index_get(PointerRNA *ptr)
{
  bToolRef *tref = static_cast<bToolRef *>(ptr->data);
  return (tref->runtime) ? tref->runtime->index : 0;
}

static bool rna_WorkSpaceTool_has_datablock_get(PointerRNA *ptr)
{
  bToolRef *tref = static_cast<bToolRef *>(ptr->data);
  return (tref->runtime) ? (tref->runtime->data_block[0] != '\0') : false;
}

static bool rna_WorkSpaceTool_use_brushes_get(PointerRNA *ptr)
{
  bToolRef *tref = static_cast<bToolRef *>(ptr->data);
  return (tref->runtime) ? ((tref->runtime->flag & TOOLREF_FLAG_USE_BRUSHES) != 0) : false;
}

static int rna_WorkSpaceTool_brush_type_get(PointerRNA *ptr)
{
  bToolRef *tref = static_cast<bToolRef *>(ptr->data);
  return tref->runtime ? tref->runtime->brush_type : -1;
}

const EnumPropertyItem *rna_WorkSpaceTool_brush_type_itemf(bContext *C,
                                                           PointerRNA *ptr,
                                                           PropertyRNA * /*prop*/,
                                                           bool *r_free)
{

  PaintMode paint_mode = [&]() {
    if (ptr->type == RNA_WorkSpaceTool) {
      const bToolRef *tref = static_cast<bToolRef *>(ptr->data);
      return BKE_paintmode_get_from_tool(tref);
    }
    return C ? BKE_paintmode_get_active_from_context(C) : PaintMode::Invalid;
  }();

  EnumPropertyItem *items = nullptr;
  int totitem = 0;

  EnumPropertyItem unset_item = {
      -1, "ANY", 0, "Any", "Do not limit this tool to a specific brush type"};
  RNA_enum_item_add(&items, &totitem, &unset_item);

  if (paint_mode != PaintMode::Invalid) {
    const EnumPropertyItem *valid_items = BKE_paint_get_tool_enum_from_paintmode(paint_mode);
    RNA_enum_items_add(&items, &totitem, valid_items);
  }

  RNA_enum_item_end(&items, &totitem);

  *r_free = true;
  return items;
}

static void rna_WorkSpaceTool_widget_get(PointerRNA *ptr, char *value)
{
  bToolRef *tref = static_cast<bToolRef *>(ptr->data);
  strcpy(value, tref->runtime ? tref->runtime->gizmo_group : "");
}

static int rna_WorkSpaceTool_widget_length(PointerRNA *ptr)
{
  bToolRef *tref = static_cast<bToolRef *>(ptr->data);
  return tref->runtime ? strlen(tref->runtime->gizmo_group) : 0;
}

static void rna_workspace_sync_scene_time_update(bContext *C, PointerRNA *ptr)
{
  ed::vse::sync_active_scene_and_time_with_scene_strip(*C);
  ed::vse::sync_sequencer_scene_strip_range(CTX_data_main(C), ptr->data_as<WorkSpace>());
}

static void rna_workspace_strip_scene_range_update(bContext *C, PointerRNA *ptr)
{
  ed::vse::sync_sequencer_scene_strip_range(CTX_data_main(C), ptr->data_as<WorkSpace>());
}

}  // namespace blender

#else /* RNA_RUNTIME */

namespace blender {

static void rna_def_workspace_owner(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "wmOwnerID");
  srna.sdna("wmOwnerID").label("Work Space UI Tag");

  srna.add_string("name").label("Name").name_property();
}

static void rna_def_workspace_owner_ids(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("wmOwnerIDs");
  rna::StructBuilder srna = rna::add_struct(brna, "wmOwnerIDs");
  srna.sdna("WorkSpace").label("WorkSpace UI Tags");

  /* add owner_id */
  rna::FunctionBuilder func = srna.add_function("new", "rna_WorkSpace_owner_ids_new");
  func.description("Add ui tag");
  func.add_string("name")
      .label("")
      .description("New name for the tag")
      .default_value("Name")
      .required();
  /* return type */
  func.add_pointer("owner_id").struct_type("wmOwnerID").label("").never_null().function_return();

  /* remove owner_id */
  func = srna.add_function("remove", "rna_WorkSpace_owner_ids_remove");
  func.use_reports().description("Remove ui tag");
  /* owner_id to remove */
  func.add_pointer("owner_id")
      .struct_type("wmOwnerID")
      .label("")
      .description("Tag to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  /* clear all modifiers */
  func = srna.add_function("clear", "rna_WorkSpace_owner_ids_clear");
  func.description("Remove all tags");
}

static void rna_def_workspace_tool(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "WorkSpaceTool");
  srna.sdna("bToolRef").label("Work Space Tool");

  srna.add_string("idname").label("Identifier").name_property();

  srna.add_string("idname_fallback").label("Identifier Fallback");

  srna.add_int("index").editable(false).label("Index").funcs("rna_WorkSpaceTool_index_get");

  srna.add_enum("space_type")
      .sdna("space_type")
      .editable(false)
      .items(rna_enum_space_type_items)
      .label("Space Type");

  srna.add_enum("mode")
      .sdna("mode")
      .items(rna_enum_dummy_DEFAULT_items)
      .funcs(nullptr, nullptr, "rna_WorkSpace_tools_mode_itemf")
      .label("Tool Mode")
      .editable(false);

  srna.add_bool("use_paint_canvas")
      .editable(false)
      .label("Index")
      .funcs("rna_WorkSpaceTool_use_paint_canvas_get")
      .label("Use Paint Canvas")
      .description("Does this tool use a painting canvas");

  RNA_define_verify_sdna(false);

  srna.add_bool("has_datablock")
      .editable(false)
      .label("Has Data-Block")
      .funcs("rna_WorkSpaceTool_has_datablock_get");

  srna.add_bool("use_brushes")
      .editable(false)
      .label("Uses Brushes")
      .funcs("rna_WorkSpaceTool_use_brushes_get");

  srna.add_enum("brush_type")
      .editable(false)
      .label("Brush Type")
      .description(
          "If the tool uses brushes and is limited to a specific brush type, the "
          "identifier of the brush type")
      .items(rna_enum_dummy_DEFAULT_items)
      .funcs("rna_WorkSpaceTool_brush_type_get", nullptr, "rna_WorkSpaceTool_brush_type_itemf");

  RNA_define_verify_sdna(true);

  srna.add_string("widget").editable(false).label("Widget").funcs(
      "rna_WorkSpaceTool_widget_get", "rna_WorkSpaceTool_widget_length");

  RNA_api_workspace_tool(srna);
}

static void rna_def_workspace_tools(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("wmTools");
  rna::StructBuilder srna = rna::add_struct(brna, "wmTools");
  srna.sdna("WorkSpace").label("WorkSpace UI Tags");

  /* add owner_id */
  rna::FunctionBuilder func = srna.add_function("from_space_view3d_mode",
                                                "rna_WorkSpace_tools_from_space_view3d_mode");
  func.description("");
  func.add_enum("mode")
      .label("")
      .description("Object mode")
      .items(rna_enum_context_mode_items)
      .required();
  func.add_bool("create").label("Create");
  /* return type */
  func.add_pointer("result").struct_type("WorkSpaceTool").label("").function_return();

  func = srna.add_function("from_space_image_mode", "rna_WorkSpace_tools_from_space_image_mode");
  func.description("");
  func.add_enum("mode")
      .label("")
      .description("Image space mode")
      .items(rna_enum_space_image_mode_all_items)
      .required();
  func.add_bool("create").label("Create");
  /* return type */
  func.add_pointer("result").struct_type("WorkSpaceTool").label("").function_return();

  func = srna.add_function("from_space_node", "rna_WorkSpace_tools_from_space_node");
  func.description("");
  func.add_bool("create").label("Create");
  /* return type */
  func.add_pointer("result").struct_type("WorkSpaceTool").label("").function_return();

  func = srna.add_function("from_space_sequencer", "rna_WorkSpace_tools_from_space_sequencer");
  func.description("");
  func.add_enum("mode")
      .label("")
      .description("Sequencer view type")
      .items(rna_enum_space_sequencer_view_type_items)
      .required();
  func.add_bool("create").label("Create");
  /* return type */
  func.add_pointer("result").struct_type("WorkSpaceTool").label("").function_return();
}

static void rna_def_workspace(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "WorkSpace", "ID");
  srna.sdna("WorkSpace")
      .label("Workspace")
      .description("Workspace data-block, defining the working environment for the user")
      /* TODO: real icon, just to show something */
      .icon(ICON_WORKSPACE);

  srna.add_collection("screens")
      .sdna("layouts")
      .struct_type("Screen")
      .funcs("rna_workspace_screens_begin", nullptr, nullptr, "rna_workspace_screens_item_get")
      .label("Screens")
      .description("Screen layouts of a workspace");

  prop = srna.add_collection("owner_ids").struct_type("wmOwnerID").label("UI Tags");
  rna_def_workspace_owner_ids(brna, prop);

  prop = srna.add_collection("tools").sdna("tools").struct_type("WorkSpaceTool").label("Tools");
  rna_def_workspace_tools(brna, prop);

  srna.add_enum("object_mode")
      .items(rna_enum_workspace_object_mode_items)
      .label("Object Mode")
      .description("Switch to this object mode when activating the workspace");

  srna.add_bool("use_pin_scene")
      .sdna("flags", WORKSPACE_USE_PIN_SCENE)
      .label("Pin Scene")
      .description(
          "Remember the last used scene for the workspace and switch to it "
          "whenever this workspace is activated again")
      .update(NC_WORKSPACE);

  /* Flags */
  srna.add_bool("use_filter_by_owner")
      .animatable(false)
      .sdna("flags", WORKSPACE_USE_FILTER_BY_ORIGIN)
      .label("Use UI Tags")
      .description("Filter the UI by tags")
      .update("rna_window_update_all");

  rna_def_asset_library_ui_reference_common(
      srna, "rna_WorkSpace_asset_library_get", "rna_WorkSpace_asset_library_set")
      .label("Asset Library")
      .description(
          "Active asset library to show in the UI, not used by the Asset Browser "
          "(which has its own active asset library)")
      .update(NC_ASSET | ND_ASSET_LIST_READING);

  srna.add_pointer("sequencer_scene")
      .sdna("sequencer_scene")
      .label("Sequencer Scene")
      .editable()
      .no_ownership()
      .context_update()
      .update(NC_WINDOW, "rna_workspace_sync_scene_time_update");

  srna.add_bool("use_scene_time_sync")
      .sdna("flags", WORKSPACE_SYNC_SCENE_TIME)
      .label("Sync Scene Time")
      .description("Set the active scene and time based on the current scene strip")
      .context_update()
      .update(NC_WINDOW, "rna_workspace_sync_scene_time_update");

  srna.add_bool("use_strip_scene_range_for_playback")
      .animatable(false)
      .sdna("flags", WORKSPACE_USE_STRIP_SCENE_RANGE_FOR_PLAYBACK)
      .label("Limit Playback Range to Scene Strip under playhead")
      .description(
          "In the active workspace, limit playback of a scene used as a strip in "
          "the sequencer scene to the frame range of the strip under the playhead")
      .context_update()
      .update(NC_WINDOW, "rna_workspace_strip_scene_range_update");

  RNA_api_workspace(srna);
}

void RNA_def_workspace(BlenderRNA *brna)
{
  rna_def_workspace_owner(brna);
  rna_def_workspace_tool(brna);

  rna_def_workspace(brna);
}

}  // namespace blender

#endif /* RNA_RUNTIME */
