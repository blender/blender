/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edinterface
 */

#include "BLI_listbase.hh"

#include "BKE_context.hh"
#include "BKE_dynamic_override.hh"

#include "BLT_translation.hh"

#include "DEG_depsgraph.hh"

#include "UI_interface.hh"
#include "UI_interface_layout.hh"
#include "UI_tree_view.hh"

#include "RNA_access.hh"
#include "RNA_path.hh"
#include "RNA_prototypes.hh"

#include "DNA_dynamic_override_types.h"

#include "ED_undo.hh"

#include "WM_api.hh"

#include <fmt/format.h>

namespace blender::ui {
namespace dynoverride {

using namespace blender::bke::dynoverride;

class RNAPathViewItem;

class DynamicOverrideTreeView : public AbstractTreeView {
  Layout &context_layout_;
  DynamicOverride &dynoverride_;
  bool is_simple_;

 public:
  explicit DynamicOverrideTreeView(Layout &context_layout,
                                   DynamicOverride &dynoverride,
                                   const bool is_simple)
      : context_layout_(context_layout), dynoverride_(dynoverride), is_simple_(is_simple)
  {
  }

  void build_tree() override;

  /* First-level content (Dynoverride Rules) are not sortable, as their order controls their
   * evaluation order. */
  bool is_content_sortable() const override
  {
    return false;
  }

 private:
  void build_tree_rule(TreeViewOrItem &parent, DynamicOverrideRule &rule);
};

class DynamicOverrideDropTarget : public TreeViewItemDropTarget {
  DynamicOverride &drop_dynoverride_;
  DynamicOverrideRule &drop_dynoverride_rule_;

 public:
  DynamicOverrideDropTarget(AbstractTreeViewItem &item,
                            DynamicOverride &drop_dynoverride,
                            DynamicOverrideRule &drop_dynoverride_rule,
                            DropBehavior behavior)
      : TreeViewItemDropTarget(item, behavior),
        drop_dynoverride_(drop_dynoverride),
        drop_dynoverride_rule_(drop_dynoverride_rule)
  {
  }

  bool can_drop(const wmDrag &drag, const char ** /*r_disabled_hint*/) const override
  {
    if (drag.type != WM_DRAG_DYNAMIC_OVERRIDE_RULE) {
      return false;
    }

    wmDragDynamicOverrideRule *active_drag_rule = static_cast<wmDragDynamicOverrideRule *>(
        drag.poin);
    if (active_drag_rule->dynoverride != &drop_dynoverride_) {
      return false;
    }

    return true;
  }

  std::string drop_tooltip(const DragInfo &drag_info) const override
  {
    const wmDragDynamicOverrideRule *active_drag_rule =
        static_cast<const wmDragDynamicOverrideRule *>(drag_info.drag_data.poin);
    DynamicOverrideRule &drag_rule = *active_drag_rule->dynoverride_rule;

    const StringRef drag_name = drag_rule.name;
    const StringRef drop_name = drop_dynoverride_rule_.name;

    switch (drag_info.drop_location) {
      case DropLocation::Before:
        return fmt::format(fmt::runtime(TIP_("Move {} above {}")), drag_name, drop_name);
      case DropLocation::After:
        return fmt::format(fmt::runtime(TIP_("Move {} below {}")), drag_name, drop_name);
      default:
        BLI_assert_unreachable();
        break;
    }

    return "";
  }

  bool on_drop(bContext *C, const DragInfo &drag_info) const override
  {
    const wmDragDynamicOverrideRule *active_drag_rule =
        static_cast<const wmDragDynamicOverrideRule *>(drag_info.drag_data.poin);
    DynamicOverride &drag_dynoverride = *active_drag_rule->dynoverride;
    DynamicOverrideRule &drag_dynoverride_rule = *active_drag_rule->dynoverride_rule;

    if (&drag_dynoverride != &drop_dynoverride_) {
      return false;
    }

    if (&drop_dynoverride_rule_ == &drag_dynoverride_rule) {
      return false;
    }

    Main *bmain = CTX_data_main(C);
    switch (drag_info.drop_location) {
      case DropLocation::Before: {
        rule_move(*bmain, drop_dynoverride_, drop_dynoverride_rule_, drag_dynoverride_rule, false);
        break;
      }
      case DropLocation::After: {
        rule_move(*bmain, drop_dynoverride_, drop_dynoverride_rule_, drag_dynoverride_rule, true);
        break;
      }
      default: {
        BLI_assert_unreachable();
        return false;
      }
    }

    ED_undo_push(C, "Dynamic Override: Reorder Rules");

    WM_main_add_notifier(NC_ID | NA_EDITED, nullptr);
    return true;
  }
};

class DynamicOverrideItemDragController : public AbstractViewItemDragController {
  DynamicOverride &dragged_dynoverride_;
  DynamicOverrideRule &dragged_dynoverride_rule_;

 public:
  DynamicOverrideItemDragController(DynamicOverrideTreeView &tree_view,
                                    DynamicOverride &dragged_dynoverride,
                                    DynamicOverrideRule &dragged_dynoverride_rule)
      : AbstractViewItemDragController(tree_view),
        dragged_dynoverride_(dragged_dynoverride),
        dragged_dynoverride_rule_(dragged_dynoverride_rule)
  {
  }

  std::optional<eWM_DragDataType> get_drag_type() const override
  {
    return WM_DRAG_DYNAMIC_OVERRIDE_RULE;
  }

  void *create_drag_data() const override
  {
    wmDragDynamicOverrideRule *drag_data = MEM_new_zeroed<wmDragDynamicOverrideRule>(__func__);
    drag_data->dynoverride = &dragged_dynoverride_;
    drag_data->dynoverride_rule = &dragged_dynoverride_rule_;
    return drag_data;
  }
};

/**
 * Item representing one dynoverride rule.
 */
class RuleViewItem : public AbstractTreeViewItem {
  Layout &context_layout_;
  DynamicOverride &dynoverride_;
  DynamicOverrideRule &rule_;

  bool is_simple_;

  /* Map allowing to group all properties by the items in their RNA path. */
  Map<const ParsedRNAPathRef, RNAPathViewItem *> rna_path_items_;

 public:
  RuleViewItem(Layout &context_layout,
               DynamicOverride &dynoverride,
               DynamicOverrideRule &rule,
               const bool is_simple)
      : context_layout_(context_layout),
        dynoverride_(dynoverride),
        rule_(rule),
        is_simple_(is_simple)
  {
    this->label_ = rule_.name;
  }

  void build_row(Layout &row) override
  {
    PointerRNA rule_ptr = RNA_pointer_create_id_subdata(
        dynoverride_.id, RNA_DynamicOverrideRuleIDData, &rule_);

    if (is_active()) {
      context_layout_.context_ptr_set("dynamic_override_rule", &rule_ptr);
    }

    build_rule_name(row);

    Layout &sub = row.row(true);
    sub.use_property_decorate_set(false);

    build_rule_buttons(sub, rule_ptr);
  }

  bool supports_collapsing() const override
  {
    return true;
  }

  bool supports_renaming() const override
  {
    return false;
  }

  std::unique_ptr<AbstractViewItemDragController> create_drag_controller() const override
  {
    return std::make_unique<DynamicOverrideItemDragController>(
        static_cast<DynamicOverrideTreeView &>(get_tree_view()), dynoverride_, rule_);
  }

  std::unique_ptr<TreeViewItemDropTarget> create_drop_target() override
  {
    return std::make_unique<DynamicOverrideDropTarget>(
        *this, dynoverride_, rule_, DropBehavior::Reorder);
  }

  void build_tree_rule_property(TreeViewOrItem &parent, DynamicOverrideRuleProperty &property);

 private:
  void build_rule_name(Layout &row)
  {
    uiItemL_ex(&row, rule_.name, ICON_NONE, false, false);
  }

  void build_rule_buttons(Layout &row, PointerRNA &rule_ptr)
  {
    if (rule_.type != DynamicOverrideRuleType::IDData) {
      return;
    }
    if (rule_.target_filter.type != DynamicOverrideRuleTargetFilterType::IDSingle) {
      return;
    }

    if (!is_simple_) {
      PointerRNA rule_filter_ptr = RNA_pointer_create_with_parent(
          rule_ptr, RNA_DynamicOverrideRuleTargetFilterIDSingle, &rule_.target_filter);
      Layout &sub_idref = row.row(true);
      // sub_idref.enabled_set(false);
      sub_idref.prop(&rule_filter_ptr, "target_id", {}, {}, ICON_NONE);
    }

    Layout &sub_butts = row.row(true);
    sub_butts.prop(&rule_ptr,
                   "is_muted",
                   ITEM_R_ICON_ONLY,
                   {},
                   bool(rule_.flag & DynamicOverrideRuleFlag::IsMuted) ? ICON_CHECKBOX_DEHLT :
                                                                         ICON_CHECKBOX_HLT);

    if (!is_simple_) {
      PointerRNA op_data = sub_butts.op("SCENE_OT_dynoverride_remove_rule", "", ICON_X);
      RNA_int_set(&op_data, "session_uid", int(dynoverride_.id.session_uid));
      RNA_string_set(&op_data, "rule_name", rule_.name);
    }
  }
};

/**
 * One item in the RNA path leading to a RuleProperty.
 *
 * Never a tree leaf.
 */
class RNAPathViewItem : public AbstractTreeViewItem {
  Layout &context_layout_;
  DynamicOverride &dynoverride_;
  DynamicOverrideRule &rule_;
  const ParsedRNAPathRef rna_parsed_path_;
  const std::string rna_path_;

  bool is_simple_;

 public:
  RNAPathViewItem(Layout &context_layout,
                  DynamicOverride &dynoverride,
                  DynamicOverrideRule &rule,
                  const ParsedRNAPathRef rna_parsed_path,
                  const ParsedRNAPathRef rna_parsed_path_for_label,
                  const bool is_simple)
      : context_layout_(context_layout),
        dynoverride_(dynoverride),
        rule_(rule),
        rna_parsed_path_(rna_parsed_path),
        rna_path_(ParsedRNAPath<4>(rna_parsed_path_).to_string()),
        is_simple_(is_simple)
  {
    this->label_ = rna_path::to_string(rna_parsed_path_for_label);
  }

  void build_row(Layout &row) override
  {
    if (is_active()) {
      PointerRNA rule_ptr = RNA_pointer_create_id_subdata(
          dynoverride_.id, RNA_DynamicOverrideRuleIDData, &rule_);
      context_layout_.context_ptr_set("dynamic_override_rule", &rule_ptr);
    }

    build_rnapath_item_name(row);

    Layout &sub = row.row(true);
    sub.use_property_decorate_set(false);

    build_rnapath_item_buttons(sub);
  }

  bool supports_collapsing() const override
  {
    return true;
  }

  bool supports_renaming() const override
  {
    return false;
  }

 private:
  void build_rnapath_item_name(Layout &row)
  {
    uiItemL_ex(&row, label_, ICON_NONE, false, false);
  }

  void build_rnapath_item_buttons(Layout &row)
  {
    Layout &sub_butts = row.row(true);

    std::optional<ParsedRNAPath<4>> rna_path(rna_parsed_path_);
    BLI_assert(rna_path.has_value());
    Vector<DynamicOverrideRuleProperty *> properties = rule_rna_property_lookup_root_rnapath(
        rule_, *rna_path);
    BLI_assert(!properties.is_empty());
    bool is_all_muted = std::all_of(
        properties.begin(), properties.end(), [](DynamicOverrideRuleProperty *p) -> bool {
          return bool(p->flag & DynamicOverrideRulePropertyFlag::IsMuted);
        });
    const int icon = is_all_muted ? ICON_CHECKBOX_DEHLT : ICON_CHECKBOX_HLT;
    PointerRNA op_data = sub_butts.op("SCENE_OT_dynoverride_toggle_mute_rule_property", "", icon);
    RNA_int_set(&op_data, "session_uid", int(dynoverride_.id.session_uid));
    RNA_string_set(&op_data, "rule_name", rule_.name);
    RNA_string_set(&op_data, "property_rna_path", rna_path_.c_str());

    if (!is_simple_) {
      op_data = sub_butts.op("SCENE_OT_dynoverride_remove_rule_property", "", ICON_X);
      RNA_int_set(&op_data, "session_uid", int(dynoverride_.id.session_uid));
      RNA_string_set(&op_data, "rule_name", rule_.name);
      RNA_string_set(&op_data, "property_rna_path", rna_path_.c_str());
    }
  }
};

/**
 * Item representing one dynoverride RNA property.
 *
 * Always a tree leaf currently.
 */
class PropertyViewItem : public AbstractTreeViewItem {
  Layout &context_layout_;
  DynamicOverride &dynoverride_;
  DynamicOverrideRule &rule_;
  DynamicOverrideRuleProperty &property_;

  bool is_simple_;
  bool is_rna_path_invalid_;

 public:
  PropertyViewItem(Layout &context_layout,
                   DynamicOverride &dynoverride,
                   DynamicOverrideRule &rule,
                   DynamicOverrideRuleProperty &property,
                   const ParsedRNAPathRef rna_parsed_path_for_label,
                   const bool is_simple)
      : context_layout_(context_layout),
        dynoverride_(dynoverride),
        rule_(rule),
        property_(property),
        is_simple_(is_simple)
  {
    this->label_ = rna_path::to_string(rna_parsed_path_for_label);
    this->is_rna_path_invalid_ = flag_is_set(rule_property_tag_get(property),
                                             DynamicOverrideRulePropertyTag::IsRNAPathInvalid);
  }

  bool supports_collapsing() const override
  {
    return false;
  }

  bool supports_renaming() const override
  {
    return false;
  }

  void build_row(Layout &row) override
  {
    PointerRNA rule_ptr = RNA_pointer_create_id_subdata(
        dynoverride_.id, RNA_DynamicOverrideRuleIDData, &rule_);
    PointerRNA property_ptr = RNA_pointer_create_with_parent(
        rule_ptr, RNA_DynamicOverrideRuleProperty, &property_);

    if (is_active()) {
      context_layout_.context_ptr_set("dynamic_override_rule", &rule_ptr);
      context_layout_.context_ptr_set("dynamic_override_property", &property_ptr);
    }

    build_property_name(row);

    Layout &sub = row.row(true);
    sub.use_property_decorate_set(false);

    build_property_buttons(sub, rule_ptr, property_ptr);
  }

 private:
  void build_property_name(Layout &row)
  {
    if (is_rna_path_invalid_) {
      row.red_alert_set(true);
    }
    uiItemL_ex(&row, label_, ICON_NONE, false, false);
  }

  void build_property_buttons(Layout &row, PointerRNA &rule_ptr, PointerRNA &property_ptr)
  {
    DynamicOverrideRuleIDData &iddata_rule = reinterpret_cast<DynamicOverrideRuleIDData &>(rule_);
    PointerRNA override_values_ptr = RNA_pointer_create_with_parent(
        rule_ptr, rule_get_runtime_override_values_rna_struct(iddata_rule), &iddata_rule);

    if (!is_simple_) {
      Layout &sub_prop = row.row(true);
      sub_prop.emboss_set(EmbossType::Emboss);
      sub_prop.use_property_decorate_set(true);
      sub_prop.prop(
          &override_values_ptr, rule_property_rna_identifier(property_), {}, {}, ICON_NONE);
    }

    Layout &sub_butts = row.row(true);
    sub_butts.prop(&property_ptr,
                   "is_muted",
                   ITEM_R_ICON_ONLY,
                   {},
                   bool(property_.flag & DynamicOverrideRulePropertyFlag::IsMuted) ?
                       ICON_CHECKBOX_DEHLT :
                       ICON_CHECKBOX_HLT);

    if (!is_simple_) {
      PointerRNA op_data = sub_butts.op("SCENE_OT_dynoverride_remove_rule_property", "", ICON_X);
      RNA_int_set(&op_data, "session_uid", int(dynoverride_.id.session_uid));
      RNA_string_set(&op_data, "rule_name", rule_.name);
      RNA_string_set(&op_data, "property_rna_path", property_.rna_path);
    }
  }
};

void RuleViewItem::build_tree_rule_property(TreeViewOrItem &parent_root,
                                            DynamicOverrideRuleProperty &property)
{
  if (rule_.type != DynamicOverrideRuleType::IDData) {
    return;
  }

  /* Build intermediary RNA path items. */
  const ParsedRNAPathRef rna_parsed_path = rule_property_rna_path_parsed(property);
  if (rna_parsed_path.size() < 1) {
    return;
  }

  TreeViewOrItem *parent = &parent_root;
  /* Note: last item in the parsed RNA path is skipped, as it's the actual overridden property,
   * which will be represented by a `PropertyViewItem`. */
  int slice_size = 1;
  int rna_path_for_label_size = 1;
  ParsedRNAPathRef rna_parsed_path_slice_for_label = rna_parsed_path.slice(
      slice_size - rna_path_for_label_size, rna_path_for_label_size);
  for (; slice_size <= rna_parsed_path.size(); slice_size++) {
    rna_path_for_label_size = 1;
    rna_parsed_path_slice_for_label = rna_parsed_path.slice(slice_size - rna_path_for_label_size,
                                                            rna_path_for_label_size);
    /* In case current slice references a collection and there is an index or string key next,
     * merge the 'collection step' with its actual item. */
    if (rna_parsed_path.size() > slice_size &&
        (std::holds_alternative<rna_path::LookupIndex>(rna_parsed_path[slice_size]) ||
         std::holds_alternative<rna_path::LookupKey>(rna_parsed_path[slice_size])))
    {
      if (slice_size > 0 && rna_parsed_path.size() > slice_size + 1 &&
          std::holds_alternative<rna_path::Member>(rna_parsed_path[slice_size - 1]) &&
          std::get<rna_path::Member>(rna_parsed_path[slice_size - 1]).identifier == "inputs" &&
          std::holds_alternative<rna_path::Member>(rna_parsed_path[slice_size + 1]) &&
          std::get<rna_path::Member>(rna_parsed_path[slice_size + 1]).identifier ==
              "default_value")
      {
        slice_size += 2;
        rna_path_for_label_size += 2;
      }
      else {
        slice_size++;
        rna_path_for_label_size++;
      }
      rna_parsed_path_slice_for_label = rna_parsed_path.slice(slice_size - rna_path_for_label_size,
                                                              rna_path_for_label_size);
    }
    if (slice_size >= rna_parsed_path.size()) {
      /* Last item in the path has been reached, so the actual property item needs to be
       * generated now. */
      break;
    }
    const ParsedRNAPathRef rna_parsed_path_slice = rna_parsed_path.slice(0, slice_size);
    parent = rna_path_items_.lookup_or_add_cb(
        rna_parsed_path_slice,
        /* Add new treeview item to the current parent, if it does not exist yet. */
        [this, parent, &rna_parsed_path_slice, &rna_parsed_path_slice_for_label]()
            -> RNAPathViewItem * {
          return &parent->add_tree_item<RNAPathViewItem>(this->context_layout_,
                                                         this->dynoverride_,
                                                         this->rule_,
                                                         rna_parsed_path_slice,
                                                         rna_parsed_path_slice_for_label,
                                                         this->is_simple_);
        });
  }

  parent->add_tree_item<PropertyViewItem>(this->context_layout_,
                                          this->dynoverride_,
                                          this->rule_,
                                          property,
                                          rna_parsed_path_slice_for_label,
                                          this->is_simple_);
}

void DynamicOverrideTreeView::build_tree_rule(TreeViewOrItem &parent, DynamicOverrideRule &rule)
{
  if (rule.type != DynamicOverrideRuleType::IDData) {
    return;
  }
  RuleViewItem &rule_item = parent.add_tree_item<RuleViewItem>(
      this->context_layout_, this->dynoverride_, rule, this->is_simple_);

  DynamicOverrideRuleIDData &rule_iddata = reinterpret_cast<DynamicOverrideRuleIDData &>(rule);
  for (DynamicOverrideRuleProperty &rule_prop : rule_iddata.properties) {
    rule_item.build_tree_rule_property(rule_item, rule_prop);
  }
}

void DynamicOverrideTreeView::build_tree()
{
  for (DynamicOverrideRule &rule : this->dynoverride_.rules) {
    this->build_tree_rule(*this, rule);
  }
}

static void tree_view_buttons(Layout &layout, Layout &context_layout, DynamicOverride &dynoverride)
{
  PointerRNA *rule_ptr = const_cast<PointerRNA *>(
      context_layout.context_ptr_get("dynamic_override_rule", RNA_DynamicOverrideRule));
  PointerRNA *rule_prop_ptr = const_cast<PointerRNA *>(context_layout.context_ptr_get(
      "dynamic_override_property", RNA_DynamicOverrideRuleProperty));

  /* FIXME Placeholder for 'add' operations. */
  layout.label("", ICON_ADD);

  if (!rule_ptr) {
    BLI_assert(!rule_prop_ptr);
    return;
  }

  DynamicOverrideRule &rule = *rule_ptr->data_as<DynamicOverrideRule>();
  if (rule_prop_ptr) {
    BLI_assert(rule_ptr);

    DynamicOverrideRuleProperty &property = *rule_prop_ptr->data_as<DynamicOverrideRuleProperty>();

    PointerRNA op_data = layout.op("SCENE_OT_dynoverride_remove_rule_property", "", ICON_REMOVE);
    RNA_int_set(&op_data, "session_uid", int(dynoverride.id.session_uid));
    RNA_string_set(&op_data, "rule_name", rule.name);
    RNA_string_set(&op_data, "property_rna_path", property.rna_path);
  }
  else {
    PointerRNA op_data = layout.op("SCENE_OT_dynoverride_remove_rule", "", ICON_REMOVE);
    if (rule.type == DynamicOverrideRuleType::IDData &&
        rule.target_filter.type == DynamicOverrideRuleTargetFilterType::IDSingle)
    {
      RNA_int_set(&op_data, "session_uid", int(dynoverride.id.session_uid));
      RNA_string_set(&op_data, "rule_name", rule.name);
    }
  }

  /* FIXME Placeholder for 'more operations' menu. */
  layout.label("", ICON_TRIA_DOWN);
}

static void rule_buttons(Layout &layout, DynamicOverride & /*dynoverride*/)
{
  PointerRNA *rule_ptr = const_cast<PointerRNA *>(
      layout.context_ptr_get("dynamic_override_rule", RNA_DynamicOverrideRule));
  PointerRNA *rule_prop_ptr = const_cast<PointerRNA *>(
      layout.context_ptr_get("dynamic_override_property", RNA_DynamicOverrideRuleProperty));

  if (rule_prop_ptr) {
    BLI_assert(rule_ptr);
  }

  if (rule_ptr) {
    DynamicOverrideRule &rule = *rule_ptr->data_as<DynamicOverrideRule>();
    if (rule.type != DynamicOverrideRuleType::IDData) {
      return;
    }
    if (rule.target_filter.type != DynamicOverrideRuleTargetFilterType::IDSingle) {
      return;
    }

    Layout &box = layout.box();
    Layout &rule_row = box.row(true);
    rule_row.prop(rule_ptr, "name", {}, {}, ICON_NONE);

    rule_row.prop(rule_ptr,
                  "is_muted",
                  ITEM_R_ICON_ONLY,
                  {},
                  bool(rule.flag & DynamicOverrideRuleFlag::IsMuted) ? ICON_CHECKBOX_DEHLT :
                                                                       ICON_CHECKBOX_HLT);

    PointerRNA rule_filter_ptr = RNA_pointer_create_with_parent(
        *rule_ptr, RNA_DynamicOverrideRuleTargetFilterIDSingle, &rule.target_filter);
    box.prop(&rule_filter_ptr, "target_id", {}, {}, ICON_NONE);

    if (rule_prop_ptr) {
      BLI_assert(rule_ptr);
      DynamicOverrideRuleProperty &property =
          *rule_prop_ptr->data_as<DynamicOverrideRuleProperty>();
      const bool is_prop_invalid = flag_is_set(rule_property_tag_get(property),
                                               DynamicOverrideRulePropertyTag::IsRNAPathInvalid);

      box.separator(1.0f, LayoutSeparatorType::Line);
      Layout &prop_name_row = box.row(true);

      if (is_prop_invalid) {
        prop_name_row.red_alert_set(true);
      }
      prop_name_row.prop(rule_prop_ptr, "rna_path", {}, {}, ICON_NONE);
      prop_name_row.prop(rule_prop_ptr,
                         "is_muted",
                         ITEM_R_ICON_ONLY,
                         {},
                         bool(property.flag & DynamicOverrideRulePropertyFlag::IsMuted) ?
                             ICON_CHECKBOX_DEHLT :
                             ICON_CHECKBOX_HLT);

      if (!is_prop_invalid) {
        Layout &prop_override_row = box.split(0.2f, true);

        DynamicOverrideRuleIDData &iddata_rule = reinterpret_cast<DynamicOverrideRuleIDData &>(
            rule);
        PointerRNA override_values_ptr = RNA_pointer_create_with_parent(
            *rule_ptr, rule_get_runtime_override_values_rna_struct(iddata_rule), &iddata_rule);
        PointerRNA original_values_ptr = RNA_pointer_create_with_parent(
            *rule_ptr, rule_get_runtime_original_values_rna_struct(iddata_rule), &iddata_rule);

        prop_override_row.use_property_decorate_set(true);
        prop_override_row.label("Override:", ICON_NONE);
        prop_override_row.prop(
            &override_values_ptr, rule_property_rna_identifier(property), {}, {}, ICON_NONE);
      }
    }
  }
}

}  // namespace dynoverride

void template_dynamic_override_tree(Layout *layout, bContext *C, Layout *context_layout)
{
  DynamicOverride *dynoverride = CTX_data_dynamic_override(C);

  if (!dynoverride) {
    return;
  }

  Block *block = layout->block();

  AbstractTreeView *tree_view = block_add_view(
      *block,
      "Dynamic Override Tree View",
      std::make_unique<dynoverride::DynamicOverrideTreeView>(*context_layout, *dynoverride, true));
  tree_view->set_context_menu_title("Dynamic Override");
  tree_view->set_default_rows(12);

  Layout &tree_row = layout->row(false);
  Layout &tree_column = tree_row.column(true);
  TreeViewBuilder::build_tree_view(*C, *tree_view, tree_column);
  Layout &tree_buttons_column = tree_row.column(true);
  dynoverride::tree_view_buttons(tree_buttons_column, *context_layout, *dynoverride);

  dynoverride::rule_buttons(*context_layout, *dynoverride);
}

}  // namespace blender::ui
