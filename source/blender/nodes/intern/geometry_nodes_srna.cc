/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup nodes
 */

#include <fmt/format.h>

#include "BLI_listbase.hh"
#include "BLI_string.hh"
#include "BLI_ustring.hh"

#include "DEG_depsgraph.hh"

#include "NOD_geometry_nodes_srna.hh"
#include "NOD_socket.hh"

#include "DNA_modifier_types.h"
#include "DNA_node_types.h"

#include "BKE_idprop.hh"
#include "BKE_node_runtime.hh"

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_prototypes.hh"

#include "PRF_profile.hh"

namespace blender::nodes {

static constexpr EnumPropertyItem input_type_item_fallback = {
    int(GeometryNodesInputType::Fallback), "FALLBACK", 0, "Fallback", "Fallback"};
static constexpr EnumPropertyItem input_type_item_value = {
    int(GeometryNodesInputType::Value), "VALUE", 0, "Value", "Pass a single value"};
static constexpr EnumPropertyItem input_type_item_attribute = {
    int(GeometryNodesInputType::Attribute), "ATTRIBUTE", 0, "Attribute", "Pass an attribute"};
static constexpr EnumPropertyItem input_type_item_layer = {
    int(GeometryNodesInputType::Layer), "LAYER", 0, "Layer", "Pass a layer selection"};
static constexpr EnumPropertyItem input_type_item_builtin_closure = {
    int(GeometryNodesInputType::BuiltinClosure),
    "BUILTIN_CLOSURE",
    0,
    "Built-in Closure",
    "Pass a built-in closure (like a curve mapping or color ramp)"};

static const EnumPropertyItem geometry_nodes_input_type_items_fallback_data[] = {
    input_type_item_fallback,
};

const Span<EnumPropertyItem> geometry_nodes_input_type_items_fallback =
    geometry_nodes_input_type_items_fallback_data;

static const EnumPropertyItem geometry_nodes_input_type_items_value_data[] = {
    input_type_item_value,
};

const Span<EnumPropertyItem> geometry_nodes_input_type_items_value =
    geometry_nodes_input_type_items_value_data;

static const EnumPropertyItem geometry_nodes_input_type_items_value_or_attribute_data[] = {
    input_type_item_value,
    input_type_item_attribute,
};

const Span<EnumPropertyItem> geometry_nodes_input_type_items_value_or_attribute =
    geometry_nodes_input_type_items_value_or_attribute_data;

static const EnumPropertyItem geometry_nodes_input_type_items_value_or_attribute_or_layer_data[] =
    {
        input_type_item_value,
        input_type_item_attribute,
        input_type_item_layer,
};

const Span<EnumPropertyItem> geometry_nodes_input_type_items_value_or_attribute_or_layer =
    geometry_nodes_input_type_items_value_or_attribute_or_layer_data;

static const EnumPropertyItem geometry_nodes_input_type_items_fallback_or_builtin_closure_data[] =
    {
        input_type_item_fallback,
        input_type_item_builtin_closure,
};

const Span<EnumPropertyItem> geometry_nodes_input_type_items_fallback_or_builtin_closure =
    geometry_nodes_input_type_items_fallback_or_builtin_closure_data;

static const ModifierData *find_modifier_data_from_system_property(const PointerRNA *ptr)
{
  for (const AncestorPointerRNA &ancestor : ptr->ancestors) {
    if (RNA_struct_is_a(ancestor.type, RNA_Modifier)) {
      return static_cast<const ModifierData *>(ancestor.data);
    }
  }
  const Object *object = id_cast<const Object *>(ptr->owner_id);
  for (const ModifierData &md : object->modifiers) {
    bool found = false;
    IDP_foreach_property(md.system_properties, {}, [&](IDProperty *id_prop) {
      if (id_prop == ptr->data) {
        found = true;
      }
    });
    if (found) {
      return &md;
    }
  }
  return nullptr;
}

static std::optional<std::string> rna_NodesModifierPropertyInput_path(const PointerRNA *ptr)
{
  StructRNA *srna = ptr->type;
  const char *identifier = RNA_struct_identifier(srna);
  const ModifierData *md = find_modifier_data_from_system_property(ptr);
  std::string name_esc = BLI_str_escape(md->name);
  return fmt::format("modifiers[\"{}\"].properties.inputs.{}", name_esc, identifier);
}

static StructRNA *get_input_socket_struct_rna(const bNodeTree &tree,
                                              const bNodeTreeInterfaceSocket &socket,
                                              GeneratedTreeSrnaData &r_generated)
{
  const bke::bNodeSocketType &stype = socket.socket_typeinfo();
  rna::StructBuilder srna = rna::add_struct(
      r_generated.generated_rna, UString(socket.identifier), RNA_PropertyGroup);
  srna.path_func(rna_NodesModifierPropertyInput_path);
  if (stype.make_geometry_nodes_input_srna) {
    stype.make_geometry_nodes_input_srna(tree, srna, socket, r_generated);
  }

  return srna;
}

static StructRNA *create_inputs_srna(const bNodeTree &tree, GeneratedTreeSrnaData &r_generated)
{
  rna::StructBuilder srna = rna::add_struct(
      r_generated.generated_rna, "GeometryNodesInterfaceInputs", RNA_PropertyGroup);

  for (const bNodeTreeInterfaceSocket *socket : tree.interface_inputs()) {
    StructRNA *socket_srna = get_input_socket_struct_rna(tree, *socket, r_generated);
    if (!socket_srna) {
      continue;
    }
    srna.add_pointer(UString(socket->identifier))
        .struct_type(socket_srna)
        .label(socket->name().c_str())
        .overridable_library();
  }

  return srna;
}

static std::optional<std::string> rna_NodesModifierPropertyOutput_path(const PointerRNA *ptr)
{
  StructRNA *srna = ptr->type;
  const char *identifier = RNA_struct_identifier(srna);
  const ModifierData *md = find_modifier_data_from_system_property(ptr);
  std::string name_esc = BLI_str_escape(md->name);
  return fmt::format("modifiers[\"{}\"].properties.outputs.{}", name_esc, identifier);
}

void geometry_nodes_property_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
}

static StructRNA *create_outputs_srna(const bNodeTree &tree, GeneratedTreeSrnaData &r_generated)
{
  rna::StructBuilder srna = rna::add_struct(
      r_generated.generated_rna, "GeometryNodesInterfaceOutputs", RNA_PropertyGroup);

  LinearAllocator<> &allocator = r_generated.scope.allocator();

  for (const bNodeTreeInterfaceSocket *output : tree.interface_outputs()) {
    const bke::bNodeSocketType *socket_type = bke::node_socket_type_find(output->socket_type);
    if (!nodes::socket_type_supports_attributes(socket_type->type)) {
      continue;
    }

    const UString identifier(output->identifier);
    const StringRefNull name = allocator.copy_string(output->name());
    const StringRefNull description = allocator.copy_string(output->description());
    const StringRefNull default_value = allocator.copy_string(output->default_attribute_name);

    rna::StructBuilder output_srna = rna::add_struct(
        r_generated.generated_rna, identifier, RNA_PropertyGroup);
    output_srna.path_func(rna_NodesModifierPropertyOutput_path);
    output_srna.add_string("attribute_name")
        .label(name.c_str())
        .description(description.c_str())
        .default_value(default_value.is_empty() ? nullptr : default_value.c_str())
        .force_geometry_eval()
        .update(geometry_nodes_property_update)
        .overridable_library();
    srna.add_pointer(identifier)
        .struct_type(output_srna)
        .label(name.c_str())
        .overridable_library();
  }

  return srna;
}

static StructRNA *create_panels_srna(const bNodeTree &tree, GeneratedTreeSrnaData &r_generated)
{
  rna::StructBuilder srna = rna::add_struct(
      r_generated.generated_rna, "GeometryNodesInterfacePanels", RNA_PropertyGroup);

  tree.ensure_interface_cache();
  for (const bNodeTreeInterfaceItem *item : tree.interface_items()) {
    if (item->item_type != NodeTreeInterfaceItemType::Panel) {
      continue;
    }
    const auto &panel = *reinterpret_cast<const bNodeTreeInterfacePanel *>(item);
    srna.add_bool(UString(fmt::format("open_{}", panel.identifier)))
        .label("Is Open")
        .default_value(!(panel.flag & NODE_INTERFACE_PANEL_DEFAULT_CLOSED))
        .no_deg_update();
  }

  return srna;
}

std::shared_ptr<GeneratedTreeSrnaData> create_geometry_nodes_rna_for_modifier(
    const bNodeTree &tree)
{
  PRF_scope(ProfileCategory::Core);
  auto generated = std::make_unique<GeneratedTreeSrnaData>();
  tree.ensure_interface_cache();

  rna::StructBuilder srna = rna::add_struct(
      generated->generated_rna, "GeometryNodesModifierInterface", RNA_NodesModifierProperties);
  generated->properties_struct = srna;

  StructRNA *inputs_srna = create_inputs_srna(tree, *generated);
  StructRNA *outputs_srna = create_outputs_srna(tree, *generated);
  StructRNA *panels_srna = create_panels_srna(tree, *generated);

  srna.add_pointer("inputs")
      .struct_type(inputs_srna)
      .label("Inputs")
      .description("Settings for input sockets")
      .overridable_library();
  srna.add_pointer("outputs")
      .struct_type(outputs_srna)
      .label("Outputs")
      .description("Settings for output sockets")
      .overridable_library();
  srna.add_pointer("panels")
      .struct_type(panels_srna)
      .label("Panels")
      .description("Settings for panels")
      .overridable_library();

  return generated;
}

}  // namespace blender::nodes
