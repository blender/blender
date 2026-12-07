/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup nodes
 */

#include <fmt/format.h>

#include "BLI_listbase.hh"
#include "BLI_string.hh"

#include "NOD_compositor_nodes_srna.hh"
#include "NOD_socket.hh"

#include "DNA_node_types.h"
#include "DNA_sequence_types.h"

#include "BKE_idprop.hh"
#include "BKE_node_runtime.hh"

#include "SEQ_iterator.hh"
#include "SEQ_sequencer.hh"

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_prototypes.hh"

namespace blender::nodes {

static constexpr EnumPropertyItem input_type_item_fallback = {
    int(CompositorNodesInputType::Fallback), "FALLBACK", 0, "Fallback", "Fallback"};
static constexpr EnumPropertyItem input_type_item_value = {
    int(CompositorNodesInputType::Value), "VALUE", 0, "Value", "Pass a single value"};

static const EnumPropertyItem compositor_nodes_input_type_items_fallback_data[] = {
    input_type_item_fallback,
};

const Span<EnumPropertyItem> compositor_nodes_input_type_items_fallback =
    compositor_nodes_input_type_items_fallback_data;

static const EnumPropertyItem compositor_nodes_input_type_items_value_data[] = {
    input_type_item_value,
};

const Span<EnumPropertyItem> compositor_nodes_input_type_items_value =
    compositor_nodes_input_type_items_value_data;

struct CompositorNodesSrnaContext {
  StructRNA *properties_struct;
  StructPathFunc path_func;
};

static std::pair<const Strip *, const StripModifierData *>
find_strip_and_modifier_data_from_system_property(const PointerRNA *ptr)
{
  if (const auto modifier = RNA_struct_search_closest_ancestor_by_type(ptr, RNA_StripModifier)) {
    if (const auto strip = RNA_struct_search_closest_ancestor_by_type(ptr, RNA_Strip)) {
      return {static_cast<const Strip *>(strip->data),
              static_cast<const StripModifierData *>(modifier->data)};
    }
  }
  const Scene *sequencer_scene = id_cast<const Scene *>(ptr->owner_id);
  const Editing *ed = seq::editing_get(sequencer_scene);
  BLI_assert(ed);
  for (Strip *strip : seq::query_all_strips_recursive(&ed->seqbase)) {
    for (StripModifierData &md : strip->modifiers) {
      bool found = false;
      IDP_foreach_property(md.system_properties, {}, [&](IDProperty *id_prop) {
        if (id_prop == ptr->data) {
          found = true;
        }
      });
      if (found) {
        return {strip, &md};
      }
    }
  }
  return {};
}

static const Strip *find_effect_strip_from_system_property(const PointerRNA *ptr)
{
  if (const auto strip = RNA_struct_search_closest_ancestor_by_type(ptr, RNA_Strip)) {
    return static_cast<const Strip *>(strip->data);
  }
  const Scene *sequencer_scene = id_cast<const Scene *>(ptr->owner_id);
  const Editing *ed = seq::editing_get(sequencer_scene);
  BLI_assert(ed);
  for (Strip *strip : seq::query_all_strips_recursive(&ed->seqbase)) {
    if (strip->type != STRIP_TYPE_COMPOSITOR || strip->effectdata == nullptr) {
      continue;
    }
    const auto *comp = static_cast<const CompositorEffectVars *>(strip->effectdata);
    bool found = false;
    IDP_foreach_property(comp->system_properties, {}, [&](IDProperty *id_prop) {
      if (id_prop == ptr->data) {
        found = true;
      }
    });
    if (found) {
      return strip;
    }
  }
  return nullptr;
}

static std::optional<std::string> rna_CompositorNodesModifierPropertyInput_path(
    const PointerRNA *ptr)
{
  StructRNA *srna = ptr->type;
  const char *identifier = RNA_struct_identifier(srna);
  const auto [strip, smd] = find_strip_and_modifier_data_from_system_property(ptr);
  BLI_assert(strip && smd);
  std::string strip_name_esc = BLI_str_escape(strip->name + 2);
  std::string modifier_name_esc = BLI_str_escape(smd->name);
  return fmt::format("sequence_editor.strips_all[\"{}\"].modifiers[\"{}\"].properties.inputs.{}",
                     strip_name_esc,
                     modifier_name_esc,
                     identifier);
}

static std::optional<std::string> rna_CompositorNodesEffectPropertyInput_path(
    const PointerRNA *ptr)
{
  StructRNA *srna = ptr->type;
  const char *identifier = RNA_struct_identifier(srna);
  const Strip *strip = find_effect_strip_from_system_property(ptr);
  BLI_assert(strip);
  std::string strip_name_esc = BLI_str_escape(strip->name + 2);
  return fmt::format(
      "sequence_editor.strips_all[\"{}\"].properties.inputs.{}", strip_name_esc, identifier);
}

static StructRNA *get_input_socket_struct_rna(const bNodeTree &tree,
                                              const bNodeTreeInterfaceSocket &socket,
                                              const CompositorNodesSrnaContext &context,
                                              GeneratedTreeSrnaData &r_generated)
{
  const bke::bNodeSocketType &stype = socket.socket_typeinfo();
  const StringRefNull srna_identifier = r_generated.scope.allocator().copy_string(
      socket.identifier);

  rna::StructBuilder srna = rna::add_struct(
      r_generated.generated_rna, srna_identifier.c_str(), RNA_PropertyGroup);
  srna.path_func(context.path_func);
  if (stype.make_compositor_nodes_input_srna) {
    stype.make_compositor_nodes_input_srna(tree, srna, socket, r_generated);
  }

  return srna;
}

static StructRNA *create_inputs_srna(const bNodeTree &tree,
                                     const CompositorNodesSrnaContext &context,
                                     GeneratedTreeSrnaData &r_generated)
{
  rna::StructBuilder srna = rna::add_struct(
      r_generated.generated_rna, "CompositorNodesInterfaceInputs", RNA_PropertyGroup);

  for (const bNodeTreeInterfaceSocket *socket : tree.interface_inputs()) {
    StructRNA *socket_srna = get_input_socket_struct_rna(tree, *socket, context, r_generated);
    if (!socket_srna) {
      continue;
    }
    const StringRefNull identifier = r_generated.scope.allocator().copy_string(socket->identifier);
    srna.add_pointer(identifier.c_str()).struct_type(socket_srna).label(socket->name().c_str());
  }

  return srna;
}

static StructRNA *create_panels_srna(const bNodeTree &tree, GeneratedTreeSrnaData &r_generated)
{
  rna::StructBuilder srna = rna::add_struct(
      r_generated.generated_rna, "CompositorNodesInterfacePanels", RNA_PropertyGroup);

  LinearAllocator<> &allocator = r_generated.scope.allocator();

  tree.ensure_interface_cache();
  for (const bNodeTreeInterfaceItem *item : tree.interface_items()) {
    if (item->item_type != NodeTreeInterfaceItemType::Panel) {
      continue;
    }
    const auto &panel = *reinterpret_cast<const bNodeTreeInterfacePanel *>(item);
    const StringRefNull identifier = allocator.copy_string(
        fmt::format("open_{}", panel.identifier));
    srna.add_bool(identifier.c_str())
        .label("Is Open")
        .default_value(!(panel.flag & NODE_INTERFACE_PANEL_DEFAULT_CLOSED))
        .no_deg_update();
  }

  return srna;
}

static std::shared_ptr<GeneratedTreeSrnaData> create_compositor_nodes_rna(
    const bNodeTree &tree, const CompositorNodesSrnaContext &context)
{
  auto generated = std::make_unique<GeneratedTreeSrnaData>();
  tree.ensure_interface_cache();

  rna::StructBuilder srna = rna::add_struct(
      generated->generated_rna, "CompositorNodesInterface", context.properties_struct);
  generated->properties_struct = srna;

  StructRNA *inputs_srna = create_inputs_srna(tree, context, *generated);
  /* Note: We don't generate any srna for the outputs because they are unused by the compositor. */
  StructRNA *panels_srna = create_panels_srna(tree, *generated);

  srna.add_pointer("inputs")
      .struct_type(inputs_srna)
      .label("Inputs")
      .description("Settings for input sockets")
      .overridable_library();
  srna.add_pointer("panels")
      .struct_type(panels_srna)
      .label("Panels")
      .description("Settings for panels")
      .overridable_library();

  return generated;
}

std::shared_ptr<GeneratedTreeSrnaData> create_compositor_nodes_rna_for_strip_modifier(
    const bNodeTree &tree)
{
  const CompositorNodesSrnaContext context{RNA_SequencerCompositorModifierProperties,
                                           rna_CompositorNodesModifierPropertyInput_path};
  return create_compositor_nodes_rna(tree, context);
}

std::shared_ptr<GeneratedTreeSrnaData> create_compositor_nodes_rna_for_effect(
    const bNodeTree &tree)
{
  const CompositorNodesSrnaContext context{RNA_SequencerCompositorEffectProperties,
                                           rna_CompositorNodesEffectPropertyInput_path};
  return create_compositor_nodes_rna(tree, context);
}

}  // namespace blender::nodes
