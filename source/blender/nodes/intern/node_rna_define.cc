/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup nodes
 */

#include "NOD_rna_define.hh"

namespace blender::nodes {

const EnumPropertyItem *enum_items_filter(const EnumPropertyItem *original_item_array,
                                          FunctionRef<bool(const EnumPropertyItem &item)> fn)
{
  EnumPropertyItem *item_array = nullptr;
  int items_len = 0;

  for (const EnumPropertyItem *item = original_item_array; item->identifier != nullptr; item++) {
    if (fn(*item)) {
      RNA_enum_item_add(&item_array, &items_len, item);
    }
  }

  RNA_enum_item_end(&item_array, &items_len);
  return item_array;
}

rna::EnumPropertyBuilder RNA_def_node_enum(StructRNA *srna,
                                           const char *identifier,
                                           const char *ui_name,
                                           const char *ui_description,
                                           const EnumPropertyItem *static_items,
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
    prop.clear_flag(PROP_ANIMATABLE).update(rna_Node_socket_update);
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
    prop.clear_flag(PROP_ANIMATABLE);
  }
  prop.update(NC_NODE | NA_EDITED, rna_Node_socket_update);
  return prop;
}

}  // namespace blender::nodes
