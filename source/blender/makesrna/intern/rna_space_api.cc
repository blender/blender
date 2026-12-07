/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "DNA_object_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh"

#ifdef RNA_RUNTIME

#  include "BLI_listbase.hh"

#  include "BKE_context.hh"
#  include "BKE_global.hh"
#  include "BKE_scene.hh"
#  include "BKE_screen.hh"

#  include "ED_fileselect.hh"
#  include "ED_screen.hh"
#  include "ED_text.hh"
#  include "ED_view3d.hh"

#  include "WM_api.hh"

namespace blender {

int rna_object_type_visibility_icon_get_common(int object_type_exclude_viewport,
                                               const int *object_type_exclude_select)
{
  const int view_value = (object_type_exclude_viewport != 0);

  if (object_type_exclude_select) {
    /* Ignore selection values when view is off,
     * intent is to show if visible objects aren't selectable. */
    const int select_value = (*object_type_exclude_select & ~object_type_exclude_viewport) != 0;
    return ICON_VIS_SEL_11 + (view_value << 1) + select_value;
  }

  return view_value ? ICON_HIDE_ON : ICON_HIDE_OFF;
}

static void rna_RegionView3D_update(ID *id, RegionView3D *rv3d, bContext *C)
{
  bScreen *screen = id_cast<bScreen *>(id);

  ScrArea *area;
  ARegion *region;

  area_region_from_regiondata(screen, rv3d, &area, &region);

  if (area && region && area->spacetype == SPACE_VIEW3D) {
    Main *bmain = CTX_data_main(C);
    View3D *v3d = area->spacedata.first_as<View3D>();
    wmWindowManager *wm = CTX_wm_manager(C);

    for (wmWindow &win : wm->windows) {
      if (WM_window_get_active_screen(&win) == screen) {
        Scene *scene = WM_window_get_active_scene(&win);
        ViewLayer *view_layer = WM_window_get_active_view_layer(&win);
        Depsgraph *depsgraph = BKE_scene_ensure_depsgraph(bmain, scene, view_layer);

        ED_view3d_update_viewmat(depsgraph, scene, v3d, region, nullptr, nullptr, nullptr, false);
        break;
      }
    }
  }
}

static void rna_SpaceTextEditor_region_location_from_cursor(
    ID *id, SpaceText *st, int line, int column, int r_pixel_pos[2])
{
  bScreen *screen = id_cast<bScreen *>(id);
  ScrArea *area = BKE_screen_find_area_from_space(screen, reinterpret_cast<SpaceLink *>(st));
  if (area) {
    ARegion *region = BKE_area_find_region_type(area, RGN_TYPE_WINDOW);
    const int cursor_co[2] = {line, column};
    if (!ED_space_text_region_location_from_cursor(st, region, cursor_co, r_pixel_pos)) {
      r_pixel_pos[0] = r_pixel_pos[1] = -1;
    }
  }
}

static void rna_FileBrowser_deselect_all(SpaceFile *sfile, ReportList *reports)
{
  if (sfile->files == nullptr) {
    /* Likely to happen in background mode.
     * We could look into initializing this on demand, see: #141547. */
    BKE_report(reports, RPT_ERROR, "Uninitialized file-list");
    return;
  }
  ED_fileselect_deselect_all(sfile);
}

}  // namespace blender

#else

namespace blender {

void RNA_api_region_view3d(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("update", "rna_RegionView3D_update");
  func.use_self_id().use_context().description("Recalculate the view matrices");
}

void RNA_api_space_node(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("cursor_location_from_region",
                                                "rna_SpaceNodeEditor_cursor_location_from_region");
  func.description("Set the cursor location using region coordinates").use_context();
  func.add_int("x")
      .label("x")
      .description("Region x coordinate")
      .range(INT_MIN, INT_MAX)
      .soft_range(-10000, 10000)
      .required();
  func.add_int("y")
      .label("y")
      .description("Region y coordinate")
      .range(INT_MIN, INT_MAX)
      .soft_range(-10000, 10000)
      .required();
}

void RNA_api_space_text(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("region_location_from_cursor",
                                                "rna_SpaceTextEditor_region_location_from_cursor");
  func.description("Retrieve the region position from the given line and character position")
      .use_self_id();
  func.add_int("line")
      .label("Line")
      .description("Line index")
      .range(INT_MIN, INT_MAX)
      .soft_range(0, INT_MAX)
      .required();
  func.add_int("column")
      .label("Column")
      .description("Column index")
      .range(INT_MIN, INT_MAX)
      .soft_range(0, INT_MAX)
      .required();
  func.add_int_array("result", 2)
      .label("")
      .description("Region coordinates")
      .range(-1, INT_MAX)
      .function_output();
}

void rna_def_object_type_visibility_flags_common(rna::StructBuilder srna,
                                                 int noteflag,
                                                 const char *update_func)
{
  struct {
    const char *name;
    int type_mask;
    const char *identifier[2];
    const char *description[2];
  } info[] = {
      {"Mesh",
       (1 << OB_MESH),
       {"show_object_viewport_mesh", "show_object_select_mesh"},
       {"Show mesh objects", "Allow selection of mesh objects"}},
      {"Curve",
       (1 << OB_CURVES_LEGACY),
       {"show_object_viewport_curve", "show_object_select_curve"},
       {"Show curves", "Allow selection of curves"}},
      {"Surface",
       (1 << OB_SURF),
       {"show_object_viewport_surf", "show_object_select_surf"},
       {"Show surfaces", "Allow selection of surfaces"}},
      {"Meta",
       (1 << OB_MBALL),
       {"show_object_viewport_meta", "show_object_select_meta"},
       {"Show metaballs", "Allow selection of metaballs"}},
      {"Font",
       (1 << OB_FONT),
       {"show_object_viewport_font", "show_object_select_font"},
       {"Show text objects", "Allow selection of text objects"}},
      {"Hair Curves",
       (1 << OB_CURVES),
       {"show_object_viewport_curves", "show_object_select_curves"},
       {"Show hair curves", "Allow selection of hair curves"}},
      {"Point Cloud",
       (1 << OB_POINTCLOUD),
       {"show_object_viewport_pointcloud", "show_object_select_pointcloud"},
       {"Show point clouds", "Allow selection of point clouds"}},
      {"Volume",
       (1 << OB_VOLUME),
       {"show_object_viewport_volume", "show_object_select_volume"},
       {"Show volumes", "Allow selection of volumes"}},
      {"Armature",
       (1 << OB_ARMATURE),
       {"show_object_viewport_armature", "show_object_select_armature"},
       {"Show armatures", "Allow selection of armatures"}},
      {"Lattice",
       (1 << OB_LATTICE),
       {"show_object_viewport_lattice", "show_object_select_lattice"},
       {"Show lattices", "Allow selection of lattices"}},
      {"Empty",
       (1 << OB_EMPTY),
       {"show_object_viewport_empty", "show_object_select_empty"},
       {"Show empties", "Allow selection of empties"}},
      {"Grease Pencil",
       (1 << OB_GREASE_PENCIL),
       {"show_object_viewport_grease_pencil", "show_object_select_grease_pencil"},
       {"Show Grease Pencil objects", "Allow selection of Grease Pencil objects"}},
      {"Camera",
       (1 << OB_CAMERA),
       {"show_object_viewport_camera", "show_object_select_camera"},
       {"Show cameras", "Allow selection of cameras"}},
      {"Light",
       (1 << OB_LAMP),
       {"show_object_viewport_light", "show_object_select_light"},
       {"Show lights", "Allow selection of lights"}},
      {"Speaker",
       (1 << OB_SPEAKER),
       {"show_object_viewport_speaker", "show_object_select_speaker"},
       {"Show speakers", "Allow selection of speakers"}},
      {"Light Probe",
       (1 << OB_LIGHTPROBE),
       {"show_object_viewport_light_probe", "show_object_select_light_probe"},
       {"Show light probes", "Allow selection of light probes"}},
  };

  const char *view_mask_member[2] = {
      "object_type_exclude_viewport",
      "object_type_exclude_select",
  };
  for (int mask_index = 0; mask_index < 2; mask_index++) {
    for (int type_index = 0; type_index < ARRAY_SIZE(info); type_index++) {
      srna.add_bool(info[type_index].identifier[mask_index])
          .sdna_negative(view_mask_member[mask_index], info[type_index].type_mask)
          .label(info[type_index].name)
          .description(info[type_index].description[mask_index])
          .update(noteflag, update_func);
    }
  }
}

void RNA_api_space_filebrowser(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("activate_asset_by_id",
                                                "ED_fileselect_activate_by_id");
  func.description("Activate and select the asset entry that represents the given ID");

  func.add_pointer("id_to_activate").struct_type("ID").required();

  func.add_bool("deferred")
      .label("")
      .description(
          "Whether to activate the ID immediately (false) or after the file browser refreshes "
          "(true)");

  /* Select file by relative path. */
  func = srna.add_function("activate_file_by_relative_path", "ED_fileselect_activate_by_relpath");
  func.description(
      "Set active file and add to selection based on relative path to "
      "current File Browser directory");
  func.add_string("relative_path", PROP_FILEPATH);

  /* Deselect all files. */
  func = srna.add_function("deselect_all", "rna_FileBrowser_deselect_all");
  func.use_reports().description("Deselect all files");
}

}  // namespace blender

#endif
