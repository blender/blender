/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup nodes
 */

#include "BKE_node_runtime.hh"
#include "BKE_node_socket_value.hh"

#include "NOD_geometry_nodes_bundle_signature.hh"
#include "NOD_geometry_nodes_closure.hh"
#include "NOD_geometry_nodes_lazy_function.hh"
#include "NOD_geometry_nodes_values.hh"

namespace blender::nodes {

std::optional<int> ClosureSignature::find_input_index(const StringRef key) const
{
  for (const int i : this->inputs.index_range()) {
    const Item &item = this->inputs[i];
    if (item.key == key) {
      return i;
    }
  }
  return std::nullopt;
}

std::optional<int> ClosureSignature::find_output_index(const StringRef key) const
{
  for (const int i : this->outputs.index_range()) {
    const Item &item = this->outputs[i];
    if (item.key == key) {
      return i;
    }
  }
  return std::nullopt;
}

void ClosureSignature::set_auto_structure_types()
{
  for (const Item &item : this->inputs) {
    const_cast<Item &>(item).structure_type = NodeSocketInterfaceStructureType::Auto;
  }
  for (const Item &item : this->outputs) {
    const_cast<Item &>(item).structure_type = NodeSocketInterfaceStructureType::Auto;
  }
}

bool operator==(const ClosureSignature &a, const ClosureSignature &b)
{
  return a.inputs.as_span() == b.inputs.as_span() && a.outputs.as_span() == b.outputs.as_span();
}

bool operator!=(const ClosureSignature &a, const ClosureSignature &b)
{
  return !(a == b);
}

ClosureSignature ClosureSignature::from_closure_output_node(const bNode &node,
                                                            const bool allow_auto_structure_type)
{
  BLI_assert(node.is_type("NodeClosureOutput"_ustr));
  const bNodeTree &tree = node.owner_tree();
  const bNode *input_node =
      bke::zone_type_by_node_type(node.type_legacy)->get_corresponding_input(tree, node);
  const auto &storage = *static_cast<const NodeClosureOutput *>(node.storage);
  nodes::ClosureSignature signature;
  if (input_node) {
    for (const int i : IndexRange(storage.input_items.items_num)) {
      const NodeClosureInputItem &item = storage.input_items.items[i];
      const bNodeSocket &socket = input_node->output_socket(i);
      if (const bke::bNodeSocketType *stype = bke::node_socket_type_find_static(item.socket_type))
      {
        const NodeSocketInterfaceStructureType structure_type =
            get_structure_type_for_bundle_signature(
                socket, item.structure_type, allow_auto_structure_type);
        signature.inputs.add({item.name, stype, structure_type});
      }
    }
  }
  for (const int i : IndexRange(storage.output_items.items_num)) {
    const NodeClosureOutputItem &item = storage.output_items.items[i];
    const bNodeSocket &socket = node.input_socket(i);
    if (const bke::bNodeSocketType *stype = bke::node_socket_type_find_static(item.socket_type)) {
      const NodeSocketInterfaceStructureType structure_type =
          get_structure_type_for_bundle_signature(
              socket, item.structure_type, allow_auto_structure_type);
      signature.outputs.add({item.name, stype, structure_type});
    }
  }
  return signature;
}

ClosureSignature ClosureSignature::from_evaluate_closure_node(const bNode &node,
                                                              const bool allow_auto_structure_type)
{
  BLI_assert(node.is_type("NodeEvaluateClosure"_ustr));
  const auto &storage = *static_cast<const NodeEvaluateClosure *>(node.storage);
  nodes::ClosureSignature signature;
  for (const int i : IndexRange(storage.input_items.items_num)) {
    const NodeEvaluateClosureInputItem &item = storage.input_items.items[i];
    const bNodeSocket &socket = node.input_socket(i + 1);
    if (const bke::bNodeSocketType *stype = bke::node_socket_type_find_static(item.socket_type)) {
      const NodeSocketInterfaceStructureType structure_type =
          get_structure_type_for_bundle_signature(
              socket, item.structure_type, allow_auto_structure_type);
      signature.inputs.add({item.name, stype, structure_type});
    }
  }
  for (const int i : IndexRange(storage.output_items.items_num)) {
    const NodeEvaluateClosureOutputItem &item = storage.output_items.items[i];
    const bNodeSocket &socket = node.output_socket(i);
    if (const bke::bNodeSocketType *stype = bke::node_socket_type_find_static(item.socket_type)) {
      const NodeSocketInterfaceStructureType structure_type =
          get_structure_type_for_bundle_signature(
              socket, item.structure_type, allow_auto_structure_type);
      signature.outputs.add({item.name, stype, structure_type});
    }
  }
  return signature;
}

ClosureSignature ClosureSignature::from_closure_to_list_node(const bNode &node)
{
  BLI_assert(node.is_type("GeometryNodeClosureToList"_ustr));
  const auto &storage = *static_cast<const GeometryNodeClosureToList *>(node.storage);
  ClosureSignature signature;
  signature.inputs.add({.key = "Index",
                        .type = bke::node_socket_type_find("NodeSocketInt"_ustr),
                        .structure_type = NodeSocketInterfaceStructureType::Single});
  for (const int i : IndexRange(storage.items_num)) {
    const GeometryNodeClosureToListItem &item = storage.items[i];
    const auto type = eNodeSocketDatatype(item.socket_type);
    if (const bke::bNodeSocketType *stype = bke::node_socket_type_find_static(type)) {
      signature.outputs.add(
          {.key = item.name,
           .type = stype,
           .structure_type = NodeSocketInterfaceStructureType(item.structure_type)});
    }
  }
  return signature;
}

bool LinkedClosureSignatures::has_type_definition() const
{
  for (const Item &item : this->items) {
    if (item.define_signature) {
      return true;
    }
  }
  return false;
}

std::optional<ClosureSignature> LinkedClosureSignatures::get_merged_signature() const
{
  ClosureSignature signature;
  for (const Item &src_signature : this->items) {
    for (const ClosureSignature::Item &item : src_signature.signature.inputs) {
      if (!signature.inputs.add(item)) {
        const ClosureSignature::Item &existing_item = *signature.inputs.lookup_key_ptr_as(
            item.key);
        if (existing_item.type->type != item.type->type) {
          return std::nullopt;
        }
        if (existing_item.structure_type != item.structure_type) {
          const_cast<ClosureSignature::Item &>(existing_item).structure_type =
              NodeSocketInterfaceStructureType::Dynamic;
        }
      }
    }
    for (const ClosureSignature::Item &item : src_signature.signature.outputs) {
      if (!signature.outputs.add(item)) {
        const ClosureSignature::Item &existing_item = *signature.outputs.lookup_key_ptr_as(
            item.key);
        if (existing_item.type->type != item.type->type) {
          return std::nullopt;
        }
        if (existing_item.structure_type != item.structure_type) {
          const_cast<ClosureSignature::Item &>(existing_item).structure_type =
              NodeSocketInterfaceStructureType::Dynamic;
        }
      }
    }
  }
  return signature;
}

std::shared_ptr<ClosureSignature> ClosureSignature::from_builtin(const ClosureSocketValueType type)
{
  switch (type) {
    case ClosureSocketValueType::None: {
      return {};
    }
    case ClosureSocketValueType::FloatCurve: {
      static std::shared_ptr<nodes::ClosureSignature> signature = []() {
        std::shared_ptr<nodes::ClosureSignature> signature =
            std::make_shared<nodes::ClosureSignature>();
        const bke::bNodeSocketType *float_socket_type = bke::node_socket_type_find_static(
            SOCK_FLOAT);
        signature->inputs.add({"Value", float_socket_type});
        signature->outputs.add({"Value", float_socket_type});
        return signature;
      }();
      return signature;
    }
    case ClosureSocketValueType::VectorCurves: {
      static std::shared_ptr<nodes::ClosureSignature> signature = []() {
        std::shared_ptr<nodes::ClosureSignature> signature =
            std::make_shared<nodes::ClosureSignature>();
        const bke::bNodeSocketType *vector_socket_type = bke::node_socket_type_find_static(
            SOCK_VECTOR);
        signature->inputs.add({"Value", vector_socket_type});
        signature->outputs.add({"Value", vector_socket_type});
        return signature;
      }();
      return signature;
    }
    case ClosureSocketValueType::RGBCurves: {
      static std::shared_ptr<nodes::ClosureSignature> signature = []() {
        std::shared_ptr<nodes::ClosureSignature> signature =
            std::make_shared<nodes::ClosureSignature>();
        const bke::bNodeSocketType *color_socket_type = bke::node_socket_type_find_static(
            SOCK_RGBA);
        signature->inputs.add({"Value", color_socket_type});
        signature->outputs.add({"Value", color_socket_type});
        return signature;
      }();
      return signature;
    }
    case ClosureSocketValueType::ColorRamp: {
      static std::shared_ptr<nodes::ClosureSignature> signature = []() {
        std::shared_ptr<nodes::ClosureSignature> signature =
            std::make_shared<nodes::ClosureSignature>();
        const bke::bNodeSocketType *float_socket_type = bke::node_socket_type_find_static(
            SOCK_FLOAT);
        const bke::bNodeSocketType *color_socket_type = bke::node_socket_type_find_static(
            SOCK_RGBA);
        signature->inputs.add({"Value", float_socket_type});
        signature->outputs.add({"Value", color_socket_type});
        return signature;
      }();
      return signature;
    }
  }
  return {};
}

class ClosureLazyFunctionForMultiFunction : public lf::LazyFunction {
 private:
  const ClosureSignature &closure_signature_;
  std::shared_ptr<mf::MultiFunction> multi_function_;
  ClosureFunctionIndices indices_;

 public:
  ClosureLazyFunctionForMultiFunction(const ClosureSignature &closure_signature,
                                      std::shared_ptr<mf::MultiFunction> multi_function)
      : closure_signature_(closure_signature), multi_function_(multi_function)
  {
    debug_name_ = "Closure Multi Function";
    /* Add main inputs and outputs. */
    for (const int param_i : multi_function->param_indices()) {
      const mf::ParamType param_type = multi_function->param_type(param_i);
      const StringRefNull param_name = multi_function->param_name(param_i);
      switch (param_type.category()) {
        case mf::ParamCategory::SingleInput: {
          inputs_.append_as(
              param_name.c_str(), CPPType::get<bke::SocketValueVariant>(), lf::ValueUsage::Used);
          break;
        }
        case mf::ParamCategory::SingleOutput: {
          outputs_.append_as(param_name.c_str(), CPPType::get<bke::SocketValueVariant>());
          break;
        }
        default: {
          /* Not supported yet. */
          BLI_assert_unreachable();
          break;
        }
      }
    }
    indices_.inputs.main = inputs_.index_range();
    indices_.outputs.main = outputs_.index_range();

    /* Add output usage inputs.*/
    for (const int param_i : multi_function->param_indices()) {
      const mf::ParamType param_type = multi_function->param_type(param_i);
      if (param_type.category() != mf::ParamCategory::SingleOutput) {
        continue;
      }
      inputs_.append_as("Usage", CPPType::get<bool>(), lf::ValueUsage::Unused);
    }
    indices_.inputs.output_usages = inputs_.index_range().drop_front(indices_.inputs.main.size());

    /* Add input usage outputs.*/
    for (const int param_i : multi_function->param_indices()) {
      const mf::ParamType param_type = multi_function->param_type(param_i);
      if (param_type.category() != mf::ParamCategory::SingleInput) {
        continue;
      }
      outputs_.append_as("Usage", CPPType::get<bool>());
    }
    indices_.outputs.input_usages = outputs_.index_range().drop_front(
        indices_.outputs.main.size());
  }

  ClosureFunctionIndices indices() const
  {
    return indices_;
  }

  void execute_impl(lf::Params &params, const lf::Context & /*context*/) const override
  {
    Vector<bke::SocketValueVariant *> input_values;
    Vector<bke::SocketValueVariant *> output_values;

    for (const int i : indices_.outputs.input_usages) {
      params.set_output(i, true);
    }

    for (const int i : indices_.inputs.main) {
      input_values.append(&params.get_input<bke::SocketValueVariant>(i));
    }
    for (const int i : indices_.outputs.main) {
      output_values.append(new (params.get_output_data_ptr(i)) bke::SocketValueVariant());
    }

    std::string error_message;
    if (!execute_multi_function_on_value_variant(*multi_function_,
                                                 multi_function_,
                                                 input_values,
                                                 output_values,
                                                 nullptr,
                                                 error_message))
    {
      for (const int i : indices_.outputs.main.index_range()) {
        std::destroy_at(output_values[i]);
        construct_socket_default_value(*closure_signature_.outputs[i].type, output_values[i]);
      }
    }

    for (const int i : indices_.outputs.main) {
      params.output_set(i);
    }
  }
};

ClosurePtr Closure::from_multi_function(std::shared_ptr<ClosureSignature> signature,
                                        std::shared_ptr<mf::MultiFunction> multi_function,
                                        Vector<bke::SocketValueVariant> default_input_values,
                                        std::optional<ClosureSourceLocation> source_location,
                                        std::shared_ptr<ClosureEvalLog> eval_log,
                                        std::unique_ptr<ResourceScope> scope)
{
  if (!scope) {
    scope = std::make_unique<ResourceScope>();
  }
  const auto &lazy_function = scope->construct<ClosureLazyFunctionForMultiFunction>(
      *signature, std::move(multi_function));
  return ClosurePtr(MEM_new<Closure>(__func__,
                                     std::move(signature),
                                     std::move(scope),
                                     lazy_function,
                                     lazy_function.indices(),
                                     std::move(default_input_values),
                                     std::move(source_location),
                                     std::move(eval_log),
                                     Vector<const bke::SocketValueVariant *>{}));
}

}  // namespace blender::nodes
