/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "NOD_geo_bundle.hh"
#include "NOD_geometry_nodes_bundle.hh"
#include "NOD_socket_items_blend.hh"
#include "NOD_socket_items_ops.hh"
#include "NOD_socket_items_ui.hh"
#include "NOD_socket_search_link.hh"
#include "NOD_sync_sockets.hh"

#include "BKE_idprop.hh"

#include "BLO_read_write.hh"

#include "UI_interface_layout.hh"

#include "COM_bundle_item.hh"
#include "COM_node_operation.hh"

#include "node_geometry_util.hh"
#include "shader/node_shader_util.hh"

namespace blender {

namespace nodes::node_geo_combine_bundle_cc {

NODE_STORAGE_FUNCS(NodeCombineBundle);

static void node_declare(NodeDeclarationBuilder &b)
{
  b.use_custom_socket_order();
  b.allow_any_socket_order();

  const bNodeTree *tree = b.tree_or_null();
  const bNode *node = b.node_or_null();

  b.add_output<decl::Bundle>("Bundle"_ustr).propagate_all().structure_type(StructureType::Single);

  if (tree && node) {
    FlatBundleTypePtr flat_bundle_type;
    if (const std::optional<StringRefNull> type = combine_bundle_node_type(*tree, *node)) {
      flat_bundle_type = BundleTypeRegistry::try_find_single_flat(*type);
    }

    const NodeCombineBundle &storage = node_storage(*node);
    for (const int i : IndexRange(storage.items_num)) {
      const NodeCombineBundleItem &item = storage.items[i];
      const eNodeSocketDatatype socket_type = item.socket_type;
      const UString name(item.name);
      const UString identifier(CombineBundleItemsAccessor::socket_identifier_for_item(item));
      auto &decl = b.add_input(socket_type, name, identifier)
                       .socket_name_ptr(
                           &tree->id, *CombineBundleItemsAccessor::item_srna, &item, "name");
      if (item.structure_type != NodeSocketInterfaceStructureType::Auto) {
        decl.structure_type(StructureType(item.structure_type));
      }
      else {
        decl.structure_type(StructureType::Dynamic);
      }

      decl.compositor_realization_mode(CompositorInputRealizationMode::None);

      if (flat_bundle_type) {
        if (const SocketDeclaration *src_decl = flat_bundle_type->find_decl(name)) {
          decl.try_copy_ui_data(*src_decl);
        }
      }

      if (i == 0 && socket_type == SOCK_STRING && name == Bundle::type_item_name().ustr()) {
        decl.optional_label();
        b.add_separator();
      }
    }
    b.add_input<decl::Extend>(""_ustr, "__extend__"_ustr)
        .custom_draw(socket_items::ui::draw_extend_socket_fn<CombineBundleItemsAccessor>());
  }
}

static void node_init(bNodeTree * /*tree*/, bNode *node)
{
  auto *storage = MEM_new<NodeCombineBundle>(__func__);
  node->storage = storage;
}

static void node_copy_storage(bNodeTree * /*dst_tree*/, bNode *dst_node, const bNode *src_node)
{
  const NodeCombineBundle &src_storage = node_storage(*src_node);
  auto *dst_storage = MEM_new<NodeCombineBundle>(__func__, dna::shallow_copy(src_storage));
  dst_node->storage = dst_storage;

  socket_items::copy_array<CombineBundleItemsAccessor>(*src_node, *dst_node);
}

static void node_free_storage(bNode *node)
{
  socket_items::destruct_array<CombineBundleItemsAccessor>(*node);
  MEM_delete(static_cast<NodeCombineBundle *>(node->storage));
}

static bool node_insert_link(bke::NodeInsertLinkParams &params)
{
  if (params.C && params.link.fromnode == &params.node && params.link.tosock->type == SOCK_BUNDLE)
  {
    const NodeCombineBundle &storage = node_storage(params.node);
    if (storage.items_num == 0) {
      SpaceNode *snode = CTX_wm_space_node(params.C);
      if (snode && snode->edittree == &params.ntree) {
        sync_sockets_combine_bundle(*snode, params.node, nullptr, params.link.tosock);
      }
    }
    return true;
  }
  return socket_items::try_add_item_via_any_extend_socket<CombineBundleItemsAccessor>(
      params.ntree, params.node, params.node, params.link);
}

static void node_layout_ex(ui::Layout &layout, bContext *C, PointerRNA *node_ptr)
{
  bNodeTree &ntree = *reinterpret_cast<bNodeTree *>(node_ptr->owner_id);
  bNode &node = *static_cast<bNode *>(node_ptr->data);

  layout.use_property_split_set(true);
  layout.use_property_decorate_set(false);

  layout.op("node.sockets_sync", IFACE_("Sync"), ICON_FILE_REFRESH);
  layout.prop(node_ptr, "define_signature", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  if (ui::Layout *panel = layout.panel(C, "bundle_items", false, IFACE_("Bundle Items"))) {
    socket_items::ui::draw_items_list_with_operators<CombineBundleItemsAccessor>(
        C, panel, ntree, node);
    socket_items::ui::draw_active_item_props<CombineBundleItemsAccessor>(
        ntree, node, [&](PointerRNA *item_ptr) {
          panel->use_property_split_set(true);
          panel->use_property_decorate_set(false);
          panel->prop(item_ptr, "socket_type", UI_ITEM_NONE, IFACE_("Type"), ICON_NONE);
          panel->prop(item_ptr, "structure_type", UI_ITEM_NONE, IFACE_("Shape"), ICON_NONE);
        });
  }
}

static void node_operators()
{
  socket_items::ops::make_common_operators<CombineBundleItemsAccessor>();
}

static void node_geo_exec(GeoNodeExecParams params)
{
  const bNode &node = params.node();
  const NodeCombineBundle &storage = node_storage(node);

  BundlePtr bundle_ptr = Bundle::create();
  Bundle &bundle = bundle_ptr.ensure_mutable_inplace();

  for (const int i : IndexRange(storage.items_num)) {
    const NodeCombineBundleItem &item = storage.items[i];
    const bke::bNodeSocketType *stype = bke::node_socket_type_find_static(item.socket_type);
    if (!stype || !stype->geometry_nodes_default_value) {
      continue;
    }
    const StringRef name = item.name;
    const std::optional<BundleKey> key = BundleKey::from_str(name);
    if (!key) {
      continue;
    }
    bke::SocketValueVariant value = params.extract_input<bke::SocketValueVariant>(
        node.input_socket(i).identifier_ustr());
    bundle.add(*key, BundleItemSocketValue{stype, std::move(value)});
  }

  params.set_output("Bundle"_ustr, std::move(bundle_ptr));
}

using namespace blender::compositor;

class CombineBundleOperation : public NodeOperation {
 public:
  using NodeOperation::NodeOperation;

  void execute() override
  {
    BundlePtr bundle_ptr = Bundle::create();
    Bundle &bundle = bundle_ptr.ensure_mutable_inplace();

    const NodeCombineBundle &storage = node_storage(this->node());
    for (const int i : IndexRange(storage.items_num)) {
      const StringRef name = storage.items[i].name;
      const std::optional<BundleKey> key = BundleKey::from_str(name);
      if (!key) {
        continue;
      }
      const Result &input = this->get_input(this->node().input_socket(i).identifier_ustr());
      bundle.add(*key, BundleItem::new_bundle_item_value(this->context(), input));
    }

    Result &output = this->get_result("Bundle"_ustr);
    output.allocate_single_value();
    output.set_single_value(std::move(bundle_ptr));
  }

  bool uses_asynchronous_execution() const override
  {
    return false;
  }
};

static NodeOperation *get_compositor_operation(Context &context, const bNode &node)
{
  return new CombineBundleOperation(context, node);
}

static void node_gather_link_searches(GatherLinkSearchOpParams &params)
{
  const bNodeSocket &other_socket = params.other_socket();
  if (other_socket.in_out == SOCK_OUT) {
    if (!CombineBundleItemsAccessor::supports_socket_type(other_socket.typeinfo->type,
                                                          params.node_tree().type))
    {
      return;
    }
    params.add_item(IFACE_("Item"), [](LinkSearchOpParams &params) {
      bNode &node = params.add_node("NodeCombineBundle"_ustr);
      const auto *item =
          socket_items::add_item_with_socket_type_and_name<CombineBundleItemsAccessor>(
              params.node_tree, node, params.socket.typeinfo->type, params.socket.name);
      params.update_and_connect_available_socket(node, UString(item->name));
    });
  }
  else {
    if (other_socket.type != SOCK_BUNDLE) {
      return;
    }
    params.add_item(IFACE_("Bundle"), [](LinkSearchOpParams &params) {
      bNode &node = params.add_node("NodeCombineBundle"_ustr);
      params.connect_available_socket(node, "Bundle"_ustr);

      SpaceNode &snode = *CTX_wm_space_node(&params.C);
      sync_sockets_combine_bundle(snode, node, nullptr);
    });
  }
}

static void node_blend_write(const bNodeTree & /*tree*/, const bNode &node, BlendWriter &writer)
{
  socket_items::blend_write<CombineBundleItemsAccessor>(&writer, node);
}

static void node_blend_read(bNodeTree & /*tree*/, bNode &node, BlendDataReader &reader)
{
  socket_items::blend_read_data<CombineBundleItemsAccessor>(&reader, node);
}

static void node_register()
{
  static bke::bNodeType ntype;

  common_node_type_base(&ntype, "NodeCombineBundle"_ustr, NODE_COMBINE_BUNDLE);
  ntype.ui_name = "Combine Bundle";
  ntype.ui_description = "Combine multiple socket values into one.";
  ntype.nclass = NODE_CLASS_CONVERTER;
  ntype.declare = node_declare;
  ntype.initfunc = node_init;
  ntype.geometry_node_execute = node_geo_exec;
  ntype.insert_link = node_insert_link;
  ntype.draw_buttons_ex = node_layout_ex;
  ntype.gather_link_search_ops = node_gather_link_searches;
  ntype.register_operators = node_operators;
  ntype.blend_write_storage_content = node_blend_write;
  ntype.blend_data_read_storage_content = node_blend_read;
  ntype.get_compositor_operation = get_compositor_operation;
  bke::node_type_storage(ntype, "NodeCombineBundle", node_free_storage, node_copy_storage);
  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace nodes::node_geo_combine_bundle_cc

namespace nodes {

StructRNA **CombineBundleItemsAccessor::item_srna = &RNA_NodeCombineBundleItem;

void CombineBundleItemsAccessor::blend_write_item(BlendWriter *writer, const ItemT &item)
{
  writer->write_string(item.name);
}

void CombineBundleItemsAccessor::blend_read_data_item(BlendDataReader *reader, ItemT &item)
{
  BLO_read_string(reader, &item.name);
}

std::string CombineBundleItemsAccessor::validate_name(const StringRef name)
{
  std::string result;
  if (name.is_empty()) {
    return result;
  }
  const Span<char> forbidden_chars = BundleKey::forbidden_key_chars;
  for (const char c : name) {
    if (forbidden_chars.contains(c)) {
      result += '_';
    }
    else {
      result += c;
    }
  }
  if (!result.empty()) {
    /* Disallow leading spaces. */
    if (std::isspace(result[0])) {
      result[0] = '_';
    }
    /* Disallow trailing spaces. */
    const int last_index = result.size() - 1;
    if (std::isspace(result[last_index])) {
      result[last_index] = '_';
    }
  }
  BLI_assert(BundleKey::is_valid_key(result));
  return result;
}

std::optional<StringRefNull> combine_bundle_node_type(const bNodeTree & /*tree*/,
                                                      const bNode &node)
{
  BLI_assert(node.is_type("NodeCombineBundle"_ustr));
  /* Not using topology cache because this is called while building the node. */
  for (const bNodeSocket &socket : node.inputs) {
    if (socket.type != SOCK_STRING) {
      continue;
    }
    if (socket.name != Bundle::type_item_name().ustr()) {
      continue;
    }
    return socket.default_value_typed<bNodeSocketValueString>()->value;
  }
  return std::nullopt;
}

}  // namespace nodes

}  // namespace blender
