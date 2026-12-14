/* SPDX-FileCopyrightText: 2007 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup nodes
 */

#include <climits>

#include <fmt/format.h>

#include "DNA_ID.h"
#include "DNA_node_types.h"

#include "BLI_color_types.hh"
#include "BLI_listbase.hh"
#include "BLI_math_euler.hh"
#include "BLI_math_quaternion_types.hh"
#include "BLI_math_vector_c.hh"
#include "BLI_math_vector_types.hh"
#include "BLI_string.hh"
#include "BLI_string_utf8.hh"
#include "BLI_utildefines.hh"

#include "BKE_action.hh"
#include "BKE_animsys.hh"
#include "BKE_attribute.hh"
#include "BKE_colorband.hh"
#include "BKE_colortools.hh"
#include "BKE_compositor.hh"
#include "BKE_geometry_fields.hh"
#include "BKE_geometry_set.hh"
#include "BKE_idprop.hh"
#include "BKE_lib_id.hh"
#include "BKE_node.hh"
#include "BKE_node_enum.hh"
#include "BKE_node_legacy_types.hh"
#include "BKE_node_runtime.hh"
#include "BKE_node_socket_value.hh"
#include "BKE_node_tree_update.hh"

#include "DNA_anim_types.h"
#include "DNA_collection_types.h"
#include "DNA_mask_types.h"
#include "DNA_material_types.h"
#include "DNA_sequence_types.h"
#include "DNA_sound_types.h"
#include "DNA_text_types.h"
#include "DNA_vfont_types.h"

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "RNA_prototypes.hh"

#include "MEM_guardedalloc.h"

#include "NOD_compositor_nodes_srna.hh"
#include "NOD_geometry.hh"
#include "NOD_geometry_nodes_bundle.hh"
#include "NOD_geometry_nodes_closure.hh"
#include "NOD_geometry_nodes_closure_builtin.hh"
#include "NOD_geometry_nodes_execute.hh"
#include "NOD_geometry_nodes_lazy_function.hh"
#include "NOD_geometry_nodes_srna.hh"
#include "NOD_menu_value.hh"
#include "NOD_node_declaration.hh"
#include "NOD_socket.hh"
#include "NOD_socket_value_inference.hh"

#include "SEQ_iterator.hh"
#include "SEQ_modifier.hh"
#include "SEQ_relations.hh"
#include "SEQ_sequencer.hh"

#include "UI_interface_c.hh"

#include "WM_types.hh"

#include "DEG_depsgraph.hh"
#include "DEG_depsgraph_build.hh"

#include "ANIM_action.hh"
#include "ANIM_action_iterators.hh"

namespace blender {

using bke::SocketValueVariant;
using nodes::SocketDeclarationPtr;

bNodeSocket *node_add_socket_from_template(bNodeTree *ntree,
                                           bNode *node,
                                           bke::bNodeSocketTemplate *stemp,
                                           eNodeSocketInOut in_out)
{
  bNodeSocket *sock = bke::node_add_static_socket(
      *ntree, *node, in_out, stemp->type, stemp->subtype, stemp->identifier, stemp->name);

  sock->flag |= stemp->flag;

  /* initialize default_value */
  switch (stemp->type) {
    case SOCK_FLOAT: {
      bNodeSocketValueFloat *dval = static_cast<bNodeSocketValueFloat *>(sock->default_value);
      dval->value = stemp->val1;
      dval->min = stemp->min;
      dval->max = stemp->max;
      break;
    }
    case SOCK_INT: {
      bNodeSocketValueInt *dval = static_cast<bNodeSocketValueInt *>(sock->default_value);
      dval->value = int(stemp->val1);
      dval->min = int(stemp->min);
      dval->max = int(stemp->max);
      break;
    }
    case SOCK_BOOLEAN: {
      bNodeSocketValueBoolean *dval = static_cast<bNodeSocketValueBoolean *>(sock->default_value);
      dval->value = int(stemp->val1);
      break;
    }
    case SOCK_VECTOR: {
      bNodeSocketValueVector *dval = static_cast<bNodeSocketValueVector *>(sock->default_value);
      dval->value[0] = stemp->val1;
      dval->value[1] = stemp->val2;
      dval->value[2] = stemp->val3;
      dval->dimensions = 3;
      dval->min = stemp->min;
      dval->max = stemp->max;
      break;
    }
    case SOCK_RGBA: {
      bNodeSocketValueRGBA *dval = static_cast<bNodeSocketValueRGBA *>(sock->default_value);
      dval->value[0] = stemp->val1;
      dval->value[1] = stemp->val2;
      dval->value[2] = stemp->val3;
      dval->value[3] = stemp->val4;
      break;
    }
  }

  return sock;
}

static bNodeSocket *verify_socket_template(bNodeTree *ntree,
                                           bNode *node,
                                           eNodeSocketInOut in_out,
                                           ListBaseT<bNodeSocket> *socklist,
                                           bke::bNodeSocketTemplate *stemp)
{
  bNodeSocket *sock;

  for (sock = socklist->first(); sock; sock = sock->next) {
    if (STREQLEN(sock->name, stemp->name, NODE_MAXSTR)) {
      break;
    }
  }
  if (sock) {
    if (sock->type != stemp->type) {
      bke::node_modify_socket_type_static(ntree, node, sock, stemp->type, stemp->subtype);
    }
    sock->flag |= stemp->flag;
  }
  else {
    /* no socket for this template found, make a new one */
    sock = node_add_socket_from_template(ntree, node, stemp, in_out);
  }

  /* remove the new socket from the node socket list first,
   * will be added back after verification. */
  BLI_remlink(socklist, sock);

  return sock;
}

static void verify_socket_template_list(bNodeTree *ntree,
                                        bNode *node,
                                        eNodeSocketInOut in_out,
                                        ListBaseT<bNodeSocket> *socklist,
                                        bke::bNodeSocketTemplate *stemp_first)
{
  bNodeSocket *sock, *nextsock;
  bke::bNodeSocketTemplate *stemp;

  /* no inputs anymore? */
  if (stemp_first == nullptr) {
    for (sock = socklist->first(); sock; sock = nextsock) {
      nextsock = sock->next;
      bke::node_remove_socket(*ntree, *node, *sock);
    }
  }
  else {
    /* step by step compare */
    stemp = stemp_first;
    while (stemp->type != -1) {
      stemp->sock = verify_socket_template(ntree, node, in_out, socklist, stemp);
      stemp++;
    }
    /* leftovers are removed */
    for (sock = socklist->first(); sock; sock = nextsock) {
      nextsock = sock->next;
      bke::node_remove_socket(*ntree, *node, *sock);
    }

    /* and we put back the verified sockets */
    stemp = stemp_first;
    if (socklist->first_) {
      /* Some dynamic sockets left, store the list start
       * so we can add static sockets in front of it. */
      sock = socklist->first();
      while (stemp->type != -1) {
        /* Put static sockets in front of dynamic. */
        BLI_insertlinkbefore(socklist, sock, stemp->sock);
        stemp++;
      }
    }
    else {
      while (stemp->type != -1) {
        BLI_addtail(socklist, stemp->sock);
        stemp++;
      }
    }
  }
}

namespace nodes {

static void refresh_node_socket(bNodeTree &ntree,
                                bNode &node,
                                const SocketDeclaration &socket_decl,
                                Vector<bNodeSocket *> &old_sockets,
                                VectorSet<bNodeSocket *> &new_sockets,
                                const bool hide_new_sockets)
{
  /* Try to find a socket that corresponds to the declaration. */
  bNodeSocket *old_socket_with_same_identifier = nullptr;
  for (const int i : old_sockets.index_range()) {
    bNodeSocket &old_socket = *old_sockets[i];
    if (old_socket.identifier == socket_decl.identifier) {
      old_sockets.remove_and_reorder(i);
      old_socket_with_same_identifier = &old_socket;
      break;
    }
  }
  bNodeSocket *new_socket = nullptr;
  if (old_socket_with_same_identifier == nullptr) {
    /* Create a completely new socket. */
    new_socket = &socket_decl.build(ntree, node);
    SET_FLAG_FROM_TEST(new_socket->flag, hide_new_sockets, SOCK_HIDDEN);
  }
  else {
    STRNCPY_UTF8(old_socket_with_same_identifier->name, socket_decl.name.c_str());
    if (socket_decl.matches(*old_socket_with_same_identifier)) {
      /* The existing socket matches exactly, just use it. */
      new_socket = old_socket_with_same_identifier;
    }
    else {
      /* Clear out identifier to avoid name collisions when a new socket is created. */
      old_socket_with_same_identifier->identifier[0] = '\0';
      new_socket = &socket_decl.update_or_build(ntree, node, *old_socket_with_same_identifier);

      if (new_socket == old_socket_with_same_identifier) {
        /* The existing socket has been updated, set the correct identifier again. */
        STRNCPY_UTF8(new_socket->identifier, socket_decl.identifier.c_str());
        new_socket->runtime->identifier_ustr = UString(new_socket->identifier);
      }
      else {
        /* Move links to new socket with same identifier. */
        for (bNodeLink &link : ntree.links) {
          if (link.fromsock == old_socket_with_same_identifier) {
            link.fromsock = new_socket;
          }
          else if (link.tosock == old_socket_with_same_identifier) {
            link.tosock = new_socket;
          }
        }
        for (bNodeInternalLink &internal_link : node.runtime->internal_links) {
          if (internal_link.in == old_socket_with_same_identifier) {
            internal_link.in = new_socket;
          }
          else if (internal_link.out == old_socket_with_same_identifier) {
            internal_link.out = new_socket;
          }
        }
      }
    }
    SET_FLAG_FROM_TEST(
        new_socket->flag, old_socket_with_same_identifier->is_user_hidden(), SOCK_HIDDEN);
  }
  new_sockets.add_new(new_socket);
  BKE_ntree_update_tag_socket_new(&ntree, new_socket);
}

static void refresh_node_panel(const PanelDeclaration &panel_decl,
                               Vector<bNodePanelState> &old_panels,
                               bNodePanelState &new_panel)
{
  /* Try to find a panel that corresponds to the declaration. */
  bNodePanelState *old_panel_with_same_identifier = nullptr;
  for (const int i : old_panels.index_range()) {
    bNodePanelState &old_panel = old_panels[i];
    if (old_panel.identifier == panel_decl.identifier) {
      /* Panel is removed after copying to #new_panel. */
      old_panel_with_same_identifier = &old_panel;
      break;
    }
  }

  if (old_panel_with_same_identifier == nullptr) {
    /* Create a completely new panel. */
    panel_decl.build(new_panel);
  }
  else {
    if (panel_decl.matches(*old_panel_with_same_identifier)) {
      /* The existing socket matches exactly, just use it. */
      new_panel = *old_panel_with_same_identifier;
    }
    else {
      /* Clear out identifier to avoid name collisions when a new panel is created. */
      old_panel_with_same_identifier->identifier = -1;
      panel_decl.update_or_build(*old_panel_with_same_identifier, new_panel);
    }

    /* Remove from old panels. */
    const int64_t old_panel_index = old_panel_with_same_identifier - old_panels.begin();
    old_panels.remove_and_reorder(old_panel_index);
  }
}

static const char *get_identifier_from_decl(const char *identifier_prefix,
                                            const bNodeSocket &socket,
                                            const Span<const SocketDeclaration *> socket_decls)
{
  if (!BLI_str_startswith(socket.identifier, identifier_prefix)) {
    return nullptr;
  }
  for (const SocketDeclaration *socket_decl : socket_decls) {
    if (BLI_str_startswith(socket_decl->identifier.c_str(), identifier_prefix)) {
      if (socket.type == socket_decl->socket_type) {
        return socket_decl->identifier.c_str();
      }
    }
  }
  return nullptr;
}

static const char *get_identifier_from_decl(const Span<const char *> identifier_prefixes,
                                            const bNodeSocket &socket,
                                            const Span<const SocketDeclaration *> socket_decls)
{
  for (const char *identifier_prefix : identifier_prefixes) {
    if (const char *identifier = get_identifier_from_decl(identifier_prefix, socket, socket_decls))
    {
      return identifier;
    }
  }
  return nullptr;
}

/**
 * Currently, nodes that support different socket types have sockets for all supported types with
 * different identifiers (e.g. `Attribute`, `Attribute_001`, `Attribute_002`, ...). In the future,
 * we will hopefully have a better way to handle this that does not require all the sockets of
 * different types to exist at the same time. Instead we want that there is only a single socket
 * that can change its type while the identifier stays the same.
 *
 * This function prepares us for that future. It returns the identifier that we use for a socket
 * now based on the "base socket name" (e.g. `Attribute`) and its socket type. It allows us to
 * change the socket identifiers in the future without breaking forward compatibility for the nodes
 * handled here.
 */
static const char *get_current_socket_identifier_for_future_socket(
    const bNode &node,
    const bNodeSocket &socket,
    const Span<const SocketDeclaration *> socket_decls)
{
  switch (node.type_legacy) {
    case SH_NODE_MIX: {
      return get_identifier_from_decl({"A", "B", "Result"}, socket, socket_decls);
    }
    case SH_NODE_MAP_RANGE: {
      if (socket.type == SOCK_VECTOR) {
        if (STREQ(socket.identifier, "Value")) {
          return "Vector";
        }
        if (STREQ(socket.identifier, "From Min")) {
          return "From_Min_FLOAT3";
        }
        if (STREQ(socket.identifier, "From Max")) {
          return "From_Max_FLOAT3";
        }
        if (STREQ(socket.identifier, "To Min")) {
          return "To_Min_FLOAT3";
        }
        if (STREQ(socket.identifier, "To Max")) {
          return "To_Max_FLOAT3";
        }
        if (STREQ(socket.identifier, "Steps")) {
          return "Steps_FLOAT3";
        }
        if (STREQ(socket.identifier, "Result")) {
          return "Vector";
        }
      }
      return nullptr;
    }
  }
  return nullptr;
}

/**
 * Try to update identifiers of sockets created in the future to match identifiers that exist now.
 */
static void do_forward_compat_versioning(bNode &node, const NodeDeclaration &node_decl)
{
  for (bNodeSocket &socket : node.inputs) {
    if (socket.is_available()) {
      if (const char *new_identifier = get_current_socket_identifier_for_future_socket(
              node, socket, node_decl.inputs))
      {
        STRNCPY_UTF8(socket.identifier, new_identifier);
        socket.runtime->identifier_ustr = UString(socket.identifier);
      }
    }
  }
  for (bNodeSocket &socket : node.outputs) {
    if (socket.is_available()) {
      if (const char *new_identifier = get_current_socket_identifier_for_future_socket(
              node, socket, node_decl.outputs))
      {
        STRNCPY_UTF8(socket.identifier, new_identifier);
        socket.runtime->identifier_ustr = UString(socket.identifier);
      }
    }
  }
}

/**
 * When the extension socket on group input nodes is hidden, we consider the socket visibility
 * fixed and don't want to add newly created group inputs.
 */
static bool hide_new_group_input_sockets(const bNode &node)
{
  BLI_assert(node.is_group_input());
  /* Check needed to handle newly added group input nodes. */
  if (const bNodeSocket *extension_socket = node.outputs.last()) {
    return extension_socket->is_user_hidden();
  }
  return false;
}

static void refresh_node_sockets_animation_inout(Main &bmain,
                                                 bNodeTree &ntree,
                                                 bNode &node,
                                                 const eNodeSocketInOut in_out,
                                                 const Span<bNodeSocket *> old_sockets,
                                                 const Span<bNodeSocket *> new_sockets)
{
  if (!ntree.adt) {
    return;
  }
  const std::optional<std::pair<animrig::Action *, animrig::Slot *>> action_and_slot =
      animrig::get_action_slot_pair(ntree.id);
  if (!action_and_slot && ntree.adt->drivers.is_empty()) {
    return;
  }

  Map<UString, int> new_index_by_identifier;
  for (const int new_i : new_sockets.index_range()) {
    const bNodeSocket &new_socket = *new_sockets[new_i];
    new_index_by_identifier.add_new(new_socket.identifier_ustr(), new_i);
  }

  struct IndexMove {
    int old_i;
    int new_i;
  };
  Vector<IndexMove> moved_indices;
  Vector<int> removed_indices;
  for (const int old_i : old_sockets.index_range()) {
    bNodeSocket &old_socket = *old_sockets[old_i];
    const std::optional<int> new_i = new_index_by_identifier.lookup_try(
        old_socket.identifier_ustr());
    if (!new_i) {
      removed_indices.append(old_i);
      continue;
    }
    if (new_i == old_i) {
      continue;
    }
    moved_indices.append({old_i, *new_i});
  }
  if (moved_indices.is_empty() && removed_indices.is_empty()) {
    return;
  }

  const std::string node_path = fmt::format("nodes[\"{}\"]", BLI_str_escape(node.name));
  const StringRef inout_str = in_out == SOCK_IN ? "inputs" : "outputs";
  bool animation_changed = false;

  if (!removed_indices.is_empty()) {
    for (const int removed_i : removed_indices) {
      const std::string old_path = fmt::format("{}.{}[{}]", node_path, inout_str, removed_i);
      if (BKE_animdata_fix_paths_remove(&ntree.id, old_path.c_str())) {
        animation_changed = true;
      }
    }
  }
  if (!moved_indices.is_empty()) {
    auto construct_new_rna_path = [&](const StringRef old_path) -> char * {
      if (!old_path.startswith(node_path)) {
        return nullptr;
      }
      for (const IndexMove &index_move : moved_indices) {
        const std::string old_path_prefix = fmt::format(
            "{}.{}[{}]", node_path, inout_str, index_move.old_i);
        if (!old_path.startswith(old_path_prefix)) {
          continue;
        }
        const std::string new_path = fmt::format("{}.{}[{}]{}",
                                                 node_path,
                                                 inout_str,
                                                 index_move.new_i,
                                                 old_path.substr(old_path_prefix.size()));
        animation_changed = true;
        return BLI_strdup(new_path.c_str());
      }
      return nullptr;
    };

    /* All index changes have to be applied in a single pass over the fcurves. Otherwise, when
     * sockets swap their position, the same fcurve may be modified twice and ends up with its
     * original rna path. */
    if (action_and_slot) {
      animrig::foreach_fcurve_in_action_slot(
          *action_and_slot->first, action_and_slot->second->handle, [&](FCurve &fcurve) {
            if (char *new_path = construct_new_rna_path(fcurve.rna_path())) {
              fcurve.rna_path_set_move(new_path);
            }
          });
    }
    for (FCurve &driver_fcurve : ntree.adt->drivers) {
      if (char *new_path = construct_new_rna_path(driver_fcurve.rna_path())) {
        driver_fcurve.rna_path_set_move(new_path);
      }
    }
  }

  if (animation_changed) {
    DEG_id_tag_update(&ntree.id, ID_RECALC_ANIMATION);
    if (action_and_slot) {
      DEG_id_tag_update(&action_and_slot->first->id, ID_RECALC_SYNC_TO_EVAL);
    }
    DEG_relations_tag_update(&bmain);
  }
}

static void refresh_node_sockets_and_panels(Main *bmain,
                                            bNodeTree &ntree,
                                            bNode &node,
                                            const NodeDeclaration &node_decl,
                                            const bool do_id_user)
{
  if (!node.runtime->forward_compatible_versioning_done) {
    do_forward_compat_versioning(node, node_decl);
    node.runtime->forward_compatible_versioning_done = true;
  }

  /* Count panels */
  int new_num_panels = 0;
  for (const ItemDeclarationPtr &item_decl : node_decl.all_items) {
    if (dynamic_cast<const PanelDeclaration *>(item_decl.get())) {
      ++new_num_panels;
    }
  }

  Vector<bNodeSocket *> old_inputs;
  for (bNodeSocket &socket : node.inputs) {
    old_inputs.append(&socket);
  }

  Vector<bNodeSocket *> old_outputs;
  for (bNodeSocket &socket : node.outputs) {
    old_outputs.append(&socket);
  }

  const bool hide_new_sockets = node.is_group_input() ? hide_new_group_input_sockets(node) : false;

  Vector<bNodePanelState> old_panels = Vector<bNodePanelState>(node.panel_states());

  /* New panel states buffer. */
  MEM_SAFE_DELETE(node.panel_states_array);
  node.num_panel_states = new_num_panels;
  node.panel_states_array = MEM_new_array<bNodePanelState>(new_num_panels, __func__);

  /* Find list of sockets to add, mixture of old and new sockets. */
  VectorSet<bNodeSocket *> new_inputs;
  VectorSet<bNodeSocket *> new_outputs;
  bNodePanelState *new_panel = node.panel_states_array;
  Vector<bNodeSocket *> remaining_old_inputs = old_inputs;
  Vector<bNodeSocket *> remaining_old_outputs = old_outputs;
  for (const ItemDeclarationPtr &item_decl : node_decl.all_items) {
    if (const SocketDeclaration *socket_decl = dynamic_cast<const SocketDeclaration *>(
            item_decl.get()))
    {
      if (socket_decl->in_out == SOCK_IN) {
        refresh_node_socket(
            ntree, node, *socket_decl, remaining_old_inputs, new_inputs, hide_new_sockets);
      }
      else {
        refresh_node_socket(
            ntree, node, *socket_decl, remaining_old_outputs, new_outputs, hide_new_sockets);
      }
    }
    else if (const PanelDeclaration *panel_decl = dynamic_cast<const PanelDeclaration *>(
                 item_decl.get()))
    {
      refresh_node_panel(*panel_decl, old_panels, *new_panel);
      ++new_panel;
    }
  }

  /* Animation rna paths use the socket index, so they need to be updated when the socket order
   * changes. */
  if (bmain) {
    refresh_node_sockets_animation_inout(*bmain, ntree, node, SOCK_IN, old_inputs, new_inputs);
    refresh_node_sockets_animation_inout(*bmain, ntree, node, SOCK_OUT, old_outputs, new_outputs);
  }

  /* Destroy any remaining sockets that are no longer in the declaration. */
  for (bNodeSocket &old_socket : node.inputs.items_mutable()) {
    if (!new_inputs.contains(&old_socket)) {
      bke::node_remove_socket_ex(ntree, node, old_socket, do_id_user);
    }
  }
  for (bNodeSocket &old_socket : node.outputs.items_mutable()) {
    if (!new_outputs.contains(&old_socket)) {
      bke::node_remove_socket_ex(ntree, node, old_socket, do_id_user);
    }
  }

  /* Clear and reinsert sockets in the new order. */
  node.inputs.clear_no_delete();
  node.outputs.clear_no_delete();
  for (bNodeSocket *socket : new_inputs) {
    BLI_addtail(&node.inputs, socket);
  }
  for (bNodeSocket *socket : new_outputs) {
    BLI_addtail(&node.outputs, socket);
  }
}

static void refresh_node(
    Main *bmain, bNodeTree &ntree, bNode &node, nodes::NodeDeclaration &node_decl, bool do_id_user)
{
  if (node_decl.skip_updating_sockets) {
    return;
  }
  if (!node_decl.matches(node)) {
    refresh_node_sockets_and_panels(bmain, ntree, node, node_decl, do_id_user);
  }
  bke::node_socket_declarations_update(&node);
}

void update_node_declaration_and_sockets(bNodeTree &ntree, bNode &node, Main *bmain)
{
  if (node.typeinfo->declare) {
    if (node.typeinfo->static_declaration->is_context_dependent) {
      if (!node.runtime->declaration) {
        node.runtime->declaration = new NodeDeclaration();
      }
      build_node_declaration(*node.typeinfo, *node.runtime->declaration, &ntree, &node);
    }
  }
  refresh_node(bmain, ntree, node, *node.runtime->declaration, true);
}

bool socket_type_supports_fields(const eNodeSocketDatatype socket_type)
{
  return ELEM(socket_type,
              SOCK_FLOAT,
              SOCK_VECTOR,
              SOCK_RGBA,
              SOCK_BOOLEAN,
              SOCK_INT,
              SOCK_ROTATION,
              SOCK_MENU,
              SOCK_MATRIX,
              SOCK_STRING);
}

bool socket_type_supports_attributes(const eNodeSocketDatatype socket_type)
{
  return ELEM(socket_type,
              SOCK_FLOAT,
              SOCK_VECTOR,
              SOCK_RGBA,
              SOCK_BOOLEAN,
              SOCK_INT,
              SOCK_ROTATION,
              SOCK_MATRIX);
}

bool socket_type_supports_grids(const eNodeSocketDatatype socket_type)
{
  return ELEM(socket_type, SOCK_FLOAT, SOCK_VECTOR, SOCK_INT, SOCK_BOOLEAN);
}

}  // namespace nodes

void node_verify_sockets(Main *bmain, bNodeTree *ntree, bNode *node, bool do_id_user)
{
  bke::bNodeType *ntype = node->typeinfo;
  if (ntype == nullptr) {
    return;
  }
  if (ntype->declare) {
    bke::node_declaration_ensure_on_outdated_node(*ntree, *node);
    refresh_node(bmain, *ntree, *node, *node->runtime->declaration, do_id_user);
    return;
  }
  /* Don't try to match socket lists when there are no templates.
   * This prevents dynamically generated sockets to be removed, like for
   * group, image or render layer nodes. We have an explicit check for the
   * render layer node since it still has fixed sockets too.
   */
  if (ntype) {
    if (ntype->inputs && ntype->inputs[0].type >= 0) {
      verify_socket_template_list(ntree, node, SOCK_IN, &node->inputs, ntype->inputs);
    }
    if (ntype->outputs && ntype->outputs[0].type >= 0 && node->type_legacy != CMP_NODE_R_LAYERS) {
      verify_socket_template_list(ntree, node, SOCK_OUT, &node->outputs, ntype->outputs);
    }
  }
}

static void standard_node_socket_interface_init_socket(
    ID * /*id*/,
    const bNodeTreeInterfaceSocket *interface_socket,
    bNode * /*node*/,
    bNodeSocket *sock,
    StringRefNull /*data_path*/)
{
  /* initialize the type value */
  sock->type = sock->typeinfo->type;
  sock->default_value = bke::socket_value_copy(sock->type, interface_socket->socket_data, true);
}

static void standard_node_socket_interface_from_socket(ID * /*id*/,
                                                       bNodeTreeInterfaceSocket *iosock,
                                                       const bNode * /*node*/,
                                                       const bNodeSocket *sock)
{
  /* initialize settings */
  iosock->init_from_socket_instance(sock);
}

void ED_init_standard_node_socket_type(bke::bNodeSocketType *);

static bke::bNodeSocketType *make_standard_socket_type(
    const eNodeSocketDatatype type, int subtype, std::optional<int> dimensions = std::nullopt)
{
  const UString socket_idname = *bke::node_static_socket_type(type, subtype, dimensions);
  const StringRefNull interface_idname = *bke::node_static_socket_interface_type_new(
      type, subtype, dimensions);
  const StringRefNull socket_label = *bke::node_static_socket_label(type, subtype);
  const StringRefNull socket_subtype_label = bke::node_socket_sub_type_label(subtype);
  bke::bNodeSocketType *stype;
  StructRNA *srna;

  stype = MEM_new<bke::bNodeSocketType>(__func__);
  stype->free_self = [](bke::bNodeSocketType *type) { MEM_delete(type); };
  stype->idname = socket_idname;
  stype->label = socket_label;
  stype->subtype_label = socket_subtype_label;

  /* set the RNA type
   * uses the exact same identifier as the socket type idname */
  srna = stype->ext_socket.srna = RNA_struct_find(socket_idname.c_str());
  BLI_assert(srna != nullptr);
  /* associate the RNA type with the socket type */
  RNA_struct_blender_type_set(srna, stype);

  /* set the interface RNA type */
  srna = stype->ext_interface.srna = RNA_struct_find(interface_idname.c_str());
  BLI_assert(srna != nullptr);
  /* associate the RNA type with the socket type */
  RNA_struct_blender_type_set(srna, stype);

  /* extra type info for standard socket types */
  stype->type = type;
  stype->subtype = subtype;
  stype->default_value_equal = bke::socket_default_value_equal;
  stype->default_value_hash = bke::socket_default_value_hash;

  /* XXX bad-level call! needed for setting draw callbacks */
  ED_init_standard_node_socket_type(stype);

  stype->interface_init_socket = standard_node_socket_interface_init_socket;
  stype->interface_from_socket = standard_node_socket_interface_from_socket;

  stype->use_link_limits_of_type = true;
  stype->input_link_limit = 1;
  stype->output_link_limit = 0xFFF;

  return stype;
}

void ED_init_node_socket_type_virtual(bke::bNodeSocketType *);

static bke::bNodeSocketType *make_socket_type_virtual()
{
  const char *socket_idname = "NodeSocketVirtual";
  bke::bNodeSocketType *stype;
  StructRNA *srna;

  stype = MEM_new<bke::bNodeSocketType>(__func__);
  stype->free_self = [](bke::bNodeSocketType *type) { MEM_delete(type); };
  stype->idname = UString(socket_idname);

  /* set the RNA type
   * uses the exact same identifier as the socket type idname */
  srna = stype->ext_socket.srna = RNA_struct_find(socket_idname);
  BLI_assert(srna != nullptr);
  /* associate the RNA type with the socket type */
  RNA_struct_blender_type_set(srna, stype);

  /* extra type info for standard socket types */
  stype->type = SOCK_CUSTOM;

  ED_init_node_socket_type_virtual(stype);

  stype->use_link_limits_of_type = true;
  stype->input_link_limit = 0xFFF;
  stype->output_link_limit = 0xFFF;

  return stype;
}

static bke::bNodeSocketType *make_socket_type_dynamic()
{
  bke::bNodeSocketType *socket_type = make_standard_socket_type(SOCK_DYNAMIC, PROP_NONE);
  return socket_type;
}

static void make_common_type_prop(rna::StructBuilder srna,
                                  const bNodeTreeInterfaceSocket &socket,
                                  const Span<EnumPropertyItem> items,
                                  const nodes::GeometryNodesInputType default_type,
                                  nodes::GeneratedTreeSrnaData &r_generated)
{
  srna.add_enum("type")
      .label(r_generated.scope
                 .add_value(fmt::format(fmt::runtime(TIP_("Type for {}")), socket.name()))
                 .c_str())
      .items(items)
      .default_value(int(default_type))
      .animatable(false)
      .force_geometry_eval()
      .update(nodes::geometry_nodes_property_update)
      .overridable_library();
}
static void make_common_type_prop(rna::StructBuilder srna,
                                  const bNodeTreeInterfaceSocket &socket,
                                  const Span<EnumPropertyItem> items,
                                  const nodes::CompositorNodesInputType default_type,
                                  nodes::GeneratedTreeSrnaData &r_generated)
{
  srna.add_enum("type")
      .label(r_generated.scope.add_value(fmt::format("{} {}", TIP_("Type for"), socket.name()))
                 .c_str())
      .items(items)
      .default_value(int(default_type))
      .animatable(false);
}

/* Find the strip that owns the compositor properties an input value belongs to. Works both
 * for strip modifiers and compositor effects. */
static Strip *find_compositor_properties_strip(PointerRNA *ptr, Editing *ed)
{
  if (const std::optional<AncestorPointerRNA> strip = RNA_struct_search_closest_ancestor_by_type(
          ptr, RNA_Strip))
  {
    return static_cast<Strip *>(strip->data);
  }

  /* Modifier fallback for properties pointers created without a strip ancestor. */
  if (const std::optional<AncestorPointerRNA> ancestor =
          RNA_struct_search_closest_ancestor_by_type(ptr,
                                                     RNA_SequencerCompositorModifierProperties))
  {
    auto *cmd = static_cast<SequencerCompositorModifierData *>(ancestor->data);
    Strip *found_strip = nullptr;
    seq::foreach_strip(&ed->seqbase, [&](Strip *strip) {
      if (BLI_findindex(&strip->modifiers, cmd) != -1) {
        found_strip = strip;
        return false;
      }
      return true;
    });
    return found_strip;
  }

  /* Effect fallback for properties pointers created without a strip ancestor. */
  if (const std::optional<AncestorPointerRNA> ancestor =
          RNA_struct_search_closest_ancestor_by_type(ptr, RNA_SequencerCompositorEffectProperties))
  {
    const void *effectdata = ancestor->data;
    Strip *found_strip = nullptr;
    seq::foreach_strip(&ed->seqbase, [&](Strip *strip) {
      if (strip->effectdata == effectdata) {
        found_strip = strip;
        return false;
      }
      return true;
    });
    return found_strip;
  }
  return nullptr;
}
static void sequencer_compositor_input_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Scene *sequencer_scene = reinterpret_cast<Scene *>(ptr->owner_id);
  Editing *ed = seq::editing_get(sequencer_scene);
  if (!ed) {
    return;
  }
  Strip *properties_strip = find_compositor_properties_strip(ptr, ed);
  if (properties_strip) {
    seq::relations_invalidate_cache(sequencer_scene, properties_strip);
  }
}

static void make_common_attribute_name_prop(rna::StructBuilder srna,
                                            const bNodeTreeInterfaceSocket &socket,
                                            nodes::GeneratedTreeSrnaData &r_generated)
{
  srna.add_string("attribute_name")
      .label(r_generated.scope
                 .add_value(fmt::format(fmt::runtime(TIP_("Attribute for {}")), socket.name()))
                 .c_str())
      .description(socket.description().c_str())
      .default_value(socket.default_attribute_name)
      .force_geometry_eval()
      .update(nodes::geometry_nodes_property_update)
      .overridable_library();
}

static nodes::GeometryNodesInputType get_default_geometry_nodes_input_type__value_or_attribute(
    const bNodeTreeInterfaceSocket &socket)
{
  return socket.default_attribute_name && socket.default_attribute_name[0] != '\0' ?
             nodes::GeometryNodesInputType::Attribute :
             nodes::GeometryNodesInputType::Value;
}

static void make_common_value_and_attribute_props(rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated)
{
  make_common_type_prop(srna,
                        socket,
                        nodes::geometry_nodes_input_type_items_value_or_attribute,
                        get_default_geometry_nodes_input_type__value_or_attribute(socket),
                        r_generated);
  make_common_attribute_name_prop(srna, socket, r_generated);
}

static void make_common_value_props(rna::StructBuilder srna,
                                    const bNodeTreeInterfaceSocket &socket,
                                    nodes::GeneratedTreeSrnaData &r_generated)
{
  make_common_type_prop(srna,
                        socket,
                        nodes::geometry_nodes_input_type_items_value,
                        nodes::GeometryNodesInputType::Value,
                        r_generated);
}

static void make_common_fallback_props(rna::StructBuilder srna,
                                       const bNodeTreeInterfaceSocket &socket,
                                       nodes::GeneratedTreeSrnaData &r_generated)
{
  make_common_type_prop(srna,
                        socket,
                        nodes::geometry_nodes_input_type_items_fallback,
                        nodes::GeometryNodesInputType::Fallback,
                        r_generated);
}

static void data_block_pointer_update(Main *bmain, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  DEG_relations_tag_update(bmain);
}

static void set_scene_compositor_effect_property_common_properties(PropertyRNA *property)
{
  rna::PropertyBuilder(property).overridable_library().update(
      NC_SCENE | ND_COMPO_RESULT,
      [](Main * /*bmain*/, Scene *scene, PointerRNA * /*property_ptr*/) {
        DEG_id_tag_update(&scene->id, ID_RECALC_COMPOSITOR);
      });
}

static nodes::GeometryNodesInputType get_geometry_nodes_input_type(
    const bNodeTree &tree, const bNodeTreeInterfaceSocket &io_socket, PointerRNA &props)
{
  PropertyRNA *prop = RNA_struct_find_property(&props, "type");
  if (!prop) {
    return nodes::GeometryNodesInputType::Fallback;
  }
  if (is_layer_selection_field(io_socket)) {
    return nodes::GeometryNodesInputType::Layer;
  }
  const int input_index = tree.interface_input_index(io_socket);
  if (!nodes::input_has_attribute_toggle(tree, input_index)) {
    return nodes::GeometryNodesInputType::Value;
  }
  if (RNA_property_enum_get<nodes::GeometryNodesInputType>(&props, prop) ==
      nodes::GeometryNodesInputType::Attribute)
  {
    return nodes::GeometryNodesInputType::Attribute;
  }
  return nodes::GeometryNodesInputType::Value;
}

static nodes::GeometryNodesInputType get_geometry_nodes_input_type(
    const bke::GetSocketEvalValueParams &p)
{
  return get_geometry_nodes_input_type(p.tree, p.io_socket, p.props);
}

static bool is_geometry_nodes_value_input(const bke::GetSocketInferenceValueParams &p)
{
  return get_geometry_nodes_input_type(p.tree, p.io_socket, p.props) ==
         nodes::GeometryNodesInputType::Value;
}

template<typename T>
[[nodiscard]] static std::optional<SocketValueVariant> load_attribute_field_input(
    PointerRNA &input_props_ptr)
{
  const std::string attribute_name = RNA_string_get(&input_props_ptr, "attribute_name");
  if (!bke::allow_procedural_attribute_access(attribute_name)) {
    return std::nullopt;
  }
  return SocketValueVariant::from(bke::AttributeFieldInput::from<T>(attribute_name));
}

template<typename T>
static SocketValueVariant load_data_block_input(const nodes::GeoNodesCallData *call_data,
                                                PointerRNA &input_props_ptr)
{
  PropertyRNA &prop = *RNA_struct_find_property(&input_props_ptr, "value");
  if (RNA_property_type(&prop) == PROP_STRING) {
    if (!call_data) {
      return SocketValueVariant::from(static_cast<T *>(nullptr));
    }
    BLI_assert(call_data->operator_data);
    const std::string name = RNA_string_get(&input_props_ptr, "value");
    const ID *id_orig = call_data->operator_data->input_ids->lookup_default(name, nullptr);
    if (!id_orig) {
      return SocketValueVariant::from(static_cast<T *>(nullptr));
    }
    const ID *id_eval = call_data->operator_data->depsgraphs->get_evaluated_id(*id_orig);
    return SocketValueVariant::from(id_cast<T *>(const_cast<ID *>(id_eval)));
  }

  BLI_assert(RNA_property_type(&prop) == PROP_POINTER);
  T *data_block = id_cast<T *>(RNA_pointer_get(&input_props_ptr, "value").owner_id);
  return SocketValueVariant::from(data_block);
}

template<typename T>
static std::optional<SocketValueVariant> get_data_block_eval_value_from_rna_props(
    bke::GetSocketEvalValueParams &p)
{
  if (get_geometry_nodes_input_type(p) == nodes::GeometryNodesInputType::Value) {
    return load_data_block_input<T>(p.call_data, p.props);
  }
  return std::nullopt;
}

template<typename T>
static void get_data_block_inference_value_from_rna_props(bke::GetSocketInferenceValueParams &p)
{
  SocketValueVariant value = load_data_block_input<T>(nullptr, p.props);
  p.r_value = nodes::InferenceValue::from_primitive(&p.scope.add_value(value.extract<T *>()));
}

template<typename T>
static void get_data_block_inference_value_from_rna_props__geometry_nodes(
    bke::GetSocketInferenceValueParams &p)
{
  if (is_geometry_nodes_value_input(p)) {
    get_data_block_inference_value_from_rna_props<T>(p);
  }
}

static void ensure_geometry_nodes_input_type(PointerRNA &props,
                                             const Span<nodes::GeometryNodesInputType> valid_types,
                                             const nodes::GeometryNodesInputType fallback_type)
{
  BLI_assert(valid_types.contains(fallback_type));
  const auto old_type = RNA_enum_get<nodes::GeometryNodesInputType>(&props, "type");
  if (!valid_types.contains(old_type)) {
    RNA_enum_set(&props, "type", fallback_type);
  }
}

static nodes::GeometryNodesInputType get_default_geometry_nodes_input_type__bool(
    const bNodeTreeInterfaceSocket &socket)
{
  return is_layer_selection_field(socket) ?
             nodes::GeometryNodesInputType::Layer :
             get_default_geometry_nodes_input_type__value_or_attribute(socket);
}

static void update_props_on_interface_change__value_or_attribute(
    const bke::UpdatePropsOnInterfaceChangeParams &p)
{
  if (!nodes::input_has_attribute_toggle(p.tree, p.tree.interface_input_index(p.io_socket))) {
    ensure_geometry_nodes_input_type(
        p.props, {nodes::GeometryNodesInputType::Value}, nodes::GeometryNodesInputType::Value);
  }
  else {
    ensure_geometry_nodes_input_type(
        p.props,
        {nodes::GeometryNodesInputType::Value, nodes::GeometryNodesInputType::Attribute},
        get_default_geometry_nodes_input_type__value_or_attribute(p.io_socket));
  }
}

static void update_props_on_interface_change__value(
    const bke::UpdatePropsOnInterfaceChangeParams &p)
{
  ensure_geometry_nodes_input_type(
      p.props, {nodes::GeometryNodesInputType::Value}, nodes::GeometryNodesInputType::Value);
}

static void update_props_on_interface_change__fallback(
    const bke::UpdatePropsOnInterfaceChangeParams &p)
{
  ensure_geometry_nodes_input_type(
      p.props, {nodes::GeometryNodesInputType::Fallback}, nodes::GeometryNodesInputType::Fallback);
}

static bke::bNodeSocketType *make_socket_type_bool()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_BOOLEAN, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<bool>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<bool *>(r_value) =
        (static_cast<bNodeSocketValueBoolean *>(const_cast<void *>(socket_value)))->value;
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    const bool value =
        (static_cast<bNodeSocketValueBoolean *>(const_cast<void *>(socket_value)))->value;
    return SocketValueVariant(value);
  };
  static SocketValueVariant default_value{false};
  socktype->geometry_nodes_default_value = &default_value;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    const auto *data = static_cast<const bNodeSocketValueBoolean *>(socket.socket_data);
    srna.add_bool("value")
        .label(socket.name().c_str())
        .description(socket.description().c_str())
        .default_value(data->value)
        .force_geometry_eval()
        .update(nodes::geometry_nodes_property_update)
        .overridable_library();
    make_common_type_prop(srna,
                          socket,
                          nodes::geometry_nodes_input_type_items_value_or_attribute_or_layer,
                          get_default_geometry_nodes_input_type__bool(socket),
                          r_generated);
    make_common_attribute_name_prop(srna, socket, r_generated);
    srna.add_string("layer_name")
        .label(r_generated.scope
                   .add_value(fmt::format(fmt::runtime(TIP_("Layer for {}")), socket.name()))
                   .c_str())
        .description(socket.description().c_str())
        .force_geometry_eval()
        .update(nodes::geometry_nodes_property_update)
        .overridable_library();
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      [](const bke::UpdatePropsOnInterfaceChangeParams &p) {
        if (is_layer_selection_field(p.io_socket)) {
          ensure_geometry_nodes_input_type(p.props,
                                           {nodes::GeometryNodesInputType::Layer},
                                           nodes::GeometryNodesInputType::Layer);
        }
        else {
          update_props_on_interface_change__value_or_attribute(p);
        }
      };
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    const auto *data = static_cast<const bNodeSocketValueBoolean *>(socket.socket_data);
    srna.add_bool("value")
        .label(socket.name().c_str())
        .description(socket.description().c_str())
        .default_value(data->value)
        .update(NC_SCENE | ND_SEQUENCER, sequencer_compositor_input_update);
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_value,
                          nodes::CompositorNodesInputType::Value,
                          r_generated);
  };
  socktype->make_scene_compositor_effect_input_srna =
      [](const bNodeTree & /*tree*/,
         rna::StructBuilder srna,
         const bNodeTreeInterfaceSocket &socket,
         nodes::GeneratedTreeSrnaData & /*r_generated*/) {
        const auto *data = static_cast<const bNodeSocketValueBoolean *>(socket.socket_data);
        PropertyRNA *property = srna.add_bool("value")
                                    .label(socket.name().c_str())
                                    .description(socket.description().c_str())
                                    .default_value(data->value);
        set_scene_compositor_effect_property_common_properties(property);
      };
  static constexpr auto get_rna_value = [](PointerRNA &props) {
    return RNA_boolean_get(&props, "value");
  };
  socktype->get_eval_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketEvalValueParams &p) -> std::optional<SocketValueVariant> {
    const nodes::GeometryNodesInputType type = get_geometry_nodes_input_type(p);
    if (type == nodes::GeometryNodesInputType::Value) {
      return SocketValueVariant(get_rna_value(p.props));
    }
    if (type == nodes::GeometryNodesInputType::Attribute) {
      return load_attribute_field_input<bool>(p.props);
    }
    if (type == nodes::GeometryNodesInputType::Layer) {
      const std::string layer_name = RNA_string_get(&p.props, "layer_name");
      return SocketValueVariant::from(
          fn::GField::from_input<bke::NamedLayerSelectionFieldInput>(layer_name));
    }
    return std::nullopt;
  };
  socktype->get_inference_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        if (is_geometry_nodes_value_input(p)) {
          p.r_value = nodes::InferenceValue::from_primitive(
              &p.scope.add_value(get_rna_value(p.props)));
        }
      };
  socktype->get_inference_value_from_rna_props__compositor_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        p.r_value = nodes::InferenceValue::from_primitive(
            &p.scope.add_value(get_rna_value(p.props)));
      };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_rotation()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_ROTATION, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<math::Quaternion>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    const auto &typed_value = *static_cast<bNodeSocketValueRotation *>(
        const_cast<void *>(socket_value));
    const math::EulerXYZ euler(float3(typed_value.value_euler));
    *static_cast<math::Quaternion *>(r_value) = math::to_quaternion(euler);
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    const auto &typed_value = *static_cast<bNodeSocketValueRotation *>(
        const_cast<void *>(socket_value));
    const math::EulerXYZ euler(float3(typed_value.value_euler));
    const math::Quaternion value = math::to_quaternion(euler);
    return SocketValueVariant(value);
  };
  static SocketValueVariant default_value{math::Quaternion::identity()};
  socktype->geometry_nodes_default_value = &default_value;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    const auto *data = static_cast<const bNodeSocketValueRotation *>(socket.socket_data);
    srna.add_float_array("value", 3, PROP_EULER)
        .label(socket.name().c_str())
        .description(socket.description().c_str())
        .default_value(data->value_euler)
        .range(-FLT_MAX, FLT_MAX)
        .force_geometry_eval()
        .update(nodes::geometry_nodes_property_update)
        .overridable_library();
    make_common_value_and_attribute_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__value_or_attribute;
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    const auto *data = static_cast<const bNodeSocketValueRotation *>(socket.socket_data);
    srna.add_float_array("value", 3, PROP_EULER)
        .label(socket.name().c_str())
        .description(socket.description().c_str())
        .default_value(data->value_euler)
        .range(-FLT_MAX, FLT_MAX)
        .update(NC_SCENE | ND_SEQUENCER, sequencer_compositor_input_update);
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_value,
                          nodes::CompositorNodesInputType::Value,
                          r_generated);
  };
  socktype->make_scene_compositor_effect_input_srna =
      [](const bNodeTree & /*tree*/,
         rna::StructBuilder srna,
         const bNodeTreeInterfaceSocket &socket,
         nodes::GeneratedTreeSrnaData & /*r_generated*/) {
        const auto *data = static_cast<const bNodeSocketValueRotation *>(socket.socket_data);
        PropertyRNA *property = srna.add_float_array("value", 3, PROP_EULER)
                                    .label(socket.name().c_str())
                                    .description(socket.description().c_str())
                                    .default_value(data->value_euler)
                                    .range(-FLT_MAX, FLT_MAX);
        set_scene_compositor_effect_property_common_properties(property);
      };
  static constexpr auto get_rna_value = [](PointerRNA &props) {
    float3 value_euler;
    RNA_float_get_array(&props, "value", value_euler);
    return math::to_quaternion(math::EulerXYZ(value_euler));
  };
  socktype->get_eval_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketEvalValueParams &p) -> std::optional<SocketValueVariant> {
    const nodes::GeometryNodesInputType type = get_geometry_nodes_input_type(p);
    if (type == nodes::GeometryNodesInputType::Value) {
      return SocketValueVariant(get_rna_value(p.props));
    }
    if (type == nodes::GeometryNodesInputType::Attribute) {
      return load_attribute_field_input<math::Quaternion>(p.props);
    }
    return std::nullopt;
  };
  socktype->get_inference_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        if (is_geometry_nodes_value_input(p)) {
          p.r_value = nodes::InferenceValue::from_primitive(
              &p.scope.add_value(get_rna_value(p.props)));
        }
      };
  socktype->get_inference_value_from_rna_props__compositor_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        p.r_value = nodes::InferenceValue::from_primitive(
            &p.scope.add_value(get_rna_value(p.props)));
      };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_matrix()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_MATRIX, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<float4x4>();
  socktype->get_base_cpp_value = [](const void * /*socket_value*/, void *r_value) {
    *static_cast<float4x4 *>(r_value) = float4x4::identity();
  };
  socktype->get_geometry_nodes_cpp_value = [](const void * /*socket_value*/) {
    return SocketValueVariant(float4x4::identity());
  };
  static SocketValueVariant default_value{float4x4::identity()};
  socktype->geometry_nodes_default_value = &default_value;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    make_common_fallback_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__fallback;
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_fallback,
                          nodes::CompositorNodesInputType::Fallback,
                          r_generated);
  };
  socktype->get_inference_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        if (is_geometry_nodes_value_input(p)) {
          p.r_value = nodes::InferenceValue::from_primitive(
              &p.scope.add_value(float4x4::identity()));
        }
      };
  socktype->get_inference_value_from_rna_props__compositor_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        p.r_value = nodes::InferenceValue::from_primitive(
            &p.scope.add_value(float4x4::identity()));
      };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_bundle()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_BUNDLE, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<nodes::BundlePtr>();
  socktype->get_base_cpp_value = [](const void * /*socket_value*/, void *r_value) {
    new (r_value) nodes::BundlePtr();
  };
  socktype->get_geometry_nodes_cpp_value = [](const void * /*socket_value*/) {
    return SocketValueVariant::from(nodes::BundlePtr());
  };
  static SocketValueVariant default_value = SocketValueVariant::from(nodes::BundlePtr());
  socktype->geometry_nodes_default_value = &default_value;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    make_common_fallback_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__fallback;
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_fallback,
                          nodes::CompositorNodesInputType::Fallback,
                          r_generated);
  };
  return socktype;
}

static nodes::ClosurePtr closure_socket_default_value(const bNodeSocketValueClosure &value)
{
  switch (ClosureSocketValueType(value.type)) {
    case ClosureSocketValueType::None: {
      return {};
    }
    case ClosureSocketValueType::FloatCurve: {
      if (!value.curve_mapping) {
        return {};
      }
      return nodes::closure_from_float_curve_mapping(*value.curve_mapping);
    }
    case ClosureSocketValueType::VectorCurves: {
      if (!value.curve_mapping) {
        return {};
      }
      return nodes::closure_from_vector_curves_mapping(*value.curve_mapping);
    }
    case ClosureSocketValueType::RGBCurves: {
      if (!value.curve_mapping) {
        return {};
      }
      return nodes::closure_from_rgb_curves_mapping(*value.curve_mapping);
    }
    case ClosureSocketValueType::ColorRamp: {
      if (!value.color_ramp) {
        return {};
      }
      return nodes::closure_from_color_ramp(*value.color_ramp);
    }
  }
  return {};
}

static PropertyRNA *make_builtin_closure_value_prop(rna::StructBuilder srna,
                                                    const bNodeTreeInterfaceSocket &socket)
{
  const auto &socket_value = *static_cast<const bNodeSocketValueClosure *>(socket.socket_data);
  if (socket_value.type != ClosureSocketValueType::None) {
    srna.add_bool("show_expanded")
        .label("Show Expanded")
        .description("Show the full editor for this input")
        .no_deg_update();
  }
  if (ELEM(socket_value.type,
           ClosureSocketValueType::FloatCurve,
           ClosureSocketValueType::VectorCurves,
           ClosureSocketValueType::RGBCurves))
  {
    rna::PointerPropertyBuilder prop = srna.add_pointer("curve_mapping")
                                           .struct_type(RNA_CurveMapping)
                                           .label(socket.name().c_str())
                                           .description(socket.description().c_str())
                                           .overridable_library();
    if (socket_value.curve_mapping) {
      std::shared_ptr<CurveMapping> default_curve_mapping(
          BKE_curvemapping_copy(socket_value.curve_mapping), CurveMappingDeleter());
      prop.default_struct_func([default_curve_mapping]() -> void * {
        return BKE_curvemapping_copy(default_curve_mapping.get());
      });
    }
    return prop;
  }
  if (socket_value.type == ClosureSocketValueType::ColorRamp) {
    rna::PointerPropertyBuilder prop = srna.add_pointer("color_ramp")
                                           .struct_type(RNA_ColorRamp)
                                           .label(socket.name().c_str())
                                           .description(socket.description().c_str())
                                           .overridable_library();
    if (socket_value.color_ramp) {
      std::shared_ptr<ColorBand> default_color_ramp(
          BKE_colorband_copy_or_null(socket_value.color_ramp), ColorRampDeleter());
      prop.default_struct_func([default_color_ramp]() -> void * {
        return BKE_colorband_copy_or_null(default_color_ramp.get());
      });
    }
    return prop;
  }
  return nullptr;
}

static bke::bNodeSocketType *make_socket_type_closure()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_CLOSURE, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<nodes::ClosurePtr>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    new (r_value) nodes::ClosurePtr(
        closure_socket_default_value(*static_cast<const bNodeSocketValueClosure *>(socket_value)));
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    return SocketValueVariant::from(
        closure_socket_default_value(*static_cast<const bNodeSocketValueClosure *>(socket_value)));
  };
  static SocketValueVariant default_value = SocketValueVariant::from(nodes::ClosurePtr());
  socktype->geometry_nodes_default_value = &default_value;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    const auto &socket_value = *static_cast<const bNodeSocketValueClosure *>(socket.socket_data);
    make_common_type_prop(srna,
                          socket,
                          nodes::geometry_nodes_input_type_items_fallback_or_builtin_closure,
                          socket_value.type == ClosureSocketValueType::None ?
                              nodes::GeometryNodesInputType::Fallback :
                              nodes::GeometryNodesInputType::BuiltinClosure,
                          r_generated);
    srna.add_enum("closure_type")
        .items(rna_enum_socket_closure_type_items)
        .default_value(int(socket_value.type))
        .label("Subtype")
        .update(nodes::geometry_nodes_property_update);
    if (PropertyRNA *prop = make_builtin_closure_value_prop(srna, socket)) {
      rna::PropertyBuilder(prop).update(nodes::geometry_nodes_property_update);
    }
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      [](const bke::UpdatePropsOnInterfaceChangeParams &p) {
        const auto &socket_value = *static_cast<const bNodeSocketValueClosure *>(
            p.io_socket.socket_data);
        if (ELEM(socket_value.type,
                 ClosureSocketValueType::FloatCurve,
                 ClosureSocketValueType::VectorCurves,
                 ClosureSocketValueType::RGBCurves,
                 ClosureSocketValueType::ColorRamp))
        {
          RNA_enum_set(&p.props, "type", int(nodes::GeometryNodesInputType::BuiltinClosure));
          RNA_enum_set(&p.props, "closure_type", int(socket_value.type));
        }
        else {
          RNA_enum_set(&p.props, "type", int(nodes::GeometryNodesInputType::Fallback));
          RNA_enum_set(&p.props, "closure_type", int(ClosureSocketValueType::None));
        }
      };
  socktype->get_eval_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketEvalValueParams &p) -> std::optional<SocketValueVariant> {
    PropertyRNA *type_prop = RNA_struct_find_property(&p.props, "type");
    if (!type_prop) {
      return std::nullopt;
    }
    if (nodes::GeometryNodesInputType(RNA_property_enum_get(&p.props, type_prop)) !=
        nodes::GeometryNodesInputType::BuiltinClosure)
    {
      return std::nullopt;
    }
    const ClosureSocketValueType closure_type = RNA_enum_get<ClosureSocketValueType>(
        &p.props, "closure_type");

    auto get_curve_mapping = [&]() -> const CurveMapping * {
      PointerRNA curve_mapping_ptr = RNA_pointer_get(&p.props, "curve_mapping");
      if (!curve_mapping_ptr) {
        return nullptr;
      }
      if (curve_mapping_ptr.type != RNA_CurveMapping) {
        return nullptr;
      }
      return curve_mapping_ptr.data_as<CurveMapping>();
    };
    switch (closure_type) {
      case ClosureSocketValueType::None: {
        break;
      }
      case ClosureSocketValueType::FloatCurve: {
        if (const CurveMapping *curve_mapping = get_curve_mapping()) {
          return SocketValueVariant::from(nodes::closure_from_float_curve_mapping(*curve_mapping));
        }
        break;
      }
      case ClosureSocketValueType::VectorCurves: {
        if (const CurveMapping *curve_mapping = get_curve_mapping()) {
          return SocketValueVariant::from(
              nodes::closure_from_vector_curves_mapping(*curve_mapping));
        }
        break;
      }
      case ClosureSocketValueType::RGBCurves: {
        if (const CurveMapping *curve_mapping = get_curve_mapping()) {
          return SocketValueVariant::from(nodes::closure_from_rgb_curves_mapping(*curve_mapping));
        }
        break;
      }
      case ClosureSocketValueType::ColorRamp: {
        PointerRNA color_ramp_ptr = RNA_pointer_get(&p.props, "color_ramp");
        if (!color_ramp_ptr) {
          break;
        }
        if (color_ramp_ptr.type != RNA_ColorRamp) {
          break;
        }
        const ColorBand *color_ramp = color_ramp_ptr.data_as<ColorBand>();
        return SocketValueVariant::from(nodes::closure_from_color_ramp(*color_ramp));
      }
    }
    return std::nullopt;
  };
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_fallback,
                          nodes::CompositorNodesInputType::Fallback,
                          r_generated);
    if (PropertyRNA *prop = make_builtin_closure_value_prop(srna, socket)) {
      rna::PropertyBuilder(prop).update(NC_SCENE | ND_SEQUENCER,
                                        sequencer_compositor_input_update);
    }
  };
  socktype->make_scene_compositor_effect_input_srna =
      [](const bNodeTree & /*tree*/,
         rna::StructBuilder srna,
         const bNodeTreeInterfaceSocket &socket,
         nodes::GeneratedTreeSrnaData & /*r_generated*/) {
        if (PropertyRNA *property = make_builtin_closure_value_prop(srna, socket)) {
          set_scene_compositor_effect_property_common_properties(property);
        }
      };
  return socktype;
}

static void set_float_property_ui_range(PropertyRNA &prop, const bNodeSocketValueFloat &data)
{
  rna::FloatPropertyBuilder(&prop)
      .soft_range(data.min, data.max)
      .step(std::clamp(data.step, UI_PRECISION_FLOAT_STEP_MIN, UI_PRECISION_FLOAT_STEP_MAX) /
            UI_PRECISION_FLOAT_SCALE)
      .precision(std::clamp(data.precision, 0, UI_PRECISION_FLOAT_MAX));
}

static bke::bNodeSocketType *make_socket_type_float(PropertySubType subtype)
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_FLOAT, subtype);
  socktype->base_cpp_type = &CPPType::get<float>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<float *>(
        r_value) = (static_cast<bNodeSocketValueFloat *>(const_cast<void *>(socket_value)))->value;
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    const float value =
        (static_cast<bNodeSocketValueFloat *>(const_cast<void *>(socket_value)))->value;
    return SocketValueVariant(value);
  };
  static SocketValueVariant default_value{0.0f};
  socktype->geometry_nodes_default_value = &default_value;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    PropertyRNA *prop;
    const auto *data = static_cast<const bNodeSocketValueFloat *>(socket.socket_data);
    prop = srna.add_float("value")
               .label(socket.name().c_str())
               .description(socket.description().c_str())
               .default_value(data->value)
               .range(-FLT_MAX, FLT_MAX)
               .soft_range(data->min, data->max)
               .step(1)
               .force_geometry_eval()
               .update(nodes::geometry_nodes_property_update)
               .overridable_library()
               .subtype(PropertySubType(data->subtype));
    set_float_property_ui_range(*prop, *data);
    make_common_value_and_attribute_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__value_or_attribute;
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    PropertyRNA *prop;
    const auto *data = static_cast<const bNodeSocketValueFloat *>(socket.socket_data);
    prop = srna.add_float("value")
               .label(socket.name().c_str())
               .description(socket.description().c_str())
               .default_value(data->value)
               .range(-FLT_MAX, FLT_MAX)
               .soft_range(data->min, data->max)
               .step(1)
               .subtype(PropertySubType(data->subtype))
               .update(NC_SCENE | ND_SEQUENCER, sequencer_compositor_input_update);
    set_float_property_ui_range(*prop, *data);
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_value,
                          nodes::CompositorNodesInputType::Value,
                          r_generated);
  };
  socktype->make_scene_compositor_effect_input_srna =
      [](const bNodeTree & /*tree*/,
         rna::StructBuilder srna,
         const bNodeTreeInterfaceSocket &socket,
         nodes::GeneratedTreeSrnaData & /*r_generated*/) {
        const auto *data = static_cast<const bNodeSocketValueFloat *>(socket.socket_data);
        PropertyRNA *property = srna.add_float("value")
                                    .label(socket.name().c_str())
                                    .description(socket.description().c_str())
                                    .default_value(data->value)
                                    .range(-FLT_MAX, FLT_MAX)
                                    .soft_range(data->min, data->max)
                                    .step(1)
                                    .subtype(PropertySubType(data->subtype));
        set_float_property_ui_range(*property, *data);
        set_scene_compositor_effect_property_common_properties(property);
      };
  static constexpr auto get_rna_value = [](PointerRNA &props) {
    return RNA_float_get(&props, "value");
  };
  socktype->get_eval_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketEvalValueParams &p) -> std::optional<SocketValueVariant> {
    const nodes::GeometryNodesInputType type = get_geometry_nodes_input_type(p);
    if (type == nodes::GeometryNodesInputType::Value) {
      return SocketValueVariant(get_rna_value(p.props));
    }
    if (type == nodes::GeometryNodesInputType::Attribute) {
      return load_attribute_field_input<float>(p.props);
    }
    return std::nullopt;
  };
  socktype->get_inference_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        if (is_geometry_nodes_value_input(p)) {
          p.r_value = nodes::InferenceValue::from_primitive(
              &p.scope.add_value(get_rna_value(p.props)));
        }
      };
  socktype->get_inference_value_from_rna_props__compositor_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        p.r_value = nodes::InferenceValue::from_primitive(
            &p.scope.add_value(get_rna_value(p.props)));
      };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_int(PropertySubType subtype)
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_INT, subtype);
  socktype->base_cpp_type = &CPPType::get<int>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<int *>(
        r_value) = (static_cast<bNodeSocketValueInt *>(const_cast<void *>(socket_value)))->value;
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    const int value =
        (static_cast<bNodeSocketValueInt *>(const_cast<void *>(socket_value)))->value;
    return SocketValueVariant(value);
  };
  static SocketValueVariant default_value{0};
  socktype->geometry_nodes_default_value = &default_value;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    const auto *data = static_cast<const bNodeSocketValueInt *>(socket.socket_data);
    srna.add_int("value")
        .label(socket.name().c_str())
        .description(socket.description().c_str())
        .default_value(data->value)
        .range(INT32_MIN, INT32_MAX)
        .soft_range(data->min, data->max)
        .force_geometry_eval()
        .update(nodes::geometry_nodes_property_update)
        .overridable_library()
        .subtype(PropertySubType(data->subtype));
    make_common_value_and_attribute_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__value_or_attribute;
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    const auto *data = static_cast<const bNodeSocketValueInt *>(socket.socket_data);
    srna.add_int("value")
        .label(socket.name().c_str())
        .description(socket.description().c_str())
        .default_value(data->value)
        .range(INT32_MIN, INT32_MAX)
        .soft_range(data->min, data->max)
        .subtype(PropertySubType(data->subtype))
        .update(NC_SCENE | ND_SEQUENCER, sequencer_compositor_input_update);
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_value,
                          nodes::CompositorNodesInputType::Value,
                          r_generated);
  };
  socktype->make_scene_compositor_effect_input_srna =
      [](const bNodeTree & /*tree*/,
         rna::StructBuilder srna,
         const bNodeTreeInterfaceSocket &socket,
         nodes::GeneratedTreeSrnaData & /*r_generated*/) {
        const auto *data = static_cast<const bNodeSocketValueInt *>(socket.socket_data);
        PropertyRNA *property = srna.add_int("value")
                                    .label(socket.name().c_str())
                                    .description(socket.description().c_str())
                                    .default_value(data->value)
                                    .range(INT32_MIN, INT32_MAX)
                                    .soft_range(data->min, data->max)
                                    .subtype(PropertySubType(data->subtype));
        set_scene_compositor_effect_property_common_properties(property);
      };
  static constexpr auto get_rna_value = [](PointerRNA &props) {
    return RNA_int_get(&props, "value");
  };
  socktype->get_eval_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketEvalValueParams &p) -> std::optional<SocketValueVariant> {
    const nodes::GeometryNodesInputType type = get_geometry_nodes_input_type(p);
    if (type == nodes::GeometryNodesInputType::Value) {
      return SocketValueVariant(get_rna_value(p.props));
    }
    if (type == nodes::GeometryNodesInputType::Attribute) {
      return load_attribute_field_input<int>(p.props);
    }
    return std::nullopt;
  };
  socktype->get_inference_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        if (is_geometry_nodes_value_input(p)) {
          p.r_value = nodes::InferenceValue::from_primitive(
              &p.scope.add_value(get_rna_value(p.props)));
        }
      };
  socktype->get_inference_value_from_rna_props__compositor_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        p.r_value = nodes::InferenceValue::from_primitive(
            &p.scope.add_value(get_rna_value(p.props)));
      };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_vector(PropertySubType subtype, const int dimensions)
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_VECTOR, subtype, dimensions);
  socktype->base_cpp_type = &CPPType::get<float3>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<float3 *>(r_value) =
        (static_cast<bNodeSocketValueVector *>(const_cast<void *>(socket_value)))->value;
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    const float3 value =
        (static_cast<bNodeSocketValueVector *>(const_cast<void *>(socket_value)))->value;
    return SocketValueVariant(value);
  };
  static SocketValueVariant default_value{float3(0, 0, 0)};
  socktype->geometry_nodes_default_value = &default_value;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    const auto *data = static_cast<const bNodeSocketValueVector *>(socket.socket_data);
    srna.add_float_array("value", data->dimensions, PROP_XYZ)
        .label(socket.name().c_str())
        .description(socket.description().c_str())
        .default_value(Span(data->value, data->dimensions))
        .range(-FLT_MAX, FLT_MAX)
        .soft_range(data->min, data->max)
        .step(1)
        .force_geometry_eval()
        .update(nodes::geometry_nodes_property_update)
        .overridable_library()
        .subtype(PropertySubType(data->subtype));
    make_common_value_and_attribute_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__value_or_attribute;
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    const auto *data = static_cast<const bNodeSocketValueVector *>(socket.socket_data);
    srna.add_float_array("value", data->dimensions, PROP_XYZ)
        .label(socket.name().c_str())
        .description(socket.description().c_str())
        .default_value(Span(data->value, data->dimensions))
        .range(-FLT_MAX, FLT_MAX)
        .soft_range(data->min, data->max)
        .step(1)
        .subtype(PropertySubType(data->subtype))
        .update(NC_SCENE | ND_SEQUENCER, sequencer_compositor_input_update);
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_value,
                          nodes::CompositorNodesInputType::Value,
                          r_generated);
  };
  socktype->make_scene_compositor_effect_input_srna =
      [](const bNodeTree & /*tree*/,
         rna::StructBuilder srna,
         const bNodeTreeInterfaceSocket &socket,
         nodes::GeneratedTreeSrnaData & /*r_generated*/) {
        const auto *data = static_cast<const bNodeSocketValueVector *>(socket.socket_data);
        PropertyRNA *property = srna.add_float_array("value", data->dimensions, PROP_XYZ)
                                    .label(socket.name().c_str())
                                    .description(socket.description().c_str())
                                    .default_value(Span(data->value, data->dimensions))
                                    .range(-FLT_MAX, FLT_MAX)
                                    .soft_range(data->min, data->max)
                                    .step(1)
                                    .subtype(PropertySubType(data->subtype));
        set_scene_compositor_effect_property_common_properties(property);
      };
  static constexpr auto get_rna_value = [](PointerRNA &props) {
    /* Vector can have variable length. Zero initialize in case length is below 3. */
    float4 value = float4(0.0f);
    RNA_float_get_array(&props, "value", value);
    return float3(value);
  };
  socktype->get_eval_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketEvalValueParams &p) -> std::optional<SocketValueVariant> {
    const nodes::GeometryNodesInputType type = get_geometry_nodes_input_type(p);
    if (type == nodes::GeometryNodesInputType::Value) {
      return SocketValueVariant(get_rna_value(p.props));
    }
    if (type == nodes::GeometryNodesInputType::Attribute) {
      return load_attribute_field_input<float3>(p.props);
    }
    return std::nullopt;
  };
  socktype->get_inference_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        if (is_geometry_nodes_value_input(p)) {
          p.r_value = nodes::InferenceValue::from_primitive(
              &p.scope.add_value(get_rna_value(p.props)));
        }
      };
  socktype->get_inference_value_from_rna_props__compositor_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        p.r_value = nodes::InferenceValue::from_primitive(
            &p.scope.add_value(get_rna_value(p.props)));
      };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_int_vector(PropertySubType subtype,
                                                         const int dimensions)
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_INT_VECTOR, subtype, dimensions);
  socktype->base_cpp_type = &CPPType::get<int3>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<int3 *>(r_value) =
        (static_cast<bNodeSocketValueIntVector *>(const_cast<void *>(socket_value)))->value;
  };
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    const auto *data = static_cast<const bNodeSocketValueIntVector *>(socket.socket_data);
    srna.add_int_array("value", data->dimensions, PROP_XYZ)
        .label(socket.name().c_str())
        .description(socket.description().c_str())
        .default_value(Span(data->value, data->dimensions))
        .range(INT_MIN, INT_MAX)
        .soft_range(data->min, data->max)
        .subtype(PropertySubType(data->subtype))
        .update(NC_SCENE | ND_SEQUENCER, sequencer_compositor_input_update);
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_value,
                          nodes::CompositorNodesInputType::Value,
                          r_generated);
  };
  socktype->make_scene_compositor_effect_input_srna =
      [](const bNodeTree & /*tree*/,
         rna::StructBuilder srna,
         const bNodeTreeInterfaceSocket &socket,
         nodes::GeneratedTreeSrnaData & /*r_generated*/) {
        const auto *data = static_cast<const bNodeSocketValueIntVector *>(socket.socket_data);
        PropertyRNA *property = srna.add_int_array("value", data->dimensions, PROP_XYZ)
                                    .label(socket.name().c_str())
                                    .description(socket.description().c_str())
                                    .default_value(Span(data->value, data->dimensions))
                                    .range(INT_MIN, INT_MAX)
                                    .soft_range(data->min, data->max)
                                    .subtype(PropertySubType(data->subtype));
        set_scene_compositor_effect_property_common_properties(property);
      };
  static constexpr auto get_rna_value = [](PointerRNA &props) {
    /* Vector can have variable length. Zero initialize in case length is below 3. */
    int4 value = int4(0);
    RNA_int_get_array(&props, "value", value);
    return int3(value);
  };
  socktype->get_inference_value_from_rna_props__compositor_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        p.r_value = nodes::InferenceValue::from_primitive(
            &p.scope.add_value(get_rna_value(p.props)));
      };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_rgba()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_RGBA, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<ColorGeometry4f>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<ColorGeometry4f *>(
        r_value) = (static_cast<bNodeSocketValueRGBA *>(const_cast<void *>(socket_value)))->value;
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    const ColorGeometry4f value =
        (static_cast<bNodeSocketValueRGBA *>(const_cast<void *>(socket_value)))->value;
    return SocketValueVariant(value);
  };
  static SocketValueVariant default_value{ColorGeometry4f(0, 0, 0, 0)};
  socktype->geometry_nodes_default_value = &default_value;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    const auto *data = static_cast<const bNodeSocketValueRGBA *>(socket.socket_data);
    srna.add_float_array("value", 4, PROP_COLOR)
        .label(socket.name().c_str())
        .description(socket.description().c_str())
        .default_value(data->value)
        .range(-FLT_MAX, FLT_MAX)
        .soft_range(0.0f, 1.0f)
        .step(1)
        .force_geometry_eval()
        .update(nodes::geometry_nodes_property_update)
        .overridable_library();
    make_common_value_and_attribute_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__value_or_attribute;
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    const auto *data = static_cast<const bNodeSocketValueRGBA *>(socket.socket_data);
    srna.add_float_array("value", 4, PROP_COLOR)
        .label(socket.name().c_str())
        .description(socket.description().c_str())
        .default_value(data->value)
        .range(-FLT_MAX, FLT_MAX)
        .soft_range(0.0f, 1.0f)
        .step(1)
        .update(NC_SCENE | ND_SEQUENCER, sequencer_compositor_input_update);
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_value,
                          nodes::CompositorNodesInputType::Value,
                          r_generated);
  };
  socktype->make_scene_compositor_effect_input_srna =
      [](const bNodeTree & /*tree*/,
         rna::StructBuilder srna,
         const bNodeTreeInterfaceSocket &socket,
         nodes::GeneratedTreeSrnaData & /*r_generated*/) {
        const auto *data = static_cast<const bNodeSocketValueRGBA *>(socket.socket_data);
        PropertyRNA *property = srna.add_float_array("value", 4, PROP_COLOR)
                                    .label(socket.name().c_str())
                                    .description(socket.description().c_str())
                                    .default_value(data->value)
                                    .range(-FLT_MAX, FLT_MAX)
                                    .soft_range(0.0f, 1.0f)
                                    .step(1);
        set_scene_compositor_effect_property_common_properties(property);
      };
  static constexpr auto get_rna_value = [](PointerRNA &props) {
    ColorGeometry4f value;
    RNA_float_get_array(&props, "value", value);
    return value;
  };
  socktype->get_eval_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketEvalValueParams &p) -> std::optional<SocketValueVariant> {
    const nodes::GeometryNodesInputType type = get_geometry_nodes_input_type(p);
    if (type == nodes::GeometryNodesInputType::Value) {
      return SocketValueVariant(get_rna_value(p.props));
    }
    if (type == nodes::GeometryNodesInputType::Attribute) {
      return load_attribute_field_input<ColorGeometry4f>(p.props);
    }
    return std::nullopt;
  };
  socktype->get_inference_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        if (is_geometry_nodes_value_input(p)) {
          p.r_value = nodes::InferenceValue::from_primitive(
              &p.scope.add_value(get_rna_value(p.props)));
        }
      };
  socktype->get_inference_value_from_rna_props__compositor_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        p.r_value = nodes::InferenceValue::from_primitive(
            &p.scope.add_value(get_rna_value(p.props)));
      };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_string(PropertySubType subtype)
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_STRING, subtype);
  socktype->base_cpp_type = &CPPType::get<std::string>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    new (r_value) std::string(
        (static_cast<bNodeSocketValueString *>(const_cast<void *>(socket_value)))->value);
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    std::string value =
        (static_cast<bNodeSocketValueString *>(const_cast<void *>(socket_value)))->value;
    return SocketValueVariant(value);
  };
  static SocketValueVariant default_value{std::string()};
  socktype->geometry_nodes_default_value = &default_value;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    PropertyRNA *prop;
    const auto *data = static_cast<const bNodeSocketValueString *>(socket.socket_data);
    prop = srna.add_string("value")
               .label(socket.name().c_str())
               .description(socket.description().c_str())
               .default_value(data->value[0] ? data->value : nullptr)
               .force_geometry_eval()
               .update(nodes::geometry_nodes_property_update)
               .overridable_library();
    PropertySubType subtype = PropertySubType(data->subtype);
    rna::PropertyBuilder(prop).subtype(subtype);
    if (subtype == PROP_FILEPATH) {
      rna::StringPropertyBuilder(prop).path_supports_blend_relative();
    }
    make_common_value_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__value;
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    PropertyRNA *prop;
    const auto *data = static_cast<const bNodeSocketValueString *>(socket.socket_data);
    prop = srna.add_string("value")
               .label(socket.name().c_str())
               .description(socket.description().c_str())
               .default_value(data->value[0] ? data->value : nullptr)
               .update(NC_SCENE | ND_SEQUENCER, sequencer_compositor_input_update);
    PropertySubType subtype = PropertySubType(data->subtype);
    rna::PropertyBuilder(prop).subtype(subtype);
    if (subtype == PROP_FILEPATH) {
      rna::StringPropertyBuilder(prop).path_supports_blend_relative();
    }
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_value,
                          nodes::CompositorNodesInputType::Value,
                          r_generated);
  };
  socktype->make_scene_compositor_effect_input_srna =
      [](const bNodeTree & /*tree*/,
         rna::StructBuilder srna,
         const bNodeTreeInterfaceSocket &socket,
         nodes::GeneratedTreeSrnaData & /*r_generated*/) {
        const auto *data = static_cast<const bNodeSocketValueString *>(socket.socket_data);
        PropertyRNA *property = srna.add_string("value")
                                    .label(socket.name().c_str())
                                    .description(socket.description().c_str())
                                    .default_value(data->value[0] ? data->value : nullptr);
        const PropertySubType subtype = PropertySubType(data->subtype);
        rna::PropertyBuilder(property).subtype(subtype);
        if (subtype == PROP_FILEPATH) {
          rna::StringPropertyBuilder(property).path_supports_blend_relative();
        }
        set_scene_compositor_effect_property_common_properties(property);
      };
  static constexpr auto get_rna_value = [](PointerRNA &props) {
    return RNA_string_get(&props, "value");
  };
  socktype->get_eval_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketEvalValueParams &p) -> std::optional<SocketValueVariant> {
    if (get_geometry_nodes_input_type(p) == nodes::GeometryNodesInputType::Value) {
      return SocketValueVariant(get_rna_value(p.props));
    }
    return std::nullopt;
  };
  socktype->get_inference_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        if (is_geometry_nodes_value_input(p)) {
          p.r_value = nodes::InferenceValue::from_primitive(
              &p.scope.add_value(get_rna_value(p.props)));
        }
      };
  socktype->get_inference_value_from_rna_props__compositor_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        p.r_value = nodes::InferenceValue::from_primitive(
            &p.scope.add_value(get_rna_value(p.props)));
      };
  return socktype;
}

static Span<EnumPropertyItem> enum_property_items_from_menu_node_socket(
    const bNodeSocketValueMenu *menu,
    bool &r_default_value_found,
    nodes::GeneratedTreeSrnaData &r_generated)
{
  r_default_value_found = false;
  if (menu->has_conflict() || !menu->enum_items) {
    return rna_enum_dummy_NULL_items;
  }
  MutableSpan<EnumPropertyItem> new_items =
      r_generated.scope.allocator().allocate_array<EnumPropertyItem>(
          menu->enum_items->items.size());
  for (const int i : menu->enum_items->items.index_range()) {
    const bke::RuntimeNodeEnumItem &item_data = menu->enum_items->items[i];
    EnumPropertyItem item{};
    item.value = item_data.identifier;
    if (item.value == menu->value) {
      r_default_value_found = true;
    }
    item.identifier = item_data.name.c_str();
    item.name = item_data.name.c_str();
    item.description = item_data.description.c_str();
    new_items[i] = item;
  }
  return new_items;
}

static bke::bNodeSocketType *make_socket_type_menu()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_MENU, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<nodes::MenuValue>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    new (r_value) nodes::MenuValue(
        (static_cast<bNodeSocketValueMenu *>(const_cast<void *>(socket_value)))->value);
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    const nodes::MenuValue value{
        (static_cast<bNodeSocketValueMenu *>(const_cast<void *>(socket_value)))->value};
    return SocketValueVariant::from(value);
  };
  static SocketValueVariant default_value = SocketValueVariant::from(nodes::MenuValue());
  socktype->geometry_nodes_default_value = &default_value;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    const auto *data = static_cast<const bNodeSocketValueMenu *>(socket.socket_data);
    bool default_value_found = false;
    const Span<EnumPropertyItem> items = enum_property_items_from_menu_node_socket(
        data, default_value_found, r_generated);
    srna.add_enum("value")
        .label(socket.name().c_str())
        .description(socket.description().c_str())
        .items(items)
        .default_value(default_value_found ? data->value : 0)
        .force_geometry_eval()
        .update(nodes::geometry_nodes_property_update)
        .overridable_library();
    make_common_value_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__value;
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    const auto *data = static_cast<const bNodeSocketValueMenu *>(socket.socket_data);
    bool default_value_found = false;
    const Span<EnumPropertyItem> items = enum_property_items_from_menu_node_socket(
        data, default_value_found, r_generated);
    srna.add_enum("value")
        .label(socket.name().c_str())
        .description(socket.description().c_str())
        .items(items)
        .default_value(default_value_found ? data->value : 0)
        .update(NC_SCENE | ND_SEQUENCER, sequencer_compositor_input_update);
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_value,
                          nodes::CompositorNodesInputType::Value,
                          r_generated);
  };
  socktype->make_scene_compositor_effect_input_srna =
      [](const bNodeTree & /*tree*/,
         rna::StructBuilder srna,
         const bNodeTreeInterfaceSocket &socket,
         nodes::GeneratedTreeSrnaData &r_generated) {
        const auto *data = static_cast<const bNodeSocketValueMenu *>(socket.socket_data);
        bool default_value_found = false;
        const Span<EnumPropertyItem> items = enum_property_items_from_menu_node_socket(
            data, default_value_found, r_generated);
        PropertyRNA *property = srna.add_enum("value")
                                    .label(socket.name().c_str())
                                    .description(socket.description().c_str())
                                    .items(items)
                                    .default_value(default_value_found ? data->value : 0);
        set_scene_compositor_effect_property_common_properties(property);
      };
  static constexpr auto get_rna_value = [](PointerRNA &props) {
    return nodes::MenuValue(RNA_enum_get(&props, "value"));
  };
  socktype->get_eval_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketEvalValueParams &p) -> std::optional<SocketValueVariant> {
    if (get_geometry_nodes_input_type(p) == nodes::GeometryNodesInputType::Value) {
      return SocketValueVariant::from(get_rna_value(p.props));
    }
    return std::nullopt;
  };
  socktype->get_inference_value_from_rna_props__geometry_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        if (is_geometry_nodes_value_input(p)) {
          p.r_value = nodes::InferenceValue::from_primitive(
              &p.scope.add_value(get_rna_value(p.props)));
        }
      };
  socktype->get_inference_value_from_rna_props__compositor_nodes =
      [](bke::GetSocketInferenceValueParams &p) {
        p.r_value = nodes::InferenceValue::from_primitive(
            &p.scope.add_value(get_rna_value(p.props)));
      };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_object()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_OBJECT, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<Object *>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<Object **>(r_value) =
        (static_cast<bNodeSocketValueObject *>(const_cast<void *>(socket_value)))->value;
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    Object *object = static_cast<const bNodeSocketValueObject *>(socket_value)->value;
    return SocketValueVariant::from(object);
  };
  static SocketValueVariant default_value = SocketValueVariant::from(
      static_cast<Object *>(nullptr));
  socktype->geometry_nodes_default_value = &default_value;
  socktype->get_eval_value_from_rna_props__geometry_nodes =
      get_data_block_eval_value_from_rna_props<Object>;
  socktype->get_inference_value_from_rna_props__geometry_nodes =
      get_data_block_inference_value_from_rna_props__geometry_nodes<Object>;
  socktype->get_inference_value_from_rna_props__compositor_nodes =
      get_data_block_inference_value_from_rna_props<Object>;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    rna::PointerPropertyBuilder prop = srna.add_pointer("value")
                                           .struct_type(RNA_Object)
                                           .label(socket.name().c_str())
                                           .description(socket.description().c_str());
    const auto *default_value = reinterpret_cast<const bNodeSocketValueObject *>(
        socket.socket_data);
    if (default_value->value) {
      prop.default_session_uid(default_value->value->id.session_uid);
    }
    prop.force_geometry_eval();
    prop.overridable_library();
    prop.update(data_block_pointer_update);
    make_common_value_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__value;
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    rna::PointerPropertyBuilder prop = srna.add_pointer("value")
                                           .struct_type(RNA_Object)
                                           .label(socket.name().c_str())
                                           .description(socket.description().c_str())
                                           .update(NC_SCENE | ND_SEQUENCER,
                                                   sequencer_compositor_input_update);
    const auto *default_value = reinterpret_cast<const bNodeSocketValueObject *>(
        socket.socket_data);
    if (default_value->value) {
      prop.default_session_uid(default_value->value->id.session_uid);
    }
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_value,
                          nodes::CompositorNodesInputType::Value,
                          r_generated);
  };
  socktype->make_scene_compositor_effect_input_srna =
      [](const bNodeTree & /*tree*/,
         rna::StructBuilder srna,
         const bNodeTreeInterfaceSocket &socket,
         nodes::GeneratedTreeSrnaData & /*r_generated*/) {
        rna::PointerPropertyBuilder property = srna.add_pointer("value")
                                                   .struct_type(RNA_Object)
                                                   .label(socket.name().c_str())
                                                   .description(socket.description().c_str());
        const auto *default_value = reinterpret_cast<const bNodeSocketValueObject *>(
            socket.socket_data);
        if (default_value->value) {
          property.default_session_uid(default_value->value->id.session_uid);
        }
        set_scene_compositor_effect_property_common_properties(property);
        property.update(data_block_pointer_update);
      };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_geometry()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_GEOMETRY, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<bke::GeometrySet>();
  socktype->get_base_cpp_value = [](const void * /*socket_value*/, void *r_value) {
    new (r_value) bke::GeometrySet();
  };
  socktype->get_geometry_nodes_cpp_value = [](const void * /*socket_value*/) {
    return SocketValueVariant::from(bke::GeometrySet());
  };
  static SocketValueVariant default_value = SocketValueVariant::from(bke::GeometrySet());
  socktype->geometry_nodes_default_value = &default_value;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    make_common_fallback_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__fallback;
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_fallback,
                          nodes::CompositorNodesInputType::Fallback,
                          r_generated);
  };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_collection()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_COLLECTION, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<Collection *>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<Collection **>(r_value) =
        (static_cast<bNodeSocketValueCollection *>(const_cast<void *>(socket_value)))->value;
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    Collection *collection = static_cast<const bNodeSocketValueCollection *>(socket_value)->value;
    return SocketValueVariant::from(collection);
  };
  static SocketValueVariant default_value = SocketValueVariant::from(
      static_cast<Collection *>(nullptr));
  socktype->geometry_nodes_default_value = &default_value;
  socktype->get_eval_value_from_rna_props__geometry_nodes =
      get_data_block_eval_value_from_rna_props<Collection>;
  socktype->get_inference_value_from_rna_props__geometry_nodes =
      get_data_block_inference_value_from_rna_props__geometry_nodes<Collection>;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    rna::PointerPropertyBuilder prop = srna.add_pointer("value")
                                           .struct_type(RNA_Collection)
                                           .label(socket.name().c_str())
                                           .description(socket.description().c_str());
    const auto *default_value = reinterpret_cast<const bNodeSocketValueCollection *>(
        socket.socket_data);
    if (default_value->value) {
      prop.default_session_uid(default_value->value->id.session_uid);
    }
    prop.force_geometry_eval();
    prop.overridable_library();
    prop.update(data_block_pointer_update);
    make_common_value_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__value;
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_fallback,
                          nodes::CompositorNodesInputType::Fallback,
                          r_generated);
  };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_texture()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_TEXTURE, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<Tex *>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<Tex **>(r_value) =
        (static_cast<bNodeSocketValueTexture *>(const_cast<void *>(socket_value)))->value;
  };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_image()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_IMAGE, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<Image *>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<Image **>(
        r_value) = (static_cast<bNodeSocketValueImage *>(const_cast<void *>(socket_value)))->value;
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    Image *image = static_cast<const bNodeSocketValueImage *>(socket_value)->value;
    return SocketValueVariant::from(image);
  };
  static SocketValueVariant default_value = SocketValueVariant::from(
      static_cast<Image *>(nullptr));
  socktype->geometry_nodes_default_value = &default_value;
  socktype->get_eval_value_from_rna_props__geometry_nodes =
      get_data_block_eval_value_from_rna_props<Image>;
  socktype->get_inference_value_from_rna_props__geometry_nodes =
      get_data_block_inference_value_from_rna_props__geometry_nodes<Image>;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    rna::PointerPropertyBuilder prop = srna.add_pointer("value")
                                           .struct_type(RNA_Image)
                                           .label(socket.name().c_str())
                                           .description(socket.description().c_str());
    const auto *default_value = reinterpret_cast<const bNodeSocketValueImage *>(
        socket.socket_data);
    if (default_value->value) {
      prop.default_session_uid(default_value->value->id.session_uid);
    }
    prop.force_geometry_eval();
    prop.overridable_library();
    prop.update(data_block_pointer_update);
    make_common_value_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__value;
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_fallback,
                          nodes::CompositorNodesInputType::Fallback,
                          r_generated);
  };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_material()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_MATERIAL, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<Material *>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<Material **>(r_value) =
        (static_cast<bNodeSocketValueMaterial *>(const_cast<void *>(socket_value)))->value;
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    Material *material = static_cast<const bNodeSocketValueMaterial *>(socket_value)->value;
    return SocketValueVariant::from(material);
  };
  static SocketValueVariant default_value = SocketValueVariant::from(
      static_cast<Material *>(nullptr));
  socktype->geometry_nodes_default_value = &default_value;
  socktype->get_eval_value_from_rna_props__geometry_nodes =
      get_data_block_eval_value_from_rna_props<Material>;
  socktype->get_inference_value_from_rna_props__geometry_nodes =
      get_data_block_inference_value_from_rna_props__geometry_nodes<Material>;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    rna::PointerPropertyBuilder prop = srna.add_pointer("value")
                                           .struct_type(RNA_Material)
                                           .label(socket.name().c_str())
                                           .description(socket.description().c_str());
    const auto *default_value = reinterpret_cast<const bNodeSocketValueMaterial *>(
        socket.socket_data);
    if (default_value->value) {
      prop.default_session_uid(default_value->value->id.session_uid);
    }
    prop.force_geometry_eval();
    prop.overridable_library();
    prop.update(data_block_pointer_update);
    make_common_value_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__value;
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_fallback,
                          nodes::CompositorNodesInputType::Fallback,
                          r_generated);
  };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_font()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_FONT, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<VFont *>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<VFont **>(
        r_value) = (static_cast<bNodeSocketValueFont *>(const_cast<void *>(socket_value)))->value;
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    VFont *font = static_cast<const bNodeSocketValueFont *>(socket_value)->value;
    return SocketValueVariant::from(font);
  };
  static SocketValueVariant default_value = SocketValueVariant::from(
      static_cast<VFont *>(nullptr));
  socktype->geometry_nodes_default_value = &default_value;
  socktype->get_eval_value_from_rna_props__geometry_nodes =
      get_data_block_eval_value_from_rna_props<VFont>;
  socktype->get_inference_value_from_rna_props__geometry_nodes =
      get_data_block_inference_value_from_rna_props__geometry_nodes<VFont>;
  socktype->get_inference_value_from_rna_props__compositor_nodes =
      get_data_block_inference_value_from_rna_props<VFont>;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    rna::PointerPropertyBuilder prop = srna.add_pointer("value")
                                           .struct_type(RNA_VectorFont)
                                           .label(socket.name().c_str())
                                           .description(socket.description().c_str());
    const auto *default_value = reinterpret_cast<const bNodeSocketValueFont *>(socket.socket_data);
    if (default_value->value) {
      prop.default_session_uid(default_value->value->id.session_uid);
    }
    prop.force_geometry_eval();
    prop.overridable_library();
    prop.update(data_block_pointer_update);
    make_common_value_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__value;
  socktype->make_compositor_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                  rna::StructBuilder srna,
                                                  const bNodeTreeInterfaceSocket &socket,
                                                  nodes::GeneratedTreeSrnaData &r_generated) {
    rna::PointerPropertyBuilder prop = srna.add_pointer("value")
                                           .struct_type(RNA_VectorFont)
                                           .label(socket.name().c_str())
                                           .description(socket.description().c_str())
                                           .update(NC_SCENE | ND_SEQUENCER,
                                                   sequencer_compositor_input_update);
    const auto *default_value = reinterpret_cast<const bNodeSocketValueFont *>(socket.socket_data);
    if (default_value->value) {
      prop.default_session_uid(default_value->value->id.session_uid);
    }
    make_common_type_prop(srna,
                          socket,
                          nodes::compositor_nodes_input_type_items_value,
                          nodes::CompositorNodesInputType::Value,
                          r_generated);
  };
  socktype->make_scene_compositor_effect_input_srna =
      [](const bNodeTree & /*tree*/,
         rna::StructBuilder srna,
         const bNodeTreeInterfaceSocket &socket,
         nodes::GeneratedTreeSrnaData & /*r_generated*/) {
        rna::PointerPropertyBuilder property = srna.add_pointer("value")
                                                   .struct_type(RNA_VectorFont)
                                                   .label(socket.name().c_str())
                                                   .description(socket.description().c_str());
        const auto *default_value = reinterpret_cast<const bNodeSocketValueFont *>(
            socket.socket_data);
        if (default_value->value) {
          property.default_session_uid(default_value->value->id.session_uid);
        }
        set_scene_compositor_effect_property_common_properties(property);
        property.update(data_block_pointer_update);
      };
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_scene()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_SCENE, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<Scene *>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<Scene **>(
        r_value) = (static_cast<bNodeSocketValueScene *>(const_cast<void *>(socket_value)))->value;
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    Scene *scene = static_cast<const bNodeSocketValueScene *>(socket_value)->value;
    return SocketValueVariant::from(scene);
  };
  static SocketValueVariant default_value = SocketValueVariant::from(
      static_cast<Scene *>(nullptr));
  socktype->geometry_nodes_default_value = &default_value;
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_text()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_TEXT_ID, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<Text *>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<Text **>(
        r_value) = (static_cast<bNodeSocketValueText *>(const_cast<void *>(socket_value)))->value;
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    Text *text = static_cast<const bNodeSocketValueText *>(socket_value)->value;
    return SocketValueVariant::from(text);
  };
  static SocketValueVariant default_value = SocketValueVariant::from(static_cast<Text *>(nullptr));
  socktype->geometry_nodes_default_value = &default_value;
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_mask()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_MASK, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<Mask *>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<Mask **>(
        r_value) = (static_cast<bNodeSocketValueMask *>(const_cast<void *>(socket_value)))->value;
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    Mask *mask = static_cast<const bNodeSocketValueMask *>(socket_value)->value;
    return SocketValueVariant::from(mask);
  };
  static SocketValueVariant default_value = SocketValueVariant::from(static_cast<Mask *>(nullptr));
  socktype->geometry_nodes_default_value = &default_value;
  return socktype;
}

static bke::bNodeSocketType *make_socket_type_sound()
{
  bke::bNodeSocketType *socktype = make_standard_socket_type(SOCK_SOUND, PROP_NONE);
  socktype->base_cpp_type = &CPPType::get<bSound *>();
  socktype->get_base_cpp_value = [](const void *socket_value, void *r_value) {
    *static_cast<bSound **>(
        r_value) = (static_cast<bNodeSocketValueSound *>(const_cast<void *>(socket_value)))->value;
  };
  socktype->get_geometry_nodes_cpp_value = [](const void *socket_value) {
    bSound *sound = static_cast<const bNodeSocketValueSound *>(socket_value)->value;
    return SocketValueVariant::from(sound);
  };
  static SocketValueVariant default_value = SocketValueVariant::from(
      static_cast<bSound *>(nullptr));
  socktype->geometry_nodes_default_value = &default_value;
  socktype->get_eval_value_from_rna_props__geometry_nodes =
      get_data_block_eval_value_from_rna_props<bSound>;
  socktype->get_inference_value_from_rna_props__geometry_nodes =
      get_data_block_inference_value_from_rna_props__geometry_nodes<bSound>;
  socktype->make_geometry_nodes_input_srna = [](const bNodeTree & /*tree*/,
                                                rna::StructBuilder srna,
                                                const bNodeTreeInterfaceSocket &socket,
                                                nodes::GeneratedTreeSrnaData &r_generated) {
    rna::PointerPropertyBuilder prop = srna.add_pointer("value")
                                           .struct_type(RNA_Sound)
                                           .label(socket.name().c_str())
                                           .description(socket.description().c_str());
    const auto *default_value = reinterpret_cast<const bNodeSocketValueSound *>(
        socket.socket_data);
    if (default_value->value) {
      prop.default_session_uid(default_value->value->id.session_uid);
    }
    prop.force_geometry_eval();
    prop.overridable_library();
    prop.update(data_block_pointer_update);
    make_common_value_props(srna, socket, r_generated);
  };
  socktype->update_props_on_interface_change__geometry_nodes =
      update_props_on_interface_change__value;
  return socktype;
}

void register_standard_node_socket_types()
{
  /* Draw callbacks are set in `drawnode.cc` to avoid bad-level calls. */

  bke::node_register_socket_type(*make_socket_type_float(PROP_NONE));
  bke::node_register_socket_type(*make_socket_type_float(PROP_UNSIGNED));
  bke::node_register_socket_type(*make_socket_type_float(PROP_PERCENTAGE));
  bke::node_register_socket_type(*make_socket_type_float(PROP_FACTOR));
  bke::node_register_socket_type(*make_socket_type_float(PROP_MASS));
  bke::node_register_socket_type(*make_socket_type_float(PROP_ANGLE));
  bke::node_register_socket_type(*make_socket_type_float(PROP_TIME));
  bke::node_register_socket_type(*make_socket_type_float(PROP_TIME_ABSOLUTE));
  bke::node_register_socket_type(*make_socket_type_float(PROP_DISTANCE));
  bke::node_register_socket_type(*make_socket_type_float(PROP_WAVELENGTH));
  bke::node_register_socket_type(*make_socket_type_float(PROP_COLOR_TEMPERATURE));
  bke::node_register_socket_type(*make_socket_type_float(PROP_FREQUENCY));
  bke::node_register_socket_type(*make_socket_type_float(PROP_PIXEL));
  bke::node_register_socket_type(*make_socket_type_float(PROP_WAVELENGTH_UM));

  bke::node_register_socket_type(*make_socket_type_int(PROP_NONE));
  bke::node_register_socket_type(*make_socket_type_int(PROP_UNSIGNED));
  bke::node_register_socket_type(*make_socket_type_int(PROP_PERCENTAGE));
  bke::node_register_socket_type(*make_socket_type_int(PROP_FACTOR));
  bke::node_register_socket_type(*make_socket_type_int(PROP_PIXEL));

  bke::node_register_socket_type(*make_socket_type_bool());

  bke::node_register_socket_type(*make_socket_type_vector(PROP_NONE, 3));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_FACTOR, 3));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_PERCENTAGE, 3));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_TRANSLATION, 3));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_DIRECTION, 3));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_VELOCITY, 3));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_ACCELERATION, 3));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_EULER, 3));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_XYZ, 3));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_PIXEL, 3));

  bke::node_register_socket_type(*make_socket_type_vector(PROP_NONE, 2));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_FACTOR, 2));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_PERCENTAGE, 2));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_TRANSLATION, 2));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_DIRECTION, 2));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_VELOCITY, 2));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_ACCELERATION, 2));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_EULER, 2));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_XYZ, 2));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_PIXEL, 2));

  bke::node_register_socket_type(*make_socket_type_vector(PROP_NONE, 4));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_FACTOR, 4));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_PERCENTAGE, 4));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_TRANSLATION, 4));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_DIRECTION, 4));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_VELOCITY, 4));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_ACCELERATION, 4));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_EULER, 4));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_XYZ, 4));
  bke::node_register_socket_type(*make_socket_type_vector(PROP_PIXEL, 4));

  bke::node_register_socket_type(*make_socket_type_int_vector(PROP_NONE, 2));
  bke::node_register_socket_type(*make_socket_type_int_vector(PROP_UNSIGNED, 2));
  bke::node_register_socket_type(*make_socket_type_int_vector(PROP_FACTOR, 2));
  bke::node_register_socket_type(*make_socket_type_int_vector(PROP_PERCENTAGE, 2));
  bke::node_register_socket_type(*make_socket_type_int_vector(PROP_PIXEL, 2));

  bke::node_register_socket_type(*make_socket_type_int_vector(PROP_NONE, 3));
  bke::node_register_socket_type(*make_socket_type_int_vector(PROP_UNSIGNED, 3));
  bke::node_register_socket_type(*make_socket_type_int_vector(PROP_FACTOR, 3));
  bke::node_register_socket_type(*make_socket_type_int_vector(PROP_PERCENTAGE, 3));
  bke::node_register_socket_type(*make_socket_type_int_vector(PROP_PIXEL, 3));

  bke::node_register_socket_type(*make_socket_type_rgba());
  bke::node_register_socket_type(*make_socket_type_rotation());
  bke::node_register_socket_type(*make_socket_type_matrix());

  bke::node_register_socket_type(*make_socket_type_string(PROP_NONE));
  bke::node_register_socket_type(*make_socket_type_string(PROP_FILEPATH));

  bke::node_register_socket_type(*make_socket_type_menu());

  bke::node_register_socket_type(*make_standard_socket_type(SOCK_SHADER, PROP_NONE));

  bke::node_register_socket_type(*make_socket_type_geometry());

  bke::node_register_socket_type(*make_socket_type_object());
  bke::node_register_socket_type(*make_socket_type_collection());
  bke::node_register_socket_type(*make_socket_type_texture());
  bke::node_register_socket_type(*make_socket_type_image());
  bke::node_register_socket_type(*make_socket_type_material());
  bke::node_register_socket_type(*make_socket_type_font());
  bke::node_register_socket_type(*make_socket_type_scene());
  bke::node_register_socket_type(*make_socket_type_text());
  bke::node_register_socket_type(*make_socket_type_mask());
  bke::node_register_socket_type(*make_socket_type_sound());

  bke::node_register_socket_type(*make_socket_type_bundle());
  bke::node_register_socket_type(*make_socket_type_closure());

  bke::node_register_socket_type(*make_socket_type_virtual());

  bke::node_register_socket_type(*make_socket_type_dynamic());
}

}  // namespace blender
