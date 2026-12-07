/* SPDX-FileCopyrightText: 2019 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup editor/io
 */

#ifdef WITH_USD
#  include "DNA_modifier_types.h"
#  include "DNA_space_types.h"

#  include "BKE_context.hh"
#  include "BKE_file_handler.hh"
#  include "BKE_report.hh"

#  include "BLI_path_utils.hh"
#  include "BLI_string_utf8.hh"

#  include "BLT_translation.hh"

#  include "ED_fileselect.hh"
#  include "ED_object.hh"

#  include "MEM_guardedalloc.h"

#  include "RNA_access.hh"
#  include "RNA_builder.hh"
#  include "RNA_define.hh"
#  include "RNA_enum_types.hh"

#  include "UI_interface.hh"
#  include "UI_interface_layout.hh"
#  include "UI_resources.hh"

#  include "WM_api.hh"
#  include "WM_types.hh"

#  include "DEG_depsgraph.hh"

#  include "IO_orientation.hh"
#  include "io_usd.hh"
#  include "io_utils.hh"
#  include "usd.hh"

#  include <string>
#  include <utility>

namespace blender {

using namespace io::usd;

const EnumPropertyItem rna_enum_usd_export_evaluation_mode_items[] = {
    {DAG_EVAL_RENDER,
     "RENDER",
     0,
     "Render",
     "Use Render settings for object visibility, modifier settings, etc"},
    {DAG_EVAL_VIEWPORT,
     "VIEWPORT",
     0,
     "Viewport",
     "Use Viewport settings for object visibility, modifier settings, etc"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_usd_mtl_name_collision_mode_items[] = {
    {int(MtlNameCollisionMode::MakeUnique),
     "MAKE_UNIQUE",
     0,
     "Make Unique",
     "Import each USD material as a unique Blender material"},
    {int(MtlNameCollisionMode::ReferenceExisting),
     "REFERENCE_EXISTING",
     0,
     "Reference Existing",
     "If a material with the same name already exists, reference that instead of importing"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_usd_property_import_mode_items[] = {
    {int(PropertyImportMode::None), "NONE", 0, "None", "Do not import USD custom attributes"},
    {int(PropertyImportMode::User),
     "USER",
     0,
     "User",
     "Import USD attributes in the 'userProperties' namespace as Blender custom "
     "properties. The namespace will be stripped from the property names"},
    {int(PropertyImportMode::All),
     "ALL",
     0,
     "All Custom",
     "Import all USD custom attributes as Blender custom properties. "
     "Namespaces will be retained in the property names"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_usd_tex_import_mode_items[] = {
    {int(TexImportMode::None), "IMPORT_NONE", 0, "None", "Don't import textures"},
    {int(TexImportMode::Pack), "IMPORT_PACK", 0, "Packed", "Import textures as packed data"},
    {int(TexImportMode::Copy), "IMPORT_COPY", 0, "Copy", "Copy files to textures directory"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_usd_tex_name_collision_mode_items[] = {
    {int(TexNameCollisionMode::UseExisting),
     "USE_EXISTING",
     0,
     "Use Existing",
     "If a file with the same name already exists, use that instead of copying"},
    {int(TexNameCollisionMode::Overwrite),
     "OVERWRITE",
     0,
     "Overwrite",
     "Overwrite existing files"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_usd_export_subdiv_mode_items[] = {
    {int(SubdivExportMode::Ignore),
     "IGNORE",
     0,
     "Ignore",
     "Scheme = None. Export base mesh without subdivision"},
    {int(SubdivExportMode::Tessellate),
     "TESSELLATE",
     0,
     "Tessellate",
     "Scheme = None. Export subdivided mesh"},
    {int(SubdivExportMode::Match),
     "BEST_MATCH",
     0,
     "Best Match",
     "Scheme = Catmull-Clark or Bilinear, matching the subdivision type, when possible"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_usd_xform_op_mode_items[] = {
    {int(XformOpMode::TRS),
     "TRS",
     0,
     "Translate, Rotate, Scale",
     "Export with translate, rotate, and scale Xform operators"},
    {int(XformOpMode::TOS),
     "TOS",
     0,
     "Translate, Orient, Scale",
     "Export with translate, orient quaternion, and scale Xform operators"},
    {int(XformOpMode::MAT), "MAT", 0, "Matrix", "Export matrix operator"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_usdz_downscale_size[] = {
    {int(TextureDownscaleSize::Keep), "KEEP", 0, "Keep", "Keep all current texture sizes"},
    {int(TextureDownscaleSize::Size256), "256", 0, "256", "Resize to a maximum of 256 pixels"},
    {int(TextureDownscaleSize::Size512), "512", 0, "512", "Resize to a maximum of 512 pixels"},
    {int(TextureDownscaleSize::Size1024), "1024", 0, "1024", "Resize to a maximum of 1024 pixels"},
    {int(TextureDownscaleSize::Size2048), "2048", 0, "2048", "Resize to a maximum of 2048 pixels"},
    {int(TextureDownscaleSize::Size4096), "4096", 0, "4096", "Resize to a maximum of 4096 pixels"},
    {int(TextureDownscaleSize::Custom), "CUSTOM", 0, "Custom", "Specify a custom size"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_usd_tex_export_mode_items[] = {
    {int(TexExportMode::Keep), "KEEP", 0, "Keep", "Use original location of textures"},
    {int(TexExportMode::Preserve),
     "PRESERVE",
     0,
     "Preserve",
     "Preserve file paths of textures from already imported USD files.\n"
     "Export remaining textures to a 'textures' folder next to the USD file"},
    {int(TexExportMode::NewPath),
     "NEW",
     0,
     "New Path",
     "Export textures to a 'textures' folder next to the USD file"},
    {0, nullptr, 0, nullptr, nullptr}};

const EnumPropertyItem rna_enum_usd_mtl_purpose_items[] = {
    {int(MtlPurpose::All),
     "MTL_ALL_PURPOSE",
     0,
     "All Purpose",
     "Attempt to import 'allPurpose' materials."},
    {int(MtlPurpose::Preview),
     "MTL_PREVIEW",
     0,
     "Preview",
     "Attempt to import 'preview' materials. "
     "Load 'allPurpose' materials as a fallback"},
    {int(MtlPurpose::Full),
     "MTL_FULL",
     0,
     "Full",
     "Attempt to import 'full' materials. "
     "Load 'allPurpose' or 'preview' materials, in that order, as a fallback"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_usd_convert_scene_units_items[] = {
    {int(SceneUnits::Meters), "METERS", 0, "Meters", "Scene meters per unit to 1.0"},
    {int(SceneUnits::Kilometers),
     "KILOMETERS",
     0,
     "Kilometers",
     "Scene meters per unit to 1000.0"},
    {int(SceneUnits::Centimeters),
     "CENTIMETERS",
     0,
     "Centimeters",
     "Scene meters per unit to 0.01"},
    {int(SceneUnits::Millimeters),
     "MILLIMETERS",
     0,
     "Millimeters",
     "Scene meters per unit to 0.001"},
    {int(SceneUnits::Inches), "INCHES", 0, "Inches", "Scene meters per unit to 0.0254"},
    {int(SceneUnits::Feet), "FEET", 0, "Feet", "Scene meters per unit to 0.3048"},
    {int(SceneUnits::Yards), "YARDS", 0, "Yards", "Scene meters per unit to 0.9144"},
    {int(SceneUnits::Custom),
     "CUSTOM",
     0,
     "Custom",
     "Specify a custom scene meters per unit value"},
    {0, nullptr, 0, nullptr, nullptr},
};

/* Ensure that the prim_path is not set to
 * the absolute root path '/'. */
static void process_prim_path(std::string &prim_path)
{
  if (prim_path.empty()) {
    return;
  }

  /* The absolute root "/" path indicates a no-op, so clear the string. */
  if (prim_path == "/") {
    prim_path.clear();
  }
  /* If a prim path doesn't start with a "/" it is invalid when creating the prim. */
  else if (prim_path[0] != '/') {
    prim_path.insert(0, 1, '/');
  }
}

static wmOperatorStatus wm_usd_export_invoke(bContext *C,
                                             wmOperator *op,
                                             const wmEvent * /*event*/)
{
  ED_fileselect_ensure_default_filepath(C, op, ".usdc");

  WM_event_add_fileselect(C, op);

  return OPERATOR_RUNNING_MODAL;
}

static wmOperatorStatus wm_usd_export_exec(bContext *C, wmOperator *op)
{
  if (!RNA_struct_property_is_set_ex(op->ptr, "filepath", false)) {
    BKE_report(op->reports, RPT_ERROR, "No filepath given");
    return OPERATOR_CANCELLED;
  }

  const bool as_background_job = (op->flag & OP_IS_INVOKE) != 0;

  char filepath[FILE_MAX];
  RNA_string_get(op->ptr, "filepath", filepath);

  const TexExportMode textures_mode = RNA_enum_get<TexExportMode>(op->ptr, "export_textures_mode");
  bool export_textures = false;
  bool use_original_paths = false;

  switch (textures_mode) {
    case TexExportMode::Preserve:
      export_textures = false;
      use_original_paths = true;
      break;
    case TexExportMode::NewPath:
      export_textures = true;
      use_original_paths = false;
      break;
    case TexExportMode::Keep:
      export_textures = false;
      use_original_paths = false;
      break;
    default:
      BLI_assert_unreachable();
      break;
  }

  USDExportParams params;
  params.export_animation = RNA_boolean_get(op->ptr, "export_animation");
  params.incremental_frames = RNA_int_get(op->ptr, "incremental_frames");
  params.selected_objects_only = RNA_boolean_get(op->ptr, "selected_objects_only");

  params.export_meshes = RNA_boolean_get(op->ptr, "export_meshes");
  params.export_lights = RNA_boolean_get(op->ptr, "export_lights");
  params.convert_world_material = params.export_lights &&
                                  RNA_boolean_get(op->ptr, "convert_world_material");
  params.export_cameras = RNA_boolean_get(op->ptr, "export_cameras");
  params.export_curves = RNA_boolean_get(op->ptr, "export_curves");
  params.export_points = RNA_boolean_get(op->ptr, "export_points");
  params.export_volumes = RNA_boolean_get(op->ptr, "export_volumes");
  params.export_hair = RNA_boolean_get(op->ptr, "export_hair");
  params.export_uvmaps = RNA_boolean_get(op->ptr, "export_uvmaps");
  params.rename_uvmaps = RNA_boolean_get(op->ptr, "rename_uvmaps");
  params.export_normals = RNA_boolean_get(op->ptr, "export_normals");
  params.export_mesh_colors = RNA_boolean_get(op->ptr, "export_mesh_colors");
  params.export_materials = RNA_boolean_get(op->ptr, "export_materials");

  params.export_armatures = RNA_boolean_get(op->ptr, "export_armatures");
  params.export_shapekeys = RNA_boolean_get(op->ptr, "export_shapekeys");
  params.only_deform_bones = RNA_boolean_get(op->ptr, "only_deform_bones");

  params.use_instancing = RNA_boolean_get(op->ptr, "use_instancing");
  params.export_custom_properties = RNA_boolean_get(op->ptr, "export_custom_properties");
  params.author_blender_name = RNA_boolean_get(op->ptr, "author_blender_name");
  params.allow_unicode = RNA_boolean_get(op->ptr, "allow_unicode");

  params.export_subdiv = RNA_enum_get<SubdivExportMode>(op->ptr, "export_subdivision");
  params.evaluation_mode = RNA_enum_get<eEvaluationMode>(op->ptr, "evaluation_mode");

  params.generate_preview_surface = RNA_boolean_get(op->ptr, "generate_preview_surface");
  params.generate_materialx_network = RNA_boolean_get(op->ptr, "generate_materialx_network");
  params.overwrite_textures = RNA_boolean_get(op->ptr, "overwrite_textures");
  params.relative_paths = RNA_boolean_get(op->ptr, "relative_paths");
  params.export_textures = export_textures;
  params.use_original_paths = use_original_paths;

  params.triangulate_meshes = RNA_boolean_get(op->ptr, "triangulate_meshes");
  params.quad_method = RNA_enum_get(op->ptr, "quad_method");
  params.ngon_method = RNA_enum_get(op->ptr, "ngon_method");

  params.convert_orientation = RNA_boolean_get(op->ptr, "convert_orientation");
  params.forward_axis = RNA_enum_get<eIOAxis>(op->ptr, "export_global_forward_selection");
  params.up_axis = RNA_enum_get<eIOAxis>(op->ptr, "export_global_up_selection");
  params.xform_op_mode = RNA_enum_get<XformOpMode>(op->ptr, "xform_op_mode");

  params.usdz_downscale_size = RNA_enum_get<TextureDownscaleSize>(op->ptr, "usdz_downscale_size");
  params.usdz_downscale_custom_size = RNA_int_get(op->ptr, "usdz_downscale_custom_size");
  params.convert_scene_units = RNA_enum_get<SceneUnits>(op->ptr, "convert_scene_units");
  params.custom_meters_per_unit = RNA_float_get(op->ptr, "meters_per_unit");

  params.merge_parent_xform = RNA_boolean_get(op->ptr, "merge_parent_xform");

  params.root_prim_path = RNA_string_get(op->ptr, "root_prim_path");
  process_prim_path(params.root_prim_path);

  RNA_string_get(op->ptr, "custom_properties_namespace", params.custom_properties_namespace);
  RNA_string_get(op->ptr, "collection", params.collection);

  params.accessibility_label = RNA_string_get(op->ptr, "accessibility_label");
  params.accessibility_description = RNA_string_get(op->ptr, "accessibility_description");

  bool ok = USD_export(C, filepath, &params, as_background_job, op->reports);

  return as_background_job || ok ? OPERATOR_FINISHED : OPERATOR_CANCELLED;
}

static void wm_usd_export_draw(bContext *C, wmOperator *op)
{
  ui::Layout &layout = *op->layout;
  PointerRNA *ptr = op->ptr;

  layout.use_property_split_set(true);
  layout.use_property_decorate_set(false);

  if (ui::Layout *panel = layout.panel(C, "USD_export_general", false, IFACE_("General"))) {
    ui::Layout *col = &panel->column(false);
    col->prop(ptr, "root_prim_path", UI_ITEM_NONE, std::nullopt, ICON_NONE);

    ui::Layout *sub = &col->column(true, IFACE_("Include"));
    if (CTX_wm_space_file(C)) {
      sub->prop(ptr, "selected_objects_only", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    }
    sub->prop(ptr, "export_animation", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    if (RNA_boolean_get(ptr, "export_animation")) {
      sub->prop(ptr, "incremental_frames", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    }

    sub = &col->column(true, IFACE_("Blender Data"));
    sub->prop(ptr, "export_custom_properties", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    ui::Layout *props_col = &sub->column(true);
    props_col->prop(ptr, "custom_properties_namespace", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    props_col->prop(ptr, "author_blender_name", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    props_col->active_set(RNA_boolean_get(op->ptr, "export_custom_properties"));
    sub->prop(ptr, "allow_unicode", UI_ITEM_NONE, std::nullopt, ICON_NONE);

    sub = &col->column(true, IFACE_("File References"));
    sub->prop(ptr, "relative_paths", UI_ITEM_NONE, std::nullopt, ICON_NONE);

    col = &panel->column(false);
    col->prop(ptr, "convert_orientation", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    if (RNA_boolean_get(ptr, "convert_orientation")) {
      col->prop(ptr, "export_global_forward_selection", UI_ITEM_NONE, std::nullopt, ICON_NONE);
      col->prop(ptr, "export_global_up_selection", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    }

    col->prop(ptr, "convert_scene_units", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    if (RNA_enum_get<SceneUnits>(ptr, "convert_scene_units") == SceneUnits::Custom) {
      col->prop(ptr, "meters_per_unit", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    }

    col->prop(ptr, "xform_op_mode", UI_ITEM_NONE, std::nullopt, ICON_NONE);

    col = &panel->column(false);
    col->prop(ptr, "evaluation_mode", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  }

  if (ui::Layout *panel = layout.panel(C, "USD_export_types", false, IFACE_("Object Types"))) {
    ui::Layout &col = panel->column(false);
    col.prop(ptr, "export_meshes", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "export_lights", UI_ITEM_NONE, std::nullopt, ICON_NONE);

    ui::Layout &row = col.row(true);
    row.prop(ptr, "convert_world_material", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    const bool export_lights = RNA_boolean_get(ptr, "export_lights");
    row.active_set(export_lights);

    col.prop(ptr, "export_cameras", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "export_curves", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "export_points", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "export_volumes", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "export_hair", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  }

  if (ui::Layout *panel = layout.panel(C, "USD_export_geometry", false, IFACE_("Geometry"))) {
    ui::Layout &col = panel->column(false);
    col.prop(ptr, "export_uvmaps", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "rename_uvmaps", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "export_normals", UI_ITEM_NONE, std::nullopt, ICON_NONE);

    col.prop(ptr, "merge_parent_xform", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "triangulate_meshes", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    if (RNA_boolean_get(ptr, "triangulate_meshes")) {
      col.prop(ptr, "quad_method", UI_ITEM_NONE, IFACE_("Method Quads"), ICON_NONE);
      col.prop(ptr, "ngon_method", UI_ITEM_NONE, IFACE_("Polygons"), ICON_NONE);
    }

    col.prop(ptr, "export_subdivision", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  }

  if (ui::Layout *panel = layout.panel(C, "USD_export_rigging", true, IFACE_("Rigging"))) {
    ui::Layout &col = panel->column(false);

    col.prop(ptr, "export_shapekeys", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "export_armatures", UI_ITEM_NONE, std::nullopt, ICON_NONE);

    ui::Layout &row = col.row(true);
    row.prop(ptr, "only_deform_bones", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    row.active_set(RNA_boolean_get(ptr, "export_armatures"));
  }

  {
    ui::PanelLayout panel = layout.panel(C, "USD_export_materials", true);
    panel.header->use_property_split_set(false);
    panel.header->prop(ptr, "export_materials", UI_ITEM_NONE, "", ICON_NONE);
    panel.header->label(IFACE_("Materials"), ICON_NONE);
    if (panel.body) {
      const bool export_materials = RNA_boolean_get(ptr, "export_materials");
      panel.body->active_set(export_materials);

      ui::Layout *col = &panel.body->column(false);
      col->prop(ptr, "generate_preview_surface", UI_ITEM_NONE, std::nullopt, ICON_NONE);
      col->prop(ptr, "generate_materialx_network", UI_ITEM_NONE, std::nullopt, ICON_NONE);

      col = &panel.body->column(true);
      col->use_property_split_set(true);
      col->prop(ptr, "export_textures_mode", UI_ITEM_NONE, std::nullopt, ICON_NONE);

      const TexExportMode textures_mode = RNA_enum_get<TexExportMode>(op->ptr,
                                                                      "export_textures_mode");

      ui::Layout &sub_col = col->column(true);
      sub_col.use_property_split_set(true);
      sub_col.enabled_set(textures_mode == TexExportMode::NewPath);
      sub_col.prop(ptr, "overwrite_textures", UI_ITEM_NONE, std::nullopt, ICON_NONE);
      sub_col.prop(ptr, "usdz_downscale_size", UI_ITEM_NONE, std::nullopt, ICON_NONE);
      if (RNA_enum_get<TextureDownscaleSize>(ptr, "usdz_downscale_size") ==
          TextureDownscaleSize::Custom)
      {
        sub_col.prop(ptr, "usdz_downscale_custom_size", UI_ITEM_NONE, std::nullopt, ICON_NONE);
      }
    }
  }

  if (ui::Layout *panel = layout.panel(
          C, "USD_export_accessibility", true, IFACE_("Accessibility")))
  {
    ui::Layout &col = panel->column(false);
    col.prop(ptr, "accessibility_label", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "accessibility_description", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  }

  if (ui::Layout *panel = layout.panel(C, "USD_export_experimental", true, IFACE_("Experimental")))
  {
    ui::Layout &col = panel->column(false);
    col.prop(ptr, "use_instancing", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  }
}

static bool wm_usd_export_check(bContext * /*C*/, wmOperator *op)
{
  char filepath[FILE_MAX];
  RNA_string_get(op->ptr, "filepath", filepath);

  if (!BLI_path_extension_check_n(filepath, ".usd", ".usda", ".usdc", ".usdz", nullptr)) {
    BLI_path_extension_ensure(filepath, ".usdc");
    RNA_string_set(op->ptr, "filepath", filepath);
    return true;
  }

  return false;
}

static void forward_axis_update(Main * /*main*/, Scene * /*scene*/, PointerRNA *ptr)
{
  int forward = RNA_enum_get(ptr, "export_global_forward_selection");
  int up = RNA_enum_get(ptr, "export_global_up_selection");
  if ((forward % 3) == (up % 3)) {
    RNA_enum_set(ptr, "export_global_up_selection", (up + 1) % 6);
  }
}

static void up_axis_update(Main * /*main*/, Scene * /*scene*/, PointerRNA *ptr)
{
  int forward = RNA_enum_get(ptr, "export_global_forward_selection");
  int up = RNA_enum_get(ptr, "export_global_up_selection");
  if ((forward % 3) == (up % 3)) {
    RNA_enum_set(ptr, "export_global_forward_selection", (forward + 1) % 6);
  }
}

void WM_OT_usd_export(wmOperatorType *ot)
{
  ot->name = "Export USD";
  ot->description = "Export current scene in a USD archive";
  ot->idname = "WM_OT_usd_export";

  ot->invoke = wm_usd_export_invoke;
  ot->exec = wm_usd_export_exec;
  ot->poll = WM_operator_winactive;
  ot->ui = wm_usd_export_draw;
  ot->check = wm_usd_export_check;

  ot->flag = OPTYPE_REGISTER | OPTYPE_PRESET; /* No UNDO possible. */

  WM_operator_properties_filesel(ot,
                                 FILE_TYPE_FOLDER | FILE_TYPE_USD,
                                 FILE_BLENDER,
                                 FILE_SAVE,
                                 WM_FILESEL_FILEPATH | WM_FILESEL_SHOW_PROPS,
                                 FILE_DEFAULTDISPLAY,
                                 FILE_SORT_DEFAULT);

  rna::StructBuilder srna = ot->srna;
  srna.add_string("filter_glob").label("").default_value("*.usd").hidden();

  srna.add_bool("selected_objects_only")
      .label("Selection Only")
      .description(
          "Only export selected objects. Unselected parents of selected objects are "
          "exported as empty transform");

  srna.add_string("collection")
      .label("Collection")
      .description(nullptr)
      .maxlength(MAX_ID_NAME - 2)
      .hidden();

  srna.add_bool("export_animation")
      .label("Animation")
      .description(
          "Export all frames in the render frame range, rather than only the current frame");
  srna.add_int("incremental_frames")
      .label("Incremental Save")
      .description(
          "Incrementally save after the specified number of frames to reduce peak memory "
          "usage. Incremental saves can result in longer export times and potential issues "
          "with some file synchronization services. Zero disables incremental save")
      .range(0, INT_MAX);

  srna.add_bool("export_hair")
      .label("Hair")
      .description("Export hair particle systems as USD curves");
  srna.add_bool("export_uvmaps")
      .label("UV Maps")
      .description("Include all mesh UV maps in the export")
      .default_value(true);
  srna.add_bool("rename_uvmaps")
      .label("Rename UV Maps")
      .description("Rename active render UV map to \"st\" to match USD conventions")
      .default_value(true);
  srna.add_bool("export_mesh_colors")
      .label("Color Attributes")
      .description("Include mesh color attributes in the export")
      .default_value(true);
  srna.add_bool("export_normals")
      .label("Normals")
      .description("Include normals of exported meshes in the export")
      .default_value(true);
  srna.add_bool("export_materials")
      .label("Materials")
      .description(
          "Export viewport settings of materials as USD preview materials, and export "
          "material assignments as geometry subsets")
      .default_value(true);

  srna.add_enum("export_subdivision")
      .label("Subdivision")
      .description(
          "Choose how subdivision modifiers will be mapped to the USD subdivision scheme "
          "during export")
      .items(rna_enum_usd_export_subdiv_mode_items)
      .default_value(int(SubdivExportMode::Match));

  srna.add_bool("export_armatures")
      .label("Armatures")
      .description(
          "Export armatures and meshes with armature modifiers as USD skeletons and "
          "skinned meshes")
      .default_value(true);

  srna.add_bool("only_deform_bones")
      .label("Only Deform Bones")
      .description("Only export deform bones and their parents");

  srna.add_bool("export_shapekeys")
      .label("Shape Keys")
      .description("Export shape keys as USD blend shapes")
      .default_value(true);

  srna.add_bool("use_instancing")
      .label("Instancing")
      .description("Export instanced objects as references in USD rather than real objects");

  srna.add_enum("evaluation_mode")
      .label("Use Settings for")
      .description(
          "Determines visibility of objects, modifier settings, and other areas where there "
          "are different settings for viewport and rendering")
      .items(rna_enum_usd_export_evaluation_mode_items)
      .default_value(DAG_EVAL_RENDER);

  srna.add_bool("generate_preview_surface")
      .label("USD Preview Surface Network")
      .description(
          "Generate an approximate USD Preview Surface shader "
          "representation of a Principled BSDF node network")
      .default_value(true);

  srna.add_bool("generate_materialx_network")
      .label("MaterialX Network")
      .description("Generate a MaterialX network representation of the materials");

  srna.add_bool("convert_orientation")
      .label("Convert Orientation")
      .description(
          "Convert orientation axis to a different convention to match other applications");

  srna.add_enum("export_global_forward_selection")
      .label("Forward Axis")
      .items(io_transform_axis)
      .default_value(IO_AXIS_NEGATIVE_Z)
      .update(forward_axis_update);

  srna.add_enum("export_global_up_selection")
      .label("Up Axis")
      .items(io_transform_axis)
      .default_value(IO_AXIS_Y)
      .update(up_axis_update);

  srna.add_enum("export_textures_mode")
      .label("Export Textures")
      .description("Texture export method")
      .items(rna_enum_usd_tex_export_mode_items)
      .default_value(int(TexExportMode::NewPath));

  srna.add_bool("overwrite_textures")
      .label("Overwrite Textures")
      .description("Overwrite existing files when exporting textures");

  srna.add_bool("relative_paths")
      .label("Relative Paths")
      .description(
          "Use relative paths to reference external files (i.e. textures, volumes) in "
          "USD, otherwise use absolute paths")
      .default_value(true);

  srna.add_enum("xform_op_mode")
      .label("Xform Ops")
      .description("The type of transform operators to write")
      .items(rna_enum_usd_xform_op_mode_items)
      .default_value(int(XformOpMode::TRS));

  srna.add_string("root_prim_path")
      .label("Root Prim")
      .description(
          "If set, add a transform primitive with the given path to the stage "
          "as the parent of all exported data")
      .default_value("/root");

  srna.add_bool("export_custom_properties")
      .label("Custom Properties")
      .description("Export custom properties as USD attributes")
      .default_value(true);

  srna.add_string("custom_properties_namespace")
      .label("Namespace")
      .description(
          "If set, add the given namespace as a prefix to exported custom property names. "
          "This only applies to property names that do not already have a prefix "
          "(e.g., it would apply to name 'bar' but not 'foo:bar') and does not apply "
          "to blender object and data names which are always exported in the "
          "'userProperties:blender' namespace")
      .maxlength(MAX_IDPROP_NAME)
      .default_value("userProperties");

  srna.add_string("accessibility_label")
      .label("Label")
      .description("Set the accessibility label for the exported stage's default prim")
      .skip_save();

  srna.add_string("accessibility_description")
      .label("Description")
      .description("Set the accessibility description for the exported stage's default prim")
      .skip_save();

  srna.add_bool("author_blender_name")
      .label("Blender Names")
      .description(
          "Author USD custom attributes containing the original Blender object and "
          "object data names")
      .default_value(true);

  srna.add_bool("convert_world_material")
      .label("World Dome Light")
      .description(
          "Convert the world material to a USD dome light. "
          "Currently works for simple materials, consisting of an environment texture "
          "connected to a background shader, with an optional vector multiply of the texture "
          "color")
      .default_value(true);

  srna.add_bool("allow_unicode")
      .label("Allow Unicode")
      .description(
          "Preserve UTF-8 encoded characters when writing USD prim and property names "
          "(requires software utilizing USD 24.03 or greater when opening the resulting files)")
      .default_value(true);

  srna.add_bool("export_meshes")
      .label("Meshes")
      .description("Export all meshes")
      .default_value(true);

  srna.add_bool("export_lights")
      .label("Lights")
      .description("Export all lights")
      .default_value(true);

  srna.add_bool("export_cameras")
      .label("Cameras")
      .description("Export all cameras")
      .default_value(true);

  srna.add_bool("export_curves")
      .label("Curves")
      .description("Export all curves")
      .default_value(true);

  srna.add_bool("export_points")
      .label("Point Clouds")
      .description("Export all point clouds")
      .default_value(true);

  srna.add_bool("export_volumes")
      .label("Volumes")
      .description("Export all volumes")
      .default_value(true);

  srna.add_bool("triangulate_meshes")
      .label("Triangulate Meshes")
      .description("Triangulate meshes during export");

  srna.add_enum("quad_method")
      .label("Quad Method")
      .description("Method for splitting the quads into triangles")
      .items(rna_enum_modifier_triangulate_quad_method_items)
      .default_value(MOD_TRIANGULATE_QUAD_SHORTEDGE);

  srna.add_enum("ngon_method")
      .label("N-gon Method")
      .description("Method for splitting the n-gons into triangles")
      .items(rna_enum_modifier_triangulate_ngon_method_items)
      .default_value(MOD_TRIANGULATE_NGON_BEAUTY);

  srna.add_enum("usdz_downscale_size")
      .label("USDZ Texture Downsampling")
      .description("Choose a maximum size for all exported textures")
      .items(rna_enum_usdz_downscale_size)
      .default_value(DAG_EVAL_VIEWPORT);

  srna.add_int("usdz_downscale_custom_size")
      .label("USDZ Custom Downscale Size")
      .description("Custom size for downscaling exported textures")
      .default_value(128)
      .range(64, 16384)
      .soft_range(128, 8192);

  srna.add_bool("merge_parent_xform")
      .label("Merge parent Xform")
      .description(
          "Merge USD primitives with their Xform parent if possible. USD does not allow "
          "nested UsdGeomGprims, intermediary Xform prims will be defined to keep the USD "
          "file valid when encountering object hierarchies.");

  srna.add_enum("convert_scene_units")
      .label("Units")
      .description(
          "Set the USD Stage meters per unit to the chosen measurement, or a custom value")
      .items(rna_enum_usd_convert_scene_units_items)
      .default_value(int(SceneUnits::Meters));

  srna.add_float("meters_per_unit")
      .label("Meters Per Unit")
      .description("Custom value for meters per unit in the USD Stage")
      .default_value(1.0f)
      .range(0.0001f, 1000.0f)
      .step(1);
}

/* ====== USD Import ====== */

static wmOperatorStatus wm_usd_import_invoke(bContext *C, wmOperator *op, const wmEvent *event)
{
  return ed::io::filesel_drop_import_invoke(C, op, event);
}

static wmOperatorStatus wm_usd_import_exec(bContext *C, wmOperator *op)
{
  if (!RNA_struct_property_is_set_ex(op->ptr, "filepath", false)) {
    BKE_report(op->reports, RPT_ERROR, "No filepath given");
    return OPERATOR_CANCELLED;
  }

  const bool as_background_job = (op->flag & OP_IS_INVOKE) != 0;

  char filepath[FILE_MAX];
  RNA_string_get(op->ptr, "filepath", filepath);

  const bool read_mesh_uvs = RNA_boolean_get(op->ptr, "read_mesh_uvs");
  const bool read_mesh_colors = RNA_boolean_get(op->ptr, "read_mesh_colors");
  const bool read_mesh_attributes = RNA_boolean_get(op->ptr, "read_mesh_attributes");

  MeshSeqCacheModifierReadFlag mesh_read_flag = MOD_MESHSEQ_READ_VERT | MOD_MESHSEQ_READ_POLY;
  if (read_mesh_uvs) {
    mesh_read_flag |= MOD_MESHSEQ_READ_UV;
  }
  if (read_mesh_colors) {
    mesh_read_flag |= MOD_MESHSEQ_READ_COLOR;
  }
  if (read_mesh_attributes) {
    mesh_read_flag |= MOD_MESHSEQ_READ_ATTRIBUTES;
  }

  USDImportParams params{};
  params.scale = RNA_float_get(op->ptr, "scale");
  params.light_intensity_scale = RNA_float_get(op->ptr, "light_intensity_scale");
  params.apply_unit_conversion_scale = RNA_boolean_get(op->ptr, "apply_unit_conversion_scale");

  params.mesh_read_flag = mesh_read_flag;
  params.set_frame_range = RNA_boolean_get(op->ptr, "set_frame_range");

  /* TODO(makowalski): Add support for sequences. */
  params.is_sequence = false;
  params.sequence_len = 1;
  params.offset = 0;
  params.relative_path = RNA_boolean_get(op->ptr, "relative_path");

  params.import_visible_only = RNA_boolean_get(op->ptr, "import_visible_only");
  params.import_defined_only = RNA_boolean_get(op->ptr, "import_defined_only");

  params.import_cameras = RNA_boolean_get(op->ptr, "import_cameras");
  params.import_curves = RNA_boolean_get(op->ptr, "import_curves");
  params.import_lights = RNA_boolean_get(op->ptr, "import_lights");
  params.create_world_material = params.import_lights &&
                                 RNA_boolean_get(op->ptr, "create_world_material");
  params.import_materials = RNA_boolean_get(op->ptr, "import_materials");
  params.import_all_materials = RNA_boolean_get(op->ptr, "import_all_materials");
  params.import_meshes = RNA_boolean_get(op->ptr, "import_meshes");
  params.import_points = RNA_boolean_get(op->ptr, "import_points");
  params.import_subdivision = RNA_boolean_get(op->ptr, "import_subdivision");
  params.import_volumes = RNA_boolean_get(op->ptr, "import_volumes");

  params.create_collection = RNA_boolean_get(op->ptr, "create_collection");
  params.support_scene_instancing = RNA_boolean_get(op->ptr, "support_scene_instancing");

  params.import_shapes = RNA_boolean_get(op->ptr, "import_shapes");
  params.import_skeletons = RNA_boolean_get(op->ptr, "import_skeletons");
  params.import_blendshapes = RNA_boolean_get(op->ptr, "import_blendshapes");

  params.validate_meshes = RNA_boolean_get(op->ptr, "validate_meshes");
  params.merge_parent_xform = RNA_boolean_get(op->ptr, "merge_parent_xform");

  params.import_guide = RNA_boolean_get(op->ptr, "import_guide");
  params.import_proxy = RNA_boolean_get(op->ptr, "import_proxy");
  params.import_render = RNA_boolean_get(op->ptr, "import_render");

  params.import_usd_preview = RNA_boolean_get(op->ptr, "import_usd_preview");
  params.set_material_blend = RNA_boolean_get(op->ptr, "set_material_blend");
  params.mtl_purpose = RNA_enum_get<MtlPurpose>(op->ptr, "mtl_purpose");
  params.mtl_name_collision_mode = RNA_enum_get<MtlNameCollisionMode>(op->ptr,
                                                                      "mtl_name_collision_mode");
  params.import_textures_mode = RNA_enum_get<TexImportMode>(op->ptr, "import_textures_mode");
  params.tex_name_collision_mode = RNA_enum_get<TexNameCollisionMode>(op->ptr,
                                                                      "tex_name_collision_mode");

  params.property_import_mode = RNA_enum_get<PropertyImportMode>(op->ptr, "property_import_mode");

  params.prim_path_mask = RNA_string_get(op->ptr, "prim_path_mask");

  RNA_string_get(op->ptr, "import_textures_dir", params.import_textures_dir);

  /* Switch out of edit mode to avoid being stuck in it (#54326). */
  const Object *obedit = CTX_data_edit_object(C);
  if (obedit) {
    ed::object::mode_set(C, OB_MODE_EDIT);
  }

  const bool ok = USD_import(C, filepath, &params, as_background_job, op->reports);

  return as_background_job || ok ? OPERATOR_FINISHED : OPERATOR_CANCELLED;
}

static void wm_usd_import_draw(bContext *C, wmOperator *op)
{
  ui::Layout &layout = *op->layout;
  PointerRNA *ptr = op->ptr;

  layout.use_property_split_set(true);
  layout.use_property_decorate_set(false);

  if (ui::Layout *panel = layout.panel(C, "USD_import_general", false, IFACE_("General"))) {
    ui::Layout *col = &panel->column(false);

    col->prop(ptr, "prim_path_mask", UI_ITEM_NONE, std::nullopt, ICON_NONE);

    ui::Layout &sub = col->column(true, IFACE_("Include"));
    sub.prop(ptr, "import_visible_only", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    sub.prop(ptr, "import_defined_only", UI_ITEM_NONE, std::nullopt, ICON_NONE);

    col = &panel->column(false);
    col->prop(ptr, "set_frame_range", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col->prop(ptr, "create_collection", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col->prop(ptr, "relative_path", UI_ITEM_NONE, std::nullopt, ICON_NONE);

    col->prop(ptr, "apply_unit_conversion_scale", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col->prop(ptr, "scale", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col->prop(ptr, "light_intensity_scale", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col->prop(ptr, "property_import_mode", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  }

  if (ui::Layout *panel = layout.panel(C, "USD_import_types", false, IFACE_("Object Types"))) {
    ui::Layout &obj_col = panel->column(false);
    obj_col.prop(ptr, "import_cameras", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    obj_col.prop(ptr, "import_curves", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    obj_col.prop(ptr, "import_lights", UI_ITEM_NONE, std::nullopt, ICON_NONE);

    ui::Layout &row = obj_col.row(true);
    row.prop(ptr, "create_world_material", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    const bool import_lights = RNA_boolean_get(ptr, "import_lights");
    row.active_set(import_lights);

    obj_col.prop(ptr, "import_materials", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    obj_col.prop(ptr, "import_meshes", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    obj_col.prop(ptr, "import_volumes", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    obj_col.prop(ptr, "import_points", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    obj_col.prop(ptr, "import_shapes", UI_ITEM_NONE, std::nullopt, ICON_NONE);

    ui::Layout &disp_col = panel->column(true, IFACE_("Display Purpose"));
    disp_col.prop(ptr, "import_render", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    disp_col.prop(ptr, "import_proxy", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    disp_col.prop(ptr, "import_guide", UI_ITEM_NONE, std::nullopt, ICON_NONE);

    ui::Layout &mtl_col = panel->column(true, IFACE_("Material Purpose"));
    mtl_col.prop(ptr, "mtl_purpose", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  }

  if (ui::Layout *panel = layout.panel(C, "USD_import_geometry", true, IFACE_("Geometry"))) {
    ui::Layout *col = &panel->column(false);
    col->prop(ptr, "read_mesh_uvs", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col->prop(ptr, "read_mesh_colors", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col->prop(ptr, "read_mesh_attributes", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col->prop(ptr, "import_subdivision", UI_ITEM_NONE, IFACE_("Subdivision"), ICON_NONE);

    col = &panel->column(false);
    col->prop(ptr, "validate_meshes", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col->prop(ptr, "merge_parent_xform", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  }

  if (ui::Layout *panel = layout.panel(C, "USD_import_rigging", true, IFACE_("Rigging"))) {
    ui::Layout &col = panel->column(false);
    col.prop(ptr, "import_blendshapes", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "import_skeletons", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  }

  if (ui::Layout *panel = layout.panel(C, "USD_import_material", true, IFACE_("Materials"))) {
    ui::Layout &col = panel->column(false);

    col.prop(ptr, "import_all_materials", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.prop(ptr, "import_usd_preview", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    col.enabled_set(RNA_boolean_get(ptr, "import_materials"));

    ui::Layout &row = col.row(true);
    row.prop(ptr, "set_material_blend", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    row.enabled_set(RNA_boolean_get(ptr, "import_usd_preview"));
    col.prop(ptr, "mtl_name_collision_mode", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  }

  if (ui::Layout *panel = layout.panel(C, "USD_import_texture", true, IFACE_("Textures"))) {
    ui::Layout &col = panel->column(false);

    col.prop(ptr, "import_textures_mode", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    const bool copy_textures = RNA_enum_get<TexImportMode>(op->ptr, "import_textures_mode") ==
                               TexImportMode::Copy;

    ui::Layout *row = &col.row(true);
    row->prop(ptr, "import_textures_dir", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    row->enabled_set(copy_textures);
    row = &col.row(true);
    row->prop(ptr, "tex_name_collision_mode", UI_ITEM_NONE, std::nullopt, ICON_NONE);
    row->enabled_set(copy_textures);
    col.enabled_set(RNA_boolean_get(ptr, "import_materials"));
  }

  if (ui::Layout *panel = layout.panel(
          C, "USD_import_instancing", true, IFACE_("Particles and Instancing")))
  {
    ui::Layout &col = panel->column(false);
    col.prop(ptr, "support_scene_instancing", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  }
}

void WM_OT_usd_import(wmOperatorType *ot)
{
  ot->name = "Import USD";
  ot->description = "Import USD stage into current scene";
  ot->idname = "WM_OT_usd_import";

  ot->invoke = wm_usd_import_invoke;
  ot->exec = wm_usd_import_exec;
  ot->poll = WM_operator_winactive;
  ot->ui = wm_usd_import_draw;

  ot->flag = OPTYPE_UNDO | OPTYPE_PRESET;

  WM_operator_properties_filesel(ot,
                                 FILE_TYPE_FOLDER | FILE_TYPE_USD,
                                 FILE_BLENDER,
                                 FILE_OPENFILE,
                                 WM_FILESEL_FILEPATH | WM_FILESEL_RELPATH | WM_FILESEL_SHOW_PROPS,
                                 FILE_DEFAULTDISPLAY,
                                 FILE_SORT_DEFAULT);

  rna::StructBuilder srna = ot->srna;
  srna.add_string("filter_glob").label("").default_value("*.usd").hidden();

  srna.add_float("scale")
      .label("Scale")
      .description(
          "Value by which to enlarge or shrink the objects with respect to the world's origin")
      .default_value(1.0f)
      .range(0.0001f, 1000.0f)
      .step(1);

  srna.add_bool("set_frame_range")
      .label("Set Frame Range")
      .description("Update the scene's start and end frame to match those of the USD archive")
      .default_value(true);

  srna.add_bool("import_cameras").label("Cameras").default_value(true);
  srna.add_bool("import_curves").label("Curves").default_value(true);
  srna.add_bool("import_lights").label("Lights").default_value(true);
  srna.add_bool("import_materials").label("Materials").default_value(true);
  srna.add_bool("import_meshes").label("Meshes").default_value(true);
  srna.add_bool("import_volumes").label("Volumes").default_value(true);
  srna.add_bool("import_shapes").label("USD Shapes").default_value(true);
  srna.add_bool("import_skeletons").label("Armatures").default_value(true);
  srna.add_bool("import_blendshapes").label("Shape Keys").default_value(true);
  srna.add_bool("import_points").label("Point Clouds").default_value(true);

  srna.add_bool("import_subdivision")
      .label("Import Subdivision Scheme")
      .description(
          "Create subdivision surface modifiers based on the USD "
          "SubdivisionScheme attribute");

  srna.add_bool("support_scene_instancing")
      .label("Scene Instancing")
      .description("Import USD scene graph instances as collection instances")
      .default_value(true);

  srna.add_bool("import_visible_only")
      .label("Visible Primitives Only")
      .description(
          "Do not import invisible USD primitives. "
          "Only applies to primitives with a non-animated visibility attribute. "
          "Primitives with animated visibility will always be imported")
      .default_value(true);

  srna.add_bool("create_collection")
      .label("Create Collection")
      .description("Add all imported objects to a new collection");

  srna.add_bool("read_mesh_uvs")
      .label("UV Coordinates")
      .description("Read mesh UV coordinates")
      .default_value(true);

  srna.add_bool("read_mesh_colors")
      .label("Color Attributes")
      .description("Read mesh color attributes")
      .default_value(true);

  srna.add_bool("read_mesh_attributes")
      .label("Mesh Attributes")
      .description("Read USD Primvars as mesh attributes")
      .default_value(true);

  srna.add_string("prim_path_mask")
      .label("Path Mask")
      .description(
          "Import only the primitive at the given path and its descendants. "
          "Multiple paths may be specified in a list delimited by commas or semicolons");

  srna.add_bool("import_guide").label("Guide").description("Import guide geometry");

  srna.add_bool("import_proxy").label("Proxy").description("Import proxy geometry");

  srna.add_bool("import_render")
      .label("Render")
      .description("Import final render geometry")
      .default_value(true);

  srna.add_bool("import_all_materials")
      .label("Import All Materials")
      .description(
          "Also import materials that are not used by any geometry. "
          "Note that when this option is false, materials referenced "
          "by geometry will still be imported");

  srna.add_bool("import_usd_preview")
      .label("Import USD Preview")
      .description("Convert UsdPreviewSurface shaders to Principled BSDF shader networks")
      .default_value(true);

  srna.add_bool("set_material_blend")
      .label("Set Material Blend")
      .description(
          "If the Import USD Preview option is enabled, "
          "the material blend method will automatically be set based on the "
          "shader's opacity and opacityThreshold inputs")
      .default_value(true);

  srna.add_float("light_intensity_scale")
      .label("Light Intensity Scale")
      .description("Scale for the intensity of imported lights")
      .default_value(1.0f)
      .range(0.0001f, 10000.0f)
      .soft_range(0.0001f, 1000.0f)
      .step(1);

  srna.add_enum("mtl_purpose")
      .label("Material Purpose")
      .description(
          "Attempt to import materials with the given purpose. "
          "If no material with this purpose is bound to the primitive, "
          "fall back on loading any other bound material")
      .items(rna_enum_usd_mtl_purpose_items)
      .default_value(int(MtlPurpose::Full));

  srna.add_enum("mtl_name_collision_mode")
      .label("Material Name Collision")
      .description(
          "Behavior when the name of an imported material conflicts with an existing material")
      .items(rna_enum_usd_mtl_name_collision_mode_items)
      .default_value(int(MtlNameCollisionMode::MakeUnique));

  srna.add_enum("import_textures_mode")
      .label("Import Textures")
      .description("Behavior when importing textures from a USDZ archive")
      .items(rna_enum_usd_tex_import_mode_items)
      .default_value(int(TexImportMode::Pack));

  srna.add_string("import_textures_dir")
      .label("Textures Directory")
      .description("Path to the directory where imported textures will be copied")
      .maxlength(FILE_MAXDIR)
      .default_value("//textures/");

  srna.add_enum("tex_name_collision_mode")
      .label("File Name Collision")
      .description(
          "Behavior when the name of an imported texture file conflicts with an existing file")
      .items(rna_enum_usd_tex_name_collision_mode_items)
      .default_value(int(TexNameCollisionMode::UseExisting));

  srna.add_enum("property_import_mode")
      .label("Custom Properties")
      .description("Behavior when importing USD attributes as Blender custom properties")
      .items(rna_enum_usd_property_import_mode_items)
      .default_value(int(PropertyImportMode::All));

  srna.add_bool("validate_meshes")
      .label("Validate Meshes")
      .description(
          "Ensure the data is valid "
          "(when disabled, data may be imported which causes crashes displaying or editing)");

  srna.add_bool("create_world_material")
      .label("World Dome Light")
      .description("Convert the first discovered USD dome light to a world background shader")
      .default_value(true);

  srna.add_bool("import_defined_only")
      .label("Defined Primitives Only")
      .description(
          "Import only defined USD primitives. When disabled this allows importing USD "
          "primitives which are not defined, such as those with an override specifier")
      .default_value(true);

  srna.add_bool("merge_parent_xform")
      .label("Merge parent Xform")
      .description(
          "Allow USD primitives to merge with their Xform parent "
          "if they are the only child in the hierarchy")
      .default_value(true);

  srna.add_bool("apply_unit_conversion_scale")
      .label("Apply Unit Conversion Scale")
      .description(
          "Scale the scene objects by the USD stage's meters per unit value. "
          "This scaling is applied in addition to the value specified in the Scale option")
      .default_value(true);
}

namespace ed::io {
void usd_file_handler_add()
{
  auto fh = std::make_unique<bke::FileHandlerType>();
  STRNCPY_UTF8(fh->idname, "IO_FH_usd");
  STRNCPY_UTF8(fh->import_operator, "WM_OT_usd_import");
  STRNCPY_UTF8(fh->export_operator, "WM_OT_usd_export");
  STRNCPY_UTF8(fh->label, "Universal Scene Description");
  STRNCPY_UTF8(fh->file_extensions_str, ".usd;.usda;.usdc;.usdz");
  fh->poll_drop = poll_file_object_drop;
  fh->collection_import_enabled = true;
  bke::file_handler_add(std::move(fh));
}
}  // namespace ed::io
}  // namespace blender

#endif /* WITH_USD */
