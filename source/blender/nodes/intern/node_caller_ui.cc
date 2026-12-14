/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup nodes
 */

#include <fmt/format.h>

#include "DNA_node_tree_interface_types.h"

#include "NOD_caller_ui.hh"
#include "NOD_socket_usage_inference.hh"

#include "RNA_access.hh"
#include "RNA_types.hh"

#include "BLT_translation.hh"

#include "UI_interface.hh"
#include "UI_interface_c.hh"
#include "UI_interface_layout.hh"

namespace blender::nodes {

static bool interface_panel_has_socket(
    const bNodeTreeInterfacePanel &interface_panel,
    FunctionRef<bool(const bNodeTreeInterfaceSocket &)> fn_input_is_visible)
{
  for (const bNodeTreeInterfaceItem *item : interface_panel.items()) {
    if (item->item_type == NodeTreeInterfaceItemType::Socket) {
      const bNodeTreeInterfaceSocket &socket = *reinterpret_cast<const bNodeTreeInterfaceSocket *>(
          item);
      if (socket.flag & NODE_INTERFACE_SOCKET_HIDE_IN_MODIFIER) {
        continue;
      }
      if (socket.flag & NODE_INTERFACE_SOCKET_INPUT) {
        if (fn_input_is_visible(socket)) {
          return true;
        }
      }
    }
    else if (item->item_type == NodeTreeInterfaceItemType::Panel) {
      const auto &panel_item = *reinterpret_cast<const bNodeTreeInterfacePanel *>(item);
      if (interface_panel_has_socket(panel_item, fn_input_is_visible)) {
        return true;
      }
    }
  }
  return false;
}

static bool interface_panel_affects_output(
    const bNodeTreeInterfacePanel &panel,
    FunctionRef<bool(const bNodeTreeInterfaceSocket &)> fn_input_is_active)
{
  for (const bNodeTreeInterfaceItem *item : panel.items()) {
    if (item->item_type == NodeTreeInterfaceItemType::Socket) {
      const auto &socket = *reinterpret_cast<const bNodeTreeInterfaceSocket *>(item);
      if (socket.flag & NODE_INTERFACE_SOCKET_HIDE_IN_MODIFIER) {
        continue;
      }
      if (!(socket.flag & NODE_INTERFACE_SOCKET_INPUT)) {
        continue;
      }
      if (fn_input_is_active(socket)) {
        return true;
      }
    }
    else if (item->item_type == NodeTreeInterfaceItemType::Panel) {
      const auto &sub_interface_panel = *reinterpret_cast<const bNodeTreeInterfacePanel *>(item);
      if (interface_panel_affects_output(sub_interface_panel, fn_input_is_active)) {
        return true;
      }
    }
  }
  return false;
}

void draw_interface_panel_as_panel(
    const bContext &C,
    ui::Layout &layout,
    PointerRNA *properties_ptr,
    const bNodeTreeInterfacePanel &interface_panel,
    FunctionRef<bool(const bNodeTreeInterfaceSocket &)> fn_input_is_visible,
    FunctionRef<bool(const bNodeTreeInterfaceSocket &)> fn_input_is_active,
    FunctionRef<void(ui::Layout &,
                     const bNodeTreeInterfaceSocket &,
                     PointerRNA *,
                     const std::optional<StringRef>)> fn_draw_property_for_socket)
{
  if (!interface_panel_has_socket(interface_panel, fn_input_is_visible)) {
    return;
  }
  PointerRNA panels_ptr = RNA_pointer_get(properties_ptr, "panels");
  const std::string panel_open_name = fmt::format("open_{}", interface_panel.identifier);
  ui::PanelLayout panel_layout;
  bool skip_first = false;
  /* Check if the panel should have a toggle in the header. */
  const bNodeTreeInterfaceSocket *toggle_socket = interface_panel.header_toggle_socket();
  const StringRef panel_name = interface_panel.name();
  if (toggle_socket && !(toggle_socket->flag & NODE_INTERFACE_SOCKET_HIDE_IN_MODIFIER)) {
    PointerRNA inputs_ptr = RNA_pointer_get(properties_ptr, "inputs");
    PointerRNA toggle_ptr = RNA_pointer_get(&inputs_ptr, toggle_socket->identifier);
    panel_layout = layout.panel_prop_with_bool_header(
        &C, &panels_ptr, panel_open_name, &toggle_ptr, "value", IFACE_(panel_name));
    skip_first = true;
  }
  else {
    panel_layout = layout.panel_prop(&C, &panels_ptr, panel_open_name);
    if (panel_layout.header) {
      panel_layout.header->label(IFACE_(panel_name), ICON_NONE);
    }
  }
  if (!panel_layout.header) {
    return;
  }
  if (!interface_panel_affects_output(interface_panel, fn_input_is_active)) {
    panel_layout.header->active_set(false);
  }
  uiLayoutSetTooltipFunc(
      panel_layout.header,
      [](bContext * /*C*/, void *panel_arg, const StringRef /*tip*/) -> std::string {
        const auto *panel = static_cast<bNodeTreeInterfacePanel *>(panel_arg);
        return panel->description();
      },
      const_cast<bNodeTreeInterfacePanel *>(&interface_panel),
      nullptr,
      nullptr);
  if (panel_layout.body) {
    draw_interface_panel_content(C,
                                 *panel_layout.body,
                                 properties_ptr,
                                 interface_panel,
                                 fn_input_is_visible,
                                 fn_input_is_active,
                                 fn_draw_property_for_socket,
                                 skip_first,
                                 panel_name);
  }
}

void draw_interface_panel_content(
    const bContext &C,
    ui::Layout &layout,
    PointerRNA *properties_ptr,
    const bNodeTreeInterfacePanel &interface_panel,
    FunctionRef<bool(const bNodeTreeInterfaceSocket &)> fn_input_is_visible,
    FunctionRef<bool(const bNodeTreeInterfaceSocket &)> fn_input_is_active,
    FunctionRef<void(ui::Layout &,
                     const bNodeTreeInterfaceSocket &,
                     PointerRNA *,
                     const std::optional<StringRef>)> fn_draw_property_for_socket,
    const bool skip_first,
    const std::optional<StringRef> parent_name)
{
  for (const bNodeTreeInterfaceItem *item : interface_panel.items().drop_front(skip_first ? 1 : 0))
  {
    switch (item->item_type) {
      case NodeTreeInterfaceItemType::Panel: {
        const auto &sub_interface_panel = *reinterpret_cast<const bNodeTreeInterfacePanel *>(item);
        draw_interface_panel_as_panel(C,
                                      layout,
                                      properties_ptr,
                                      sub_interface_panel,
                                      fn_input_is_visible,
                                      fn_input_is_active,
                                      fn_draw_property_for_socket);
        break;
      }
      case NodeTreeInterfaceItemType::Socket: {
        const auto &interface_socket = *reinterpret_cast<const bNodeTreeInterfaceSocket *>(item);
        if (interface_socket.flag & NODE_INTERFACE_SOCKET_INPUT) {
          if (!(interface_socket.flag & NODE_INTERFACE_SOCKET_HIDE_IN_MODIFIER)) {
            PointerRNA inputs_ptr = RNA_pointer_get(properties_ptr, "inputs");
            PointerRNA socket_props_ptr = RNA_pointer_get(&inputs_ptr,
                                                          interface_socket.identifier);
            fn_draw_property_for_socket(layout, interface_socket, &socket_props_ptr, parent_name);
          }
        }
        break;
      }
    }
  }
}

static std::function<void(bContext &)> toggle_expanded_fn(const PointerRNA &ptr,
                                                          const StringRefNull expanded_prop)
{
  return [ptr = ptr, expanded_prop = std::string(expanded_prop)](bContext &C) mutable {
    PropertyRNA *prop = RNA_struct_find_property(&ptr, expanded_prop.c_str());
    if (!prop) {
      return;
    }
    RNA_property_boolean_set(&ptr, prop, !RNA_property_boolean_get(&ptr, prop));
    RNA_property_update(&C, &ptr, prop);
  };
}

static void draw_curve_mapping(ui::Layout &layout,
                               PointerRNA &ptr,
                               const StringRefNull prop_name,
                               const ui::CurveMappingLabels labels,
                               const bool preview,
                               const StringRefNull expanded_prop)
{
  if (preview) {
    ui::template_curve_mapping_preview(
        &layout, &ptr, prop_name, labels, toggle_expanded_fn(ptr, expanded_prop));
  }
  else {
    ui::template_curve_mapping(
        &layout, &ptr, prop_name, labels, false, false, false, false, false);
  }
}

void draw_builtin_closure_value(ui::Layout &layout,
                                PointerRNA &ptr,
                                const ClosureSocketValueType type,
                                const bool preview,
                                const StringRefNull expanded_prop,
                                const StringRefNull curve_mapping_name,
                                const StringRefNull color_ramp_name)
{
  switch (type) {
    case ClosureSocketValueType::None: {
      break;
    }
    case ClosureSocketValueType::FloatCurve: {
      draw_curve_mapping(
          layout, ptr, curve_mapping_name, ui::CurveMappingLabels::None, preview, expanded_prop);
      break;
    }
    case ClosureSocketValueType::VectorCurves: {
      draw_curve_mapping(
          layout, ptr, curve_mapping_name, ui::CurveMappingLabels::XYZ, preview, expanded_prop);
      break;
    }
    case ClosureSocketValueType::RGBCurves: {
      draw_curve_mapping(
          layout, ptr, curve_mapping_name, ui::CurveMappingLabels::CRGB, preview, expanded_prop);
      break;
    }
    case ClosureSocketValueType::ColorRamp: {
      if (preview) {
        ui::template_color_ramp_preview(
            &layout, &ptr, color_ramp_name, toggle_expanded_fn(ptr, expanded_prop));
      }
      else {
        ui::template_color_ramp(&layout, &ptr, color_ramp_name, false);
      }
      break;
    }
  }
}

void draw_builtin_closure_value_panel(const bContext &C,
                                      ui::Layout &layout,
                                      PointerRNA &ptr,
                                      const StringRefNull expanded_prop,
                                      const ClosureSocketValueType type,
                                      const StringRef label,
                                      const bool always_expanded,
                                      const bool optional_label)
{
  if (type == ClosureSocketValueType::None) {
    return;
  }
  if (always_expanded) {
    if (!optional_label) {
      layout.label(label, ICON_NONE);
    }
    draw_builtin_closure_value(layout, ptr, type, false, expanded_prop);
    return;
  }
  ui::PanelLayout panel = layout.panel_prop_custom_header(&C, &ptr, expanded_prop);
  if (!panel.header) {
    return;
  }
  ui::Layout &split = panel.header->split(ui::Layout::PROPERTY_SPLIT_FACTOR, true);
  ui::Layout &name_row = split.row(true);
  name_row.panel_header_arrow(panel.body != nullptr);
  name_row.label(label, ICON_NONE);
  ui::Layout &value_row = split.row(true);
  panel.header->decorator(nullptr, nullptr, 0);
  if (panel.body) {
    draw_builtin_closure_value(*panel.body, ptr, type, false, expanded_prop);
  }
  else {
    draw_builtin_closure_value(value_row, ptr, type, true, expanded_prop);
  }
}

}  // namespace blender::nodes
