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

#include "DNA_screen_types.h"

#include "UI_interface.hh"
#include "UI_interface_c.hh"
#include "UI_interface_layout.hh"
#include "UI_resources.hh"

#include "rna_internal.hh"

#define DEF_ICON(name) {ICON_##name, (#name), 0, (#name), ""},
#define DEF_ICON_VECTOR(name) {ICON_##name, (#name), 0, (#name), ""},
#define DEF_ICON_COLOR(name) {ICON_##name, (#name), 0, (#name), ""},
#define DEF_ICON_BLANK(name)

namespace blender {

const EnumPropertyItem rna_enum_icon_items[] = {
#include "UI_icons.hh"

    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem popup_draw_direction_items[] = {
    {int(ui::PopupAttachDirection::Vertical),
     "VERTICAL",
     0,
     "Vertical",
     "Draw popup panel above or below the button"},
    {int(ui::PopupAttachDirection::Horizontal),
     "HORIZONTAL",
     0,
     "Horizontal",
     "Draw popup panel to the side of the button"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem recent_files_filter_items[] = {
    {int(ui::RecentFilesFilter::All), "ALL", 0, "All", "All recent files"},
    {int(ui::RecentFilesFilter::Project),
     "PROJECT",
     0,
     "Project",
     "Recent files in the active project"},
    {int(ui::RecentFilesFilter::Other),
     "OTHER",
     0,
     "Other",
     "Recent files not in the active project"},
    {0, nullptr, 0, nullptr, nullptr},
};
}  // namespace blender

enum class TextAlignAnchor : int {
  Left = 0,
  Right = 1,
};

#ifdef RNA_RUNTIME

#  include "BLT_translation.hh"

#  include "DNA_asset_types.h"

#  include "BKE_report.hh"

#  include "ED_asset_filter.hh"
#  include "ED_geometry.hh"
#  include "ED_node.hh"
#  include "ED_object.hh"

#  include "WM_api.hh"

namespace blender {

using ui::Layout;

std::optional<StringRefNull> rna_translate_ui_text(
    const char *text, const char *text_ctxt, StructRNA *type, PropertyRNA *prop, bool translate)
{
  if (!text) {
    return std::nullopt;
  }
  /* Also return text if UI labels translation is disabled. */
  if (!text[0] || !translate || !BLT_translate_iface()) {
    return text;
  }

  /* If a text_ctxt is specified, use it! */
  if (text_ctxt && text_ctxt[0]) {
    return BLT_pgettext(text_ctxt, text);
  }

  /* Else, if an RNA type or property is specified, use its context. */
#  if 0
  /* XXX Disabled for now. Unfortunately, their is absolutely no way from py code to get the RNA
   *     struct corresponding to the 'data' (in functions like prop() & co),
   *     as this is pure runtime data. Hence, messages extraction script can't determine the
   *     correct context it should use for such 'text' messages...
   *     So for now, one have to explicitly specify the 'text_ctxt' when using prop() etc.
   *     functions, if default context is not suitable.
   */
  if (prop) {
    return BLT_pgettext(RNA_property_translation_context(prop), text);
  }
#  else
  (void)prop;
#  endif
  if (type) {
    return BLT_pgettext(RNA_struct_translation_context(type), text);
  }

  /* Else, default context! */
  return BLT_pgettext(BLT_I18NCONTEXT_DEFAULT, text);
}

static void rna_uiItemTextBox(Layout *layout,
                              bContext *C,
                              PointerRNA *ptr,
                              const char *propname,
                              const char *name,
                              const char *text_ctxt,
                              bool translate,
                              const int initial_visible_lines,
                              const char *placeholder)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);

  if (!prop) {
    RNA_warning_bare("UILayout.textbox(): property not found: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }

  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, prop, translate);

  std::optional<StringRefNull> placeholder_opt = std::nullopt;
  if (placeholder) {
    placeholder_opt = rna_translate_ui_text(placeholder, text_ctxt, nullptr, prop, translate);
  }
  layout->textbox(C, ptr, propname, text, placeholder_opt, initial_visible_lines);
}

static void rna_uiItemTextBoxWithState(Layout *layout,
                                       PointerRNA *ptr,
                                       const char *propname,
                                       const char *name,
                                       const char *text_ctxt,
                                       bool translate,
                                       PointerRNA *state_ptr,
                                       const char *placeholder)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);

  if (!prop) {
    RNA_warning_bare("UILayout.textbox_with_state(): property not found: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }

  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, prop, translate);

  std::optional<StringRefNull> placeholder_opt = std::nullopt;

  if (placeholder) {
    placeholder_opt = rna_translate_ui_text(placeholder, text_ctxt, nullptr, prop, translate);
  }

  layout->textbox_with_state(
      ptr, propname, state_ptr->data_as<TextboxState>(), text, placeholder_opt);
}

static void rna_uiItemR(Layout *layout,
                        PointerRNA *ptr,
                        const char *propname,
                        const char *name,
                        const char *text_ctxt,
                        bool translate,
                        int icon,
                        const char *placeholder,
                        bool expand,
                        bool slider,
                        int toggle,
                        bool icon_only,
                        bool event,
                        bool full_event,
                        bool emboss,
                        int index,
                        int icon_value,
                        bool invert_checkbox,
                        int align)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);
  ui::eUI_Item_Flag flag = UI_ITEM_NONE;

  if (!prop) {
    RNA_warning_bare(
        "UILayout.prop(): property not found: %s.%s", RNA_struct_identifier(ptr->type), propname);
    return;
  }

  if (icon_value && !icon) {
    icon = icon_value;
  }

  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, prop, translate);
  std::optional<StringRefNull> placeholder_str = rna_translate_ui_text(
      placeholder, text_ctxt, nullptr, prop, translate);

  if (slider) {
    flag |= ui::ITEM_R_SLIDER;
  }
  if (expand) {
    flag |= ui::ITEM_R_EXPAND;
  }

  if (toggle == 1) {
    flag |= ui::ITEM_R_TOGGLE;
  }
  else if (toggle == 0) {
    flag |= ui::ITEM_R_ICON_NEVER;
  }

  if (icon_only) {
    flag |= ui::ITEM_R_ICON_ONLY;
  }
  if (event) {
    flag |= ui::ITEM_R_EVENT;
  }
  if (full_event) {
    flag |= ui::ITEM_R_FULL_EVENT;
  }
  if (emboss == false) {
    flag |= ui::ITEM_R_NO_BG;
  }
  if (invert_checkbox) {
    flag |= ui::ITEM_R_CHECKBOX_INVERT;
  }
  if (align == int(TextAlignAnchor::Right)) {
    flag |= ui::ITEM_R_TEXT_RIGHT;
  }

  layout->prop(ptr, prop, index, 0, flag, text, icon, placeholder_str);
}

static void rna_uiItemR_with_popover(Layout *layout,
                                     PointerRNA *ptr,
                                     const char *propname,
                                     const char *name,
                                     const char *text_ctxt,
                                     bool translate,
                                     int icon,
                                     bool icon_only,
                                     const char *panel_type)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);

  if (!prop) {
    RNA_warning_bare("UILayout.prop_with_popover(): property not found: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }
  if ((RNA_property_type(prop) != PROP_ENUM) &&
      !ELEM(RNA_property_subtype(prop), PROP_COLOR, PROP_COLOR_GAMMA))
  {
    RNA_warning_bare("UILayout.prop_with_popover(): property is not an enum or color: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }
  ui::eUI_Item_Flag flag = UI_ITEM_NONE;
  if (icon_only) {
    flag |= ui::ITEM_R_ICON_ONLY;
  }

  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, prop, translate);
  layout->prop_with_popover(ptr, prop, -1, 0, flag, text, icon, panel_type);
}

static void rna_uiItemR_with_menu(Layout *layout,
                                  PointerRNA *ptr,
                                  const char *propname,
                                  const char *name,
                                  const char *text_ctxt,
                                  bool translate,
                                  int icon,
                                  bool icon_only,
                                  const char *menu_type)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);

  if (!prop) {
    RNA_warning_bare("UILayout.prop_with_menu(): property not found: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }
  if (RNA_property_type(prop) != PROP_ENUM) {
    RNA_warning_bare("UILayout.prop_with_menu(): property is not an enum: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }
  ui::eUI_Item_Flag flag = UI_ITEM_NONE;
  if (icon_only) {
    flag |= ui::ITEM_R_ICON_ONLY;
  }

  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, prop, translate);
  layout->prop_with_menu(ptr, prop, -1, 0, flag, text, icon, menu_type);
}

static void rna_uiItemMenuEnumR(Layout *layout,
                                PointerRNA *ptr,
                                const char *propname,
                                const char *name,
                                const char *text_ctxt,
                                bool translate,
                                int icon)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);

  if (!prop) {
    RNA_warning_bare("UILayout.prop_menu_enum(): property not found: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }

  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, prop, translate);
  layout->prop_menu_enum(ptr, prop, text, icon);
}

static void rna_uiItemTabsEnumR(Layout *layout,
                                bContext *C,
                                PointerRNA *ptr,
                                const char *propname,
                                PointerRNA *ptr_highlight,
                                const char *propname_highlight,
                                bool icon_only,
                                int expand_as)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);

  if (!prop) {
    RNA_warning_bare("UILayout.prop_tabs_enum(): property not found: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }
  if (RNA_property_type(prop) != PROP_ENUM) {
    RNA_warning_bare("UILayout.prop_tabs_enum(): property is not an enum: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }

  /* Get the highlight property used to gray out some of the tabs. */
  PropertyRNA *prop_highlight = nullptr;
  if (*ptr_highlight) {
    prop_highlight = RNA_struct_find_property(ptr_highlight, propname_highlight);
    if (!prop_highlight) {
      RNA_warning_bare("UILayout.prop_tabs_enum(): property not found: %s.%s",
                       RNA_struct_identifier(ptr_highlight->type),
                       propname_highlight);
      return;
    }
    if (RNA_property_type(prop_highlight) != PROP_BOOLEAN) {
      RNA_warning_bare("UILayout.prop_tabs_enum(): property is not a boolean: %s.%s",
                       RNA_struct_identifier(ptr_highlight->type),
                       propname_highlight);
      return;
    }
    if (!RNA_property_array_check(prop_highlight)) {
      RNA_warning_bare("UILayout.prop_tabs_enum(): property is not an array: %s.%s",
                       RNA_struct_identifier(ptr_highlight->type),
                       propname_highlight);
      return;
    }
  }

  layout->prop_tabs_enum(
      C, ptr, prop, ptr_highlight, prop_highlight, icon_only, ui::EnumTabExpand(expand_as));
}

static void rna_uiItemEnumR_string(Layout *layout,
                                   PointerRNA *ptr,
                                   const char *propname,
                                   const char *value,
                                   const char *name,
                                   const char *text_ctxt,
                                   bool translate,
                                   int icon)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);

  if (!prop) {
    RNA_warning_bare("UILayout.prop_enum(): property not found: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }

  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, prop, translate);

  layout->prop_enum(ptr, prop, value, text, icon);
}

static void rna_uiItemsEnumR(Layout *layout, PointerRNA *ptr, const char *propname)
{
  layout->props_enum(ptr, propname);
}

static void rna_uiItemPointerR(Layout *layout,
                               PointerRNA *ptr,
                               const char *propname,
                               PointerRNA *searchptr,
                               const char *searchpropname,
                               const char *name,
                               const char *text_ctxt,
                               bool translate,
                               int icon,
                               const bool results_are_suggestions,
                               const char *item_searchpropname)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);
  if (!prop) {
    RNA_warning_bare("UILayout.prop_search(): property not found: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }
  PropertyRNA *searchprop = RNA_struct_find_property(searchptr, searchpropname);
  if (!searchprop) {
    RNA_warning_bare("UILayout.prop_search(): property not found: %s.%s",
                     RNA_struct_identifier(searchptr->type),
                     searchpropname);
    return;
  }

  PropertyRNA *item_searchprop = nullptr;
  if (item_searchpropname && item_searchpropname[0]) {
    StructRNA *collection_item_type = RNA_property_pointer_type(searchptr, searchprop);
    item_searchprop = RNA_struct_type_find_property(collection_item_type, item_searchpropname);
    if (!item_searchprop) {
      RNA_warning_bare("UILayout.prop_search(): Collection items search property not found: %s.%s",
                       RNA_struct_identifier(collection_item_type),
                       item_searchpropname);
    }
  }

  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, prop, translate);

  layout->prop_search(
      ptr, prop, searchptr, searchprop, item_searchprop, text, icon, results_are_suggestions);
}

void rna_uiLayoutDecorator(Layout *layout, PointerRNA *ptr, const char *propname, int index)
{
  layout->decorator(ptr, propname, index);
}

static PointerRNA rna_uiItemO(Layout *layout,
                              const char *opname,
                              const char *name,
                              const char *text_ctxt,
                              bool translate,
                              int icon,
                              bool emboss,
                              bool depress,
                              int icon_value,
                              const float search_weight)
{
  wmOperatorType *ot;

  ot = WM_operatortype_find(opname, false); /* print error next */
  if (!ot || !ot->srna) {
    RNA_warning_bare(
        "UILayout.operator(): %s '%s'", ot ? "operator missing srna" : "unknown operator", opname);
    return {};
  }

  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, ot->srna, nullptr, translate);

  if (icon_value && !icon) {
    icon = icon_value;
  }
  ui::eUI_Item_Flag flag = UI_ITEM_NONE;
  if (emboss == false) {
    flag |= ui::ITEM_R_NO_BG;
  }
  if (depress) {
    flag |= ui::ITEM_O_DEPRESS;
  }

  const float prev_weight = layout->search_weight();
  layout->search_weight_set(search_weight);

  PointerRNA opptr = layout->op(ot, text, icon, layout->operator_context(), flag);

  layout->search_weight_set(prev_weight);
  return opptr;
}

static PointerRNA rna_uiItemOMenuHold(Layout *layout,
                                      const char *opname,
                                      const char *name,
                                      const char *text_ctxt,
                                      bool translate,
                                      int icon,
                                      bool emboss,
                                      bool depress,
                                      int icon_value,
                                      const char *menu)
{
  wmOperatorType *ot = WM_operatortype_find(opname, false); /* print error next */
  if (!ot || !ot->srna) {
    RNA_warning_bare("UILayout.operator_menu_hold(): %s '%s'",
                     ot ? "operator missing srna" : "unknown operator",
                     opname);
    return {};
  }

  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, ot->srna, nullptr, translate);
  if (icon_value && !icon) {
    icon = icon_value;
  }
  ui::eUI_Item_Flag flag = UI_ITEM_NONE;
  if (emboss == false) {
    flag |= ui::ITEM_R_NO_BG;
  }
  if (depress) {
    flag |= ui::ITEM_O_DEPRESS;
  }

  return layout->op_menu_hold(ot, text, icon, layout->operator_context(), flag, menu);
}

static void rna_uiItemsEnumO(Layout *layout,
                             const char *opname,
                             const char *propname,
                             const bool icon_only)
{
  ui::eUI_Item_Flag flag = icon_only ? ui::ITEM_R_ICON_ONLY : UI_ITEM_NONE;
  layout->op_enum(opname, propname, nullptr, layout->operator_context(), flag);
}

static PointerRNA rna_uiItemMenuEnumO(Layout *layout,
                                      bContext *C,
                                      const char *opname,
                                      const char *propname,
                                      const char *name,
                                      const char *text_ctxt,
                                      bool translate,
                                      int icon)
{
  wmOperatorType *ot = WM_operatortype_find(opname, false); /* print error next */

  if (!ot || !ot->srna) {
    RNA_warning_bare("UILayout.operator_menu_enum(): %s '%s'",
                     ot ? "operator missing srna" : "unknown operator",
                     opname);
    return {};
  }

  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, ot->srna, nullptr, translate);

  return layout->op_menu_enum(C, ot, propname, text, icon);
}

static void rna_uiItemL(Layout *layout,
                        const char *name,
                        const char *text_ctxt,
                        bool translate,
                        int icon,
                        int icon_value)
{
  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, nullptr, translate);

  if (icon_value && !icon) {
    icon = icon_value;
  }

  layout->label(text.value_or(""), icon);
}

static void rna_layout_label_multiline(Layout *layout,
                                       const char *name,
                                       const char *text_ctxt,
                                       bool translate,
                                       int icon,
                                       int icon_value,
                                       int alignment,
                                       int max_lines)
{
  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, nullptr, translate);
  if (icon_value && !icon) {
    icon = icon_value;
  }
  layout->label_multiline(text.value_or(""), icon, ui::FontStyleAlign(alignment), max_lines);
}

static void rna_layout_label_markdown(Layout *layout,
                                      const char *name,
                                      const char *text_ctxt,
                                      bool translate)
{
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, nullptr, translate);
  layout->label_markdown(text.value_or(""));
}

static void rna_layout_link(Layout *layout,
                            const char *url,
                            const char *name,
                            const char *text_ctxt,
                            bool translate,
                            int icon,
                            int icon_value)
{
  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, nullptr, translate);

  if (icon_value && !icon) {
    icon = icon_value;
  }

  layout->link(url, text.value_or(""), icon);
}

static void rna_uiItemM(Layout *layout,
                        const char *menuname,
                        const char *name,
                        const char *text_ctxt,
                        bool translate,
                        int icon,
                        int icon_value)
{
  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, nullptr, translate);

  if (icon_value && !icon) {
    icon = icon_value;
  }

  layout->menu(menuname, text, icon);
}

static void rna_uiItemM_contents(Layout *layout, const char *menuname)
{
  layout->menu_contents(menuname);
}

static void rna_uiItemPopoverPanel(Layout *layout,
                                   bContext *C,
                                   const char *panel_type,
                                   const char *name,
                                   const char *text_ctxt,
                                   bool translate,
                                   int icon,
                                   int icon_value,
                                   int direction = int(ui::PopupAttachDirection::Vertical))
{
  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, nullptr, translate);

  if (icon_value && !icon) {
    icon = icon_value;
  }

  layout->popover(C, panel_type, text, icon, ui::PopupAttachDirection(direction));
}

static void rna_uiItemPopoverPanelFromGroup(Layout *layout,
                                            bContext *C,
                                            int space_id,
                                            int region_id,
                                            const char *context,
                                            const char *category)
{
  layout->popover_group(C, space_id, region_id, context, category);
}

static void rna_uiItemProgress(Layout *layout,
                               const char *text,
                               const char *text_ctxt,
                               bool translate,
                               float factor,
                               int progress_type)
{
  if (translate && BLT_translate_iface()) {
    text = BLT_pgettext((text_ctxt && text_ctxt[0]) ? text_ctxt : BLT_I18NCONTEXT_DEFAULT, text);
  }

  layout->progress_indicator(text, factor, ui::ButProgressType(progress_type));
}

static void rna_uiItemSeparator(Layout *layout, float factor, int type)
{
  layout->separator(factor, ui::LayoutSeparatorType(type));
}

static void rna_uiLayoutContextPointerSet(Layout *layout, const char *name, PointerRNA *ptr)
{
  layout->context_ptr_set(name, ptr);
}

static void rna_uiLayoutContextStringSet(Layout *layout, const char *name, const char *value)
{
  layout->context_string_set(name, value);
}

static void rna_uiLayoutSeparatorSpacer(Layout *layout)
{
  layout->separator_spacer();
}

static void rna_uiTemplateID(Layout *layout,
                             bContext *C,
                             PointerRNA *ptr,
                             const char *propname,
                             const char *newop,
                             const char *openop,
                             const char *unlinkop,
                             int filter,
                             const bool live_icon,
                             const char *name,
                             const char *text_ctxt,
                             bool translate)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);

  if (!prop) {
    RNA_warning_bare("UILayout.template_ID(): property not found: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }

  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, prop, translate);

  template_id(layout, C, ptr, propname, newop, openop, unlinkop, filter, live_icon, text);
}

static void rna_ui_template_ID_session_uid(
    Layout *layout, bContext *C, PointerRNA *ptr, const char *propname, int idcode)
{
  template_ID_session_uid(*layout, C, ptr, propname, idcode);
}

static void rna_uiTemplateAnyID(Layout *layout,
                                PointerRNA *ptr,
                                const char *propname,
                                const char *proptypename,
                                const char *name,
                                const char *text_ctxt,
                                bool translate)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);

  if (!prop) {
    RNA_warning_bare("UILayout.template_any_ID(): property not found: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }

  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, prop, translate);

  /* XXX This will search property again :( */
  template_any_id(layout, ptr, propname, proptypename, text);
}

static void rna_uiTemplateAction(Layout *layout,
                                 bContext *C,
                                 ID *id,
                                 const char *newop,
                                 const char *unlinkop,
                                 const char *name,
                                 const char *text_ctxt,
                                 const bool translate)
{
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, nullptr, translate);
  template_action(layout, C, id, newop, unlinkop, text);
}

static void rna_uiTemplateSearch(Layout *layout,
                                 const bContext *C,
                                 PointerRNA *ptr,
                                 const char *propname,
                                 PointerRNA *searchptr,
                                 const char *searchpropname,
                                 const char *newop,
                                 const char *unlinkop,
                                 const char *name,
                                 const char *text_ctxt,
                                 bool translate)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);

  if (!prop) {
    RNA_warning_bare("UILayout.template_search(): property not found: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }

  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, prop, translate);

  template_search(layout, C, ptr, propname, searchptr, searchpropname, newop, unlinkop, text);
}

static void rna_uiTemplateSearchPreview(Layout *layout,
                                        bContext *C,
                                        PointerRNA *ptr,
                                        const char *propname,
                                        PointerRNA *searchptr,
                                        const char *searchpropname,
                                        const char *newop,
                                        const char *unlinkop,
                                        const char *name,
                                        const char *text_ctxt,
                                        bool translate,
                                        const int rows,
                                        const int cols)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);

  if (!prop) {
    RNA_warning_bare("UILayout.template_search_preview(): property not found: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }

  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, prop, translate);

  template_search_preview(
      layout, C, ptr, propname, searchptr, searchpropname, newop, unlinkop, rows, cols, text);
}

static void rna_uiTemplateFilePath(Layout *layout,
                                   const bContext *C,
                                   PointerRNA *ptr,
                                   const char *propname,
                                   const char *pathselect_op,
                                   const char *filter_glob,
                                   const char *text,
                                   const char *text_ctxt,
                                   bool translate,
                                   const char *placeholder,
                                   const bool split_name)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);

  if (!prop) {
    RNA_warning_bare("UILayout.template_filepath(): property not found: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }

  /* Get translated name (label). */
  std::optional<StringRefNull> text_final = rna_translate_ui_text(
      text, text_ctxt, nullptr, prop, translate);
  std::optional<StringRefNull> placeholder_final = std::nullopt;
  if (placeholder) {
    placeholder_final = rna_translate_ui_text(placeholder, text_ctxt, nullptr, prop, translate);
  }

  template_filepath(layout,
                    C,
                    ptr,
                    propname,
                    pathselect_op,
                    filter_glob,
                    text_final,
                    placeholder_final,
                    split_name);
}

void rna_template_list(Layout *layout,
                       bContext *C,
                       const char *listtype_name,
                       const char *list_id,
                       PointerRNA *dataptr,
                       const char *propname,
                       PointerRNA *active_dataptr,
                       const char *active_propname,
                       const char *item_dyntip_propname,
                       const int rows,
                       const int maxrows,
                       const int layout_type,
                       const int /*columns*/,
                       const bool sort_reverse,
                       const bool sort_lock)
{
  ui::TemplateListFlags flags = ui::TEMPLATE_LIST_FLAG_NONE;
  if (sort_reverse) {
    flags |= ui::TEMPLATE_LIST_SORT_REVERSE;
  }
  if (sort_lock) {
    flags |= ui::TEMPLATE_LIST_SORT_LOCK;
  }

  ui::template_uilist(layout,
                      C,
                      listtype_name,
                      list_id,
                      dataptr,
                      propname,
                      active_dataptr,
                      active_propname,
                      item_dyntip_propname,
                      rows,
                      maxrows,
                      layout_type,
                      flags);
}

static void rna_template_cache_file(Layout *layout,
                                    bContext *C,
                                    PointerRNA *ptr,
                                    const char *propname)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);

  if (!prop) {
    RNA_warning_bare("UILayout.template_cache_file(): property not found: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }

  ui::template_cache_file(layout, C, ptr, propname);
}

static void rna_template_cache_file_velocity(Layout *layout, PointerRNA *ptr, const char *propname)
{
  PointerRNA fileptr;
  if (!ui::template_cache_file_pointer(ptr, propname, &fileptr)) {
    return;
  }

  ui::template_cache_file_velocity(layout, &fileptr);
}

static void rna_template_cache_file_time_settings(Layout *layout,
                                                  PointerRNA *ptr,
                                                  const char *propname)
{
  PointerRNA fileptr;
  if (!ui::template_cache_file_pointer(ptr, propname, &fileptr)) {
    return;
  }

  ui::template_cache_file_time_settings(layout, &fileptr);
}

static void rna_template_uilist_flags(Layout *layout,
                                      bContext *C,
                                      PointerRNA *ptr,
                                      const char *propname)
{
  PointerRNA fileptr;
  if (!ui::template_cache_file_pointer(ptr, propname, &fileptr)) {
    return;
  }

  ui::template_uilist_flags(layout, C, &fileptr);
}

static void rna_uiTemplateCurveMapping(Layout *layout,
                                       PointerRNA *ptr,
                                       const char *propname,
                                       const int type,
                                       const bool levels,
                                       const bool brush,
                                       const bool neg_slope,
                                       const bool tone,
                                       const bool presets)
{
  template_curve_mapping(layout,
                         ptr,
                         propname,
                         ui::CurveMappingLabels(type),
                         levels,
                         brush,
                         neg_slope,
                         tone,
                         presets);
}

static void rna_uiTemplatePathBuilder(Layout *layout,
                                      PointerRNA *ptr,
                                      const char *propname,
                                      PointerRNA *root_ptr,
                                      const char *name,
                                      const char *text_ctxt,
                                      bool translate)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname);

  if (!prop) {
    RNA_warning_bare("UILayout.template_path_builder(): property not found: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return;
  }

  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, prop, translate);

  /* XXX This will search property again :( */
  ui::template_path_builder(layout, ptr, propname, root_ptr, text);
}

static void rna_template_event_from_keymap_item(
    Layout *layout, wmKeyMapItem *kmi, const char *name, const char *text_ctxt, bool translate)
{
  /* Get translated name (label). */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      name, text_ctxt, nullptr, nullptr, translate);
  ui::template_event_from_keymap_item(layout, text.value_or(""), kmi, true);
}

static Layout *rna_uiLayoutBox(Layout *layout)
{
  return &layout->box();
}

static Layout *rna_uiLayoutSplit(Layout *layout, float factor, bool align)
{
  return &layout->split(factor, align);
}

static Layout *rna_uiLayoutRowWithHeading(
    Layout *layout, bool align, const char *heading, const char *heading_ctxt, bool translate)
{
  /* Get translated heading. */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      heading, heading_ctxt, nullptr, nullptr, translate);
  return &layout->row(align, text.value_or(""));
}

static Layout *rna_uiLayoutColumnWithHeading(
    Layout *layout, bool align, const char *heading, const char *heading_ctxt, bool translate)
{
  /* Get translated heading. */
  std::optional<StringRefNull> text = rna_translate_ui_text(
      heading, heading_ctxt, nullptr, nullptr, translate);
  return &layout->column(align, text.value_or(""));
}

static Layout *rna_uiLayoutColumnFlow(Layout *layout, int number, bool align)
{
  return &layout->column_flow(number, align);
}

static Layout *rna_uiLayoutGridFlow(
    Layout *layout, bool row_major, int columns_len, bool even_columns, bool even_rows, bool align)
{
  return &layout->grid_flow(row_major, columns_len, even_columns, even_rows, align);
}

static Layout *rna_uiLayoutMenuPie(Layout *layout)
{
  return &layout->menu_pie();
}

void rna_uiLayoutPanelProp(Layout *layout,
                           bContext *C,
                           ReportList *reports,
                           PointerRNA *data,
                           const char *property,
                           Layout **r_layout_header,
                           Layout **r_layout_body)
{
  Panel *panel = layout->root_panel();
  if (panel == nullptr) {
    BKE_reportf(reports, RPT_ERROR, "Layout panels can not be used in this context");
    *r_layout_header = nullptr;
    *r_layout_body = nullptr;
    return;
  }

  ui::PanelLayout panel_layout = layout->panel_prop(C, data, property);
  *r_layout_header = panel_layout.header;
  *r_layout_body = panel_layout.body;
}

void rna_uiLayoutPanel(Layout *layout,
                       bContext *C,
                       ReportList *reports,
                       const char *idname,
                       const bool default_closed,
                       Layout **r_layout_header,
                       Layout **r_layout_body)
{
  Panel *panel = layout->root_panel();
  if (panel == nullptr) {
    BKE_reportf(reports, RPT_ERROR, "Layout panels can not be used in this context");
    *r_layout_header = nullptr;
    *r_layout_body = nullptr;
    return;
  }
  ui::PanelLayout panel_layout = layout->panel(C, idname, default_closed);
  *r_layout_header = panel_layout.header;
  *r_layout_body = panel_layout.body;
}

static void rna_uiLayout_template_node_operator_registration_errors(Layout *layout,
                                                                    const char *idname)
{
  if (!idname) {
    return;
  }
  ed::geometry::ui_template_node_operator_registration_errors(*layout, idname);
}

static void rna_uiLayout_template_node_asset_menu_items(Layout *layout,
                                                        bContext *C,
                                                        const char *catalog_path,
                                                        const int operator_type)
{
  ed::space_node::ui_template_node_asset_menu_items(
      *layout, *C, StringRef(catalog_path), ui::NodeAssetMenuOperatorType(operator_type));
}

static void rna_uiLayout_template_node_operator_asset_menu_items(Layout *layout,
                                                                 bContext *C,
                                                                 const char *catalog_path)
{
  ed::geometry::ui_template_node_operator_asset_menu_items(*layout, *C, StringRef(catalog_path));
}

static void rna_uiLayout_template_modifier_asset_menu_items(Layout *layout,
                                                            bContext *C,
                                                            const char *catalog_path,
                                                            const bool skip_essentials)
{
  ed::object::ui_template_modifier_asset_menu_items(
      *C, *layout, StringRef(catalog_path), skip_essentials);
}

static void rna_uiLayout_template_node_operator_root_items(Layout *layout, bContext *C)
{
  ed::geometry::ui_template_node_operator_asset_root_items(*layout, *C);
}

static int rna_ui_get_rnaptr_icon(bContext *C, PointerRNA *ptr_icon)
{
  return ui::icon_from_rnaptr(C, ptr_icon, RNA_struct_ui_icon(ptr_icon->type), false);
}

static const char *rna_ui_get_enum_name(bContext *C,
                                        PointerRNA *ptr,
                                        const char *propname,
                                        const char *identifier)
{
  PropertyRNA *prop = nullptr;
  const EnumPropertyItem *items = nullptr;
  bool free;
  const char *name = "";

  prop = RNA_struct_find_property(ptr, propname);
  if (!prop || (RNA_property_type(prop) != PROP_ENUM)) {
    RNA_warning_bare("UILayout.enum_item_name(): Property not found or not an enum: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return name;
  }

  RNA_property_enum_items_gettexted(C, ptr, prop, &items, nullptr, &free);

  if (items) {
    const int index = RNA_enum_from_identifier(items, identifier);
    if (index != -1) {
      name = items[index].name;
    }
    if (free) {
      MEM_delete(items);
    }
  }

  return name;
}

static const char *rna_ui_get_enum_description(bContext *C,
                                               PointerRNA *ptr,
                                               const char *propname,
                                               const char *identifier)
{
  PropertyRNA *prop = nullptr;
  const EnumPropertyItem *items = nullptr;
  bool free;
  const char *desc = "";

  prop = RNA_struct_find_property(ptr, propname);
  if (!prop || (RNA_property_type(prop) != PROP_ENUM)) {
    RNA_warning_bare("UILayout.enum_item_description(): Property not found or not an enum: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return desc;
  }

  RNA_property_enum_items_gettexted(C, ptr, prop, &items, nullptr, &free);

  if (items) {
    const int index = RNA_enum_from_identifier(items, identifier);
    if (index != -1) {
      desc = items[index].description;
    }
    if (free) {
      MEM_delete(items);
    }
  }

  return desc;
}

static int rna_ui_get_enum_icon(bContext *C,
                                PointerRNA *ptr,
                                const char *propname,
                                const char *identifier)
{
  PropertyRNA *prop = nullptr;
  const EnumPropertyItem *items = nullptr;
  bool free;
  int icon = ICON_NONE;

  prop = RNA_struct_find_property(ptr, propname);
  if (!prop || (RNA_property_type(prop) != PROP_ENUM)) {
    RNA_warning_bare("UILayout.enum_item_icon(): Property not found or not an enum: %s.%s",
                     RNA_struct_identifier(ptr->type),
                     propname);
    return icon;
  }

  RNA_property_enum_items(C, ptr, prop, &items, nullptr, &free);

  if (items) {
    const int index = RNA_enum_from_identifier(items, identifier);
    if (index != -1) {
      icon = items[index].icon;
    }
    if (free) {
      MEM_delete(items);
    }
  }

  return icon;
}

void rna_uiTemplateAssetShelfPopover(Layout *layout,
                                     bContext *C,
                                     const char *asset_shelf_id,
                                     const char *name,
                                     BIFIconID icon,
                                     int icon_value)
{
  if (icon_value && !icon) {
    icon = icon_value;
  }

  ui::template_asset_shelf_popover(*layout, *C, asset_shelf_id, name ? name : "", icon);
}

PointerRNA rna_uiTemplatePopupConfirm(Layout *layout,
                                      ReportList *reports,
                                      const char *opname,
                                      const char *text,
                                      const char *text_ctxt,
                                      bool translate,
                                      int icon,
                                      const char *cancel_text,
                                      bool cancel_default)
{
  PointerRNA opptr = {};

  /* This allows overriding buttons in `WM_operator_props_dialog_popup` and other popups. */
  wmOperatorType *ot = nullptr;
  if (opname[0]) {
    /* Confirming is optional. */
    ot = WM_operatortype_find(opname, false); /* print error next */
  }
  else {
    text = "";
  }

  if (opname[0] ? (!ot || !ot->srna) : false) {
    RNA_warning_bare("UILayout.template_popup_confirm(): %s '%s'",
                     ot ? "operator missing srna" : "unknown operator",
                     opname);
  }
  else if (!popup_block_template_confirm_is_supported(layout->block())) {
    BKE_reportf(reports, RPT_ERROR, "template_popup_confirm used outside of a popup");
  }
  else {
    std::optional<StringRefNull> text_str = rna_translate_ui_text(
        text, text_ctxt, (ot ? ot->srna : nullptr), nullptr, translate);
    std::optional<StringRefNull> cancel_text_str = cancel_text ? std::make_optional<StringRefNull>(
                                                                     cancel_text) :
                                                                 std::nullopt;
    if (cancel_text_str && !cancel_text_str->is_empty()) {
      cancel_text_str = rna_translate_ui_text(cancel_text, text_ctxt, nullptr, nullptr, translate);
    }

    popup_block_template_confirm_op(
        layout, ot, text_str, cancel_text_str, icon, cancel_default, &opptr);
  }
  return opptr;
}

static int rna_uiTemplateRecentFiles(ui::Layout *layout,
                                     const int rows,
                                     const int filter,
                                     const float project_ratio)
{
  return ui::template_recent_files(layout, rows, ui::RecentFilesFilter(filter), project_ratio);
}

}  // namespace blender

#else

namespace blender {

static void api_ui_item_common_heading(rna::FunctionBuilder func)
{
  func.add_string("heading")
      .label("Heading")
      .description("Label to insert into the layout for this sub-layout")
      .maxlength(UI_MAX_NAME_STR);
  func.add_string("heading_ctxt")
      .label("")
      .description("Override automatic translation context of the given heading");
  func.add_bool("translate")
      .label("")
      .description("Translate the given heading, when UI translation is enabled")
      .default_value(true);
}

void api_ui_item_common_translation(rna::FunctionBuilder func)
{
  func.add_string("text_ctxt")
      .label("")
      .description("Override automatic translation context of the given text")
      .never_null(false);
  func.add_bool("translate")
      .label("")
      .description("Translate the given text, when UI translation is enabled")
      .default_value(true);
}

static void api_ui_item_common_text(rna::FunctionBuilder func)
{
  func.add_string("text")
      .label("")
      .description("Override automatic text of the item")
      .never_null(false);
  api_ui_item_common_translation(func);
}

static void api_ui_item_common(rna::FunctionBuilder func)
{
  api_ui_item_common_text(func);

  func.add_enum("icon")
      .items(rna_enum_icon_items)
      .label("Icon")
      .description("Override automatic icon of the item");
}

static void api_ui_item_op(rna::FunctionBuilder func)
{
  func.add_string("operator").label("").description("Identifier of the operator").required();
}

static void api_ui_item_op_common(FunctionRNA *func)
{
  api_ui_item_op(func);
  api_ui_item_common(func);
}

static void api_ui_item_rna_common(rna::FunctionBuilder func)
{
  func.add_pointer("data")
      .struct_type("AnyType")
      .label("")
      .description("Data from which to take property")
      .never_null()
      .required()
      .rna_pointer();
  func.add_string("property").label("").description("Identifier of property in data").required();
}

void RNA_api_ui_layout(rna::StructBuilder srna)
{
  static const EnumPropertyItem curve_type_items[] = {
      {int(ui::CurveMappingLabels::None), "NONE", 0, "None", ""},
      {int(ui::CurveMappingLabels::XYZ), "VECTOR", 0, "Vector", ""},
      {int(ui::CurveMappingLabels::CRGB), "COLOR", 0, "Color", ""},
      {int(ui::CurveMappingLabels::HSV), "HUE", 0, "Hue", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem id_template_filter_items[] = {
      {ui::TEMPLATE_ID_FILTER_ALL, "ALL", 0, "All", ""},
      {ui::TEMPLATE_ID_FILTER_AVAILABLE, "AVAILABLE", 0, "Available", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem progress_type_items[] = {
      {int(ui::ButProgressType::Bar), "BAR", 0, "Bar", ""},
      {int(ui::ButProgressType::Ring), "RING", 0, "Ring", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem rna_enum_separator_type_items[] = {
      {int(ui::LayoutSeparatorType::Auto),
       "AUTO",
       0,
       "Auto",
       "Best guess at what type of separator is needed."},
      {int(ui::LayoutSeparatorType::Space),
       "SPACE",
       0,
       "Empty space",
       "Horizontal or Vertical empty space, depending on layout direction."},
      {int(ui::LayoutSeparatorType::Line),
       "LINE",
       0,
       "Line",
       "Horizontal or Vertical line, depending on layout direction."},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem rna_enum_template_node_operator_type[] = {
      {int(ui::NodeAssetMenuOperatorType::Add),
       "ADD",
       0,
       "Add Node",
       "Add a node to the active tree."},
      {int(ui::NodeAssetMenuOperatorType::Swap),
       "SWAP",
       0,
       "Swap Node",
       "Replace the selected nodes with the specified type."},
      {0, nullptr, 0, nullptr, nullptr},
  };
  static const EnumPropertyItem rna_enum_text_align[] = {
      {int(ui::UI_STYLE_TEXT_LEFT), "LEFT", 0, "LEFT", ""},
      {int(ui::UI_STYLE_TEXT_RIGHT), "RIGHT", 0, "RIGHT", ""},
      {int(ui::UI_STYLE_TEXT_CENTER), "CENTER", 0, "CENTER", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const float node_socket_color_default[] = {0.0f, 0.0f, 0.0f, 1.0f};

  /* simple layout specifiers */
  rna::FunctionBuilder func = srna.add_function("row", "rna_uiLayoutRowWithHeading");
  func.add_pointer("layout")
      .struct_type("UILayout")
      .label("")
      .description("Sub-layout to put items in")
      .never_null()
      .function_return();
  func.description(
      "Sub-layout. Items placed in this sublayout are placed next to each other "
      "in a row.");
  func.add_bool("align").label("").description("Align buttons to each other");
  api_ui_item_common_heading(func);

  func = srna.add_function("column", "rna_uiLayoutColumnWithHeading");
  func.add_pointer("layout")
      .struct_type("UILayout")
      .label("")
      .description("Sub-layout to put items in")
      .never_null()
      .function_return();
  func.description(
      "Sub-layout. Items placed in this sublayout are placed under each other "
      "in a column.");
  func.add_bool("align").label("").description("Align buttons to each other");
  api_ui_item_common_heading(func);

  func = srna.add_function("panel", "rna_uiLayoutPanel");
  func.description(
          "Creates a collapsible panel. Whether it is open or closed is stored in the region "
          "using "
          "the given idname. This can only be used when the panel has the full width of the panel "
          "region available to it. So it can't be used in e.g. in a box or columns.")
      .use_context()
      .use_reports();
  func.add_string("idname")
      .label("")
      .description("Identifier of the panel")
      .never_null()
      .required();
  func.add_bool("default_closed")
      .label("Open by Default")
      .description("When true, the panel will be open the first time it is shown");
  func.add_pointer("layout_header")
      .struct_type("UILayout")
      .label("")
      .description("Sub-layout to put items in")
      .never_null()
      .function_output();
  func.add_pointer("layout_body")
      .struct_type("UILayout")
      .label("")
      .description("Sub-layout to put items in. Will be none if the panel is collapsed.")
      .function_output();

  func = srna.add_function("panel_prop", "rna_uiLayoutPanelProp");
  func.description(
          "Similar to ``.panel(...)`` but instead of storing whether it is open or closed in the "
          "region, it is stored in the provided boolean property. This should be used when "
          "multiple "
          "instances of the same panel can exist. For example one for every item in a collection "
          "property or list. This can only be used when the panel has the full width of the panel "
          "region available to it. So it can't be used in e.g. in a box or columns.")
      .use_context()
      .use_reports();
  func.add_pointer("data")
      .struct_type("AnyType")
      .label("")
      .description("Data from which to take the open-state property")
      .never_null()
      .required()
      .rna_pointer();
  func.add_string("property")
      .label("")
      .description(
          "Identifier of the boolean property that determines whether the panel is open or closed")
      .required();
  func.add_pointer("layout_header")
      .struct_type("UILayout")
      .label("")
      .description("Sub-layout to put items in. Will be none if the property does not exists.")
      .function_output();
  func.add_pointer("layout_body")
      .struct_type("UILayout")
      .label("")
      .description("Sub-layout to put items in. Will be none if the panel is collapsed.")
      .function_output();

  func = srna.add_function("column_flow", "rna_uiLayoutColumnFlow");
  func.add_int("columns")
      .label("")
      .description("Number of columns, 0 is automatic")
      .range(0, INT_MAX);
  func.add_pointer("layout")
      .struct_type("UILayout")
      .label("")
      .description("Sub-layout to put items in")
      .never_null()
      .function_return();
  func.add_bool("align").label("").description("Align buttons to each other");

  func = srna.add_function("grid_flow", "rna_uiLayoutGridFlow");
  func.add_bool("row_major").label("").description("Fill row by row, instead of column by column");
  func.add_int("columns")
      .label("")
      .description(
          "Number of columns, positive are absolute fixed numbers, 0 is automatic, negative are "
          "automatic multiple numbers along major axis (e.g. -2 will only produce 2, 4, 6 etc. "
          "columns for row major layout, and 2, 4, 6 etc. rows for column major layout).")
      .range(INT_MIN, INT_MAX);
  func.add_bool("even_columns").label("").description("All columns will have the same width");
  func.add_bool("even_rows").label("").description("All rows will have the same height");
  func.add_bool("align").label("").description("Align buttons to each other");
  func.add_pointer("layout")
      .struct_type("UILayout")
      .label("")
      .description("Sub-layout to put items in")
      .never_null()
      .function_return();

  /* box layout */
  func = srna.add_function("box", "rna_uiLayoutBox");
  func.add_pointer("layout")
      .struct_type("UILayout")
      .label("")
      .description("Sub-layout to put items in")
      .never_null()
      .function_return();
  func.description(
      "Sublayout (items placed in this sublayout are placed "
      "under each other in a column and are surrounded by a box)");

  /* split layout */
  func = srna.add_function("split", "rna_uiLayoutSplit");
  func.add_pointer("layout")
      .struct_type("UILayout")
      .label("")
      .description("Sub-layout to put items in")
      .never_null()
      .function_return();
  func.add_float("factor")
      .label("Percentage")
      .description("Percentage of width to split at (leave unset for automatic calculation)")
      .range(0.0f, 1.0f)
      .step(1);
  func.add_bool("align").label("").description("Align buttons to each other");

  /* radial/pie layout */
  func = srna.add_function("menu_pie", "rna_uiLayoutMenuPie");
  func.add_pointer("layout")
      .struct_type("UILayout")
      .label("")
      .description("Sub-layout to put items in")
      .never_null()
      .function_return();
  func.description(
      "Sublayout. Items placed in this sublayout are placed "
      "in a radial fashion around the menu center).");

  /* Icon of a rna pointer */
  func = srna.add_function("icon", "rna_ui_get_rnaptr_icon");
  func.add_int("icon_value")
      .label("")
      .description("Icon identifier")
      .default_value(ICON_NONE)
      .range(0, INT_MAX)
      .function_return();
  func.use_context().no_self();
  func.add_pointer("data")
      .struct_type("AnyType")
      .label("")
      .description("Data from which to take the icon")
      .never_null()
      .required()
      .rna_pointer();
  func.description(
      "Return the custom icon for this data, "
      "use it e.g. to get materials or texture icons.");

  /* UI name, description and icon of an enum item */
  func = srna.add_function("enum_item_name", "rna_ui_get_enum_name");
  func.add_string("name").label("").description("UI name of the enum item").function_return();
  func.use_context().no_self();
  api_ui_item_rna_common(func);
  func.add_string("identifier").label("").description("Identifier of the enum item").required();
  func.description("Return the UI name for this enum item");

  func = srna.add_function("enum_item_description", "rna_ui_get_enum_description");
  func.add_string("description")
      .label("")
      .description("UI description of the enum item")
      .function_return();
  func.use_context().no_self();
  api_ui_item_rna_common(func);
  func.add_string("identifier").label("").description("Identifier of the enum item").required();
  func.description("Return the UI description for this enum item");

  func = srna.add_function("enum_item_icon", "rna_ui_get_enum_icon");
  func.add_int("icon_value")
      .label("")
      .description("Icon identifier")
      .default_value(ICON_NONE)
      .range(0, INT_MAX)
      .function_return();
  func.use_context().no_self();
  api_ui_item_rna_common(func);
  func.add_string("identifier").label("").description("Identifier of the enum item").required();
  func.description("Return the icon for this enum item");

  /* items */
  func = srna.add_function("textbox", "rna_uiItemTextBox");
  func.description(
          "Exposes an RNA string property in the layout using a text-box "
          "widget with multi-line support. Text-box state will be stored "
          "in the current context region.")
      .use_context();
  api_ui_item_rna_common(func);
  api_ui_item_common_text(func);
  func.add_int("initial_visible_lines")
      .label("Initial Visible Lines")
      .default_value(3)
      .range(1, INT_MAX);
  func.add_string("placeholder")
      .label("")
      .description("Hint describing the expected value when empty")
      .never_null(false);

  func = srna.add_function("textbox_with_state", "rna_uiItemTextBoxWithState");
  func.description(
      "Exposes an RNA string property in the layout using a text-box "
      "widget with multi-line support");
  api_ui_item_rna_common(func);
  api_ui_item_common_text(func);
  func.add_pointer("textbox_state")
      .struct_type("TextboxState")
      .label("")
      .description("Pointer to a pre-allocated text-box state storage (builtin)")
      .never_null()
      .required()
      .rna_pointer();
  func.add_string("placeholder")
      .label("")
      .description("Hint describing the expected value when empty")
      .never_null(false);

  func = srna.add_function("prop", "rna_uiItemR");
  func.description("Item. Exposes an RNA item and places it into the layout.");
  api_ui_item_rna_common(func);
  api_ui_item_common(func);
  func.add_string("placeholder")
      .label("")
      .description("Hint describing the expected value when empty")
      .never_null(false);
  func.add_bool("expand").label("").description("Expand button to show more detail");
  func.add_bool("slider").label("").description("Use slider widget for numeric values");
  func.add_int("toggle")
      .label("")
      .description(
          "Use toggle widget for boolean values, "
          "or a checkbox when disabled "
          "(the default is -1 which uses toggle only when an icon is displayed)")
      .default_value(-1)
      .range(-1, 1);
  func.add_bool("icon_only").label("").description("Draw only icons in buttons, no text");
  func.add_bool("event").label("").description("Use button to input key events");
  func.add_bool("full_event")
      .label("")
      .description("Use button to input full events including modifiers");
  func.add_bool("emboss")
      .label("")
      .description(
          "Draw the button itself, not just the icon/text. When false, corresponds to the "
          "'NONE_OR_STATUS' layout emboss type.")
      .default_value(true);
  func.add_int("index")
      /* RNA_NO_INDEX == -1 */
      .default_value(-1)
      .range(-2, INT_MAX)
      .label("")
      .description(
          "The index of this button, when set a single member of an array can be accessed, "
          "when set to -1 all array members are used")
      .soft_range(-2, INT_MAX);
  func.add_int("icon_value", PROP_UNSIGNED)
      .label("Icon Value")
      .description("Override automatic icon of the item");
  func.add_bool("invert_checkbox").label("").description("Draw checkbox value inverted");
  static const EnumPropertyItem rna_enum_prop_align[] = {
      {int(TextAlignAnchor::Left), "LEFT", 0, "", ""},
      {int(TextAlignAnchor::Right), "RIGHT", 0, "", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };
  func.add_enum("text_align").label("").description("Text alignment").items(rna_enum_prop_align);

  func = srna.add_function("props_enum", "rna_uiItemsEnumR");
  api_ui_item_rna_common(func);

  func = srna.add_function("prop_menu_enum", "rna_uiItemMenuEnumR");
  api_ui_item_rna_common(func);
  api_ui_item_common(func);

  func = srna.add_function("prop_with_popover", "rna_uiItemR_with_popover");
  api_ui_item_rna_common(func);
  api_ui_item_common(func);
  func.add_bool("icon_only").label("").description("Draw only icons in tabs, no text");
  func.add_string("panel").label("").description("Identifier of the panel").required();

  func = srna.add_function("prop_with_menu", "rna_uiItemR_with_menu");
  api_ui_item_rna_common(func);
  api_ui_item_common(func);
  func.add_bool("icon_only").label("").description("Draw only icons in tabs, no text");
  func.add_string("menu").label("").description("Identifier of the menu").required();

  func = srna.add_function("prop_tabs_enum", "rna_uiItemTabsEnumR");
  func.use_context();
  api_ui_item_rna_common(func);
  func.add_pointer("data_highlight")
      .struct_type("AnyType")
      .label("")
      .description("Data from which to take highlight property")
      .never_null()
      .rna_pointer();
  func.add_string("property_highlight")
      .label("")
      .description("Identifier of highlight property in data");
  func.add_bool("icon_only").label("").description("Draw only icons in tabs, no text");

  static const EnumPropertyItem rna_enum_prop_tabs_enum_expand_as[] = {
      {int(ui::EnumTabExpand::Default), "DEFAULT", 0, "", ""},
      {int(ui::EnumTabExpand::Row), "ROW", 0, "", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };
  func.add_enum("expand_as")
      .label("")
      .items(rna_enum_prop_tabs_enum_expand_as)
      .default_value(int(ui::EnumTabExpand::Default));

  func = srna.add_function("prop_enum", "rna_uiItemEnumR_string");
  api_ui_item_rna_common(func);
  func.add_string("value").label("").description("Enum property value").required();
  api_ui_item_common(func);

  func = srna.add_function("prop_search", "rna_uiItemPointerR");
  api_ui_item_rna_common(func);
  func.add_pointer("search_data")
      .struct_type("AnyType")
      .label("")
      .description("Data from which to take collection to search in")
      .never_null()
      .required()
      .rna_pointer();
  func.add_string("search_property")
      .label("")
      .description("Identifier of search collection property")
      .required();
  api_ui_item_common(func);
  func.add_bool("results_are_suggestions")
      .label("")
      .description("Accept inputs that do not match any item");
  func.add_string("item_search_property")
      .label("")
      .description(
          "Identifier of the string property in each collection's items to use for "
          "searching (defaults to the items' type 'name property')");

  func = srna.add_function("prop_decorator", "rna_uiLayoutDecorator");
  api_ui_item_rna_common(func);
  func.add_int("index")
      /* RNA_NO_INDEX == -1 */
      .default_value(-1)
      .range(-2, INT_MAX)
      .label("")
      .description(
          "The index of this button, when set a single member of an array can be accessed, "
          "when set to -1 all array members are used")
      .soft_range(-2, INT_MAX);

  for (int is_menu_hold = 0; is_menu_hold < 2; is_menu_hold++) {
    func = (is_menu_hold) ? srna.add_function("operator_menu_hold", "rna_uiItemOMenuHold") :
                            srna.add_function("operator", "rna_uiItemO");
    api_ui_item_op_common(func);
    func.add_bool("emboss")
        .label("")
        .description("Draw the button itself, not just the icon/text")
        .default_value(true);
    func.add_bool("depress").label("").description("Draw pressed in");
    func.add_int("icon_value", PROP_UNSIGNED)
        .label("Icon Value")
        .description("Override automatic icon of the item");
    if (is_menu_hold) {
      func.add_string("menu").label("").description("Identifier of the menu").required();
    }
    else {
      func.add_float("search_weight")
          .label("Search Weight")
          .description("Influences the sorting when using menu-search")
          .range(-FLT_MAX, FLT_MAX)
          .step(1);
    }
    func.add_pointer("properties")
        .struct_type("OperatorProperties")
        .label("")
        .description("Operator properties to fill in")
        .required()
        .rna_pointer()
        .function_return();
    func.description("Item. Places a button into the layout to call an Operator.");
  }

  func = srna.add_function("operator_enum", "rna_uiItemsEnumO");
  func.add_string("operator").label("").description("Identifier of the operator").required();
  func.add_string("property")
      .label("")
      .description("Identifier of property in operator")
      .required();
  func.add_bool("icon_only").label("").description("Draw only icons in buttons, no text");

  func = srna.add_function("operator_menu_enum", "rna_uiItemMenuEnumO");
  func.use_context();
  /* Can't use #api_ui_item_op_common because property must come right after. */
  api_ui_item_op(func);
  func.add_string("property")
      .label("")
      .description("Identifier of property in operator")
      .required();
  api_ui_item_common(func);
  func.add_pointer("properties")
      .struct_type("OperatorProperties")
      .label("")
      .description("Operator properties to fill in")
      .required()
      .rna_pointer()
      .function_return();

  func = srna.add_function("label", "rna_uiItemL");
  func.description("Item. Displays text and/or icon in the layout.");
  api_ui_item_common(func);
  func.add_int("icon_value", PROP_UNSIGNED)
      .label("Icon Value")
      .description("Override automatic icon of the item");

  func = srna.add_function("label_multiline", "rna_layout_label_multiline");
  func.description("Displays multiline text in the layout.");
  api_ui_item_common(func);
  func.add_int("icon_value", PROP_UNSIGNED)
      .label("Icon Value")
      .description("Override automatic icon of the item");
  func.add_enum("alignment").label("").items(rna_enum_text_align);
  func.add_int("max_lines", PROP_UNSIGNED)
      .range(0, INT_MAX)
      .label("")
      .description("Maximum number of lines to display, 0 means all");

  func = srna.add_function("label_markdown", "rna_layout_label_markdown");
  func.description(
      "Displays markdown-formatted text in the layout. Only a subset of markdown is supported "
      "including headers, lists, bold/italic/code text, links, quotes, horizontal rules.");
  api_ui_item_common_text(func);

  func = srna.add_function("link", "rna_layout_link");
  func.description("Item. Displays a url that can be clicked in the layout.");
  func.add_string("url").label("").never_null();
  func.add_string("text")
      .label("")
      .description("Override automatic text of the item")
      .never_null(false);
  api_ui_item_common_translation(func);
  func.add_enum("icon")
      .items(rna_enum_icon_items)
      .label("Icon")
      .description("Override automatic icon of the item");
  func.add_int("icon_value", PROP_UNSIGNED)
      .label("Icon Value")
      .description("Override automatic icon of the item");

  func = srna.add_function("menu", "rna_uiItemM");
  func.add_string("menu").label("").description("Identifier of the menu").required();
  api_ui_item_common(func);
  func.add_int("icon_value", PROP_UNSIGNED)
      .label("Icon Value")
      .description("Override automatic icon of the item");

  func = srna.add_function("menu_contents", "rna_uiItemM_contents");
  func.add_string("menu").label("").description("Identifier of the menu").required();

  func = srna.add_function("popover", "rna_uiItemPopoverPanel");
  func.use_context();
  func.add_string("panel").label("").description("Identifier of the panel").required();
  api_ui_item_common(func);
  func.add_int("icon_value", PROP_UNSIGNED)
      .label("Icon Value")
      .description("Override automatic icon of the item");
  func.add_enum("direction")
      .label("Popup Direction")
      .description("The direction in which the popup panel is drawn relative to button position")
      .items(popup_draw_direction_items);

  func = srna.add_function("popover_group", "rna_uiItemPopoverPanelFromGroup");
  func.use_context();
  func.add_enum("space_type").label("Space Type").items(rna_enum_space_type_items).required();
  func.add_enum("region_type")
      .label("Region Type")
      .items(rna_enum_region_type_items)
      .default_value(RGN_TYPE_WINDOW)
      .required();
  func.add_string("context").label("").description("panel type context").required();
  func.add_string("category").label("").description("panel type category").required();

  func = srna.add_function("separator", "rna_uiItemSeparator");
  func.description("Item. Inserts empty space into the layout between items.");
  func.add_float("factor")
      .label("Percentage")
      .description("Percentage of width to space (leave unset for default space)")
      .default_value(1.0f)
      .range(0.0f, FLT_MAX)
      .step(1);
  func.add_enum("type")
      .label("Type")
      .description("The type of the separator")
      .items(rna_enum_separator_type_items)
      .default_value(int(ui::LayoutSeparatorType::Auto));

  func = srna.add_function("separator_spacer", "rna_uiLayoutSeparatorSpacer");
  func.description("Item. Inserts horizontal spacing empty space into the layout between items.");

  func = srna.add_function("progress", "rna_uiItemProgress");
  func.description("Progress indicator");
  api_ui_item_common_text(func);
  func.add_float("factor")
      .label("Factor")
      .description("Amount of progress from 0.0f to 1.0f")
      .range(0.0f, 1.0f)
      .step(1);
  func.add_enum("type")
      .label("Type")
      .description("The type of progress indicator")
      .items(progress_type_items)
      .default_value(int(ui::ButProgressType::Bar));

  /* context */
  func = srna.add_function("context_pointer_set", "rna_uiLayoutContextPointerSet");
  func.add_string("name").label("Name").description("Name of entry in the context").required();
  func.add_pointer("data")
      .struct_type("AnyType")
      .label("")
      .description("Pointer to put in context")
      .required()
      .rna_pointer();

  func = srna.add_function("context_string_set", "rna_uiLayoutContextStringSet");
  func.add_string("name").label("Name").description("Name of entry in the context").required();
  func.add_string("value").label("Value").description("String to put in context").required();

  /* templates */
  func = srna.add_function("template_header", "template_header");
  func.use_context().description("Inserts common Space header UI (editor type selector)");

  func = srna.add_function("template_ID", "rna_uiTemplateID");
  func.use_context();
  api_ui_item_rna_common(func);
  func.add_string("new").label("").description("Operator identifier to create a new ID block");
  func.add_string("open").label("").description(
      "Operator identifier to open a file for creating a new ID block");
  func.add_string("unlink").label("").description("Operator identifier to unlink the ID block");
  func.add_enum("filter")
      .label("")
      .description("Optionally limit the items which can be selected")
      .items(id_template_filter_items)
      .default_value(ui::TEMPLATE_ID_FILTER_ALL);
  func.add_bool("live_icon").label("").description("Show preview instead of fixed icon");
  api_ui_item_common_text(func);

  func = srna.add_function("template_ID_session_uid", "rna_ui_template_ID_session_uid");
  func.description("Template ID search menu button for session_uid Int properties").use_context();
  api_ui_item_rna_common(func);
  func.add_enum("id_type")
      .label("")
      .description("Type of ID to display in the search list")
      .items(rna_enum_id_type_items)
      .required();
  func.use_context();

  func = srna.add_function("template_ID_preview", "template_id_preview");
  func.use_context();
  api_ui_item_rna_common(func);
  func.add_string("new").label("").description("Operator identifier to create a new ID block");
  func.add_string("open").label("").description(
      "Operator identifier to open a file for creating a new ID block");
  func.add_string("unlink").label("").description("Operator identifier to unlink the ID block");
  func.add_int("rows").label("Number of thumbnail preview rows to display").range(0, INT_MAX);
  func.add_int("cols").label("Number of thumbnail preview columns to display").range(0, INT_MAX);
  func.add_enum("filter")
      .label("")
      .description("Optionally limit the items which can be selected")
      .items(id_template_filter_items)
      .default_value(ui::TEMPLATE_ID_FILTER_ALL);
  func.add_bool("hide_buttons").label("").description("Show only list, no buttons");

  func = srna.add_function("template_matrix", "template_matrix");
  func.description(
      "Insert a readonly Matrix UI. "
      "The UI displays the matrix components - translation, rotation and scale. "
      "The **property** argument must be the identifier of an existing 4x4 float vector "
      "property of subtype 'MATRIX'.");
  api_ui_item_rna_common(func);

  func = srna.add_function("template_any_ID", "rna_uiTemplateAnyID");
  func.add_pointer("data")
      .struct_type("AnyType")
      .label("")
      .description("Data from which to take property")
      .never_null()
      .required()
      .rna_pointer();
  func.add_string("property").label("").description("Identifier of property in data").required();
  func.add_string("type_property")
      .label("")
      .description("Identifier of property in data giving the type of the ID-blocks to use")
      .required();
  api_ui_item_common_text(func);

  func = srna.add_function("template_ID_tabs", "template_id_tabs");
  func.use_context();
  api_ui_item_rna_common(func);
  func.add_string("new").label("").description("Operator identifier to create a new ID block");
  func.add_string("menu").label("").description("Context menu identifier");
  func.add_enum("filter")
      .label("")
      .description("Optionally limit the items which can be selected")
      .items(id_template_filter_items)
      .default_value(ui::TEMPLATE_ID_FILTER_ALL);

  func = srna.add_function("template_action", "rna_uiTemplateAction");
  func.use_context();
  func.add_pointer("id")
      .struct_type("ID")
      .label("")
      .description("The data-block for which to select an Action")
      .never_null()
      .required();
  func.add_string("new").label("").description("Operator identifier to create a new ID block");
  func.add_string("unlink").label("").description("Operator identifier to unlink the ID block");
  api_ui_item_common_text(func);

  func = srna.add_function("template_search", "rna_uiTemplateSearch");
  func.use_context();
  api_ui_item_rna_common(func);
  func.add_pointer("search_data")
      .struct_type("AnyType")
      .label("")
      .description("Data from which to take collection to search in")
      .never_null()
      .required()
      .rna_pointer();
  func.add_string("search_property")
      .label("")
      .description("Identifier of search collection property")
      .required();
  func.add_string("new").label("").description(
      "Operator identifier to create a new item for the collection");
  func.add_string("unlink").label("").description(
      "Operator identifier to unlink or delete the active "
      "item from the collection");
  api_ui_item_common_text(func);

  func = srna.add_function("template_search_preview", "rna_uiTemplateSearchPreview");
  func.use_context();
  api_ui_item_rna_common(func);
  func.add_pointer("search_data")
      .struct_type("AnyType")
      .label("")
      .description("Data from which to take collection to search in")
      .never_null()
      .required()
      .rna_pointer();
  func.add_string("search_property")
      .label("")
      .description("Identifier of search collection property")
      .required();
  func.add_string("new").label("").description(
      "Operator identifier to create a new item for the collection");
  func.add_string("unlink").label("").description(
      "Operator identifier to unlink or delete the active "
      "item from the collection");
  api_ui_item_common_text(func);
  func.add_int("rows").label("Number of thumbnail preview rows to display").range(0, INT_MAX);
  func.add_int("cols").label("Number of thumbnail preview columns to display").range(0, INT_MAX);

  func = srna.add_function("template_filepath", "rna_uiTemplateFilePath");
  func.use_context().description(
      "Define a file or directory path text widget, with a button to "
      "its right to open a filebrowser. Only for String properties "
      "with a Filepath or Dirpath subtype.");
  api_ui_item_rna_common(func);
  func.add_string("open")
      .label("")
      .description(
          "Operator identifier to select a filepath (if unset, the relevant generic "
          "path selection operator is used)")
      .never_null(false);
  func.add_string("filter_glob")
      .label("")
      .description(
          "If set, controls which file extensions are shown in the filebrowser, for "
          "Filepath properties only (e.g. '*.glb;*.gltf')")
      .never_null(false);
  api_ui_item_common_text(func);
  func.add_string("placeholder")
      .label("")
      .description("Placeholder text to display in the text widget when no path is set")
      .never_null(false);
  func.add_bool("split_name")
      .label("")
      .description(
          "Edit the parent directory and the file or directory name in separate text "
          "widgets");

  func = srna.add_function("template_path_builder", "rna_uiTemplatePathBuilder");
  func.add_pointer("data")
      .struct_type("AnyType")
      .label("")
      .description("Data from which to take property")
      .never_null()
      .required()
      .rna_pointer();
  func.add_string("property").label("").description("Identifier of property in data").required();
  func.add_pointer("root")
      .struct_type("ID")
      .label("")
      .description("ID-block from which path is evaluated from")
      .required()
      .rna_pointer();
  api_ui_item_common_text(func);

  func = srna.add_function("template_modifiers", "template_modifiers");
  func.use_context().description("Generates the UI layout for the modifier stack");

  func = srna.add_function("template_strip_modifiers", "template_strip_modifiers");
  func.use_context().description("Generates the UI layout for the strip modifier stack");

  func = srna.add_function("template_scene_compositor_effects",
                           "template_scene_compositor_effects");
  func.use_context().description("Generates the UI layout for the scene compositor effects stack");

  func = srna.add_function("template_collection_importer", "template_collection_importer");
  func.use_context().description("Generates the UI layout for the collection importer");

  func = srna.add_function("template_collection_exporters", "template_collection_exporters");
  func.use_context().description("Generates the UI layout for collection exporters");

  func = srna.add_function("template_constraints", "template_constraints");
  func.use_context().description("Generates the panels for the constraint stack");
  func.add_bool("use_bone_constraints")
      .label("")
      .description("Add panels for bone constraints instead of object constraints")
      .default_value(true);

  func = srna.add_function("template_shaderfx", "template_shader_fx");
  func.use_context().description("Generates the panels for the shader effect stack");

  func = srna.add_function("template_greasepencil_color", "template_greasepencil_color_preview");
  func.use_context();
  api_ui_item_rna_common(func);
  func.add_int("rows").label("Number of thumbnail preview rows to display").range(0, INT_MAX);
  func.add_int("cols").label("Number of thumbnail preview columns to display").range(0, INT_MAX);
  func.add_float("scale")
      .label("Scale of the image thumbnails")
      .default_value(1.0f)
      .range(0.1f, 1.5f)
      .soft_range(0.5f, 1.0f)
      .step(1);
  func.add_enum("filter")
      .label("")
      .description("Optionally limit the items which can be selected")
      .items(id_template_filter_items)
      .default_value(ui::TEMPLATE_ID_FILTER_ALL);

  func = srna.add_function("template_constraint_header", "template_constraint_header");
  func.description("Generates the header for constraint panels");
  func.add_pointer("data")
      .struct_type("Constraint")
      .label("")
      .description("Constraint data")
      .never_null()
      .required()
      .rna_pointer();

  func = srna.add_function("template_preview", "template_preview");
  func.description("Item. A preview window for materials, textures, lights or worlds.")
      .use_context();
  func.add_pointer("id").struct_type("ID").label("").description("ID data-block").required();
  func.add_bool("show_buttons").label("").description("Show preview buttons?").default_value(true);
  func.add_pointer("parent").struct_type("ID").label("").description("ID data-block");
  func.add_pointer("slot").struct_type("TextureSlot").label("").description("Texture slot");
  func.add_string("preview_id")
      .label("")
      .description(
          "Identifier of this preview widget, if not set the ID type will be used "
          "(i.e. all previews of materials without explicit ID will have the same size...).");

  func = srna.add_function("template_curve_mapping", "rna_uiTemplateCurveMapping");
  func.description("Item. A curve mapping widget used for e.g falloff curves for lights.");
  api_ui_item_rna_common(func);
  func.add_enum("type")
      .label("Type")
      .description("Type of curves to display")
      .items(curve_type_items);
  func.add_bool("levels").label("").description("Show black/white levels");
  func.add_bool("brush").label("").description("Show brush options");
  func.add_bool("use_negative_slope").label("").description("Use a negative slope by default");
  func.add_bool("show_tone").label("").description("Show tone options");
  func.add_bool("show_presets").label("").description("Show preset options");

  func = srna.add_function("template_curveprofile", "template_curve_profile");
  func.description("A profile path editor used for custom profiles");
  api_ui_item_rna_common(func);

  func = srna.add_function("template_color_ramp", "template_color_ramp");
  func.description("Item. A color ramp widget.");
  api_ui_item_rna_common(func);
  func.add_bool("expand").label("").description("Expand button to show more detail");

  func = srna.add_function("template_icon", "template_icon");
  func.description("Display a large icon");
  func.add_int("icon_value").label("Icon to display").range(0, INT_MAX).required();
  func.add_float("scale")
      .label("Scale")
      .description("Scale the icon size (by the button size)")
      .default_value(1.0f)
      .range(1.0f, 100.0f)
      .step(1);

  func = srna.add_function("template_icon_view", "template_icon_view");
  func.description("Enum. Large widget showing Icon previews.");
  api_ui_item_rna_common(func);
  func.add_bool("show_labels").label("").description("Show enum label in preview buttons");
  func.add_float("scale")
      .label("UI Units")
      .description("Scale the button icon size (by the button size)")
      .default_value(6.0f)
      .range(1.0f, 100.0f)
      .step(1);
  func.add_float("scale_popup")
      .label("Scale")
      .description("Scale the popup icon size (by the button size)")
      .default_value(5.0f)
      .range(1.0f, 100.0f)
      .step(1);

  func = srna.add_function("template_histogram", "template_histogram");
  func.description("Item. A histogram widget to analyze image data.");
  api_ui_item_rna_common(func);

  func = srna.add_function("template_waveform", "template_waveform");
  func.description("Item. A waveform widget to analyze image data.");
  api_ui_item_rna_common(func);

  func = srna.add_function("template_vectorscope", "template_vectorscope");
  func.description("Item. A vectorscope widget to analyze image data.");
  api_ui_item_rna_common(func);

  func = srna.add_function("template_layers", "template_layers");
  api_ui_item_rna_common(func);
  func.add_pointer("used_layers_data")
      .struct_type("AnyType")
      .label("")
      .description("Data from which to take property")
      .required()
      .rna_pointer();
  func.add_string("used_layers_property")
      .label("")
      .description("Identifier of property in data")
      .required();
  func.add_int("active_layer").label("Active Layer").range(0, INT_MAX).required();

  func = srna.add_function("template_color_picker", "template_color_picker");
  func.description("Item. A color wheel widget to pick colors.");
  api_ui_item_rna_common(func);
  func.add_bool("value_slider")
      .label("")
      .description("Display the value slider to the right of the color wheel");
  func.add_bool("lock").label("").description(
      "Lock the color wheel display to value 1.0 regardless of actual color");
  func.add_bool("lock_luminosity")
      .label("")
      .description("Keep the color at its original vector length");
  func.add_bool("cubic").label("").description(
      "Cubic saturation for picking values close to white");

  func = srna.add_function("template_palette", "template_palette");
  func.description("Item. A palette used to pick colors.");
  api_ui_item_rna_common(func);

  func = srna.add_function("template_image_layers", "uiTemplateImageLayers");
  func.use_context();
  func.add_pointer("image")
      .struct_type("Image")
      .label("")
      .description("Image data-block to display layers for")
      .required();
  func.add_pointer("image_user")
      .struct_type("ImageUser")
      .label("")
      .description("Image user reading from the image")
      .required();

  func = srna.add_function("template_image", "uiTemplateImage");
  func.description("Item(s). User interface for selecting images and their source paths.")
      .use_context();
  api_ui_item_rna_common(func);
  func.add_pointer("image_user")
      .struct_type("ImageUser")
      .label("")
      .never_null()
      .required()
      .rna_pointer();
  func.add_bool("compact").label("").description("Use more compact layout");
  func.add_bool("multiview").label("").description("Expose Multi-View options");

  func = srna.add_function("template_image_settings", "uiTemplateImageSettings");
  func.use_context().description("User interface for setting image format options");
  func.add_pointer("image_settings")
      .struct_type("ImageFormatSettings")
      .label("")
      .never_null()
      .required()
      .rna_pointer();
  func.add_bool("color_management").label("").description("Show color management settings");

  func = srna.add_function("template_image_stereo_3d", "uiTemplateImageStereo3d");
  func.description("User interface for setting image stereo 3d options");
  func.add_pointer("stereo_3d_format")
      .struct_type("Stereo3dFormat")
      .label("")
      .never_null()
      .required()
      .rna_pointer();

  func = srna.add_function("template_image_views", "uiTemplateImageViews");
  func.description("User interface for setting image views output options");
  func.add_pointer("image_settings")
      .struct_type("ImageFormatSettings")
      .label("")
      .never_null()
      .required()
      .rna_pointer();

  func = srna.add_function("template_movieclip", "uiTemplateMovieClip");
  func.description("Item(s). User interface for selecting movie clips and their source paths.")
      .use_context();
  api_ui_item_rna_common(func);
  func.add_bool("compact").label("").description("Use more compact layout");

  func = srna.add_function("template_track", "uiTemplateTrack");
  func.description("Item. A movie-track widget to preview tracking image.");
  api_ui_item_rna_common(func);

  func = srna.add_function("template_marker", "uiTemplateMarker");
  func.description("Item. A widget to control single marker settings.");
  api_ui_item_rna_common(func);
  func.add_pointer("clip_user")
      .struct_type("MovieClipUser")
      .label("")
      .never_null()
      .required()
      .rna_pointer();
  func.add_pointer("track")
      .struct_type("MovieTrackingTrack")
      .label("")
      .never_null()
      .required()
      .rna_pointer();
  func.add_bool("compact").label("").description("Use more compact layout");

  func = srna.add_function("template_movieclip_information", "uiTemplateMovieclipInformation");
  func.description("Item. Movie clip information data.");
  api_ui_item_rna_common(func);
  func.add_pointer("clip_user")
      .struct_type("MovieClipUser")
      .label("")
      .never_null()
      .required()
      .rna_pointer();

  func = srna.add_function("template_list", "rna_template_list");
  func.description("Item. A list widget to display data, e.g. vertexgroups.").use_context();
  func.add_string("listtype_name")
      .label("")
      .description("Identifier of the list type to use")
      .required();
  func.add_string("list_id")
      .label("")
      .description(
          "Identifier of this list widget. Necessary to tell apart different list widgets. "
          "Mandatory "
          "when using default \"" UI_UL_DEFAULT_CLASS_NAME
          "\" class. "
          "If this not an empty string, the uilist gets a custom ID, otherwise it takes the "
          "name of the class used to define the uilist (for example, if the "
          "class name is \"OBJECT_UL_vgroups\", and list_id is not set by the "
          "script, then bl_idname = \"OBJECT_UL_vgroups\")")
      .required();
  func.add_pointer("dataptr")
      .struct_type("AnyType")
      .label("")
      .description("Data from which to take the Collection property")
      .required()
      .rna_pointer();
  func.add_string("propname")
      .label("")
      .description("Identifier of the Collection property in data")
      .required();
  func.add_pointer("active_dataptr")
      .struct_type("AnyType")
      .label("")
      .description(
          "Data from which to take the integer property, index of the active item. "
          "None (with an empty active_propname) for the list to store the active "
          "item in the region, see Region.active_item_index_get")
      .required()
      .rna_pointer();
  func.add_string("active_propname")
      .label("")
      .description(
          "Identifier of the integer property in active_data, index of the active item. "
          "Empty when active_dataptr is None")
      .required();
  func.add_string("item_dyntip_propname")
      .label("")
      .description("Identifier of a string property in items, to use as tooltip content");
  func.add_int("rows")
      .label("")
      .description("Default and minimum number of rows to display")
      .default_value(5)
      .range(0, INT_MAX);
  func.add_int("maxrows")
      .label("")
      .description("Default maximum number of rows to display")
      .default_value(5)
      .range(0, INT_MAX);
  func.add_enum("type")
      .label("Type")
      .description("Type of layout to use")
      .items(rna_enum_uilist_layout_type_items)
      .default_value(UILST_LAYOUT_DEFAULT);
  func.add_int("columns")
      .label("")
      .description("Number of items to display per row, for GRID layout")
      .default_value(9)
      .range(0, INT_MAX)
      .deprecated(
          "Unused but kept for compatibility reasons. Setting the parameter "
          "has no effect, there will always be a single column.",
          501,
          600);
  func.add_bool("sort_reverse").label("").description("Display items in reverse order by default");
  func.add_bool("sort_lock").label("").description("Lock display order to default value");

  func = srna.add_function("template_running_jobs", "template_running_jobs");
  func.use_context();

  srna.add_function("template_operator_search", "uiTemplateOperatorSearch");
  srna.add_function("template_menu_search", "uiTemplateMenuSearch");

  func = srna.add_function("template_header_3D_mode", "template_header3D_mode");
  func.use_context().description("");

  func = srna.add_function("template_edit_mode_selection", "uiTemplateEditModeSelection");
  func.use_context().description(
      "Inserts common 3DView Edit modes header UI (selector for selection mode)");

  func = srna.add_function("template_reports_banner", "uiTemplateReportsBanner");
  func.use_context();

  func = srna.add_function("template_input_status", "uiTemplateInputStatus");
  func.use_context();

  func = srna.add_function("template_status_info", "uiTemplateStatusInfo");
  func.use_context();

  func = srna.add_function("template_node_link", "uiTemplateNodeLink");
  func.use_context();
  func.add_pointer("ntree")
      .struct_type("NodeTree")
      .label("")
      .description("Node tree containing the node")
      .required();
  func.add_pointer("node")
      .struct_type("Node")
      .label("")
      .description("Node owning the socket")
      .required();
  func.add_pointer("socket")
      .struct_type("NodeSocket")
      .label("")
      .description("Socket to display the link for")
      .required();

  func = srna.add_function("template_node_view", "uiTemplateNodeView");
  func.use_context();
  func.add_pointer("ntree")
      .struct_type("NodeTree")
      .label("")
      .description("Node tree containing the node")
      .required();
  func.add_pointer("node").struct_type("Node").label("").description("Node to display").required();
  func.add_pointer("socket")
      .struct_type("NodeSocket")
      .label("")
      .description("Socket to display")
      .required();

  func = srna.add_function("template_node_operator_registration_errors",
                           "rna_uiLayout_template_node_operator_registration_errors");
  func.add_string("idname").label("");

  func = srna.add_function("template_node_asset_menu_items",
                           "rna_uiLayout_template_node_asset_menu_items");
  func.use_context();
  func.add_string("catalog_path").label("");
  func.add_enum("operator")
      .label("Operator")
      .description("The operator the asset menu will use")
      .items(rna_enum_template_node_operator_type)
      .default_value(int(ui::NodeAssetMenuOperatorType::Add));

  func = srna.add_function("template_modifier_asset_menu_items",
                           "rna_uiLayout_template_modifier_asset_menu_items");
  func.use_context();
  func.add_string("catalog_path").label("");
  func.add_bool("skip_essentials").label("");

  func = srna.add_function("template_node_operator_asset_menu_items",
                           "rna_uiLayout_template_node_operator_asset_menu_items");
  func.use_context();
  func.add_string("catalog_path").label("");

  func = srna.add_function("template_node_operator_asset_root_items",
                           "rna_uiLayout_template_node_operator_root_items");
  func.use_context();

  func = srna.add_function("template_texture_user", "uiTemplateTextureUser");
  func.use_context();

  func = srna.add_function("template_keymap_item_properties", "uiTemplateKeymapItemProperties");
  func.add_pointer("item")
      .struct_type("KeyMapItem")
      .label("")
      .never_null()
      .required()
      .rna_pointer();

  func = srna.add_function("template_component_menu", "template_component_menu");
  func.description("Item. Display expanded property in a popup menu");
  func.add_pointer("data")
      .struct_type("AnyType")
      .label("")
      .description("Data from which to take property")
      .required()
      .rna_pointer();
  func.add_string("property").label("").description("Identifier of property in data").required();
  func.add_string("name").label("");

  /* color management templates */
  func = srna.add_function("template_colorspace_settings", "template_colorspace_settings");
  func.description("Item. A widget to control input color space settings.");
  api_ui_item_rna_common(func);

  func = srna.add_function("template_colormanaged_view_settings",
                           "template_colormanaged_view_settings");
  func.description("Item. A widget to control color managed view settings.").use_context();
  api_ui_item_rna_common(func);
#  if 0
  func.add_bool("show_global_settings")
      .label("")
      .description("Show widgets to control global color management settings");
#  endif

  /* node socket icon */
  func = srna.add_function("template_node_socket", "template_node_socket");
  func.description("Node Socket Icon").use_context();
  func.add_float_array("color", 4)
      .label("Color")
      .default_value(node_socket_color_default)
      .range(0.0f, 1.0f)
      .step(1);

  func = srna.add_function("template_cache_file", "rna_template_cache_file");
  func.description("Item(s). User interface for selecting cache files and their source paths")
      .use_context();
  api_ui_item_rna_common(func);

  func = srna.add_function("template_cache_file_velocity", "rna_template_cache_file_velocity");
  func.description("Show cache files velocity properties");
  api_ui_item_rna_common(func);

  func = srna.add_function("template_cache_file_time_settings",
                           "rna_template_cache_file_time_settings");
  func.description("Show cache files time settings");
  api_ui_item_rna_common(func);

  func = srna.add_function("template_cache_file_layers", "rna_template_uilist_flags");
  func.description("Show cache files override layers properties").use_context();
  api_ui_item_rna_common(func);

  func = srna.add_function("template_recent_files", "rna_uiTemplateRecentFiles");
  func.description("Show list of recently saved .blend files, with active project files first");
  func.add_int("rows")
      .label("")
      .description("Maximum number of items to show")
      .default_value(6)
      .range(1, INT_MAX);
  func.add_enum("filter")
      .label("")
      .description("Files to show, with rows distributed as if showing all files")
      .items(recent_files_filter_items)
      .default_value(int(ui::RecentFilesFilter::All));
  func.add_float("project_ratio", PROP_FACTOR)
      .label("")
      .description("Ratio of rows reserved for project files, relative to other recent files")
      .default_value(0.5f)
      .range(0.0f, 1.0f)
      .step(1);
  func.add_int("found")
      .label("")
      .description("Number of items drawn")
      .range(0, INT_MAX)
      .function_return();

  func = srna.add_function("template_recent_projects", "template_recent_projects");
  func.description("Show list of recently opened projects");
  func.add_int("rows")
      .label("")
      .description("Maximum number of items to show")
      .default_value(6)
      .range(1, INT_MAX);
  func.add_int("found")
      .label("")
      .description("Number of items drawn")
      .range(0, INT_MAX)
      .function_return();

  func = srna.add_function("template_project_splash", "template_project_splash");
  func.use_context().description(
      "Show the splash artwork of the active project, with buttons to set and clear it");

  func = srna.add_function("template_file_select_path", "template_file_select_path");
  func.description("Item. A text button to set the active file browser path.");
  func.add_pointer("params")
      .struct_type("FileSelectParams")
      .label("")
      .description("File browser parameters whose path is edited")
      .required();
  func.use_context();

  func = srna.add_function("template_event_from_keymap_item",
                           "rna_template_event_from_keymap_item");
  func.description("Display keymap item as icons/text");
  func.add_pointer("item").struct_type("KeyMapItem").label("Item").never_null().required();
  api_ui_item_common_text(func);

  func = srna.add_function("template_light_linking_collection",
                           "template_light_linking_collection");
  func.description("Visualization of a content of a light linking collection").use_context();
  func.add_pointer("context_layout")
      .struct_type("UILayout")
      .label("")
      .description("Layout to set active list element as context properties")
      .never_null()
      .required();
  api_ui_item_rna_common(func);

  func = srna.add_function("template_bone_collection_tree", "template_bone_collection_tree");
  func.description("Show bone collections tree").use_context();

  func = srna.add_function("template_dynamic_override_tree", "template_dynamic_override_tree");
  func.description(
          "A tree-view of all rules and properties defined in the active Dynamic Override")
      .use_context();
  func.add_pointer("context_layout")
      .struct_type("UILayout")
      .label("")
      .description("Layout to set active list element as context properties")
      .never_null()
      .required();

  func = srna.add_function("template_project_asset_libraries_tree",
                           "template_project_asset_libraries_tree");
  func.description("Show current project's asset library tree").use_context();

  func = srna.add_function("template_grease_pencil_layer_tree",
                           "template_grease_pencil_layer_tree");
  func.description("View of the active Grease Pencil layer tree").use_context();

  func = srna.add_function("template_node_tree_interface", "template_tree_interface");
  func.description("Show a node tree interface").use_context();
  func.add_pointer("interface")
      .struct_type("NodeTreeInterface")
      .label("Node Tree Interface")
      .description("Interface of a node tree to display")
      .never_null()
      .required()
      .rna_pointer();

  func = srna.add_function("template_node_inputs", "template_node_inputs");
  func.description("Show a node settings and input socket values").use_context();
  func.add_pointer("node")
      .struct_type("Node")
      .label("Node")
      .description("Display inputs of this node")
      .never_null()
      .required()
      .rna_pointer();

  func = srna.add_function("template_compositor_strip_inputs", "template_compositor_strip_inputs");
  func.description("Show the compositor node group input values for a compositor effect strip")
      .use_context();
  func.add_pointer("strip")
      .struct_type("Strip")
      .label("Strip")
      .description("Compositor effect strip")
      .never_null()
      .required()
      .rna_pointer();

  func = srna.add_function("template_asset_shelf_popover", "rna_uiTemplateAssetShelfPopover");
  func.description("Create a button to open an asset shelf in a popover").use_context();
  func.add_string("asset_shelf")
      .label("")
      .description("Identifier of the asset shelf to display (``bl_idname``)")
      .required();
  func.add_string("name")
      .label("")
      .description("Optional name to indicate the active asset")
      .never_null(false);
  func.add_enum("icon")
      .items(rna_enum_icon_items)
      .label("Icon")
      .description("Override automatic icon of the item");
  func.add_int("icon_value", PROP_UNSIGNED)
      .label("Icon Value")
      .description("Override automatic icon of the item");

  /* A version of `operator` that defines a [Cancel, Confirm] pair of buttons. */
  func = srna.add_function("template_popup_confirm", "rna_uiTemplatePopupConfirm");
  api_ui_item_op_common(func);
  func.add_string("cancel_text")
      .label("")
      .description("Optional text to use for the cancel, not shown when an empty string");
  func.add_bool("cancel_default").label("").description("Cancel button by default");
  func.description(
          "Add confirm & cancel buttons into a popup which will close the popup when pressed")
      .use_reports();

  func.add_pointer("properties")
      .struct_type("OperatorProperties")
      .label("")
      .description("Operator properties to fill in")
      .required()
      .rna_pointer()
      .function_return();

  func = srna.add_function("template_shape_key_tree", "ed::object::shapekey::template_tree");
  func.description("Shape Key tree view").use_context();
}

}  // namespace blender

#endif
