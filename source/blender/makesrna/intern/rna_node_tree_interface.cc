/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "DNA_node_tree_interface_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "RNA_types.hh"

#include "rna_internal.hh"

#include "UI_interface_c.hh"

#include "WM_types.hh"

namespace blender {

static const EnumPropertyItem rna_enum_node_tree_interface_item_type_items_data[] = {
    {int(NodeTreeInterfaceItemType::Socket), "SOCKET", 0, "Socket", ""},
    {int(NodeTreeInterfaceItemType::Panel), "PANEL", 0, "Panel", ""}};

const Span<EnumPropertyItem> rna_enum_node_tree_interface_item_type_items =
    rna_enum_node_tree_interface_item_type_items_data;

static const EnumPropertyItem node_tree_interface_socket_in_out_items[] = {
    {NODE_INTERFACE_SOCKET_INPUT, "INPUT", 0, "Input", "Generate a input node socket"},
    {NODE_INTERFACE_SOCKET_OUTPUT, "OUTPUT", 0, "Output", "Generate a output node socket"}};

static const EnumPropertyItem rna_enum_node_socket_structure_type_items_data[] = {
    {int(NodeSocketInterfaceStructureType::Auto),
     "AUTO",
     0,
     "Auto",
     "Automatically detect a good structure type based on how the socket is used"},
    {int(NodeSocketInterfaceStructureType::Dynamic),
     "DYNAMIC",
     0,
     "Dynamic",
     "Socket can work with different kinds of structures"},
    {int(NodeSocketInterfaceStructureType::Field), "FIELD", 0, "Field", "Socket expects a field"},
    {int(NodeSocketInterfaceStructureType::Grid), "GRID", 0, "Grid", "Socket expects a grid"},
    {int(NodeSocketInterfaceStructureType::List), "LIST", 0, "List", "Socket expects a list"},
    {int(NodeSocketInterfaceStructureType::Single),
     "SINGLE",
     0,
     "Single",
     "Socket expects a single value"}};

const Span<EnumPropertyItem> rna_enum_node_socket_structure_type_items =
    rna_enum_node_socket_structure_type_items_data;

static const EnumPropertyItem node_default_input_items[] = {
    {NODE_DEFAULT_INPUT_VALUE, "VALUE", 0, "Default Value", "The node socket's default value"},
    {NODE_DEFAULT_INPUT_INDEX_FIELD, "INDEX", 0, "Index", "The index from the context"},
    {NODE_DEFAULT_INPUT_ID_INDEX_FIELD,
     "ID_OR_INDEX",
     0,
     "ID or Index",
     "The \"id\" attribute if available, otherwise the index"},
    {NODE_DEFAULT_INPUT_NORMAL_FIELD, "NORMAL", 0, "Normal", "The geometry's normal direction"},
    {NODE_DEFAULT_INPUT_POSITION_FIELD,
     "POSITION",
     0,
     "Position",
     "The position from the context"},
    {NODE_DEFAULT_INPUT_INSTANCE_TRANSFORM_FIELD,
     "INSTANCE_TRANSFORM",
     0,
     "Instance Transform",
     "Transformation of each instance from the geometry context"},
    {NODE_DEFAULT_INPUT_HANDLE_LEFT_FIELD,
     "HANDLE_LEFT",
     0,
     "Left Handle",
     "The left Bézier control point handle from the context"},
    {NODE_DEFAULT_INPUT_HANDLE_RIGHT_FIELD,
     "HANDLE_RIGHT",
     0,
     "Right Handle",
     "The right Bézier control point handle from the context"},
    {NODE_DEFAULT_INPUT_SCENE_FRAME,
     "SCENE_FRAME",
     0,
     "Scene Frame",
     "The current frame in the scene"},
    {NODE_DEFAULT_INPUT_UNIFORM_IMAGE_COORDINATES,
     "UNIFORM_IMAGE_COORDINATES",
     0,
     "Uniform Image Coordinates",
     "The uniform image coordinates of the compositing space"},
    {NODE_DEFAULT_INPUT_SELF_OBJECT,
     "SELF_OBJECT",
     0,
     "Self Object",
     "The object that contains the geometry nodes modifier currently being executed"},
    {NODE_DEFAULT_INPUT_GENERATED,
     "GENERATED",
     0,
     "Generated",
     "Generated texture coordinates of the object"},
    {NODE_DEFAULT_INPUT_UV, "UV", 0, "UV", "Texture coordinates from the default UV map"},
    {NODE_DEFAULT_INPUT_TANGENT, "TANGENT", 0, "Tangent", "Tangent direction along the surface"},
    {NODE_DEFAULT_INPUT_AUTO,
     "AUTO",
     0,
     "Auto",
     "Pass no value, the input it ends up in behaves as unlinked"}};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "BLI_string_ref.hh"

#  include "BKE_attribute.hh"
#  include "BKE_main_invariants.hh"
#  include "BKE_node.hh"
#  include "BKE_node_enum.hh"
#  include "BKE_node_runtime.hh"
#  include "BKE_node_tree_interface.hh"
#  include "BKE_node_tree_update.hh"

#  include "BLI_set.hh"

#  include "BLT_translation.hh"

#  include "NOD_node_declaration.hh"
#  include "NOD_rna_define.hh"
#  include "NOD_socket.hh"

#  include "DNA_material_types.h"

#  include "WM_api.hh"

#  include "ED_node.hh"

namespace blender {

/* Internal RNA function declarations, used to invoke registered callbacks. */
extern FunctionRNA *rna_NodeTreeInterfaceSocket_draw_func;
extern FunctionRNA *rna_NodeTreeInterfaceSocket_init_socket_func;
extern FunctionRNA *rna_NodeTreeInterfaceSocket_from_socket_func;

namespace node_interface = bke::node_interface;

static void rna_NodeTreeInterfaceItem_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  if (!ntree) {
    /* This can happen because of the dummy socket in #rna_NodeTreeInterfaceSocket_register. */
    return;
  }
  ntree->tree_interface.tag_item_property_changed();
  BKE_main_ensure_invariants(*bmain, ntree->id);
}

static eNodeTree_Type rna_NodeTreeInterfaceSocket_tree_type(const PointerRNA *ptr)
{
  const bNodeTree *ntree = reinterpret_cast<const bNodeTree *>(ptr->owner_id);
  return ntree ? ntree->type : NTREE_UNDEFINED;
}

/* Restore hide value and default input sync after a socket type change reset the default input. */
static void rna_NodeTreeInterfaceSocket_sync_default_input(const PointerRNA *ptr,
                                                           bNodeTreeInterfaceSocket &socket)
{
  node_interface::socket_set_hide_value(rna_NodeTreeInterfaceSocket_tree_type(ptr),
                                        socket,
                                        socket.flag & NODE_INTERFACE_SOCKET_HIDE_VALUE);
}

static void rna_NodeTreeInterfaceItem_subtype_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  socket->update_socket_type();
  rna_NodeTreeInterfaceSocket_sync_default_input(ptr, *socket);

  rna_NodeTreeInterfaceItem_update(bmain, scene, ptr);
}

static StructRNA *rna_NodeTreeInterfaceItem_refine(PointerRNA *ptr)
{
  bNodeTreeInterfaceItem *item = static_cast<bNodeTreeInterfaceItem *>(ptr->data);

  switch (item->item_type) {
    case NodeTreeInterfaceItemType::Socket: {
      bNodeTreeInterfaceSocket &socket = node_interface::get_item_as<bNodeTreeInterfaceSocket>(
          *item);
      if (socket.socket_type) {
        bke::bNodeSocketType *socket_typeinfo = bke::node_socket_type_find(socket.socket_type);
        if (socket_typeinfo && socket_typeinfo->ext_interface.srna) {
          return socket_typeinfo->ext_interface.srna;
        }
      }
      return RNA_NodeTreeInterfaceSocket;
    }
    case NodeTreeInterfaceItemType::Panel:
      return RNA_NodeTreeInterfacePanel;
    default:
      return RNA_NodeTreeInterfaceItem;
  }
}

static std::optional<std::string> rna_NodeTreeInterfaceItem_path(const PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  const bNodeTreeInterfaceItem *item = static_cast<const bNodeTreeInterfaceItem *>(ptr->data);
  if (!ntree->runtime) {
    return std::nullopt;
  }

  ntree->ensure_interface_cache();
  for (const int index : ntree->interface_items().index_range()) {
    if (ntree->interface_items()[index] == item) {
      return fmt::format("interface.items_tree[{}]", index);
    }
  }
  return std::nullopt;
}

static PointerRNA rna_NodeTreeInterfaceItem_parent_get(PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  const bNodeTreeInterfaceItem *item = static_cast<const bNodeTreeInterfaceItem *>(ptr->data);
  bNodeTreeInterfacePanel *parent = ntree->tree_interface.find_item_parent(*item, true);
  PointerRNA result = RNA_pointer_create_discrete(&ntree->id, RNA_NodeTreeInterfacePanel, parent);
  return result;
}

static int rna_NodeTreeInterfaceItem_position_get(PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  const bNodeTreeInterfaceItem *item = static_cast<const bNodeTreeInterfaceItem *>(ptr->data);
  return ntree->tree_interface.find_item_position(*item);
}

static int rna_NodeTreeInterfaceItem_index_get(PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  const bNodeTreeInterfaceItem *item = static_cast<const bNodeTreeInterfaceItem *>(ptr->data);
  return ntree->tree_interface.find_item_index(*item);
}

static bool rna_NodeTreeInterfaceSocket_unregister(Main *bmain, StructRNA *type)
{
  bke::bNodeSocketType *st = static_cast<bke::bNodeSocketType *>(
      RNA_struct_blender_type_get(type));
  if (!st) {
    return false;
  }
  ui::refresh_for_srna_unregister(bmain, type);
  ui::refresh_for_srna_unregister(bmain, st->ext_interface.srna);
  ui::refresh_for_srna_unregister(bmain, st->ext_socket.srna);

  RNA_struct_free_extension(type, &st->ext_interface);

  RNA_struct_free(&RNA_blender_rna_get(), type);

  /* update while blender is running */
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);
  return true;
}

static void rna_NodeTreeInterfaceSocket_draw_builtin(ID *id,
                                                     bNodeTreeInterfaceSocket *interface_socket,
                                                     bContext *C,
                                                     ui::Layout *layout)
{
  const bke::bNodeSocketType &typeinfo = interface_socket->socket_typeinfo();
  if (typeinfo.interface_draw) {
    typeinfo.interface_draw(id, interface_socket, C, layout);
  }
}

static void rna_NodeTreeInterfaceSocket_draw_custom(ID *id,
                                                    bNodeTreeInterfaceSocket *interface_socket,
                                                    bContext *C,
                                                    ui::Layout *layout)
{
  bke::bNodeSocketType *typeinfo = bke::node_socket_type_find(interface_socket->socket_type);
  if (typeinfo == nullptr) {
    return;
  }

  PointerRNA ptr = RNA_pointer_create_discrete(id, RNA_NodeTreeInterfaceSocket, interface_socket);

  FunctionRNA *func = rna_NodeTreeInterfaceSocket_draw_func;

  ParameterList list;
  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "context", &C);
  RNA_parameter_set_lookup(&list, "layout", &layout);
  typeinfo->ext_interface.call(C, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void rna_NodeTreeInterfaceSocket_init_socket_builtin(
    ID *id,
    bNodeTreeInterfaceSocket *interface_socket,
    bNode *node,
    bNodeSocket *socket,
    const char *data_path)
{
  const bke::bNodeSocketType &typeinfo = interface_socket->socket_typeinfo();
  if (typeinfo.interface_draw) {
    typeinfo.interface_init_socket(id, interface_socket, node, socket, data_path);
  }
}

static void rna_NodeTreeInterfaceSocket_init_socket_custom(
    ID *id,
    const bNodeTreeInterfaceSocket *interface_socket,
    bNode *node,
    bNodeSocket *socket,
    const StringRefNull data_path)
{
  bke::bNodeSocketType *typeinfo = bke::node_socket_type_find(interface_socket->socket_type);
  if (typeinfo == nullptr) {
    return;
  }

  PointerRNA ptr = RNA_pointer_create_discrete(
      id, RNA_NodeTreeInterfaceSocket, const_cast<bNodeTreeInterfaceSocket *>(interface_socket));

  FunctionRNA *func = rna_NodeTreeInterfaceSocket_init_socket_func;

  ParameterList list;
  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "node", &node);
  RNA_parameter_set_lookup(&list, "socket", &socket);
  RNA_parameter_set_lookup(&list, "data_path", &data_path);
  typeinfo->ext_interface.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void rna_NodeTreeInterfaceSocket_from_socket_builtin(
    ID *id, bNodeTreeInterfaceSocket *interface_socket, bNode *node, bNodeSocket *socket)
{
  const bke::bNodeSocketType &typeinfo = interface_socket->socket_typeinfo();
  if (typeinfo.interface_draw) {
    typeinfo.interface_from_socket(id, interface_socket, node, socket);
  }
}

static void rna_NodeTreeInterfaceSocket_from_socket_custom(
    ID *id,
    bNodeTreeInterfaceSocket *interface_socket,
    const bNode *node,
    const bNodeSocket *socket)
{
  bke::bNodeSocketType *typeinfo = bke::node_socket_type_find(interface_socket->socket_type);
  if (typeinfo == nullptr) {
    return;
  }

  PointerRNA ptr = RNA_pointer_create_discrete(id, RNA_NodeTreeInterfaceSocket, interface_socket);

  FunctionRNA *func = rna_NodeTreeInterfaceSocket_from_socket_func;

  ParameterList list;
  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "node", &node);
  RNA_parameter_set_lookup(&list, "socket", &socket);
  typeinfo->ext_interface.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static StructRNA *rna_NodeTreeInterfaceSocket_register(Main *bmain,
                                                       ReportList * /*reports*/,
                                                       void *data,
                                                       const char *identifier,
                                                       StructValidateFunc validate,
                                                       StructCallbackFunc call,
                                                       StructFreeFunc free)
{
  bNodeTreeInterfaceSocket dummy_socket = {};
  /* Set #item_type so that refining the type ends up with RNA_NodeTreeInterfaceSocket. */
  dummy_socket.item.item_type = NodeTreeInterfaceItemType::Socket;

  PointerRNA dummy_socket_ptr = RNA_pointer_create_discrete(
      nullptr, RNA_NodeTreeInterfaceSocket, &dummy_socket);

  /* Validate the python class. */
  bool have_function[3];
  if (validate(&dummy_socket_ptr, data, have_function) != 0) {
    return nullptr;
  }

  /* Check if we have registered this socket type before. */
  bke::bNodeSocketType *st = bke::node_socket_type_find(dummy_socket.socket_type);
  if (st) {
    /* Socket type registered before. */
  }
  else {
    /* Create a new node socket type. */
    st = MEM_new<bke::bNodeSocketType>(__func__);
    st->idname = UString(dummy_socket.socket_type);

    bke::node_register_socket_type(*st);
  }

  st->free_self = [](bke::bNodeSocketType *type) { MEM_delete(type); };

  /* if RNA type is already registered, unregister first */
  if (st->ext_interface.srna) {
    ui::refresh_for_srna_unregister(bmain, st->ext_interface.srna);
    StructRNA *srna = st->ext_interface.srna;
    RNA_struct_free_extension(srna, &st->ext_interface);
    RNA_struct_free(&RNA_blender_rna_get(), srna);
  }
  st->ext_interface.srna = rna::add_struct(
      &RNA_blender_rna_get(), identifier, RNA_NodeTreeInterfaceSocket);
  st->ext_interface.data = data;
  st->ext_interface.call = call;
  st->ext_interface.free = free;
  RNA_struct_blender_type_set(st->ext_interface.srna, st);

  st->interface_draw = (have_function[0]) ? rna_NodeTreeInterfaceSocket_draw_custom : nullptr;
  st->interface_init_socket = (have_function[1]) ? rna_NodeTreeInterfaceSocket_init_socket_custom :
                                                   nullptr;
  st->interface_from_socket = (have_function[2]) ? rna_NodeTreeInterfaceSocket_from_socket_custom :
                                                   nullptr;

  /* Cleanup local dummy type. */
  MEM_SAFE_DELETE(dummy_socket.socket_type);

  /* Update while blender is running */
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);

  return st->ext_interface.srna;
}

static IDProperty **rna_NodeTreeInterfaceSocket_idprops(PointerRNA *ptr)
{
  bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  return &socket->properties;
}

static void rna_NodeTreeInterfaceSocket_identifier_get(PointerRNA *ptr, char *value)
{
  bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  strcpy(value, socket->identifier);
}

static int rna_NodeTreeInterfaceSocket_identifier_length(PointerRNA *ptr)
{
  bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  return strlen(socket->identifier);
}

static int rna_NodeTreeInterfaceSocket_socket_type_get(PointerRNA *ptr)
{
  bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  return rna_node_socket_idname_to_enum(socket->socket_type);
}

static void rna_NodeTreeInterfaceSocket_socket_type_set(PointerRNA *ptr, int value)
{
  bke::bNodeSocketType *typeinfo = rna_node_socket_type_from_enum(value);

  if (typeinfo) {
    bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
    socket->set_socket_type(typeinfo->idname.ref());
    rna_NodeTreeInterfaceSocket_sync_default_input(ptr, *socket);
  }
}

static bool is_socket_type_supported(bke::bNodeTreeType *ntreetype,
                                     bke::bNodeSocketType *socket_type)
{
  /* Check if the node tree supports the socket type. */
  if (ntreetype->valid_socket_type && !ntreetype->valid_socket_type(ntreetype, socket_type)) {
    return false;
  }

  /* Only basic socket types are supported. Custom sockets don't have a base type. */
  if (socket_type->type != SOCK_CUSTOM) {
    bke::bNodeSocketType *base_socket_type = bke::node_socket_type_find_static(socket_type->type,
                                                                               PROP_NONE);
    BLI_assert(base_socket_type != nullptr);
    if (socket_type != base_socket_type) {
      return false;
    }
  }

  return true;
}

static bke::bNodeSocketType *find_supported_socket_type(bke::bNodeTreeType *ntree_type)
{
  for (bke::bNodeSocketType *socket_type : bke::node_socket_types_get()) {
    if (is_socket_type_supported(ntree_type, socket_type)) {
      return socket_type;
    }
  }
  return nullptr;
}

static bool rna_NodeTreeInterfaceSocket_socket_type_poll(void *userdata,
                                                         bke::bNodeSocketType *socket_type)
{
  bke::bNodeTreeType *ntreetype = static_cast<bke::bNodeTreeType *>(userdata);
  return is_socket_type_supported(ntreetype, socket_type);
}

static Span<EnumPropertyItem> rna_NodeTreeInterfaceSocket_socket_type_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);

  if (!ntree) {
    return rna_enum_dummy_NULL_items;
  }

  return rna_node_socket_type_itemf(
      ntree->typeinfo, rna_NodeTreeInterfaceSocket_socket_type_poll, r_items);
}

static void rna_NodeTreeInterfaceSocket_hide_value_set(PointerRNA *ptr, const bool value)
{
  bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  node_interface::socket_set_hide_value(
      rna_NodeTreeInterfaceSocket_tree_type(ptr), *socket, value);
}

static void rna_NodeTreeInterfaceSocket_default_input_set(PointerRNA *ptr, const int value)
{
  bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  node_interface::socket_set_default_input(
      rna_NodeTreeInterfaceSocket_tree_type(ptr), *socket, NodeDefaultInputType(value));
}

static void rna_NodeTreeInterfaceSocket_is_panel_toggle_set(PointerRNA *ptr, bool value)
{
  bNodeTree &ntree = *blender::id_cast<bNodeTree *>(ptr->owner_id);
  bNodeTreeInterfaceSocket &io_socket = *static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  const bke::bNodeSocketType *base_typeinfo = bke::node_socket_type_find(io_socket.socket_type);
  BLI_assert(base_typeinfo);
  bNodeTreeInterfacePanel *parent = ntree.tree_interface.find_item_parent(io_socket.item);

  /* Skip if called for a root socket. */
  if (!parent) {
    return;
  }

  if (value) {
    if (base_typeinfo->type != SOCK_BOOLEAN) {
      return;
    }
    if (io_socket.flag & NODE_INTERFACE_SOCKET_PANEL_TOGGLE) {
      return;
    }

    io_socket.flag |= NODE_INTERFACE_SOCKET_PANEL_TOGGLE;
    /* Panel toggle item must always be at the first position. */
    parent->move_item(io_socket.item, 0);
    ntree.tree_interface.tag_items_changed();
  }
  else {
    BLI_assert(base_typeinfo->type == SOCK_BOOLEAN);
    if (!(io_socket.flag & NODE_INTERFACE_SOCKET_PANEL_TOGGLE)) {
      return;
    }

    io_socket.flag &= ~NODE_INTERFACE_SOCKET_PANEL_TOGGLE;
    /* Panel toggles are always the first socket. Unsetting the flag may require reordering of
     * sockets (inputs after outputs). Reinserting the item makes sure the position is valid. */
    parent->move_item(io_socket.item, parent->item_position(io_socket.item));
    ntree.tree_interface.tag_items_changed();
  }
}

/**
 * Also control the structure type when setting the "Is Single" status. To be removed when the
 * structure type feature is moved out of experimental.
 */
static void rna_NodeTreeInterfaceSocket_force_non_field_set(PointerRNA *ptr, const bool value)
{
  bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  SET_FLAG_FROM_TEST(socket->flag, value, NODE_INTERFACE_SOCKET_SINGLE_VALUE_ONLY_LEGACY);
  socket->structure_type = value ? NodeSocketInterfaceStructureType::Single :
                                   NodeSocketInterfaceStructureType::Auto;
}

static void rna_NodeTreeInterfaceSocket_structure_type_set(PointerRNA *ptr, int value)
{
  bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  const eNodeSocketDatatype socket_type = socket->socket_typeinfo().type;
  const bool supports_fields = nodes::socket_type_supports_fields(socket_type);
  const bool supports_grids = nodes::socket_type_supports_grids(socket_type);

  bool is_supported = false;
  switch (NodeSocketInterfaceStructureType(value)) {
    case NodeSocketInterfaceStructureType::Auto:
    case NodeSocketInterfaceStructureType::Single:
    case NodeSocketInterfaceStructureType::List:
      is_supported = true;
      break;
    case NodeSocketInterfaceStructureType::Field:
      is_supported = supports_fields;
      break;
    case NodeSocketInterfaceStructureType::Grid:
      is_supported = supports_grids;
      break;
    case NodeSocketInterfaceStructureType::Dynamic:
      is_supported = supports_fields || supports_grids;
      break;
  }

  if (is_supported) {
    socket->structure_type = NodeSocketInterfaceStructureType(value);
  }
}

Span<EnumPropertyItem> rna_NodeSocket_structure_type_item_filter(
    const bNodeTree *ntree,
    const eNodeSocketDatatype socket_type,
    Vector<EnumPropertyItem> &r_items)
{
  if (!ntree) {
    return rna_enum_dummy_NULL_items;
  }
  const bool is_geometry_nodes = ntree->type == NTREE_GEOMETRY;

  const bool supports_fields = is_geometry_nodes &&
                               nodes::socket_type_supports_fields(socket_type);
  const bool supports_grids = is_geometry_nodes && nodes::socket_type_supports_grids(socket_type);
  const bool supports_lists = is_geometry_nodes;

  for (const EnumPropertyItem &item : rna_enum_node_socket_structure_type_items) {
    switch (NodeSocketInterfaceStructureType(item.value)) {
      case NodeSocketInterfaceStructureType::Single:
      case NodeSocketInterfaceStructureType::Auto: {
        r_items.append(item);
        break;
      }
      case NodeSocketInterfaceStructureType::Dynamic: {
        if (supports_fields || supports_grids) {
          r_items.append(item);
        }
        break;
      }
      case NodeSocketInterfaceStructureType::Field: {
        if (supports_fields) {
          r_items.append(item);
        }
        break;
      }
      case NodeSocketInterfaceStructureType::Grid: {
        if (supports_grids) {
          r_items.append(item);
        }
        break;
      }
      case NodeSocketInterfaceStructureType::List: {
        if (supports_lists) {
          r_items.append(item);
        }
        break;
      }
    }
  }
  return r_items;
}

static Span<EnumPropertyItem> rna_NodeTreeInterfaceSocket_structure_type_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  const bNodeTree *ntree = reinterpret_cast<const bNodeTree *>(ptr->owner_id);
  const bNodeTreeInterfaceSocket *socket = static_cast<const bNodeTreeInterfaceSocket *>(
      ptr->data);
  const eNodeSocketDatatype socket_type = socket->socket_typeinfo().type;
  return rna_NodeSocket_structure_type_item_filter(ntree, socket_type, r_items);
}

static Span<EnumPropertyItem> rna_NodeTreeInterfaceSocket_default_input_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  const bNodeTree *ntree = reinterpret_cast<const bNodeTree *>(ptr->owner_id);
  const bNodeTreeInterfaceSocket *socket = static_cast<const bNodeTreeInterfaceSocket *>(
      ptr->data);
  if (!ntree) {
    return rna_enum_dummy_NULL_items;
  }
  const bke::bNodeSocketType &stype = socket->socket_typeinfo();

  for (const EnumPropertyItem &item : node_default_input_items) {
    const NodeDefaultInputType type = NodeDefaultInputType(item.value);
    if (!nodes::socket_type_supports_default_input_type(stype, type)) {
      continue;
    }

    if (!nodes::node_tree_type_supports_default_input_type(ntree->type, type)) {
      continue;
    }

    r_items.append(item);
  }

  return r_items;
}

static Span<EnumPropertyItem> rna_NodeTreeInterfaceSocket_attribute_domain_itemf(
    bContext * /*C*/,
    PointerRNA * /*ptr*/,
    PropertyRNA * /*prop*/,
    Vector<EnumPropertyItem> &r_items)
{
  for (const EnumPropertyItem &item : rna_enum_attribute_domain_items) {
    r_items.append(item);
  }

  return r_items;
}

static void rna_NodeTreeInterfaceItems_active_index_set(PointerRNA *ptr, int value)
{
  bNodeTreeInterface *interface = static_cast<bNodeTreeInterface *>(ptr->data);

  if (bNodeTreeInterfaceItem *original_active = interface->active_item()) {
    original_active->set_selected(false);
  }

  interface->active_index = value;
  if (bNodeTreeInterfaceItem *new_active = interface->active_item()) {
    new_active->set_selected(true);
  }
}

static PointerRNA rna_NodeTreeInterfaceItems_active_get(PointerRNA *ptr)
{
  bNodeTreeInterface *interface = static_cast<bNodeTreeInterface *>(ptr->data);
  PointerRNA ptr_result = RNA_pointer_create_discrete(
      ptr->owner_id, RNA_NodeTreeInterfaceItem, interface->active_item());
  return ptr_result;
}

static void rna_NodeTreeInterfaceItems_active_set(PointerRNA *ptr,
                                                  PointerRNA value,
                                                  ReportList * /*reports*/)
{
  bNodeTreeInterface *interface = static_cast<bNodeTreeInterface *>(ptr->data);
  bNodeTreeInterfaceItem *item = static_cast<bNodeTreeInterfaceItem *>(value.data);
  interface->active_item_set(item);
}

static bNodeTreeInterfaceSocket *rna_NodeTreeInterfaceItems_new_socket(
    ID *id,
    bNodeTreeInterface *interface,
    Main *bmain,
    ReportList *reports,
    const char *name,
    const char *description,
    int in_out,
    int socket_type_enum,
    bNodeTreeInterfacePanel *parent)
{
  if (parent != nullptr && !interface->find_item(parent->item)) {
    BKE_report(reports, RPT_ERROR_INVALID_INPUT, "Parent is not part of the interface");
    return nullptr;
  }
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  bke::bNodeSocketType *typeinfo = rna_node_socket_type_from_enum(socket_type_enum);
  if (typeinfo == nullptr) {
    BKE_report(reports, RPT_ERROR_INVALID_INPUT, "Unknown socket type");
    return nullptr;
  }

  /* If data type is unsupported try to find a valid type. */
  if (!is_socket_type_supported(ntree->typeinfo, typeinfo)) {
    typeinfo = find_supported_socket_type(ntree->typeinfo);
    if (typeinfo == nullptr) {
      BKE_report(reports, RPT_ERROR, "Could not find supported socket type");
      return nullptr;
    }
  }
  const StringRef socket_type = typeinfo->idname.ref();
  NodeTreeInterfaceSocketFlag flag = NodeTreeInterfaceSocketFlag(in_out);
  bNodeTreeInterfaceSocket *socket = interface->add_socket(
      name, description, socket_type, flag, parent);

  if (socket == nullptr) {
    BKE_report(reports, RPT_ERROR, "Unable to create socket");
  }
  else {
    BKE_main_ensure_invariants(*bmain, ntree->id);
    WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
  }

  return socket;
}

static bNodeTreeInterfacePanel *rna_NodeTreeInterfaceItems_new_panel(ID *id,
                                                                     bNodeTreeInterface *interface,
                                                                     Main *bmain,
                                                                     ReportList *reports,
                                                                     const char *name,
                                                                     const char *description,
                                                                     bool default_closed)
{
  NodeTreeInterfacePanelFlag flag = NodeTreeInterfacePanelFlag(0);
  SET_FLAG_FROM_TEST(flag, default_closed, NODE_INTERFACE_PANEL_DEFAULT_CLOSED);

  bNodeTreeInterfacePanel *panel = interface->add_panel(
      name ? name : "", description ? description : "", flag, nullptr);

  if (panel == nullptr) {
    BKE_report(reports, RPT_ERROR, "Unable to create panel");
  }
  else {
    bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
    BKE_main_ensure_invariants(*bmain, ntree->id);
    WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
  }

  return panel;
}

static bNodeTreeInterfaceItem *rna_NodeTreeInterfaceItems_copy_to_parent(
    ID *id,
    bNodeTreeInterface *interface,
    Main *bmain,
    ReportList *reports,
    bNodeTreeInterfaceItem *item,
    bNodeTreeInterfacePanel *parent)
{
  if (parent != nullptr) {
    if (!interface->find_item(parent->item)) {
      BKE_report(reports, RPT_ERROR_INVALID_INPUT, "Parent is not part of the interface");
      return nullptr;
    }
  }

  const bNodeTree &interface_node_tree = *blender::id_cast<bNodeTree *>(id);
  if (bNodeTreeInterfaceSocket *socket = node_interface::get_item_as<bNodeTreeInterfaceSocket>(
          item))
  {
    blender::bke::bNodeTreeType *ntreetype = interface_node_tree.typeinfo;
    /* Check if the node tree supports the socket type. */
    if (ntreetype->valid_socket_type &&
        !ntreetype->valid_socket_type(ntreetype, &socket->socket_typeinfo()))
    {
      BKE_report(reports,
                 RPT_ERROR_INVALID_INPUT,
                 "Item to be copied to this interface is of an unsupported socket type");
      return nullptr;
    }
  }

  if (parent == nullptr) {
    parent = &interface->root_panel;
  }
  const int index = parent->items().as_span().first_index_try(item);
  bNodeTreeInterfaceItem *item_copy = nullptr;
  if (index == -1) {
    item_copy = interface->insert_item_copy(*item, parent, parent->items_num);
  }
  else if (parent->items().index_range().contains(index)) {
    item_copy = interface->insert_item_copy(*item, parent, index + 1);
  }

  if (item_copy == nullptr) {
    BKE_report(reports, RPT_ERROR, "Unable to copy item");
  }
  else {
    bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
    BKE_main_ensure_invariants(*bmain, ntree->id);
    WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
  }

  return item_copy;
}

static bNodeTreeInterfaceItem *rna_NodeTreeInterfaceItems_copy(ID *id,
                                                               bNodeTreeInterface *interface,
                                                               Main *bmain,
                                                               ReportList *reports,
                                                               bNodeTreeInterfaceItem *item)
{
  if (item == &interface->root_panel.item) {
    BKE_report(reports, RPT_ERROR_INVALID_INPUT, "Root panel can not be copied.");
    return nullptr;
  }

  /* Copy to same parent as the item. */
  bNodeTreeInterfacePanel *parent = interface->find_item_parent(*item);
  return rna_NodeTreeInterfaceItems_copy_to_parent(id, interface, bmain, reports, item, parent);
}

static void rna_NodeTreeInterfaceItems_remove(ID *id,
                                              bNodeTreeInterface *interface,
                                              Main *bmain,
                                              ReportList *reports,
                                              bNodeTreeInterfaceItem *item,
                                              bool move_content_to_parent)
{
  if (item == &interface->root_panel.item) {
    BKE_report(reports, RPT_ERROR_INVALID_INPUT, "Root panel can not be removed.");
    return;
  }

  interface->remove_item(*item, move_content_to_parent);

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
}

static void rna_NodeTreeInterfaceItems_clear(ID *id, bNodeTreeInterface *interface, Main *bmain)
{
  interface->clear_items();

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
}

static void rna_NodeTreeInterfaceItems_move(ID *id,
                                            bNodeTreeInterface *interface,
                                            Main *bmain,
                                            ReportList *reports,
                                            bNodeTreeInterfaceItem *item,
                                            int to_position)
{
  if (item == &interface->root_panel.item) {
    BKE_report(reports, RPT_ERROR_INVALID_INPUT, "Root panel can not be moved.");
    return;
  }

  interface->move_item(*item, to_position);

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
}

static void rna_NodeTreeInterfaceItems_move_to_parent(ID *id,
                                                      bNodeTreeInterface *interface,
                                                      Main *bmain,
                                                      ReportList *reports,
                                                      bNodeTreeInterfaceItem *item,
                                                      bNodeTreeInterfacePanel *parent,
                                                      int to_position)
{
  if (item == &interface->root_panel.item) {
    BKE_report(reports, RPT_ERROR_INVALID_INPUT, "Root panel can not be moved.");
    return;
  }

  interface->move_item_to_parent(*item, parent, to_position);

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(id);
  BKE_main_ensure_invariants(*bmain, ntree->id);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ntree);
}

/* ******** Node Socket Subtypes ******** */

static Span<EnumPropertyItem> rna_subtype_filter_itemf(const Set<int> &subtypes,
                                                       Vector<EnumPropertyItem> &r_items)
{
  for (const EnumPropertyItem &item : rna_enum_property_subtype_items) {
    if (subtypes.contains(item.value)) {
      r_items.append(item);
    }
  }

  return r_items;
}

static Span<EnumPropertyItem> rna_NodeTreeInterfaceSocketFloat_subtype_itemf(
    bContext * /*C*/,
    PointerRNA * /*ptr*/,
    PropertyRNA * /*prop*/,
    Vector<EnumPropertyItem> &r_items)
{
  return rna_subtype_filter_itemf({PROP_PERCENTAGE,
                                   PROP_FACTOR,
                                   PROP_MASS,
                                   PROP_ANGLE,
                                   PROP_TIME,
                                   PROP_TIME_ABSOLUTE,
                                   PROP_DISTANCE,
                                   PROP_WAVELENGTH,
                                   PROP_COLOR_TEMPERATURE,
                                   PROP_FREQUENCY,
                                   PROP_PIXEL,
                                   PROP_WAVELENGTH_UM,
                                   PROP_NONE},
                                  r_items);
}

void rna_NodeTreeInterfaceSocketFloat_default_value_range(
    PointerRNA *ptr, float *min, float *max, float *softmin, float *softmax)
{
  bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  bNodeSocketValueFloat *dval = static_cast<bNodeSocketValueFloat *>(socket->socket_data);
  bke::bNodeSocketType *socket_typeinfo = bke::node_socket_type_find(socket->socket_type);
  int subtype = socket_typeinfo ? socket_typeinfo->subtype : PROP_NONE;

  if (dval->max < dval->min) {
    dval->max = dval->min;
  }

  *min = (subtype == PROP_UNSIGNED ? 0.0f : -FLT_MAX);
  *max = FLT_MAX;
  *softmin = dval->min;
  *softmax = dval->max;
}

void rna_NodeTreeInterfaceSocketFloat_default_value_precision(PointerRNA *ptr,
                                                              float *step,
                                                              float *precision)
{
  bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  bNodeSocketValueFloat *dval = static_cast<bNodeSocketValueFloat *>(socket->socket_data);
  *step = dval->step / UI_PRECISION_FLOAT_SCALE;
  *precision = dval->precision;
}

static Span<EnumPropertyItem> rna_NodeTreeInterfaceSocketInt_subtype_itemf(
    bContext * /*C*/,
    PointerRNA * /*ptr*/,
    PropertyRNA * /*prop*/,
    Vector<EnumPropertyItem> &r_items)
{
  return rna_subtype_filter_itemf({PROP_PERCENTAGE, PROP_FACTOR, PROP_PIXEL, PROP_NONE}, r_items);
}

void rna_NodeTreeInterfaceSocketInt_default_value_range(
    PointerRNA *ptr, int *min, int *max, int *softmin, int *softmax)
{
  bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  bNodeSocketValueInt *dval = static_cast<bNodeSocketValueInt *>(socket->socket_data);
  bke::bNodeSocketType *socket_typeinfo = bke::node_socket_type_find(socket->socket_type);
  int subtype = socket_typeinfo ? socket_typeinfo->subtype : PROP_NONE;

  if (dval->max < dval->min) {
    dval->max = dval->min;
  }

  *min = (subtype == PROP_UNSIGNED ? 0 : INT_MIN);
  *max = INT_MAX;
  *softmin = dval->min;
  *softmax = dval->max;
}

static Span<EnumPropertyItem> rna_NodeTreeInterfaceSocketVector_subtype_itemf(
    bContext * /*C*/,
    PointerRNA * /*ptr*/,
    PropertyRNA * /*prop*/,
    Vector<EnumPropertyItem> &r_items)
{
  return rna_subtype_filter_itemf({PROP_FACTOR,
                                   PROP_PERCENTAGE,
                                   PROP_TRANSLATION,
                                   PROP_DIRECTION,
                                   PROP_VELOCITY,
                                   PROP_ACCELERATION,
                                   PROP_EULER,
                                   PROP_XYZ,
                                   PROP_PIXEL,
                                   PROP_NONE},
                                  r_items);
}

static Span<EnumPropertyItem> rna_NodeTreeInterfaceSocketIntVector_subtype_itemf(
    bContext * /*C*/,
    PointerRNA * /*ptr*/,
    PropertyRNA * /*prop*/,
    Vector<EnumPropertyItem> &r_items)
{
  return rna_subtype_filter_itemf(
      {PROP_UNSIGNED, PROP_FACTOR, PROP_PERCENTAGE, PROP_PIXEL, PROP_NONE}, r_items);
}

void rna_NodeTreeInterfaceSocketVector_default_value_range(
    PointerRNA *ptr, float *min, float *max, float *softmin, float *softmax)
{
  bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  bNodeSocketValueVector *dval = static_cast<bNodeSocketValueVector *>(socket->socket_data);

  if (dval->max < dval->min) {
    dval->max = dval->min;
  }

  *min = -FLT_MAX;
  *max = FLT_MAX;
  *softmin = dval->min;
  *softmax = dval->max;
}

void rna_NodeTreeInterfaceSocketIntVector_default_value_range(
    PointerRNA *ptr, int *min, int *max, int *softmin, int *softmax)
{
  bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  bNodeSocketValueIntVector *dval = static_cast<bNodeSocketValueIntVector *>(socket->socket_data);
  bke::bNodeSocketType *socket_typeinfo = bke::node_socket_type_find(socket->socket_type);
  int subtype = socket_typeinfo ? socket_typeinfo->subtype : PROP_NONE;

  if (dval->max < dval->min) {
    dval->max = dval->min;
  }

  *min = (subtype == PROP_UNSIGNED ? 0 : INT_MIN);
  *max = INT_MAX;
  *softmin = dval->min;
  *softmax = dval->max;
}

static Span<EnumPropertyItem> rna_NodeTreeInterfaceSocketString_subtype_itemf(
    bContext * /*C*/,
    PointerRNA * /*ptr*/,
    PropertyRNA * /*prop*/,
    Vector<EnumPropertyItem> &r_items)
{
  return rna_subtype_filter_itemf({PROP_FILEPATH, PROP_NONE}, r_items);
}

static bool rna_NodeTreeInterfaceSocketMaterial_default_value_poll(PointerRNA * /*ptr*/,
                                                                   PointerRNA value)
{
  /* Do not show grease pencil materials for now. */
  Material *ma = static_cast<Material *>(value.data);
  return ma->gp_style == nullptr;
}

static void rna_NodeTreeInterface_items_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  if (!ntree->runtime) {
    return;
  }

  ntree->ensure_interface_cache();
  rna_iterator_array_begin(iter,
                           ptr,
                           const_cast<bNodeTreeInterfaceItem **>(ntree->interface_items().data()),
                           sizeof(bNodeTreeInterfaceItem *),
                           ntree->interface_items().size(),
                           false,
                           nullptr);
}

static int rna_NodeTreeInterface_items_length(PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  if (!ntree->runtime) {
    return 0;
  }

  ntree->ensure_interface_cache();
  return ntree->interface_items().size();
}

static bool rna_NodeTreeInterface_items_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  if (!ntree->runtime) {
    return false;
  }

  ntree->ensure_interface_cache();
  if (!ntree->interface_items().index_range().contains(index)) {
    return false;
  }

  rna_pointer_create_with_ancestors(
      *ptr, RNA_NodeTreeInterfaceItem, ntree->interface_items()[index], *r_ptr);
  return true;
}

static bool rna_NodeTreeInterface_items_lookup_string(PointerRNA *ptr,
                                                      const char *key,
                                                      PointerRNA *r_ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  if (!ntree->runtime) {
    return false;
  }

  ntree->ensure_interface_cache();
  for (bNodeTreeInterfaceItem *item : ntree->interface_items()) {
    switch (item->item_type) {
      case NodeTreeInterfaceItemType::Socket: {
        bNodeTreeInterfaceSocket *socket = reinterpret_cast<bNodeTreeInterfaceSocket *>(item);
        if (STREQ(socket->identifier, key)) {
          rna_pointer_create_with_ancestors(*ptr, RNA_NodeTreeInterfaceSocket, socket, *r_ptr);
          return true;
        }
        break;
      }
      default:
        break;
    }
  }
  for (bNodeTreeInterfaceItem *item : ntree->interface_items()) {
    switch (item->item_type) {
      case NodeTreeInterfaceItemType::Socket: {
        bNodeTreeInterfaceSocket *socket = reinterpret_cast<bNodeTreeInterfaceSocket *>(item);
        if (STREQ(socket->name_, key)) {
          rna_pointer_create_with_ancestors(*ptr, RNA_NodeTreeInterfaceSocket, socket, *r_ptr);
          return true;
        }
        break;
      }
      case NodeTreeInterfaceItemType::Panel: {
        bNodeTreeInterfacePanel *panel = reinterpret_cast<bNodeTreeInterfacePanel *>(item);
        if (STREQ(panel->name_, key)) {
          rna_pointer_create_with_ancestors(*ptr, RNA_NodeTreeInterfacePanel, panel, *r_ptr);
          return true;
        }
        break;
      }
    }
  }
  return false;
}

static PointerRNA rna_NodeTreeInterface_root_panel_get(PointerRNA *ptr)
{
  bNodeTree *ntree = id_cast<bNodeTree *>(ptr->owner_id);
  bNodeTreeInterface *interface = static_cast<bNodeTreeInterface *>(ptr->data);
  PointerRNA result = RNA_pointer_create_discrete(
      &ntree->id, RNA_NodeTreeInterfacePanel, &interface->root_panel);
  return result;
}

Span<EnumPropertyItem> RNA_node_tree_interface_socket_menu_itemf(bContext * /*C*/,
                                                                 PointerRNA *ptr,
                                                                 PropertyRNA * /*prop*/,
                                                                 Vector<EnumPropertyItem> &r_items)
{
  const bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  if (!socket) {
    return rna_enum_dummy_NULL_items;
  }
  const bNodeSocketValueMenu *data = static_cast<bNodeSocketValueMenu *>(socket->socket_data);
  if (!data->enum_items) {
    return rna_enum_dummy_NULL_items;
  }
  return RNA_node_enum_definition_itemf(*data->enum_items, r_items);
}

int RNA_node_tree_interface_socket_menu_default(PointerRNA *ptr, PropertyRNA * /*prop*/)
{
  const bNodeTreeInterfaceSocket *socket = static_cast<bNodeTreeInterfaceSocket *>(ptr->data);
  if (!socket) {
    return 0;
  }
  const bNodeSocketValueMenu *data = static_cast<bNodeSocketValueMenu *>(socket->socket_data);
  if (!data->enum_items || data->enum_items->items.is_empty()) {
    return 0;
  }
  return data->enum_items->items.first().identifier;
}

}  // namespace blender

#else

namespace blender {

static void rna_def_node_interface_item(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeTreeInterfaceItem");
  srna.label("Node Tree Interface Item")
      .description("Item in a node tree interface")
      .sdna("bNodeTreeInterfaceItem")
      .refine_func("rna_NodeTreeInterfaceItem_refine")
      .path_func("rna_NodeTreeInterfaceItem_path");

  srna.add_enum("item_type")
      .sdna("item_type")
      .items(rna_enum_node_tree_interface_item_type_items)
      .editable(false)
      .label("Item Type")
      .description("Type of interface item");

  srna.add_pointer("parent")
      .struct_type("NodeTreeInterfacePanel")
      .funcs("rna_NodeTreeInterfaceItem_parent_get")
      .editable(false)
      .override_no_comparison()
      .label("Parent")
      .description("Panel that contains the item");

  srna.add_int("position")
      .funcs("rna_NodeTreeInterfaceItem_position_get")
      .range(-1, INT_MAX)
      .editable(false)
      .label("Position")
      .description("Position of the item in its parent panel");

  srna.add_int("index")
      .funcs("rna_NodeTreeInterfaceItem_index_get")
      .range(-1, INT_MAX)
      .editable(false)
      .label("Index")
      .description("Global index of the item among all items in the interface");
}

static void rna_def_node_interface_socket(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(
      brna, "NodeTreeInterfaceSocket", "NodeTreeInterfaceItem");
  srna.label("Node Tree Interface Socket")
      .description("Declaration of a node socket")
      .sdna("bNodeTreeInterfaceSocket")
      .register_funcs("rna_NodeTreeInterfaceSocket_register",
                      "rna_NodeTreeInterfaceSocket_unregister",
                      nullptr)
      .system_idprops_func("rna_NodeTreeInterfaceSocket_idprops");

  srna.add_string("name")
      .sdna("name_")
      .label("Name")
      .description("Socket name")
      .name_property()
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_string("identifier")
      .funcs("rna_NodeTreeInterfaceSocket_identifier_get",
             "rna_NodeTreeInterfaceSocket_identifier_length")
      .editable(false)
      .label("Identifier")
      .description("Unique identifier for mapping sockets");

  srna.add_string("description")
      .sdna("description_")
      .label("Description")
      .description("Socket description")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_enum("socket_type")
      .items(rna_enum_dummy_DEFAULT_items)
      .funcs("rna_NodeTreeInterfaceSocket_socket_type_get",
             "rna_NodeTreeInterfaceSocket_socket_type_set",
             "rna_NodeTreeInterfaceSocket_socket_type_itemf")
      .animatable(false)
      .label("Socket Type")
      .description("Type of the socket generated by this interface item")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_enum("in_out")
      .sdna_bitflag("flag")
      .items(node_tree_interface_socket_in_out_items)
      .editable(false)
      .label("Input/Output Type")
      .description("Input or output socket type");

  srna.add_bool("hide_value")
      .sdna("flag", NODE_INTERFACE_SOCKET_HIDE_VALUE)
      .funcs(nullptr, "rna_NodeTreeInterfaceSocket_hide_value_set")
      .animatable(false)
      .label("Hide Value")
      .description("Hide the socket input value even when the socket is not connected")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_bool("hide_in_modifier")
      .sdna("flag", NODE_INTERFACE_SOCKET_HIDE_IN_MODIFIER)
      .animatable(false)
      .label("Hide in Modifier")
      .description("Don't show the input value in the geometry nodes modifier interface")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_bool("force_non_field")
      .sdna("flag", NODE_INTERFACE_SOCKET_SINGLE_VALUE_ONLY_LEGACY)
      .funcs(nullptr, "rna_NodeTreeInterfaceSocket_force_non_field_set")
      .animatable(false)
      .label("Single Value")
      .description(
          "Only allow single value inputs rather than field.\nDeprecated. Will be remove in 5.0.")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_bool("is_inspect_output")
      .sdna("flag", NODE_INTERFACE_SOCKET_INSPECT)
      .animatable(false)
      .label("Is Inspect Output")
      .description("Take link out of node group to connect to root tree output node")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_bool("is_panel_toggle")
      .sdna("flag", NODE_INTERFACE_SOCKET_PANEL_TOGGLE)
      .funcs(nullptr, "rna_NodeTreeInterfaceSocket_is_panel_toggle_set")
      .animatable(false)
      .label("Is Panel Toggle")
      .description("This socket is meant to be used as the toggle in its panel header")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_bool("layer_selection_field")
      .sdna("flag", NODE_INTERFACE_SOCKET_LAYER_SELECTION)
      .animatable(false)
      .label("Layer Selection")
      .description("Take Grease Pencil Layer or Layer Group as selection field")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_bool("menu_expanded")
      .sdna("flag", NODE_INTERFACE_SOCKET_MENU_EXPANDED)
      .animatable(false)
      .label("Menu Expanded")
      .description("Draw the menu socket as an expanded drop-down menu")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_bool("always_expanded")
      .sdna("flag", NODE_INTERFACE_SOCKET_ALWAYS_EXPANDED)
      .animatable(false)
      .label("Always Expanded")
      .description(
          "Always show the full editor for the input value instead of a collapsed preview")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_bool("optional_label")
      .sdna("flag", NODE_INTERFACE_SOCKET_OPTIONAL_LABEL)
      .animatable(false)
      .label("Optional Label")
      .description(
          "Indicate that the label of this socket is not necessary to understand its meaning. "
          "This "
          "may result in the label being skipped in some cases")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_bool("select")
      .sdna("flag", NODE_INTERFACE_SOCKET_SELECT)
      .animatable(false)
      .label("Select")
      .description("Socket is selected in the interface")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_enum("attribute_domain")
      .items(rna_enum_attribute_domain_items)
      .funcs(nullptr, nullptr, "rna_NodeTreeInterfaceSocket_attribute_domain_itemf")
      .label("Attribute Domain")
      .description(
          "Attribute domain used by the geometry nodes modifier to create an attribute output")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_string("default_attribute_name")
      .sdna("default_attribute_name")
      .label("Default Attribute")
      .description(
          "The attribute name used by default when the node group is used by a "
          "geometry nodes modifier")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_enum("structure_type")
      .items(rna_enum_node_socket_structure_type_items)
      .label("Structure Type")
      .description("What kind of higher order types are expected to flow through this socket")
      .funcs(nullptr,
             "rna_NodeTreeInterfaceSocket_structure_type_set",
             "rna_NodeTreeInterfaceSocket_structure_type_itemf")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_enum("default_input")
      .items(node_default_input_items)
      .label("Default Input")
      .description("Input to use when the socket is unconnected")
      .funcs(nullptr,
             "rna_NodeTreeInterfaceSocket_default_input_set",
             "rna_NodeTreeInterfaceSocket_default_input_itemf")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  /* Registered properties and functions for custom socket types. */
  srna.add_string("bl_socket_idname")
      .sdna("socket_type")
      .registerable()
      .label("Socket Type Name")
      .description("Name of the socket type")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  rna::FunctionBuilder func = srna.add_function("draw");
  func.registerable_optional().description("Draw properties of the socket interface");
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_pointer("layout")
      .struct_type("UILayout")
      .label("Layout")
      .description("Layout in the UI")
      .never_null()
      .required();

  func = srna.add_function("init_socket");
  func.description("Initialize a node socket instance").registerable_optional().allow_write();
  func.add_pointer("node")
      .struct_type("Node")
      .label("Node")
      .description("Node of the socket to initialize")
      .never_null()
      .required();
  func.add_pointer("socket")
      .struct_type("NodeSocket")
      .label("Socket")
      .description("Socket to initialize")
      .never_null()
      .required();
  func.add_string("data_path")
      .label("Data Path")
      .description("Path to specialized socket data")
      .required();

  func = srna.add_function("from_socket");
  func.description("Setup template parameters from an existing socket")
      .registerable_optional()
      .allow_write();
  func.add_pointer("node")
      .struct_type("Node")
      .label("Node")
      .description("Node of the original socket")
      .never_null()
      .required();
  func.add_pointer("socket")
      .struct_type("NodeSocket")
      .label("Socket")
      .description("Original socket")
      .never_null()
      .required();
}

static void rna_def_node_interface_panel(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(
      brna, "NodeTreeInterfacePanel", "NodeTreeInterfaceItem");
  srna.label("Node Tree Interface Item")
      .description("Declaration of a node panel")
      .sdna("bNodeTreeInterfacePanel");

  srna.add_string("name")
      .sdna("name_")
      .label("Name")
      .description("Panel name")
      .name_property()
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_string("description")
      .sdna("description_")
      .label("Description")
      .description("Panel description")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_bool("default_closed")
      .sdna("flag", NODE_INTERFACE_PANEL_DEFAULT_CLOSED)
      .animatable(false)
      .label("Default Closed")
      .description("Panel is closed by default on new nodes")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_bool("select")
      .sdna("flag", NODE_INTERFACE_PANEL_SELECT)
      .animatable(false)
      .label("Select")
      .description("Panel is selected in the interface")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_collection("interface_items")
      .sdna("items_array", "items_num")
      .struct_type("NodeTreeInterfaceItem")
      .editable(false)
      .label("Items")
      .description("Items in the node panel");

  srna.add_int("persistent_uid")
      .sdna("identifier")
      .label("Persistent Identifier")
      .description("Unique identifier for this panel within this node tree")
      .editable(false);

  srna.add_int("identifier")
      .sdna("identifier")
      .label("Identifier")
      .description("Unique identifier for this panel within this node tree")
      .editable(false);
}

static void rna_def_node_tree_interface_items_api(rna::StructBuilder srna)
{
  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("active_index")
      .funcs(nullptr, "rna_NodeTreeInterfaceItems_active_index_set")
      .label("Active Index")
      .description("Index of the active item")
      .animatable(false)
      .update(NC_NODE);

  srna.add_pointer("active")
      .struct_type("NodeTreeInterfaceItem")
      .editable()
      .funcs("rna_NodeTreeInterfaceItems_active_get", "rna_NodeTreeInterfaceItems_active_set")
      .label("Active")
      .description("Active item")
      .update(NC_NODE);

  rna::FunctionBuilder func = srna.add_function("new_socket",
                                                "rna_NodeTreeInterfaceItems_new_socket");
  func.description("Add a new socket to the interface").use_self_id().use_main().use_reports();
  func.add_string("name").label("Name").description("Name of the socket").required();
  func.add_string("description").label("Description").description("Description of the socket");
  func.add_enum("in_out")
      .label("Input/Output Type")
      .description("Create an input or output socket")
      .items(node_tree_interface_socket_in_out_items)
      .default_value(NODE_INTERFACE_SOCKET_INPUT);
  func.add_enum("socket_type")
      .label("Socket Type")
      .description("Type of socket generated on nodes")
      .items(rna_enum_dummy_DEFAULT_items)
      .items_func("rna_NodeTreeInterfaceSocket_socket_type_itemf");
  func.add_pointer("parent")
      .struct_type("NodeTreeInterfacePanel")
      .label("Parent")
      .description("Panel to add the socket in");
  /* return value */
  func.add_pointer("item")
      .struct_type("NodeTreeInterfaceSocket")
      .label("Socket")
      .description("New socket")
      .never_null()
      .function_return();

  func = srna.add_function("new_panel", "rna_NodeTreeInterfaceItems_new_panel");
  func.description("Add a new panel to the interface").use_self_id().use_main().use_reports();
  func.add_string("name").label("Name").description("Name of the new panel").required();
  func.add_string("description").label("Description").description("Description of the panel");
  func.add_bool("default_closed")
      .label("Default Closed")
      .description("Panel is closed by default on new nodes");
  /* return value */
  func.add_pointer("item")
      .struct_type("NodeTreeInterfacePanel")
      .label("Panel")
      .description("New panel")
      .never_null()
      .function_return();

  func = srna.add_function("copy", "rna_NodeTreeInterfaceItems_copy");
  func.description("Add a copy of an item to the interface")
      .use_self_id()
      .use_main()
      .use_reports();
  func.add_pointer("item")
      .struct_type("NodeTreeInterfaceItem")
      .label("Item")
      .description("Item to copy")
      .never_null()
      .required();
  /* return value */
  func.add_pointer("item_copy")
      .struct_type("NodeTreeInterfaceItem")
      .label("Item Copy")
      .description("Copy of the item")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_NodeTreeInterfaceItems_remove");
  func.description("Remove an item from the interface").use_self_id().use_main().use_reports();
  func.add_pointer("item")
      .struct_type("NodeTreeInterfaceItem")
      .label("Item")
      .description("The item to remove")
      .never_null()
      .required();
  func.add_bool("move_content_to_parent")
      .label("Move Content")
      .description(
          "If the item is a panel, move the contents to the parent instead of deleting it")
      .default_value(true);

  func = srna.add_function("clear", "rna_NodeTreeInterfaceItems_clear");
  func.description("Remove all items from the interface").use_self_id().use_main();

  func = srna.add_function("move", "rna_NodeTreeInterfaceItems_move");
  func.description("Move an item to another position").use_self_id().use_main().use_reports();
  func.add_pointer("item")
      .struct_type("NodeTreeInterfaceItem")
      .label("Item")
      .description("The item to move")
      .never_null()
      .required();
  func.add_int("to_position")
      .label("To Position")
      .description("Target position for the item in its current panel")
      .default_value(-1)
      .range(0, INT_MAX)
      .soft_range(0, 10000)
      .required();

  func = srna.add_function("move_to_parent", "rna_NodeTreeInterfaceItems_move_to_parent");
  func.description("Move an item to a new panel and/or position.")
      .use_self_id()
      .use_main()
      .use_reports();
  func.add_pointer("item")
      .struct_type("NodeTreeInterfaceItem")
      .label("Item")
      .description("The item to move")
      .never_null()
      .required();
  func.add_pointer("parent")
      .struct_type("NodeTreeInterfacePanel")
      .label("Parent")
      .description("New parent of the item")
      .required();
  func.add_int("to_position")
      .label("To Position")
      .description("Target position for the item in the new parent panel")
      .default_value(-1)
      .range(0, INT_MAX)
      .soft_range(0, 10000)
      .required();
}

static void rna_def_node_tree_interface(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeTreeInterface");
  srna.label("Node Tree Interface")
      .description("Declaration of sockets and ui panels of a node group")
      .sdna("bNodeTreeInterface");

  srna.add_collection("items_tree")
      .funcs("rna_NodeTreeInterface_items_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_dereference_get",
             "rna_NodeTreeInterface_items_length",
             "rna_NodeTreeInterface_items_lookup_int",
             "rna_NodeTreeInterface_items_lookup_string")
      .struct_type("NodeTreeInterfaceItem")
      .editable(false)
      .label("Items")
      .description("Items in the node interface");

  srna.add_pointer("root_panel")
      .never_null()
      .struct_type("NodeTreeInterfacePanel")
      .funcs("rna_NodeTreeInterface_root_panel_get")
      .editable(false)
      .label("Root Panel")
      .description("Root panel containing all items not directly parented to another panel");

  rna_def_node_tree_interface_items_api(srna);
}

void RNA_def_node_tree_interface(BlenderRNA *brna)
{
  rna_def_node_interface_item(brna);
  rna_def_node_interface_socket(brna);
  rna_def_node_interface_panel(brna);
  rna_def_node_tree_interface(brna);

  rna_def_node_socket_interface_subtypes(brna);
}

}  // namespace blender

#endif
