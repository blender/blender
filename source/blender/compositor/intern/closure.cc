/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "DNA_node_types.h"

#include "BKE_lib_id.hh"

#include "RNA_access.hh"

#include "NOD_builtin_closure_trees.hh"

#include "COM_closure.hh"
#include "COM_result.hh"

namespace blender::compositor {

Closure::Closure(const bke::bNodeTreeZone &zone,
                 Map<std::string, Result *> captured_values,
                 const ComputeContext &compute_context)
    : zone(zone), compute_context(compute_context), captured_values(captured_values)
{
}

ClosurePtr Closure::create(const bke::bNodeTreeZone &zone,
                           Map<std::string, Result *> captured_values,
                           const ComputeContext &compute_context)
{
  return ClosurePtr(MEM_new<Closure>(__func__, zone, captured_values, compute_context));
}

ClosurePtr Closure::create_builtin(const bNodeSocketValueClosure &socket_value,
                                   const ComputeContext &compute_context)
{
  nodes::BuiltinClosureTree closure_tree;
  switch (ClosureSocketValueType(socket_value.type)) {
    case ClosureSocketValueType::None: {
      return {};
    }
    case ClosureSocketValueType::FloatCurve:
    case ClosureSocketValueType::VectorCurves:
    case ClosureSocketValueType::RGBCurves: {
      if (!socket_value.curve_mapping) {
        return {};
      }
      closure_tree = nodes::build_curve_mapping_closure_tree(
          *socket_value.curve_mapping, ClosureSocketValueType(socket_value.type), NTREE_COMPOSIT);
      break;
    }
    case ClosureSocketValueType::ColorRamp: {
      if (!socket_value.color_ramp) {
        return {};
      }
      closure_tree = nodes::build_color_ramp_closure_tree(*socket_value.color_ramp,
                                                          NTREE_COMPOSIT);
      break;
    }
  }
  Closure *closure = MEM_new<Closure>(
      __func__, *closure_tree.zone, Map<std::string, Result *>(), compute_context);
  closure->owned_tree = closure_tree.tree;
  return ClosurePtr(closure);
}

ClosurePtr Closure::create_builtin_from_properties(PointerRNA &input_ptr,
                                                   const bNodeTreeInterfaceSocket &socket,
                                                   const ComputeContext &compute_context)
{
  bNodeSocketValueClosure value = *static_cast<const bNodeSocketValueClosure *>(
      socket.socket_data);
  value.curve_mapping = nullptr;
  value.color_ramp = nullptr;
  if (RNA_struct_find_property(&input_ptr, "curve_mapping")) {
    value.curve_mapping = RNA_pointer_get(&input_ptr, "curve_mapping").data_as<CurveMapping>();
  }
  if (RNA_struct_find_property(&input_ptr, "color_ramp")) {
    value.color_ramp = RNA_pointer_get(&input_ptr, "color_ramp").data_as<ColorBand>();
  }
  return create_builtin(value, compute_context);
}

void Closure::delete_self()
{
  for (Result *result : captured_values.values()) {
    result->release();
    MEM_delete(result);
  }
  if (this->owned_tree) {
    BKE_id_free(nullptr, &this->owned_tree->id);
  }
  MEM_delete(this);
}

}  // namespace blender::compositor
