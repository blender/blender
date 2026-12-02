/* SPDX-FileCopyrightText: 2008 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edinterface
 *
 * PopUp Menu Region
 */

#include <algorithm>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <functional>

#include "MEM_guardedalloc.h"

#include "DNA_userdef_types.h"

#include "BLI_hash.hh"
#include "BLI_listbase.hh"
#include "BLI_math_vector_c.hh"
#include "BLI_rect.hh"
#include "BLI_string_utf8.hh"
#include "BLI_utildefines.hh"

#include "BKE_context.hh"
#include "BKE_report.hh"
#include "BKE_screen.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#include "RNA_access.hh"

#include "UI_interface_layout.hh"

#include "BLT_translation.hh"

#include "ED_screen.hh"

#include "interface_intern.hh"
#include "interface_regions_intern.hh"

namespace blender::ui {

/* -------------------------------------------------------------------- */
/** \name Utility Functions
 * \{ */

bool button_menu_step_poll(const Button *but)
{
  BLI_assert(but->type == ButtonType::Menu);

  /* currently only RNA buttons */
  return ((but->menu_step_func != nullptr) ||
          (but->rnaprop && RNA_property_type(but->rnaprop) == PROP_ENUM));
}

int button_menu_step(Button *but, int direction)
{
  if (button_menu_step_poll(but)) {
    if (but->menu_step_func) {
      return but->menu_step_func(
          static_cast<bContext *>(but->block->evil_C), direction, but->poin);
    }

    const int curval = RNA_property_enum_get(&but->rnapoin, but->rnaprop);
    return RNA_property_enum_step(static_cast<bContext *>(but->block->evil_C),
                                  &but->rnapoin,
                                  but->rnaprop,
                                  curval,
                                  direction);
  }

  printf("%s: cannot cycle button '%s'\n", __func__, but->str.c_str());
  return 0;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Popup Menu Memory
 *
 * Support menu-memory, a feature that positions the cursor
 * over the previously used menu item.
 *
 * \note This is stored for each unique menu title.
 * \{ */

static uint popup_string_hash(const StringRef str, const bool use_sep)
{
  /* sometimes button contains hotkey, sometimes not, strip for proper compare */
  const size_t sep_index = use_sep ? str.find_first_of(UI_SEP_CHAR) : StringRef::not_found;
  const StringRef before_hotkey = sep_index == StringRef::not_found ? str :
                                                                      str.substr(0, sep_index);

  return get_default_hash(before_hotkey);
}

uint popup_menu_hash(const StringRef str)
{
  return get_default_hash(str);
}

/* but == nullptr read, otherwise set */
static Button *popup_menu_memory__internal(Block *block, Button *but)
{
  static uint mem[256];
  static bool first = true;

  const uint hash = block->puphash;
  const uint hash_mod = hash & 255;

  if (first) {
    /* init */
    memset(mem, -1, sizeof(mem));
    first = false;
  }

  if (but) {
    /* set */
    mem[hash_mod] = popup_string_hash(but->str, but->flag & BUT_HAS_SEP_CHAR);
    return nullptr;
  }

  /* get */
  for (Button &but_iter : block->buttons()) {
    /* Prevent labels (typically headings), from being returned in the case the text
     * happens to matches one of the menu items.
     * Skip separators too as checking them is redundant. */
    if (ELEM(but_iter.type, ButtonType::Label, ButtonType::Sepr, ButtonType::SeprLine)) {
      continue;
    }
    if (mem[hash_mod] == popup_string_hash(but_iter.str, but_iter.flag & BUT_HAS_SEP_CHAR)) {
      return &but_iter;
    }
  }

  return nullptr;
}

Button *popup_menu_memory_get(Block *block)
{
  return popup_menu_memory__internal(block, nullptr);
}

void popup_menu_memory_set(Block *block, Button *but)
{
  popup_menu_memory__internal(block, but);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Popup Menu with Callback or String
 * \{ */

struct PopupMenu {
  Block *block;
  Layout *layout;
  Button *but;
  ARegion *butregion;

  /* Menu hash is created from this, to keep a memory of recently opened menus. */
  StringRef title;

  int mx, my;
  bool popup, slideout;

  std::function<void(bContext *C, Layout *layout)> menu_func;
};

/**
 * \param title: Optional. If set, it will be used to store recently opened menus so they can be
 *               opened with the mouse over the last chosen entry again.
 */
static void popup_menu_create_block(bContext *C,
                                    PopupMenu *pup,
                                    const StringRef title,
                                    const StringRef block_name)
{
  const uiStyle *style = style_get_dpi();

  pup->block = block_begin(C, nullptr, block_name, EmbossType::Pulldown);

  /* A title is only provided when a Menu has a label, this is not always the case, see e.g.
   * `VIEW3D_MT_edit_mesh_context_menu` -- this specifies its own label inside the draw function
   * depending on vertex/edge/face mode. We still want to flag the Block (but only insert into
   * the `puphash` if we have a title provided). Choosing an entry in a menu will still handle
   * `puphash` later (see `button_activate_exit`) though multiple menus without a label might fight
   * for the same storage of the menu memory. Using `idname` instead (or in combination with the
   * label) for the hash could be investigated to solve this. */
  pup->block->flag |= BLOCK_POPUP_MEMORY;
  if (!title.is_empty()) {
    pup->block->puphash = popup_menu_hash(title);
  }
  pup->layout = &block_layout(pup->block,
                              LayoutDirection::Vertical,
                              LayoutType::Menu,
                              0,
                              0,
                              200,
                              0,
                              UI_MENU_PADDING,
                              style);

  /* NOTE: this intentionally differs from the menu & sub-menu default because many operators
   * use popups like this to select one of their options -
   * where having invoke doesn't make sense.
   * When the menu was opened from a button, use invoke still for compatibility. This used to be
   * the default and changing now could cause issues. */
  const wm::OpCallContext opcontext = pup->but ? wm::OpCallContext::InvokeRegionWin :
                                                 wm::OpCallContext::ExecRegionWin;

  pup->layout->operator_context_set(opcontext);

  if (pup->but) {
    if (pup->but->context) {
      pup->layout->context_copy(pup->but->context);
    }
  }
}

static Block *block_func_POPUP(bContext *C, PopupBlockHandle *handle, void *arg_pup)
{
  PopupMenu *pup = static_cast<PopupMenu *>(arg_pup);

  int minwidth = 0;

  if (!pup->layout) {
    popup_menu_create_block(C, pup, pup->title, __func__);

    if (pup->menu_func) {
      pup->block->handle = handle;
      pup->menu_func(C, pup->layout);
      pup->block->handle = nullptr;
    }

    if (pup->layout->ui_units_x() != 0.0f) {
      /* Use the minimum width from the layout if it's set. */
      minwidth = pup->layout->ui_units_x() * UI_UNIT_X;
    }

    pup->layout = nullptr;
  }

  /* Find block minimum width. */
  if (minwidth) {
    /* Skip. */
  }
  else if (pup->but) {
    /* Minimum width to enforce. */
    if (!pup->but->drawstr.empty()) {
      minwidth = BLI_rctf_size_x(&pup->but->rect);
    }
    else {
      /* For buttons with no text, use the minimum (typically icon only). */
      minwidth = UI_MENU_WIDTH_MIN;
    }
  }
  else {
    minwidth = UI_MENU_WIDTH_MIN;
  }

  /* Find block direction. */
  char direction;
  if (pup->but) {
    if (pup->block->direction != 0) {
      /* allow overriding the direction from menu_func */
      direction = pup->block->direction;
    }
    else {
      direction = UI_DIR_DOWN;
    }
  }
  else {
    direction = UI_DIR_DOWN;
  }

  bool flip = (direction == UI_DIR_DOWN);

  Block *block = pup->block;

  /* in some cases we create the block before the region,
   * so we set it delayed here if necessary */
  if (BLI_findindex(&handle->region->runtime->uiblocks, block) == -1) {
    block_region_set(block, handle->region);
  }

  block->direction = direction;

  block_layout_resolve(block);

  block_flag_enable(block, BLOCK_MOVEMOUSE_QUIT | BLOCK_NUMSELECT);

  if (pup->popup) {
    int offset[2] = {0, 0};

    Button *but_activate = nullptr;
    block_flag_enable(block, BLOCK_LOOP);
    block_theme_style_set(block, BLOCK_THEME_STYLE_POPUP);
    block_direction_set(block, direction);

    /* offset the mouse position, possibly based on earlier selection */
    if (!handle->refresh) {
      Button *bt;
      if ((block->flag & BLOCK_POPUP_MEMORY) && (bt = popup_menu_memory_get(block))) {
        /* position mouse on last clicked item, at 0.8*width of the
         * button, so it doesn't overlap the text too much, also note
         * the offset is negative because we are inverse moving the
         * block to be under the mouse */
        offset[0] = -(bt->rect.xmin + 0.8f * BLI_rctf_size_x(&bt->rect));
        offset[1] = -(bt->rect.ymin + 0.5f * UI_UNIT_Y);

        if (button_is_editable(bt)) {
          but_activate = bt;
        }
      }
      else {
        /* position mouse at 0.8*width of the button and below the tile
         * on the first item */
        offset[0] = 0;
        for (const Button &but_iter : block->buttons()) {
          offset[0] = min_ii(offset[0],
                             -(but_iter.rect.xmin + 0.8f * BLI_rctf_size_x(&but_iter.rect)));
        }

        offset[1] = 2.1 * UI_UNIT_Y;

        for (Button &but_iter : block->buttons()) {
          if (button_is_editable(&but_iter)) {
            but_activate = &but_iter;
            break;
          }
        }
      }
      copy_v2_v2_int(handle->prev_bounds_offset, offset);
    }
    else {
      copy_v2_v2_int(offset, handle->prev_bounds_offset);
    }

    /* in rare cases this is needed since moving the popup
     * to be within the window bounds may move it away from the mouse,
     * This ensures we set an item to be active. */
    if (but_activate) {
      ARegion *region = CTX_wm_region(C);
      if (region && region->regiontype == RGN_TYPE_TOOLS && but_activate->block &&
          (but_activate->block->flag & BLOCK_POPUP_HOLD))
      {
        /* In Toolbars, highlight the button with select color. */
        but_activate->flag |= UI_SELECT_DRAW;
      }
      button_activate_over(C, handle->region, but_activate);
    }

    block->minbounds = minwidth;
    block_bounds_set_menu(block, 1, offset);
  }
  else {
    /* for a header menu we set the direction automatic */
    if (!pup->slideout && flip) {
      ARegion *region = CTX_wm_region(C);
      if (region) {
        if (RGN_TYPE_IS_HEADER_ANY(region->regiontype)) {
          if (RGN_ALIGN_ENUM_FROM_MASK(region->alignment) == RGN_ALIGN_BOTTOM) {
            block_direction_set(block, UI_DIR_UP);
          }
        }
      }
    }

    block->minbounds = minwidth;
    block_bounds_set_text(block, 3.0f * UI_UNIT_X);
  }

  /* if menu slides out of other menu, override direction */
  if (pup->slideout) {
    block_direction_set(block, UI_DIR_RIGHT);
  }

  return pup->block;
}

static void block_free_func_POPUP(void *arg_pup)
{
  PopupMenu *pup = static_cast<PopupMenu *>(arg_pup);
  MEM_delete(pup);
}

static PopupBlockHandle *popup_menu_create_impl(
    bContext *C,
    ARegion *butregion,
    Button *but,
    const char *title,
    std::function<void(bContext *, Layout *)> menu_func,
    const bool can_refresh)
{
  wmWindow *window = CTX_wm_window(C);

  PopupMenu *pup = MEM_new<PopupMenu>(__func__);
  pup->title = title;
  /* menu is created from a callback */
  pup->menu_func = menu_func;
  if (but) {
    pup->slideout = block_is_menu(but->block);
    pup->but = but;

    if (but->type == ButtonType::Pulldown) {
      WorkspaceStatus status(C);
      status.item(IFACE_("Search"), ICON_EVENT_SPACEKEY);
    }
  }

  if (!but) {
    /* no button to start from, means we are a popup */
    pup->mx = window->runtime->eventstate->xy[0];
    pup->my = window->runtime->eventstate->xy[1];
    pup->popup = true;
  }
  PopupBlockHandle *handle = popup_block_create(
      C, butregion, but, nullptr, block_func_POPUP, pup, block_free_func_POPUP, can_refresh);

  if (!but) {
    handle->popup = true;

    popup_handlers_add(C, &window->runtime->modalhandlers, handle, 0);
    WM_event_add_mousemove(window);
  }

  return handle;
}

PopupBlockHandle *popup_menu_create(bContext *C,
                                    ARegion *butregion,
                                    Button *but,
                                    MenuCreateFunc menu_func,
                                    void *arg,
                                    const bool can_refresh)
{
  return popup_menu_create_impl(
      C,
      butregion,
      but,
      nullptr,
      [menu_func, arg](bContext *C, Layout *layout) { menu_func(C, layout, arg); },
      can_refresh);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Popup Menu API with begin & end
 * \{ */

static void create_title_button(Layout &layout, const char *title, int icon)
{
  Block *block = layout.block();
  char titlestr[256];

  if (icon) {
    SNPRINTF_UTF8(titlestr, " %s", title);
    uiDefIconTextBut(block, ButtonType::Label, icon, titlestr, 0, 0, 200, UI_UNIT_Y, nullptr, "");
  }
  else {
    Button *but = uiDefBut(
        block, ButtonType::Label, title, 0, 0, 200, UI_UNIT_Y, nullptr, 0.0, 0.0, "");
    but->drawflag = BUT_TEXT_LEFT;
  }

  layout.separator();
}

PopupMenu *popup_menu_begin_ex(bContext *C, const char *title, const char *block_name, int icon)
{
  PopupMenu *pup = MEM_new<PopupMenu>(__func__);

  pup->title = title;

  popup_menu_create_block(C, pup, title, block_name);

  /* create in advance so we can let buttons point to retval already */
  pup->block->handle = MEM_new<PopupBlockHandle>(__func__);

  if (title[0]) {
    create_title_button(*pup->layout, title, icon);
  }

  return pup;
}

PopupMenu *popup_menu_begin(bContext *C, const char *title, int icon)
{
  return popup_menu_begin_ex(C, title, __func__, icon);
}

void popup_menu_but_set(PopupMenu *pup, ARegion *butregion, Button *but)
{
  pup->but = but;
  pup->butregion = butregion;
}

void popup_menu_end(bContext *C, PopupMenu *pup)
{
  wmWindow *window = CTX_wm_window(C);

  pup->popup = true;
  pup->mx = window->runtime->eventstate->xy[0];
  pup->my = window->runtime->eventstate->xy[1];

  Button *but = nullptr;
  ARegion *butregion = nullptr;
  if (pup->but) {
    but = pup->but;
    butregion = pup->butregion;
  }

  PopupBlockHandle *menu = popup_block_create(
      C, butregion, but, nullptr, block_func_POPUP, pup, nullptr, false);
  menu->popup = true;

  popup_handlers_add(C, &window->runtime->modalhandlers, menu, 0);
  WM_event_add_mousemove(window);

  MEM_delete(pup);
}

bool popup_menu_end_or_cancel(bContext *C, PopupMenu *pup)
{
  if (!block_is_empty_ex(pup->block, true)) {
    popup_menu_end(C, pup);
    return true;
  }
  block_layout_resolve(pup->block);
  MEM_delete(pup->block->handle);
  block_free(C, pup->block);
  MEM_delete(pup);
  return false;
}

Layout *popup_menu_layout(PopupMenu *pup)
{
  return pup->layout;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Standard Popup Menus
 * \{ */

void popup_menu_reports(bContext *C, ReportList *reports)
{
  PopupMenu *pup = nullptr;
  Layout *layout;

  if (!CTX_wm_window(C)) {
    return;
  }

  BKE_reports_lock(reports);

  for (Report &report : reports->list) {
    int icon;
    const char *msg, *msg_next;

    if (report.type < reports->printlevel) {
      continue;
    }

    if (pup == nullptr) {
      char title[UI_MAX_DRAW_STR];
      SNPRINTF_UTF8(title, "%s: %s", RPT_("Report"), report.typestr);
      /* popup_menu stuff does just what we need (but pass meaningful block name) */
      pup = popup_menu_begin_ex(C, title, __func__, ICON_NONE);
      layout = popup_menu_layout(pup);
    }
    else {
      layout->separator();
    }

    /* split each newline into a label */
    msg = report.message;
    icon = icon_from_report_type(report.type);
    do {
      char buf[UI_MAX_DRAW_STR];
      msg_next = strchr(msg, '\n');
      if (msg_next) {
        msg_next++;
        STRNCPY_UTF8(MutableCStr(buf).take_front(msg_next - msg), msg);
        msg = buf;
      }
      layout->label(msg, icon);
      icon = ICON_NONE;
    } while ((msg = msg_next) && *msg);
  }

  BKE_reports_unlock(reports);

  if (pup) {
    popup_menu_end(C, pup);
  }
}

static void popup_menu_create_from_menutype(bContext *C,
                                            MenuType *mt,
                                            const char *title,
                                            const int icon)
{
  PopupBlockHandle *handle = popup_menu_create_impl(
      C,
      nullptr,
      nullptr,
      title,
      [mt, title, icon](bContext *C, Layout *layout) -> void {
        if (title && title[0]) {
          create_title_button(*layout, title, icon);
        }
        item_menutype_func(C, layout, mt);
      },
      true);
  handle->srna_owner = mt->rna_ext.srna;
  STRNCPY_UTF8(handle->menu_idname, mt->idname);

  WorkspaceStatus status(C);
  if (flag_is_set(mt->flag, MenuTypeFlag::SearchOnKeyPress)) {
    status.range(IFACE_("Search"), ICON_EVENT_A, ICON_EVENT_Z);
  }
  else if (mt->idname[0]) {
    status.item(IFACE_("Search"), ICON_EVENT_SPACEKEY);
  }
}

wmOperatorStatus popup_menu_invoke(bContext *C, const char *idname, ReportList *reports)
{
  MenuType *mt = WM_menutype_find(idname, true);

  if (mt == nullptr) {
    BKE_reportf(reports, RPT_ERROR, "Menu \"%s\" not found", idname);
    return OPERATOR_CANCELLED;
  }

  if (WM_menutype_poll(C, mt) == false) {
    /* cancel but allow event to pass through, just like operators do */
    return (OPERATOR_CANCELLED | OPERATOR_PASS_THROUGH);
  }
  /* For now always recreate menus on redraw that were invoked with this function. Maybe we want to
   * make that optional somehow. */
  const bool allow_refresh = true;

  const char *title = CTX_IFACE_(mt->translation_context, mt->label);
  if (allow_refresh) {
    popup_menu_create_from_menutype(C, mt, title, ICON_NONE);
  }
  else {
    /* If no refresh is needed, create the block directly. */
    PopupMenu *pup = popup_menu_begin(C, title, ICON_NONE);
    Layout *layout = popup_menu_layout(pup);
    menutype_draw(C, mt, layout);
    popup_menu_end(C, pup);
  }

  return OPERATOR_INTERFACE;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Popup Block API
 * \{ */

void popup_block_invoke_ex(bContext *C,
                           PopupBlockCreateFunc func,
                           void *arg,
                           FreeArgFunc arg_free,
                           const bool can_refresh,
                           StructRNA *srna_owner)
{
  wmWindow *window = CTX_wm_window(C);

  PopupBlockHandle *handle = popup_block_create(
      C, nullptr, nullptr, func, nullptr, arg, arg_free, can_refresh);
  handle->popup = true;
  handle->srna_owner = srna_owner;

  /* Clear the status bar. */
  WorkspaceStatus status(C);
  status.item(" ", ICON_NONE);

  popup_handlers_add(C, &window->runtime->modalhandlers, handle, 0);
  block_active_only_flagged_buttons(C, handle->region, handle->region->runtime->uiblocks.first());
  WM_event_add_mousemove(window);
}

void popup_block_invoke(
    bContext *C, PopupBlockCreateFunc func, void *arg, FreeArgFunc arg_free, StructRNA *srna_owner)
{
  popup_block_invoke_ex(C, func, arg, arg_free, true, srna_owner);
}

void popup_block_ex(bContext *C,
                    PopupBlockCreateFunc func,
                    PopupBlockHandleFunc popup_func,
                    PopupBlockCancelFunc cancel_func,
                    void *arg,
                    wmOperator *op)
{
  wmWindow *window = CTX_wm_window(C);

  PopupBlockHandle *handle = popup_block_create(
      C, nullptr, nullptr, func, nullptr, arg, nullptr, true);
  handle->popup = true;
  handle->retvalue = 1;

  handle->popup_op = op;
  if (op) {
    handle->srna_owner = op->type->srna;
  }
  handle->popup_arg = arg;
  handle->popup_func = popup_func;
  handle->cancel_func = cancel_func;
  // handle->opcontext = opcontext;

  /* Clear the status bar. */
  WorkspaceStatus status(C);
  status.item(" ", ICON_NONE);

  popup_handlers_add(C, &window->runtime->modalhandlers, handle, 0);
  block_active_only_flagged_buttons(C, handle->region, handle->region->runtime->uiblocks.first());
  WM_event_add_mousemove(window);
}

static void popup_block_template_close_cb(bContext *C, void *arg1, void * /*arg2*/)
{
  Block *block = static_cast<Block *>(arg1);

  PopupBlockHandle *handle = block->handle;
  if (handle == nullptr) {
    printf("Error: used outside of a popup!\n");
    return;
  }

  wmWindow *win = CTX_wm_window(C);
  popup_menu_retval_set(block, RETURN_CANCEL, true);

  if (handle->cancel_func) {
    handle->cancel_func(C, handle->popup_arg);
  }

  popup_block_close(C, win, block);
}

bool popup_block_template_confirm_is_supported(const Block *block)
{
  if (block->flag & (BLOCK_KEEP_OPEN | BLOCK_POPOVER)) {
    return true;
  }
  return false;
}

void popup_block_template_confirm(Block *block,
                                  const bool cancel_default,
                                  FunctionRef<Button *()> confirm_fn,
                                  FunctionRef<Button *()> cancel_fn)
{
#ifdef _WIN32
  const bool windows_layout = true;
#else
  const bool windows_layout = false;
#endif
  FunctionRef<Button *()> *button_functions[2];
  if (windows_layout) {
    ARRAY_SET_ITEMS(button_functions, &confirm_fn, &cancel_fn);
  }
  else {
    ARRAY_SET_ITEMS(button_functions, &cancel_fn, &confirm_fn);
  }

  for (int i = 0; i < ARRAY_SIZE(button_functions); i++) {
    FunctionRef<Button *()> *but_fn = button_functions[i];
    if (Button *but = (*but_fn)()) {
      const bool is_cancel = (but_fn == &cancel_fn);
      if ((block->flag & BLOCK_LOOP) == 0) {
        button_func_set(but, popup_block_template_close_cb, block, nullptr);
      }
      if (is_cancel == cancel_default) {
        /* An active button shouldn't exist, if it does, never set another. */
        if (!block_has_active_default_button(block)) {
          button_flag_enable(but, BUT_ACTIVE_DEFAULT);
        }
      }
    }
  }
}

void popup_block_template_confirm_op(Layout *layout,
                                     wmOperatorType *ot,
                                     const std::optional<StringRef> confirm_text_opt,
                                     const std::optional<StringRef> cancel_text_opt,
                                     const int icon,
                                     bool cancel_default,
                                     PointerRNA *r_ptr)
{
  Block *block = layout->block();

  const StringRef confirm_text = confirm_text_opt.value_or(IFACE_("OK"));
  const StringRef cancel_text = cancel_text_opt.value_or(IFACE_("Cancel"));

  /* Use a split so both buttons are the same size. */
  const bool show_confirm = !confirm_text.is_empty();
  const bool show_cancel = !cancel_text.is_empty();
  Layout &row = (show_confirm && show_cancel) ? layout->split(0.5f, false) : *layout;

  /* When only one button is shown, make it default. */
  if (!show_confirm) {
    cancel_default = true;
  }

  auto confirm_fn = [&row, &ot, &confirm_text, &icon, &r_ptr, &show_confirm]() -> Button * {
    if (!show_confirm) {
      return nullptr;
    }
    Block *block = row.block();
    const Button *but_ref = block->last_but();
    *r_ptr = row.op(ot, confirm_text, icon, row.operator_context(), UI_ITEM_NONE);

    if (block->buttons_ptrs.is_empty() || but_ref == block->buttons_ptrs.last().get()) {
      return nullptr;
    }
    return block->buttons_ptrs.last().get();
  };

  auto cancel_fn = [&row, &cancel_text, &show_cancel]() -> Button * {
    if (!show_cancel) {
      return nullptr;
    }
    Block *block = row.block();
    Button *but = uiDefIconTextBut(block,
                                   ButtonType::But,
                                   ICON_NONE,
                                   cancel_text,
                                   0,
                                   0,
                                   UI_UNIT_X, /* Ignored, as a split is used. */
                                   UI_UNIT_Y,
                                   nullptr,
                                   "");
    return but;
  };

  popup_block_template_confirm(block, cancel_default, confirm_fn, cancel_fn);
}

#if 0 /* UNUSED */
void uiPupBlockOperator(bContext *C,
                        uiBlockCreateFunc func,
                        wmOperator *op,
                        wm::OpCallContext opcontext)
{
  wmWindow *window = CTX_wm_window(C);

  PopupBlockHandle *handle = popup_block_create(C, nullptr, nullptr, func, nullptr, op, nullptr, true);
  handle->popup = 1;
  handle->retvalue = 1;

  handle->popup_arg = op;
  handle->popup_func = operator_cb;
  handle->cancel_func = confirm_cancel_operator;
  handle->opcontext = opcontext;

  popup_handlers_add(C, &window->runtime->modalhandlers, handle, 0);
  WM_event_add_mousemove(C);
}
#endif

void popup_block_close(bContext *C, wmWindow *win, Block *block)
{
  /* if loading new .blend while popup is open, window will be nullptr */
  if (block->handle) {
    if (win) {
      const bScreen *screen = WM_window_get_active_screen(win);

      popup_handlers_remove(&win->runtime->modalhandlers, block->handle);
      popup_block_free(C, block->handle);

      /* In the case we have nested popups,
       * closing one may need to redraw another, see: #48874 */
      for (ARegion &region : screen->regionbase) {
        ED_region_tag_refresh_ui(&region);
      }
    }
  }

  ED_workspace_status_text(C, nullptr);
}

bool popup_block_name_exists(const bScreen *screen, const StringRef name)
{
  for (const ARegion &region : screen->regionbase) {
    for (const Block &block : region.runtime->uiblocks) {
      if (block.name == name) {
        return true;
      }
    }
  }
  return false;
}

bool popup_region_from_operator(const bScreen *screen, const ARegion *region)
{
  /* Walk up parent popups, e.g. a popover opened from an operator dialog. Parents may
   * already be closed, as with a context menu opened from a popover. */
  while (region && BLI_findindex(&screen->regionbase, region) != -1) {
    const Block *block = region->runtime->uiblocks.first();
    if (!(block && block->handle)) {
      return false;
    }
    if (block->handle->popup_op) {
      return true;
    }
    region = block->handle->ctx_region_popup;
  }
  return false;
}

void popup_menu_close(const Block *block, const bool is_cancel)
{
  popup_menu_retval_set(block, is_cancel ? RETURN_CANCEL : RETURN_OK, true);
}

void popup_menu_close_from_but(const Button *but, const bool is_cancel)
{
  popup_menu_close(but->block, is_cancel);
}

/** \} */

}  // namespace blender::ui
