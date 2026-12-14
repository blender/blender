/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edinterface
 */

#include "BLI_vector.hh"

#include "BKE_context.hh"
#include "BKE_node.hh"
#include "BKE_node_runtime.hh"
#include "BKE_screen.hh"

#include "BLT_translation.hh"

#include "NOD_caller_ui.hh"
#include "NOD_compositor_nodes_caller_ui.hh"
#include "NOD_node_declaration.hh"
#include "NOD_socket_declarations.hh"

#include "RNA_access.hh"
#include "RNA_prototypes.hh"

#include "UI_interface.hh"
#include "UI_interface_layout.hh"
#include "UI_resources.hh"

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Node Input Buttons Template
 * \{ */

using nodes::ItemDeclaration;
using nodes::LayoutDeclaration;
using nodes::NodeDeclaration;
using nodes::PanelDeclaration;
using nodes::SocketDeclaration;

using ItemIterator = Vector<nodes::ItemDeclarationPtr>::const_iterator;

namespace ui {
namespace nodes {

static void draw_closure_node_input(bContext *C,
                                    Layout &layout,
                                    PointerRNA &socket_ptr,
                                    const bNodeSocket &socket,
                                    const StringRef text)
{
  const auto &default_value = *socket.default_value_typed<bNodeSocketValueClosure>();
  const auto closure_type = ClosureSocketValueType(default_value.type);
  const bool has_widget_value = (closure_type == ClosureSocketValueType::ColorRamp &&
                                 default_value.color_ramp) ||
                                (ELEM(closure_type,
                                      ClosureSocketValueType::FloatCurve,
                                      ClosureSocketValueType::VectorCurves,
                                      ClosureSocketValueType::RGBCurves) &&
                                 default_value.curve_mapping);
  if (!has_widget_value) {
    return;
  }
  const auto *closure_decl = dynamic_cast<const blender::nodes::decl::Closure *>(
      socket.runtime->declaration);
  const bool always_expanded = closure_decl && closure_decl->always_expanded;
  const bool optional_label = closure_decl && closure_decl->optional_label;
  blender::nodes::draw_builtin_closure_value_panel(*C,
                                                   layout.column(false),
                                                   socket_ptr,
                                                   "show_expanded",
                                                   closure_type,
                                                   text,
                                                   always_expanded,
                                                   optional_label);
}

static void draw_node_input(bContext *C, Layout &layout, PointerRNA *node_ptr, bNodeSocket &socket)
{
  BLI_assert(socket.typeinfo != nullptr);
  /* Ignore disabled sockets and linked sockets and sockets without a `draw` callback. */
  if (!socket.is_available()) {
    return;
  }
  if (socket.is_directly_linked()) {
    return;
  }
  if (socket.flag & SOCK_HIDE_VALUE) {
    return;
  }
  if (socket.typeinfo->draw == nullptr) {
    return;
  }
  if (ELEM(socket.type, SOCK_GEOMETRY, SOCK_MATRIX, SOCK_SHADER, SOCK_BUNDLE)) {
    return;
  }
  const bNode &node = *static_cast<bNode *>(node_ptr->data);
  if (node.is_reroute()) {
    return;
  }
  if (socket.idname == StringRef("NodeSocketVirtual")) {
    return;
  }

  PointerRNA socket_ptr = RNA_pointer_create_discrete(node_ptr->owner_id, RNA_NodeSocket, &socket);
  const StringRef text = CTX_IFACE_(bke::node_socket_translation_context(socket),
                                    bke::node_socket_label(socket));
  if (socket.type == SOCK_CLOSURE) {
    draw_closure_node_input(C, layout, socket_ptr, socket, text);
    return;
  }
  Layout &row = layout.row(true);
  socket.typeinfo->draw(C, &row, &socket_ptr, node_ptr, text);
}

static bool panel_has_used_inputs(const bNode &node, const PanelDeclaration &panel_decl)
{
  for (const ItemDeclaration *item_decl : panel_decl.items) {
    if (const auto *socket_decl = dynamic_cast<const SocketDeclaration *>(item_decl)) {
      if (socket_decl->in_out == SOCK_OUT) {
        continue;
      }
      const bNodeSocket &socket = node.socket_by_decl(*socket_decl);
      if (!socket.is_inactive()) {
        return true;
      }
    }
    else if (const auto *sub_panel_decl = dynamic_cast<const PanelDeclaration *>(item_decl)) {
      if (panel_has_used_inputs(node, *sub_panel_decl)) {
        return true;
      }
    }
  }
  return false;
}

static void draw_node_inputs_recursive(bContext *C,
                                       Layout &layout,
                                       bNode &node,
                                       PointerRNA *node_ptr,
                                       const PanelDeclaration &panel_decl)
{
  /* TODO: Use flag on the panel state instead which is better for dynamic panel amounts. */
  const std::string panel_idname = "NodePanel" + std::to_string(panel_decl.identifier);
  PanelLayout panel = layout.panel(C, panel_idname, panel_decl.default_collapsed);
  const bool has_used_inputs = panel_has_used_inputs(node, panel_decl);
  panel.header->active_set(has_used_inputs);

  const char *panel_translation_context = (panel_decl.translation_context.has_value() ?
                                               panel_decl.translation_context->c_str() :
                                               nullptr);
  panel.header->label(CTX_IFACE_(panel_translation_context, panel_decl.name.ref()), ICON_NONE);
  if (!panel.body) {
    return;
  }
  for (const ItemDeclaration *item_decl : panel_decl.items) {
    if (const auto *socket_decl = dynamic_cast<const SocketDeclaration *>(item_decl)) {
      if (socket_decl->in_out == SOCK_IN) {
        draw_node_input(C, *panel.body, node_ptr, node.socket_by_decl(*socket_decl));
      }
    }
    else if (const auto *sub_panel_decl = dynamic_cast<const PanelDeclaration *>(item_decl)) {
      draw_node_inputs_recursive(C, *panel.body, node, node_ptr, *sub_panel_decl);
    }
    else if (const auto *layout_decl = dynamic_cast<const LayoutDeclaration *>(item_decl)) {
      if (!layout_decl->is_default) {
        Layout &column = panel.body->column(false);
        layout_decl->draw(column, C, node_ptr);
      }
    }
  }
}

}  // namespace nodes

void template_node_inputs(Layout *layout, bContext *C, PointerRNA *ptr)
{
  bNodeTree &tree = *reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNode &node = *static_cast<bNode *>(ptr->data);

  tree.ensure_topology_cache();

  BLI_assert(node.typeinfo != nullptr);
  /* Draw top-level node buttons. */
  if (node.typeinfo->draw_buttons_ex) {
    node.typeinfo->draw_buttons_ex(*layout, C, ptr);
  }
  else if (node.typeinfo->draw_buttons) {
    node.typeinfo->draw_buttons(*layout, C, ptr);
  }

  if (node.declaration()) {
    /* Draw socket inputs and panel buttons in the order of declaration panels. */
    const NodeDeclaration &node_decl = *node.declaration();
    for (const ItemDeclaration *item_decl : node_decl.root_items) {
      if (const auto *panel_decl = dynamic_cast<const PanelDeclaration *>(item_decl)) {
        nodes::draw_node_inputs_recursive(C, *layout, node, ptr, *panel_decl);
      }
      else if (const auto *socket_decl = dynamic_cast<const SocketDeclaration *>(item_decl)) {
        bNodeSocket &socket = node.socket_by_decl(*socket_decl);
        if (socket_decl->custom_draw_fn) {
          Layout &row = layout->row(false);
          blender::nodes::CustomSocketDrawParams params{
              *C,
              row,
              tree,
              node,
              socket,
              *ptr,
              RNA_pointer_create_discrete(ptr->owner_id, RNA_NodeSocket, &socket)};
          (*socket_decl->custom_draw_fn)(params);
        }
        else if (socket_decl->in_out == SOCK_IN) {
          nodes::draw_node_input(C, *layout, ptr, socket);
        }
      }
      else if (const auto *layout_decl = dynamic_cast<const LayoutDeclaration *>(item_decl)) {
        if (!layout_decl->is_default) {
          Layout &column = layout->column(false);
          layout_decl->draw(column, C, ptr);
        }
      }
    }
  }
  else {
    /* Draw socket values using the flat inputs list. */
    for (bNodeSocket *input : node.runtime->inputs) {
      nodes::draw_node_input(C, *layout, ptr, *input);
    }
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Compositor Effect Strip Inputs Template
 * \{ */

void template_compositor_strip_inputs(Layout *layout, bContext *C, PointerRNA *strip_ptr)
{
  blender::nodes::draw_compositor_nodes_effect_ui(*C, strip_ptr, *layout);
}

/** \} */

}  // namespace ui
}  // namespace blender
