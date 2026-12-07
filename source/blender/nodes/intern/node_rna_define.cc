/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup nodes
 */

#include "NOD_rna_define.hh"

namespace blender::nodes {

Span<EnumPropertyItem> enum_items_filter(const Span<EnumPropertyItem> original_items,
                                         FunctionRef<bool(const EnumPropertyItem &item)> fn,
                                         Vector<EnumPropertyItem> &r_items)
{
  for (const EnumPropertyItem &item : original_items) {
    if (fn(item)) {
      r_items.append(item);
    }
  }
  return r_items;
}

rna::EnumPropertyBuilder RNA_def_node_enum(StructRNA *srna,
                                           const char *identifier,
                                           const char *ui_name,
                                           const char *ui_description,
                                           const Span<EnumPropertyItem> static_items,
                                           const EnumRNAAccessors accessors,
                                           std::optional<int> default_value,
                                           const EnumPropertyItemFunc item_func,
                                           const bool allow_animation)
{
  rna::EnumPropertyBuilder prop = rna::StructBuilder(srna)
                                      .add_enum(identifier)
                                      .funcs(accessors.getter, accessors.setter, item_func)
                                      .items(static_items);
  if (default_value.has_value()) {
    prop.default_value(*default_value);
  }
  prop.label(ui_name).description(ui_description);
  if (allow_animation) {
    prop.update(rna_Node_update);
  }
  else {
    prop.animatable(false).update(rna_Node_socket_update);
  }
  prop.update(NC_NODE | NA_EDITED);
  return prop;
}

rna::BoolPropertyBuilder RNA_def_node_boolean(StructRNA *srna,
                                              const char *identifier,
                                              const char *ui_name,
                                              const char *ui_description,
                                              const BooleanRNAAccessors accessors,
                                              std::optional<bool> default_value,
                                              bool allow_animation)
{
  rna::BoolPropertyBuilder prop =
      rna::StructBuilder(srna).add_bool(identifier).funcs(accessors.getter, accessors.setter);
  if (default_value.has_value()) {
    prop.default_value(*default_value);
  }
  prop.label(ui_name).description(ui_description);
  if (!allow_animation) {
    prop.animatable(false);
  }
  prop.update(NC_NODE | NA_EDITED, rna_Node_socket_update);
  return prop;
}

}  // namespace blender::nodes
