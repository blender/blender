/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "BKE_context.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh" /* own include */

namespace blender {

static const EnumPropertyItem rna_enum_context_mode_items_data[] = {
    {CTX_MODE_EDIT_MESH, "EDIT_MESH", 0, "Mesh Edit", ""},
    {CTX_MODE_EDIT_CURVE, "EDIT_CURVE", 0, "Curve Edit", ""},
    {CTX_MODE_EDIT_CURVES, "EDIT_CURVES", 0, "Curves Edit", ""},
    {CTX_MODE_EDIT_SURFACE, "EDIT_SURFACE", 0, "Surface Edit", ""},
    {CTX_MODE_EDIT_TEXT, "EDIT_TEXT", 0, "Text Edit", ""},
    /* PARSKEL reuse will give issues */
    {CTX_MODE_EDIT_ARMATURE, "EDIT_ARMATURE", 0, "Armature Edit", ""},
    {CTX_MODE_EDIT_METABALL, "EDIT_METABALL", 0, "Metaball Edit", ""},
    {CTX_MODE_EDIT_LATTICE, "EDIT_LATTICE", 0, "Lattice Edit", ""},
    {CTX_MODE_EDIT_GREASE_PENCIL, "EDIT_GREASE_PENCIL", 0, "Grease Pencil Edit", ""},
    {CTX_MODE_EDIT_POINTCLOUD, "EDIT_POINTCLOUD", 0, "Point Cloud Edit", ""},
    {CTX_MODE_POSE, "POSE", 0, "Pose", ""},
    {CTX_MODE_SCULPT, "SCULPT", 0, "Sculpt", ""},
    {CTX_MODE_PAINT_WEIGHT, "PAINT_WEIGHT", 0, "Weight Paint", ""},
    {CTX_MODE_PAINT_VERTEX, "PAINT_VERTEX", 0, "Vertex Paint", ""},
    {CTX_MODE_PAINT_TEXTURE, "PAINT_TEXTURE", 0, "Texture Paint", ""},
    {CTX_MODE_PARTICLE, "PARTICLE", 0, "Particle", ""},
    {CTX_MODE_OBJECT, "OBJECT", 0, "Object", ""},
    {CTX_MODE_PAINT_GPENCIL_LEGACY, "PAINT_GPENCIL", 0, "Grease Pencil Paint", ""},
    {CTX_MODE_EDIT_GPENCIL_LEGACY, "EDIT_GPENCIL", 0, "Grease Pencil Edit", ""},
    {CTX_MODE_SCULPT_GPENCIL_LEGACY, "SCULPT_GPENCIL", 0, "Grease Pencil Sculpt", ""},
    {CTX_MODE_WEIGHT_GPENCIL_LEGACY, "WEIGHT_GPENCIL", 0, "Grease Pencil Weight Paint", ""},
    {CTX_MODE_VERTEX_GPENCIL_LEGACY, "VERTEX_GPENCIL", 0, "Grease Pencil Vertex Paint", ""},
    {CTX_MODE_SCULPT_CURVES, "SCULPT_CURVES", 0, "Curves Sculpt", ""},
    {CTX_MODE_PAINT_GREASE_PENCIL, "PAINT_GREASE_PENCIL", 0, "Grease Pencil Paint", ""},
    {CTX_MODE_SCULPT_GREASE_PENCIL, "SCULPT_GREASE_PENCIL", 0, "Grease Pencil Sculpt", ""},
    {CTX_MODE_WEIGHT_GREASE_PENCIL, "WEIGHT_GREASE_PENCIL", 0, "Grease Pencil Weight Paint", ""},
    {CTX_MODE_VERTEX_GREASE_PENCIL, "VERTEX_GREASE_PENCIL", 0, "Grease Pencil Vertex Paint", ""},
};

const Span<EnumPropertyItem> rna_enum_context_mode_items = rna_enum_context_mode_items_data;

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "DNA_asset_types.h"
#  include "DNA_userdef_types.h"

#  ifdef WITH_PYTHON
#    include "BPY_extern.hh"
#  endif

#  include "RE_engine.h"

namespace blender {

static PointerRNA rna_Context_manager_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  return RNA_id_pointer_create(reinterpret_cast<ID *>(CTX_wm_manager(C)));
}

static PointerRNA rna_Context_window_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  return RNA_pointer_create_discrete(
      reinterpret_cast<ID *>(CTX_wm_manager(C)), RNA_Window, CTX_wm_window(C));
}

static PointerRNA rna_Context_workspace_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  return RNA_id_pointer_create(reinterpret_cast<ID *>(CTX_wm_workspace(C)));
}

static PointerRNA rna_Context_screen_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  return RNA_id_pointer_create(reinterpret_cast<ID *>(CTX_wm_screen(C)));
}

static PointerRNA rna_Context_area_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  PointerRNA newptr = RNA_pointer_create_discrete(
      reinterpret_cast<ID *>(CTX_wm_screen(C)), RNA_Area, CTX_wm_area(C));
  return newptr;
}

static PointerRNA rna_Context_space_data_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  PointerRNA newptr = RNA_pointer_create_discrete(
      reinterpret_cast<ID *>(CTX_wm_screen(C)), RNA_Space, CTX_wm_space_data(C));
  return newptr;
}

static PointerRNA rna_Context_region_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  PointerRNA newptr = RNA_pointer_create_discrete(
      reinterpret_cast<ID *>(CTX_wm_screen(C)), RNA_Region, CTX_wm_region(C));
  return newptr;
}

static PointerRNA rna_Context_region_data_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);

  /* only exists for one space still, no generic system yet */
  if (CTX_wm_view3d(C)) {
    PointerRNA newptr = RNA_pointer_create_discrete(
        reinterpret_cast<ID *>(CTX_wm_screen(C)), RNA_RegionView3D, CTX_wm_region_data(C));
    return newptr;
  }

  return {};
}

static PointerRNA rna_Context_region_popup_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  PointerRNA newptr = RNA_pointer_create_discrete(
      reinterpret_cast<ID *>(CTX_wm_screen(C)), RNA_Region, CTX_wm_region_popup(C));
  return newptr;
}

static PointerRNA rna_Context_gizmo_group_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  PointerRNA newptr = RNA_pointer_create_discrete(nullptr, RNA_GizmoGroup, CTX_wm_gizmo_group(C));
  return newptr;
}

static PointerRNA rna_Context_asset_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  return RNA_pointer_create_discrete(nullptr, RNA_AssetRepresentation, CTX_wm_asset(C));
}

static PointerRNA rna_Context_main_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  return RNA_main_pointer_create(CTX_data_main(C));
}

static PointerRNA rna_Context_scene_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  return RNA_id_pointer_create(reinterpret_cast<ID *>(CTX_data_scene(C)));
}

static PointerRNA rna_Context_view_layer_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  return RNA_pointer_create_id_subdata(
      *reinterpret_cast<ID *>(CTX_data_scene(C)), RNA_ViewLayer, CTX_data_view_layer(C));
}

static void rna_Context_engine_get(PointerRNA *ptr, char *value)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  RenderEngineType *engine_type = CTX_data_engine_type(C);
  strcpy(value, engine_type->idname);
}

static int rna_Context_engine_length(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  RenderEngineType *engine_type = CTX_data_engine_type(C);
  return strlen(engine_type->idname);
}

static PointerRNA rna_Context_collection_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  return RNA_id_pointer_create(reinterpret_cast<ID *>(CTX_data_collection(C)));
}

static PointerRNA rna_Context_layer_collection_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  return RNA_pointer_create_discrete(reinterpret_cast<ID *>(CTX_data_scene(C)),
                                     RNA_LayerCollection,
                                     CTX_data_layer_collection(C));
}

static PointerRNA rna_Context_tool_settings_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  const bool is_sequencer = CTX_wm_space_seq(C) != nullptr;
  if (is_sequencer) {
    Scene *scene = CTX_data_sequencer_scene(C);
    if (scene) {
      ToolSettings *toolsettings = scene->toolsettings;
      return RNA_pointer_create_id_subdata(
          *reinterpret_cast<ID *>(scene), RNA_ToolSettings, toolsettings);
    }
  }
  return RNA_pointer_create_id_subdata(
      *reinterpret_cast<ID *>(CTX_data_scene(C)), RNA_ToolSettings, CTX_data_tool_settings(C));
}

static PointerRNA rna_Context_preferences_get(PointerRNA * /*ptr*/)
{
  PointerRNA newptr = RNA_pointer_create_discrete(nullptr, RNA_Preferences, &U);
  return newptr;
}

static int rna_Context_mode_get(PointerRNA *ptr)
{
  bContext *C = static_cast<bContext *>(ptr->data);
  return CTX_data_mode_enum(C);
}

static Depsgraph *rna_Context_evaluated_depsgraph_get(bContext *C)
{
  Depsgraph *depsgraph;

#  ifdef WITH_PYTHON
  /* Allow drivers to be evaluated */
  BPy_BEGIN_ALLOW_THREADS;
#  endif

  depsgraph = CTX_data_ensure_evaluated_depsgraph(C, true);

#  ifdef WITH_PYTHON
  BPy_END_ALLOW_THREADS;
#  endif

  return depsgraph;
}

}  // namespace blender

#else

namespace blender {

void RNA_def_context(BlenderRNA *brna)
{

  rna::StructBuilder srna = rna::add_struct(brna, "Context");
  srna.label("Context").description("Current windowmanager and data context").sdna("bContext");

  /* WM */
  srna.add_pointer("window_manager")
      .editable(false)
      .struct_type("WindowManager")
      .funcs("rna_Context_manager_get");

  srna.add_pointer("window").editable(false).struct_type("Window").funcs("rna_Context_window_get");

  srna.add_pointer("workspace")
      .editable(false)
      .struct_type("WorkSpace")
      .funcs("rna_Context_workspace_get");

  srna.add_pointer("screen").editable(false).struct_type("Screen").funcs("rna_Context_screen_get");

  srna.add_pointer("area").editable(false).struct_type("Area").funcs("rna_Context_area_get");

  srna.add_pointer("space_data")
      .editable(false)
      .struct_type("Space")
      .funcs("rna_Context_space_data_get")
      .label("")
      .description(
          "The current space, may be None in background-mode, "
          "when the cursor is outside the window or "
          "when using menu-search");

  srna.add_pointer("region").editable(false).struct_type("Region").funcs("rna_Context_region_get");

  srna.add_pointer("region_popup")
      .editable(false)
      .struct_type("Region")
      .funcs("rna_Context_region_popup_get")
      .label("Popup Region")
      .description("The temporary region for pop-ups (including menus and pop-overs)");

  srna.add_pointer("region_data")
      .editable(false)
      .struct_type("RegionView3D")
      .funcs("rna_Context_region_data_get");

  srna.add_pointer("gizmo_group")
      .editable(false)
      .struct_type("GizmoGroup")
      .funcs("rna_Context_gizmo_group_get");

  srna.add_pointer("asset")
      .editable(false)
      .struct_type("AssetRepresentation")
      .funcs("rna_Context_asset_get");

  /* Data */
  srna.add_pointer("blend_data")
      .editable(false)
      .struct_type("BlendData")
      .funcs("rna_Context_main_get");

  srna.add_pointer("scene").editable(false).struct_type("Scene").funcs("rna_Context_scene_get");

  srna.add_pointer("view_layer")
      .editable(false)
      .struct_type("ViewLayer")
      .funcs("rna_Context_view_layer_get");

  srna.add_string("engine").editable(false).funcs("rna_Context_engine_get",
                                                  "rna_Context_engine_length");

  srna.add_pointer("collection")
      .editable(false)
      .struct_type("Collection")
      .funcs("rna_Context_collection_get");

  srna.add_pointer("layer_collection")
      .editable(false)
      .struct_type("LayerCollection")
      .funcs("rna_Context_layer_collection_get");

  srna.add_pointer("tool_settings")
      .editable(false)
      .struct_type("ToolSettings")
      .funcs("rna_Context_tool_settings_get");

  srna.add_pointer("preferences")
      .editable(false)
      .struct_type("Preferences")
      .funcs("rna_Context_preferences_get");

  srna.add_enum("mode")
      .items(rna_enum_context_mode_items)
      .editable(false)
      .funcs("rna_Context_mode_get");

  rna::FunctionBuilder func = srna.add_function("evaluated_depsgraph_get",
                                                "rna_Context_evaluated_depsgraph_get");
  func.description(
      "Get the dependency graph for the current scene and view layer, to access to data-blocks "
      "with animation and modifiers applied. If any data-blocks have been edited, the dependency "
      "graph will be updated. This invalidates all references to evaluated data-blocks from the "
      "dependency graph.");
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("")
      .description("Evaluated dependency graph")
      .never_null()
      .function_return();
}

}  // namespace blender

#endif
