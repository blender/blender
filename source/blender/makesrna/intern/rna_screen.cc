/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstddef>
#include <cstdlib>

#include "DNA_space_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "DNA_screen_types.h"

#include "UI_interface_c.hh"

#include "WM_api.hh"
#include "WM_types.hh"

namespace blender {

const EnumPropertyItem rna_enum_region_type_items[] = {
    {RGN_TYPE_WINDOW, "WINDOW", 0, "Window", ""},
    {RGN_TYPE_HEADER, "HEADER", 0, "Header", ""},
    {RGN_TYPE_CHANNELS, "CHANNELS", 0, "Channels", ""},
    {RGN_TYPE_TEMPORARY, "TEMPORARY", 0, "Temporary", ""},
    {RGN_TYPE_UI, "UI", 0, "Sidebar", ""},
    {RGN_TYPE_TOOLS, "TOOLS", 0, "Tools", ""},
    {RGN_TYPE_TOOL_PROPS, "TOOL_PROPS", 0, "Tool Properties", ""},
    {RGN_TYPE_ASSET_SHELF, "ASSET_SHELF", 0, "Asset Shelf", ""},
    {RGN_TYPE_ASSET_SHELF_HEADER, "ASSET_SHELF_HEADER", 0, "Asset Shelf Header", ""},
    {RGN_TYPE_PREVIEW, "PREVIEW", 0, "Preview", ""},
    {RGN_TYPE_HUD, "HUD", 0, "Floating Region", ""},
    {RGN_TYPE_NAV_BAR, "NAVIGATION_BAR", 0, "Navigation Bar", ""},
    {RGN_TYPE_EXECUTE, "EXECUTE", 0, "Execute Buttons", ""},
    {RGN_TYPE_FOOTER, "FOOTER", 0, "Footer", ""},
    {RGN_TYPE_TOOL_HEADER, "TOOL_HEADER", 0, "Tool Header", ""},
    {RGN_TYPE_XR, "XR", 0, "XR", ""},
    {RGN_TYPE_SCRUBBING, "SCRUBBING", 0, "Scrubbing", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_region_panel_category_items[] = {
    {-1, "UNSUPPORTED", 0, "Not Supported", "This region does not support panel categories"},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "BLI_listbase.hh"

#  include "RNA_access.hh"

#  include "BKE_global.hh"
#  include "BKE_main.hh"
#  include "BKE_screen.hh"
#  include "BKE_workspace.hh"

#  include "DEG_depsgraph.hh"

#  include "ED_info.hh"
#  include "ED_node.hh"
#  include "ED_screen.hh"

#  include "UI_interface.hh"
#  include "UI_view2d.hh"

#  include "BLT_translation.hh"

#  include "rna_screen_utils.hh"

#  ifdef WITH_PYTHON
#    include "BPY_extern.hh"
#  endif

namespace blender {

static void rna_Screen_bar_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  bScreen *screen = static_cast<bScreen *>(ptr->data);
  screen->do_draw = true;
  screen->do_refresh = true;
}

static void rna_Screen_redraw_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  bScreen *screen = static_cast<bScreen *>(ptr->data);

  /* the settings for this are currently only available from a menu in the TimeLine,
   * hence refresh=SPACE_ACTION, as timeline is now in there
   */
  ED_screen_animation_timer_update(screen, screen->redraws_flag);
}

static bool rna_Screen_is_animation_playing_get(PointerRNA * /*ptr*/)
{
  /* can be nullptr on file load, #42619 */
  wmWindowManager *wm = G_MAIN->wm.first();
  return wm ? (ED_screen_animation_playing(wm) != nullptr) : 0;
}

static bool rna_Screen_is_scrubbing_get(PointerRNA *ptr)
{
  bScreen *screen = static_cast<bScreen *>(ptr->data);
  return screen->scrubbing;
}

static int rna_Region_alignment_get(PointerRNA *ptr)
{
  ARegion *region = static_cast<ARegion *>(ptr->data);
  return RGN_ALIGN_ENUM_FROM_MASK(region->alignment);
}

static bool rna_Screen_fullscreen_get(PointerRNA *ptr)
{
  bScreen *screen = static_cast<bScreen *>(ptr->data);
  return (screen->state == SCREENMAXIMIZED || screen->state == SCREENFULL);
}

static int rna_Area_type_get(PointerRNA *ptr)
{
  ScrArea *area = static_cast<ScrArea *>(ptr->data);
  /* Usually 'spacetype' is used. It lags behind a bit while switching area
   * type though, then we use 'butspacetype' instead (#41435). */
  return (area->butspacetype == SPACE_EMPTY) ? area->spacetype : area->butspacetype;
}

static void rna_Area_type_set(PointerRNA *ptr, int value)
{
  if (ELEM(value, SPACE_TOPBAR, SPACE_STATUSBAR)) {
    /* Special case: An area can not be set to show the top-bar editor (or
     * other global areas). However it should still be possible to identify
     * its type from Python. */
    return;
  }

  ScrArea *area = static_cast<ScrArea *>(ptr->data);
  /* Empty areas are locked. */
  if ((value == SPACE_EMPTY) || (area->spacetype == SPACE_EMPTY)) {
    return;
  }

  area->butspacetype = value;
}

static void rna_Area_type_update(bContext *C, PointerRNA *ptr)
{
  bScreen *screen = id_cast<bScreen *>(ptr->owner_id);
  ScrArea *area = static_cast<ScrArea *>(ptr->data);

  /* Running update without having called 'set', see: #64049 */
  if (area->butspacetype == SPACE_EMPTY) {
    return;
  }

  wmWindowManager *wm = CTX_wm_manager(C);
  wmWindow *win;
  /* XXX this call still use context, so we trick it to work in the right context */
  for (win = wm->windows.first(); win; win = win->next) {
    if (screen == WM_window_get_active_screen(win)) {
      wmWindow *prevwin = CTX_wm_window(C);
      ScrArea *prevsa = CTX_wm_area(C);
      ARegion *prevar = CTX_wm_region(C);

      CTX_wm_window_set(C, win);
      CTX_wm_area_set(C, area);
      CTX_wm_region_set(C, nullptr);

      ED_area_newspace(C, area, area->butspacetype, false);
      ED_area_tag_redraw(area);

      /* Unset so that rna_Area_type_get uses spacetype instead. */
      area->butspacetype = SPACE_EMPTY;

      /* It is possible that new layers becomes visible. */
      if (area->spacetype == SPACE_VIEW3D) {
        DEG_tag_on_visible_update(CTX_data_main(C), false);
      }
      else if (area->spacetype == SPACE_NODE) {
        ed::space_node::snode_set_context(*C);
      }

      CTX_wm_window_set(C, prevwin);
      CTX_wm_area_set(C, prevsa);
      CTX_wm_region_set(C, prevar);
      break;
    }
  }

  /* The set of visible geometry nodes gizmos depends on the visible node editors. So if a node
   * editor becomes visible/invisible, the gizmos have to be updated. */
  WM_main_add_notifier(NC_NODE | ND_NODE_GIZMO, nullptr);
}

static const EnumPropertyItem *rna_Area_ui_type_itemf(bContext *C,
                                                      PointerRNA *ptr,
                                                      PropertyRNA * /*prop*/,
                                                      bool *r_free)
{
  EnumPropertyItem *item = nullptr;
  int totitem = 0;

  ScrArea *area = static_cast<ScrArea *>(ptr->data);
  const EnumPropertyItem *item_from = rna_enum_space_type_items;
  if (area->spacetype != SPACE_EMPTY) {
    item_from += 1; /* +1 to skip SPACE_EMPTY */
  }

  for (; item_from->identifier; item_from++) {
    if (ELEM(item_from->value, SPACE_TOPBAR, SPACE_STATUSBAR)) {
      continue;
    }

    SpaceType *st = item_from->identifier[0] ? BKE_spacetype_from_id(item_from->value) : nullptr;
    int totitem_prev = totitem;
    if (C && st && st->space_subtype_item_extend != nullptr) {
      st->space_subtype_item_extend(C, &item, &totitem);
      while (totitem_prev < totitem) {
        item[totitem_prev++].value |= item_from->value << 16;
      }
    }
    else {
      RNA_enum_item_add(&item, &totitem, item_from);
      item[totitem_prev++].value = item_from->value << 16;
    }
  }
  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

static int rna_Area_ui_type_get(PointerRNA *ptr)
{
  ScrArea *area = static_cast<ScrArea *>(ptr->data);
  /* This is for the Python API which may inspect empty areas. */
  if (area->spacetype == SPACE_EMPTY) [[unlikely]] {
    return SPACE_EMPTY;
  }
  const int area_type = rna_Area_type_get(ptr);
  const bool area_changing = area->butspacetype != SPACE_EMPTY;
  int value = area_type << 16;

  /* Area->type can be nullptr when not yet initialized (for example when accessed
   * through the outliner or API when not visible), or it can be wrong while
   * the area type is changing.
   * So manually do the lookup in those cases, but do not actually change area->type
   * since that prevents a proper exit when the area type is changing.
   * Logic copied from `ED_area_init()`. */
  SpaceType *type = area->type;
  if (type == nullptr || area_changing) {
    type = BKE_spacetype_from_id(area_type);
    if (type == nullptr) {
      type = BKE_spacetype_from_id(SPACE_VIEW3D);
    }
    BLI_assert(type != nullptr);
  }
  if (type->space_subtype_item_extend != nullptr) {
    value |= area_changing ? area->butspacetype_subtype : type->space_subtype_get(area);
  }
  return value;
}

static void rna_Area_ui_type_set(PointerRNA *ptr, int value)
{
  ScrArea *area = static_cast<ScrArea *>(ptr->data);
  const int space_type = value >> 16;
  /* Empty areas are locked. */
  if ((space_type == SPACE_EMPTY) || (area->spacetype == SPACE_EMPTY)) {
    return;
  }
  SpaceType *st = BKE_spacetype_from_id(space_type);

  rna_Area_type_set(ptr, space_type);

  if (st && st->space_subtype_item_extend != nullptr) {
    area->butspacetype_subtype = value & 0xffff;
  }
}

static void rna_Area_ui_type_update(bContext *C, PointerRNA *ptr)
{
  ScrArea *area = static_cast<ScrArea *>(ptr->data);

  rna_Area_type_update(C, ptr);

  ED_area_tag_refresh(area);
}

static PointerRNA rna_Region_data_get(PointerRNA *ptr)
{
  ARegion *region = static_cast<ARegion *>(ptr->data);

  if (region->regiondata != nullptr) {
    if (region->regiontype == RGN_TYPE_WINDOW) {
      /* We could make this static, it won't change at run-time. */
      SpaceType *st = BKE_spacetype_from_id(SPACE_VIEW3D);
      if (region->runtime->type == BKE_regiontype_from_id(st, region->regiontype)) {
        PointerRNA newptr = RNA_pointer_create_discrete(
            ptr->owner_id, RNA_RegionView3D, region->regiondata);
        return newptr;
      }
    }
  }
  return {};
}

static int rna_region_has_panel_categories(const ARegion *region)
{
  return !region->runtime->panels_category.is_empty();
}

static int rna_Region_active_panel_category_editable_get(const PointerRNA *ptr,
                                                         const char **r_info)
{

  ARegion *region = static_cast<ARegion *>(ptr->data);
  if (!rna_region_has_panel_categories(region)) {
    if (r_info) {
      *r_info = N_("This region does not support panel categories");
    }
    return 0;
  }
  return PROP_EDITABLE;
}

int rna_region_active_panel_category_get(ARegion *region)
{
  const char *idname = ui::panel_category_active_get(region, true);
  return ui::panel_category_index_find(region, idname);
}
static int rna_Region_active_panel_category_get(PointerRNA *ptr)
{
  ARegion *region = static_cast<ARegion *>(ptr->data);
  return rna_region_active_panel_category_get(region);
}

void rna_region_active_panel_category_set(ARegion *region, const int value)
{
  ui::panel_category_index_active_set(region, value);
}
static void rna_Region_active_panel_category_set(PointerRNA *ptr, const int value)
{
  ARegion *region = static_cast<ARegion *>(ptr->data);
  BLI_assert(rna_region_has_panel_categories(region));

  rna_region_active_panel_category_set(region, value);
}

const EnumPropertyItem *rna_region_active_panel_category_itemf(const ARegion *region, bool *r_free)
{
  if (!rna_region_has_panel_categories(region)) {
    *r_free = false;
    return rna_enum_region_panel_category_items;
  }

  EnumPropertyItem *items = nullptr;
  EnumPropertyItem item = {0, "", 0, "", ""};
  int totitems = 0;

  for (const auto [category_index, pc_dyn] : region->runtime->panels_category.enumerate()) {
    item.value = category_index;
    item.identifier = pc_dyn.idname;
    item.name = pc_dyn.idname;
    RNA_enum_item_add(&items, &totitems, &item);
  }

  RNA_enum_item_end(&items, &totitems);
  *r_free = true;
  return items;
}
static const EnumPropertyItem *rna_Region_active_panel_category_itemf(bContext * /*C*/,
                                                                      PointerRNA *ptr,
                                                                      PropertyRNA * /*prop*/,
                                                                      bool *r_free)
{
  ARegion *region = static_cast<ARegion *>(ptr->data);
  return rna_region_active_panel_category_itemf(region, r_free);
}

static void rna_View2D_region_to_view(View2D *v2d, float x, float y, float result[2])
{
  ui::view2d_region_to_view(v2d, x, y, &result[0], &result[1]);
}

static void rna_View2D_view_to_region(View2D *v2d, float x, float y, bool clip, int result[2])
{
  if (clip) {
    ui::view2d_view_to_region_clip(v2d, x, y, &result[0], &result[1]);
  }
  else {
    ui::view2d_view_to_region(v2d, x, y, &result[0], &result[1]);
  }
}

static const char *rna_Screen_statusbar_info_get(bScreen * /*screen*/, Main *bmain, bContext *C)
{
  return ED_info_statusbar_string(bmain, CTX_data_scene(C), CTX_data_view_layer(C));
}

static void rna_Region_tag_refresh_ui(ARegion *region, ReportList *reports)
{
  if (region->regiontype != RGN_TYPE_TEMPORARY) {
    BKE_report(reports, RPT_ERROR, "Only supported for \"TEMPORARY\" type regions (pop-ups)");
    return;
  }
  ED_region_tag_refresh_ui(region);
}

static int rna_Region_active_item_index_get(ARegion *region,
                                            const char *listtype_name,
                                            const char *list_id)
{
  char full_list_id[UI_MAX_NAME_STR];
  WM_uilisttype_to_full_list_id(listtype_name, list_id, full_list_id);
  const uiActiveItemState *state = BKE_region_active_item_state_find(region, full_list_id);
  return state ? state->active_index : 0;
}

static void rna_Region_active_item_index_set(
    ARegion *region, bContext *C, const char *listtype_name, const char *list_id, const int index)
{
  char full_list_id[UI_MAX_NAME_STR];
  WM_uilisttype_to_full_list_id(listtype_name, list_id, full_list_id);
  uiActiveItemState *state = BKE_region_active_item_state_ensure(region, full_list_id);
  state->active_index = index;
  state->flag |= UI_ACTIVE_ITEM_STATE_FLAG_PENDING;
  ED_region_tag_redraw(region);
  /* Pop-ups only rebuild their buttons when refreshed, the list is likely drawn in the popup
   * from the context (the active item is stored in the region it was opened from). */
  if (ARegion *region_popup = CTX_wm_region_popup(C)) {
    ED_region_tag_refresh_ui(region_popup);
  }
}

static void rna_Region_search_filter_get(PointerRNA *ptr, char *value)
{
  ARegion *region = static_cast<ARegion *>(ptr->data);
  strcpy(value, region->runtime->search_filter.c_str());
}

static int rna_Region_search_filter_length(PointerRNA *ptr)
{
  ARegion *region = static_cast<ARegion *>(ptr->data);
  return region->runtime->search_filter.size();
}

static void rna_Region_search_filter_set(PointerRNA *ptr, const char *value)
{
  ARegion *region = static_cast<ARegion *>(ptr->data);
  region->runtime->search_filter = value ? value : "";
}

static int rna_Region_search_filter_editable(const PointerRNA *ptr, const char **r_info)
{
  ARegion *region = static_cast<ARegion *>(ptr->data);

  if (!BKE_region_panel_categories_search_filter_visible(region)) {
    *r_info = N_("Only for side-panels");
    return 0;
  }
  return PROP_EDITABLE;
}

static void rna_Region_search_filter_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ARegion *region = static_cast<ARegion *>(ptr->data);
  ED_region_search_filter_update(nullptr, region);
}

}  // namespace blender

#else

namespace blender {

/* Area.spaces */
static void rna_def_area_spaces(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("AreaSpaces");
  rna::StructBuilder srna = rna::add_struct(brna, "AreaSpaces");
  srna.sdna("ScrArea").label("Area Spaces").description("Collection of spaces");

  srna.add_pointer("active")
      .sdna("spacedata.first_")
      .struct_type("Space")
      .label("Active Space")
      .description("Space currently being displayed in this area");
}

static void rna_def_area_api(rna::StructBuilder srna)
{
  srna.add_function("tag_redraw", "ED_area_tag_redraw");

  rna::FunctionBuilder func = srna.add_function("header_text_set", "ED_area_status_text");
  func.description("Set the header status text");
  func.add_string("text")
      .label("Text")
      .description("New string for the header, None clears the text")
      .required()
      .never_null(false);
}

static void rna_def_area(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "Area");
  srna.label("Area")
      .description("Area in a subdivided screen, containing an editor")
      .path_func("BKE_screen_path_to_area")
      .sdna("ScrArea");

  prop = srna.add_collection("spaces")
             .sdna("spacedata")
             .struct_type("Space")
             .label("Spaces")
             .description(
                 "Spaces contained in this area, the first being the active space "
                 "(NOTE: Useful for example to restore a previously used 3D view space "
                 "in a certain area to get the old view orientation)");
  rna_def_area_spaces(brna, prop);

  srna.add_collection("regions")
      .sdna("regionbase")
      .struct_type("Region")
      .label("Regions")
      .description("Regions this area is subdivided in");

  srna.add_bool("show_menus")
      .sdna_negative("flag", HEADER_NO_PULLDOWN)
      .label("Show Menus")
      .description("Show menus in the header");

  /* Note on space type use of #SPACE_EMPTY, this is not visible to the user,
   * and script authors should be able to assign this value, however the value may be set
   * and needs to be read back by script authors.
   *
   * This happens when an area is full-screen (when #ScrArea.full is set).
   * in this case reading the empty value is needed, but it should never be set, see: #87187. */
  srna.add_enum("type")
      .sdna("spacetype")
      .items(rna_enum_space_type_items)
      .default_value(SPACE_VIEW3D)
      .funcs("rna_Area_type_get", "rna_Area_type_set")
      .label("Editor Type")
      .description("Current editor type for this area")
      .context_update()
      .animatable(false)
      .update("rna_Area_type_update");

  srna.add_enum("ui_type")
      .items(rna_enum_dummy_NULL_items) /* in fact dummy */
      .default_value(SPACE_VIEW3D << 16)
      .funcs("rna_Area_ui_type_get", "rna_Area_ui_type_set", "rna_Area_ui_type_itemf")
      .label("Editor Type")
      .description("Current editor type for this area")
      .context_update()
      .animatable(false)
      .update("rna_Area_ui_type_update");

  srna.add_int("x")
      .sdna("totrct.xmin")
      .editable(false)
      .label("X Position")
      .description("The window relative vertical location of the area");

  srna.add_int("y")
      .sdna("totrct.ymin")
      .editable(false)
      .label("Y Position")
      .description("The window relative horizontal location of the area");

  srna.add_int("width", PROP_UNSIGNED)
      .sdna("winx")
      .editable(false)
      .label("Width")
      .description("Area width");

  srna.add_int("height", PROP_UNSIGNED)
      .sdna("winy")
      .editable(false)
      .label("Height")
      .description("Area height");

  rna_def_area_api(srna);
}

static void rna_def_view2d_api(rna::StructBuilder srna)
{
  static const float view_default[2] = {0.0f, 0.0f};
  static const int region_default[2] = {0, 0};

  rna::FunctionBuilder func = srna.add_function("region_to_view", "rna_View2D_region_to_view");
  func.description("Transform region coordinates to 2D view");
  func.add_float("x")
      .label("x")
      .description("Region x coordinate")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-10000, 10000)
      .step(1)
      .required();
  func.add_float("y")
      .label("y")
      .description("Region y coordinate")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-10000, 10000)
      .step(1)
      .required();
  func.add_float_array("result", 2)
      .label("Result")
      .description("View coordinates")
      .default_value(view_default)
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-10000.0f, 10000.0f)
      .step(1)
      .function_output();

  func = srna.add_function("view_to_region", "rna_View2D_view_to_region");
  func.description("Transform 2D view coordinates to region");
  func.add_float("x")
      .label("x")
      .description("2D View x coordinate")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-10000.0f, 10000.0f)
      .step(1)
      .required();
  func.add_float("y")
      .label("y")
      .description("2D View y coordinate")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-10000.0f, 10000.0f)
      .step(1)
      .required();
  func.add_bool("clip")
      .label("Clip")
      .description("Clip coordinates to the visible region")
      .default_value(true);
  func.add_int_array("result", 2)
      .label("Result")
      .description("Region coordinates")
      .default_value(region_default)
      .range(INT_MIN, INT_MAX)
      .soft_range(-10000, 10000)
      .function_output();
}

static void rna_def_view2d(BlenderRNA *brna)
{
  // PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "View2D");
  srna.label("View2D").description("Scroll and zoom for a 2D region").sdna("View2D");

  /* TODO: more View2D properties could be exposed here (read-only). */

  rna_def_view2d_api(srna);
}

static void rna_def_region_api(rna::StructBuilder srna)
{
  srna.add_function("tag_redraw", "ED_region_tag_redraw");

  /* Wrap #ED_region_tag_refresh_ui (with some additional checks). */
  rna::FunctionBuilder func = srna.add_function("tag_refresh_ui", "rna_Region_tag_refresh_ui");
  func.use_reports();

  func = srna.add_function("active_item_index_get", "rna_Region_active_item_index_get");
  func.description(
      "Get the active item of a list drawn in this region, for lists that store their active "
      "item in the region instead of the data they display (template_list without an active "
      "property). Lists drawn in a popup store their active item in the region the popup was "
      "opened from");
  func.add_string("listtype_name")
      .label("")
      .description("Identifier of the list type, the listtype_name of template_list")
      .required();
  func.add_string("list_id")
      .label("")
      .description("Identifier of the list, the list_id of template_list")
      .required();
  func.add_int("index")
      .label("")
      .description(
          "Index of the active item in the order of the data the list displays, "
          "the first item when none is stored. "
          "Callers must check the index is within the range of the data")
      .range(0, INT_MAX)
      .function_return();

  func = srna.add_function("active_item_index_set", "rna_Region_active_item_index_set");
  func.use_context().description(
      "Set the active item of a list drawn in this region, see active_item_index_get");
  func.add_string("listtype_name")
      .label("")
      .description("Identifier of the list type, see active_item_index_get")
      .required();
  func.add_string("list_id")
      .label("")
      .description("Identifier of the list, see active_item_index_get")
      .required();
  func.add_int("index")
      .label("")
      .description("Index of the active item in the order of the data the list displays")
      .range(0, INT_MAX)
      .required();
}

static void rna_def_region(BlenderRNA *brna)
{
  static const EnumPropertyItem alignment_types[] = {
      {RGN_ALIGN_NONE, "NONE", 0, "None", "Don't use any fixed alignment, fill available space"},
      {RGN_ALIGN_TOP, "TOP", 0, "Top", ""},
      {RGN_ALIGN_BOTTOM, "BOTTOM", 0, "Bottom", ""},
      {RGN_ALIGN_LEFT, "LEFT", 0, "Left", ""},
      {RGN_ALIGN_RIGHT, "RIGHT", 0, "Right", ""},
      {RGN_ALIGN_HSPLIT, "HORIZONTAL_SPLIT", 0, "Horizontal Split", ""},
      {RGN_ALIGN_VSPLIT, "VERTICAL_SPLIT", 0, "Vertical Split", ""},
      {RGN_ALIGN_FLOAT,
       "FLOAT",
       0,
       "Float",
       "Region floats on screen, does not use any fixed alignment"},
      {RGN_ALIGN_QSPLIT,
       "QUAD_SPLIT",
       0,
       "Quad Split",
       "Region is split horizontally and vertically"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Region");
  srna.label("Region").description("Region in a subdivided screen area").sdna("ARegion");

  srna.add_enum("type")
      .sdna("regiontype")
      .items(rna_enum_region_type_items)
      .editable(false)
      .label("Region Type")
      .description("Type of this region");

  srna.add_int("x")
      .sdna("winrct.xmin")
      .editable(false)
      .label("X Position")
      .description("The window relative vertical location of the region");

  srna.add_int("y")
      .sdna("winrct.ymin")
      .editable(false)
      .label("Y Position")
      .description("The window relative horizontal location of the region");

  srna.add_int("width", PROP_UNSIGNED)
      .sdna("winx")
      .editable(false)
      .label("Width")
      .description("Region width");

  srna.add_int("height", PROP_UNSIGNED)
      .sdna("winy")
      .editable(false)
      .label("Height")
      .description("Region height");

  srna.add_pointer("view2d").sdna("v2d").editable(false).never_null().label("View2D").description(
      "2D view of the region");

  srna.add_enum("alignment")
      .editable(false)
      .items(alignment_types)
      .funcs("rna_Region_alignment_get")
      .label("Alignment")
      .description("Alignment of the region within the area");

  srna.add_pointer("data")
      .editable(false)
      .label("Region Data")
      .description("Region specific data (the type depends on the region type)")
      .struct_type("AnyType")
      .funcs("rna_Region_data_get");

  srna.add_enum("active_panel_category")
      .editable_func("rna_Region_active_panel_category_editable_get")
      .items(rna_enum_region_panel_category_items)
      .funcs("rna_Region_active_panel_category_get",
             "rna_Region_active_panel_category_set",
             "rna_Region_active_panel_category_itemf")
      .label("Active Panel Category")
      .description(
          "The current active panel category, may be Null if the region does not "
          "support this feature (NOTE: these categories are generated at runtime, so list may be "
          "empty at initialization, before any drawing took place)");

  srna.add_string("search_filter")
      /* The search filter is stored in the region's runtime as #std::string, so use the getter /
       * setter here. */
      .funcs("rna_Region_search_filter_get",
             "rna_Region_search_filter_length",
             "rna_Region_search_filter_set")
      .editable_func("rna_Region_search_filter_editable")
      .label("Display Filter")
      .description("Live search filtering string")
      .textedit_update()
      .update("rna_Region_search_filter_update");

  rna_def_region_api(srna);
}

static void rna_def_screen(BlenderRNA *brna)
{

  rna::StructBuilder srna = rna::add_struct(brna, "Screen", "ID");
  srna.sdna("bScreen")
      .label("Screen")
      .description("Screen data-block, defining the layout of areas in a window")
      .icon(ICON_WORKSPACE);

  /* collections */
  srna.add_collection("areas")
      .sdna("areabase")
      .struct_type("Area")
      .label("Areas")
      .description("Areas the screen is subdivided into");

  /* readonly status indicators */
  srna.add_bool("is_animation_playing")
      .editable(false)
      .funcs("rna_Screen_is_animation_playing_get")
      .label("Animation Playing")
      .description("Animation playback is active");

  srna.add_bool("is_scrubbing")
      .editable(false)
      .funcs("rna_Screen_is_scrubbing_get")
      .label("User is Scrubbing")
      .description("True when the user is scrubbing through time");

  srna.add_bool("is_temporary").editable(false).sdna("temp", 1).label("Temporary");

  srna.add_bool("show_fullscreen")
      .editable(false)
      .funcs("rna_Screen_fullscreen_get")
      .label("Maximize")
      .description("An area is maximized, filling this screen");

  /* Status Bar. */

  srna.add_bool("show_statusbar")
      .sdna_negative("flag", SCREEN_COLLAPSE_STATUSBAR)
      .label("Show Status Bar")
      .description("Show status bar")
      .update("rna_Screen_bar_update");

  rna::FunctionBuilder func = srna.add_function("statusbar_info", "rna_Screen_statusbar_info_get");
  func.use_main().use_context();
  func.add_string("statusbar_info").label("Status Bar Info").function_return();

  /* Define Anim Playback Areas */
  srna.add_bool("use_play_top_left_3d_editor")
      .sdna("redraws_flag", TIME_REGION)
      .label("Top-Left 3D Editor")
      .update(NC_SPACE | ND_SPACE_TIME, "rna_Screen_redraw_update");

  srna.add_bool("use_play_3d_editors")
      .sdna("redraws_flag", TIME_ALL_3D_WIN)
      .label("All 3D Viewports")
      .update(NC_SPACE | ND_SPACE_TIME, "rna_Screen_redraw_update");

  srna.add_bool("use_follow")
      .sdna("redraws_flag", TIME_FOLLOW)
      .label("Follow")
      .description("Follow current frame in editors")
      .update(NC_SPACE | ND_SPACE_TIME, "rna_Screen_redraw_update");

  srna.add_bool("use_play_animation_editors")
      .sdna("redraws_flag", TIME_ALL_ANIM_WIN)
      .label("Animation Editors")
      .update(NC_SPACE | ND_SPACE_TIME, "rna_Screen_redraw_update");

  srna.add_bool("use_play_properties_editors")
      .sdna("redraws_flag", TIME_ALL_BUTS_WIN)
      .label("Property Editors")
      .update(NC_SPACE | ND_SPACE_TIME, "rna_Screen_redraw_update");

  srna.add_bool("use_play_image_editors")
      .sdna("redraws_flag", TIME_ALL_IMAGE_WIN)
      .label("Image Editors")
      .update(NC_SPACE | ND_SPACE_TIME, "rna_Screen_redraw_update");

  srna.add_bool("use_play_sequence_editors")
      .sdna("redraws_flag", TIME_SEQ)
      .label("Sequencer Editors")
      .update(NC_SPACE | ND_SPACE_TIME, "rna_Screen_redraw_update");

  srna.add_bool("use_play_node_editors")
      .sdna("redraws_flag", TIME_NODES)
      .label("Node Editors")
      .update(NC_SPACE | ND_SPACE_TIME, "rna_Screen_redraw_update");

  srna.add_bool("use_play_clip_editors")
      .sdna("redraws_flag", TIME_CLIPS)
      .label("Clip Editors")
      .update(NC_SPACE | ND_SPACE_TIME, "rna_Screen_redraw_update");

  srna.add_bool("use_play_spreadsheet_editors")
      .sdna("redraws_flag", TIME_SPREADSHEETS)
      .label("Spreadsheet Editors")
      .update(NC_SPACE | ND_SPACE_TIME, "rna_Screen_redraw_update");
}

void RNA_def_screen(BlenderRNA *brna)
{
  rna_def_screen(brna);
  rna_def_area(brna);
  rna_def_region(brna);
  rna_def_view2d(brna);
}

}  // namespace blender

#endif
