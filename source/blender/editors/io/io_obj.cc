/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup editor/io
 */

#ifdef WITH_IO_WAVEFRONT_OBJ

#  include "DNA_space_types.h"

#  include "BKE_context.hh"
#  include "BKE_file_handler.hh"
#  include "BKE_main.hh"
#  include "BKE_report.hh"

#  include "BLI_path_utils.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

#  include "BLT_translation.hh"

#  include "ED_fileselect.hh"
#  include "ED_outliner.hh"

#  include "RNA_access.hh"
#  include "RNA_builder.hh"
#  include "RNA_define.hh"

#  include "UI_interface.hh"
#  include "UI_interface_layout.hh"
#  include "UI_resources.hh"

#  include "WM_api.hh"
#  include "WM_types.hh"

#  include "DEG_depsgraph.hh"

#  include "IO_orientation.hh"
#  include "IO_path_util_types.hh"
#  include "IO_wavefront_obj.hh"

#  include "io_obj.hh"
#  include "io_utils.hh"

namespace blender {

static const EnumPropertyItem io_obj_export_evaluation_mode[] = {
    {DAG_EVAL_RENDER, "DAG_EVAL_RENDER", 0, "Render", "Export objects as they appear in render"},
    {DAG_EVAL_VIEWPORT,
     "DAG_EVAL_VIEWPORT",
     0,
     "Viewport",
     "Export objects as they appear in the viewport"},
    {0, nullptr, 0, nullptr, nullptr}};

static const EnumPropertyItem io_obj_path_mode[] = {
    {PATH_REFERENCE_AUTO, "AUTO", 0, "Auto", "Use relative paths with subdirectories only"},
    {PATH_REFERENCE_ABSOLUTE, "ABSOLUTE", 0, "Absolute", "Always write absolute paths"},
    {PATH_REFERENCE_RELATIVE, "RELATIVE", 0, "Relative", "Write relative paths where possible"},
    {PATH_REFERENCE_MATCH, "MATCH", 0, "Match", "Match absolute/relative setting with input path"},
    {PATH_REFERENCE_STRIP, "STRIP", 0, "Strip", "Write filename only"},
    {PATH_REFERENCE_COPY, "COPY", 0, "Copy", "Copy the file to the destination path"},
    {0, nullptr, 0, nullptr, nullptr}};

static const EnumPropertyItem io_obj_mtl_name_collision_mode[] = {
    {OBJ_MTL_NAME_COLLISION_MAKE_UNIQUE,
     "MAKE_UNIQUE",
     0,
     "Make Unique",
     "Create new materials with unique names for each OBJ file"},
    {OBJ_MTL_NAME_COLLISION_REFERENCE_EXISTING,
     "REFERENCE_EXISTING",
     0,
     "Reference Existing",
     "Use existing materials with same name instead of creating new ones"},
    {0, nullptr, 0, nullptr, nullptr}};

static wmOperatorStatus wm_obj_export_invoke(bContext *C,
                                             wmOperator *op,
                                             const wmEvent * /*event*/)
{
  ED_fileselect_ensure_default_filepath(C, op, ".obj");

  WM_event_add_fileselect(C, op);
  return OPERATOR_RUNNING_MODAL;
}

static wmOperatorStatus wm_obj_export_exec(bContext *C, wmOperator *op)
{
  if (!RNA_struct_property_is_set_ex(op->ptr, "filepath", false)) {
    BKE_report(op->reports, RPT_ERROR, "No filepath given");
    return OPERATOR_CANCELLED;
  }
  OBJExportParams export_params;
  export_params.file_base_for_tests[0] = '\0';
  RNA_string_get(op->ptr, "filepath", export_params.filepath);
  export_params.blen_filepath = CTX_data_main(C)->filepath;
  export_params.export_animation = RNA_boolean_get(op->ptr, "export_animation");
  export_params.start_frame = RNA_int_get(op->ptr, "start_frame");
  export_params.end_frame = RNA_int_get(op->ptr, "end_frame");

  export_params.forward_axis = RNA_enum_get<eIOAxis>(op->ptr, "forward_axis");
  export_params.up_axis = RNA_enum_get<eIOAxis>(op->ptr, "up_axis");
  export_params.global_scale = RNA_float_get(op->ptr, "global_scale");
  export_params.apply_modifiers = RNA_boolean_get(op->ptr, "apply_modifiers");
  export_params.apply_transform = RNA_boolean_get(op->ptr, "apply_transform");
  export_params.export_eval_mode = RNA_enum_get<eEvaluationMode>(op->ptr, "export_eval_mode");

  export_params.export_selected_objects = RNA_boolean_get(op->ptr, "export_selected_objects");
  export_params.export_uv = RNA_boolean_get(op->ptr, "export_uv");
  export_params.export_normals = RNA_boolean_get(op->ptr, "export_normals");
  export_params.export_colors = RNA_boolean_get(op->ptr, "export_colors");
  export_params.export_materials = RNA_boolean_get(op->ptr, "export_materials");
  export_params.path_mode = RNA_enum_get<ePathReferenceMode>(op->ptr, "path_mode");
  export_params.export_triangulated_mesh = RNA_boolean_get(op->ptr, "export_triangulated_mesh");
  export_params.export_curves_as_nurbs = RNA_boolean_get(op->ptr, "export_curves_as_nurbs");
  export_params.export_pbr_extensions = RNA_boolean_get(op->ptr, "export_pbr_extensions");

  export_params.export_object_groups = RNA_boolean_get(op->ptr, "export_object_groups");
  export_params.export_material_groups = RNA_boolean_get(op->ptr, "export_material_groups");
  export_params.export_vertex_groups = RNA_boolean_get(op->ptr, "export_vertex_groups");
  export_params.export_smooth_groups = RNA_boolean_get(op->ptr, "export_smooth_groups");
  export_params.smooth_groups_bitflags = RNA_boolean_get(op->ptr, "smooth_group_bitflags");

  export_params.reports = op->reports;

  RNA_string_get(op->ptr, "collection", export_params.collection);

  OBJ_export(C, &export_params);

  if (BKE_reports_contain(op->reports, RPT_ERROR)) {
    return OPERATOR_CANCELLED;
  }

  BKE_report(op->reports, RPT_INFO, "File exported successfully");
  return OPERATOR_FINISHED;
}

static void ui_obj_export_settings(const bContext *C, ui::Layout &layout, PointerRNA *ptr)
{
  const bool export_animation = RNA_boolean_get(ptr, "export_animation");
  const bool export_smooth_groups = RNA_boolean_get(ptr, "export_smooth_groups");
  const bool export_materials = RNA_boolean_get(ptr, "export_materials");

  layout.use_property_split_set(true);
  layout.use_property_decorate_set(false);

  /* Object General options. */
  if (ui::Layout *panel = layout.panel(C, "OBJ_export_general", false, IFACE_("General"))) {
    ui::Layout &col = panel->column(false);

    if (CTX_wm_space_file(C)) {
      ui::Layout &sub = col.column(false, IFACE_("Include"));
      sub.prop(ptr, "export_selected_objects", UI_ITEM_NONE, IFACE_("Selection Only"), ICON_NONE);
    }

    col.prop(ptr, "global_scale", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "forward_axis", UI_ITEM_NONE, IFACE_("Forward Axis"), ICON_NONE);
    col.prop(ptr, "up_axis", UI_ITEM_NONE, IFACE_("Up Axis"), ICON_NONE);
  }

  /* Geometry options. */
  if (ui::Layout *panel = layout.panel(C, "OBJ_export_geometry", false, IFACE_("Geometry"))) {
    ui::Layout &col = panel->column(false);
    col.prop(ptr, "export_uv", UI_ITEM_NONE, IFACE_("UV Coordinates"), ICON_NONE);
    col.prop(ptr, "export_normals", UI_ITEM_NONE, IFACE_("Normals"), ICON_NONE);
    col.prop(ptr, "export_colors", UI_ITEM_NONE, IFACE_("Colors"), ICON_NONE);
    col.prop(ptr, "export_curves_as_nurbs", UI_ITEM_NONE, IFACE_("Curves as NURBS"), ICON_NONE);

    col.prop(
        ptr, "export_triangulated_mesh", UI_ITEM_NONE, IFACE_("Triangulated Mesh"), ICON_NONE);
    col.prop(ptr, "apply_modifiers", UI_ITEM_NONE, IFACE_("Apply Modifiers"), ICON_NONE);
    col.prop(ptr, "apply_transform", UI_ITEM_NONE, IFACE_("Apply Transform"), ICON_NONE);
    col.prop(ptr, "export_eval_mode", UI_ITEM_NONE, IFACE_("Properties"), ICON_NONE);
  }

  /* Grouping options. */
  if (ui::Layout *panel = layout.panel(C, "OBJ_export_grouping", false, IFACE_("Grouping"))) {
    ui::Layout &col = panel->column(false);
    col.prop(ptr, "export_object_groups", UI_ITEM_NONE, IFACE_("Object Groups"), ICON_NONE);
    col.prop(ptr, "export_material_groups", UI_ITEM_NONE, IFACE_("Material Groups"), ICON_NONE);
    col.prop(ptr, "export_vertex_groups", UI_ITEM_NONE, IFACE_("Vertex Groups"), ICON_NONE);
    col.prop(ptr, "export_smooth_groups", UI_ITEM_NONE, IFACE_("Smooth Groups"), ICON_NONE);
    ui::Layout &sub = col.column(false);
    sub.enabled_set(export_smooth_groups);
    sub.prop(
        ptr, "smooth_group_bitflags", UI_ITEM_NONE, IFACE_("Smooth Group Bitflags"), ICON_NONE);
  }

  /* Material options. */
  ui::PanelLayout panel = layout.panel(C, "OBJ_export_materials", false);
  panel.header->use_property_split_set(false);
  panel.header->prop(ptr, "export_materials", UI_ITEM_NONE, "", ICON_NONE);
  panel.header->label(IFACE_("Materials"), ICON_NONE);
  if (panel.body) {
    ui::Layout &col = panel.body->column(false);
    col.enabled_set(export_materials);

    col.prop(ptr, "export_pbr_extensions", UI_ITEM_NONE, IFACE_("PBR Extensions"), ICON_NONE);
    col.prop(ptr, "path_mode", UI_ITEM_NONE, IFACE_("Path Mode"), ICON_NONE);
  }

  /* Animation options. */
  panel = layout.panel(C, "OBJ_export_animation", true);
  panel.header->use_property_split_set(false);
  panel.header->prop(ptr, "export_animation", UI_ITEM_NONE, "", ICON_NONE);
  panel.header->label(IFACE_("Animation"), ICON_NONE);
  if (panel.body) {
    ui::Layout &col = panel.body->column(false);
    col.enabled_set(export_animation);

    col.prop(ptr, "start_frame", UI_ITEM_NONE, IFACE_("Frame Start"), ICON_NONE);
    col.prop(ptr, "end_frame", UI_ITEM_NONE, IFACE_("End"), ICON_NONE);
  }
}

static void wm_obj_export_draw(bContext *C, wmOperator *op)
{
  ui_obj_export_settings(C, *op->layout, op->ptr);
}

/**
 * Return true if any property in the UI is changed.
 */
static bool wm_obj_export_check(bContext *C, wmOperator *op)
{
  char filepath[FILE_MAX];
  Scene *scene = CTX_data_scene(C);
  bool changed = false;
  RNA_string_get(op->ptr, "filepath", filepath);

  if (!BLI_path_extension_check(filepath, ".obj")) {
    BLI_path_extension_ensure(filepath, ".obj");
    RNA_string_set(op->ptr, "filepath", filepath);
    changed = true;
  }

  {
    int start = RNA_int_get(op->ptr, "start_frame");
    int end = RNA_int_get(op->ptr, "end_frame");
    /* Set the defaults. */
    if (start == INT_MIN) {
      start = scene->r.sfra;
      changed = true;
    }
    if (end == INT_MAX) {
      end = scene->r.efra;
      changed = true;
    }
    /* Fix user errors. */
    if (end < start) {
      end = start;
      changed = true;
    }
    RNA_int_set(op->ptr, "start_frame", start);
    RNA_int_set(op->ptr, "end_frame", end);
  }
  return changed;
}

void WM_OT_obj_export(wmOperatorType *ot)
{
  ot->name = "Export Wavefront OBJ";
  ot->description = "Save the scene to a Wavefront OBJ file";
  ot->idname = "WM_OT_obj_export";

  ot->invoke = wm_obj_export_invoke;
  ot->exec = wm_obj_export_exec;
  ot->poll = WM_operator_winactive;
  ot->ui = wm_obj_export_draw;
  ot->check = wm_obj_export_check;

  ot->flag = OPTYPE_PRESET;

  WM_operator_properties_filesel(ot,
                                 FILE_TYPE_FOLDER,
                                 FILE_BLENDER,
                                 FILE_SAVE,
                                 WM_FILESEL_FILEPATH | WM_FILESEL_SHOW_PROPS,
                                 FILE_DEFAULTDISPLAY,
                                 FILE_SORT_DEFAULT);

  /* Animation options. */
  rna::StructBuilder srna = ot->srna;
  srna.add_bool("export_animation")
      .label("Export Animation")
      .description("Export multiple frames instead of the current frame only");
  srna.add_int("start_frame")
      .default_value(INT_MIN) /* wm_obj_export_check uses this to set scene->r.sfra. */
      .range(INT_MIN, INT_MAX)
      .label("Start Frame")
      .description("The first frame to be exported")
      .soft_range(INT_MIN, INT_MAX);
  srna.add_int("end_frame")
      .default_value(INT_MAX) /* wm_obj_export_check uses this to set scene->r.efra. */
      .range(INT_MIN, INT_MAX)
      .label("End Frame")
      .description("The last frame to be exported")
      .soft_range(INT_MIN, INT_MAX);
  /* Object transform options. */
  srna.add_enum("forward_axis")
      .label("Forward Axis")
      .items(io_transform_axis)
      .default_value(IO_AXIS_NEGATIVE_Z)
      .update(io_ui_forward_axis_update);
  srna.add_enum("up_axis")
      .label("Up Axis")
      .items(io_transform_axis)
      .default_value(IO_AXIS_Y)
      .update(io_ui_up_axis_update);
  srna.add_float("global_scale")
      .label("Scale")
      .description(
          "Value by which to enlarge or shrink the objects with respect to the world's origin")
      .default_value(1.0f)
      .range(0.0001f, 10000.0f)
      .step(1);
  /* File Writer options. */
  srna.add_bool("apply_modifiers")
      .label("Apply Modifiers")
      .description("Apply modifiers to exported meshes")
      .default_value(true);
  srna.add_bool("apply_transform")
      .label("Apply Transform")
      .description("Apply object transforms to exported vertices")
      .default_value(true);
  srna.add_enum("export_eval_mode")
      .label("Object Properties")
      .description(
          "Determines properties like object visibility, modifiers etc., where they differ "
          "for Render and Viewport")
      .items(io_obj_export_evaluation_mode)
      .default_value(DAG_EVAL_VIEWPORT);
  srna.add_bool("export_selected_objects")
      .label("Export Selected Objects")
      .description("Export only selected objects instead of all supported objects");
  srna.add_bool("export_uv").label("Export UVs").default_value(true);
  srna.add_bool("export_normals")
      .label("Export Normals")
      .description(
          "Export per-face normals if the face is flat-shaded, per-face-corner "
          "normals if smooth-shaded")
      .default_value(true);
  srna.add_bool("export_colors").label("Export Colors").description("Export per-vertex colors");
  srna.add_bool("export_materials")
      .label("Export Materials")
      .description(
          "Export MTL library. There must be a Principled-BSDF node for image textures to "
          "be exported to the MTL file")
      .default_value(true);
  srna.add_bool("export_pbr_extensions")
      .label("Export Materials with PBR Extensions")
      .description(
          "Export MTL library using PBR extensions (roughness, metallic, sheen, "
          "coat, anisotropy, transmission)");
  srna.add_enum("path_mode")
      .label("Path Mode")
      .description("Method used to reference paths")
      .items(io_obj_path_mode)
      .default_value(PATH_REFERENCE_AUTO)
      .translation_context(BLT_I18NCONTEXT_EDITOR_FILEBROWSER);
  srna.add_bool("export_triangulated_mesh")
      .label("Export Triangulated Mesh")
      .description(
          "All ngons with four or more vertices will be triangulated. Meshes in "
          "the scene will not be affected. Behaves like Triangulate Modifier with "
          "ngon-method: \"Beauty\", quad-method: \"Shortest Diagonal\", min vertices: 4");
  srna.add_bool("export_curves_as_nurbs")
      .label("Export Curves as NURBS")
      .description("Export curves in parametric form instead of exporting as mesh");

  srna.add_bool("export_object_groups")
      .label("Export Object Groups")
      .description("Append mesh name to object name, separated by a '_'");
  srna.add_bool("export_material_groups")
      .label("Export Material Groups")
      .description("Generate an OBJ group for each part of a geometry using a different material");
  srna.add_bool("export_vertex_groups")
      .label("Export Vertex Groups")
      .description(
          "Export the name of the vertex group of a face. It is approximated "
          "by choosing the vertex group with the most members among the vertices of a face");
  srna.add_bool("export_smooth_groups")
      .label("Export Smooth Groups")
      .description(
          "Generate smooth groups identifiers for each group of smooth faces, as "
          "unique integer values by default");
  srna.add_bool("smooth_group_bitflags")
      .label("Bitflags Smooth Groups")
      .description(
          "If exporting smoothgroups, generate 'bitflags' values for the groups, instead of "
          "unique integer values. The same bitflag value can be re-used for different groups of "
          "smooth faces, as long as they have no common sharp edges or vertices");

  /* Only show `.obj` or `.mtl` files by default. */
  srna.add_string("filter_glob").label("Extension Filter").default_value("*.obj;*.mtl").hidden();

  srna.add_string("collection")
      .label("Collection")
      .description(nullptr)
      .maxlength(MAX_ID_NAME - 2)
      .hidden();
}

static wmOperatorStatus wm_obj_import_exec(bContext *C, wmOperator *op)
{
  OBJImportParams import_params;
  import_params.global_scale = RNA_float_get(op->ptr, "global_scale");
  import_params.clamp_size = RNA_float_get(op->ptr, "clamp_size");
  import_params.forward_axis = RNA_enum_get<eIOAxis>(op->ptr, "forward_axis");
  import_params.up_axis = RNA_enum_get<eIOAxis>(op->ptr, "up_axis");
  import_params.use_split_objects = RNA_boolean_get(op->ptr, "use_split_objects");
  import_params.use_split_groups = RNA_boolean_get(op->ptr, "use_split_groups");
  import_params.import_vertex_groups = RNA_boolean_get(op->ptr, "import_vertex_groups");
  import_params.validate_meshes = RNA_boolean_get(op->ptr, "validate_meshes");
  import_params.close_spline_loops = RNA_boolean_get(op->ptr, "close_spline_loops");
  char separator[2] = {};
  RNA_string_get(op->ptr, "collection_separator", separator);
  import_params.collection_separator = separator[0];
  import_params.relative_paths = ((U.flag & USER_RELPATHS) != 0);
  import_params.clear_selection = true;
  import_params.mtl_name_collision_mode = RNA_enum_get<eOBJMtlNameCollisionMode>(
      op->ptr, "mtl_name_collision_mode");

  import_params.reports = op->reports;

  const auto paths = ed::io::paths_from_operator_properties(op->ptr);

  if (paths.is_empty()) {
    BKE_report(op->reports, RPT_ERROR, "No filepath given");
    return OPERATOR_CANCELLED;
  }
  for (const auto &path : paths) {
    STRNCPY(import_params.filepath, path.c_str());
    OBJ_import(C, &import_params);
    /* Only first import clears selection. */
    import_params.clear_selection = false;
  };

  Scene *scene = CTX_data_scene(C);
  WM_event_add_notifier(C, NC_SCENE | ND_OB_SELECT, scene);
  WM_event_add_notifier(C, NC_SCENE | ND_OB_ACTIVE, scene);
  WM_event_add_notifier(C, NC_SCENE | ND_LAYER_CONTENT, scene);
  ED_outliner_select_sync_from_object_tag(C);

  return OPERATOR_FINISHED;
}

static void ui_obj_import_settings(const bContext *C, ui::Layout &layout, PointerRNA *ptr)
{
  layout.use_property_split_set(true);
  layout.use_property_decorate_set(false);

  if (ui::Layout *panel = layout.panel(C, "OBJ_import_general", false, IFACE_("General"))) {
    ui::Layout &col = panel->column(false);
    col.prop(ptr, "global_scale", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "clamp_size", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "forward_axis", UI_ITEM_NONE, IFACE_("Forward Axis"), ICON_NONE);
    col.prop(ptr, "up_axis", UI_ITEM_NONE, IFACE_("Up Axis"), ICON_NONE);
  }

  if (ui::Layout *panel = layout.panel(C, "OBJ_import_options", false, IFACE_("Options"))) {
    ui::Layout &col = panel->column(false);
    col.prop(ptr, "use_split_objects", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "use_split_groups", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "import_vertex_groups", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "validate_meshes", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "close_spline_loops", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "collection_separator", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  }

  if (ui::Layout *panel = layout.panel(C, "OBJ_import_materials", false, IFACE_("Materials"))) {
    ui::Layout &col = panel->column(false);
    col.prop(ptr, "mtl_name_collision_mode", UI_ITEM_NONE, IFACE_("Name Collision"), ICON_NONE);
  }
}

static void wm_obj_import_draw(bContext *C, wmOperator *op)
{
  ui_obj_import_settings(C, *op->layout, op->ptr);
}

void WM_OT_obj_import(wmOperatorType *ot)
{
  ot->name = "Import Wavefront OBJ";
  ot->description = "Load a Wavefront OBJ scene";
  ot->idname = "WM_OT_obj_import";
  ot->flag = OPTYPE_UNDO | OPTYPE_PRESET;

  ot->invoke = ed::io::filesel_drop_import_invoke;
  ot->exec = wm_obj_import_exec;
  ot->poll = WM_operator_winactive;
  ot->ui = wm_obj_import_draw;

  WM_operator_properties_filesel(ot,
                                 FILE_TYPE_FOLDER,
                                 FILE_BLENDER,
                                 FILE_OPENFILE,
                                 WM_FILESEL_FILEPATH | WM_FILESEL_SHOW_PROPS |
                                     WM_FILESEL_DIRECTORY | WM_FILESEL_FILES,
                                 FILE_DEFAULTDISPLAY,
                                 FILE_SORT_DEFAULT);

  rna::StructBuilder srna = ot->srna;
  srna.add_float("global_scale")
      .label("Scale")
      .description(
          "Value by which to enlarge or shrink the objects with respect to the world's origin")
      .default_value(1.0f)
      .range(0.0001f, 10000.0f)
      .step(1);
  srna.add_float("clamp_size")
      .label("Clamp Bounding Box")
      .description(
          "Resize the objects to keep bounding box under this value. Value 0 disables clamping")
      .range(0.0f, 1000.0f)
      .step(1);
  srna.add_enum("forward_axis")
      .label("Forward Axis")
      .items(io_transform_axis)
      .default_value(IO_AXIS_NEGATIVE_Z)
      .update(io_ui_forward_axis_update);
  srna.add_enum("up_axis")
      .label("Up Axis")
      .items(io_transform_axis)
      .default_value(IO_AXIS_Y)
      .update(io_ui_up_axis_update);
  srna.add_bool("use_split_objects")
      .label("Split By Object")
      .description("Import each OBJ 'o' as a separate object")
      .default_value(true);
  srna.add_bool("use_split_groups")
      .label("Split By Group")
      .description("Import each OBJ 'g' as a separate object");
  srna.add_bool("import_vertex_groups")
      .label("Vertex Groups")
      .description("Import OBJ groups as vertex groups");
  srna.add_bool("validate_meshes")
      .label("Validate Meshes")
      .description(
          "Ensure the data is valid "
          "(when disabled, data may be imported which causes crashes displaying or editing)")
      .default_value(true);
  srna.add_bool("close_spline_loops")
      .label("Detect Cyclic Curves")
      .description(
          "Join curve endpoints if overlapping control points are detected "
          "(if disabled, no curves will be cyclic)")
      .default_value(true);

  srna.add_string("collection_separator")
      .label("Path Separator")
      .description("Character used to separate objects name into hierarchical structure")
      .maxlength(2);

  /* Material options */
  srna.add_enum("mtl_name_collision_mode")
      .label("Material Name Collision")
      .description("How to handle naming collisions when importing materials")
      .items(io_obj_mtl_name_collision_mode)
      .default_value(OBJ_MTL_NAME_COLLISION_MAKE_UNIQUE);

  /* Only show `.obj` or `.mtl` files by default. */
  srna.add_string("filter_glob").label("Extension Filter").default_value("*.obj;*.mtl").hidden();
}

namespace ed::io {
void obj_file_handler_add()
{
  auto fh = std::make_unique<bke::FileHandlerType>();
  STRNCPY_UTF8(fh->idname, "IO_FH_obj");
  STRNCPY_UTF8(fh->import_operator, "WM_OT_obj_import");
  STRNCPY_UTF8(fh->export_operator, "WM_OT_obj_export");
  STRNCPY_UTF8(fh->label, "Wavefront OBJ");
  STRNCPY_UTF8(fh->file_extensions_str, ".obj");
  fh->poll_drop = poll_file_object_drop;
  bke::file_handler_add(std::move(fh));
}
}  // namespace ed::io
}  // namespace blender

#endif /* WITH_IO_WAVEFRONT_OBJ */
