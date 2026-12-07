/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup RNA
 */

#include "RNA_types.hh"

namespace blender {

class AttributeOwner;

struct PointerRNA;
struct PropertyRNA;
struct bContext;
namespace bke {
struct bNodeTreeType;
struct bNodeSocketType;
struct RuntimeNodeEnumItems;

}  // namespace bke

/* Types */
#define DEF_ENUM(id) extern const Span<EnumPropertyItem> id;
#include "RNA_enum_items.hh"

extern Span<EnumPropertyItem> rna_enum_attribute_domain_itemf(const AttributeOwner &owner,
                                                              bool include_instances,
                                                              Vector<EnumPropertyItem> &r_items);

/**
 * For ID filters (#FILTER_ID_AC, #FILTER_ID_AR, ...) an int isn't enough. This version allows 64
 * bit integers. So can't use the regular #EnumPropertyItem. Would be nice if RNA supported this
 * itself.
 *
 * Meant to be used with #rna::BoolPropertyBuilder::sdna() which supports 64 bit flags as well.
 */
struct IDFilterEnumPropertyItem {
  const uint64_t flag;
  const char *identifier;
  const int icon;
  const char *name;
  const char *description;
};
extern const IDFilterEnumPropertyItem rna_enum_id_type_filter_items[];

/* API calls */
int rna_node_tree_idname_to_enum(const char *idname);
bke::bNodeTreeType *rna_node_tree_type_from_enum(int value);
Span<EnumPropertyItem> rna_node_tree_type_itemf(void *data,
                                                bool (*poll)(void *data, bke::bNodeTreeType *),
                                                Vector<EnumPropertyItem> &r_items);

int rna_node_socket_idname_to_enum(const char *idname);
bke::bNodeSocketType *rna_node_socket_type_from_enum(int value);
Span<EnumPropertyItem> rna_node_socket_type_itemf(void *data,
                                                  bool (*poll)(void *data, bke::bNodeSocketType *),
                                                  Vector<EnumPropertyItem> &r_items);

Span<EnumPropertyItem> rna_TransformOrientation_itemf(bContext *C,
                                                      PointerRNA *ptr,
                                                      PropertyRNA *prop,
                                                      Vector<EnumPropertyItem> &r_items);

/**
 * Generic functions, return an enum from library data, index is the position
 * in the linked list can add more for different types as needed.
 */
Span<EnumPropertyItem> RNA_action_itemf(bContext *C,
                                        PointerRNA *ptr,
                                        PropertyRNA *prop,
                                        Vector<EnumPropertyItem> &r_items);
#if 0
Span<EnumPropertyItem> RNA_action_local_itemf(bContext *C,
                                               PointerRNA *ptr,
                                               PropertyRNA *prop,
                                               Vector<EnumPropertyItem> &r_items);
#endif
Span<EnumPropertyItem> RNA_collection_itemf(bContext *C,
                                            PointerRNA *ptr,
                                            PropertyRNA *prop,
                                            Vector<EnumPropertyItem> &r_items);
Span<EnumPropertyItem> RNA_collection_local_itemf(bContext *C,
                                                  PointerRNA *ptr,
                                                  PropertyRNA *prop,
                                                  Vector<EnumPropertyItem> &r_items);
Span<EnumPropertyItem> RNA_image_itemf(bContext *C,
                                       PointerRNA *ptr,
                                       PropertyRNA *prop,
                                       Vector<EnumPropertyItem> &r_items);
Span<EnumPropertyItem> RNA_image_local_itemf(bContext *C,
                                             PointerRNA *ptr,
                                             PropertyRNA *prop,
                                             Vector<EnumPropertyItem> &r_items);
Span<EnumPropertyItem> RNA_scene_itemf(bContext *C,
                                       PointerRNA *ptr,
                                       PropertyRNA *prop,
                                       Vector<EnumPropertyItem> &r_items);
Span<EnumPropertyItem> RNA_scene_without_sequencer_scene_itemf(bContext *C,
                                                               PointerRNA *ptr,
                                                               PropertyRNA *prop,
                                                               Vector<EnumPropertyItem> &r_items);
Span<EnumPropertyItem> RNA_scene_local_itemf(bContext *C,
                                             PointerRNA *ptr,
                                             PropertyRNA *prop,
                                             Vector<EnumPropertyItem> &r_items);
Span<EnumPropertyItem> RNA_movieclip_itemf(bContext *C,
                                           PointerRNA *ptr,
                                           PropertyRNA *prop,
                                           Vector<EnumPropertyItem> &r_items);
Span<EnumPropertyItem> RNA_movieclip_local_itemf(bContext *C,
                                                 PointerRNA *ptr,
                                                 PropertyRNA *prop,
                                                 Vector<EnumPropertyItem> &r_items);
Span<EnumPropertyItem> RNA_mask_itemf(bContext *C,
                                      PointerRNA *ptr,
                                      PropertyRNA *prop,
                                      Vector<EnumPropertyItem> &r_items);
Span<EnumPropertyItem> RNA_mask_local_itemf(bContext *C,
                                            PointerRNA *ptr,
                                            PropertyRNA *prop,
                                            Vector<EnumPropertyItem> &r_items);

/* Non confirming, utility function. */
Span<EnumPropertyItem> RNA_enum_node_tree_types_itemf_impl(bContext *C,
                                                           Vector<EnumPropertyItem> &r_items);

Span<EnumPropertyItem> RNA_node_enum_definition_itemf(const bke::RuntimeNodeEnumItems &enum_items,
                                                      Vector<EnumPropertyItem> &r_items);

}  // namespace blender
