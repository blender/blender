/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup nodes
 */

#include "BKE_colorband.hh"
#include "BKE_colortools.hh"
#include "BKE_node.hh"
#include "BKE_node_runtime.hh"
#include "BKE_node_tree_update.hh"
#include "BKE_node_tree_zones.hh"

#include "BLI_listbase.hh"

#include "NOD_builtin_closure_trees.hh"
#include "NOD_geo_closure.hh"
#include "NOD_geometry_nodes_closure_signature.hh"
#include "NOD_socket.hh"

namespace blender::nodes {

static StringRefNull tree_idname_for_type(const eNodeTree_Type tree_type)
{
  switch (tree_type) {
    case NTREE_SHADER:
      return "ShaderNodeTree";
    case NTREE_COMPOSIT:
      return "CompositorNodeTree";
    default:
      BLI_assert_unreachable();
      return "ShaderNodeTree";
  }
}

BuiltinClosureNodeInfo get_builtin_closure_node_info(const ClosureSocketValueType type,
                                                     const eNodeTree_Type tree_type)
{
  switch (type) {
    case ClosureSocketValueType::FloatCurve: {
      /* At index zero, some of the nodes have a Factor input which is ignored. */
      return {"ShaderNodeFloatCurve"_ustr, 1};
    }
    case ClosureSocketValueType::VectorCurves: {
      return {"ShaderNodeVectorCurve"_ustr, 1};
    }
    case ClosureSocketValueType::RGBCurves: {
      if (tree_type == NTREE_COMPOSIT) {
        return {"CompositorNodeCurveRGB"_ustr, 0};
      }
      return {"ShaderNodeRGBCurve"_ustr, 1};
    }
    case ClosureSocketValueType::ColorRamp: {
      return {"ShaderNodeValToRGB"_ustr, 0};
    }
    case ClosureSocketValueType::None: {
      break;
    }
  }
  BLI_assert_unreachable();
  return {};
}

BuiltinClosureTree build_color_ramp_closure_tree(const ColorBand &color_ramp,
                                                 const eNodeTree_Type tree_type)
{
  bNodeTree &tree = *bke::node_tree_add_tree(
      nullptr, "Color Ramp Closure", tree_idname_for_type(tree_type));

  bNode &input_node = *bke::node_add_node(nullptr, tree, "NodeClosureInput"_ustr);
  bNode &output_node = *bke::node_add_node(nullptr, tree, "NodeClosureOutput"_ustr);
  static_cast<NodeClosureInput *>(input_node.storage)->output_node_id = output_node.identifier;
  const ClosureSignature &signature = *ClosureSignature::from_builtin(
      ClosureSocketValueType::ColorRamp);
  for (const ClosureSignature::Item &item : signature.inputs) {
    socket_items::add_item_with_socket_type_and_name<ClosureInputItemsAccessor>(
        tree, output_node, item.type->type, item.key.c_str());
  }
  for (const ClosureSignature::Item &item : signature.outputs) {
    socket_items::add_item_with_socket_type_and_name<ClosureOutputItemsAccessor>(
        tree, output_node, item.type->type, item.key.c_str());
  }
  update_node_declaration_and_sockets(tree, output_node);
  update_node_declaration_and_sockets(tree, input_node);

  const BuiltinClosureNodeInfo node_info = get_builtin_closure_node_info(
      ClosureSocketValueType::ColorRamp, tree_type);
  bNode &ramp_node = *bke::node_add_node(nullptr, tree, node_info.idname);
  BKE_colorband_copy_data(static_cast<ColorBand *>(ramp_node.storage), &color_ramp);

  bNodeSocket &ramp_value_input = *static_cast<bNodeSocket *>(
      BLI_findlink(&ramp_node.inputs, node_info.value_input_index));
  bke::node_add_link(tree, input_node, *input_node.outputs.first(), ramp_node, ramp_value_input);
  bke::node_add_link(
      tree, ramp_node, *ramp_node.outputs.first(), output_node, *output_node.inputs.first());

  BKE_ntree_update_without_main(tree);

  const bke::bNodeTreeZones &zones = *tree.zones();
  return {&tree, zones.get_zone_by_node(output_node.identifier)};
}

BuiltinClosureTree build_curve_mapping_closure_tree(const CurveMapping &curve_mapping,
                                                    const ClosureSocketValueType type,
                                                    const eNodeTree_Type tree_type)
{
  const BuiltinClosureNodeInfo node_info = get_builtin_closure_node_info(type, tree_type);

  bNodeTree &tree = *bke::node_tree_add_tree(
      nullptr, "Curve Closure", tree_idname_for_type(tree_type));

  bNode &input_node = *bke::node_add_node(nullptr, tree, "NodeClosureInput"_ustr);
  bNode &output_node = *bke::node_add_node(nullptr, tree, "NodeClosureOutput"_ustr);
  static_cast<NodeClosureInput *>(input_node.storage)->output_node_id = output_node.identifier;
  const ClosureSignature &signature = *ClosureSignature::from_builtin(type);
  for (const ClosureSignature::Item &item : signature.inputs) {
    socket_items::add_item_with_socket_type_and_name<ClosureInputItemsAccessor>(
        tree, output_node, item.type->type, item.key.c_str());
  }
  for (const ClosureSignature::Item &item : signature.outputs) {
    socket_items::add_item_with_socket_type_and_name<ClosureOutputItemsAccessor>(
        tree, output_node, item.type->type, item.key.c_str());
  }
  update_node_declaration_and_sockets(tree, output_node);
  update_node_declaration_and_sockets(tree, input_node);

  bNode &curve_node = *bke::node_add_node(nullptr, tree, node_info.idname);
  CurveMapping &node_curve_mapping = *static_cast<CurveMapping *>(curve_node.storage);
  BKE_curvemapping_free_data(&node_curve_mapping);
  BKE_curvemapping_copy_data(&node_curve_mapping, &curve_mapping);

  bNodeSocket &curve_value_input = *static_cast<bNodeSocket *>(
      BLI_findlink(&curve_node.inputs, node_info.value_input_index));
  bke::node_add_link(tree, input_node, *input_node.outputs.first(), curve_node, curve_value_input);
  bke::node_add_link(
      tree, curve_node, *curve_node.outputs.first(), output_node, *output_node.inputs.first());

  BKE_ntree_update_without_main(tree);

  const bke::bNodeTreeZones &zones = *tree.zones();
  return {&tree, zones.get_zone_by_node(output_node.identifier)};
}

}  // namespace blender::nodes
