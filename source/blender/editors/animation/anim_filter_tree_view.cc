/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_rect.hh"
#include "BLI_string.hh"

#include "BKE_animsys.hh"
#include "BKE_context.hh"
#include "BKE_global.hh"
#include "BKE_key.hh"
#include "BKE_library.hh"
#include "BKE_scene.hh"
#include "BKE_scene_context.hh"
#include "BKE_screen.hh"

#include "BLT_translation.hh"

#include "DNA_ID.h"
#include "DNA_action_types.h"
#include "DNA_anim_types.h"
#include "DNA_listBase.h"
#include "DNA_screen_types.h"
#include "DNA_userdef_types.h"

#include "RNA_access.hh"
#include "RNA_path.hh"
#include "RNA_prototypes.hh"

#include "GPU_immediate.hh"
#include "GPU_state.hh"

#include "UI_interface_c.hh"
#include "UI_interface_icons.hh"
#include "UI_interface_layout.hh"
#include "UI_resources.hh"
#include "UI_tree_view.hh"
#include "UI_view2d.hh"

#include "ED_anim_api.hh"
#include "ED_anim_filter.hh"
#include "ED_keyframes_draw.hh"
#include "ED_space_action.hh"
#include "ED_space_graph.hh"
#include "ED_undo.hh"

#include "WM_api.hh"

#include "anim_filter_collect_intern.hh"
#include "anim_filter_draw_intern.hh"

namespace blender::ed::animfilter {

/* Returns the char * and max length of the name string. */
static PropertyRNA *name_prop_from_rna(PointerRNA &ptr)
{
  if (!ptr.has_data() || !ID_IS_EDITABLE(ptr.owner_id)) {
    return nullptr;
  }

  return RNA_struct_name_property(ptr.type);
}

static int icon_from_rna_pointer(const PointerRNA &ptr)
{
  /* Special cases for which we don't want icons. */
  if (ptr.type == RNA_FCurve) {
    return ICON_NONE;
  }
  const int icon = RNA_struct_ui_icon(ptr.type);
  /* The above returns ICON_DOT as a default. */
  if (icon != ICON_DOT) {
    return icon;
  }
  return ICON_NONE;
}

/* Returns the correct color given the FCurve::color_mode. */
static uchar4 get_fcurve_color(FCurve &fcurve)
{
  uchar4 color(255);
  switch (fcurve.color_mode) {
    case FCURVE_COLOR_CUSTOM: {
      color = uchar4(fcurve.color[0], fcurve.color[1], fcurve.color[2], 255);
      break;
    }
    case FCURVE_COLOR_AUTO_RGB: {
      switch (fcurve.array_index) {
        case 0:
          ui::theme::get_color_3ubv(TH_AXIS_X, color);
          break;
        case 1:
          ui::theme::get_color_3ubv(TH_AXIS_Y, color);
          break;
        case 2:
          ui::theme::get_color_3ubv(TH_AXIS_Z, color);
          break;
        default:
          color[0] = 0.3f * 255;
          color[1] = 0.8f * 255;
          color[2] = 1.0f * 255;
          break;
      }
      break;
    }
    case FCURVE_COLOR_AUTO_YRGB: {
      switch (fcurve.array_index) {
        case 1:
          ui::theme::get_color_3ubv(TH_AXIS_X, color);
          break;
        case 2:
          ui::theme::get_color_3ubv(TH_AXIS_Y, color);
          break;
        case 3:
          ui::theme::get_color_3ubv(TH_AXIS_Z, color);
          break;

        case 0: {
          ui::theme::get_color_3ubv(TH_AXIS_W, color);
          break;
        }

        default:
          color[0] = 0.3f * 255;
          color[1] = 0.8f * 255;
          color[2] = 1.0f * 255;
          break;
      }
      break;
    }
    case FCURVE_COLOR_AUTO_RAINBOW:
    default: {
      /* TODO: This relies on `getcolor_fcurve_rainbow` being called beforehand. That function
       * relies on knowing how many channels there are so we can't just call it here. Rewrite that
       * function to work based on some hash of the FCurve. */
      color = uchar4(fcurve.color[0] * 255, fcurve.color[1] * 255, fcurve.color[2] * 255, 255);
      break;
    }
  }
  if (!(fcurve.flag & FCURVE_VISIBLE)) {
    color[3] *= 0.3;
  }
  return color;
}

static bool get_actiongroup_color(const bActionGroup *agrp, uchar4 &r_color)
{
  if (!agrp) {
    return false;
  }

  const int8_t color_index = agrp->customCol;
  if (color_index == 0) {
    return false;
  }

  const ThemeWireColor *wire_color;
  if (color_index < 0) {
    wire_color = &agrp->cs;
  }
  else {
    const bTheme *btheme = ui::theme::theme_get();
    wire_color = &btheme->tarm[(color_index - 1)];
  }

  r_color[0] = wire_color->solid[0];
  r_color[1] = wire_color->solid[1];
  r_color[2] = wire_color->solid[2];
  return true;
}

static BIFIconID icon_for_channel_setting(const ChannelSettingKey key,
                                          const ChannelSettingValue value)
{
  switch (key) {
    case ChannelSettingKey::VISIBLE_ANIM_EDITOR:
    /* This uses an identical icon which is not a problem right now because the settings are never
     * shown together in an editor. */
    case ChannelSettingKey::VISIBLE_V3D:
      if (value == ChannelSettingValue::OFF) {
        return ICON_HIDE_ON;
      }
      else {
        return ICON_HIDE_OFF;
      }
    case ChannelSettingKey::LOCKED:
      if (value == ChannelSettingValue::ON) {
        return ICON_LOCKED;
      }
      else {
        return ICON_UNLOCKED;
      }
    case ChannelSettingKey::EVALUATE:
      if (value == ChannelSettingValue::OFF) {
        return ICON_CHECKBOX_DEHLT;
      }
      else {
        return ICON_CHECKBOX_HLT;
      }
    case ChannelSettingKey::MODIFIERS_ENABLED:
      if (value == ChannelSettingValue::OFF) {
        return ICON_MODIFIER_OFF;
      }
      else {
        return ICON_MODIFIER_ON;
      }
    case ChannelSettingKey::_MAX:
      break;
  }
  BLI_assert_unreachable();
  return ICON_NONE;
}

/**
 * Returns the AnimfilterSpaceRuntime of the ScrArea in this bContext or a nullptr if the area
 * doesn't have it.
 */
static AnimfilterSpaceRuntime *get_animfilter_runtime_from_context(bContext &C)
{
  ScrArea *area = CTX_wm_area(&C);
  if (!area) {
    return nullptr;
  }
  switch (area->spacetype) {
    case SPACE_ACTION: {
      SpaceAction *space_action = area->spacedata.first_as<SpaceAction>();
      return &space_action->runtime->animfilter_runtime;
    }
    case SPACE_GRAPH: {
      SpaceGraph *space_graph = area->spacedata.first_as<SpaceGraph>();
      return &space_graph->runtime->animfilter_runtime;
    }
    default:
      break;
  }
  BLI_assert_unreachable();
  return nullptr;
}

class ChannelTreeView;
class ChannelItem : public ui::AbstractTreeViewItem {
  /* Keeping a reference to the short-lived AnimationChannel is fine, because the ChannelItem is
   * short-lived as well. Only specific properties are carried over between draw calls (see
   * #AbstractTreeViewItem::update_from_old().
   *
   * The correctness does depend on the channels being stored on the runtime data of the space
   * until the next redraw. */
  AnimationChannel &channel_;

  /* Cached locally for convenience and for access after the above channel has been freed. */
  PointerRNA source_;
  ChannelIdentifier chan_ident_;
  std::unique_ptr<AbstractChannelAPI> channel_api_;

 public:
  ChannelItem(AnimationChannel &channel)
      : channel_(channel), source_(channel.source()), chan_ident_(channel.identifier())
  {
    this->channel_api_ = create_channel_api(channel);
  }

  void build_row(ui::Layout &layout) override;

  void on_collapse_change(bContext &C, const bool is_collapsed) override
  {
    AnimfilterSpaceRuntime *animfilter_runtime = get_animfilter_runtime_from_context(C);
    if (!animfilter_runtime) {
      /* The getter already asserts but we shouldn't crash in a release build. */
      return;
    }
    AnimationChannelUIState &channel_state = animfilter_runtime->channel_state_for_update(
        channel_.identifier());
    /* Store the expanded/collapsed state. */
    channel_state.is_collapsed = is_collapsed;

    /* Store the UI change on the channel itself, as it can be long-lived and will only read the
     * space-data once. */
    if (channel_.type() == AnimationChannelType::SUMMARY) {
      SummaryChannel &summary = dynamic_cast<SummaryChannel &>(channel_);
      summary.set_collapsed(is_collapsed);
    }

    /* Trigger redrawing of the keys. */
    WM_event_add_notifier(&C, NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, nullptr);
  }

  std::optional<bool> should_be_collapsed() const override
  {
    if (channel_.type() != AnimationChannelType::SUMMARY) {
      return {}; /* Only summary channels have a way to collapse/expand them. */
    }
    const SummaryChannel &summary = dynamic_cast<const SummaryChannel &>(channel_);
    return summary.is_collapsed();
  }

  std::optional<bool> should_be_selected() const override
  {
    return this->channel_api_->is_selected();
  }

  std::optional<uchar4> get_background_color() const override;

  void set_selected(const bContext &C, bool select) override;
  void on_activate(bContext &C) override;
  std::optional<bool> should_be_active() const override;

 protected:
  bool matches(const AbstractViewItem &other) const override
  {
    const ChannelItem &other_channel_item = dynamic_cast<const ChannelItem &>(other);
    return this->chan_ident_ == other_channel_item.chan_ident_;
  }

  bool supports_renaming() const override
  {
    PropertyRNA *prop = name_prop_from_rna(const_cast<PointerRNA &>(this->source_));
    if (!prop) {
      return false;
    }
    /* The UX on this could be improved by calling RNA_property_editable_info() and showing the
     * 'disabled' message somewhere. */
    return RNA_property_editable(&this->source_, prop);
  }

  StringRef get_rename_string() const override
  {
    return this->channel_.label();
  }

  bool rename(const bContext &C, StringRefNull new_name) override
  {
    PropertyRNA *prop = name_prop_from_rna(this->source_);
    RNA_property_string_set(&this->source_, prop, new_name.c_str());
    RNA_property_update(&const_cast<bContext &>(C), &this->source_, prop);

    ED_undo_push(&const_cast<bContext &>(C), "Rename Animation Channel");

    label_ = new_name;
    return true;
  }

  /* The channel row consists of a few different parts, from left to right. Not every channel type
   * supports all of these. */
  std::optional<const uchar4> get_row_channel_color();
  struct SliderProperty {
    PointerRNA ptr;
    PropertyRNA *prop;
    int array_index;
  };
  std::optional<SliderProperty> get_row_slider_property();
  void build_row_settings(const ChannelTreeView &tree_view, ui::Layout &layout);
  std::optional<const uchar4> get_row_parent_color();
};

class ChannelTreeView : public ui::AbstractTreeView {
  ChannelArena &arena_;
  SummaryChannel &root_;
  const ChannelTreeSettings tree_settings_;

  void add_channel_recursive(TreeViewItemContainer &container, AnimationChannel &channel)
  {
    /* Create the tree item for the channel. */
    const ChannelIdentifier chan_ident = channel.identifier();
    ChannelItem &item = container.add_tree_item<ChannelItem>(channel);
    item.select_on_click_set();

    /* Recurse into children. */
    if (channel.type() == AnimationChannelType::SUMMARY) {
      SummaryChannel &summary = static_cast<SummaryChannel &>(channel);
      for (AnimationChannel *child : summary.children()) {
        add_channel_recursive(item, *child);
      }
    }
  }

 public:
  ChannelTreeView(ChannelArena &arena, const ChannelTreeSettings &tree_settings)
      : arena_(arena), root_(*arena.root()), tree_settings_(tree_settings)
  {
  }

  void build_tree() override
  {
    if (tree_settings_.show_summary) {
      this->add_channel_recursive(*this, root_);
    }
    else {
      for (AnimationChannel *child : root_.children()) {
        this->add_channel_recursive(*this, *child);
      }
    }
  }

  bool do_selection_syncing() const
  {
    return tree_settings_.do_selection_syncing;
  }
  bool show_channel_setting(ChannelSettingKey key) const
  {
    return !tree_settings_.setting_blocklist.contains(key);
  }
  bool show_channel_color_rect() const
  {
    return tree_settings_.show_channel_color_rect;
  }
  bool show_channel_group_color_rect() const
  {
    return tree_settings_.show_channel_group_color_rect;
  }

  /**
   * Whether this is a channel tree for the shape key editor.
   *
   * In general we want to avoid "is this X editor" queries for UI differences,
   * but the shape key editor is different/strange in several ways that are
   * nonsensical outside of its context. So rather than itemize them all, we
   * just check if we're in the shape key editor or not.
   *
   * In the future we may want to revisit the shape key editor design to make
   * it only differ in ways that are also (potentially) meaningful outside of
   * its context, and then properly itemize those.
   */
  bool is_shape_key_editor() const
  {
    return tree_settings_.is_shape_key_editor;
  }

  bool show_property_sliders() const
  {
    return tree_settings_.show_property_sliders;
  }

  AnimationChannel *active_channel() const
  {
    return arena_.active_channel();
  }
  std::optional<ChannelIdentifier> active_channel_ident_get() const
  {
    return arena_.active_channel_identifier();
  }
  void active_channel_ident_set(std::optional<ChannelIdentifier> channel_identifier)
  {
    arena_.active_channel_identifier_set(channel_identifier);
  }
};

/* A few functions need to be defined after the ChannelTreeView class. */
void ChannelItem::set_selected(const bContext &C, const bool select)
{
  AbstractTreeViewItem::set_selected(C, select);

  if (this->channel_api_->is_selected() == select) {
    /* No change to selection state. This can easily happen, as set_selected() is called on every
     * tree item on rebuild of the tree (i.e. every redraw of the region). */
    return;
  }

  /* This flushes the selection state to the data, which is then read in the constructor. */
  const ChannelTreeView &tree_view = static_cast<ChannelTreeView &>(this->get_tree_view());
  this->channel_api_->set_selected(C, select, tree_view.do_selection_syncing());
}

void ChannelItem::on_activate(bContext &C)
{
  ChannelTreeView &tree_view = static_cast<ChannelTreeView &>(this->get_tree_view());
  tree_view.active_channel_ident_set(this->chan_ident_);
  this->channel_api_->set_active(C, tree_view.do_selection_syncing());

  /* When the active channel changes, the new active channel may have different tags.
   * Any data that is derived from those tags has to be refreshed. */
  WM_event_add_notifier(&C, NC_ANIMATION, nullptr);
}

std::optional<bool> ChannelItem::should_be_active() const
{
  const ChannelTreeView &tree_view = static_cast<ChannelTreeView &>(this->get_tree_view());
  /* Ideally, this would compare channel identifiers. Instead, it does a lookup and compares
   * pointers, because the identifiers are not perfectly unique. However, the AbstractView code
   * requires at most one item to be active. By doing a lookup and comparing pointers, "the active
   * channel" is reduced to "the first channel that matches the active channel identifier". */
  return &this->channel_ == tree_view.active_channel();
}

std::optional<const uchar4> ChannelItem::get_row_channel_color()
{
  if (channel_.type() != AnimationChannelType::DATA) {
    return {};
  }

  DataChannel &data_channel = static_cast<DataChannel &>(channel_);
  if (data_channel.data_type() != DataChannelType::FCURVE) {
    /* For now, only F-Curves have a channel color. */
    return {};
  }

  FCurve *fcurve = data_channel.source().data_as<FCurve>();
  return get_fcurve_color(*fcurve);
}

std::optional<ChannelItem::SliderProperty> ChannelItem::get_row_slider_property()
{
  const ChannelTreeView &tree_view = static_cast<ChannelTreeView &>(this->get_tree_view());

  /* Special case for shape key summary channels in shape key mode of dopesheet. */
  if (tree_view.is_shape_key_editor() && channel_.type() == AnimationChannelType::SUMMARY &&
      channel_.source_is_type(RNA_ShapeKey))
  {
    const SummaryChannel &summary_channel = static_cast<const SummaryChannel &>(channel_);
    if (!summary_channel.children().is_empty() && !this->is_collapsed()) {
      return {};
    }

    PointerRNA key_block_ptr = this->channel_.source();
    PointerRNA ptr;
    PropertyRNA *prop;
    if (!RNA_path_resolve_property(&key_block_ptr,
                                   {
                                       rna_path::Item(rna_path::Member("value"_ustr)),
                                   },
                                   &ptr,
                                   &prop))
    {
      return {};
    }
    return SliderProperty{ptr, prop, {}};
  }

  if (channel_.type() != AnimationChannelType::DATA) {
    return {};
  }
  const DataChannel &data_channel = static_cast<DataChannel &>(channel_);
  if (data_channel.data_type() != DataChannelType::FCURVE) {
    /* For now, only F-Curves have sliders. */
    return {};
  }

  const PointerRNA animated_id_ptr = data_channel.tags().source_of_first_tag(
      ChannelTagType::ANIMATED_ID);
  if (!animated_id_ptr.has_data()) {
    return {};
  }

  FCurve *fcurve = data_channel.source().data_as<FCurve>();
  PointerRNA ptr;
  PropertyRNA *prop;
  if (!RNA_path_resolve_property(&animated_id_ptr, fcurve->rna_path_parsed(), &ptr, &prop)) {
    return {};
  }

  return SliderProperty{ptr, prop, fcurve->array_index};
}

void ChannelItem::build_row_settings(const ChannelTreeView &tree_view, ui::Layout &layout)
{
  /* Special case for shape key mode of dopesheet. */
  if (tree_view.is_shape_key_editor()) {
    if (channel_.type() != AnimationChannelType::SUMMARY || !channel_.source_is_type(RNA_ShapeKey))
    {
      /* Only the shape key summary channels get settings. Otherwise it's easy to
       * confuse e.g. the checkbox for enabling/disabling f-curves with the checkbox
       * for enabling/disabling the shape key itself.
       *
       * In the future we can revisit this, but for now this keeps things more consistent
       * with the old animfilter system. */
      return;
    }
    PointerRNA key_block_ptr = this->channel_.source();
    layout.prop(&key_block_ptr, "mute", ui::eUI_Item_Flag(0), "", ICON_NONE);
    layout.prop(&key_block_ptr, "lock_shape", ui::eUI_Item_Flag(0), "", ICON_NONE);
    return;
  }

  const ChannelSettings &settings = channel_.channel_settings();
  for (const int setting_int : IndexRange(int(ChannelSettingKey::_MAX))) {
    const ChannelSettingKey key = ChannelSettingKey(setting_int);
    if (!tree_view.show_channel_setting(key)) {
      continue;
    }
    ChannelSettingState state = settings.get_state(key);
    if (!state.is_defined()) {
      continue;
    }
    ui::Button *but = ui::uiDefIconBut(layout.block(),
                                       ui::ButtonType::ButToggle,
                                       icon_for_channel_setting(key, state.value),
                                       0,
                                       0,
                                       UI_UNIT_X,
                                       this->get_tree_view().row_height(),
                                       nullptr,
                                       0,
                                       0,
                                       "");
    button_flag_enable(but, ui::BUT_DRAG_LOCK_X | ui::BUT_UNDO);
    if (!state.enabled) {
      button_flag_enable(but, ui::BUT_INACTIVE);
    }
    /* Passing the int value as the void pointer. */
    button_func_set(
        but, setting_button_pushed, reinterpret_cast<void *>(intptr_t(setting_int)), nullptr);
    button_func_pushed_state_set(
        but, [state](const ui::Button &) { return state.value == ChannelSettingValue::ON; });
  }
}

std::optional<const uchar4> ChannelItem::get_row_parent_color()
{
  /* For now, this is only implemented for F-Curves and F-Curve Groups. */
  const bActionGroup *group = nullptr;

  if (channel_.source_is_type(RNA_ActionGroup)) {
    group = channel_.source().data_as<bActionGroup>();
  }
  else if (channel_.source_is_type(RNA_FCurve)) {
    const FCurve *fcurve = channel_.source().data_as<FCurve>();
    group = fcurve->grp;
  }
  if (!group) {
    return {};
  }

  uchar4 color(255);
  if (!get_actiongroup_color(group, color)) {
    return {};
  }
  return color;
}

std::optional<uchar4> ChannelItem::get_background_color() const
{
  if (this->channel_.type() == AnimationChannelType::DATA) {
    return std::nullopt;
  }
  uchar4 color = channel_color_from_rna_pointer(this->channel_.source());
  /* This makes the tree view colors brighter than the key 'swimlanes'.
   * Skipping this will break the background color of the active tree item, making it appear
   * completely transparent */
  color[3] = 255;
  return color;
}

/* Callback for when the user changes channel slider values. Auto-inserts keys. */
static void channel_slider_autokey_callback(bContext *C, void *channel_voidp, void * /*arg2*/)
{
  AnimationChannel &channel = *static_cast<AnimationChannel *>(channel_voidp);

  Scene *scene = bke::scene_or_sequencer_scene_from_context(*C);
  Main *bmain = CTX_data_main(C);
  BLI_assert(scene != nullptr);
  BLI_assert(bmain != nullptr);
  const float cfra = BKE_scene_frame_get(scene);
  const AnimationEvalContext anim_eval_context = BKE_animsys_eval_context_construct(
      CTX_data_depsgraph_pointer(C), cfra);

  if (channel.type() == AnimationChannelType::SUMMARY) {
    /* Shape key summary channel special case.
     *
     * This should only ever come up in the shape key editor mode of
     * the dope sheet, since that's the only place where the shape
     * key summary channel gets a silder.
     *
     * Our approach here is to simply key the shape key's `value`
     * property directly, rather than specifying an FCurve. The rationale
     * is that `value` slider on a shape key *summary channel* does not
     * represent any particular FCurve, it only represents the property. */

    SummaryChannel &summary_channel = static_cast<SummaryChannel &>(channel);
    if (summary_channel.tag_type() != ChannelTagType::SHAPE_KEY) {
      return;
    }

    ChannelTag *tag = summary_channel.tags().first_by_type(ChannelTagType::SHAPE_KEY);
    if (tag == nullptr) {
      return;
    }

    const PointerRNA &shape_key_ptr = tag->source_data();
    Key *key = id_cast<Key *>(shape_key_ptr.owner_id);
    BLI_assert(key != nullptr);
    KeyBlock *key_block = shape_key_ptr.data_as<KeyBlock>();
    BLI_assert(key_block != nullptr);

    PointerRNA id_rna_pointer = RNA_id_pointer_create(&key->id);
    const std::optional<std::string> rna_path = BKE_keyblock_curval_rnapath_get(key, key_block);
    if (!rna_path) {
      return;
    }

    animrig::insert_keyframes(bmain,
                              &id_rna_pointer,
                              std::nullopt,
                              {{*rna_path, {}, {}}},
                              std::nullopt,
                              anim_eval_context,
                              eBezTriple_KeyframeType(scene->toolsettings->keyframe_type),
                              animrig::get_keyframing_flags(scene));
    return;
  }

  /* There are only two animation channel types, so if it wasn't a summary, it must be data. */
  BLI_assert(channel.type() == AnimationChannelType::DATA);
  if (channel.type() != AnimationChannelType::DATA) {
    return;
  }

  DataChannel &data_channel = static_cast<DataChannel &>(channel);
  insert_key_on_data_channel(data_channel, *bmain, anim_eval_context, *scene);

  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_ADDED, nullptr);
}

void ChannelItem::build_row(ui::Layout &layout)
{
  const ChannelTreeView &tree_view = static_cast<ChannelTreeView &>(this->get_tree_view());

  /* Draw the channel color. */
  if (tree_view.show_channel_color_rect()) {
    const std::optional<const uchar4> color = this->get_row_channel_color();
    if (color) {
      ui::Block *block = layout.block();
      block_emboss_set(block, ui::EmbossType::Emboss);
      ui::Button *but = uiDefBut(block,
                                 ui::ButtonType::Roundbox,
                                 "",
                                 0,
                                 0,
                                 UI_UNIT_X / 3.0,
                                 UI_UNIT_Y,
                                 nullptr,
                                 0.0,
                                 0.0,
                                 "");
      ui::button_color_set(but, *color);
      block_emboss_set(block, ui::EmbossType::None);
    }
  }

  /* Draw the label. */
  layout.label(channel_.label(), icon_from_rna_pointer(channel_.source()));

  /* Draw the property sliders. */
  if (tree_view.show_property_sliders()) {
    std::optional<SliderProperty> slider_prop = get_row_slider_property();
    if (slider_prop) {
      ui::Block *block = layout.block();
      block_emboss_set(block, ui::EmbossType::Emboss);

      /* Create the slider button, and assign callback that always auto-keys. */
      ui::Button *but = uiDefAutoButR(block,
                                      &slider_prop->ptr,
                                      slider_prop->prop,
                                      slider_prop->array_index,
                                      "",
                                      ICON_NONE,
                                      0,
                                      0,
                                      4.0 * UI_UNIT_X, /* Same as in old animfilter system. */
                                      this->get_tree_view().row_height());
      button_func_set(but, channel_slider_autokey_callback, &this->channel_, nullptr);

      block_emboss_set(block, ui::EmbossType::None);
    }
  }

  /* Draw the channel settings. */
  this->build_row_settings(tree_view, layout);

  /* Draw the parent color. */
  if (tree_view.show_channel_group_color_rect()) {
    const std::optional<const uchar4> color = this->get_row_parent_color();
    if (color) {
      ui::Block *block = layout.block();
      block_emboss_set(block, ui::EmbossType::Emboss);
      ui::Button *but = uiDefBut(block,
                                 ui::ButtonType::Roundbox,
                                 "",
                                 0,
                                 0,
                                 UI_UNIT_X / 3.0,
                                 UI_UNIT_Y,
                                 nullptr,
                                 0.0,
                                 0.0,
                                 "");
      ui::button_color_set(but, *color);
      block_emboss_set(block, ui::EmbossType::None);
    }
  }
}

std::unique_ptr<ui::AbstractTreeView> build_channel_tree_view(
    ChannelArena &arena, const ChannelTreeSettings &tree_settings)
{
  return std::make_unique<ChannelTreeView>(arena, tree_settings);
}

}  // namespace blender::ed::animfilter
