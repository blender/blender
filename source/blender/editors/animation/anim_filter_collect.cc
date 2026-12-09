/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/**
 * Animation Channel Collection code.
 *
 * WARNING: This code CANNOT call into any context function that's implemented with (eventually) a
 * call to #ctx_data_get(). See anim_filter_fake_context.cc for further explanation.
 */

#include "anim_filter_collect_intern.hh"

#include "BLI_assert.hh"
#include "BLI_listbase.hh"
#include "BLI_span.hh"
#include "BLI_string.hh"

#include "DNA_ID.h"
#include "DNA_ID_enums.h"
#include "DNA_anim_types.h"
#include "DNA_cachefile_types.h"
#include "DNA_gpencil_legacy_types.h"
#include "DNA_grease_pencil_types.h"
#include "DNA_key_types.h"
#include "DNA_material_types.h"
#include "DNA_mesh_types.h"
#include "DNA_movieclip_types.h"
#include "DNA_node_types.h"
#include "DNA_object_types.h"
#include "DNA_sequence_types.h"
#include "DNA_world_types.h"

#include "RNA_access.hh"
#include "RNA_path.hh"
#include "RNA_prototypes.hh"

#include "BKE_anim_data.hh"
#include "BKE_context.hh"
#include "BKE_grease_pencil.hh"
#include "BKE_key.hh"
#include "BKE_main.hh"
#include "BKE_material.hh"
#include "BKE_modifier.hh"
#include "BKE_pose.hh"

#include "ANIM_action.hh"
#include "ANIM_armature.hh"
#include "ANIM_rna.hh"

#include "ED_anim_api.hh"
#include "ED_anim_filter.hh"
#include "ED_space_action.hh"
#include "ED_space_graph.hh"

#include "SEQ_iterator.hh"
#include "SEQ_modifier.hh"

#include <optional>

namespace blender::ed::animfilter {

#ifndef NDEBUG
/**
 * Debug tool that asserts the number of tags at construction is the same as at destruction.
 *
 * This helps to ensure that functions that receive a ChannelTagSet reference don't forget to pop
 * the tags they push on the stack.
 */
class AssertScopedTagCount final {
  const ChannelTagStack &tags_;
  const int64_t initial_tag_count_;

 public:
  AssertScopedTagCount() = delete;
  explicit AssertScopedTagCount(const ChannelTagStack &tags)
      : tags_(tags), initial_tag_count_(tags.size())
  {
  }
  ~AssertScopedTagCount()
  {
    BLI_assert(tags_.size() == initial_tag_count_);
  }
};
#  define assert_tag_count(tags) AssertScopedTagCount _scoped_tag_counter((tags))
#else
#  define assert_tag_count(tags) ((void)0)
#endif

bool CollectionFilters::text_matches_filter(StringRefNull text) const
{
  if (this->filter_text.is_empty()) {
    return !this->use_filter_text_invert;
  }

  const bool is_match = BLI_strcasestr(text.c_str(), this->filter_text.c_str()) != nullptr;
  return is_match != this->use_filter_text_invert;
}

bool CollectionFilters::is_data_channel_allowed(const DataChannelType channel_type) const
{
  if (this->channel_type_allowlist.is_empty()) {
    return true;
  }
  return this->channel_type_allowlist.contains(channel_type);
}

/* Find the bPoseChannel that this FCurve references. If it does not reference a pose bone, nullptr
 * is returned. The `tags` have to contain a tag of type ID that is an Object. */
static PointerRNA pose_bone_for_fcurve(const FCurve &fcurve, const ChannelTagStack &tags)
{
  assert_tag_count(tags);

  std::optional<std::string> bone_name = animrig::pose_bone_name_from_rna_path(
      fcurve.rna_path_parsed());
  if (!bone_name) {
    return {};
  }
  /* Assuming here that we have an ID that this action is assigned to. We need the object to find
   * the pose bone. */
  const ChannelTag *id_tag = tags.find_type(ChannelTagType::ANIMATED_ID);
  if (!id_tag || id_tag->source_data().type != RNA_Object) {
    return {};
  }
  Object *obj = id_tag->source_data().data_as<Object>();
  bPoseChannel *pose_bone = BKE_pose_channel_find_name(obj->pose, bone_name.value().c_str());
  PointerRNA pose_bone_pointer = RNA_pointer_create_discrete(&obj->id, RNA_PoseBone, pose_bone);
  return pose_bone_pointer;
}

/**
 * Find the KeyBlock that this FCurve references, if any.
 *
 * If it does not reference a KeyBlock, a null (dataless) RNA pointer is returned.
 *
 * `tags` must contain a tag of type ANIMATED_ID that is a Key, for resolving
 * the fcurve data path to an actual KeyBlock.
 */
static PointerRNA shape_key_for_fcurve(const FCurve &fcurve, const ChannelTagStack &tags)
{
  std::optional<UString> shape_key_name = animrig::shape_key_name_from_rna_path(
      fcurve.rna_path_parsed());
  if (!shape_key_name) {
    /* Not an fcurve for a shape key property. */
    return {};
  }

  const ChannelTag *id_tag = tags.find_type(ChannelTagType::ANIMATED_ID);
  if (!id_tag || id_tag->source_data().type != RNA_Key) {
    /* No animated `Key` ID to resolve the fcurve datapath to. */
    return {};
  }

  Key *key = id_tag->source_data().data_as<Key>();
  KeyBlock *shape_key = nullptr;
  for (KeyBlock &key_block : key->block) {
    if (key_block.name == shape_key_name) {
      shape_key = &key_block;
      break;
    }
  }

  if (shape_key == nullptr) {
    /* No matching shape key in the `Key` ID. */
    return {};
  }

  return RNA_pointer_create_discrete(&key->id, RNA_ShapeKey, shape_key);
}

/**
 * \param rna_path: the RNA path that points to this channelbag.
 */
static void collect_channels_for_channelbag(const PointerRNA &channelbag_ptr,
                                            const int channelbag_index,
                                            ChannelTagStack &tags,
                                            ParsedSourcePath &rna_path,
                                            const TimeMapping time_mapping,
                                            ChannelArena &arena)
{
  assert_tag_count(tags);

  BLI_assert(channelbag_ptr.type == RNA_ActionChannelbag);
  animrig::Channelbag &channelbag = *channelbag_ptr.data_as<animrig::Channelbag>();
  BLI_assert(channelbag.slot_handle != animrig::Slot::unassigned);

  /* Push a tag for the channelbag. This is used for setting the active group, which needs to
   * iterate all groups of the channelbag. */
  tags.push({ChannelTagType::ACTION_CHANNELBAG,
             "cbag",
             channelbag_ptr,
             ParsedRNAPathRef(rna_path),
             channelbag_index});

  for (const int64_t fcurve_index : channelbag.fcurves().index_range()) {
    FCurve *fcu = channelbag.fcurve(fcurve_index);

    if (fcu->grp) {
      /* TODO: optimize this a bit for consecutive F-Curves in the same group. */
      PointerRNA group_pointer = RNA_pointer_create_with_parent(
          channelbag_ptr, RNA_ActionGroup, fcu->grp);
      rna_path.append_member("groups"_ustr);
      rna_path.append_lookup(fcu->grp->name);
      tags.push({ChannelTagType::FCURVE_GROUP,
                 fcu->grp->name,
                 group_pointer,
                 ParsedRNAPathRef(rna_path)});
      rna_path.remove_last(2);
    }

    /* Append the FCurve to the RNA path. */
    rna_path.append_member("fcurves"_ustr);
    rna_path.append_lookup(fcurve_index);

    PointerRNA pose_bone_pointer = pose_bone_for_fcurve(*fcu, tags);
    PointerRNA shape_key_pointer = shape_key_for_fcurve(*fcu, tags);

    bool skip_fcurve = false;

    if (pose_bone_pointer.has_data()) {
      bPoseChannel *pose_bone = pose_bone_pointer.data_as<bPoseChannel>();

      Object *object = id_cast<Object *>(pose_bone_pointer.owner_id);
      bArmature *armature = id_cast<bArmature *>(object->data);
      /* We have to check for visibility here. This is not as nice as with objects where we can
       * just skip the object entirely since bones are not the owner of their animation. */
      if (!arena.filters.show_hidden &&
          !animrig::bone_is_visible(armature, {pose_bone, pose_bone->bone_get(*object)}))
      {
        skip_fcurve = true;
      }
      if (arena.filters.only_selected &&
          !animrig::bone_is_selected(armature, {pose_bone, pose_bone->bone_get(*object)}))
      {
        skip_fcurve = true;
      }
      tags.push({ChannelTagType::BONE,
                 pose_bone->name,
                 pose_bone_pointer,
                 fcu->rna_path_parsed().slice(0, 3)});
    }
    else if (shape_key_pointer.has_data()) {
      KeyBlock *shape_key = shape_key_pointer.data_as<KeyBlock>();
      tags.push({ChannelTagType::SHAPE_KEY,
                 shape_key->name,
                 shape_key_pointer,
                 fcu->rna_path_parsed().slice(0, 2)});
    }

    if (arena.filters.only_shape_key_eval_time) {
      /* This is a little hacky, but this is only done in the context of the shape key
       * mode of the dopesheet, where this simple check suffices. */
      const bool is_eval_time_path = fcu->rna_path_parsed().size() > 0 &&
                                     fcu->rna_path_parsed().last() ==
                                         rna_path::Item(rna_path::Member("eval_time"_ustr));
      skip_fcurve = !is_eval_time_path;
    }

    if (arena.filters.only_shape_keys && !shape_key_pointer.has_data()) {
      skip_fcurve = true;
    }

    if (!skip_fcurve) {
      PointerRNA fcurve_ptr = RNA_pointer_create_with_parent(channelbag_ptr, RNA_FCurve, fcu);
      FCurveChannel *channel = arena.allocate_data_channel<FCurveChannel>(
          fcurve_ptr, ParsedRNAPathRef(rna_path));
      channel->tags().set(tags.snapshot());
      channel->set_time_mapping(time_mapping);

      /* Because the text search has to apply to the label (and not just the F-Curve's RNA path),
       * the DataChannel has to be constructed in order to find its label.
       *
       * TODO: see if we can shuffle code around to determine the label _before_ doing the entire
       * tag dance. */
      if (!arena.filters.text_matches_filter(channel->label())) {
        arena.discard_last_data_channel();
      }
    }

    /* Pop the FCurve off the RNA path. */
    rna_path.remove_last(2);

    if (pose_bone_pointer.has_data()) {
      tags.pop();
    }
    else if (shape_key_pointer.has_data()) {
      tags.pop();
    }

    if (fcu->grp) {
      tags.pop();
    }
  }

  /* Pop the channelbag tag. */
  tags.pop();
}

static void collect_channels_for_action_slot(animrig::Action &action,
                                             animrig::Slot &slot,
                                             ChannelTagStack &tags,
                                             const TimeMapping mapping,
                                             ChannelArena &arena)
{
  using namespace animrig;
  assert_tag_count(tags);

  if (!arena.filters.is_data_channel_allowed(DataChannelType::FCURVE)) {
    /* Below this point we only deal with FCurve Data. With different strip types this could change
     * in the future. */
    return;
  }

  /* Start building the RNA path from the Action. */
  ParsedSourcePath rna_path;

  PointerRNA action_ptr = RNA_pointer_create_discrete(&action.id, RNA_Action, &action);
  tags.push({ChannelTagType::ACTION, action.id.name + 2, action_ptr, ParsedRNAPathRef()});

  PointerRNA slot_ptr = RNA_pointer_create_id_subdata(action.id, RNA_ActionSlot, &slot);

  rna_path.append_member("slots"_ustr);
  rna_path.append_lookup(slot.identifier);
  tags.push({ChannelTagType::ACTION_SLOT, slot.identifier + 2, slot_ptr, rna_path});
  rna_path.remove_last(2);

  for (const int layer_index : action.layers().index_range()) {
    Layer *layer = action.layer(layer_index);

    /* Append the layer to the RNA path. */
    rna_path.append_member("layers"_ustr);
    rna_path.append_lookup(layer->name);

    PointerRNA layer_ptr = RNA_pointer_create_id_subdata(action.id, RNA_ActionLayer, layer);
    /* Passing the layer index to guarantee layers are always sorted by their hierarchy. */
    tags.push({ChannelTagType::ACTION_LAYER, layer->name, layer_ptr, rna_path, layer_index});

    for (const int64_t strip_index : layer->strips().index_range()) {
      animrig::Strip *strip = layer->strip(strip_index);
      if (strip->type() != animrig::Strip::Type::Keyframe) {
        continue;
      }
      StripKeyframeData &action_strip = strip->data<StripKeyframeData>(action);
      const int64_t channelbag_index = action_strip.channelbag_index_for_slot(slot.handle);
      if (channelbag_index < 0) {
        continue;
      }

      /* Append the strip to the RNA path. */
      rna_path.append_member("strips"_ustr);
      rna_path.append_lookup(strip_index);

      Channelbag *channelbag = action_strip.channelbag(channelbag_index);
      PointerRNA strip_ptr = RNA_pointer_create_with_parent(
          layer_ptr, RNA_ActionKeyframeStrip, strip);
      tags.push({ChannelTagType::ACTION_STRIP, "strip_name_placeholder", strip_ptr, rna_path});

      /* Append the channelbag to the RNA path. */
      rna_path.append_member("channelbags"_ustr);
      rna_path.append_lookup(channelbag_index);

      PointerRNA channelbag_ptr = RNA_pointer_create_with_parent(
          strip_ptr, RNA_ActionChannelbag, channelbag);

      /* TODO: Combine the time mapping from the strip with the function argument. */
      assert_baklava_phase_1_invariants(*strip);

      collect_channels_for_channelbag(
          channelbag_ptr, channelbag_index, tags, rna_path, mapping, arena);

      /* Pop the channelbag off the RNA path. */
      rna_path.remove_last();
      rna_path.remove_last();

      /* Pop the strip off the tags & RNA path. */
      tags.pop();
      rna_path.remove_last();
      rna_path.remove_last();
    }

    /* Pop the layer off the tags & RNA path. */
    tags.pop();
    rna_path.remove_last();
    rna_path.remove_last();
  }

  tags.pop();
  tags.pop();
}

static void channels_for_action_slot(animrig::Action &action,
                                     const animrig::slot_handle_t slot_handle,
                                     ChannelTagStack &tags,
                                     TimeMapping mapping,
                                     ChannelArena &arena)
{
  animrig::Slot *slot = action.slot_for_handle(slot_handle);
  if (!slot) {
    return;
  }
  collect_channels_for_action_slot(action, *slot, tags, mapping, arena);
}

static void collect_drivers(ListBaseT<FCurve> &drivers,
                            PointerRNA &parent_ptr,
                            Vector<rna_path::Item> &rna_path_items,
                            ChannelTagStack &tags,
                            ChannelArena &arena)
{
  if (!arena.filters.is_data_channel_allowed(DataChannelType::DRIVER)) {
    return;
  }
  int i = 0;
  for (FCurve &fcurve : drivers) {
    rna_path_items.append(rna_path::LookupIndex{i});
    PointerRNA fcurve_ptr = RNA_pointer_create_with_parent(parent_ptr, RNA_FCurve, &fcurve);
    DriverChannel *channel = arena.allocate_data_channel<DriverChannel>(
        fcurve_ptr, ParsedRNAPathRef(rna_path_items));
    channel->tags().set(tags.snapshot());
    i++;
    rna_path_items.pop_last();
  }
}

/*
 * If animated_id is embedded, owner_id should be the ID that owns it.
 */
static void collect_channels_for_id(ID *animated_id,
                                    ChannelSourcingContext &ctx,
                                    ID *owner_id = nullptr,
                                    std::optional<ParsedSourcePath> embedded_property = {})
{
  if (!animated_id || ID_MISSING(animated_id)) {
    return;
  }

#ifndef NDEBUG
  if (owner_id) {
    BLI_assert_msg(animated_id->flag & ID_FLAG_EMBEDDED_DATA,
                   "Animated IDs with an owner_id MUST be marked as embedded");
    BLI_assert(embedded_property.has_value());
  }
  else {
    BLI_assert_msg(!(animated_id->flag & ID_FLAG_EMBEDDED_DATA),
                   "Animated embedded IDs MUST have an owner_id");
    BLI_assert(!embedded_property.has_value());
  }
#endif

  if (!ctx.visited_ids.add(animated_id)) {
    /* This ID was already visited. */
    return;
  }

  AnimData *adt = BKE_animdata_from_id(animated_id);

  ChannelTagStack tags;
  assert_tag_count(tags);

  PointerRNA animated_id_ptr = RNA_pointer_create_discrete(
      owner_id ? owner_id : animated_id, ID_code_to_RNA_type(animated_id->id_type()), animated_id);

  if (ctx.arena.filters.id_type_blocklist.contains(animated_id->id_type())) {
    return;
  }

  tags.push(
      {ChannelTagType::ANIMATED_ID, animated_id->name + 2, animated_id_ptr, embedded_property});

  if (adt && !adt->drivers.is_empty()) {
    PointerRNA adt_ptr = RNA_pointer_create_with_parent(animated_id_ptr, RNA_AnimData, adt);
    Vector<rna_path::Item> rna_path_items;
    rna_path_items.append(rna_path::Member{UString("animation_data")});
    rna_path_items.append(rna_path::Member{UString("drivers")});
    collect_drivers(adt->drivers, adt_ptr, rna_path_items, tags, ctx.arena);
    rna_path_items.pop_last();
    rna_path_items.pop_last();
  }

  std::optional<std::pair<animrig::Action *, animrig::Slot *>> action_and_slot =
      animrig::get_action_slot_pair(*animated_id);

  if (!action_and_slot) {
    /* While this ID may still be animated by the NLA, this was never shown in the animfilter
     * system. Animation data is only shown when the NLA strip is in tweak mode, which would
     * override the action and slot thus the above will return a value. */
    tags.pop();
    return;
  }

  TimeMapping mapping;
  {
    /* NLA time remapping that has to be here until the NLA is removed. */
    if (adt && adt->flag & ADT_NLA_EDIT_ON && adt->actstrip) {
      NlaStrip *strip = adt->actstrip;
      /* Animated strip time cannot be represented linearly and is just not supported to be drawn.
       * This matches in behavior with the legacy animfilter system. */
      if (!(strip->flag & NLASTRIP_FLAG_USR_TIME)) {
        mapping.offset = strip->start;
        mapping.scale = strip->flag & NLASTRIP_FLAG_REVERSE ? -strip->scale : strip->scale;
        mapping.scale_offset = strip->flag & NLASTRIP_FLAG_REVERSE ? strip->actend :
                                                                     strip->actstart;
      }
    }
  }

  channels_for_action_slot(
      *action_and_slot->first, action_and_slot->second->handle, tags, mapping, ctx.arena);
  tags.pop();
}

struct GreasePencilCollector {
  ChannelTagStack &tags;
  ChannelArena &arena;
  const PointerRNA gp_id_ptr;
  Vector<rna_path::Item> &layer_rna_path_items;
  Vector<rna_path::Item> &group_rna_path_items;

  void visit(bke::greasepencil::TreeNode &node, int &visit_order, const std::string indent)
  {
    assert_tag_count(tags);

    /* The visit order counts downwards, which is linked to the meaning of
     * AnimationChannel::sorting_priority_, which sorts the highest numbers first. Since these
     * channels should be sorted in visit order, the numbers have ot go from high to low, and thus
     * descend. */
    visit_order--;

    if (node.is_layer()) {
      if (!arena.filters.text_matches_filter(node.name())) {
        return;
      }

      GreasePencilLayer &gp_layer = node.as_layer();
      PointerRNA gp_layer_ptr = RNA_pointer_create_with_parent(
          gp_id_ptr, RNA_GreasePencilLayer, &gp_layer);
      layer_rna_path_items[1] = rna_path::LookupKey{UString(node.name())};

      GreasePencilChannel *gp_channel = arena.allocate_data_channel<GreasePencilChannel>(
          gp_layer_ptr, ParsedRNAPathRef(layer_rna_path_items), visit_order);
      gp_channel->tags().set(tags.snapshot());
      return;
    }

    BLI_assert(node.is_group());
    BLI_assert_msg(node.parent_group() != nullptr,
                   "The root node of the grease pencil layer tree should not be visited");

    bke::greasepencil::LayerGroup &gp_group = node.as_group();

    /* Push the GP group. */
    PointerRNA gp_group_ptr = RNA_pointer_create_with_parent(
        gp_id_ptr, RNA_GreasePencilLayerGroup, &gp_group);
    group_rna_path_items[1] = rna_path::LookupKey{UString(gp_group.name())};
    tags.push({ChannelTagType::GREASEPENCIL_GROUP,
               gp_group.name(),
               gp_group_ptr,
               ParsedRNAPathRef(group_rna_path_items),
               visit_order});

    /* Visit children. */
    for (GreasePencilLayerTreeNode &child : gp_group.children.items_reversed()) {
      this->visit(child.wrap(), visit_order, "  " + indent);
    }

    /* Pop the GP group. */
    tags.pop();
  }
};

static void collect_channels_for_grease_pencil(GreasePencil &gp, ChannelArena &arena)
{
  ChannelTagStack tags;
  assert_tag_count(tags);

  const PointerRNA gp_id_ptr = RNA_id_pointer_create(&gp.id);
  tags.push({ChannelTagType::ANIMATED_ID, gp.id.name + 2, gp_id_ptr, ParsedRNAPathRef()});

  Vector<rna_path::Item> layer_rna_path_items = {rna_path::Member{UString("layers")}};
  Vector<rna_path::Item> group_rna_path_items = {rna_path::Member{UString("layer_groups")}};
  layer_rna_path_items.resize(2);
  group_rna_path_items.resize(2);

  GreasePencilCollector collector = {
      tags, arena, gp_id_ptr, layer_rna_path_items, group_rna_path_items};

  /* The root node of the tree doesn't represent any animatable data, so don't visit it, just use
   * it to get to its children. */
  int visit_order = 0;
  for (GreasePencilLayerTreeNode &child : gp.root_group().children.items_reversed()) {
    collector.visit(child.wrap(), visit_order, "  ");
  }

  /* Pop the GP ID. */
  tags.pop();
}

struct ModifierIDIterArgs {
  ChannelSourcingContext &ctx;
};

static void foreach_modifier_ID_callback(void *user_data,
                                         Object * /* ob */,
                                         ID **idpoin,
                                         LibraryForeachIDCallbackFlag /*cb_flag*/)
{
  ID *id = *idpoin;
  if (id == nullptr) {
    return;
  }
  ModifierIDIterArgs *args = reinterpret_cast<ModifierIDIterArgs *>(user_data);
  switch (id->id_type()) {
    case ID_NT:
    case ID_TE:
    case ID_CF:
      collect_channels_for_id(id, args->ctx);
      break;
    default:
      break;
  }
}

static void collect_channels_for_material(Material &mat, ChannelSourcingContext &ctx)
{
  if (ctx.arena.filters.id_type_blocklist.contains(ID_MA)) {
    /* This has to be done here, instead of in the collect_channels_for_id() calls below, because
     * the embedded node tree is presented in Blender's UI as "the material". Filtering out a
     * material should also hide their node tree, even when node trees are not blocklisted. */
    return;
  }

  collect_channels_for_id(&mat.id, ctx);

  ParsedSourcePath path_to_embedded_id;
  path_to_embedded_id.items.append(rna_path::Member{UString("nodetree")});
  collect_channels_for_id(&mat.nodetree->id, ctx, &mat.id, path_to_embedded_id);
}

static void collect_channels_for_world(World &world, ChannelSourcingContext &ctx)
{
  if (ctx.arena.filters.id_type_blocklist.contains(ID_WO)) {
    /* This has to be done here, instead of in the collect_channels_for_id() calls below, because
     * the embedded node tree is presented in Blender's UI as "the world". Filtering out a
     * world should also hide their node tree, even when node trees are not blocklisted. */
    return;
  }

  collect_channels_for_id(&world.id, ctx);

  ParsedSourcePath path_to_embedded_id;
  path_to_embedded_id.items.append(rna_path::Member{UString("nodetree")});
  collect_channels_for_id(&world.nodetree->id, ctx, &world.id, path_to_embedded_id);
}

void collect_channels_for_object(Object &obj, ChannelSourcingContext &ctx)
{
  collect_channels_for_id(&obj.id, ctx);
  collect_channels_for_id(obj.data, ctx);

  for (const int i : IndexRange(obj.totcol)) {
    /* The given number is expected to be 1 based... why........ */
    Material *mat = BKE_object_material_get(&obj, i + 1);

    if (mat) {
      collect_channels_for_material(*mat, ctx);
    }
  }
  if (obj.data) {
    switch (obj.type) {
      case OB_GREASE_PENCIL:
        if (!ctx.arena.filters.id_type_blocklist.contains(ID_GP) &&
            ctx.arena.filters.is_data_channel_allowed(DataChannelType::GREASE_PENCIL))
        {
          collect_channels_for_grease_pencil(*id_cast<GreasePencil *>(obj.data), ctx.arena);
        }
        break;

      case OB_MESH: {
        Mesh *mesh = id_cast<Mesh *>(obj.data);
        if (mesh->key) {
          collect_channels_for_id(&mesh->key->id, ctx);
        }
        break;
      }

      default:
        break;
    }
  }

  if (!ctx.arena.filters.ignore_modifier_ids) {
    ModifierIDIterArgs args(ctx);
    BKE_modifiers_foreach_ID_link(&obj, foreach_modifier_ID_callback, &args);
  }
}

static void collect_channels_for_scene(Scene &scene, ChannelSourcingContext &ctx)
{
  collect_channels_for_id(&scene.id, ctx);
  if (scene.world) {
    collect_channels_for_world(*scene.world, ctx);
  }

  /* Include various node trees, unless they are on the blocklist. */
  if (ctx.arena.filters.id_type_blocklist.contains(ID_NT)) {
    /* Compositor effect node trees. */
    for (SceneCompositorEffect &effect : scene.compositor_effects) {
      collect_channels_for_id(id_cast<ID *>(effect.node_group), ctx);
    }

    /* VSE strip node trees. */
    if (scene.ed) {
      VectorSet<ID *> node_trees;
      seq::foreach_strip(&scene.ed->seqbase, [&ctx](Strip *strip) {
        if (strip->type == STRIP_TYPE_COMPOSITOR && strip->effectdata) {
          CompositorEffectVars *comp_data = static_cast<CompositorEffectVars *>(strip->effectdata);
          collect_channels_for_id(id_cast<ID *>(comp_data->node_group), ctx);
        }

        if (!ctx.arena.filters.ignore_modifier_ids) {
          seq::foreach_strip_modifier_id(strip, [&](ID *id) {
            if (id->id_type() == ID_NT) {
              collect_channels_for_id(id, ctx);
            }
          });
        }
        return true;
      });
    }
  }
}

static void collect_global_channels(Main &bmain, ChannelSourcingContext &ctx)
{
  for (CacheFile &cache_file : bmain.cachefiles) {
    /* TODO: include the cachefile-specific data as well? Is there any? */
    collect_channels_for_id(&cache_file.id, ctx);
  }

  for (bGPdata &annotation_data : bmain.gpencils) {
    /* TODO: include the annotation-specific data as well? Is there any? */
    collect_channels_for_id(&annotation_data.id, ctx);
  }

  for (MovieClip &clip : bmain.movieclips) {
    /* TODO: include the movieclip-specific data as well? Is there any? */
    collect_channels_for_id(&clip.id, ctx);
  }
}

/**
 * Collect all the animation channels for the given Action.
 *
 * The active object is passed in for resolving F-Curve RNA paths and for selection syncing.
 * Normally this uses a random ID that's animated by the relevant slot, but if the active object is
 * animated by that same slot, that gets presedence.
 */
static void collect_action_channels(Main &bmain,
                                    animrig::Action &action,
                                    ChannelArena &arena,
                                    ID *active_object_id)
{
  using namespace animrig;
  PRF_scope_with_name("ed::animfilter::collect_action_channels", ProfileCategory::Editor);

  ChannelTagStack tags;
  assert_tag_count(tags);

  ChannelSourcingContext ctx(arena);

  /* Start building the RNA path from the Action. */
  ParsedSourcePath rna_path;
  PointerRNA action_ptr = RNA_id_pointer_create(&action.id);
  tags.push({ChannelTagType::ACTION, action.id.name + 2, action_ptr, ParsedRNAPathRef()});

  /* Loop over the layers. */
  for (const int layer_index : action.layers().index_range()) {
    Layer *layer = action.layer(layer_index);

    /* Append the layer to the RNA path. */
    rna_path.append_member("layers"_ustr);
    rna_path.append_lookup(layer->name);

    PointerRNA layer_ptr = RNA_pointer_create_id_subdata(action.id, RNA_ActionLayer, layer);
    /* Passing the layer index to guarantee layers are always sorted by their hierarchy. */
    tags.push({ChannelTagType::ACTION_LAYER, layer->name, layer_ptr, rna_path, layer_index});

    for (const int strip_index : layer->strips().index_range()) {
      animrig::Strip *strip = layer->strip(strip_index);
      if (strip->type() != animrig::Strip::Type::Keyframe) {
        continue;
      }
      TimeMapping mapping;
      mapping.offset = strip->frame_offset;

      /* Append the strip to the RNA path. */
      rna_path.append_member("strips"_ustr);
      rna_path.append_lookup(strip_index);

      /* Add tag for the strip. */
      PointerRNA strip_ptr = RNA_pointer_create_with_parent(
          layer_ptr, RNA_ActionKeyframeStrip, strip);
      tags.push({ChannelTagType::ACTION_STRIP,
                 "strip_name_placeholder",
                 strip_ptr,
                 rna_path,
                 strip_index});

      /* Loop over the Channelbags in this Strip. */
      StripKeyframeData &stripdata = strip->data<StripKeyframeData>(action);
      for (const int channelbag_index : stripdata.channelbags().index_range()) {
        Channelbag *channelbag = stripdata.channelbag(channelbag_index);
        Slot *slot = action.slot_for_handle(channelbag->slot_handle);
        BLI_assert(slot); /* A channelbag should always have a matching slot. */

        {
          /* Push the tag for the slot itself. The RNA path starts at the Action directly. */
          PointerRNA slot_ptr = RNA_pointer_create_with_parent(action_ptr, RNA_ActionSlot, slot);
          tags.push({ChannelTagType::ACTION_SLOT,
                     slot->identifier + 2,
                     slot_ptr,
                     ParsedRNAPathRef({
                         rna_path::Member{UString("slots")},
                         rna_path::LookupKey{UString(slot->identifier)},
                     })});
        }

        /* Push a tag for the ID animated by this Slot. That way, the F-Curve labels
         * can be resolved properly, and channels_for_channelbag() can find pose bones. */
        bool did_push_slot_user_tag = false;
        Span<ID *> slot_users = slot->users(bmain);
        if (!slot_users.is_empty()) {
          did_push_slot_user_tag = true;

          /* Prioritize the active object over other slot users. */
          ID *slot_user;
          if (slot_users.contains(active_object_id)) {
            slot_user = active_object_id;
          }
          else {
            slot_user = slot_users[0];
          }
          tags.push({ChannelTagType::ANIMATED_ID,
                     slot_user->name + 2,
                     RNA_id_pointer_create(slot_user),
                     ParsedRNAPathRef()});
        }

        /* Append the channelbag to the RNA path (no tag for channelbags). */
        rna_path.append_member("channelbags"_ustr);
        rna_path.append_lookup(channelbag_index);

        PointerRNA channelbag_ptr = RNA_pointer_create_with_parent(
            strip_ptr, RNA_ActionChannelbag, channelbag);
        collect_channels_for_channelbag(
            channelbag_ptr, channelbag_index, tags, rna_path, mapping, arena);

        /* Pop the slot & user tags. */
        if (did_push_slot_user_tag) {
          tags.pop();
        }
        tags.pop();

        /* Pop the channelbag off the RNA path. */
        rna_path.remove_last(2);
      }

      /* Pop the strip off the tags & RNA path. */
      tags.pop();
      rna_path.remove_last(2);
    }

    /* Pop the layer off the tags & RNA path. */
    tags.pop();
    rna_path.remove_last(2);
  }

  /* Pop the Action off the tags. */
  tags.pop();
  BLI_assert(tags.is_empty());
  BLI_assert(rna_path.items.is_empty());
}

void collect_action_editor_channels(const bContext &C, ChannelArena &arena)
{
  /* At this moment, the Action editor always shows the Action assigned to the active Object. */
  Object *active_object = CTX_data_active_object(&C);
  if (!active_object || !active_object->adt || !active_object->adt->action) {
    return;
  }
  animrig::Action &action = active_object->adt->action->wrap();

  Main *bmain = CTX_data_main(&C);
  collect_action_channels(*bmain, action, arena, &active_object->id);
}

/**
 * Collect all shape key channels, including unanimated ones, from the given Key datablock.
 *
 * This is only intended to be used for the shape key mode of the dope sheet editor. Simply
 * collecting animated shape key channels is already handled normally by
 * `collect_channels_for_id()`.
 *
 * Summary channels for any unanimated shape keys are created via sentinal data channels.
 *
 * \see `collect_channels_for_id()`
 */
static void collect_shape_key_channels(ChannelArena &arena, Key &key)
{
  using namespace animrig;
  PRF_scope_with_name("ed::animfilter::collect_shape_key_channels", ProfileCategory::Editor);

  /* Get the animated channels. */
  ChannelSourcingContext ctx(arena);
  collect_channels_for_id(&key.id, ctx);

  /* Build a map of `shape_key -> shape_key_tags` for the collected channels so far. */
  Map<KeyBlock *, Vector<ChannelTag *>> shape_key_tag_map;
  for (DataChannel *channel : arena.data_channels) {
    ChannelTag *shape_key_tag = channel->tags().first_by_type(ChannelTagType::SHAPE_KEY);
    if (shape_key_tag == nullptr) {
      continue;
    }
    KeyBlock *shape_key = shape_key_tag->source_data().data_as<KeyBlock>();
    shape_key_tag_map.lookup_or_add_default(shape_key).append(shape_key_tag);
  }

  Vector<rna_path::Item> rna_path_items;
  ChannelTagStack tags;
  assert_tag_count(tags);

  /* Push the `Key` tag. */
  PointerRNA key_ptr = RNA_id_pointer_create(&key.id);
  tags.push({ChannelTagType::ANIMATED_ID, key.id.name + 2, key_ptr, ParsedRNAPathRef()});

  /* Loop over the shape keys in the `Key` and:
   *
   * - For shape keys that already have channels, set the sorting priority of the shape
   *   key tags to match the order of the shape keys in `Key`.
   * - For shape keys without channels, create sentinel channels for them, also with
   *   appropriate tag sorting priority. */
  int shape_key_index = 0;
  rna_path_items.append(rna_path::Member{UString("key_blocks")});
  for (KeyBlock &shape_key : key.block) {
    /* Increment at the top so we don't have to worry about the early continues.
     *
     * Weirdly, the basis (first) key is index 1, not 0, for some reason. So this
     * is actually correct. */
    shape_key_index++;
    const int sort_priority = -shape_key_index;

    if (&shape_key == key.refkey) {
      /* Skip the basis key. */
      continue;
    }

    /* If tags for the shape key already exist, assign it the right sorting priority. */
    if (const Vector<ChannelTag *> *vec = shape_key_tag_map.lookup_ptr(&shape_key)) {
      for (ChannelTag *tag : *vec) {
        tag->set_sort_priority(sort_priority);
      }
      continue;
    }

    /* Skip creating a sentinel channel for the shape key if it doesn't match the
     * current filter. */
    if (!arena.filters.text_matches_filter(shape_key.name)) {
      continue;
    }

    /* Push shape key lookup key. */
    rna_path_items.append(rna_path::LookupKey{UString(shape_key.name)});

    /* Push shape key tag. */
    tags.push({ChannelTagType::SHAPE_KEY,
               shape_key.name,
               RNA_pointer_create_discrete(&key.id, RNA_ShapeKey, &shape_key),
               ParsedRNAPathRef(rna_path_items),
               sort_priority});

    /* Create sentinel data channel. */
    PointerRNA shape_key_ptr = RNA_pointer_create_with_parent(key_ptr, RNA_ShapeKey, &shape_key);
    SentinelChannel *channel = arena.allocate_data_channel<SentinelChannel>(
        shape_key_ptr, ParsedRNAPathRef(rna_path_items));
    channel->tags().set(tags.snapshot());

    /* Pop shape key lookup key. */
    rna_path_items.pop_last();

    /* Pop the shape key tag. */
    tags.pop();
  }
  rna_path_items.pop_last();

  /* Pop the `Key` tag. */
  tags.pop();
  BLI_assert(tags.is_empty());
  BLI_assert(rna_path_items.is_empty());
}

void collect_shape_key_editor_channels(const bContext &C, ChannelArena &arena)
{
  /* The shape key animation editor only shows the shape keys of the active Object. */
  Object *active_object = CTX_data_active_object(&C);
  if (!active_object) {
    return;
  }

  Key *active_object_key = BKE_key_from_object(active_object);
  if (!active_object_key) {
    return;
  }

  if (active_object_key->type != ShapekeyContainerType::KEY_RELATIVE) {
    /* Non-relative shape keys just show shape key eval time, and only if keyed. */
    arena.filters.only_shape_key_eval_time = true;
    ChannelSourcingContext ctx(arena);
    collect_channels_for_id(&active_object_key->id, ctx);
  }
  else {
    arena.filters.only_shape_keys = true;
    collect_shape_key_channels(arena, *active_object_key);
  }
}

void collect_animation_channels(const bContext &C, ChannelArena &arena)
{
  PRF_scope_with_name("ed::animfilter::collect_animation_channels", ProfileCategory::Editor);

  ChannelSourcingContext ctx(arena);

  /* Objects. */
  {
    Vector<Object *> objects;
    if (arena.filters.only_selected) {
      objects = fake_ctx_selected_objects(C);
    }
    /* Show *all* objects. */
    else if (arena.filters.show_hidden) {
      /* We can check this after `only_selected` because selected objects have to be visible. */
      Main *bmain = CTX_data_main(&C);
      for (Object &obj : bmain->objects) {
        objects.append(&obj);
      }
    }
    else {
      /* Show all visible. */
      objects = fake_ctx_visible_objects(C);
    }

    for (Object *object : objects) {
      collect_channels_for_object(*object, ctx);
    }
  }

  if (arena.filters.only_selected) {
    /* All the animation data below only shows with 'Only Show Selected' off. */
    return;
  }

  /* Scene. */
  const bool is_sequencer = CTX_wm_space_seq(&C) != nullptr;
  Scene *scene = is_sequencer ? CTX_data_sequencer_scene(&C) : CTX_data_scene(&C);
  if (scene) {
    collect_channels_for_scene(*scene, ctx);
  }

  /* Global data from Main. */
  if (Main *bmain = CTX_data_main(&C)) {
    collect_global_channels(*bmain, ctx);
  }
}

CollectionFilters get_filters(const bDopeSheet &ads)
{
  CollectionFilters filters;
  filters.only_selected = ads.filterflag & ADS_FILTER_ONLYSEL;
  filters.show_hidden = ads.filterflag & ADS_FILTER_INCL_HIDDEN;
  /* TODO: implement. See `fcurve_has_errors`. */
  filters.only_errors = ads.filterflag & ADS_FILTER_ONLY_ERRORS;
  filters.ignore_modifier_ids = ads.filterflag & ADS_FILTER_NOMODIFIERS;

  filters.use_filter_text_invert = ads.flag & ADS_FLAG_INVERT_FILTER;
  filters.filter_text = ads.searchstr;

  /* This is not nice but we have to keep for backwards compatibility. In the future it would be
   * good to store the ID type bit directly on the dopesheet. */
  if (ads.filterflag & ADS_FILTER_NOSHAPEKEYS) {
    filters.id_type_blocklist.add(ID_KE);
  }
  if (ads.filterflag & ADS_FILTER_NOMESH) {
    filters.id_type_blocklist.add(ID_ME);
  }
  if (ads.filterflag & ADS_FILTER_NOOBJ) {
    filters.id_type_blocklist.add(ID_OB);
  }
  if (ads.filterflag & ADS_FILTER_NOLAT) {
    filters.id_type_blocklist.add(ID_LT);
  }
  if (ads.filterflag & ADS_FILTER_NOCAM) {
    filters.id_type_blocklist.add(ID_CA);
  }
  if (ads.filterflag & ADS_FILTER_NOMAT) {
    filters.id_type_blocklist.add(ID_MA);
  }
  if (ads.filterflag & ADS_FILTER_NOLAM) {
    filters.id_type_blocklist.add(ID_LA);
  }
  if (ads.filterflag & ADS_FILTER_NOCUR) {
    filters.id_type_blocklist.add(ID_CV);
  }
  if (ads.filterflag & ADS_FILTER_NOWOR) {
    filters.id_type_blocklist.add(ID_WO);
  }
  if (ads.filterflag & ADS_FILTER_NOSCE) {
    filters.id_type_blocklist.add(ID_SCE);
  }
  if (ads.filterflag & ADS_FILTER_NOPART) {
    filters.id_type_blocklist.add(ID_PA);
  }
  if (ads.filterflag & ADS_FILTER_NOMBA) {
    filters.id_type_blocklist.add(ID_MB);
  }
  if (ads.filterflag & ADS_FILTER_NOARM) {
    filters.id_type_blocklist.add(ID_AR);
  }
  if (ads.filterflag & ADS_FILTER_NONTREE) {
    filters.id_type_blocklist.add(ID_NT);
  }
  if (ads.filterflag & ADS_FILTER_NOTEX) {
    filters.id_type_blocklist.add(ID_TE);
  }
  if (ads.filterflag & ADS_FILTER_NOSPK) {
    filters.id_type_blocklist.add(ID_SPK);
  }
  if (ads.filterflag & ADS_FILTER_NOLINESTYLE) {
    filters.id_type_blocklist.add(ID_LS);
  }
  if (ads.filterflag & ADS_FILTER_NOGPENCIL) {
    filters.id_type_blocklist.add(ID_GP);
  }
  /* Ignoring ADS_FILTER_NLA_NOACT since we don't support the NLA here.  */

  /* NOTE: checking `filterflag2` from here on! */
  if (ads.filterflag2 & ADS_FILTER_NOCACHEFILES) {
    filters.id_type_blocklist.add(ID_CF);
  }
  if (ads.filterflag2 & ADS_FILTER_NOMOVIECLIPS) {
    filters.id_type_blocklist.add(ID_MC);
  }
  if (ads.filterflag2 & ADS_FILTER_NOHAIR) {
    /* TODO hair has no ID type? */
    // filters.id_type_blocklist.add();
  }
  if (ads.filterflag2 & ADS_FILTER_NOPOINTCLOUD) {
    filters.id_type_blocklist.add(ID_PT);
  }
  if (ads.filterflag2 & ADS_FILTER_NOVOLUME) {
    filters.id_type_blocklist.add(ID_VO);
  }
  if (ads.filterflag2 & ADS_FILTER_DRIVER_FALLBACK_AS_ERROR) {
    /* TODO check in legacy system how that worked. */
    // filters.id_type_blocklist.add(ID_CF);
  }
  if (ads.filterflag2 & ADS_FILTER_NOLIGHTPROBE) {
    filters.id_type_blocklist.add(ID_LP);
  }
  return filters;
}

bool do_sync_channel_selection_to_secondary(const CollectionFilters &filters)
{
  /* Selection syncing should only be on if the list of channels is independent of the bone/object
   * selection. */
  return !filters.only_selected;
}

/* -------- ChannelArenaMaybeOwner ---------- */

ChannelArena *ChannelArenaMaybeOwner::get_ptr(variant &variant)
{
  return std::visit(
      [](auto &x) -> ChannelArena * {
        if constexpr (std::is_same_v<std::decay_t<decltype(x)>, ChannelArena>) {
          return &x;
        }
        if constexpr (std::is_same_v<std::decay_t<decltype(x)>,
                                     std::reference_wrapper<ChannelArena>>)
        {
          return &x.get();
        }
        return nullptr;
      },
      variant);
}

ChannelArenaMaybeOwner ChannelArenaMaybeOwner::from_cached(ChannelArena &arena)
{
  return ChannelArenaMaybeOwner{std::in_place_type<std::reference_wrapper<ChannelArena>>, arena};
}

ChannelArenaMaybeOwner ChannelArenaMaybeOwner::from_temporary(ChannelArena &&arena)
{
  return ChannelArenaMaybeOwner{std::in_place_type<ChannelArena>, std::move(arena)};
}

ChannelArena *ChannelArenaMaybeOwner::operator->()
{
  return get_ptr(storage_);
}
ChannelArena &ChannelArenaMaybeOwner::operator*()
{
  return *ChannelArenaMaybeOwner::get_ptr(storage_);
}
bool ChannelArenaMaybeOwner::has_value() const
{
  return !std::holds_alternative<std::monostate>(storage_);
}
bool ChannelArenaMaybeOwner::is_borrowed() const
{
  return std::holds_alternative<std::reference_wrapper<ChannelArena>>(storage_);
}

ChannelArenaMaybeOwner get_summary_tree_for_context(const bContext &C)
{
  ScrArea *area = CTX_wm_area(&C);
  if (!area) {
    // TODO: maybe this should just return the default/global view of the animation data
    BLI_assert_unreachable();
    return ChannelArenaMaybeOwner::from_temporary(ChannelArena{});
  }

  switch (area->spacetype) {
    case SPACE_ACTION:
      return ChannelArenaMaybeOwner::from_cached(action::get_summary_tree(C));
    case SPACE_GRAPH:
      return ChannelArenaMaybeOwner::from_cached(graph::get_summary_tree(C));
    case SPACE_NLA:
      // TODO: figure out how to deal with operators asking for animation data in the NLA.
      BLI_assert_unreachable();
      return ChannelArenaMaybeOwner::from_temporary(ChannelArena{});
    case SPACE_EMPTY:
    case SPACE_VIEW3D:
    case SPACE_OUTLINER:
    case SPACE_PROPERTIES:
    case SPACE_FILE:
    case SPACE_IMAGE:
    case SPACE_INFO:
    case SPACE_SEQ:
    case SPACE_TEXT:
    case SPACE_SCRIPT:
    case SPACE_NODE:
    case SPACE_CONSOLE:
    case SPACE_USERPREF:
    case SPACE_CLIP:
    case SPACE_TOPBAR:
    case SPACE_STATUSBAR:
    case SPACE_SPREADSHEET:
    case SPACE_PROJECT:
      // TODO: return the default/global view of the animation data.
      BLI_assert_unreachable();
      return ChannelArenaMaybeOwner::from_temporary(ChannelArena{});
  }

  BLI_assert_unreachable();
  return ChannelArenaMaybeOwner::from_temporary(ChannelArena{});
}

}  // namespace blender::ed::animfilter
