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
#include "NOD_scene_compositor_effect_inputs_srna.hh"
#include "NOD_socket.hh"

#include "DNA_node_types.h"

#include "BKE_compositor.hh"
#include "BKE_node_runtime.hh"

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_prototypes.hh"

namespace blender::nodes {

static std::optional<std::string> rna_SceneCompositorEffectInputProperty_path(
    const PointerRNA *property_ptr)
{
  const char *identifier = RNA_struct_identifier(property_ptr->type);
  const SceneCompositorEffect *effect = bke::compositor::get_effect_from_property(*property_ptr);
  return fmt::format(
      "compositor_effects[\"{}\"].properties.inputs.{}", BLI_str_escape(effect->name), identifier);
}

static StructRNA *get_input_socket_struct_rna(const bNodeTree &node_group,
                                              const bNodeTreeInterfaceSocket &socket,
                                              GeneratedTreeSrnaData &r_generated)
{
  const bke::bNodeSocketType &stype = socket.socket_typeinfo();
  const StringRefNull srna_identifier = r_generated.scope.allocator().copy_string(
      socket.identifier);

  rna::StructBuilder srna = rna::add_struct(
      r_generated.generated_rna, srna_identifier.c_str(), RNA_PropertyGroup);
  srna.path_func(rna_SceneCompositorEffectInputProperty_path);
  if (stype.make_scene_compositor_effect_input_srna) {
    stype.make_scene_compositor_effect_input_srna(node_group, srna, socket, r_generated);
  }

  return srna;
}

static StructRNA *create_inputs_srna(const bNodeTree &node_group,
                                     GeneratedTreeSrnaData &r_generated)
{
  rna::StructBuilder srna = rna::add_struct(
      r_generated.generated_rna, "SceneCompositorEffectInterfaceInputs", RNA_PropertyGroup);

  node_group.ensure_interface_cache();
  for (const bNodeTreeInterfaceSocket *socket : node_group.interface_inputs()) {
    StructRNA *socket_srna = get_input_socket_struct_rna(node_group, *socket, r_generated);
    if (!socket_srna) {
      continue;
    }
    const StringRefNull identifier = r_generated.scope.allocator().copy_string(socket->identifier);
    srna.add_pointer(identifier.c_str())
        .struct_type(socket_srna)
        .label(socket->name().c_str())
        .overridable_library();
  }

  return srna;
}

static StructRNA *create_panels_srna(const bNodeTree &node_group,
                                     GeneratedTreeSrnaData &r_generated)
{
  rna::StructBuilder srna = rna::add_struct(
      r_generated.generated_rna, "SceneCompositorEffectInterfacePanels", RNA_PropertyGroup);

  LinearAllocator<> &allocator = r_generated.scope.allocator();

  node_group.ensure_interface_cache();
  for (const bNodeTreeInterfaceItem *item : node_group.interface_items()) {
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

std::shared_ptr<GeneratedTreeSrnaData> create_scene_compositor_effect_inputs_srna(
    const bNodeTree &node_group)
{
  std::unique_ptr<GeneratedTreeSrnaData> generated = std::make_unique<GeneratedTreeSrnaData>();

  rna::StructBuilder srna = rna::add_struct(generated->generated_rna,
                                            "SceneCompositorEffectInterface",
                                            RNA_SceneCompositorEffectProperties);
  generated->properties_struct = srna;

  StructRNA *inputs_srna = create_inputs_srna(node_group, *generated);
  StructRNA *panels_srna = create_panels_srna(node_group, *generated);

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

}  // namespace blender::nodes
