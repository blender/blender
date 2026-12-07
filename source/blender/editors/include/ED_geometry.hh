/* SPDX-FileCopyrightText: 2020 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup editors
 */

#pragma once

#include <string>

#include "BLI_generic_pointer.hh"
#include "BLI_string_ref.hh"

#include "BKE_screen.hh"

namespace blender {

struct ReportList;
struct PointerRNA;
struct PropertyRNA;
class AttributeOwner;
namespace bke {
enum class AttrDomain : int8_t;
enum class AttrType : int16_t;
class MutableAttributeAccessor;
}  // namespace bke
namespace nodes::eval_log {
class NodesEvalLog;
}
namespace rna {
class StructBuilder;
}

namespace ed::geometry {

/* -------------------------------------------------------------------- */
/** \name Attribute Value RNA Property Helpers
 *
 * Functions to make it easier to register RNA properties for the various attribute types and
 * retrieve/set their values.
 * \{ */

StringRefNull rna_property_name_for_type(bke::AttrType type);
PropertyRNA *rna_property_for_type(PointerRNA &ptr, const bke::AttrType type);
void register_rna_properties_for_attribute_types(rna::StructBuilder srna);
GPointer rna_property_for_attribute_type_retrieve_value(PointerRNA &ptr,
                                                        const bke::AttrType type,
                                                        void *buffer);
void rna_property_for_attribute_type_set_value(PointerRNA &ptr, PropertyRNA &prop, GPointer value);
bool attribute_set_poll(bContext &C, const ID &object_data);

/** \} */

void operatortypes_geometry();

/**
 * Re-register all operator types for node tool assets and local node groups. This process
 * unregisters old operators.
 */
void register_node_group_operators(const bContext &C);
void ui_template_node_operator_registration_errors(ui::Layout &layout, StringRefNull idname_py);

/**
 * Convert an attribute with the given name to a new type and domain.
 * The attribute must already exist.
 *
 * \note Does not support meshes in edit mode.
 */
bool convert_attribute(AttributeOwner &owner,
                       bke::MutableAttributeAccessor attributes,
                       StringRef name,
                       bke::AttrDomain dst_domain,
                       bke::AttrType dst_type,
                       ReportList *reports);

struct GeoOperatorLog {
  std::string node_group_name;
  std::unique_ptr<nodes::eval_log::NodesEvalLog> log;

  GeoOperatorLog() = default;
  ~GeoOperatorLog();
};

const GeoOperatorLog &node_group_operator_static_eval_log();
/**
 * Free the logged values, which have to be freed before the GPU back-end exits because logged
 * geometry can store attribute values on the GPU.
 */
void node_group_operator_static_eval_log_free();

MenuType node_group_operator_assets_menu();
MenuType node_group_operator_assets_menu_unassigned();

void ui_template_node_operator_asset_menu_items(ui::Layout &layout,
                                                const bContext &C,
                                                StringRef path);
void ui_template_node_operator_asset_root_items(ui::Layout &layout, const bContext &C);

}  // namespace ed::geometry
}  // namespace blender
