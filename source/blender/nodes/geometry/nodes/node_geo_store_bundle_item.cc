/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "node_geometry_util.hh"

#include "NOD_geo_bundle.hh"
#include "NOD_geometry_nodes_bundle.hh"
#include "NOD_rna_define.hh"

#include "RNA_enum_types.hh"

#include "UI_interface_layout.hh"
#include "UI_resources.hh"

#include "COM_bundle_item.hh"
#include "COM_node_operation.hh"

namespace blender::nodes::node_geo_store_bundle_item_cc {

NODE_STORAGE_FUNCS(NodeStoreBundleItem)

static void node_declare(NodeDeclarationBuilder &b)
{
  b.use_custom_socket_order();
  b.allow_any_socket_order();
  b.add_default_layout();
  const bNode *node = b.node_or_null();

  b.add_input<decl::Bundle>("Bundle"_ustr);
  b.add_output<decl::Bundle>("Bundle"_ustr).align_with_previous().propagate_all();
  b.add_input<decl::String>("Path"_ustr).optional_label();

  if (node != nullptr) {
    const NodeStoreBundleItem &storage = node_storage(*node);
    const eNodeSocketDatatype socket_type = storage.socket_type;
    auto &decl = b.add_input(socket_type, "Item"_ustr);
    if (storage.structure_type == NodeSocketInterfaceStructureType::Auto) {
      decl.structure_type(StructureType::Dynamic);
    }
    else {
      decl.structure_type(StructureType(storage.structure_type));
    }

    decl.compositor_realization_mode(CompositorInputRealizationMode::None);
  }
}

static void node_layout(ui::Layout &layout, bContext * /*C*/, PointerRNA *ptr)
{
  layout.use_property_split_set(true);
  layout.use_property_decorate_set(false);
  layout.prop(ptr, "socket_type", UI_ITEM_NONE, "", ICON_NONE);
}

static void node_layout_ex(ui::Layout &layout, bContext * /*C*/, PointerRNA *ptr)
{
  layout.prop(ptr, "socket_type", UI_ITEM_NONE, "", ICON_NONE);
  layout.use_property_split_set(true);
  layout.use_property_decorate_set(false);
  layout.prop(ptr, "structure_type", UI_ITEM_NONE, IFACE_("Shape"), ICON_NONE);
}

static void node_init(bNodeTree * /*tree*/, bNode *node)
{
  auto *storage = MEM_new<NodeStoreBundleItem>(__func__);
  storage->socket_type = SOCK_FLOAT;
  node->storage = storage;
}

static void node_geo_exec(GeoNodeExecParams params)
{
  const bNode &bnode = params.node();
  const NodeStoreBundleItem &storage = node_storage(bnode);

  BundlePtr bundle_ptr = params.extract_input<nodes::BundlePtr>("Bundle"_ustr);
  if (!bundle_ptr) {
    bundle_ptr = Bundle::create();
  }
  Bundle &bundle = bundle_ptr.ensure_mutable_inplace();

  const std::string path = params.extract_input<std::string>("Path"_ustr);
  const std::optional<Vector<BundleKey>> split_path = Bundle::split_path(path);
  if (!split_path) {
    if (!path.empty()) {
      params.error_message_add(NodeWarningType::Warning, "Invalid bundle path");
    }
    params.set_output("Bundle"_ustr, std::move(bundle_ptr));
    return;
  }

  bke::SocketValueVariant value = params.extract_input<bke::SocketValueVariant>("Item"_ustr);
  const bNodeSocket *item_sock = bnode.input_by_identifier("Item"_ustr);
  if (!item_sock) {
    params.set_output("Bundle"_ustr, std::move(bundle_ptr));
    return;
  }

  const bke::bNodeSocketType *stype = bke::node_socket_type_find_static(storage.socket_type, 0);
  if (!stype || !stype->geometry_nodes_default_value) {
    params.set_output("Bundle"_ustr, std::move(bundle_ptr));
    return;
  }

  bundle.add_path_override(*split_path, BundleItemSocketValue{stype, std::move(value)});

  params.set_output("Bundle"_ustr, std::move(bundle_ptr));
}

using namespace blender::compositor;

class StoreBundleItemOperation : public NodeOperation {
 public:
  using NodeOperation::NodeOperation;

  void execute() override
  {
    const Result &input_bundle = this->get_input("Bundle"_ustr);
    BundlePtr bundle_ptr = input_bundle.get_single_value<nodes::BundlePtr>();
    Bundle &bundle = bundle_ptr.ensure_mutable_inplace();

    Result &output_bundle = this->get_result("Bundle"_ustr);

    const std::string path = this->get_input("Path"_ustr).get_single_value<std::string>();
    const std::optional<Vector<BundleKey>> split_path = Bundle::split_path(path);
    if (!split_path.has_value()) {
      if (!path.empty()) {
        this->add_warning(NodeWarningType::Warning, "Invalid bundle path");
      }
      output_bundle.share_data(input_bundle);
      return;
    }

    const Result &input_item = this->get_input("Item"_ustr);
    bundle.add_path_override(*split_path,
                             BundleItem::new_bundle_item_value(this->context(), input_item));
    output_bundle.allocate_single_value();
    output_bundle.set_single_value(bundle_ptr);
  }

  bool uses_asynchronous_execution() const override
  {
    return false;
  }
};

static NodeOperation *get_compositor_operation(Context &context, const bNode &node)
{
  return new StoreBundleItemOperation(context, node);
}

static void node_rna(StructRNA *srna)
{
  RNA_def_node_enum(srna,
                    "socket_type",
                    "Socket Type",
                    "",
                    rna_enum_node_socket_data_type_items,
                    NOD_storage_enum_accessors(socket_type),
                    SOCK_FLOAT,
                    [](bContext * /*C*/,
                       PointerRNA *ptr,
                       PropertyRNA * /*prop*/,
                       Vector<EnumPropertyItem> &r_items) -> Span<EnumPropertyItem> {
                      const bNodeTree &ntree = *id_cast<const bNodeTree *>(ptr->owner_id);
                      return enum_items_filter(
                          rna_enum_node_socket_data_type_items,
                          [&](const EnumPropertyItem &item) -> bool {
                            return socket_type_supported_in_bundle(eNodeSocketDatatype(item.value),
                                                                   ntree.type);
                          },
                          r_items);
                    });
  RNA_def_node_enum(srna,
                    "structure_type",
                    "Structure Type",
                    "What kind of higher order types are expected to flow through this socket",
                    rna_enum_node_socket_structure_type_items,
                    NOD_storage_enum_accessors(structure_type));
}

static void node_register()
{
  static bke::bNodeType ntype;

  geo_cmp_node_type_base(&ntype, "NodeStoreBundleItem"_ustr);
  ntype.ui_name = "Store Bundle Item";
  ntype.ui_description = "Store a bundle item by path and data type.";
  ntype.nclass = NODE_CLASS_CONVERTER;
  ntype.initfunc = node_init;
  ntype.declare = node_declare;
  ntype.geometry_node_execute = node_geo_exec;
  ntype.draw_buttons = node_layout;
  ntype.draw_buttons_ex = node_layout_ex;
  ntype.get_compositor_operation = get_compositor_operation;
  bke::node_type_storage(ntype,
                         "NodeStoreBundleItem",
                         node_free_standard_storage<NodeStoreBundleItem>,
                         node_copy_standard_storage<NodeStoreBundleItem>);
  bke::node_register_type(ntype);

  node_rna(ntype.rna_ext.srna);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_store_bundle_item_cc
