/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_dynamic_override_types.h"

#include "BLT_translation.hh"

#include "BKE_icons.hh"

#include "WM_api.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "DEG_depsgraph_build.hh"

#include "rna_internal.hh"

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "DNA_ID.h"

#  include "BKE_dynamic_override.hh"
#  include "BKE_idprop.hh"
#  include "BKE_main_invariants.hh"

#  include "DEG_depsgraph.hh"

#  include "WM_api.hh"

#  include "RNA_path.hh"

namespace blender {

static void DynamicOverrideRuleProperty_target_id_update(
    const DynamicOverrideRuleTargetFilter &target_filter)
{
  DEG_id_tag_update(target_filter.target_id, ID_RECALC_DYNAMIC_OVERRIDE);
  /* TODO: Fixme - which ones are needed? */
  DEG_id_tag_update(target_filter.target_id, ID_RECALC_SYNC_TO_EVAL);
  DEG_id_tag_update(target_filter.target_id, ID_RECALC_PARAMETERS);
  DEG_id_tag_update(target_filter.target_id, ID_RECALC_TRANSFORM);
}

// static void rna_DynamicOverrideRuleTargetFilterIDSingle_id_type__set(PointerRNA *ptr, int value)
// {
//   DynamicOverrideRuleTargetFilter *target_filter =
//   ptr->data_as<DynamicOverrideRuleTargetFilter>();

//   target_filter->id_type = value;

//   /* clear the id-block if the type is invalid */
//   if ((target_filter->target_id) && (GS(target_filter->target_id->name) !=
//   target_filter->id_type))
//   {
//     target_filter->target_id = nullptr;
//   }
// }

static void rna_DynamicOverrideRuleTargetFilterIDSingle_target_id__set(
    PointerRNA *ptr, PointerRNA value, struct ReportList * /*reports*/)
{
  DynamicOverrideRuleTargetFilter *target_filter = ptr->data_as<DynamicOverrideRuleTargetFilter>();
  if (target_filter->target_id) {
    /* The previous target ID also needs to be tagged for updates.
     * No need for any other tagging here, the regular update handling after calling this set
     * function will take care of the rest. */
    DynamicOverrideRuleProperty_target_id_update(*target_filter);
  }
  /* Cannot use `owner_id` here, it does not work with linked data (see note in #button_string_set,
   * above calls to #RNA_property_pointer_set). */
  target_filter->target_id = value.data_as<ID>();
}

static StructRNA *rna_DynamicOverrideRuleTargetFilterIDSingle_target_id__type(PointerRNA *ptr)
{
  DynamicOverrideRuleTargetFilter *target_filter = ptr->data_as<DynamicOverrideRuleTargetFilter>();
  return ID_code_to_RNA_type(target_filter->id_type);
}

bool rna_DynamicOverrideRuleTargetFilterIDSingle_target_id__poll(PointerRNA *ptr, PointerRNA value)
{
  DynamicOverrideRuleTargetFilter *target_filter = ptr->data_as<DynamicOverrideRuleTargetFilter>();
  return (GS(value.owner_id->name) == target_filter->id_type);
}

static StructRNA *rna_DynamicOverrideRuleTargetFilter__refine(PointerRNA *ptr)
{
  DynamicOverrideRuleTargetFilter *filter = ptr->data_as<DynamicOverrideRuleTargetFilter>();

  switch (filter->type) {
    case DynamicOverrideRuleTargetFilterType::IDSingle:
      return RNA_DynamicOverrideRuleTargetFilterIDSingle;
    case DynamicOverrideRuleTargetFilterType::Unknown:
      break;
  }
  return RNA_DynamicOverrideRuleTargetFilter;
}

void rna_DynamicOverrideRuleTargetFilter_relations__update(Main *bmain,
                                                           Scene * /*scene*/,
                                                           PointerRNA *ptr)
{
  DynamicOverrideRuleTargetFilter *target_filter = ptr->data_as<DynamicOverrideRuleTargetFilter>();
  if (target_filter->target_id) {
    DynamicOverrideRuleProperty_target_id_update(*target_filter);
  }
  DEG_relations_tag_update(bmain);
}

static std::optional<std::string> rna_DynamicOverrideRuleTargetFilter__path(const PointerRNA *ptr)
{
  auto ancestor = RNA_struct_search_closest_ancestor_by_type(ptr, RNA_DynamicOverrideRule);
  if (!ancestor) {
    return std::nullopt;
  }
  const DynamicOverrideRule *rule = static_cast<DynamicOverrideRule *>(ancestor->data);
  return fmt::format("rules[\"{}\"].target_filter", BLI_str_escape(rule->name));
}

static std::optional<std::string> rna_DynamicOverrideRuleProperty__path(const PointerRNA *ptr)
{
  auto ancestor = RNA_struct_search_closest_ancestor_by_type(ptr, RNA_DynamicOverrideRule);
  if (!ancestor) {
    return std::nullopt;
  }
  const DynamicOverrideRule *rule = static_cast<DynamicOverrideRule *>(ancestor->data);
  const DynamicOverrideRuleProperty *rule_prop = ptr->data_as<const DynamicOverrideRuleProperty>();
  return fmt::format("rules[\"{}\"].properties[\"{}\"]",
                     BLI_str_escape(rule->name),
                     BLI_str_escape(rule_prop->rna_path));
}

static void rna_DynamicOverrideRuleProperty__update(Main * /*bmain*/,
                                                    Scene * /*scene*/,
                                                    PointerRNA *ptr)
{
  auto ancestor = RNA_struct_search_closest_ancestor_by_type(ptr, RNA_DynamicOverrideRule);
  if (!ancestor) {
    return;
  }
  const DynamicOverrideRule *rule = static_cast<DynamicOverrideRule *>(ancestor->data);
  DynamicOverride *dynoverride = id_cast<DynamicOverride *>(ptr->owner_id);

  DEG_id_tag_update(&dynoverride->id, ID_RECALC_PARAMETERS);
  DynamicOverrideRuleProperty_target_id_update(rule->target_filter);
}

static void rna_DynamicOverrideRuleProperty_relations__update(Main *bmain,
                                                              Scene *scene,
                                                              PointerRNA *ptr)
{
  rna_DynamicOverrideRuleProperty__update(bmain, scene, ptr);
  DEG_relations_tag_update(bmain);
}

static void rna_DynamicOverride_rule_property_rna_path__get(PointerRNA *ptr, char *value)
{
  DynamicOverrideRuleProperty *rule_prop = ptr->data_as<DynamicOverrideRuleProperty>();
  strcpy(value, (rule_prop->rna_path == nullptr) ? "" : rule_prop->rna_path);
}

static int rna_DynamicOverride_rule_property_rna_path__length(PointerRNA *ptr)
{
  DynamicOverrideRuleProperty *rule_prop = ptr->data_as<DynamicOverrideRuleProperty>();
  return (rule_prop->rna_path == nullptr) ? 0 : strlen(rule_prop->rna_path);
}

static void rna_DynamicOverride_rule_property_rna_path__set(PointerRNA *ptr,
                                                            const char *rna_path_str)
{
  auto rule_prop = ptr->data_as<DynamicOverrideRuleProperty>();
  auto ancestor = RNA_struct_search_closest_ancestor_by_type(ptr, RNA_DynamicOverrideRule);
  if (!ancestor) {
    return;
  }
  auto rule = static_cast<DynamicOverrideRule *>(ancestor->data);

  if (rule->type != DynamicOverrideRuleType::IDData) {
    return;
  }
  ID *dynoverride_id = ptr->owner_id;

  bke::dynoverride::rule_property_rna_path_set(*dynoverride_id->owner_bmain_for_write(),
                                               *id_cast<DynamicOverride *>(dynoverride_id),
                                               *rule,
                                               *rule_prop,
                                               rna_path_str,
                                               true);
}

static void rna_DynamicOverride_rule_property_propidentifier__get(PointerRNA *ptr, char *value)
{
  DynamicOverrideRuleProperty *rule_prop = ptr->data_as<DynamicOverrideRuleProperty>();
  std::string safe_property_identifier = bke::dynoverride::rule_property_rna_identifier(
      *rule_prop);
  BLI_strncpy(value, safe_property_identifier.c_str(), safe_property_identifier.size() + 1);
}

static int rna_DynamicOverride_rule_property_propidentifier__length(PointerRNA *ptr)
{
  DynamicOverrideRuleProperty *rule_prop = ptr->data_as<DynamicOverrideRuleProperty>();
  std::string safe_property_identifier = bke::dynoverride::rule_property_rna_identifier(
      *rule_prop);
  return safe_property_identifier.size();
}

static bool rna_DynamicOverrideRuleProperty_is_rnapath_invalid__get(PointerRNA *ptr)
{
  DynamicOverrideRuleProperty *rule_prop = ptr->data_as<DynamicOverrideRuleProperty>();
  return flag_is_set(bke::dynoverride::rule_property_tag_get(*rule_prop),
                     bke::dynoverride::DynamicOverrideRulePropertyTag::IsRNAPathInvalid);
}

static void rna_DynamicOverride_rule_property_reset(ID *self_id,
                                                    PointerRNA self_ptr,
                                                    Main * /*bmain*/,
                                                    ReportList *reports)
{
  auto ancestor = RNA_struct_search_closest_ancestor_by_type(&self_ptr, RNA_DynamicOverrideRule);
  if (!ancestor) {
    BKE_report(reports, RPT_ERROR, "Cannot find the dynamic override rule owning this property");
    return;
  }
  DynamicOverrideRule *rule = static_cast<DynamicOverrideRule *>(ancestor->data);
  DynamicOverrideRuleProperty *rule_prop = self_ptr.data_as<DynamicOverrideRuleProperty>();

  bke::dynoverride::rule_rna_property_reset(
      *id_cast<DynamicOverride *>(self_id), *rule, *rule_prop);
}

static void rna_DynamicOverride_rule_property_apply_to_target(ID *self_id,
                                                              PointerRNA self_ptr,
                                                              Main * /*bmain*/,
                                                              ReportList *reports)
{
  auto ancestor = RNA_struct_search_closest_ancestor_by_type(&self_ptr, RNA_DynamicOverrideRule);
  if (!ancestor) {
    BKE_report(reports, RPT_ERROR, "Cannot find the dynamic override rule owning this property");
    return;
  }
  DynamicOverrideRule *rule = static_cast<DynamicOverrideRule *>(ancestor->data);
  DynamicOverrideRuleProperty *rule_prop = self_ptr.data_as<DynamicOverrideRuleProperty>();

  bke::dynoverride::rule_rna_property_apply_to_target(
      *id_cast<DynamicOverride *>(self_id), *rule, *rule_prop);
}

static void rna_DynamicOverride_rule_property_update_from_target(ID *self_id,
                                                                 PointerRNA self_ptr,
                                                                 Main * /*bmain*/,
                                                                 ReportList *reports)
{
  auto ancestor = RNA_struct_search_closest_ancestor_by_type(&self_ptr, RNA_DynamicOverrideRule);
  if (!ancestor) {
    BKE_report(reports, RPT_ERROR, "Cannot find the dynamic override rule owning this property");
    return;
  }
  DynamicOverrideRule *rule = static_cast<DynamicOverrideRule *>(ancestor->data);
  DynamicOverrideRuleProperty *rule_prop = self_ptr.data_as<DynamicOverrideRuleProperty>();

  bke::dynoverride::rule_rna_property_update_from_target(
      *id_cast<DynamicOverride *>(self_id), *rule, *rule_prop);
}

static PointerRNA rna_DynamicOverride_rule_property_add(ID *self_id,
                                                        PointerRNA self_ptr,
                                                        Main *bmain,
                                                        ReportList * /*reports*/,
                                                        const char *rna_path_str)
{
  RNAPath rna_path = {rna_path_str};

  DynamicOverrideRuleProperty *result = bke::dynoverride::rule_rna_property_add(
      *bmain,
      *id_cast<DynamicOverride *>(self_id),
      *self_ptr.data_as<DynamicOverrideRule>(),
      rna_path);

  WM_main_add_notifier(NC_WM | ND_DYN_OVERRIDE_CHANGED, nullptr);
  return RNA_pointer_create_with_parent(self_ptr, RNA_DynamicOverrideRuleProperty, result);
}

static void rna_DynamicOverride_rule_property_remove(ID *self_id,
                                                     DynamicOverrideRule *dynamic_override_rule,
                                                     Main *bmain,
                                                     ReportList *reports,
                                                     DynamicOverrideRuleProperty *property)
{
  if (dynamic_override_rule->type != DynamicOverrideRuleType::IDData) {
    BKE_report(
        reports, RPT_ERROR, "This dynamic override rule cannot conatin RNA-based properties");
    return;
  }
  DynamicOverrideRuleIDData *dynamic_override_rule_iddata =
      reinterpret_cast<DynamicOverrideRuleIDData *>(dynamic_override_rule);
  if (BLI_findindex(&dynamic_override_rule_iddata->properties, property) == -1) {
    BKE_report(reports, RPT_ERROR, "Property does not exist in this dynamic override rule");
    return;
  }

  bke::dynoverride::rule_property_remove(
      *bmain, *id_cast<DynamicOverride *>(self_id), *dynamic_override_rule, property);

  WM_main_add_notifier(NC_WM | ND_DYN_OVERRIDE_CHANGED, nullptr);
}

static StructRNA *rna_DynamicOverrideRule_override_values__refine(PointerRNA *ptr)
{
  auto iddata_rule = ptr->data_as<DynamicOverrideRuleIDData>();
  BLI_assert(iddata_rule->base.type == DynamicOverrideRuleType::IDData);
  return bke::dynoverride::rule_get_runtime_override_values_rna_struct(*iddata_rule);
}

static IDProperty **rna_DynamicOverrideRule_override_values__system_idprops(PointerRNA *ptr)
{
  auto iddata_rule = ptr->data_as<DynamicOverrideRuleIDData>();
  BLI_assert(iddata_rule->base.type == DynamicOverrideRuleType::IDData);
  return &iddata_rule->override_values;
}

static PointerRNA rna_DynamicOverrideRule_override_values__get(PointerRNA *ptr)
{
  auto iddata_rule = ptr->data_as<DynamicOverrideRuleIDData>();
  BLI_assert(iddata_rule->base.type == DynamicOverrideRuleType::IDData);
  return RNA_pointer_create_with_parent(
      *ptr, RNA_DynamicOverrideRuleIDDataOverrideValues, iddata_rule);
}

static StructRNA *rna_DynamicOverrideRule_original_values__refine(PointerRNA *ptr)
{
  auto iddata_rule = ptr->data_as<DynamicOverrideRuleIDData>();
  BLI_assert(iddata_rule->base.type == DynamicOverrideRuleType::IDData);
  return bke::dynoverride::rule_get_runtime_original_values_rna_struct(*iddata_rule);
}

static IDProperty **rna_DynamicOverrideRule_original_values__system_idprops(PointerRNA *ptr)
{
  auto iddata_rule = ptr->data_as<DynamicOverrideRuleIDData>();
  BLI_assert(iddata_rule->base.type == DynamicOverrideRuleType::IDData);
  return &iddata_rule->original_values;
}

static PointerRNA rna_DynamicOverrideRule_original_values__get(PointerRNA *ptr)
{
  auto iddata_rule = ptr->data_as<DynamicOverrideRuleIDData>();
  BLI_assert(iddata_rule->base.type == DynamicOverrideRuleType::IDData);
  return RNA_pointer_create_with_parent(
      *ptr, RNA_DynamicOverrideRuleIDDataOriginalValues, iddata_rule);
}

static std::optional<std::string> rna_DynamicOverrideRuleIDData_values__path(const PointerRNA *ptr)
{
  auto ancestor = RNA_struct_search_closest_ancestor_by_type(ptr, RNA_DynamicOverrideRule);
  if (!ancestor) {
    return std::nullopt;
  }
  const DynamicOverrideRule *rule = static_cast<DynamicOverrideRule *>(ancestor->data);
  if (RNA_struct_is_a(ptr->type, RNA_DynamicOverrideRuleIDDataOverrideValues)) {
    return fmt::format("rules[\"{}\"].override_values", BLI_str_escape(rule->name));
  }
  else if (RNA_struct_is_a(ptr->type, RNA_DynamicOverrideRuleIDDataOriginalValues)) {
    return fmt::format("rules[\"{}\"].original_values", BLI_str_escape(rule->name));
  }
  return std::nullopt;
}

void rna_DynamicOverrideRule__update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DynamicOverrideRule *rule = ptr->data_as<DynamicOverrideRule>();

  DEG_id_tag_update(rule->target_filter.target_id, ID_RECALC_DYNAMIC_OVERRIDE);
}

void rna_DynamicOverrideRule_relations__update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  DynamicOverrideRule *rule = ptr->data_as<DynamicOverrideRule>();
  if (rule->target_filter.target_id) {
    DynamicOverrideRuleProperty_target_id_update(rule->target_filter);
  }
  rna_DynamicOverrideRule__update(bmain, scene, ptr);
  DEG_relations_tag_update(bmain);
}

static StructRNA *rna_DynamicOverrideRule__refine(PointerRNA *ptr)
{
  DynamicOverrideRule *rule = ptr->data_as<DynamicOverrideRule>();

  switch (rule->type) {
    case DynamicOverrideRuleType::IDData:
      return RNA_DynamicOverrideRuleIDData;
    case DynamicOverrideRuleType::Unknown:
      break;
  }
  return RNA_DynamicOverrideRule;
}

static std::optional<std::string> rna_DynamicOverrideRule__path(const PointerRNA *ptr)
{
  DynamicOverrideRule *rule = ptr->data_as<DynamicOverrideRule>();
  return fmt::format("rules[\"{}\"]", BLI_str_escape(rule->name));
}

static void rna_DynamicOverride_rule_name__get(PointerRNA *ptr, char *value)
{
  DynamicOverrideRule *rule = ptr->data_as<DynamicOverrideRule>();
  strcpy(value, (rule->name == nullptr) ? "" : rule->name);
}

static int rna_DynamicOverride_rule_name__length(PointerRNA *ptr)
{
  DynamicOverrideRule *rule = ptr->data_as<DynamicOverrideRule>();
  return (rule->name == nullptr) ? 0 : strlen(rule->name);
}

static void rna_DynamicOverride_rule_name__set(PointerRNA *ptr, const char *value)
{
  DynamicOverride *dynoverride = id_cast<DynamicOverride *>(ptr->owner_id);
  DynamicOverrideRule *rule = ptr->data_as<DynamicOverrideRule>();
  bke::dynoverride::rule_name_set(*dynoverride, *rule, value);
}

static PointerRNA rna_DynamicOverride_rule_iddata_ensure(PointerRNA self_ptr,
                                                         Main *bmain,
                                                         ReportList * /*reports*/,
                                                         ID *target_id)
{
  DynamicOverrideRuleIDData &result = bke::dynoverride::rule_iddata_ensure_for_id(
      *bmain, *self_ptr.data_as<DynamicOverride>(), *target_id);

  WM_main_add_notifier(NC_WM | ND_DYN_OVERRIDE_CHANGED, nullptr);
  return RNA_pointer_create_with_parent(self_ptr, RNA_DynamicOverrideRuleIDData, &result.base);
}

static void rna_DynamicOverride_rule_remove(DynamicOverride *dynamic_override,
                                            Main *bmain,
                                            ReportList *reports,
                                            DynamicOverrideRule *rule)
{
  if (BLI_findindex(&dynamic_override->rules, rule) == -1) {
    BKE_report(reports,
               RPT_ERROR,
               "Dynamic override rule does not exist in this dynamic override data-block");
    return;
  }

  bke::dynoverride::rule_remove(*bmain, *dynamic_override, *rule);

  WM_main_add_notifier(NC_WM | ND_DYN_OVERRIDE_CHANGED, nullptr);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_dynamic_override_rule_target_filter(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "DynamicOverrideRuleTargetFilter");
  srna.label("Dynamic Override Rule Target Filter")
      .description("Define which ID(s) are affected by this rule")
      .sdna("DynamicOverrideRuleTargetFilter")
      .refine_func("rna_DynamicOverrideRuleTargetFilter__refine")
      .path_func("rna_DynamicOverrideRuleTargetFilter__path");
}

static void rna_def_dynamic_override_rule_target_filter_single_id(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(
      brna, "DynamicOverrideRuleTargetFilterIDSingle", "DynamicOverrideRuleTargetFilter");
  srna.label("Dynamic Override Rule Target Filter Single ID")
      .description("Rules with this type of filter only affect a single ID")
      .sdna("DynamicOverrideRuleTargetFilter");

  srna.add_enum("id_type")
      .items(rna_enum_id_type_items)
      .label("Data-Block Type")
      .description("Type of data-block that can be used as target by this rule")
      .translation_context(BLT_I18NCONTEXT_ID_ID)
      .editable(false);
  // RNA_def_property_enum_default(prop, ID_OB);
  // RNA_def_property_enum_funcs(
  //     prop, nullptr, "rna_DynamicOverrideRuleTargetFilterIDSingle_id_type__set", nullptr);
  // RNA_def_property_update(prop, 0, "rna_DynamicOverrideRuleTargetFilter_relations__update");

  srna.add_pointer("target_id")
      .struct_type("ID")
      .label("Target Data-Block")
      .description("Data-block affected by this rule")
      .funcs(nullptr,
             "rna_DynamicOverrideRuleTargetFilterIDSingle_target_id__set",
             "rna_DynamicOverrideRuleTargetFilterIDSingle_target_id__type",
             "rna_DynamicOverrideRuleTargetFilterIDSingle_target_id__poll")
      .id_refcount(false)
      .editable()
      .never_unlink()
      .update(NC_ID | NA_EDITED, "rna_DynamicOverrideRuleTargetFilter_relations__update");
}

static void rna_def_dynamic_override_rule_property(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "DynamicOverrideRuleProperty");
  srna.label("Dynamic Override Rule Property")
      .description("Data for the override of an RNA property of the data matching this rule")
      .sdna("DynamicOverrideRuleProperty")
      .path_func("rna_DynamicOverrideRuleProperty__path");

  srna.add_string("rna_path")
      .label("RNA Path")
      .description("RNA path to the property of the ID affected by this rule")
      .name_property()
      .funcs("rna_DynamicOverride_rule_property_rna_path__get",
             "rna_DynamicOverride_rule_property_rna_path__length",
             "rna_DynamicOverride_rule_property_rna_path__set")
      .update(NC_ID | NA_EDITED, "rna_DynamicOverrideRuleProperty_relations__update");

  srna.add_bool("is_muted")
      .label("Muted")
      .description("Whether this override property is muted or not")
      .sdna("flag", int64_t(DynamicOverrideRulePropertyFlag::IsMuted))
      .update(NC_ID | NA_EDITED, "rna_DynamicOverrideRuleProperty_relations__update");

  RNA_define_verify_sdna(false);

  srna.add_string("property_identifier")
      .label("Property Identifier")
      .description(
          "Name of the RNA property dynamically generated to represent this data in the current "
          "Dynamic Override Rule, and store the matching new override values")
      .funcs("rna_DynamicOverride_rule_property_propidentifier__get",
             "rna_DynamicOverride_rule_property_propidentifier__length")
      .editable(false);

  srna.add_bool("is_rnapath_invalid")
      .label("Invlid RNA PAth")
      .description("Whether this override property's RNA path is invalid")
      .editable(false)
      .funcs("rna_DynamicOverrideRuleProperty_is_rnapath_invalid__get");

  RNA_define_verify_sdna(true);

  rna::FunctionBuilder func = srna.add_function("reset",
                                                "rna_DynamicOverride_rule_property_reset");
  func.description(
          "Reset the override value to the original value (at the time the override was created)")
      .use_main()
      .use_self_id()
      .self_as_rna()
      .use_reports();

  func = srna.add_function("apply_to_target", "rna_DynamicOverride_rule_property_apply_to_target");
  func.description("Apply the override value to the target overridden data")
      .use_main()
      .use_self_id()
      .self_as_rna()
      .use_reports();

  func = srna.add_function("update_from_target",
                           "rna_DynamicOverride_rule_property_update_from_target");
  func.description("Update the override value from the target overridden data")
      .use_main()
      .use_self_id()
      .self_as_rna()
      .use_reports();
}

static void rna_def_dynamic_override_rule_properties(BlenderRNA *brna,
                                                     rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("DynamicOverrideRuleProperties");
  rna::StructBuilder srna = rna::add_struct(brna, "DynamicOverrideRuleProperties");
  srna.sdna("DynamicOverrideRule")
      .label("Dynamic Override Rule Properties")
      .description("Collection of dynamic override rule properties");

  /* Add Property */
  rna::FunctionBuilder func = srna.add_function("add_for_rnapath",
                                                "rna_DynamicOverride_rule_property_add");
  func.description("Add a RNA path based property to the given rule")
      .use_main()
      .use_self_id()
      .self_as_rna()
      .use_reports();
  func.add_pointer("property")
      .struct_type("DynamicOverrideRuleProperty")
      .label("New Property")
      .description("Newly created override property in the rule")
      .rna_pointer()
      .function_return();
  func.add_string("rna_path")
      .label("RNA Path")
      .description("The RNA path from the data matched by this rule to the overridden property")
      .required();

  func = srna.add_function("remove", "rna_DynamicOverride_rule_property_remove");
  func.description("Remove and delete a rule property").use_main().use_self_id().use_reports();
  func.add_pointer("property")
      .struct_type("DynamicOverrideRuleProperty")
      .label("Property")
      .description("Override property to be deleted from the rule")
      .required();
}

static void rna_def_dynamic_override_rule_iddata_value_storage(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "DynamicOverrideRuleIDDataOverrideValues");
  srna.label("Dynamic Override IDData Rule Property Override Values")
      .description(
          "Dynamically-defined struct representing the overridden properties and their value "
          "storage")
      .sdna("DynamicOverrideRuleIDData")
      .refine_func("rna_DynamicOverrideRule_override_values__refine")
      .system_idprops_func("rna_DynamicOverrideRule_override_values__system_idprops")
      .path_func("rna_DynamicOverrideRuleIDData_values__path");

  srna = rna::add_struct(brna, "DynamicOverrideRuleIDDataOriginalValues");
  srna.label("Dynamic Override IDData Rule Property Original Values")
      .description(
          "Dynamically-defined struct representing the overridden properties and "
          "their original value storage")
      .sdna("DynamicOverrideRuleIDData")
      .refine_func("rna_DynamicOverrideRule_original_values__refine")
      .system_idprops_func("rna_DynamicOverrideRule_original_values__system_idprops")
      .path_func("rna_DynamicOverrideRuleIDData_values__path");
}

static void rna_def_dynamic_override_rule_iddata(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(
      brna, "DynamicOverrideRuleIDData", "DynamicOverrideRule");
  srna.label("Dynamic Override IDData Rule")
      .description("Dynamic override rule for a given data-block properties")
      .sdna("DynamicOverrideRuleIDData");

  RNA_define_verify_sdna(false);

  srna.add_pointer("override_values")
      .struct_type("DynamicOverrideRuleIDDataOverrideValues")
      .label("Override Values")
      .description(
          "Dynamically generated container for all override values, matching the override "
          "properties")
      .funcs("rna_DynamicOverrideRule_override_values__get");

  srna.add_pointer("original_values")
      .struct_type("DynamicOverrideRuleIDDataOriginalValues")
      .label("Original Values")
      .description(
          "Dynamically generated container for all original values (values of the target "
          "properties at the time the overrides were created), matching the override properties")
      .funcs("rna_DynamicOverrideRule_original_values__get");

  RNA_define_verify_sdna(true);

  prop = srna.add_collection("properties")
             .struct_type("DynamicOverrideRuleProperty")
             .label("Properties")
             .description("List of RNA-based dynamic override rule properties")
             .update(NC_WM | ND_DYN_OVERRIDE_CHANGED);
  rna_def_dynamic_override_rule_properties(brna, prop);

  rna_def_dynamic_override_rule_iddata_value_storage(brna);
}

static void rna_def_dynamic_override_rule(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "DynamicOverrideRule");
  srna.label("Dynamic Override Rule")
      .description("Base type for all types of dynamic override rules")
      .sdna("DynamicOverrideRule")
      .refine_func("rna_DynamicOverrideRule__refine")
      .path_func("rna_DynamicOverrideRule__path");

  srna.add_string("name")
      .label("Name")
      .description("Name (and unique identifier within its DynamicOverride owner) of a rule")
      .funcs("rna_DynamicOverride_rule_name__get",
             "rna_DynamicOverride_rule_name__length",
             "rna_DynamicOverride_rule_name__set")
      .name_property();

  srna.add_bool("is_muted")
      .label("Muted")
      .description("Whether this override rule is muted or not")
      .sdna("flag", int64_t(DynamicOverrideRuleFlag::IsMuted))
      .update(NC_ID | NA_EDITED, "rna_DynamicOverrideRule_relations__update");

  srna.add_pointer("target_filter")
      .struct_type("DynamicOverrideRuleTargetFilter")
      .label("Target Filter")
      .description("Set of options to control which IDs are affected by this rule");
}

static void rna_def_dynamic_override_rules(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("DynamicOverrideRules");
  rna::StructBuilder srna = rna::add_struct(brna, "DynamicOverrideRules");
  srna.sdna("DynamicOverride")
      .label("Dynamic Override Rules")
      .description("Collection of dynamic override rules");

  /* Add Property */
  rna::FunctionBuilder func = srna.add_function("ensure_for_iddata",
                                                "rna_DynamicOverride_rule_iddata_ensure");
  func.description("Add a rule for the given owner ID, if it doesn't exist yet")
      .self_as_rna()
      .use_main()
      .use_reports();
  func.add_pointer("rule")
      .struct_type("DynamicOverrideRule")
      .label("New Rule")
      .description(
          "Newly created dynamic override rule for the given target ID, or the matching existing "
          "one")
      .rna_pointer()
      .function_return();
  func.add_pointer("target_id")
      .struct_type("ID")
      .label("Target Data-Block")
      .description("Data-block affected by the rule")
      .never_null()
      .required();

  func = srna.add_function("remove", "rna_DynamicOverride_rule_remove");
  func.description("Remove and delete a rule").use_main().use_reports();
  func.add_pointer("rule")
      .struct_type("DynamicOverrideRule")
      .label("Rule")
      .description("Dynamic override rule to be deleted")
      .required();
}

static void rna_def_dynamic_override(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "DynamicOverride", "ID");
  srna.label("Dynamic Override")
      .description("Set of rules overriding values of data at evaluation time")
      .sdna("DynamicOverride")
      .icon(ICON_DYNAMIC_OVERRIDE_DATA);

  prop = srna.add_collection("rules")
             .struct_type("DynamicOverrideRule")
             .label("Rules")
             .description("List of dynamic override rules")
             .update(NC_WM | ND_DYN_OVERRIDE_CHANGED);
  rna_def_dynamic_override_rules(brna, prop);
}

void RNA_def_dynamic_override(BlenderRNA *brna)
{
  rna_def_dynamic_override_rule_target_filter(brna);
  rna_def_dynamic_override_rule_target_filter_single_id(brna);

  rna_def_dynamic_override_rule_property(brna);

  rna_def_dynamic_override_rule(brna);
  rna_def_dynamic_override_rule_iddata(brna);

  rna_def_dynamic_override(brna);
}

}  // namespace blender

#endif
