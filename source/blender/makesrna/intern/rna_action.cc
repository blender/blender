/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_action_types.h"
#include "DNA_anim_types.h"
#include "DNA_scene_types.h"

#include "BLT_translation.hh"

#include "BKE_action.hh"
#include "BKE_blender.hh"
#include "BKE_fcurve.hh"
#include "BKE_report.hh"

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "ANIM_action.hh"

#include "WM_types.hh"

namespace blender {

/* Disabled for now, see comment in `rna_def_action_layer()` for more info. */
#if 0
const EnumPropertyItem rna_enum_layer_mix_mode_items[] = {
    {int(animrig::Layer::MixMode::Replace),
     "REPLACE",
     0,
     "Replace",
     "Channels in this layer override the same channels from underlying layers"},
    {int(animrig::Layer::MixMode::Offset),
     "OFFSET",
     0,
     "Offset",
     "Channels in this layer are added to underlying layers as sequential operations"},
    {int(animrig::Layer::MixMode::Add),
     "ADD",
     0,
     "Add",
     "Channels in this layer are added to underlying layers on a per-channel basis"},
    {int(animrig::Layer::MixMode::Subtract),
     "SUBTRACT",
     0,
     "Subtract",
     "Channels in this layer are subtracted to underlying layers on a per-channel basis"},
    {int(animrig::Layer::MixMode::Multiply),
     "MULTIPLY",
     0,
     "Multiply",
     "Channels in this layer are multiplied with underlying layers on a per-channel basis"},
    {0, nullptr, 0, nullptr, nullptr},
};
#endif

const EnumPropertyItem rna_enum_strip_type_items[] = {
    {int(animrig::Strip::Type::Keyframe),
     "KEYFRAME",
     0,
     "Keyframe",
     "Strip containing keyframes on F-Curves"},
    {0, nullptr, 0, nullptr, nullptr},
};

/* Cannot use rna_enum_dummy_DEFAULT_items because the UNSPECIFIED entry needs
 * to exist as it is the default. */
const EnumPropertyItem default_ActionSlot_target_id_type_items[] = {
    {0,
     "UNSPECIFIED",
     ICON_NONE,
     "Unspecified",
     "Not yet specified. When this slot is first assigned to a data-block, this will be set to "
     "the type of that data-block"},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <algorithm>

#  include "BLI_listbase.hh"
#  include "BLI_math_base_c.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

#  include "BKE_animsys.hh"
#  include "BKE_fcurve.hh"
#  include "BKE_main.hh"
#  include "BKE_report.hh"

#  include "DEG_depsgraph.hh"

#  include "ANIM_action.hh"
#  include "ANIM_animdata.hh"
#  include "ED_anim_api.hh"

#  include "WM_api.hh"

#  include "UI_interface_icons.hh"

#  include "ANIM_action_legacy.hh"
#  include "ANIM_fcurve.hh"
#  include "ANIM_keyframing.hh"

#  include <fmt/format.h>

namespace blender {

static animrig::Action &rna_action(const PointerRNA *ptr)
{
  return reinterpret_cast<bAction *>(ptr->owner_id)->wrap();
}

static animrig::Slot &rna_data_slot(const PointerRNA *ptr)
{
  BLI_assert(ptr->type == RNA_ActionSlot);
  return reinterpret_cast<ActionSlot *>(ptr->data)->wrap();
}

static animrig::Layer &rna_data_layer(const PointerRNA *ptr)
{
  return reinterpret_cast<ActionLayer *>(ptr->data)->wrap();
}

static animrig::Strip &rna_data_strip(const PointerRNA *ptr)
{
  return reinterpret_cast<ActionStrip *>(ptr->data)->wrap();
}

/* Disabled for now, see comment in `rna_def_action_layer()` for more info. */
#  if 0
static void rna_Action_tag_animupdate(Main * /*main*/, Scene * /*scene*/, PointerRNA *ptr)
{
  animrig::Action &action = rna_action(ptr);
  DEG_id_tag_update(&action.id, ID_RECALC_ANIMATION);
}
#  endif

static animrig::Channelbag &rna_data_channelbag(const PointerRNA *ptr)
{
  return reinterpret_cast<ActionChannelbag *>(ptr->data)->wrap();
}

template<typename T>
static void rna_iterator_array_begin(CollectionPropertyIterator *iter,
                                     PointerRNA *ptr,
                                     Span<T *> items)
{
  rna_iterator_array_begin(iter, ptr, (void *)items.data(), sizeof(T *), items.size(), 0, nullptr);
}

template<typename T>
static void rna_iterator_array_begin(CollectionPropertyIterator *iter,
                                     PointerRNA *ptr,
                                     MutableSpan<T *> items)
{
  rna_iterator_array_begin(iter, ptr, (void *)items.data(), sizeof(T *), items.size(), 0, nullptr);
}

static PointerRNA rna_ActionSlots_active_get(PointerRNA *ptr)
{
  animrig::Action &action = rna_action(ptr);
  animrig::Slot *active_slot = action.slot_active_get();

  if (!active_slot) {
    return {};
  }
  return RNA_pointer_create_discrete(&action.id, RNA_ActionSlot, active_slot);
}

static void rna_ActionSlots_active_set(PointerRNA *ptr,
                                       PointerRNA value,
                                       struct ReportList * /*reports*/)
{
  animrig::Action &action = rna_action(ptr);

  if (value) {
    animrig::Slot &slot = rna_data_slot(&value);
    action.slot_active_set(slot.handle);
  }
  else {
    action.slot_active_set(animrig::Slot::unassigned);
  }
}

static ActionSlot *rna_Action_slots_new(
    bAction *dna_action, Main *bmain, bContext *C, ReportList *reports, int type, const char *name)
{
  animrig::Action &action = dna_action->wrap();

  if (name[0] == 0) {
    BKE_reportf(reports, RPT_ERROR, "Invalid slot name '%s': name must not be empty.", name);
    return nullptr;
  }

  animrig::Slot *slot = &action.slot_add_for_id_type(ID_Type(type));
  action.slot_display_name_set(*bmain, *slot, name);

  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN, nullptr);
  return slot;
}

void rna_Action_slots_remove(bAction *dna_action,
                             bContext *C,
                             ReportList *reports,
                             PointerRNA *slot_ptr)
{
  animrig::Action &action = dna_action->wrap();
  animrig::Slot &slot = rna_data_slot(slot_ptr);
  if (!action.slot_remove(slot)) {
    BKE_report(reports, RPT_ERROR, "This slot does not belong to this Action");
    return;
  }

  slot_ptr->invalidate();
  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN, nullptr);
  DEG_id_tag_update(&action.id, ID_RECALC_ANIMATION);
}

static void rna_iterator_action_layers_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  animrig::Action &action = rna_action(ptr);
  rna_iterator_array_begin(iter, ptr, action.layers());
}

static int rna_iterator_action_layers_length(PointerRNA *ptr)
{
  animrig::Action &action = rna_action(ptr);
  return action.layers().size();
}

static ActionLayer *rna_Action_layers_new(bAction *dna_action,
                                          bContext *C,
                                          ReportList *reports,
                                          const char *name)
{
  animrig::Action &action = dna_action->wrap();

  if (action.layers().size() >= 1) {
    /* Not allowed to have more than one layer, for now. This limitation is in
     * place until working with multiple animated IDs is fleshed out better. */
    BKE_report(reports, RPT_ERROR, "An Action may not have more than one layer");
    return nullptr;
  }

  animrig::Layer &layer = action.layer_add(name);

  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN, nullptr);
  return &layer;
}

void rna_Action_layers_remove(bAction *dna_action,
                              bContext *C,
                              ReportList *reports,
                              PointerRNA *layer_ptr)
{
  animrig::Action &action = dna_action->wrap();
  animrig::Layer &layer = rna_data_layer(layer_ptr);
  if (!action.layer_remove(layer)) {
    BKE_report(reports, RPT_ERROR, "This layer does not belong to this Action");
    return;
  }

  layer_ptr->invalidate();
  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN, nullptr);
  DEG_id_tag_update(&action.id, ID_RECALC_ANIMATION);
}

static void rna_iterator_animation_slots_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  animrig::Action &action = rna_action(ptr);
  rna_iterator_array_begin(iter, ptr, action.slots());
}

static int rna_iterator_animation_slots_length(PointerRNA *ptr)
{
  animrig::Action &action = rna_action(ptr);
  return action.slots().size();
}

static std::optional<std::string> rna_ActionSlot_path(const PointerRNA *ptr)
{
  animrig::Slot &slot = rna_data_slot(ptr);

  char identifier_esc[sizeof(slot.identifier) * 2];
  BLI_str_escape(identifier_esc, slot.identifier);
  return fmt::format("slots[\"{}\"]", identifier_esc);
}

int rna_ActionSlot_target_id_type_icon_get(PointerRNA *ptr)
{
  animrig::Slot &slot = rna_data_slot(ptr);
  return ui::icon_from_idcode(slot.idtype);
}

/* Name functions that ignore the first two ID characters */
void rna_ActionSlot_name_display_get(PointerRNA *ptr, char *value)
{
  animrig::Slot &slot = rna_data_slot(ptr);
  slot.identifier_without_prefix().copy_unsafe(value);
}

int rna_ActionSlot_name_display_length(PointerRNA *ptr)
{
  animrig::Slot &slot = rna_data_slot(ptr);
  return slot.identifier_without_prefix().size();
}

static void rna_ActionSlot_name_display_set(PointerRNA *ptr, const char *name)
{
  animrig::Action &action = rna_action(ptr);
  animrig::Slot &slot = rna_data_slot(ptr);
  const StringRef name_ref(name);

  if (name_ref.is_empty()) {
    WM_global_report(RPT_ERROR, "Action slot display names cannot be empty");
    return;
  }

  action.slot_display_name_define(slot, name);
}

static void rna_ActionSlot_identifier_set(PointerRNA *ptr, const char *identifier)
{
  animrig::Action &action = rna_action(ptr);
  animrig::Slot &slot = rna_data_slot(ptr);
  const StringRef identifier_ref(identifier);

  if (identifier_ref.size() < animrig::Slot::identifier_length_min) {
    WM_global_report(RPT_ERROR, "Action slot identifiers should be at least three characters");
    return;
  }

  /* Sanity check. These should never be out of sync in higher-level code. */
  BLI_assert(slot.idtype_string() == slot.identifier_prefix());

  const std::string identifier_with_correct_prefix = slot.idtype_string() +
                                                     identifier_ref.substr(2);

  if (identifier_with_correct_prefix != identifier_ref) {
    WM_global_reportf(
        RPT_WARNING,
        "Attempted to set slot identifier to \"%s\", but the type prefix does not match the "
        "slot's 'target_id_type' \"%s\". Setting to \"%s\" instead.\n",
        identifier,
        slot.idtype_string().c_str(),
        identifier_with_correct_prefix.c_str());
  }

  action.slot_identifier_define(slot, identifier_with_correct_prefix);
}

static void rna_ActionSlot_identifier_update(Main *bmain, Scene *, PointerRNA *ptr)
{
  animrig::Action &action = rna_action(ptr);
  animrig::Slot &slot = rna_data_slot(ptr);
  action.slot_identifier_propagate(*bmain, slot);
}

static CollectionVector rna_ActionSlot_users(struct ActionSlot *self, Main *bmain)
{
  animrig::Slot &slot = self->wrap();
  const Span<ID *> slot_users = slot.users(*bmain);

  CollectionVector vector{};
  vector.items.resize(slot_users.size());
  for (const int i : slot_users.index_range()) {
    vector.items[i] = RNA_id_pointer_create(slot_users[i]);
  }

  return vector;
}

static ActionSlot *rna_ActionSlot_duplicate(ID *action_id, const ActionSlot *self)
{
  animrig::Action &action = reinterpret_cast<bAction *>(action_id)->wrap();
  const animrig::Slot &source_slot = self->wrap();

  animrig::Slot &dupli_slot = animrig::duplicate_slot(action, source_slot);
  return &dupli_slot;
}

static std::optional<std::string> rna_ActionLayer_path(const PointerRNA *ptr)
{
  animrig::Layer &layer = rna_data_layer(ptr);

  char name_esc[sizeof(layer.name) * 2];
  BLI_str_escape(name_esc, layer.name);
  return fmt::format("layers[\"{}\"]", name_esc);
}

static void rna_iterator_ActionLayer_strips_begin(CollectionPropertyIterator *iter,
                                                  PointerRNA *ptr)
{
  animrig::Layer &layer = rna_data_layer(ptr);
  rna_iterator_array_begin(iter, ptr, layer.strips());
}

static int rna_iterator_ActionLayer_strips_length(PointerRNA *ptr)
{
  animrig::Layer &layer = rna_data_layer(ptr);
  return layer.strips().size();
}

static StructRNA *rna_ActionStrip_refine(PointerRNA *ptr)
{
  animrig::Strip &strip = static_cast<ActionStrip *>(ptr->data)->wrap();

  switch (strip.type()) {
    case animrig::Strip::Type::Keyframe:
      return RNA_ActionKeyframeStrip;
  }
  return RNA_UnknownType;
}

ActionStrip *rna_ActionStrips_new(
    ID *dna_action_id, ActionLayer *dna_layer, bContext *C, ReportList *reports, const int type)
{
  const animrig::Strip::Type strip_type = animrig::Strip::Type(type);

  animrig::Layer &layer = dna_layer->wrap();

  if (layer.strips().size() >= 1) {
    /* Not allowed to have more than one strip, for now. This limitation is in
     * place until working with layers is fleshed out better. */
    BKE_report(reports, RPT_ERROR, "A layer may not have more than one strip");
    return nullptr;
  }

  animrig::Action &action = reinterpret_cast<bAction *>(dna_action_id)->wrap();
  animrig::Strip &strip = layer.strip_add(action, strip_type);

  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN, nullptr);
  return &strip;
}

void rna_ActionStrips_remove(
    ID *action_id, ActionLayer *dna_layer, bContext *C, ReportList *reports, PointerRNA *strip_ptr)
{
  animrig::Action &action = reinterpret_cast<bAction *>(action_id)->wrap();
  animrig::Layer &layer = dna_layer->wrap();
  animrig::Strip &strip = rna_data_strip(strip_ptr);
  if (!layer.strip_remove(action, strip)) {
    BKE_report(reports, RPT_ERROR, "This strip does not belong to this layer");
    return;
  }

  strip_ptr->invalidate();
  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN, nullptr);
  DEG_id_tag_update(action_id, ID_RECALC_ANIMATION);
}

static std::optional<std::string> rna_ActionStrip_path(const PointerRNA *ptr)
{
  animrig::Action &action = rna_action(ptr);
  animrig::Strip &strip_to_find = rna_data_strip(ptr);

  PointerRNA layer_ptr = {};
  int strip_index = -1;

  if (std::optional<AncestorPointerRNA> layer_ancestor_ptr =
          RNA_struct_search_closest_ancestor_by_type(ptr, RNA_ActionLayer))
  {
    /* Get the layer from the RNA ancestors. */
    layer_ptr = {&action.id, layer_ancestor_ptr->type, layer_ancestor_ptr->data};
    BLI_assert_msg(layer_ptr.has_data(), "PointerRNA ancestors should not be nullptr");
    const animrig::Layer *layer = layer_ptr.data_as<animrig::Layer>();
    strip_index = layer->strips().first_index_try(&strip_to_find);
  }

  if (strip_index < 0) {
    /* Find the layer that contains the strip. */
    for (animrig::Layer *layer : action.layers()) {
      Span<animrig::Strip *> strips = layer->strips();
      const int index = strips.first_index_try(&strip_to_find);
      if (index < 0) {
        continue;
      }

      layer_ptr = RNA_pointer_create_id_subdata(action.id, RNA_ActionLayer, layer);
      strip_index = index;
      break;
    }
  }
  if (strip_index < 0) {
    return std::nullopt;
  }

  /* Use the path to the layer to construct the path to the strip. */
  const std::optional<std::string> layer_path = rna_ActionLayer_path(&layer_ptr);
  BLI_assert_msg(layer_path, "Every animation layer should have a valid RNA path.");
  const std::string strip_path = fmt::format("{}.strips[{}]", *layer_path, strip_index);
  return strip_path;
}

static void rna_iterator_keyframestrip_channelbags_begin(CollectionPropertyIterator *iter,
                                                         PointerRNA *ptr)
{
  animrig::Action &action = reinterpret_cast<bAction *>(ptr->owner_id)->wrap();
  animrig::Strip &strip = rna_data_strip(ptr);
  rna_iterator_array_begin(
      iter, ptr, strip.data<animrig::StripKeyframeData>(action).channelbags());
}

static int rna_iterator_keyframestrip_channelbags_length(PointerRNA *ptr)
{
  animrig::Action &action = reinterpret_cast<bAction *>(ptr->owner_id)->wrap();
  animrig::Strip &strip = rna_data_strip(ptr);
  return strip.data<animrig::StripKeyframeData>(action).channelbags().size();
}

static ActionChannelbag *rna_Channelbags_new(ID *dna_action_id,
                                             ActionStrip *dna_strip,
                                             bContext *C,
                                             ReportList *reports,
                                             ActionSlot *dna_slot)
{
  animrig::Action &action = reinterpret_cast<bAction *>(dna_action_id)->wrap();
  animrig::Strip &strip = dna_strip->wrap();
  animrig::StripKeyframeData &strip_data = strip.data<animrig::StripKeyframeData>(action);
  animrig::Slot &slot = dna_slot->wrap();

  if (strip_data.channelbag_for_slot(slot) != nullptr) {
    BKE_report(reports, RPT_ERROR, "A channelbag for this slot already exists");
    return nullptr;
  }

  animrig::Channelbag &channelbag = strip_data.channelbag_for_slot_add(slot);

  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN, nullptr);
  /* No need to tag the depsgraph, as there is no new animation yet. */

  return &channelbag;
}

static void rna_Channelbags_remove(ID *dna_action_id,
                                   ActionStrip *dna_strip,
                                   bContext *C,
                                   ReportList *reports,
                                   PointerRNA *channelbag_ptr)
{
  animrig::Action &action = reinterpret_cast<bAction *>(dna_action_id)->wrap();
  animrig::StripKeyframeData &strip_data = dna_strip->wrap().data<animrig::StripKeyframeData>(
      action);
  animrig::Channelbag &channelbag = rna_data_channelbag(channelbag_ptr);

  if (!strip_data.channelbag_remove(channelbag)) {
    BKE_report(reports, RPT_ERROR, "This channelbag does not belong to this strip");
    return;
  }

  channelbag_ptr->invalidate();
  WM_event_add_notifier(C, NC_ANIMATION | ND_ANIMCHAN, nullptr);
  DEG_id_tag_update(dna_action_id, ID_RECALC_ANIMATION);
}

static bool rna_ActionStrip_key_insert(ID *dna_action_id,
                                       ActionStrip *dna_strip,
                                       Main *bmain,
                                       ReportList *reports,
                                       ActionSlot *dna_slot,
                                       const char *rna_path,
                                       const int array_index,
                                       const float value,
                                       const float time)
{
  if (dna_slot == nullptr) {
    BKE_report(reports, RPT_ERROR, "Slot cannot be None");
    return false;
  }

  animrig::Action &action = reinterpret_cast<bAction *>(dna_action_id)->wrap();
  animrig::StripKeyframeData &strip_data = dna_strip->wrap().data<animrig::StripKeyframeData>(
      action);
  const animrig::Slot &slot = dna_slot->wrap();
  const animrig::KeyframeSettings settings = animrig::get_keyframe_settings(true);

  const animrig::SingleKeyingResult result = strip_data.keyframe_insert(
      bmain, slot, {rna_path, array_index}, {time, value}, settings, INSERTKEY_NOFLAGS);

  const bool ok = result == animrig::SingleKeyingResult::SUCCESS;
  if (ok) {
    DEG_id_tag_update_ex(bmain, dna_action_id, ID_RECALC_ANIMATION);
  }

  return ok;
}

std::optional<std::string> rna_Channelbag_path(const PointerRNA *ptr)
{
  animrig::Action &action = rna_action(ptr);
  animrig::Channelbag &cbag_to_find = rna_data_channelbag(ptr);

  /* Grab the ancestors from the PointerRNA. */
  if (std::optional<AncestorPointerRNA> strip_ancestor_ptr =
          RNA_struct_search_closest_ancestor_by_type(ptr, RNA_ActionStrip))
  {
    /* Pass the ChannelBag ancestors to the strip pointer as well, to give the
     * rna_ActionStrip_path() direct access to the containing ActionLayer. */
    const PointerRNA strip_ptr = {
        &action.id, strip_ancestor_ptr->type, strip_ancestor_ptr->data, ptr->ancestors};
    BLI_assert_msg(strip_ptr.has_data(), "PointerRNA ancestors should not be nullptr");

    const animrig::Strip *strip = strip_ptr.data_as<animrig::Strip>();
    std::optional<std::string> strip_path = rna_ActionStrip_path(&strip_ptr);
    BLI_assert_msg(strip_path, "ActionStrip instances should have an RNA path");

    /* Find the channelbag index. */
    const animrig::StripKeyframeData &strip_data = strip->data<animrig::StripKeyframeData>(action);
    const int64_t index = strip_data.find_channelbag_index(cbag_to_find);
    if (index >= 0) {
      return fmt::format("{}.channelbags[{}]", *strip_path, index);
    }
  }

  /* Loop over all layers and all strips to find the ancestor. */
  for (animrig::Layer *layer : action.layers()) {
    for (int64_t strip_index : layer->strips().index_range()) {
      const animrig::Strip *strip = layer->strip(strip_index);
      if (strip->type() != animrig::Strip::Type::Keyframe) {
        continue;
      }

      const animrig::StripKeyframeData &strip_data = strip->data<animrig::StripKeyframeData>(
          action);
      const int64_t index = strip_data.find_channelbag_index(cbag_to_find);
      if (index < 0) {
        continue;
      }

      PointerRNA layer_ptr = RNA_pointer_create_discrete(&action.id, RNA_ActionLayer, layer);
      const std::optional<std::string> layer_path = rna_ActionLayer_path(&layer_ptr);
      BLI_assert_msg(layer_path, "Every animation layer should have a valid RNA path.");
      return fmt::format("{}.strips[{}].channelbags[{}]", *layer_path, strip_index, index);
    }
  }

  return std::nullopt;
}

static PointerRNA rna_Channelbag_slot_get(PointerRNA *ptr)
{
  animrig::Action &action = rna_action(ptr);
  animrig::Channelbag &channelbag = rna_data_channelbag(ptr);
  animrig::Slot *slot = action.slot_for_handle(channelbag.slot_handle);
  BLI_assert(slot);

  return RNA_pointer_create_with_parent(*ptr, RNA_ActionSlot, slot);
}

static void rna_iterator_Channelbag_fcurves_begin(CollectionPropertyIterator *iter,
                                                  PointerRNA *ptr)
{
  animrig::Channelbag &bag = rna_data_channelbag(ptr);
  rna_iterator_array_begin(iter, ptr, bag.fcurves());
}

static int rna_iterator_Channelbag_fcurves_length(PointerRNA *ptr)
{
  animrig::Channelbag &bag = rna_data_channelbag(ptr);
  return bag.fcurves().size();
}

static FCurve *rna_Channelbag_fcurve_new(ActionChannelbag *dna_channelbag,
                                         Main *bmain,
                                         ReportList *reports,
                                         const char *data_path,
                                         const int index,
                                         const char *group_name)
{
  BLI_assert(data_path != nullptr);
  if (data_path[0] == '\0') {
    BKE_report(reports, RPT_ERROR, "F-Curve data path empty, invalid argument");
    return nullptr;
  }

  animrig::FCurveDescriptor descr = {data_path, index};
  if (group_name && group_name[0]) {
    descr.channel_group = {group_name};
  }

  animrig::Channelbag &self = dna_channelbag->wrap();
  FCurve *fcurve = self.fcurve_create_unique(bmain, descr);
  if (!fcurve) {
    BKE_reportf(reports,
                RPT_ERROR,
                "F-Curve '%s[%d]' already exists in this channelbag",
                data_path,
                index);
    return nullptr;
  }
  return fcurve;
}

static FCurve *rna_Channelbag_fcurve_new_from_fcurve(ID *dna_action_id,
                                                     ActionChannelbag *dna_channelbag,
                                                     ReportList *reports,
                                                     FCurve *source,
                                                     const char *data_path)
{
  animrig::Channelbag &self = dna_channelbag->wrap();

  if (!data_path) {
    data_path = source->rna_path().c_str();
  }

  if (self.fcurve_find({data_path, source->array_index})) {
    BKE_reportf(reports,
                RPT_ERROR,
                "F-Curve '%s[%d]' already exists in this channelbag",
                data_path,
                source->array_index);
    return nullptr;
  }
  FCurve *copy = BKE_fcurve_copy(source);
  copy->rna_path_set(data_path);
  self.fcurve_append(*copy);

  DEG_id_tag_update(dna_action_id, ID_RECALC_ANIMATION_NO_FLUSH);

  return copy;
}

static FCurve *rna_Channelbag_fcurve_ensure(ActionChannelbag *dna_channelbag,
                                            Main *bmain,
                                            ReportList *reports,
                                            const char *data_path,
                                            const int index,
                                            const char *group_name)
{
  BLI_assert(data_path != nullptr);
  if (data_path[0] == '\0') {
    BKE_report(reports, RPT_ERROR, "F-Curve data path empty, invalid argument");
    return nullptr;
  }

  animrig::FCurveDescriptor descr = {data_path, index};
  if (group_name && group_name[0]) {
    descr.channel_group = {group_name};
  }

  animrig::Channelbag &self = dna_channelbag->wrap();
  FCurve &fcurve = self.fcurve_ensure(bmain, descr);
  return &fcurve;
}

static FCurve *rna_Channelbag_fcurve_find(ActionChannelbag *dna_channelbag,
                                          ReportList *reports,
                                          const char *data_path,
                                          const int index)
{
  if (data_path[0] == '\0') {
    BKE_report(reports, RPT_ERROR, "F-Curve data path empty, invalid argument");
    return nullptr;
  }

  animrig::Channelbag &self = dna_channelbag->wrap();
  return self.fcurve_find({data_path, index});
}

static void rna_Channelbag_fcurve_remove(ID *dna_action_id,
                                         ActionChannelbag *dna_channelbag,
                                         bContext *C,
                                         ReportList *reports,
                                         PointerRNA *fcurve_ptr)
{
  animrig::Channelbag &self = dna_channelbag->wrap();
  FCurve *fcurve = static_cast<FCurve *>(fcurve_ptr->data);

  if (!self.fcurve_remove(*fcurve)) {
    BKE_reportf(reports, RPT_ERROR, "F-Curve not found");
    return;
  }

  DEG_id_tag_update(dna_action_id, ID_RECALC_ANIMATION_NO_FLUSH);
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_EDITED, nullptr);
}

static void rna_Channelbag_fcurve_clear(ID *dna_action_id,
                                        ActionChannelbag *dna_channelbag,
                                        bContext *C)
{
  dna_channelbag->wrap().fcurves_clear();
  DEG_id_tag_update(dna_action_id, ID_RECALC_ANIMATION_NO_FLUSH);
  WM_event_add_notifier(C, NC_ANIMATION | ND_KEYFRAME | NA_EDITED, nullptr);
}

static void rna_iterator_Channelbag_groups_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  animrig::Channelbag &bag = rna_data_channelbag(ptr);
  rna_iterator_array_begin(iter, ptr, bag.channel_groups());
}

static int rna_iterator_Channelbag_groups_length(PointerRNA *ptr)
{
  animrig::Channelbag &bag = rna_data_channelbag(ptr);
  return bag.channel_groups().size();
}

static bActionGroup *rna_Channelbag_group_new(ActionChannelbag *dna_channelbag, const char *name)
{
  BLI_assert(name != nullptr);

  animrig::Channelbag &self = dna_channelbag->wrap();
  return &self.channel_group_create(name);
}

static void rna_Channelbag_group_remove(ActionChannelbag *dna_channelbag,
                                        ReportList *reports,
                                        PointerRNA *agrp_ptr)
{
  animrig::Channelbag &self = dna_channelbag->wrap();

  bActionGroup *agrp = static_cast<bActionGroup *>(agrp_ptr->data);

  if (!self.channel_group_remove(*agrp)) {
    BKE_report(reports,
               RPT_ERROR,
               "Could not remove the F-Curve Group from the collection because it does not exist "
               "in the collection");
    return;
  }

  agrp_ptr->invalidate();
  WM_main_add_notifier(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, nullptr);
}

static ActionChannelbag *rna_ActionStrip_channelbag(ID *dna_action_id,
                                                    ActionStrip *self,
                                                    ReportList *reports,
                                                    const ActionSlot *dna_slot,
                                                    const bool ensure)
{
  if (!dna_slot) {
    BKE_report(reports, RPT_ERROR, "Cannot return channelbag when slot is None");
    return nullptr;
  }

  animrig::Action &action = reinterpret_cast<bAction *>(dna_action_id)->wrap();
  animrig::StripKeyframeData &strip_data = self->wrap().data<animrig::StripKeyframeData>(action);
  const animrig::Slot &slot = dna_slot->wrap();

  if (ensure) {
    return &strip_data.channelbag_for_slot_ensure(slot);
  }
  return strip_data.channelbag_for_slot(slot);
}

static std::optional<std::string> rna_ActionGroup_path(const PointerRNA *ptr)
{
  bActionGroup *group = ptr->data_as<bActionGroup>();

  /* The ActionGroup should be owned by an Action. Once upon a time they were also used as bone
   * groups in armatures. */
  if (GS(ptr->owner_id->name) != ID_AC) {
    return {};
  }

  PointerRNA channelbag_ptr;

  if (std::optional<AncestorPointerRNA> channelbag_ancestor_ptr =
          RNA_struct_search_closest_ancestor_by_type(ptr, RNA_ActionChannelbag))
  {
    /* Pass the ActionGroup ancestors to the Channelbag pointer as well, to give the
     * rna_Channelbag_path() direct access to the containing ActionLayer etc. */
    channelbag_ptr = {ptr->owner_id,
                      channelbag_ancestor_ptr->type,
                      channelbag_ancestor_ptr->data,
                      ptr->ancestors};
    BLI_assert_msg(channelbag_ptr.has_data(), "PointerRNA ancestors should not be nullptr");
  }
  else {
    /* Go over all layers, strips, and channelbags to find the group. */
    animrig::Action &action = reinterpret_cast<bAction *>(ptr->owner_id)->wrap();
    for (animrig::Layer *layer : action.layers()) {
      for (animrig::Strip *strip : layer->strips()) {
        if (strip->type() != animrig::Strip::Type::Keyframe) {
          continue;
        }

        animrig::StripKeyframeData &strip_data = strip->data<animrig::StripKeyframeData>(action);
        for (animrig::Channelbag *channelbag : strip_data.channelbags()) {
          const int group_index = channelbag->channel_groups().first_index_try(group);
          if (group_index != -1) {
            const PointerRNA layer_ptr = RNA_pointer_create_id_subdata(
                action.id, RNA_ActionLayer, layer);
            const PointerRNA strip_ptr = RNA_pointer_create_with_parent(
                layer_ptr, RNA_ActionStrip, strip);
            channelbag_ptr = RNA_pointer_create_with_parent(
                layer_ptr, RNA_ActionChannelbag, channelbag);
          }
        }
      }
    }
  }

  std::optional<std::string> channelbag_path = rna_Channelbag_path(&channelbag_ptr);
  BLI_assert_msg(channelbag_path, "ActionChannelbag instances should have an RNA path");

  char name_esc[sizeof(group->name) * 2];
  BLI_str_escape(name_esc, group->name);

  return fmt::format("{}.groups[\"{}\"]", *channelbag_path, name_esc);
}

/**
 * Iterator for the fcurves in a channel group.
 *
 * We need a custom iterator for this because legacy actions store their fcurves
 * in a listbase, whereas layered actions store them in an array.  Therefore
 * this iterator needs to handle both kinds of iteration.
 *
 * In the future when legacy actions are fully deprecated this can be changed to
 * a simple array iterator.
 */
struct ActionGroupChannelsIterator {
  /* Which kind of iterator it is. */
  enum {
    ARRAY,
    LISTBASE,
  } tag;

  union {
    ArrayIterator array;
    ListBaseIterator listbase;
  };
};

static void rna_ActionGroup_channels_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  bActionGroup *group = static_cast<bActionGroup *>(ptr->data);

  ActionGroupChannelsIterator *custom_iter = MEM_new_zeroed<ActionGroupChannelsIterator>(__func__);

  iter->internal.custom = custom_iter;

  /* Group from a layered action. */
  animrig::Channelbag &cbag = group->channelbag->wrap();

  custom_iter->tag = ActionGroupChannelsIterator::ARRAY;
  custom_iter->array.ptr = reinterpret_cast<char *>(cbag.fcurve_array + group->fcurve_range_start);
  custom_iter->array.endptr = reinterpret_cast<char *>(
      cbag.fcurve_array + group->fcurve_range_start + group->fcurve_range_length);
  custom_iter->array.itemsize = sizeof(FCurve *);
  custom_iter->array.length = group->fcurve_range_length;

  iter->valid = group->fcurve_range_length > 0;
}

static void rna_ActionGroup_channels_end(CollectionPropertyIterator *iter)
{
  MEM_delete(static_cast<ActionGroupChannelsIterator *>(iter->internal.custom));
}

static void rna_ActionGroup_channels_next(CollectionPropertyIterator *iter)
{
  BLI_assert(iter->internal.custom != nullptr);
  BLI_assert(iter->valid);

  ActionGroupChannelsIterator *custom_iter = static_cast<ActionGroupChannelsIterator *>(
      iter->internal.custom);

  /* The code for both cases here is written based on the code in
   * `rna_iterator_array_next()` and `rna_iterator_listbase_next()`,
   * respectively. */
  switch (custom_iter->tag) {
    case ActionGroupChannelsIterator::ARRAY: {
      custom_iter->array.ptr += custom_iter->array.itemsize;
      iter->valid = (custom_iter->array.ptr != custom_iter->array.endptr);
      break;
    }
    case ActionGroupChannelsIterator::LISTBASE: {
      FCurve *fcurve = reinterpret_cast<FCurve *>(custom_iter->listbase.link);
      bActionGroup *grp = fcurve->grp;
      /* Only continue if the next F-Curve (if existent) belongs in the same
       * group. */
      if ((fcurve->next) && (fcurve->next->grp == grp)) {
        custom_iter->listbase.link = custom_iter->listbase.link->next;
        iter->valid = (custom_iter->listbase.link != nullptr);
      }
      else {
        custom_iter->listbase.link = nullptr;
        iter->valid = false;
      }
      break;
    }
  }
}

static PointerRNA rna_ActionGroup_channels_get(CollectionPropertyIterator *iter)
{
  BLI_assert(iter->internal.custom != nullptr);
  BLI_assert(iter->valid);
  ActionGroupChannelsIterator *custom_iter = static_cast<ActionGroupChannelsIterator *>(
      iter->internal.custom);

  FCurve *fcurve;
  switch (custom_iter->tag) {
    case ActionGroupChannelsIterator::ARRAY:
      fcurve = *reinterpret_cast<FCurve **>(custom_iter->array.ptr);
      break;
    case ActionGroupChannelsIterator::LISTBASE:
      fcurve = reinterpret_cast<FCurve *>(custom_iter->listbase.link);
      break;
  }

  return RNA_pointer_create_with_parent(iter->parent, RNA_FCurve, fcurve);
}

static TimeMarker *rna_Action_pose_markers_new(bAction *act, const char name[])
{
  TimeMarker *marker = MEM_new<TimeMarker>("TimeMarker");
  marker->flag = SELECT;
  marker->frame = 1;
  STRNCPY_UTF8(marker->name, name);
  BLI_addtail(&act->markers, marker);
  return marker;
}

static void rna_Action_pose_markers_remove(bAction *act,
                                           ReportList *reports,
                                           PointerRNA *marker_ptr)
{
  TimeMarker *marker = static_cast<TimeMarker *>(marker_ptr->data);
  if (!BLI_remlink_safe(&act->markers, marker)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Timeline marker '%s' not found in action '%s'",
                marker->name,
                act->id.name + 2);
    return;
  }

  BKE_free_time_marker(*marker, true);
  marker_ptr->invalidate();
}

static PointerRNA rna_Action_active_pose_marker_get(PointerRNA *ptr)
{
  bAction *act = static_cast<bAction *>(ptr->data);
  return RNA_pointer_create_with_parent(
      *ptr, RNA_TimelineMarker, BLI_findlink(&act->markers, act->active_marker - 1));
}

static void rna_Action_active_pose_marker_set(PointerRNA *ptr,
                                              PointerRNA value,
                                              ReportList * /*reports*/)
{
  bAction *act = static_cast<bAction *>(ptr->data);
  act->active_marker = BLI_findindex(&act->markers, value.data) + 1;
}

static int rna_Action_active_pose_marker_index_get(PointerRNA *ptr)
{
  bAction *act = static_cast<bAction *>(ptr->data);
  return std::max(act->active_marker - 1, 0);
}

static void rna_Action_active_pose_marker_index_set(PointerRNA *ptr, int value)
{
  bAction *act = static_cast<bAction *>(ptr->data);
  act->active_marker = value + 1;
}

static void rna_Action_active_pose_marker_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  bAction *act = static_cast<bAction *>(ptr->data);

  *min = 0;
  *max = max_ii(0, act->markers.count() - 1);
}

static bool rna_Action_is_empty_get(PointerRNA *ptr)
{
  animrig::Action &action = rna_action(ptr);
  return action.is_empty();
}
static bool rna_Action_is_action_legacy_get(PointerRNA *ptr)
{
  /* All actions are versioned so legacy actions no longer exist. This RNA function should be
   * removed at the next opportunity. */
  return rna_action(ptr).is_empty();
}
static bool rna_Action_is_action_layered_get(PointerRNA * /* ptr */)
{
  /* All actions are layered through versioning. */
  return true;
}

static void rna_Action_frame_range_get(PointerRNA *ptr, float *r_values)
{
  const float2 frame_range = rna_action(ptr).get_frame_range();
  r_values[0] = frame_range[0];
  r_values[1] = frame_range[1];
}

static void rna_Action_frame_range_set(PointerRNA *ptr, const float *values)
{
  bAction *data = id_cast<bAction *>(ptr->owner_id);

  data->flag |= ACT_FRAME_RANGE;
  data->frame_start = values[0];
  data->frame_end = values[1];
  CLAMP_MIN(data->frame_end, data->frame_start);
}

static void rna_Action_curve_frame_range_get(PointerRNA *ptr, float *values)
{ /* don't include modifiers because they too easily can have very large
   * ranges: MINAFRAMEF to MAXFRAMEF. */
  const float2 frame_range = rna_action(ptr).get_frame_range_of_keys(false);
  values[0] = frame_range[0];
  values[1] = frame_range[1];
}

static void rna_Action_use_frame_range_set(PointerRNA *ptr, bool value)
{
  animrig::Action &action = rna_action(ptr);

  if (value) {
    /* If the frame range is blank, initialize it by scanning F-Curves. */
    if ((action.frame_start == action.frame_end) && (action.frame_start == 0)) {
      const float2 frame_range = action.get_frame_range_of_keys(false);
      action.frame_start = frame_range[0];
      action.frame_end = frame_range[1];
    }

    action.flag |= ACT_FRAME_RANGE;
  }
  else {
    action.flag &= ~ACT_FRAME_RANGE;
  }
}

static void rna_Action_start_frame_set(PointerRNA *ptr, float value)
{
  bAction *data = id_cast<bAction *>(ptr->owner_id);

  data->frame_start = value;
  CLAMP_MIN(data->frame_end, data->frame_start);
}

static void rna_Action_end_frame_set(PointerRNA *ptr, float value)
{
  bAction *data = id_cast<bAction *>(ptr->owner_id);

  data->frame_end = value;
  CLAMP_MAX(data->frame_start, data->frame_end);
}

static void rna_Action_deselect_keys(bAction *act)
{
  animrig::action_deselect_keys(act->wrap());
  WM_main_add_notifier(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, nullptr);
}

static FCurve *rna_Action_fcurve_ensure_for_datablock(bAction *_self,
                                                      Main *bmain,
                                                      ReportList *reports,
                                                      ID *datablock,
                                                      const char *data_path,
                                                      const int array_index,
                                                      const char *group_name)
{
  /* Precondition checks. */
  {
    if (animrig::get_action(*datablock) != _self) {
      BKE_reportf(reports,
                  RPT_ERROR_INVALID_INPUT,
                  "Assign action \"%s\" to \"%s\" before calling this function",
                  _self->id.name + 2,
                  datablock->name + 2);
      return nullptr;
    }

    BLI_assert(data_path != nullptr);
    if (data_path[0] == '\0') {
      BKE_report(reports, RPT_ERROR_INVALID_INPUT, "F-Curve data path empty, invalid argument");
      return nullptr;
    }
  }

  animrig::FCurveDescriptor descriptor = {data_path, array_index};
  if (group_name && group_name[0]) {
    descriptor.channel_group = group_name;
  }

  FCurve &fcurve = animrig::action_fcurve_ensure(bmain, *_self, *datablock, descriptor);

  WM_main_add_notifier(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, nullptr);
  return &fcurve;
}

/**
 * Used to check if an action (value pointer)
 * is suitable to be assigned to the ID-block that is ptr.
 */
bool rna_Action_id_poll(PointerRNA * /* ptr */, PointerRNA value)
{
  bAction *dna_action = id_cast<bAction *>(value.owner_id);

  if (!dna_action) {
    return false;
  }

  /* Layered Actions can always be assigned. */
  BLI_assert(dna_action->idroot == 0);
  return true;
}

/* All FCurves need to be validated when the "show_only_errors" button is enabled. */
static void rna_Action_show_errors_update(bContext *C, PointerRNA * /*ptr*/)
{
  bAnimContext ac;

  /* Get editor data. */
  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return;
  }

  if (!(ac.ads->filterflag & ADS_FILTER_ONLY_ERRORS)) {
    return;
  }
}

static std::optional<std::string> rna_DopeSheet_path(const PointerRNA *ptr)
{
  if (GS(ptr->owner_id->name) == ID_SCR) {
    const bScreen *screen = reinterpret_cast<bScreen *>(ptr->owner_id);
    const bDopeSheet *ads = static_cast<bDopeSheet *>(ptr->data);

    for (const auto [area_index, area] : screen->areabase.enumerate()) {
      for (const auto [space_index, sl] : area.spacedata.enumerate()) {
        if (sl.spacetype == SPACE_GRAPH) {
          const SpaceGraph *sipo = reinterpret_cast<const SpaceGraph *>(&sl);
          if (sipo->ads == ads) {
            return fmt::format("areas[{}].spaces[{}].dopesheet", area_index, space_index);
          }
        }
        else if (sl.spacetype == SPACE_NLA) {
          const SpaceNla *snla = reinterpret_cast<const SpaceNla *>(&sl);
          if (snla->ads == ads) {
            return fmt::format("areas[{}].spaces[{}].dopesheet", area_index, space_index);
          }
        }
        else if (sl.spacetype == SPACE_ACTION) {
          const SpaceAction *saction = reinterpret_cast<const SpaceAction *>(&sl);
          if (&saction->ads == ads) {
            return fmt::format("areas[{}].spaces[{}].dopesheet", area_index, space_index);
          }
        }
      }
    }
  }
  return "dopesheet";
}

/**
 * Used for both `action.id_root` and `slot.target_id_type`.
 *
 * Note that `action.id_root` is deprecated, as it is only relevant to legacy
 * Animato actions. So in practice this function is primarily here for
 * `slot.target_id_type`.
 */
static const EnumPropertyItem *rna_ActionSlot_target_id_type_itemf(bContext * /* C */,
                                                                   PointerRNA * /* ptr */,
                                                                   PropertyRNA * /* prop */,
                                                                   bool *r_free)
{
  /* These items don't change, as the ID types are hard-coded. So better to
   * cache the list of enum items. */
  static EnumPropertyItem *_rna_ActionSlot_target_id_type_items = nullptr;

  if (_rna_ActionSlot_target_id_type_items) {
    return _rna_ActionSlot_target_id_type_items;
  }

  int totitem = 0;
  EnumPropertyItem *items = nullptr;

  int i = 0;
  while (rna_enum_id_type_items[i].identifier != nullptr) {
    EnumPropertyItem item = {0};
    item.value = rna_enum_id_type_items[i].value;
    item.name = rna_enum_id_type_items[i].name;
    item.identifier = rna_enum_id_type_items[i].identifier;
    item.icon = rna_enum_id_type_items[i].icon;
    item.description = rna_enum_id_type_items[i].description;
    RNA_enum_item_add(&items, &totitem, &item);
    i++;
  }

  RNA_enum_item_add(&items, &totitem, &default_ActionSlot_target_id_type_items[0]);

  RNA_enum_item_end(&items, &totitem);

  /* Don't free, but keep a reference to the created list. This is necessary
   * because of the PROP_ENUM_NO_CONTEXT flag. Without it, this will make
   * Blender use memory after it is freed:
   *
   * >>> slot = C.object.animation_data.action_slot
   * >>> enum_item = s.bl_rna.properties['target_id_type'].enum_items[slot.target_id_type]
   * >>> print(enum_item.name)
   */
  *r_free = false;
  _rna_ActionSlot_target_id_type_items = items;

  auto rna_free_enum_items = [](void *items) {
    MEM_delete(static_cast<EnumPropertyItem *>(items));
  };
  BKE_blender_atexit_register(rna_free_enum_items, items);

  return items;
}

static void rna_ActionSlot_target_id_type_set(PointerRNA *ptr, int value)
{
  animrig::Action &action = reinterpret_cast<bAction *>(ptr->owner_id)->wrap();
  animrig::Slot &slot = reinterpret_cast<ActionSlot *>(ptr->data)->wrap();

  if (slot.idtype != 0) {
    /* Ignore the assignment. */
    printf(
        "WARNING: ignoring assignment to target_id_type of Slot '%s' in Action '%s'. A Slot's "
        "target_id_type can only be changed when currently 'UNSPECIFIED'.\n",
        slot.identifier,
        action.id.name);
    return;
  }

  action.slot_idtype_define(slot, ID_Type(value));
}

}  // namespace blender

#else

namespace blender {

static void rna_def_dopesheet(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "DopeSheet");
  srna.sdna("bDopeSheet")
      .path_func("rna_DopeSheet_path")
      .label("Dope Sheet")
      .description("Settings for filtering the channels shown in animation editors");

  /* Source of DopeSheet data */
  /* XXX: make this obsolete? */
  srna.add_pointer("source").struct_type("ID").label("Source").description(
      "ID-Block representing source data, usually ID_SCE (i.e. Scene)");

  /* Show data-block filters */
  srna.add_bool("show_datablock_filters")
      .sdna("flag", ADS_FLAG_SHOW_DBFILTERS)
      .label("Show Data-Block Filters")
      .description(
          "Show options for whether channels related to certain types of data are included")
      .icon(ICON_RIGHTARROW, 1)
      .update(NC_ANIMATION | ND_ANIMCHAN);

  /* General Filtering Settings */
  srna.add_bool("show_only_selected")
      .sdna("filterflag", ADS_FILTER_ONLYSEL)
      .label("Only Show Selected")
      .description("Only include channels relating to selected objects and data")
      .icon(ICON_RESTRICT_SELECT_OFF)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_only_slot_of_active_object")
      .sdna("filterflag", ADS_FILTER_ONLY_SLOTS_OF_ACTIVE)
      .label("Only Show Slot of Active Object")
      .description(
          "Only show the slot of the active Object. Otherwise show all the Action's Slots")
      .icon(ICON_ACTION_SLOT)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_hidden")
      .sdna("filterflag", ADS_FILTER_INCL_HIDDEN)
      .label("Show Hidden")
      .description("Include channels from objects/bone that are not visible")
      .icon(ICON_OBJECT_HIDDEN)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("use_datablock_sort")
      .sdna_negative("flag", ADS_FLAG_NO_DB_SORT)
      .label("Sort Data-Blocks")
      .description(
          "Alphabetically sorts data-blocks - mainly objects in the scene "
          "(disable to increase viewport speed)")
      .icon(ICON_SORTALPHA)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("use_filter_invert")
      .sdna("flag", ADS_FLAG_INVERT_FILTER)
      .label("Invert")
      .description("Invert filter search")
      .icon(ICON_ZOOM_IN)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("use_minimal_grouping")
      .sdna("flag", ADS_FLAG_MINIMAL_GROUPING)
      .label("Minimal Grouping")
      .description("Don't show channel groups with a single child")
      /* TODO: icon, see #166936 */
      .icon(ICON_CON_CHILDOF)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  /* Debug Filtering Settings */
  srna.add_bool("show_only_errors")
      .sdna("filterflag", ADS_FILTER_ONLY_ERRORS)
      .label("Only Show Errors")
      .description("Only include F-Curves and drivers that are disabled or have errors")
      .icon(ICON_STATUS_ERROR)
      .context_update()
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, "rna_Action_show_errors_update");

  /* Object Collection Filtering Settings */
  srna.add_pointer("filter_collection")
      .sdna("filter_grp")
      .editable()
      .label("Filtering Collection")
      .description("Collection that included object should be a member of")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  /* FCurve Display Name Search Settings */
  srna.add_string("filter_fcurve_name")
      .sdna("searchstr")
      .label("F-Curve Name Filter")
      .description("F-Curve live filtering string")
      .icon(ICON_VIEWZOOM)
      .textedit_update()
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  /* NLA Name Search Settings (Shared with FCurve setting, but with different labels) */
  srna.add_string("filter_text")
      .sdna("searchstr")
      .label("Name Filter")
      .description("Live filtering string")
      .textedit_update()
      .icon(ICON_VIEWZOOM)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  /* Multi-word fuzzy search option for name/text filters */
  srna.add_bool("use_multi_word_filter")
      .sdna("flag", ADS_FLAG_FUZZY_NAMES)
      .label("Multi-Word Fuzzy Filter")
      .description(
          "Perform fuzzy/multi-word matching.\n"
          "Warning: May be slow")
      .icon(ICON_SORTALPHA)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  /* NLA Specific Settings */
  srna.add_bool("show_missing_nla")
      .sdna_negative("filterflag", ADS_FILTER_NLA_NOACT)
      .label("Include Missing NLA")
      .description("Include animation data-blocks with no NLA data (NLA editor only)")
      .icon(ICON_ACTION)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  /* Summary Settings (DopeSheet editors only) */
  srna.add_bool("show_summary")
      .sdna("filterflag", ADS_FILTER_SUMMARY)
      .label("Display Summary")
      .description("Display an additional 'summary' line (Dope Sheet editors only)")
      .icon(ICON_BORDERMOVE)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_expanded_summary")
      .sdna_negative("flag", ADS_FLAG_SUMMARY_COLLAPSED)
      .label("Collapse Summary")
      .description(
          "Collapse summary when shown, so all other channels get hidden (Dope Sheet editors "
          "only)")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  /* General DataType Filtering Settings */
  srna.add_bool("show_transforms")
      .sdna_negative("filterflag", ADS_FILTER_NOOBJ)
      .label("Display Transforms")
      .description("Include visualization of object-level animation data (mostly transforms)")
      .icon(ICON_ORIENTATION_GLOBAL) /* XXX? */
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_shapekeys")
      .sdna_negative("filterflag", ADS_FILTER_NOSHAPEKEYS)
      .label("Display Shape Keys")
      .description("Include visualization of shape key related animation data")
      .icon(ICON_SHAPEKEY_DATA)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_modifiers")
      .sdna_negative("filterflag", ADS_FILTER_NOMODIFIERS)
      .label("Display Modifier Data")
      .description(
          "Include visualization of animation data related to data-blocks linked to modifiers")
      .icon(ICON_MODIFIER_DATA)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_meshes")
      .sdna_negative("filterflag", ADS_FILTER_NOMESH)
      .label("Display Meshes")
      .description("Include visualization of mesh related animation data")
      .icon(ICON_OUTLINER_OB_MESH)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_lattices")
      .sdna_negative("filterflag", ADS_FILTER_NOLAT)
      .label("Display Lattices")
      .description("Include visualization of lattice related animation data")
      .icon(ICON_OUTLINER_OB_LATTICE)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_cameras")
      .sdna_negative("filterflag", ADS_FILTER_NOCAM)
      .label("Display Camera")
      .description("Include visualization of camera related animation data")
      .icon(ICON_OUTLINER_OB_CAMERA)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_materials")
      .sdna_negative("filterflag", ADS_FILTER_NOMAT)
      .label("Display Material")
      .description("Include visualization of material related animation data")
      .icon(ICON_MATERIAL_DATA)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_lights")
      .sdna_negative("filterflag", ADS_FILTER_NOLAM)
      .label("Display Light")
      .description("Include visualization of light related animation data")
      .icon(ICON_OUTLINER_OB_LIGHT)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_linestyles")
      .sdna_negative("filterflag", ADS_FILTER_NOLINESTYLE)
      .label("Display Line Style")
      .description("Include visualization of Line Style related Animation data")
      .icon(ICON_LINE_DATA)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_textures")
      .sdna_negative("filterflag", ADS_FILTER_NOTEX)
      .label("Display Texture")
      .description("Include visualization of texture related animation data")
      .icon(ICON_TEXTURE_DATA)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_curves")
      .sdna_negative("filterflag", ADS_FILTER_NOCUR)
      .label("Display Curve")
      .description("Include visualization of curve related animation data")
      .icon(ICON_CURVE_DATA)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_worlds")
      .sdna_negative("filterflag", ADS_FILTER_NOWOR)
      .label("Display World")
      .description("Include visualization of world related animation data")
      .icon(ICON_WORLD_DATA)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_scenes")
      .sdna_negative("filterflag", ADS_FILTER_NOSCE)
      .label("Display Scene")
      .description("Include visualization of scene related animation data")
      .icon(ICON_SCENE_DATA)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_particles")
      .sdna_negative("filterflag", ADS_FILTER_NOPART)
      .label("Display Particle")
      .description("Include visualization of particle related animation data")
      .icon(ICON_PARTICLE_DATA)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_metaballs")
      .sdna_negative("filterflag", ADS_FILTER_NOMBA)
      .label("Display Metaball")
      .description("Include visualization of metaball related animation data")
      .icon(ICON_OUTLINER_OB_META)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_armatures")
      .sdna_negative("filterflag", ADS_FILTER_NOARM)
      .label("Display Armature")
      .description("Include visualization of armature related animation data")
      .icon(ICON_OUTLINER_OB_ARMATURE)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_nodes")
      .sdna_negative("filterflag", ADS_FILTER_NONTREE)
      .label("Display Node")
      .description("Include visualization of node related animation data")
      .icon(ICON_NODETREE)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_speakers")
      .sdna_negative("filterflag", ADS_FILTER_NOSPK)
      .label("Display Speaker")
      .description("Include visualization of speaker related animation data")
      .icon(ICON_OUTLINER_OB_SPEAKER)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_cache_files")
      .sdna_negative("filterflag2", ADS_FILTER_NOCACHEFILES)
      .label("Display Cache Files")
      .description("Include visualization of cache file related animation data")
      .icon(ICON_FILE)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_hair_curves")
      .sdna_negative("filterflag2", ADS_FILTER_NOHAIR)
      .label("Display Hair")
      .description("Include visualization of hair related animation data")
      .icon(ICON_OUTLINER_OB_CURVES)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_pointclouds")
      .sdna_negative("filterflag2", ADS_FILTER_NOPOINTCLOUD)
      .label("Display Point Cloud")
      .description("Include visualization of point cloud related animation data")
      .icon(ICON_OUTLINER_OB_POINTCLOUD)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_volumes")
      .sdna_negative("filterflag2", ADS_FILTER_NOVOLUME)
      .label("Display Volume")
      .description("Include visualization of volume related animation data")
      .icon(ICON_OUTLINER_OB_VOLUME)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_lightprobes")
      .sdna_negative("filterflag2", ADS_FILTER_NOLIGHTPROBE)
      .label("Display Light Probe")
      .description("Include visualization of light probe related animation data")
      .icon(ICON_OUTLINER_OB_LIGHTPROBE)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_gpencil")
      .sdna_negative("filterflag", ADS_FILTER_NOGPENCIL)
      .label("Display Grease Pencil")
      .description("Include visualization of Grease Pencil related animation data and frames")
      .icon(ICON_OUTLINER_OB_GREASEPENCIL)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_movieclips")
      .sdna_negative("filterflag2", ADS_FILTER_NOMOVIECLIPS)
      .label("Display Movie Clips")
      .description("Include visualization of movie clip related animation data")
      .icon(ICON_TRACKER)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_driver_fallback_as_error")
      .sdna("filterflag2", ADS_FILTER_DRIVER_FALLBACK_AS_ERROR)
      .label("Variable Fallback As Error")
      .description(
          "Include drivers that relied on any fallback values for their evaluation "
          "in the Only Show Errors filter, even if the driver evaluation succeeded")
      .icon(ICON_RNA)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);
}

/* =========================== Layered Action interface =========================== */

static void rna_def_action_slots(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("ActionSlots");
  rna::StructBuilder srna = rna::add_struct(brna, "ActionSlots");
  srna.sdna("bAction").label("Action Slots").description("Collection of action slots");

  srna.add_pointer("active")
      .struct_type("ActionSlot")
      .editable()
      .funcs("rna_ActionSlots_active_get", "rna_ActionSlots_active_set")
      .update(NC_ANIMATION | ND_ANIMCHAN)
      .label("Active Slot")
      .description("Active slot for this action");

  /* Animation.slots.new(...) */
  rna::FunctionBuilder func = srna.add_function("new", "rna_Action_slots_new");
  func.description("Add a slot to the Action").use_main().use_context().use_reports();
  func.add_enum("id_type")
      .label("Data-block Type")
      .description(
          "The data-block type that the slot is intended for. This is combined with the slot name "
          "to "
          "create the slot's unique identifier, and is also used to limit (on a best-effort "
          "basis) "
          "which data-blocks the slot can be assigned to.")
      .items(rna_enum_id_type_items)
      .default_value(ID_OB)
      .required();
  func.add_string("name")
      /* Minus 2 for the ID-type prefix. */
      .maxlength(sizeof(ActionSlot::identifier) - 2)
      .label("Name")
      .description(
          "Name of the slot. This will be made unique within the Action among slots of the same "
          "type")
      .required();

  func.add_pointer("slot")
      .struct_type("ActionSlot")
      .label("")
      .description("Newly created action slot")
      .never_null()
      .function_return();

  /* Animation.slots.remove(layer) */
  func = srna.add_function("remove", "rna_Action_slots_remove");
  func.use_context().use_reports().description(
      "Remove the slot from the Action, including all animation that "
      "is associated with that slot");
  func.add_pointer("action_slot")
      .struct_type("ActionSlot")
      .label("Action Slot")
      .description("The slot to remove")
      .never_null()
      .required()
      .rna_pointer();
}

static void rna_def_action_layers(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("ActionLayers");
  rna::StructBuilder srna = rna::add_struct(brna, "ActionLayers");
  srna.sdna("bAction").label("Action Layers").description("Collection of animation layers");

  /* Animation.layers.new(...) */
  rna::FunctionBuilder func = srna.add_function("new", "rna_Action_layers_new");
  func.use_context().use_reports().description(
      "Add a layer to the Animation. Currently an Animation can only have at most one layer.");
  func.add_string("name")
      .label("Name")
      .description("Name of the layer, will be made unique within the Action")
      .maxlength(sizeof(ActionLayer::name) - 1)
      .required();
  func.add_pointer("layer")
      .struct_type("ActionLayer")
      .label("")
      .description("Newly created animation layer")
      .never_null()
      .function_return();

  /* Animation.layers.remove(layer) */
  func = srna.add_function("remove", "rna_Action_layers_remove");
  func.use_context().use_reports().description("Remove the layer from the animation");
  func.add_pointer("anim_layer")
      .struct_type("ActionLayer")
      .label("Animation Layer")
      .description("The layer to remove")
      .never_null()
      .required()
      .rna_pointer();
}

static void rna_def_action_slot(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ActionSlot");
  srna.path_func("rna_ActionSlot_path")
      .icon(ICON_ACTION_SLOT)
      .label("Action slot")
      .description(
          "Identifier for a set of channels in this Action, that can be used by a data-block "
          "to specify what it gets animated by");

  RNA_define_lib_overridable(false);

  srna.add_string("identifier")
      .name_property()
      .funcs(nullptr, nullptr, "rna_ActionSlot_identifier_set")
      .maxlength(sizeof(ActionSlot::identifier))
      .update(NC_ANIMATION | ND_ANIMCHAN, "rna_ActionSlot_identifier_update")
      .label("Slot Identifier")
      .description(
          "Used when connecting an Action to a data-block, to find the correct slot handle. This "
          "is "
          "the display name, prefixed by two characters determined by the slot's ID type");

  srna.add_enum("target_id_type")
      .sdna("idtype")
      .items(default_ActionSlot_target_id_type_items)
      .funcs(nullptr, "rna_ActionSlot_target_id_type_set", "rna_ActionSlot_target_id_type_itemf")
      .update(NC_ANIMATION | ND_ANIMCHAN, "rna_ActionSlot_identifier_update")
      .enum_no_context()
      .label("Target ID Type")
      .description(
          "Type of data-block that this slot is intended to animate; can be set "
          "when 'UNSPECIFIED' but is otherwise read-only")
      .translation_context(BLT_I18NCONTEXT_ID_ID);

  srna.add_int("target_id_type_icon")
      .funcs("rna_ActionSlot_target_id_type_icon_get")
      .editable(false);

  srna.add_string("name_display")
      .funcs("rna_ActionSlot_name_display_get",
             "rna_ActionSlot_name_display_length",
             "rna_ActionSlot_name_display_set")
      .maxlength(sizeof(ActionSlot::identifier) - 2)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_RENAME, "rna_ActionSlot_identifier_update")
      .label("Slot Display Name")
      .description(
          "Name of the slot, for display in the user interface. This name combined with the "
          "slot's "
          "data-block type is unique within its Action");

  srna.add_int("handle")
      .editable(false)
      .label("Slot Handle")
      .description(
          "Number specific to this Slot, unique within the Action.\n"
          "This is used, for example, on a ActionKeyframeStrip to look up the "
          "ActionChannelbag for this Slot");

  srna.add_bool("active")
      .sdna("slot_flags", int(animrig::Slot::Flags::Active))
      .label("Active")
      .description(
          "Whether this is the active slot, can be set by assigning to action.slots.active")
      .no_deg_update()
      .animatable(false)
      .editable(false)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_SELECTED);

  srna.add_bool("select")
      .sdna("slot_flags", int(animrig::Slot::Flags::Selected))
      .label("Select")
      .description("Selection state of the slot")
      .no_deg_update()
      .animatable(false)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_SELECTED);

  srna.add_bool("show_expanded")
      .sdna("slot_flags", int(animrig::Slot::Flags::Expanded))
      .label("Show Expanded")
      .description("Expanded state of the slot")
      .no_deg_update()
      .animatable(false)
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_SELECTED);

  rna::FunctionBuilder func = srna.add_function("users", "rna_ActionSlot_users");
  func.use_main().description(
      "Return the data-blocks that are animated by this slot of this action");
  /* Return value. */
  func.add_collection("users").struct_type("ID").function_return();

  func = srna.add_function("duplicate", "rna_ActionSlot_duplicate");
  func.description("Duplicate this slot, including all the animation data associated with it");
  /* Return value. */
  func.add_pointer("slot")
      .struct_type("ActionSlot")
      .label("Duplicated Slot")
      .description("The slot created by duplicating this one")
      .never_null()
      .function_return();
  func.use_self_id();
}

static void rna_def_ActionLayer_strips(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("ActionStrips");
  rna::StructBuilder srna = rna::add_struct(brna, "ActionStrips");
  srna.sdna("ActionLayer").label("Action Strips").description("Collection of animation strips");

  /* Layer.strips.new(type='...') */
  rna::FunctionBuilder func = srna.add_function("new", "rna_ActionStrips_new");
  func.description(
          "Add a new strip to the layer. Currently a layer can only have "
          "one strip, with infinite boundaries.")
      .use_self_id()
      .use_context()
      .use_reports();
  func.add_enum("type")
      .label("Type")
      .description("The type of strip to create")
      .items(rna_enum_strip_type_items)
      .default_value(int(animrig::Strip::Type::Keyframe));
  /* Return value. */
  func.add_pointer("strip")
      .struct_type("ActionStrip")
      .label("")
      .description("Newly created animation strip")
      .never_null()
      .function_return();

  /* Layer.strips.remove(strip) */
  func = srna.add_function("remove", "rna_ActionStrips_remove");
  func.use_self_id().use_context().use_reports().description(
      "Remove the strip from the animation layer");
  func.add_pointer("anim_strip")
      .struct_type("ActionStrip")
      .label("Animation Strip")
      .description("The strip to remove")
      .never_null()
      .required()
      .rna_pointer();
}

static void rna_def_action_layer(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "ActionLayer");
  srna.label("Action Layer").path_func("rna_ActionLayer_path");

  prop = srna.add_string("name").name_property();

  /* Disabled in RNA until layered animation is actually implemented.
   *
   * The animation evaluation already takes these into account, but there is no guarantee that the
   * mixing that is currently implemented is going to be mathematically identical to the eventual
   * implementation. */
#  if 0
  srna.add_float("influence", PROP_FACTOR)
      .range(0.0f, 1.0f)
      .label("Influence")
      .description("How much of this layer is used when blending into the lower layers")
      .step(3)
      .precision(2)
      .overridable_library()
      .update(NC_ANIMATION | ND_ANIMCHAN, "rna_Action_tag_animupdate");

  prop = srna.add_enum("mix_mode")
      .sdna("layer_mix_mode")
      .label("Mix Mode")
      .description("How animation of this layer is blended into the lower layers")
      .overridable_library()
      .items(rna_enum_layer_mix_mode_items)
      .update(NC_ANIMATION | ND_ANIMCHAN, "rna_Action_tag_animupdate");
#  endif

  /* Collection properties. */
  prop = srna.add_collection("strips")
             .struct_type("ActionStrip")
             .funcs("rna_iterator_ActionLayer_strips_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_iterator_array_dereference_get",
                    "rna_iterator_ActionLayer_strips_length")
             .label("Strips")
             .description("The list of strips that are on this animation layer");

  rna_def_ActionLayer_strips(brna, prop);
}

static void rna_def_keyframestrip_channelbags(BlenderRNA *brna,
                                              rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("ActionChannelbags");
  rna::StructBuilder srna = rna::add_struct(brna, "ActionChannelbags");
  srna.sdna("ActionStrip")
      .label("Animation Channels for Slots")
      .description(
          "For each action slot, a list of animation channels that are meant for that slot");

  /* Strip.channelbags.new(slot=...) */
  rna::FunctionBuilder func = srna.add_function("new", "rna_Channelbags_new");
  func.description(
          "Add a new channelbag to the strip, to contain animation channels for a specific slot")
      .use_self_id()
      .use_context()
      .use_reports();
  func.add_pointer("slot")
      .struct_type("ActionSlot")
      .label("Action Slot")
      .description("The slot that should be animated by this channelbag")
      .never_null()
      .required();

  /* Return value. */
  func.add_pointer("channelbag")
      .struct_type("ActionChannelbag")
      .label("")
      .description("Newly created channelbag")
      .never_null()
      .function_return();

  /* Strip.channelbags.remove(strip) */
  func = srna.add_function("remove", "rna_Channelbags_remove");
  func.use_self_id().use_context().use_reports().description(
      "Remove the channelbag from the strip");
  func.add_pointer("channelbag")
      .struct_type("ActionChannelbag")
      .label("")
      .description("The channelbag to remove")
      .never_null()
      .required()
      .rna_pointer();
}

/**
 * Define the ActionKeyframeStrip subtype of ActionStrip.
 */
static void rna_def_action_keyframe_strip(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "ActionKeyframeStrip", "ActionStrip");
  srna.label("Keyframe Animation Strip")
      .description("Strip with a set of F-Curves for each action slot")
      .sdna_from("ActionStrip", nullptr);

  prop = srna.add_collection("channelbags")
             .struct_type("ActionChannelbag")
             .funcs("rna_iterator_keyframestrip_channelbags_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_iterator_array_dereference_get",
                    "rna_iterator_keyframestrip_channelbags_length");
  rna_def_keyframestrip_channelbags(brna, prop);

  {
    /* Strip.channelbag(...). */
    rna::FunctionBuilder func = srna.add_function("channelbag", "rna_ActionStrip_channelbag");
    func.use_self_id().use_reports().description("Find the ActionChannelbag for a specific Slot");
    func.add_pointer("slot")
        .struct_type("ActionSlot")
        .label("Slot")
        .description("The slot for which to find the channelbag")
        .required();
    func.add_bool("ensure")
        .label("Create if necessary")
        .description("Ensure the channelbag exists for this slot, creating it if necessary");
    func.add_pointer("channels")
        .struct_type("ActionChannelbag")
        .label("Channels")
        .function_return();

    /* Strip.key_insert(...). */

    func = srna.add_function("key_insert", "rna_ActionStrip_key_insert");
    func.use_self_id().use_main().use_reports();
    func.add_pointer("slot")
        .struct_type("ActionSlot")
        .label("Slot")
        .description("The slot that identifies which 'thing' should be keyed")
        .required();

    func.add_string("data_path").label("Data Path").description("F-Curve data path").required();

    func.add_int("array_index")
        .label("Array Index")
        .description("Index of the animated array element, or -1 if the property is not an array")
        .default_value(-1)
        .range(INT_MIN, INT_MAX)
        .soft_range(-1, 4)
        .required();

    func.add_float("value")
        .label("Value to key")
        .description("Value of the animated property")
        .range(-FLT_MAX, FLT_MAX)
        .step(1)
        .required();

    func.add_float("time")
        .label("Time of the key")
        .description("Time, in frames, of the key")
        .range(-FLT_MAX, FLT_MAX)
        .step(1)
        .required();

    func.add_bool("success")
        .label("Success")
        .description("Whether the key was successfully inserted")
        .default_value(true)
        .function_return();
  }
}

static void rna_def_action_strip(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ActionStrip");
  srna.label("Action Strip")
      .path_func("rna_ActionStrip_path")
      .refine_func("rna_ActionStrip_refine");

  static const EnumPropertyItem prop_type_items[] = {
      {int(animrig::Strip::Type::Keyframe),
       "KEYFRAME",
       0,
       "Keyframe",
       "Strip with a set of F-Curves for each action slot"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("type").sdna("strip_type").items(prop_type_items).editable(false);

  /* Define Strip subtypes. */
  rna_def_action_keyframe_strip(brna);
}

static void rna_def_channelbag_fcurves(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("ActionChannelbagFCurves");
  rna::StructBuilder srna = rna::add_struct(brna, "ActionChannelbagFCurves");
  srna.sdna("ActionChannelbag")
      .label("F-Curves")
      .description("Collection of F-Curves for a specific action slot, on a specific strip");

  /* Channelbag.fcurves.new(...) */
  rna::FunctionBuilder func = srna.add_function("new", "rna_Channelbag_fcurve_new");
  func.description("Add an F-Curve to the channelbag").use_main().use_reports();
  func.add_string("data_path")
      .label("Data Path")
      .description("F-Curve data path to use")
      .required();
  func.add_int("index").label("Index").description("Array index").range(0, INT_MAX);
  func.add_string("group_name")
      .label("Group Name")
      .description("Name of the Group for this F-Curve, will be created if it does not exist yet")
      .maxlength(sizeof(bActionGroup::name));
  func.add_pointer("fcurve")
      .struct_type("FCurve")
      .label("")
      .description("Newly created F-Curve")
      .never_null()
      .function_return();

  func = srna.add_function("new_from_fcurve", "rna_Channelbag_fcurve_new_from_fcurve");
  func.description("Copy an F-Curve into the channelbag. The original F-Curve is unchanged")
      .use_self_id()
      .use_reports();
  func.add_pointer("source")
      .struct_type("FCurve")
      .label("Source F-Curve")
      .description("The F-Curve to copy")
      .never_null()
      .required();
  func.add_string("data_path")
      .label("Data Path")
      .description(
          "F-Curve data path to use. If not provided, this will use the same data "
          "path as the given F-Curve");
  func.add_pointer("fcurve")
      .struct_type("FCurve")
      .label("")
      .description("Newly created F-Curve")
      .never_null()
      .function_return();

  /* Channelbag.fcurves.ensure(...) */
  func = srna.add_function("ensure", "rna_Channelbag_fcurve_ensure");
  func.description("Returns the F-Curve if it already exists, and creates it if necessary")
      .use_main()
      .use_reports();
  func.add_string("data_path")
      .label("Data Path")
      .description("F-Curve data path to use")
      .required();
  func.add_int("index").label("Index").description("Array index").range(0, INT_MAX);
  func.add_string("group_name")
      .label("Group Name")
      .description(
          "Name of the Group for this F-Curve, will be created if it does not exist "
          "yet. This parameter is ignored if the F-Curve already exists")
      .maxlength(sizeof(bActionGroup::name));
  func.add_pointer("fcurve")
      .struct_type("FCurve")
      .label("")
      .description("Found or newly created F-Curve")
      .never_null()
      .function_return();

  /* Channelbag.fcurves.find(...) */
  func = srna.add_function("find", "rna_Channelbag_fcurve_find");
  func.description(
          "Find an F-Curve. Note that this function performs a linear scan "
          "of all F-Curves in the channelbag.")
      .use_reports();
  func.add_string("data_path").label("Data Path").description("F-Curve data path").required();
  func.add_int("index").label("Index").description("Array index").range(0, INT_MAX);
  func.add_pointer("fcurve")
      .struct_type("FCurve")
      .label("")
      .description("The found F-Curve, or None if it does not exist")
      .function_return();

  /* Channelbag.fcurves.remove(...) */
  func = srna.add_function("remove", "rna_Channelbag_fcurve_remove");
  func.description("Remove F-Curve").use_context().use_self_id().use_reports();
  func.add_pointer("fcurve")
      .struct_type("FCurve")
      .label("")
      .description("F-Curve to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  /* Channelbag.fcurves.clear() */
  func = srna.add_function("clear", "rna_Channelbag_fcurve_clear");
  func.use_context().use_self_id().description("Remove all F-Curves from this channelbag");
}

static void rna_def_channelbag_groups(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("ActionChannelbagGroups");
  rna::StructBuilder srna = rna::add_struct(brna, "ActionChannelbagGroups");
  srna.sdna("ActionChannelbag")
      .label("F-Curve Groups")
      .description("Collection of f-curve groups");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Channelbag_group_new");
  func.description("Create a new action group and add it to the action");
  func.add_string("name")
      .label("")
      .description("New name for the action group")
      .default_value("Group")
      .required();
  func.add_pointer("action_group")
      .struct_type("ActionGroup")
      .label("")
      .description("Newly created action group")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Channelbag_group_remove");
  func.description("Remove action group").use_reports();
  func.add_pointer("action_group")
      .struct_type("ActionGroup")
      .label("")
      .description("Action group to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_action_channelbag(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "ActionChannelbag");
  srna.label("Animation Channel Bag")
      .description("Collection of animation channels, typically associated with an action slot")
      .path_func("rna_Channelbag_path");

  srna.add_int("slot_handle").editable(false);

  srna.add_pointer("slot")
      .struct_type("ActionSlot")
      .label("Slot")
      .description("The Slot that the Channelbag's animation data is for")
      .editable(false)
      .funcs("rna_Channelbag_slot_get");

  /* Channelbag.fcurves */
  prop = srna.add_collection("fcurves")
             .funcs("rna_iterator_Channelbag_fcurves_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_iterator_array_dereference_get",
                    "rna_iterator_Channelbag_fcurves_length")
             .struct_type("FCurve")
             .label("F-Curves")
             .description("The individual F-Curves that animate the slot");
  rna_def_channelbag_fcurves(brna, prop);

  /* Channelbag.groups */
  prop = srna.add_collection("groups")
             .funcs("rna_iterator_Channelbag_groups_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_iterator_array_dereference_get",
                    "rna_iterator_Channelbag_groups_length")
             .struct_type("ActionGroup")
             .label("F-Curve Groups")
             .description(
                 "Groupings of F-Curves for display purposes, in e.g. the dopesheet and graph "
                 "editor");
  rna_def_channelbag_groups(brna, prop);
}

static void rna_def_action_group(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ActionGroup");
  srna.sdna("bActionGroup")
      .label("Action Group")
      .description("Groups of F-Curves")
      .path_func("rna_ActionGroup_path");

  srna.add_string("name").label("Name").name_property().update(NC_ANIMATION | ND_ANIMCHAN |
                                                               NA_EDITED);

  /* WARNING: be very careful when working with this list, since the endpoint is not
   * defined like a standard ListBase. Adding/removing channels from this list needs
   * extreme care, otherwise the F-Curve list running through adjacent groups does
   * not match up with the one stored in the Action, resulting in curves which do not
   * show up in animation editors. In extreme cases, animation may also selectively
   * fail to play back correctly.
   *
   * If such changes are required, these MUST go through the API functions for manipulating
   * these F-Curve groupings. Also, note that groups only apply in actions ONLY.
   */
  srna.add_collection("channels")
      .sdna("channels")
      .struct_type("FCurve")
      .funcs("rna_ActionGroup_channels_begin",
             "rna_ActionGroup_channels_next",
             "rna_ActionGroup_channels_end",
             "rna_ActionGroup_channels_get")
      .label("Channels")
      .description("F-Curves in this group");

  srna.add_bool("select")
      .sdna("flag", AGRP_SELECTED)
      .label("Select")
      .description("Action group is selected")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_SELECTED);

  srna.add_bool("lock")
      .sdna("flag", AGRP_PROTECTED)
      .label("Lock")
      .description("Action group is locked")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("mute")
      .sdna("flag", AGRP_MUTED)
      .label("Mute")
      .description("Action group is muted")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_expanded")
      .no_deg_update()
      .sdna("flag", AGRP_EXPANDED)
      .label("Expanded")
      .description("Action group is expanded except in graph editor")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("show_expanded_graph")
      .no_deg_update()
      .sdna("flag", AGRP_EXPANDED_G)
      .label("Expanded in Graph Editor")
      .description("Action group is expanded in graph editor")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("use_pin")
      .no_deg_update()
      .sdna("flag", AGRP_CURVES_ALWAYS_VISIBLE)
      .label("Pin in Graph Editor")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  /* color set */
  rna_def_actionbone_group_common(srna, NC_ANIMATION | ND_ANIMCHAN | NA_EDITED, nullptr);
}

/* =========================== Legacy Action interface =========================== */

static void rna_def_action_pose_markers(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("ActionPoseMarkers");
  rna::StructBuilder srna = rna::add_struct(brna, "ActionPoseMarkers");
  srna.sdna("bAction").label("Action Pose Markers").description("Collection of timeline markers");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Action_pose_markers_new");
  func.description("Add a pose marker to the action");
  func.add_string("name")
      .label(nullptr)
      .description("New name for the marker (not unique)")
      .default_value("Marker")
      .required();
  func.add_pointer("marker")
      .struct_type("TimelineMarker")
      .label("")
      .description("Newly created marker")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Action_pose_markers_remove");
  func.description("Remove a timeline marker").use_reports();
  func.add_pointer("marker")
      .struct_type("TimelineMarker")
      .label("")
      .description("Timeline marker to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  srna.add_pointer("active")
      .struct_type("TimelineMarker")
      .editable()
      .library_editable()
      .funcs("rna_Action_active_pose_marker_get", "rna_Action_active_pose_marker_set")
      .label("Active Pose Marker")
      .description("Active pose marker for this action");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("active_marker")
      .library_editable()
      .funcs("rna_Action_active_pose_marker_index_get",
             "rna_Action_active_pose_marker_index_set",
             "rna_Action_active_pose_marker_index_range")
      .label("Active Pose Marker Index")
      .description("Index of active pose marker");
}

static void rna_def_action(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "Action", "ID");
  srna.sdna("bAction")
      .label("Action")
      .description("A collection of F-Curves for animation")
      .icon(ICON_ACTION);

  /* Properties. */
  srna.add_bool("is_empty")
      .editable(false)
      .label("Is Empty")
      .description("False when there is any Layer, Slot, or legacy F-Curve")
      .funcs("rna_Action_is_empty_get");

  srna.add_bool("is_action_legacy")
      .editable(false)
      .label("Is Legacy Action")
      .description(
          "Return whether this is a legacy Action. Legacy Actions have no layers "
          "or slots. Since Blender 4.4 actions are automatically updated to "
          "layered actions. This will only return true on empty actions")
      .funcs("rna_Action_is_action_legacy_get");

  srna.add_bool("is_action_layered")
      .editable(false)
      .label("Is Layered Action")
      .description(
          "Return whether this is a layered Action. At this point all actions "
          "are layered through versioning and this function will always return true")
      .funcs("rna_Action_is_action_layered_get");

  /* Collection properties. */
  prop = srna.add_collection("slots")
             .struct_type("ActionSlot")
             .funcs("rna_iterator_animation_slots_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_iterator_array_dereference_get",
                    "rna_iterator_animation_slots_length")
             .label("Slots")
             .description("The list of slots in this Action");
  rna_def_action_slots(brna, prop);

  prop = srna.add_collection("layers")
             .struct_type("ActionLayer")
             .funcs("rna_iterator_action_layers_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_iterator_array_dereference_get",
                    "rna_iterator_action_layers_length")
             .label("Layers")
             .description("The list of layers that make up this Action");
  rna_def_action_layers(brna, prop);

  prop = srna.add_collection("pose_markers")
             .sdna("markers")
             .struct_type("TimelineMarker")
             /* Use lib exception so the list isn't grayed out;
              * adding/removing is still banned though, see #45689. */
             .library_editable()
             .label("Pose Markers")
             .description("Markers specific to this action, for labeling poses");
  rna_def_action_pose_markers(brna, prop);

  /* properties */
  srna.add_bool("use_frame_range")
      .animatable(false)
      .sdna("flag", ACT_FRAME_RANGE)
      .funcs(nullptr, "rna_Action_use_frame_range_set")
      .label("Manual Frame Range")
      .description(
          "Manually specify the intended playback frame range for the action "
          "(this range is used by some tools, but does not affect animation evaluation)")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_bool("use_cyclic")
      .animatable(false)
      .sdna("flag", ACT_CYCLIC)
      .label("Cyclic Animation")
      .description(
          "The action is intended to be used as a cycle looping over its manually set "
          "playback frame range (enabling this does not automatically make it loop)")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_float("frame_start", PROP_TIME)
      .animatable(false)
      .sdna("frame_start")
      .funcs(nullptr, "rna_Action_start_frame_set")
      .range(MINAFRAMEF, MAXFRAMEF)
      .label("Start Frame")
      .description("The start frame of the manually set intended playback range")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_float("frame_end", PROP_TIME)
      .animatable(false)
      .sdna("frame_end")
      .funcs(nullptr, "rna_Action_end_frame_set")
      .range(MINAFRAMEF, MAXFRAMEF)
      .label("End Frame")
      .description("The end frame of the manually set intended playback range")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_float_array("frame_range", 2, PROP_XYZ)
      .label("Frame Range")
      .description(
          "The intended playback frame range of this action, using the manually set range "
          "if available, or the combined frame range of all F-Curves within this action "
          "if not (assigning sets the manual frame range)")
      .soft_range(0, 0)
      .step(1)
      .funcs("rna_Action_frame_range_get", "rna_Action_frame_range_set")
      .update(NC_ANIMATION | ND_ANIMCHAN | NA_EDITED);

  srna.add_float_array("curve_frame_range", 2, PROP_XYZ)
      .label("Curve Frame Range")
      .description("The combined frame range of all F-Curves within this action")
      .soft_range(0, 0)
      .step(1)
      .funcs("rna_Action_curve_frame_range_get")
      .editable(false);

  rna::FunctionBuilder func = srna.add_function("deselect_keys", "rna_Action_deselect_keys");
  func.description(
      "Deselects all keys of the Action. The selection status of F-Curves is unchanged.");

  /* action.fcurve_ensure_for_datablock() */
  func = srna.add_function("fcurve_ensure_for_datablock",
                           "rna_Action_fcurve_ensure_for_datablock");
  func.description(
          "Ensure that an F-Curve exists, with the given data path and array index, for the given "
          "data-block. This action must already be assigned to the data-block. This function will "
          "also create the layer, keyframe strip, and action slot if necessary, and take care of "
          "assigning the action slot too")
      .use_main()
      .use_reports();

  func.add_pointer("datablock")
      .struct_type("ID")
      .label("")
      .description(
          "The data-block animated by this action, for which to ensure the F-Curve "
          "exists. This action must already be assigned to the data-block")
      .never_null()
      .required();
  func.add_string("data_path").label("Data Path").description("F-Curve data path").required();
  func.add_int("index").label("Index").description("Array index").range(0, INT_MAX);
  func.add_string("group_name")
      .label("Group Name")
      .description(
          "Name of the group for this F-Curve, if any. If the F-Curve already exists, this "
          "parameter is ignored");
  func.add_pointer("fcurve")
      .struct_type("FCurve")
      .label("")
      .description("The found or created F-Curve")
      .never_null()
      .function_return();

  /* API calls */
  RNA_api_action(srna);
}

/* --------- */

void RNA_def_action(BlenderRNA *brna)
{
  rna_def_action(brna);
  rna_def_action_group(brna);
  rna_def_dopesheet(brna);

  rna_def_action_slot(brna);
  rna_def_action_layer(brna);
  rna_def_action_strip(brna);
  rna_def_action_channelbag(brna);
}

}  // namespace blender

#endif
