/* SPDX-FileCopyrightText: 2007 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup wm
 *
 * Generic re-usable property definitions and accessors for operators to share.
 * (`WM_operator_properties_*` functions).
 */

#include "DNA_ID_enums.h"
#include "DNA_space_types.h"

#include "BKE_lib_id.hh"
#include "BKE_main.hh"

#include "BLI_math_base_c.hh"
#include "BLI_rect.hh"

#include "UI_resources.hh"

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "RNA_prototypes.hh"

#include "ED_select_utils.hh"

#include "WM_api.hh"
#include "WM_types.hh"

namespace blender {

void WM_operator_properties_confirm_or_exec(wmOperatorType *ot)
{
  rna::StructBuilder srna = ot->srna;
  srna.add_bool("confirm")
      .label("Confirm")
      .description("Prompt for confirmation")
      .default_value(true)
      .hidden()
      .skip_save();
}

/**
 * Extends rna_enum_fileselect_params_sort_items with a default item for operators to use.
 */
static const EnumPropertyItem *wm_operator_properties_filesel_sort_items_itemf(
    bContext * /*C*/, PointerRNA * /*ptr*/, PropertyRNA * /*prop*/, bool *r_free)
{
  EnumPropertyItem *items;
  const EnumPropertyItem default_item = {
      FILE_SORT_DEFAULT,
      "DEFAULT",
      0,
      "Default",
      "Automatically determine sort method for files",
  };
  int totitem = 0;

  RNA_enum_item_add(&items, &totitem, &default_item);
  RNA_enum_items_add(&items, &totitem, rna_enum_fileselect_params_sort_items);
  RNA_enum_item_end(&items, &totitem);
  *r_free = true;

  return items;
}

void WM_operator_properties_filesel(wmOperatorType *ot,
                                    const int filter,
                                    const short type,
                                    const eFileSel_Action action,
                                    const eFileSel_Flag flag,
                                    const short display,
                                    const short sort)
{
  static const EnumPropertyItem file_display_items[] = {
      {FILE_DEFAULTDISPLAY,
       "DEFAULT",
       0,
       "Default",
       "Automatically determine display type for files"},
      {FILE_VERTICALDISPLAY,
       "LIST_VERTICAL",
       ICON_SHORTDISPLAY, /* Name of deprecated short list. */
       "Short List",
       "Display files as short list"},
      {FILE_HORIZONTALDISPLAY,
       "LIST_HORIZONTAL",
       ICON_LONGDISPLAY, /* Name of deprecated long list. */
       "Long List",
       "Display files as a detailed list"},
      {FILE_IMGDISPLAY, "THUMBNAIL", ICON_IMGDISPLAY, "Thumbnails", "Display files as thumbnails"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = ot->srna;
  if (flag & WM_FILESEL_FILEPATH) {
    srna.add_string("filepath", PROP_FILEPATH)
        .label("File Path")
        .description("Path to file")
        .maxlength(FILE_MAX)
        .skip_preset();
  }

  if (flag & WM_FILESEL_DIRECTORY) {
    srna.add_string("directory", PROP_DIRPATH)
        .label("Directory")
        .description("Directory of the file")
        .maxlength(FILE_MAX)
        .skip_preset();
  }

  if (flag & WM_FILESEL_FILENAME) {
    srna.add_string("filename", PROP_FILENAME)
        .label("File Name")
        .description("Name of the file")
        .maxlength(FILE_MAX)
        .skip_preset();
  }

  if (flag & WM_FILESEL_FILES) {
    srna.add_collection("files")
        .struct_type(RNA_OperatorFileListElement)
        .label("Files")
        .hidden()
        .skip_save()
        .skip_preset();
  }

  if ((flag & WM_FILESEL_SHOW_PROPS) == 0) {
    srna.add_bool("hide_props_region")
        .label("Hide Operator Properties")
        .description("Collapse the region displaying the operator settings")
        .default_value(true)
        .hidden()
        .skip_save();
  }

  /* NOTE: this is only used to check if we should highlight the filename area red when the
   * filepath is an existing file. */
  srna.add_bool("check_existing")
      .label("Check Existing")
      .description("Check and warn on overwriting existing files")
      .default_value(action == FILE_SAVE)
      .hidden()
      .skip_save();

  srna.add_bool("filter_blender")
      .label("Filter .blend files")
      .default_value((filter & FILE_TYPE_BLENDER) != 0)
      .hidden()
      .skip_save();
  srna.add_bool("filter_backup")
      .label("Filter backup .blend files")
      .default_value((filter & FILE_TYPE_BLENDER_BACKUP) != 0)
      .hidden()
      .skip_save();
  srna.add_bool("filter_image")
      .label("Filter image files")
      .default_value((filter & FILE_TYPE_IMAGE) != 0)
      .hidden()
      .skip_save();
  srna.add_bool("filter_movie")
      .label("Filter movie files")
      .default_value((filter & FILE_TYPE_MOVIE) != 0)
      .hidden()
      .skip_save();
  srna.add_bool("filter_python")
      .label("Filter Python files")
      .default_value((filter & FILE_TYPE_PYSCRIPT) != 0)
      .hidden()
      .skip_save();
  srna.add_bool("filter_font")
      .label("Filter font files")
      .default_value((filter & FILE_TYPE_FTFONT) != 0)
      .hidden()
      .skip_save();
  srna.add_bool("filter_sound")
      .label("Filter sound files")
      .default_value((filter & FILE_TYPE_SOUND) != 0)
      .hidden()
      .skip_save();
  srna.add_bool("filter_text")
      .label("Filter text files")
      .default_value((filter & FILE_TYPE_TEXT) != 0)
      .hidden()
      .skip_save();
  srna.add_bool("filter_archive")
      .label("Filter archive files")
      .default_value((filter & FILE_TYPE_ARCHIVE) != 0)
      .hidden()
      .skip_save();
  srna.add_bool("filter_btx")
      .label("Filter btx files")
      .default_value((filter & FILE_TYPE_BTX) != 0)
      .hidden()
      .skip_save();
  srna.add_bool("filter_alembic")
      .label("Filter Alembic files")
      .default_value((filter & FILE_TYPE_ALEMBIC) != 0)
      .hidden()
      .skip_save();
  srna.add_bool("filter_usd")
      .label("Filter USD files")
      .default_value((filter & FILE_TYPE_USD) != 0)
      .hidden()
      .skip_save();
  srna.add_bool("filter_obj")
      .label("Filter OBJ files")
      .default_value((filter & FILE_TYPE_OBJECT_IO) != 0)
      .hidden()
      .skip_save();
  srna.add_bool("filter_volume")
      .label("Filter OpenVDB volume files")
      .default_value((filter & FILE_TYPE_VOLUME) != 0)
      .hidden()
      .skip_save();
  srna.add_bool("filter_folder")
      .label("Filter folders")
      .default_value((filter & FILE_TYPE_FOLDER) != 0)
      .hidden()
      .skip_save();
  srna.add_bool("filter_blenlib")
      .label("Filter Blender IDs")
      .default_value((filter & FILE_TYPE_BLENDERLIB) != 0)
      .hidden()
      .skip_save();

  /* TODO: asset only filter? */

  srna.add_int("filemode")
      .label("File Browser Mode")
      .description(
          "The setting for the file browser mode to load a .blend file, a library or a special "
          "file")
      .default_value(type)
      .range(FILE_LOADLIB, FILE_SPECIAL)
      .hidden()
      .skip_save();

  if (flag & WM_FILESEL_RELPATH) {
    srna.add_bool("relative_path")
        .label("Relative Path")
        .description("Select the file relative to the blend file")
        .default_value(true);
  }

  if ((filter & FILE_TYPE_IMAGE) || (filter & FILE_TYPE_MOVIE)) {
    srna.add_bool("show_multiview").label("Enable Multi-View").hidden().skip_save();
    srna.add_bool("use_multiview").label("Use Multi-View").hidden().skip_save();
  }

  srna.add_enum("display_type")
      .label("Display Type")
      .items(file_display_items)
      .default_value(display)
      .hidden()
      .skip_save();

  srna.add_enum("sort_method")
      .label("File sorting mode")
      .items(rna_enum_dummy_NULL_items)
      .default_value(sort)
      .items_func(wm_operator_properties_filesel_sort_items_itemf)
      .hidden()
      .skip_save();
}

void WM_operator_properties_id_lookup_set_from_id(PointerRNA *ptr, const ID *id)
{
  PropertyRNA *prop_session_uid = RNA_struct_find_property(ptr, "session_uid");
  PropertyRNA *prop_name = RNA_struct_find_property(ptr, "name");

  if (prop_session_uid) {
    RNA_int_set(ptr, "session_uid", int(id->session_uid));
  }
  else if (prop_name) {
    RNA_string_set(ptr, "name", id->name + 2);
  }
  else {
    BLI_assert_unreachable();
  }
}

ID *WM_operator_properties_id_lookup_from_name_or_session_uid(Main *bmain,
                                                              PointerRNA *ptr,
                                                              const ID_Type type)
{
  PropertyRNA *prop_session_uid = RNA_struct_find_property(ptr, "session_uid");
  if (prop_session_uid && RNA_property_is_set(ptr, prop_session_uid)) {
    const uint32_t session_uid = uint32_t(RNA_property_int_get(ptr, prop_session_uid));
    return BKE_libblock_find_session_uid(bmain, type, session_uid);
  }

  PropertyRNA *prop_name = RNA_struct_find_property(ptr, "name");
  if (prop_name && RNA_property_is_set(ptr, prop_name)) {
    char name[MAX_ID_NAME - 2];
    RNA_property_string_get(ptr, prop_name, name);
    return BKE_libblock_find_name(bmain, type, name);
  }

  return nullptr;
}

bool WM_operator_properties_id_lookup_is_set(PointerRNA *ptr)
{
  return RNA_struct_property_is_set(ptr, "session_uid") || RNA_struct_property_is_set(ptr, "name");
}

void WM_operator_properties_id_lookup(wmOperatorType *ot, const bool add_name_prop)
{
  rna::StructBuilder srna = ot->srna;
  if (add_name_prop) {
    srna.add_string("name")
        .label("Name")
        .description("Name of the data-block to use by the operator")
        .maxlength(MAX_ID_NAME - 2)
        .hidden()
        .skip_save();
  }

  srna.add_int("session_uid")
      .label("Session UID")
      .description("Session UID of the data-block to use by the operator")
      .range(INT32_MIN, INT32_MAX)
      .hidden()
      .skip_save();
}

static void wm_operator_properties_select_action_ex(wmOperatorType *ot,
                                                    int default_action,
                                                    const EnumPropertyItem *select_actions,
                                                    bool hide_gui)
{
  PropertyRNA *prop;
  rna::StructBuilder srna = ot->srna;
  prop = srna.add_enum("action")
             .label("Action")
             .description("Selection action to execute")
             .items(select_actions)
             .default_value(default_action);

  if (hide_gui) {
    rna::PropertyBuilder(prop).hidden().skip_save();
  }
}

void WM_operator_properties_select_action(wmOperatorType *ot, int default_action, bool hide_gui)
{
  static const EnumPropertyItem select_actions[] = {
      {SEL_TOGGLE, "TOGGLE", 0, "Toggle", "Toggle selection for all elements"},
      {SEL_SELECT, "SELECT", 0, "Select", "Select all elements"},
      {SEL_DESELECT, "DESELECT", 0, "Deselect", "Deselect all elements"},
      {SEL_INVERT, "INVERT", 0, "Invert", "Invert selection of all elements"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  wm_operator_properties_select_action_ex(ot, default_action, select_actions, hide_gui);
}

void WM_operator_properties_select_action_simple(wmOperatorType *ot,
                                                 int default_action,
                                                 bool hide_gui)
{
  static const EnumPropertyItem select_actions[] = {
      {SEL_SELECT, "SELECT", 0, "Select", "Select all elements"},
      {SEL_DESELECT, "DESELECT", 0, "Deselect", "Deselect all elements"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  wm_operator_properties_select_action_ex(ot, default_action, select_actions, hide_gui);
}

void WM_operator_properties_select_random(wmOperatorType *ot)
{
  rna::StructBuilder srna = ot->srna;
  srna.add_float("ratio", PROP_FACTOR)
      .label("Ratio")
      .description("Portion of items to select randomly")
      .default_value(0.5f)
      .range(0.0f, 1.0f)
      .step(1);
  srna.add_int("seed")
      .label("Random Seed")
      .description("Seed for the random number generator")
      .range(0, INT_MAX)
      .soft_range(0, 255);

  WM_operator_properties_select_action_simple(ot, SEL_SELECT, false);
}

int WM_operator_properties_select_random_seed_increment_get(wmOperator *op)
{
  PropertyRNA *prop = RNA_struct_find_property(op->ptr, "seed");
  int value = RNA_property_int_get(op->ptr, prop);

  if (op->flag & OP_IS_INVOKE) {
    if (!RNA_property_is_set(op->ptr, prop)) {
      value += 1;
      RNA_property_int_set(op->ptr, prop, value);
    }
  }
  return value;
}

void WM_operator_properties_select_all(wmOperatorType *ot)
{
  WM_operator_properties_select_action(ot, SEL_TOGGLE, true);
}

void WM_operator_properties_border(wmOperatorType *ot)
{
  rna::StructBuilder srna = ot->srna;
  srna.add_int("xmin").label("X Min").range(INT_MIN, INT_MAX).hidden().skip_save();
  srna.add_int("xmax").label("X Max").range(INT_MIN, INT_MAX).hidden().skip_save();
  srna.add_int("ymin").label("Y Min").range(INT_MIN, INT_MAX).hidden().skip_save();
  srna.add_int("ymax").label("Y Max").range(INT_MIN, INT_MAX).hidden().skip_save();

  srna.add_bool("wait_for_input").label("Wait for Input").default_value(true).hidden().skip_save();
}

void WM_operator_properties_border_to_rcti(wmOperator *op, rcti *r_rect)
{
  r_rect->xmin = RNA_int_get(op->ptr, "xmin");
  r_rect->ymin = RNA_int_get(op->ptr, "ymin");
  r_rect->xmax = RNA_int_get(op->ptr, "xmax");
  r_rect->ymax = RNA_int_get(op->ptr, "ymax");
}

void WM_operator_properties_border_to_rctf(wmOperator *op, rctf *r_rect)
{
  rcti rect_i;
  WM_operator_properties_border_to_rcti(op, &rect_i);
  BLI_rctf_rcti_copy(r_rect, &rect_i);
}

Bounds<int2> WM_operator_properties_border_to_bounds(wmOperator *op)
{
  return Bounds<int2>({RNA_int_get(op->ptr, "xmin"), RNA_int_get(op->ptr, "ymin")},
                      {RNA_int_get(op->ptr, "xmax"), RNA_int_get(op->ptr, "ymax")});
}

void WM_operator_properties_gesture_box_ex(wmOperatorType *ot, bool deselect, bool extend)
{
  WM_operator_properties_border(ot);

  rna::StructBuilder srna = ot->srna;
  if (deselect) {
    srna.add_bool("deselect")
        .label("Deselect")
        .description("Deselect rather than select items")
        .skip_save();
  }
  if (extend) {
    srna.add_bool("extend")
        .label("Extend")
        .description("Extend selection instead of deselecting everything first")
        .default_value(true)
        .skip_save();
  }
}

void WM_operator_properties_use_cursor_init(wmOperatorType *ot)
{
  rna::StructBuilder srna = ot->srna;
  srna.add_bool("use_cursor_init")
      .label("Use Mouse Position")
      .description("Allow the initial mouse position to be used")
      .default_value(true)
      .hidden()
      .skip_save();
}

void WM_operator_properties_gesture_box_select(wmOperatorType *ot)
{
  WM_operator_properties_gesture_box_ex(ot, true, true);
}
void WM_operator_properties_gesture_box(wmOperatorType *ot)
{
  WM_operator_properties_gesture_box_ex(ot, false, false);
}

void WM_operator_properties_select_operation(wmOperatorType *ot)
{
  static const EnumPropertyItem select_mode_items[] = {
      {SEL_OP_SET, "SET", ICON_SELECT_SET, "Set", "Set a new selection"},
      {SEL_OP_ADD, "ADD", ICON_SELECT_EXTEND, "Extend", "Extend existing selection"},
      {SEL_OP_SUB, "SUB", ICON_SELECT_SUBTRACT, "Subtract", "Subtract existing selection"},
      {SEL_OP_XOR, "XOR", ICON_SELECT_DIFFERENCE, "Difference", "Invert existing selection"},
      {SEL_OP_AND, "AND", ICON_SELECT_INTERSECT, "Intersect", "Intersect existing selection"},
      {0, nullptr, 0, nullptr, nullptr},
  };
  rna::StructBuilder srna = ot->srna;
  srna.add_enum("mode")
      .label("Mode")
      .items(select_mode_items)
      .default_value(SEL_OP_SET)
      .skip_save();
}

void WM_operator_properties_select_operation_simple(wmOperatorType *ot)
{
  static const EnumPropertyItem select_mode_items[] = {
      {SEL_OP_SET, "SET", ICON_SELECT_SET, "Set", "Set a new selection"},
      {SEL_OP_ADD, "ADD", ICON_SELECT_EXTEND, "Extend", "Extend existing selection"},
      {SEL_OP_SUB, "SUB", ICON_SELECT_SUBTRACT, "Subtract", "Subtract existing selection"},
      {0, nullptr, 0, nullptr, nullptr},
  };
  rna::StructBuilder srna = ot->srna;
  srna.add_enum("mode")
      .label("Mode")
      .items(select_mode_items)
      .default_value(SEL_OP_SET)
      .skip_save();
}

void WM_operator_properties_select_walk_direction(wmOperatorType *ot)
{
  static const EnumPropertyItem direction_items[] = {
      {UI_SELECT_WALK_UP, "UP", 0, "Previous", ""},
      {UI_SELECT_WALK_DOWN, "DOWN", 0, "Next", ""},
      {UI_SELECT_WALK_LEFT, "LEFT", 0, "Left", ""},
      {UI_SELECT_WALK_RIGHT, "RIGHT", 0, "Right", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };
  rna::StructBuilder srna = ot->srna;
  srna.add_enum("direction")
      .label("Walk Direction")
      .description("Select/Deselect element in this direction")
      .items(direction_items)
      .skip_save();
}

void WM_operator_properties_generic_select(wmOperatorType *ot)
{
  /* On the initial mouse press, this is set by #WM_generic_select_modal() to let the select
   * operator exec callback know that it should not __yet__ deselect other items when clicking on
   * an already selected one. Instead should make sure the operator executes modal then (see
   * #WM_generic_select_modal()), so that the exec callback can be called a second time on the
   * mouse release event to do this part. */
  rna::StructBuilder srna = ot->srna;
  srna.add_bool("wait_to_deselect_others").label("Wait to Deselect Others").hidden().skip_save();

  /* Force the selection to act on mouse click, not press.
   * Necessary for some cases, but isn't used much. */
  srna.add_bool("use_select_on_click")
      .label("Act on Click")
      .description(
          "Instead of selecting on mouse press, wait to see if there's drag event. "
          "Otherwise select on mouse release")
      .hidden()
      .skip_save();

  srna.add_int("mouse_x").label("Mouse X").range(INT_MIN, INT_MAX);
  srna.add_int("mouse_y").label("Mouse Y").range(INT_MIN, INT_MAX);
}

void WM_operator_properties_gesture_box_zoom(wmOperatorType *ot)
{
  WM_operator_properties_border(ot);

  rna::StructBuilder srna = ot->srna;
  srna.add_bool("zoom_out").label("Zoom Out").hidden().skip_save();
}

void WM_operator_properties_gesture_lasso(wmOperatorType *ot)
{
  rna::StructBuilder srna = ot->srna;
  srna.add_collection("path")
      .struct_type(RNA_OperatorMousePath)
      .label("Path")
      .hidden()
      .skip_save();
  srna.add_bool("use_smooth_stroke")
      .label("Stabilize Stroke")
      .description("Selection lags behind mouse and follows a smoother path");
  srna.add_float("smooth_stroke_factor")
      .label("Smooth Stroke Factor")
      .description("Higher values give a smoother stroke")
      .default_value(0.75f)
      .range(0.5f, 0.99f)
      .step(1);
  srna.add_int("smooth_stroke_radius")
      .label("Smooth Stroke Radius")
      .description("Minimum distance from last point before selection continues")
      .default_value(35)
      .range(10, 200)
      .subtype(PROP_PIXEL);
}

void WM_operator_properties_gesture_polyline(wmOperatorType *ot)
{
  rna::StructBuilder srna = ot->srna;
  srna.add_collection("path")
      .struct_type(RNA_OperatorMousePath)
      .label("Path")
      .hidden()
      .skip_save();
}

void WM_operator_properties_gesture_straightline(wmOperatorType *ot, int cursor)
{
  rna::StructBuilder srna = ot->srna;
  srna.add_int("xstart").label("X Start").range(INT_MIN, INT_MAX).hidden().skip_save();
  srna.add_int("xend").label("X End").range(INT_MIN, INT_MAX).hidden().skip_save();
  srna.add_int("ystart").label("Y Start").range(INT_MIN, INT_MAX).hidden().skip_save();
  srna.add_int("yend").label("Y End").range(INT_MIN, INT_MAX).hidden().skip_save();
  srna.add_bool("flip").label("Flip").hidden().skip_save();

  if (cursor) {
    srna.add_int("cursor")
        .label("Cursor")
        .description("Mouse cursor style to use during the modal operator")
        .default_value(cursor)
        .range(0, INT_MAX)
        .hidden();
  }
}

void WM_operator_properties_gesture_circle(wmOperatorType *ot)
{
  const int radius_default = 25;

  rna::StructBuilder srna = ot->srna;
  srna.add_int("x").label("X").range(INT_MIN, INT_MAX).hidden().skip_save();
  srna.add_int("y").label("Y").range(INT_MIN, INT_MAX).hidden().skip_save();
  srna.add_int("radius").label("Radius").default_value(radius_default).range(1, INT_MAX);

  srna.add_bool("wait_for_input").label("Wait for Input").default_value(true).hidden().skip_save();
}

void WM_operator_properties_mouse_select(wmOperatorType *ot)
{
  rna::StructBuilder srna = ot->srna;
  srna.add_bool("extend")
      .label("Extend")
      .description("Extend selection instead of deselecting everything first")
      .skip_save();
  srna.add_bool("deselect").label("Deselect").description("Remove from selection").skip_save();
  srna.add_bool("toggle")
      .label("Toggle Selection")
      .description("Toggle the selection")
      .skip_save();

  srna.add_bool("deselect_all")
      .label("Deselect On Nothing")
      .description("Deselect all when nothing under the cursor")
      .skip_save();

  /* TODO: currently only used for the 3D viewport. */
  srna.add_bool("select_passthrough")
      .label("Only Select Unselected")
      .description("Ignore the select action when the element is already selected")
      .skip_save();
}

void WM_operator_properties_checker_interval(wmOperatorType *ot, bool nth_can_disable)
{
  const int nth_default = nth_can_disable ? 0 : 1;
  const int nth_min = min_ii(nth_default, 1);
  rna::StructBuilder srna = ot->srna;
  srna.add_int("skip")
      .label("Deselected")
      .description("Number of deselected elements in the repetitive sequence")
      .default_value(nth_default)
      .range(nth_min, INT_MAX)
      .soft_range(nth_min, 100);
  srna.add_int("nth")
      .label("Selected")
      .description("Number of selected elements in the repetitive sequence")
      .default_value(1)
      .range(1, INT_MAX)
      .soft_range(1, 100);
  srna.add_int("offset")
      .label("Offset")
      .description("Offset from the starting point")
      .range(INT_MIN, INT_MAX)
      .soft_range(-100, 100);
}

void WM_operator_properties_checker_interval_from_op(wmOperator *op,
                                                     CheckerIntervalParams *op_params)
{
  const int nth = RNA_int_get(op->ptr, "nth");
  const int skip = RNA_int_get(op->ptr, "skip");
  int offset = RNA_int_get(op->ptr, "offset");

  op_params->nth = nth;
  op_params->skip = skip;

  /* So input of offset zero ends up being (nth - 1). */
  op_params->offset = mod_i(offset, nth + skip);
}

bool WM_operator_properties_checker_interval_test(const CheckerIntervalParams *op_params,
                                                  int depth)
{
  return ((op_params->skip == 0) ||
          ((op_params->offset + depth) % (op_params->skip + op_params->nth) >= op_params->skip));
}

}  // namespace blender
