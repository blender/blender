/* SPDX-FileCopyrightText: 2005 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup DNA
 */

#pragma once

#include "BLI_color_types.hh"
#include "BLI_enum_flags.hh"
#include "BLI_function_ref.hh"
#include "BLI_span.hh"
#include "BLI_string_ref.hh"
#include "BLI_sys_types.hh"

namespace blender {

namespace bke {
class bNodeTreeInterfaceRuntime;
struct bNodeSocketType;
}  // namespace bke

struct bNodeSocket;
struct bNodeTreeInterfaceItem;
struct bNodeTreeInterfacePanel;
struct bNodeTreeInterfaceSocket;
struct ID;
struct IDProperty;
struct LibraryForeachIDData;
struct BlendWriter;
struct BlendDataReader;
enum eNodeTree_Type : int;

/** Type of interface item. */
enum class NodeTreeInterfaceItemType : char {
  Panel = 0,
  Socket = 1,
};

/** Describes a socket and all necessary details for a node declaration. */
struct bNodeTreeInterfaceItem {
  NodeTreeInterfaceItemType item_type = NodeTreeInterfaceItemType::Panel;
  char _pad[7] = {};

#ifdef __cplusplus
  void set_selected(bool select);
#endif
};

/* Socket interface flags */
enum NodeTreeInterfaceSocketFlag : int {
  NODE_INTERFACE_SOCKET_INPUT = 1 << 0,
  NODE_INTERFACE_SOCKET_OUTPUT = 1 << 1,
  NODE_INTERFACE_SOCKET_HIDE_VALUE = 1 << 2,
  NODE_INTERFACE_SOCKET_HIDE_IN_MODIFIER = 1 << 3,
  NODE_INTERFACE_SOCKET_COMPACT = 1 << 4,
  /* To be deprecated when structure types are moved out of experimental. */
  NODE_INTERFACE_SOCKET_SINGLE_VALUE_ONLY_LEGACY = 1 << 5,
  NODE_INTERFACE_SOCKET_LAYER_SELECTION = 1 << 6,
  /* INSPECT is used by Connect to Output operator to ensure socket that exits from node group. */
  NODE_INTERFACE_SOCKET_INSPECT = 1 << 7,
  /* Socket is used in the panel header as a toggle. */
  NODE_INTERFACE_SOCKET_PANEL_TOGGLE = 1 << 8,
  /* Menu socket should be drawn expanded instead of as drop-down menu. */
  NODE_INTERFACE_SOCKET_MENU_EXPANDED = 1 << 9,
  /**
   * Indicates that drawing code may decide not to draw the label if that would result in a
   * cleaner UI.
   */
  NODE_INTERFACE_SOCKET_OPTIONAL_LABEL = 1 << 10,
  /* Whether the socket is selected in the node group interface tree view. */
  NODE_INTERFACE_SOCKET_SELECT = 1 << 11,
  /* Built-in closure value widgets (e.g. curves) are always drawn expanded. */
  NODE_INTERFACE_SOCKET_ALWAYS_EXPANDED = 1 << 12,
};
ENUM_OPERATORS(NodeTreeInterfaceSocketFlag);

enum class NodeSocketInterfaceStructureType : int8_t {
  Auto = 0,
  Single = 1,
  Dynamic = 2,
  Field = 3,
  Grid = 4,
  List = 5,
};

// TODO: Move out of DNA.
#ifdef __cplusplus
namespace nodes {
enum class StructureType : int8_t {
  Single = int8_t(NodeSocketInterfaceStructureType::Single),
  Dynamic = int8_t(NodeSocketInterfaceStructureType::Dynamic),
  Field = int8_t(NodeSocketInterfaceStructureType::Field),
  Grid = int8_t(NodeSocketInterfaceStructureType::Grid),
  List = int8_t(NodeSocketInterfaceStructureType::List),
};
}
#endif

/* Panel interface flags */
enum NodeTreeInterfacePanelFlag : int {
  /* Panel starts closed on new node instances. */
  NODE_INTERFACE_PANEL_DEFAULT_CLOSED = 1 << 0,
  /* In the past, not all panels allowed child panels. Now all allow them. */
  NODE_INTERFACE_PANEL_ALLOW_CHILD_PANELS_LEGACY = 1 << 1,
  /* Allow adding sockets after panels. */
  NODE_INTERFACE_PANEL_ALLOW_SOCKETS_AFTER_PANELS = 1 << 2,
  /* Whether the panel is collapsed in the node group interface tree view. */
  NODE_INTERFACE_PANEL_IS_COLLAPSED = 1 << 3,
  /* Whether the panel is selected in the node group interface tree view. */
  NODE_INTERFACE_PANEL_SELECT = 1 << 4,
};
ENUM_OPERATORS(NodeTreeInterfacePanelFlag);

enum NodeDefaultInputType : short {
  NODE_DEFAULT_INPUT_VALUE = 0,
  NODE_DEFAULT_INPUT_INDEX_FIELD = 1,
  NODE_DEFAULT_INPUT_ID_INDEX_FIELD = 2,
  NODE_DEFAULT_INPUT_NORMAL_FIELD = 3,
  NODE_DEFAULT_INPUT_POSITION_FIELD = 4,
  NODE_DEFAULT_INPUT_INSTANCE_TRANSFORM_FIELD = 5,
  NODE_DEFAULT_INPUT_HANDLE_LEFT_FIELD = 6,
  NODE_DEFAULT_INPUT_HANDLE_RIGHT_FIELD = 7,
  NODE_DEFAULT_INPUT_SCENE_FRAME = 8,
  NODE_DEFAULT_INPUT_UNIFORM_IMAGE_COORDINATES = 9,
  NODE_DEFAULT_INPUT_SELF_OBJECT = 10,
  /* For shader node group sockets, automatically use the default input type of
   * the socket it is linked to inside the group. */
  NODE_DEFAULT_INPUT_AUTO = 11,
  /* Generated texture coordinates. */
  NODE_DEFAULT_INPUT_GENERATED = 12,
  /* UV texture coordinates. */
  NODE_DEFAULT_INPUT_UV = 13,
  /* Tangent along surface. */
  NODE_DEFAULT_INPUT_TANGENT = 14,
};

struct bNodeTreeInterfaceSocket {
  bNodeTreeInterfaceItem item;

  /* UI name of the socket. */
  char *name_ = nullptr;
  char *description_ = nullptr;
  /* Type idname of the socket to generate, e.g. "NodeSocketFloat". */
  char *socket_type = nullptr;
  NodeTreeInterfaceSocketFlag flag = {};

  /* AttrDomain */
  int16_t attribute_domain = 0;
  NodeDefaultInputType default_input = NODE_DEFAULT_INPUT_VALUE;
  char *default_attribute_name = nullptr;

  /* Unique identifier for generated sockets. */
  char *identifier = nullptr;
  /* Socket default value and associated data, e.g. bNodeSocketValueFloat. */
  void *socket_data = nullptr;

  struct IDProperty *properties = nullptr;

  NodeSocketInterfaceStructureType structure_type = NodeSocketInterfaceStructureType::Auto;

  /* Needed to ensure forward compatibility of PROP_PIXEL socket subtype. */
  char is_pixel_socket_forward_compat = false;

  char _pad[6] = {};

#ifdef __cplusplus
  StringRefNull name() const;
  StringRefNull description() const;

  const bke::bNodeSocketType &socket_typeinfo() const;
  ColorGeometry4f socket_color() const;

  /**
   * Set the \a socket_type and replace the \a socket_data.
   * \param new_socket_type: Socket type idname, e.g. "NodeSocketFloat"
   */
  bool set_socket_type(StringRef new_socket_type);
  /**
   * Update the \a socket_type based on changes to \a socket_data.
   * This allows changing details like the subtype without replacing \a socket_data.
   *
   * For example, in a vector socket the dimensions are stored in the \a socket_data and after
   * changes might require switching \a socket_type between "NodeSocketVector",
   * "NodeSocketVector2D", and "NodeSocketVector4D".
   */
  void update_socket_type();

  /**
   * Use an existing socket to define an interface socket.
   * Replaces the current \a socket_type and any existing \a socket data if called again.
   */
  void init_from_socket_instance(const bNodeSocket *socket);
#endif
};

struct bNodeTreeInterfacePanel {
  bNodeTreeInterfaceItem item;

  /* UI name of the panel. */
  char *name_ = nullptr;
  char *description_ = nullptr;
  NodeTreeInterfacePanelFlag flag = {};
  char _pad[4] = {};

  bNodeTreeInterfaceItem **items_array = nullptr;
  int items_num = 0;

  /* Internal unique identifier for validating panel states. */
  int identifier = 0;

#ifdef __cplusplus
  StringRefNull name() const;
  StringRefNull description() const;

  IndexRange items_range() const;
  Span<const bNodeTreeInterfaceItem *> items() const;
  MutableSpan<bNodeTreeInterfaceItem *> items();

  /**
   * Check if the item is a direct child of the panel.
   */
  bool contains(const bNodeTreeInterfaceItem &item) const;
  /**
   * Search for an item in the interface.
   * \return True if the item was found.
   */
  bool contains_recursive(const bNodeTreeInterfaceItem &item) const;
  /**
   * Get the position of an item in this panel.
   * \return Position relative to the start of the panel items or -1 if the item is not in the
   * panel.
   */
  int item_position(const bNodeTreeInterfaceItem &item) const;
  /**
   * Get the index of the item in the interface.
   * \return Index if the item was found or -1 otherwise.
   */
  int item_index(const bNodeTreeInterfaceItem &item) const;
  /**
   * Get the item at the given index of the interface draw list.
   */
  const bNodeTreeInterfaceItem *item_at_index(int index) const;
  /**
   * Find the panel containing the item among this panel and all children.
   * \return Parent panel containing the item.
   */
  bNodeTreeInterfacePanel *find_parent_recursive(const bNodeTreeInterfaceItem &item);

  /** Remove all items from the panel. */
  void clear(bool do_id_user);

  /**
   * Add item at the end of the panel.
   * \note Takes ownership of the item.
   */
  void add_item(bNodeTreeInterfaceItem &item);
  /**
   * Insert an item at the given position.
   * \note Takes ownership of the item.
   */
  void insert_item(bNodeTreeInterfaceItem &item, int position);
  /**
   * Remove item from the panel.
   * \param free: Destruct and deallocate the item.
   * \return True if the item was found.
   */
  bool remove_item(bNodeTreeInterfaceItem &item, bool free);
  /**
   * Move item to a new position within the panel.
   * \return True if the item was found.
   */
  bool move_item(bNodeTreeInterfaceItem &item, int new_position);

  /**
   * Apply a function to every item in the panel, including child panels.
   * \note The items are visited in drawing order from top to bottom.
   *
   * \param fn: Function to execute for each item, iterations stops if false is returned.
   * \param include_self: Include the panel itself in the iteration.
   */
  void foreach_item(FunctionRef<bool(bNodeTreeInterfaceItem &item)> fn, bool include_self = false);
  /** Same as above but for a const interface. */
  void foreach_item(FunctionRef<bool(const bNodeTreeInterfaceItem &item)> fn,
                    bool include_self = false) const;

  /** Get the socket that is part of the panel header if available. */
  const bNodeTreeInterfaceSocket *header_toggle_socket() const;
  bNodeTreeInterfaceSocket *header_toggle_socket();

 private:
  /** Find a valid position for inserting in the items span. */
  int find_valid_insert_position_for_item(const bNodeTreeInterfaceItem &item,
                                          int initial_position) const;
#endif
};

struct bNodeTreeInterface {
  bNodeTreeInterfacePanel root_panel;

  /* Global index of the active item. */
  int active_index = 0;
  int next_uid = 0;

  bke::bNodeTreeInterfaceRuntime *runtime = nullptr;

#ifdef __cplusplus

  /** Initialize data of new interface instance. */
  void init_data();
  /** Copy data from another interface.
   *  \param flag: ID creation/copying flags, e.g. LIB_ID_CREATE_NO_MAIN.
   */
  void copy_data(const bNodeTreeInterface &src, int flag);
  /** Free data before the owning data block is freed.
   * \note Does not decrement ID user counts, this has to be done by the caller.
   */
  void free_data();

  /** Read/write blend file data. */
  void write(BlendWriter *writer);
  void read_data(BlendDataReader *reader, eNodeTree_Type tree_type);

  bNodeTreeInterfaceItem *active_item();
  const bNodeTreeInterfaceItem *active_item() const;
  void active_item_set(bNodeTreeInterfaceItem *item, bool deselect_original = true);

  /**
   * Get the position of the item in its parent panel.
   * \return Position if the item was found or -1 otherwise.
   */
  int find_item_position(const bNodeTreeInterfaceItem &item) const
  {
    /* const_cast to avoid a const version of #find_parent_recursive. */
    const bNodeTreeInterfacePanel *parent =
        const_cast<bNodeTreeInterfacePanel &>(root_panel).find_parent_recursive(item);
    if (parent == nullptr || parent == &root_panel) {
      /* Panel is the root panel. */
      return root_panel.item_position(item);
    }
    return parent->item_position(item);
  }
  /**
   * Get the global index of the item in the interface.
   * \return Index if the item was found or -1 otherwise.
   */
  int find_item_index(const bNodeTreeInterfaceItem &item) const
  {
    return root_panel.item_index(item);
  }
  /**
   * Search for an item in the interface.
   * \return True if the item was found.
   */
  bool find_item(const bNodeTreeInterfaceItem &item) const
  {
    return root_panel.contains_recursive(item);
  }
  /**
   * Get the item at the given index of the interface draw list.
   */
  const bNodeTreeInterfaceItem *get_item_at_index(int index) const
  {
    return root_panel.item_at_index(index);
  }
  /**
   * Find the panel containing the item.
   * \param include_root: Allow #root_panel as a return value,
   *                      otherwise return nullptr for root items.
   * \return Parent panel containing the item.
   */
  bNodeTreeInterfacePanel *find_item_parent(const bNodeTreeInterfaceItem &item,
                                            bool include_root = false)
  {
    bNodeTreeInterfacePanel *parent = root_panel.find_parent_recursive(item);
    /* Return nullptr instead the root panel. */
    if (!include_root && parent == &root_panel) {
      return nullptr;
    }
    return parent;
  }

  /**
   * Add a new socket at the end of the items list.
   * \param parent: Panel in which to add the socket. If parent is null the socket is added in the
   * root panel.
   */
  bNodeTreeInterfaceSocket *add_socket(StringRef name,
                                       StringRef description,
                                       StringRef socket_type,
                                       NodeTreeInterfaceSocketFlag flag,
                                       bNodeTreeInterfacePanel *parent);
  /**
   * Insert a new socket.
   * \param parent: Panel in which to add the socket. If parent is null the socket is added in the
   * root panel.
   * \param position: Position of the socket within the parent panel.
   */
  bNodeTreeInterfaceSocket *insert_socket(StringRef name,
                                          StringRef description,
                                          StringRef socket_type,
                                          NodeTreeInterfaceSocketFlag flag,
                                          bNodeTreeInterfacePanel *parent,
                                          int position);

  /**
   * Add a new panel at the end of the items list.
   * \param parent: Panel in which the new panel is added as a child. If parent is null the new
   * panel is made a child of the root panel.
   */
  bNodeTreeInterfacePanel *add_panel(StringRef name,
                                     StringRef description,
                                     NodeTreeInterfacePanelFlag flag,
                                     bNodeTreeInterfacePanel *parent);
  /**
   * Insert a new panel.
   * \param parent: Panel in which the new panel is added as a child. If parent is null the new
   * panel is made a child of the root panel.
   * \param position: Position of the child panel within the parent panel.
   */
  bNodeTreeInterfacePanel *insert_panel(StringRef name,
                                        StringRef description,
                                        NodeTreeInterfacePanelFlag flag,
                                        bNodeTreeInterfacePanel *parent,
                                        int position);

  /**
   * Add a copy of an item at the end of the items list.
   * \param parent: Add the item inside the parent panel. If parent is null the item is made a
   * child of the root panel.
   */
  bNodeTreeInterfaceItem *add_item_copy(const bNodeTreeInterfaceItem &item,
                                        bNodeTreeInterfacePanel *parent);
  /**
   * Insert a copy of an item.
   * \param parent: Add the item inside the parent panel. If parent is null the item is made a
   * child of the root panel.
   * \param position: Position of the item within the parent panel.
   */
  bNodeTreeInterfaceItem *insert_item_copy(const bNodeTreeInterfaceItem &item,
                                           bNodeTreeInterfacePanel *parent,
                                           int position);

  /**
   * Remove an item from the interface.
   * \param move_content_to_parent: If the item is a panel, move the contents to the parent instead
   * of deleting it.
   * \return True if the item was found and successfully removed.
   */
  bool remove_item(bNodeTreeInterfaceItem &item, bool move_content_to_parent = true);
  void clear_items();

  /**
   * Move an item to a new position.
   * \param new_position: New position of the item in the parent panel.
   */
  bool move_item(bNodeTreeInterfaceItem &item, int new_position);
  /**
   * Move an item to a new panel and/or position.
   * \param new_parent: Panel that the item is moved to. If null the item is added to the root
   * panel.
   * \param new_position: New position of the item in the parent panel.
   */
  bool move_item_to_parent(bNodeTreeInterfaceItem &item,
                           bNodeTreeInterfacePanel *new_parent,
                           int new_position);

  /**
   * Apply a function to every item in the interface.
   * \note The items are visited in drawing order from top to bottom.
   *
   * \param fn: Function to execute for each item, iterations stops if false is returned.
   * \param include_root: Include the root panel in the iteration.
   */
  void foreach_item(FunctionRef<bool(bNodeTreeInterfaceItem &item)> fn, bool include_root = false)
  {
    root_panel.foreach_item(fn, /*include_self=*/include_root);
  }
  /**
   * Apply a function to every item in the interface.
   * \note The items are visited in drawing order from top to bottom.
   *
   * \param fn: Function to execute for each item, iterations stops if false is returned.
   * \param include_root: Include the root panel in the iteration.
   */
  void foreach_item(FunctionRef<bool(const bNodeTreeInterfaceItem &item)> fn,
                    bool include_root = false) const
  {
    root_panel.foreach_item(fn, /*include_self=*/include_root);
  }

  /** Callback for every ID pointer in the interface data. */
  void foreach_id(LibraryForeachIDData *cb);

  /** True if the items cache is ready to use. */
  bool items_cache_is_available() const;

  /** Ensure the items cache can be accessed. */
  void ensure_items_cache() const;

  /** Find the index of an input socket by its string identifier. */
  int input_index_by_identifier(StringRef identifier) const;
  /** Find the index of an output socket by its string identifier. */
  int output_index_by_identifier(StringRef identifier) const;

  /** True if any trees and nodes depending on the interface require updates. */
  bool requires_dependent_tree_updates() const;

  /** Call after changing the items list. */
  void tag_items_changed();
  /** Call after generic user changes through the API. */
  void tag_items_changed_generic();
  /** Call after changing an item property. */
  void tag_item_property_changed();

  /**
   * Reset flag to indicate that dependent trees have been updated.
   * Should only be called by #NodeTreeMainUpdater.
   */
  void reset_interface_changed();

 private:
  /** Tag after interface changes that require updates to dependent trees. */
  void tag_interface_changed();
  /** Invalidate caches and force full tree update after loading DNA. */
  void tag_missing_runtime_data();

#endif
};

}  // namespace blender
