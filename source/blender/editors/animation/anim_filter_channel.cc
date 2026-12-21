/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include <algorithm>
#include <limits>
#include <ostream>
#include <string>

#include "BLI_assert.hh"
#include "BLI_listbase.hh"

#include "DNA_ID.h"
#include "DNA_ID_enums.h"
#include "DNA_action_types.h"
#include "DNA_anim_types.h"
#include "DNA_armature_types.h"
#include "DNA_layer_types.h"
#include "DNA_object_types.h"

#include "RNA_access.hh"
#include "RNA_path.hh"
#include "RNA_prototypes.hh"

#include "BKE_animsys.hh"
#include "BKE_context.hh"
#include "BKE_fcurve.hh"
#include "BKE_global.hh"
#include "BKE_grease_pencil.hh"
#include "BKE_key.hh"
#include "BKE_layer.hh"
#include "BKE_lib_id.hh"
#include "BKE_library.hh"
#include "BKE_scene.hh"

#include "ED_anim_api.hh"
#include "ED_anim_filter.hh"
#include "ED_anim_filter_debug.hh"
#include "ED_grease_pencil.hh"
#include "ED_keyframes_keylist.hh"
#include "ED_object.hh"
#include "ED_outliner.hh"

#include "ANIM_action.hh"
#include "ANIM_armature.hh"
#include "ANIM_rna.hh"

#include "DEG_depsgraph.hh"

#include "WM_types.hh"

namespace blender::ed::animfilter {

/* --------- ChannelAPI ----------- */

/* For channels without underlying data. */
class NoOpChannelAPI : public AbstractChannelAPI {
 public:
  void set_selected(const bContext & /*C*/,
                    bool /*is_selected*/,
                    bool /*do_sync_to_secondary*/) override
  {
  }
  bool is_selected() const override
  {
    return false;
  }
};

class ObjectChannelAPI : public AbstractChannelAPI {
  Object &object_;

 public:
  ObjectChannelAPI(Object &object) : object_(object) {}

  void set_selected(const bContext & /*C*/,
                    const bool is_selected,
                    bool /*do_sync_to_secondary*/) override
  {
    BLI_assert_msg(object_.adt, "animated object is expected to have an AnimData struct");
    flag_update(object_.adt->flag, ADT_UI_SELECTED, is_selected);
  }

  bool is_selected() const override
  {
    BLI_assert_msg(object_.adt, "animated object is expected to have an AnimData struct");
    return flag_is_set(object_.adt->flag, ADT_UI_SELECTED);
  }
};

class FCurveChannelAPI : public AbstractChannelAPI {
  FCurve &fcurve_;
  /* Can be nullptr when the F-Curve doesn't come from a channelbag. In that case, there may be
   * multiple F-Curves marked as 'active'. */
  animrig::Channelbag *channelbag_;

 public:
  FCurveChannelAPI(FCurve &fcurve, animrig::Channelbag *channelbag)
      : fcurve_(fcurve), channelbag_(channelbag)
  {
  }

  void set_selected(const bContext & /*C*/,
                    const bool is_selected,
                    bool /*do_sync_to_secondary*/) override
  {
    flag_update(fcurve_.flag, FCURVE_SELECTED, is_selected);
  }
  bool is_selected() const override
  {
    return flag_is_set(fcurve_.flag, FCURVE_SELECTED);
  }

  /**
   * Legacy support for 'active F-Curve' support.
   *
   * New code should be using the active channel from the ChannelArena, and not the FCURVE_ACTIVE
   * flag.
   */
  void set_active(const bContext & /*C*/, bool /*do_sync_to_secondary*/) override
  {
    if (!channelbag_) {
      /* Without a channelbag, we can only set this F-Curve's flag. There may be more marked as
       * active now. */
      flag_update(fcurve_.flag, FCURVE_ACTIVE, true);
      return;
    }

    for (FCurve *fcurve : channelbag_->fcurves()) {
      const bool is_active = (fcurve == &fcurve_);
      flag_update(fcurve->flag, FCURVE_ACTIVE, is_active);
    }

    BLI_assert_msg(fcurve_.flag & FCURVE_ACTIVE, "F-Curve was not found in its channelbag");
  }
};

class GreasePencilChannelAPI : public AbstractChannelAPI {
  bke::greasepencil::Layer &layer_;

 public:
  GreasePencilChannelAPI(GreasePencilLayer &gp_layer) : layer_(gp_layer.wrap()) {}

  void set_selected(const bContext & /*C*/,
                    const bool is_selected,
                    bool /*do_sync_to_secondary*/) override
  {
    layer_.set_selected(is_selected);
  }
  bool is_selected() const override
  {
    return layer_.is_selected();
  }
};

class ActionChannelAPI : public AbstractChannelAPI {
  bAction &action_;

 public:
  ActionChannelAPI(bAction &action) : action_(action) {}
  void set_selected(const bContext & /*C*/,
                    const bool is_selected,
                    bool /*do_sync_to_secondary*/) override
  {
    flag_update(action_.flag, ACT_SELECTED, is_selected);
  }
  bool is_selected() const override
  {
    return flag_is_set(action_.flag, ACT_SELECTED);
  }
};

/**
 * Set/clear the pose bone's POSE_CHANNEL_SELECTED flag, and if do_sync_to_secondary is true, also
 * set the actual bone selection state.
 */
static void set_pose_bone_selected(const PointerRNA &pose_bone_ptr,
                                   const bool is_selected,
                                   const bool do_sync_to_secondary)
{
  bPoseChannel *pose_bone = pose_bone_ptr.data_as<bPoseChannel>();
  flag_update(pose_bone->flag, POSE_CHANNEL_SELECTED, is_selected);

  if (!do_sync_to_secondary) {
    return;
  }

  const Object *pose_object = id_cast<Object *>(pose_bone_ptr.owner_id);
  if (!ID_IS_EDITABLE(&pose_object->id)) {
    return;
  }

  if (!animrig::bone_is_selectable(*pose_object, pose_bone)) {
    return;
  }

  if (is_selected) {
    animrig::bone_select(pose_bone);
  }
  else {
    animrig::bone_deselect(pose_bone);
  }

  WM_main_add_notifier(NC_OBJECT | ND_BONE_SELECT, pose_bone_ptr.owner_id);
  DEG_id_tag_update(pose_bone_ptr.owner_id, ID_RECALC_GEOMETRY);
  /* TODO: call ED_outliner_select_sync_from_pose_bone_tag() as well. But that currently requires
   * the bContext, which is unavailable here. */
}

static void set_pose_bone_active(const PointerRNA &pose_bone_ptr, const bool is_active)
{
  /* The 'active' state is tracked by the Armature, not the Pose. */
  Object *pose_ob = id_cast<Object *>(pose_bone_ptr.owner_id);
  bArmature *armature = id_cast<bArmature *>(pose_ob->data);
  bPoseChannel *pose_bone = pose_bone_ptr.data_as<bPoseChannel>();
  Bone *armature_bone = pose_bone->bone_get(*pose_ob);

  const bool is_currently_active = (armature->act_bone == armature_bone);
  if (is_currently_active == is_active) {
    /* Nothing needs to change. */
    return;
  }

  /* Just write to the Armature. If it is linked and not writable, the active bone won't be saved,
   * but that's better than disallowing it from becoming active in the first place. */
  if (is_active) {
    armature->act_bone = armature_bone;
  }
  else {
    armature->act_bone = nullptr;
  }

  WM_main_add_notifier(NC_OBJECT | ND_BONE_ACTIVE, pose_bone_ptr.owner_id);
  DEG_id_tag_update(pose_bone_ptr.owner_id, ID_RECALC_GEOMETRY);
  /* TODO: call ED_outliner_select_sync_from_pose_bone_tag() as well. But that currently requires
   * the bContext, which is unavailable here. */
}

class ActionGroupChannelAPI : public AbstractChannelAPI {
  bActionGroup &group_;
  animrig::Channelbag &channelbag_;

  /**
   * The pose bone this ActionGroup represents, if any.
   * This is used for selection syncing.
   */
  PointerRNA pose_bone_ptr_ = {};

 public:
  ActionGroupChannelAPI(bActionGroup &group,
                        animrig::Channelbag &channelbag,
                        const ChannelTag *pose_bone_tag)
      : group_(group), channelbag_(channelbag)
  {
    if (pose_bone_tag) {
      pose_bone_ptr_ = pose_bone_tag->source_data();
      BLI_assert(pose_bone_ptr_.has_owner_id());
      BLI_assert(pose_bone_ptr_.has_data());
      BLI_assert(pose_bone_ptr_.type == RNA_PoseBone);
    }
  }

  void set_selected(const bContext & /*C*/,
                    const bool is_selected,
                    const bool do_sync_to_secondary) override
  {
    flag_update(group_.flag, AGRP_SELECTED, is_selected);

    if (pose_bone_ptr_.has_data()) {
      set_pose_bone_selected(pose_bone_ptr_, is_selected, do_sync_to_secondary);
    }
  }
  bool is_selected() const override
  {
    return flag_is_set(group_.flag, AGRP_SELECTED);
  }
  void set_active(const bContext & /*C*/, bool do_sync_to_secondary) override
  {
    for (bActionGroup *group : channelbag_.channel_groups()) {
      const bool is_active = (group == &group_);
      flag_update(group->flag, AGRP_ACTIVE, is_active);
    }
    if (do_sync_to_secondary && pose_bone_ptr_.has_data()) {
      set_pose_bone_active(pose_bone_ptr_, true);
    }
  }
};

class ActionSlotChannelAPI : public AbstractChannelAPI {
  animrig::Slot &slot_;

 public:
  ActionSlotChannelAPI(animrig::Slot &slot) : slot_(slot) {}
  void set_selected(const bContext & /*C*/,
                    const bool is_selected,
                    bool /*do_sync_to_secondary*/) override
  {
    slot_.set_selected(is_selected);
  }
  bool is_selected() const override
  {
    return slot_.is_selected();
  }
};

class AnimDataChannelAPI : public AbstractChannelAPI {
  AnimData &adt_;

 public:
  AnimDataChannelAPI(AnimData &adt) : adt_(adt) {}
  void set_selected(const bContext & /*C*/,
                    const bool is_selected,
                    bool /*do_sync_to_secondary*/) override
  {
    flag_update(adt_.flag, ADT_UI_SELECTED, is_selected);
  }
  bool is_selected() const override
  {
    return flag_is_set(adt_.flag, ADT_UI_SELECTED);
  }
};

class PoseBoneChannelAPI : public AbstractChannelAPI {
  PointerRNA pose_bone_ptr_;

 public:
  PoseBoneChannelAPI(const PointerRNA &pose_bone_ptr) : pose_bone_ptr_(pose_bone_ptr)
  {
    BLI_assert(pose_bone_ptr.has_owner_id());
    BLI_assert(pose_bone_ptr.has_data());
    BLI_assert(pose_bone_ptr.type == RNA_PoseBone);
  }

  void set_selected(const bContext & /*C*/,
                    const bool is_selected,
                    const bool do_sync_to_secondary) override
  {
    set_pose_bone_selected(pose_bone_ptr_, is_selected, do_sync_to_secondary);
  }
  bool is_selected() const override
  {
    const bPoseChannel *pose_bone = pose_bone_ptr_.data_as<bPoseChannel>();
    return flag_is_set(pose_bone->flag, POSE_CHANNEL_SELECTED);
  }
};

class ShapeKeyChannelAPI : public AbstractChannelAPI {
  PointerRNA shape_key_ptr_;

 public:
  ShapeKeyChannelAPI(const PointerRNA &shape_key_ptr) : shape_key_ptr_(shape_key_ptr)
  {
    BLI_assert(shape_key_ptr.has_owner_id());
    BLI_assert(shape_key_ptr.has_data());
    BLI_assert(shape_key_ptr.type == RNA_ShapeKey);
  }

  void set_selected(const bContext & /*C*/,
                    const bool is_selected,
                    const bool /* do_sync_to_secondary */) override
  {
    KeyBlock *shape_key = this->shape_key_ptr_.data_as<KeyBlock>();
    flag_update(shape_key->flag, KeyBlockFlag::KEYBLOCK_SEL, is_selected);
    WM_main_add_notifier(NC_ANIMATION | ND_ANIMCHAN | NA_SELECTED, nullptr);
  }
  bool is_selected() const override
  {
    const KeyBlock *shape_key = this->shape_key_ptr_.data_as<KeyBlock>();
    return flag_is_set(shape_key->flag, KeyBlockFlag::KEYBLOCK_SEL);
  }
  void set_active(const bContext &C, bool /* do_sync_to_secondary */) override
  {
    /* The active shape key index is stored on the object for some crazy reason,
     * so we have to find the right object.
     *
     * For now, we just check the active object, and if it's not a match we bail.
     * In practice this is fine, because changing the active shape key is only
     * meaningful when working on the active object anyway. */
    Object *active_object = CTX_data_active_object(&C);
    if (active_object == nullptr) {
      return;
    }
    Key *key = BKE_key_from_object(active_object);
    if (key == nullptr || &key->id != this->shape_key_ptr_.owner_id) {
      return;
    }

    KeyBlock *shape_key = this->shape_key_ptr_.data_as<KeyBlock>();
    active_object->shapenr = BLI_findindex(&key->block, shape_key) + 1;

    WM_main_add_notifier(NC_ANIMATION | ND_ANIMCHAN | NA_SELECTED, nullptr);
  }
};

void AbstractChannelAPI::set_active(const bContext & /*C*/, bool /*do_sync_to_secondary*/) {}

std::unique_ptr<AbstractChannelAPI> create_channel_api(const AnimationChannel &channel)
{
  const PointerRNA &ptr = channel.source();

  if (!ptr.has_data()) {
    return std::make_unique<NoOpChannelAPI>();
  }
  if (ptr.type == RNA_FCurve) {
    animrig::Channelbag *channelbag = channel.tags().data_of_first_tag<animrig::Channelbag>(
        ChannelTagType::ACTION_CHANNELBAG);
    return std::make_unique<FCurveChannelAPI>(*ptr.data_as<FCurve>(), channelbag);
  }
  if (ptr.type == RNA_GreasePencilLayer) {
    return std::make_unique<GreasePencilChannelAPI>(*ptr.data_as<GreasePencilLayer>());
  }
  if (ptr.type == RNA_Object) {
    return std::make_unique<ObjectChannelAPI>(*ptr.data_as<Object>());
  }
  if (ptr.type == RNA_Action) {
    return std::make_unique<ActionChannelAPI>(*ptr.data_as<bAction>());
  }
  if (ptr.type == RNA_ActionGroup) {
    /* Get the pose bone that's represented by this F-Curve Group (if any). */
    BLI_assert(channel.type() == AnimationChannelType::SUMMARY);
    BLI_assert(ptr.has_data());
    const ChannelTag *pose_bone_tag = channel.tags().first_by_type(ChannelTagType::BONE);
    animrig::Channelbag *channelbag = channel.tags().data_of_first_tag<animrig::Channelbag>(
        ChannelTagType::ACTION_CHANNELBAG);
    BLI_assert(channelbag);

    return std::make_unique<ActionGroupChannelAPI>(
        *ptr.data_as<bActionGroup>(), *channelbag, pose_bone_tag);
  }
  if (ptr.type == RNA_ActionSlot) {
    return std::make_unique<ActionSlotChannelAPI>(*ptr.data_as<animrig::Slot>());
  }
  if (ptr.type == RNA_PoseBone) {
    return std::make_unique<PoseBoneChannelAPI>(ptr);
  }
  if (ptr.type == RNA_ShapeKey) {
    return std::make_unique<ShapeKeyChannelAPI>(ptr);
  }

  /* Keep last. Most generic channel API. */
  if (RNA_struct_is_ID(ptr.type)) {
    AnimData *adt = BKE_animdata_from_id(ptr.owner_id);
    if (adt) {
      return std::make_unique<AnimDataChannelAPI>(*adt);
    }
  }

  /* There are certain types that are not selectable that also never have been selectable.
   * - Grease Pencil Group. */
  return std::make_unique<NoOpChannelAPI>();
}

/* --------- ChannelIdentifier ----------- */

bool ChannelIdentifier::operator==(const ChannelIdentifier &other) const
{
  /* Note: keep these in sync with #ChannelIdentifier::hash(). */
  if (other.owner_session_uid != this->owner_session_uid ||
      other.parent_session_uid != this->parent_session_uid)
  {
    return false;
  }
  return this->source_rna_path.items == other.source_rna_path.items;
}

uint64_t ChannelIdentifier::hash() const
{
  /* Note: keep these in sync with #ChannelIdentifier::operator==(). */
  return get_default_hash(
      this->owner_session_uid, this->source_rna_path.items, this->parent_session_uid);
}

/**
 * Assert that the path constructed for this PointerRNA actually matches the RNA path Blender
 * would generate for it.
 */
static void assert_same_rna_path(const ParsedSourcePath &parsed_rna_path,
                                 const PointerRNA &rna_pointer)
{
  UNUSED_VARS_NDEBUG(parsed_rna_path, rna_pointer);
#ifndef NDEBUG
  std::optional<std::string> rna_path_given = parsed_rna_path.to_string();
  std::optional<std::string> rna_path_generated = RNA_path_from_ID_to_struct(&rna_pointer);

  if (rna_path_given == rna_path_generated) {
    return;
  }

  /* A given path that has an empty value will result in a 'no value' generated path, which is a
   * valid case. */
  if (rna_path_given.has_value() && rna_path_given->empty() && !rna_path_generated.has_value()) {
    return;
  }

  std::cerr << "RNA paths do not match:" << std::endl;
  if (rna_path_given) {
    std::cerr << "   Given    : " << *rna_path_given << std::endl;
  }
  else {
    std::cerr << "   Given    : no path" << std::endl;
  }
  if (rna_path_generated) {
    std::cerr << "   Generated: " << *rna_path_generated << std::endl;
  }
  else {
    std::cerr << "   Generated: no path" << std::endl;
  }
  BLI_assert_unreachable();
#endif
}

static InterpolationSummary combine_interpolation(const InterpolationSummary a,
                                                  const InterpolationSummary b)
{
  if (a == b) {
    return a;
  }
  if (a == InterpolationSummary::NONE) {
    return b;
  }
  if (b == InterpolationSummary::NONE) {
    return a;
  }
  return InterpolationSummary::MIXED;
}

static eBezTriple_KeyframeType combine_key_type(const eBezTriple_KeyframeType a,
                                                const eBezTriple_KeyframeType b)
{
  if (a == b) {
    return a;
  }
  /* If key types don't match, fall back to regular keys. */
  return eBezTriple_KeyframeType::BEZT_KEYTYPE_KEYFRAME;
}

static KeyframeHandleSummary combine_key_handles(const KeyframeHandleSummary a,
                                                 const KeyframeHandleSummary b)
{
  if (a == b) {
    return a;
  }
  return KeyframeHandleSummary::UNSPECIFIED;
}

static KeyframeExtremeSummary combine_extreme_types(const KeyframeExtremeSummary a,
                                                    const KeyframeExtremeSummary b)
{
  if (a == b) {
    return a;
  }
  return KeyframeExtremeSummary::MIXED;
}

void KeyPoint::merge(const KeyPoint &other)
{
  /* This is merged even for KeyPoints that have a higher frame number because they have an effect
   * in the time until the KeyPoint. */
  has_motion |= other.has_motion;
  interpolation = combine_interpolation(interpolation, other.interpolation);

  if (other.frame > this->frame) {
    return;
  }

  if (other.frame == this->frame) {
    is_selected |= other.is_selected;
    key_type = combine_key_type(key_type, other.key_type);
    handle_type = combine_key_handles(handle_type, other.handle_type);
    extreme_type = combine_extreme_types(extreme_type, other.extreme_type);
    return;
  }

  /* Always use the lowest frame value. */
  BLI_assert(other.frame < this->frame);
  frame = other.frame;
  is_selected = other.is_selected;
  key_type = other.key_type;
  handle_type = other.handle_type;
  extreme_type = other.extreme_type;
}

void ChannelSettingState::merge(const ChannelSettingState &other)
{
  if (!other.is_defined()) {
    return;
  }
  if (!this->is_defined()) {
    this->value = other.value;
    return;
  }

  if (this->value != other.value) {
    this->value = ChannelSettingValue::MIXED;
  }
}

void ChannelSettings::merge(const ChannelSettings &other)
{
  for (const int key : IndexRange(int(ChannelSettingKey::_MAX))) {
    this->states_[key].merge(other.states_[key]);
  }
}

ChannelSettingState ChannelSettings::get_state(const ChannelSettingKey key) const
{
  return this->states_[int(key)];
}

void ChannelSettings::set_state(const ChannelSettingKey key, const bool value)
{
  this->states_[int(key)].value = value ? ChannelSettingValue::ON : ChannelSettingValue::OFF;
}

void ChannelSettings::set_enabled(const ChannelSettingKey key, const bool value)
{
  this->states_[int(key)].enabled = value;
}

ChannelTag::ChannelTag(const ChannelTagType type,
                       const StringRef label,
                       const PointerRNA &source_data,
                       const std::optional<ParsedSourcePath> source_rna_path,
                       const int sort_priority)
    : tag_type_(type),
      label_(label),
      source_data_(source_data),
      source_rna_path_(source_rna_path),
      priority_(sort_priority)
{
  /* This assert no longer works, because embedded IDs are handled by setting the
   * source_data.owner_id to the owning ID, and adding the property necessary to reach the embedded
   * ID to source_rna_path:
   *
   * assert_same_rna_path(*source_rna_path_, source_data_);
   */

  BLI_assert_msg(!source_data.has_owner_id() ||
                     !(source_data.owner_id->flag & ID_FLAG_EMBEDDED_DATA),
                 "ed::animfilter::ChannelTag can only source from real IDs, not embedded ones");
}

/* ===== AnimationChannel ===== */

AnimationChannel::AnimationChannel(const AnimationChannelType type, const StringRef label)
    : type_(type), label_(label)
{
}

AnimationChannel::AnimationChannel(const AnimationChannel &other)
    : type_(other.type_),
      /* Mark as dirty so that data points don't have to be copied. */
      flags_(other.flags_ | ANIM_CHANNEL_DIRTY_DATA | ANIM_CHANNEL_DIRTY_SETTINGS),
      label_(other.label_),
      source_rna_path_(other.source_rna_path_),
      channel_settings_(other.channel_settings_),
      sorting_priority_(other.sorting_priority_),
      tags_(other.tags_),
      source_(other.source_),
      parent_session_uid_(other.parent_session_uid_)
{
}

AnimationChannel::AnimationChannel(AnimationChannel &&other)
    : type_(other.type_),
      flags_(other.flags_),
      label_(std::move(other.label_)),
      source_rna_path_(std::move(other.source_rna_path_)),
      datapoints_(std::move(other.datapoints_)),
      channel_settings_(other.channel_settings_),
      tags_(std::move(other.tags_)),
      source_(std::move(other.source_)),
      channel_api_(std::move(other.channel_api_))
{
  /* Reset the non-std::move'd fields on 'other'. */
  other.type_ = AnimationChannelType::UNKNOWN;
  other.flags_ = ANIM_CHANNEL_DIRTY_DATA;
  other.source_rna_path_.reset();
  other.sorting_priority_ = DEFAULT_SORTING;
  other.tags_ = ChannelTagSet{};
  other.parent_session_uid_ = 0;
}

uint64_t AnimationChannel::hash() const
{
  return get_default_hash(
      type_, source_.type, source_.owner_id, source_.data, parent_session_uid_);
}

const ChannelIdentifier &AnimationChannel::identifier() const
{
  if (this->identifier_) {
    return *this->identifier_;
  }

  uint owner_session_uid = MAIN_ID_SESSION_UID_UNSET;
  if (source_.has_owner_id()) {
    BLI_assert_msg(!(source_.owner_id->flag & ID_FLAG_EMBEDDED_DATA),
                   "A channel's source cannot be an embedded data-block");
    BKE_lib_libblock_session_uid_ensure(source_.owner_id);
    owner_session_uid = source_.owner_id->session_uid;
  }

  this->identifier_.emplace(ChannelIdentifier{
      owner_session_uid,
      /* The identifier makes no distinction between 'no path' or 'empty path'. */
      /* TODO: maybe this class should also remove this distinction? */
      source_rna_path_.value_or(ParsedSourcePath()),
      parent_session_uid_,
  });

  return *this->identifier_;
}

bool AnimationChannel::source_is_id() const
{
  return source_.has_owner_id() && source_.owner_id == source_.data;
}

ID_Type AnimationChannel::source_id_type() const
{
  if (this->source_id_type_ == IDTYPE_UNKNOWN) {
    this->source_id_type_ = ID_Type(RNA_type_to_ID_code(source_.type));
  }
  return this->source_id_type_;
}

bool AnimationChannel::source_is_type(const StructRNA *rna_type) const
{
  return this->source_.has_data() && this->source_.type == rna_type;
}

bool AnimationChannel::is_source_editable() const
{
  if (!this->source_) {
    return false;
  }

  /* We use `BKE_id_is_editable()` rather than `ID_IS_EDITABLE()` because
   * the latter doesn't account for higher-level things like system overrides
   * that shouldn't be treated as editable outside of e.g. library override
   * internals and such.
   *
   * `nullptr` is passed as the bmain parameter because that
   * parameter isn't actually needed (and appears to not even
   * be used?). */
  return BKE_id_is_editable(nullptr, this->source_.owner_id);
}

void AnimationChannel::source_set(PointerRNA &&source_ptr)
{
  BLI_assert_msg(
      !source_ptr.has_owner_id() || !(source_ptr.owner_id->flag & ID_FLAG_EMBEDDED_DATA),
      "ed::animfilter::AnimationChannel can only source from real IDs, not embedded ones");

  this->source_id_type_ = source_ptr.has_owner_id() ? source_ptr.owner_id->id_type() : ID_Type(0);
  this->source_ = std::move(source_ptr);
}

void AnimationChannel::source_set(const PointerRNA &source_ptr)
{
  BLI_assert_msg(
      !source_ptr.has_owner_id() || !(source_ptr.owner_id->flag & ID_FLAG_EMBEDDED_DATA),
      "ed::animfilter::AnimationChannel can only source from real IDs, not embedded ones");

  this->source_id_type_ = source_ptr.has_owner_id() ? source_ptr.owner_id->id_type() : ID_Type(0);
  this->source_ = source_ptr;
}

Span<KeyPoint> AnimationChannel::datapoints()
{
  if (this->flags_ & ANIM_CHANNEL_DIRTY_DATA) {
    this->gather_channel_data();
    this->flags_ &= ~ANIM_CHANNEL_DIRTY_DATA;
  }
  return this->datapoints_;
}

const ChannelSettings &AnimationChannel::channel_settings()
{
  if (this->flags_ & ANIM_CHANNEL_DIRTY_SETTINGS) {
    this->gather_channel_settings();
    this->flags_ &= ~ANIM_CHANNEL_DIRTY_SETTINGS;
  }
  return this->channel_settings_;
}

bool AnimationChannel::is_setting_on(ChannelSettingKey setting)
{
  const ChannelSettings &settings = this->channel_settings();
  return settings.get_state(setting).value == ChannelSettingValue::ON;
}

/* ===== SummaryChannel ===== */

SummaryChannel::SummaryChannel(const StringRef label)
    : AnimationChannel(AnimationChannelType::SUMMARY, label)
{
}

SummaryChannel::SummaryChannel(const ChannelTag *tag)
    : AnimationChannel(AnimationChannelType::SUMMARY, tag->label())
{
  this->source_set(tag->source_data());
  this->source_rna_path_ = tag->source_rna_path();
  this->tag_type_ = tag->tag_type();

  sorting_priority_ = tag->sort_priority();
}

void SummaryChannel::change_datapoint_selection(const SelectionMode mode,
                                                const Bounds<float> range)
{
  /* Any modifications to the range would happen here. E.g. for time remapping. */
  for (AnimationChannel *child : children_) {
    child->change_datapoint_selection(mode, range);
  }
}

static bool point_less_than(const KeyPoint &p, const float frame)
{
  return p.frame < frame;
}

const KeyPoint *AnimationChannel::closest_datapoint(const float frame, Bounds<float> range)
{
  Span<KeyPoint> datapoints = this->datapoints();
  if (datapoints.is_empty()) {
    return nullptr;
  }
  const KeyPoint *closest = std::lower_bound(
      datapoints.begin(), datapoints.end(), frame, point_less_than);
  if (closest == datapoints.end()) {
    if (closest != datapoints.begin() && (closest - 1)->frame >= range.min) {
      return closest - 1;
    }
    return nullptr;
  }
  if (closest + 1 != datapoints.end()) {
    if (abs((closest + 1)->frame - frame) < abs(closest->frame - frame)) {
      closest = closest + 1;
    }
  }
  if (closest != datapoints.begin()) {
    if (abs((closest - 1)->frame - frame) < abs(closest->frame - frame)) {
      closest = closest - 1;
    }
  }
  if (closest->frame < range.min || closest->frame > range.max) {
    return nullptr;
  }
  return closest;
}

void SummaryChannel::ui_state_map_set(ChannelUIStateMap *ui_state_map)
{
  this->ui_state_map_ = ui_state_map;
}

void SummaryChannel::ui_state_ensure()
{
  if (this->is_ui_state_map_used_ || !this->ui_state_map_) {
    /* The internal properties have already been updated for the UI state. */
    /* Also having no UI state to read from is fine, it'll just mean using the defaults. */
    return;
  }
  this->is_ui_state_map_used_ = true;

  const AnimationChannelUIState *ui_state = this->ui_state_map_->lookup_ptr(this->identifier());
  if (!ui_state) {
    /* No UI state stored, so just use the defaults. */
    this->is_collapsed_.reset();
    return;
  }

  /* Update properties from the found UI state. */
  this->is_collapsed_ = ui_state->is_collapsed;
}

bool SummaryChannel::is_collapsed() const
{
  /* Cast away constness so that the UI state can be loaded if necessary. */
  const_cast<SummaryChannel *>(this)->ui_state_ensure();

  if (!this->is_collapsed_.has_value()) {
    return this->is_default_collapsed_;
  }
  return this->is_collapsed_.value();
}

void SummaryChannel::set_collapsed(const bool is_collapsed)
{
  this->is_collapsed_ = is_collapsed;
}

void SummaryChannel::gather_channel_data()
{
  PRF_scope_with_name("ed::animfilter::SummaryChannel::gather_channel_data",
                      ProfileCategory::Editor);

  this->datapoints_.clear();

  /* Combine the datapoints of all children by iterating them front to back. Assumes that the data
   * is sorted. */
  Array<int> channel_keypoint_indices(this->children_.size());
  Array<Span<KeyPoint>> channel_keypoints(this->children_.size());
  for (const int channel_index : this->children_.index_range()) {
    channel_keypoints[channel_index] = this->children_[channel_index]->datapoints();
    channel_keypoint_indices[channel_index] = 0;
  }

  /* Used to track if any child channel can be iterated further. */
  bool has_data = true;

  /* Store the index of the child channels for which we need to step to the next KeyPoint. */
  Vector<int> channels_to_advance;
  channels_to_advance.reserve(this->children_.size());
  while (has_data) {
    has_data = false;

    channels_to_advance.clear();
    KeyPoint next_keypoint;

    for (const int channel_index : channel_keypoint_indices.index_range()) {
      Span<KeyPoint> child_keypoints = channel_keypoints[channel_index];
      const int keypoint_index = channel_keypoint_indices[channel_index];
      if (keypoint_index >= child_keypoints.size()) {
        continue;
      }

      has_data = true;
      const KeyPoint &child_keypoint = child_keypoints[keypoint_index];
      const float frame_before_merge = next_keypoint.frame;
      next_keypoint.merge(child_keypoint);
      if (child_keypoint.frame > next_keypoint.frame) {
        continue;
      }

      if (child_keypoint.frame < frame_before_merge) {
        channels_to_advance.clear();
        channels_to_advance.append(channel_index);
      }
      else {
        BLI_assert(child_keypoint.frame == next_keypoint.frame);
        channels_to_advance.append(channel_index);
      }
    }

    for (const int channel_index : channels_to_advance) {
      channel_keypoint_indices[channel_index]++;
    }

    if (has_data) {
      this->datapoints_.append(std::move(next_keypoint));
    }
  }
}

void SummaryChannel::gather_channel_settings()
{
  this->channel_settings_ = {};
  for (AnimationChannel *child : this->children_) {
    this->channel_settings_.merge(child->channel_settings());
  }
  /* Special case for GP groups. They override the visibility setting. */
  if (this->source_is_type(RNA_GreasePencilLayerGroup)) {
    bke::greasepencil::LayerGroup &group =
        this->source().data_as<GreasePencilLayerTreeGroup>()->wrap();
    this->channel_settings_.set_state(
        ChannelSettingKey::VISIBLE_V3D,
        !(group.base.flag & GreasePencilLayerTreeNodeFlag::GP_LAYER_TREE_NODE_HIDE));
    if (group.as_node().parent_group()) {
      this->channel_settings_.set_enabled(ChannelSettingKey::VISIBLE_V3D,
                                          group.as_node().parent_group()->is_visible());
    }
  }
}

void SummaryChannel::set_setting(const ChannelSettingKey setting, const bool value)
{
  this->flags_ |= ANIM_CHANNEL_DIRTY_SETTINGS;
  if (setting == ChannelSettingKey::VISIBLE_V3D &&
      this->source_is_type(RNA_GreasePencilLayerGroup))
  {
    /* Special case for GP groups. They should not flush their visibility setting to children but
     * instead set their own flag. */
    flag_update(this->source().data_as<GreasePencilLayerTreeGroup>()->base.flag,
                GreasePencilLayerTreeNodeFlag::GP_LAYER_TREE_NODE_HIDE,
                !value);
    DEG_id_tag_update(this->source().owner_id, ID_RECALC_GEOMETRY);
    WM_main_add_notifier(NC_GPENCIL | NA_EDITED, this->source().owner_id);
    return;
  }
  for (AnimationChannel *child : this->children_) {
    /* Just flush the call down to children. */
    child->set_setting(setting, value);
  }
}

Span<AnimationChannel *> SummaryChannel::children() const
{
  return this->children_;
}

void SummaryChannel::add_child(AnimationChannel &child)
{
  BLI_assert(&child != this);
  this->children_.append(&child);
}

static bool animation_channel_compare_function(const AnimationChannel *channel_a,
                                               const AnimationChannel *channel_b)
{
  static const Array<ID_Type> id_type_order = {
      ID_AC, /* Actions are always at the top.  */
      ID_OB,
      /* Then object data. */
      ID_ME,        /* Mesh */
      ID_KE,        /* Shape Keys go directly under meshes. */
      ID_CU_LEGACY, /* Curve. ID_CV should be used in the future (see #95355). */
      ID_MB,        /* MetaBall */
      ID_LT,        /* Lattice */
      ID_LA,        /* Light */
      ID_CA,        /* Camera */
      ID_SPK,       /* Speaker */
      ID_TE,        /* Tex (Texture) */
      ID_AR,        /* bArmature */
      ID_GP,        /* Grease Pencil */
      ID_GD_LEGACY, /* bGPdata, (legacy Grease Pencil) */
      ID_LP,        /* LightProbe */
      ID_CV,        /* Curves */
      ID_PT,        /* PointCloud */
      ID_VO,        /* Volume */

      /* Then things we want to see underneath object data. */
      ID_MA, /* Material */
      ID_IM, /* Image */

      /* Then the rest is unlisted, which will just be sorted after the above, by their numerical
       * ID type. */
  };

  const int sorting_prio_a = channel_a->sorting_priority();
  const int sorting_prio_b = channel_b->sorting_priority();

  if (sorting_prio_a != sorting_prio_b) {
    return sorting_prio_a > sorting_prio_b;
  }

  if (sorting_prio_a == AnimationChannel::NO_SORTING) {
    return false;
  }

  /* Sort datablocks by type first, before sorting by their label. */
  const bool a_source_is_id = channel_a->source_is_id();
  const bool b_source_is_id = channel_b->source_is_id();
  /* When A and B are mixed, sort IDs above non-IDs. */
  if (a_source_is_id != b_source_is_id) {
    return a_source_is_id;
  }
  if (a_source_is_id && b_source_is_id) {
    /* When both are IDs, sort them by type. Fall through if the type is also the same. */
    const ID_Type id_type_a = channel_a->source_id_type();
    const ID_Type id_type_b = channel_b->source_id_type();
    if (id_type_a != id_type_b) {
      const int order_a = id_type_order.as_span().first_index_try(id_type_a);
      const int order_b = id_type_order.as_span().first_index_try(id_type_b);
      if (order_a == order_b) {
        /* Sort by numerical ID type. */
        return id_type_a < id_type_b;
      }
      if (order_a < 0) {
        /* If A's order cannot be found (-1), sort it below B. */
        return false;
      }
      if (order_b < 0) {
        /* If B's order cannot be found (-1), sort it below A. */
        return true;
      }
      return order_a < order_b;
    }
  }

  /* Sort by RNA path, if those are available. */
  const std::optional<ParsedSourcePath> sorting_path_a = channel_a->sorting_rna_path();
  const std::optional<ParsedSourcePath> sorting_path_b = channel_b->sorting_rna_path();
  if (sorting_path_a && sorting_path_b) {
    if (*sorting_path_a != *sorting_path_b) {
      return *sorting_path_a < *sorting_path_b;
    }
  }

  return channel_a->label() < channel_b->label();
}

void SummaryChannel::finalize_after_grouping(const bool collapse_leaf_summaries)
{
  const ChannelIdentifier my_ident = this->identifier();

  bool all_children_are_datachannel = true;
  for (AnimationChannel *child : this->children_) {
    child->parent_identifier_set(my_ident);

    if (child->type() != AnimationChannelType::SUMMARY) {
      continue;
    }

    all_children_are_datachannel = false;
    reinterpret_cast<SummaryChannel *>(child)->finalize_after_grouping(collapse_leaf_summaries);
  }

  this->is_default_collapsed_ = all_children_are_datachannel && collapse_leaf_summaries;
}

void SummaryChannel::remove_sentinel_children()
{
  for (int64_t i = 0; i < this->children_.size();) {
    AnimationChannel *child = this->children_[i];
    if (child->type() == AnimationChannelType::DATA &&
        static_cast<DataChannel *>(child)->data_type() == DataChannelType::SENTINEL)
    {
      this->children_.remove_and_reorder(i);
      continue;
    }

    i++;
  }
}

void SummaryChannel::sort_children()
{
  std::ranges::sort(this->children_, animation_channel_compare_function);
}

/* ===== DataChannel ===== */

DataChannel::DataChannel(const StringRef label,
                         const DataChannelType data_type,
                         const ParsedSourcePath &source_rna_path)
    : AnimationChannel(AnimationChannelType::DATA, label), data_type_(data_type)
{
  source_rna_path_ = source_rna_path;
}

void DataChannel::datachannel_hash(UniqueHashBytes &hash) const
{
  /* Note: this intentionally does not include label_. Although it would be nice to have an
   * automatic rebuild of the ChannelArena when things get renamed, so that the labels are always
   * correct, doing that via the hash function would also reset the channel's UI state whenever it
   * is renamed. It would also make it lose its 'active channel' status. */

  hash.add(this->type_);
  hash.add(this->data_type_);
  hash.add(this->flags_);

  const PointerRNA &source = this->source();
  hash.add(source.type);
  hash.add(source.owner_id);
  /* Also include the ID type, as pointers can be reused. But if the pointer is reused by an ID of
   * the same type, and the source.data pointer is also the same & pointing to something of the
   * same type, then this data channel should be safe to use. */
  hash.add(source.owner_id ? source.owner_id->id_type() : ID_Type(0));
  hash.add(source.data);

  /* Include sort priority of both the data channel itself and its tags, to ensure that the UI
   * tree gets rebuilt with the proper ordering when sort order changes. */
  hash.add(this->sorting_priority());
  for (const ChannelTag &tag : this->tags_.all()) {
    hash.add(tag.sort_priority());
  }
}

/* ===== F-Curve Channel ===== */
static std::optional<StringRefNull> last_rna_path_member(const ParsedRNAPathRef path)
{
  if (path.is_empty()) {
    return std::nullopt;
  }
  const rna_path::Member *property = std::get_if<rna_path::Member>(&path.last());
  if (!property) {
    return std::nullopt;
  }
  return property->identifier.ref();
}

FCurveChannel::FCurveChannel(const PointerRNA &fcurve_ptr, const ParsedSourcePath source_rna_path)
    : DataChannel(
          /* Store the RNA path as the default label, so that if the animated ID cannot be found,
             there is at least something recognisable to show. */
          fcurve_ptr.data_as<FCurve>()->rna_path(),
          DataChannelType::FCURVE,
          source_rna_path)
{
  assert_same_rna_path(*source_rna_path_, fcurve_ptr);

  this->source_set(fcurve_ptr);

  const FCurve &fcurve = *fcurve_ptr.data_as<FCurve>();
  sorting_priority_ = BASE_SORTING_PRIORITY;

  const ParsedRNAPathRef rna_path = fcurve.rna_path_parsed();
  const std::optional<StringRefNull> last_member = last_rna_path_member(rna_path);
  if (!last_member) {
    return;
  }

  /* Group loc/rot/scale together, in that order. */
  if (last_member.value() == "location") {
    sorting_priority_ += 300;
  }
  else if (animrig::is_rotation_path(rna_path)) {
    sorting_priority_ += 200;
  }
  else if (last_member.value() == "scale") {
    sorting_priority_ += 100;
  }
}

/* ===== Shared Channel Functions ===== */

/* Extracted to a separate function because the code is shared with drivers. In fact this could
 * probably be a function in bke. */
static void change_fcurve_key_selection(FCurve &fcurve,
                                        const SelectionMode mode,
                                        const Bounds<float> range)
{
  /* Convert totvert to a signed integer, to be able to compare it to the value returned by
   * BKE_fcurve_bezt_binarysearch_index(). */
  BLI_assert(fcurve.totvert < std::numeric_limits<int64_t>::max());
  const int64_t totvert = fcurve.totvert;

  if (!fcurve.bezt || totvert == 0) {
    return;
  }
  if (fcurve.bezt[0].vec[1][0] > range.max || fcurve.bezt[totvert - 1].vec[1][0] < range.min) {
    return;
  }
  bool frame_on_key;
  const int start_index = BKE_fcurve_bezt_binarysearch_index(
      fcurve.bezt, range.min, totvert, &frame_on_key);
  for (int i = start_index; i < totvert; i++) {
    BezTriple &key = fcurve.bezt[i];
    if (key.vec[1][0] > range.max) {
      break;
    }
    switch (mode) {
      case SelectionMode::ADD:
        BEZT_SEL_ALL(&key);
        break;
      case SelectionMode::SUBTRACT:
        BEZT_DESEL_ALL(&key);
        break;
      case SelectionMode::INVERT:
        BEZT_SEL_INVERT(&key);
        break;
    }
  }
}

/**
 * Return the icon of the animated property.
 *
 * The RNA path is resolved against the #ChannelTagType::ANIMATED_ID tag's data.
 */
static int animated_property_icon_from_id_tag(const ChannelTagSet &tags,
                                              const ParsedRNAPathRef rna_path)
{
  const PointerRNA &animated_id_ptr =
      tags.first_by_type(ChannelTagType::ANIMATED_ID)->source_data();

  PointerRNA ptr;
  PropertyRNA *prop;

  if (!RNA_path_resolve_property(&animated_id_ptr, rna_path, &ptr, &prop)) {
    /* Fall back to the icon of the ID itself. */
    return RNA_struct_ui_icon(animated_id_ptr.type);
  }

  return RNA_struct_ui_icon(ptr.type);
}

/* ===== F-Curve Channel ===== */

static KeyframeHandleSummary handle_summary_from_key(const BezTriple &key)
{
  if (key.h1 != key.h2) {
    return KeyframeHandleSummary::UNSPECIFIED;
  }

  switch (key.h1) {
    case HD_FREE:
      return KeyframeHandleSummary::FREE;
    case HD_AUTO:
      return KeyframeHandleSummary::AUTO;
    case HD_VECT:
      return KeyframeHandleSummary::VECTOR;
    case HD_ALIGN:
    case HD_ALIGN_DOUBLESIDE:
      return KeyframeHandleSummary::ALIGNED;
    case HD_AUTO_ANIM:
      return KeyframeHandleSummary::AUTO_CLAMP;
  }
  return KeyframeHandleSummary::UNSPECIFIED;
}

static KeyframeExtremeSummary key_extreme_type(const float key_y,
                                               const float prev_y,
                                               const float next_y)
{
  /* Flat, no extreme. */
  if (key_y == prev_y && key_y == next_y) {
    return KeyframeExtremeSummary::MIXED;
  }

  /* Middle of an incline, no extreme. */
  if ((prev_y < key_y && key_y < next_y) || (prev_y > key_y && key_y > next_y)) {
    return KeyframeExtremeSummary::MIXED;
  }

  /* Detect extremes. One of the neighbors is allowed to be equal to current. */
  if (prev_y < key_y || next_y < key_y) {
    return KeyframeExtremeSummary::MAXIMUM;
  }
  if (prev_y > key_y || next_y > key_y) {
    return KeyframeExtremeSummary::MINIMUM;
  }
  return KeyframeExtremeSummary::MIXED;
}

void FCurveChannel::gather_channel_data()
{
  PRF_scope_with_name("ed::animfilter::FCurveChannel::gather_channel_data",
                      ProfileCategory::Editor);

  BLI_assert(this->data_type_ == DataChannelType::FCURVE);
  const FCurve *fcurve = this->source().data_as<FCurve>();
  if (!fcurve || !fcurve->bezt) {
    /* Sampled FCurves cannot be edited and don't show up in the dopesheet. */
    return;
  }

  this->datapoints_.resize(fcurve->totvert);
  for (int i = 0; i < fcurve->totvert; i++) {
    BezTriple &key = fcurve->bezt[i];
    KeyPoint p(this->fcurve_to_scene_time_.map(key.vec[1][0]));
    p.is_selected = BEZT_ISSEL_ANY(&key);
    p.key_type = BEZKEYTYPE(&key);
    p.handle_type = handle_summary_from_key(key);

    switch (key.ipo) {
      case BEZT_IPO_CONST:
        p.interpolation = InterpolationSummary::CONSTANT;
        break;
      case BEZT_IPO_LIN:
        p.interpolation = InterpolationSummary::LINEAR;
        break;
      case BEZT_IPO_BEZ:
        p.interpolation = InterpolationSummary::BEZIER;
        break;
      default:
        p.interpolation = InterpolationSummary::MIXED;
        break;
    }
    this->datapoints_[i] = p;

    if (i > 0) {
      this->datapoints_[i - 1].has_motion = fcurve->bezt[i - 1].vec[1][1] != key.vec[1][1];
    }
    if (i > 1) {
      this->datapoints_[i - 1].extreme_type = key_extreme_type(
          fcurve->bezt[i - 1].vec[1][1], fcurve->bezt[i - 2].vec[1][1], fcurve->bezt[i].vec[1][1]);
    }
  }
}

void FCurveChannel::gather_channel_settings()
{
  const FCurve *fcurve = this->source().data_as<FCurve>();

  this->channel_settings_.set_state(ChannelSettingKey::VISIBLE_ANIM_EDITOR,
                                    fcurve->flag & FCURVE_VISIBLE);
  this->channel_settings_.set_state(ChannelSettingKey::LOCKED, fcurve->flag & FCURVE_PROTECTED);
  this->channel_settings_.set_state(ChannelSettingKey::EVALUATE, !(fcurve->flag & FCURVE_MUTED));

  if (!fcurve->modifiers.is_empty()) {
    this->channel_settings_.set_state(ChannelSettingKey::MODIFIERS_ENABLED,
                                      !(fcurve->flag & FCURVE_MOD_OFF));
  }
}

void FCurveChannel::set_setting(const ChannelSettingKey setting, const bool value)
{
  this->flags_ |= ANIM_CHANNEL_DIRTY_SETTINGS;
  FCurve *fcurve = this->source().data_as<FCurve>();

  switch (setting) {
    case ChannelSettingKey::VISIBLE_ANIM_EDITOR: {
      flag_update(fcurve->flag, FCURVE_VISIBLE, value);
      break;
    }
    case ChannelSettingKey::LOCKED: {
      flag_update(fcurve->flag, FCURVE_PROTECTED, value);
      break;
    }
    case ChannelSettingKey::EVALUATE: {
      flag_update(fcurve->flag, FCURVE_MUTED, !value);
      break;
    }
    case ChannelSettingKey::MODIFIERS_ENABLED: {
      flag_update(fcurve->flag, FCURVE_MOD_OFF, !value);
      break;
    }
    default:
      break;
  }

  ChannelTag *action_tag = this->tags().first_by_type(ChannelTagType::ACTION);
  if (action_tag) {
    ID *action_id = action_tag->source_data().owner_id;
    /* Action has to be updated for the EVALUATE flag to take effect. */
    DEG_id_tag_update(action_id, ID_RECALC_ANIMATION);
  }
}

void FCurveChannel::change_datapoint_selection(const SelectionMode mode, const Bounds<float> range)
{
  FCurve *fcurve = this->source().data_as<FCurve>();
  change_fcurve_key_selection(*fcurve,
                              mode,
                              {this->fcurve_to_scene_time_.unmap(range.min),
                               this->fcurve_to_scene_time_.unmap(range.max)});
}

StringRefNull FCurveChannel::label() const
{
  const ID *animated_id = this->tags().data_of_first_tag<ID>(ChannelTagType::ANIMATED_ID);
  if (!animated_id) {
    // TODO: getname_anim_fcurve_for_slot() can come to the rescue here.
    return this->label_;
  }

  char local_label[1024];
  if (getname_anim_fcurve(
          local_label, const_cast<ID *>(animated_id), this->source().data_as<FCurve>()))
  {
    this->label_ = local_label;
  }

  return this->label_;
}

int FCurveChannel::animated_property_icon() const
{
  return animated_property_icon_from_id_tag(this->tags(),
                                            this->source().data_as<FCurve>()->rna_path_parsed());
}

std::optional<ParsedSourcePath> FCurveChannel::sorting_rna_path() const
{
  FCurve *fcurve = this->source().data_as<FCurve>();
  ParsedSourcePath rna_path = fcurve->rna_path_parsed();
  rna_path.append_lookup(fcurve->array_index);
  return rna_path;
}

/* ===== Driver Channel ===== */

DriverChannel::DriverChannel(const PointerRNA &driver_fcurve_ptr,
                             const ParsedSourcePath source_rna_path)
    : DataChannel(driver_fcurve_ptr.data_as<FCurve>()->rna_path(),
                  DataChannelType::DRIVER,
                  source_rna_path)
{
  /* The path doesn't generate? */
  // assert_same_rna_path(*source_rna_path_, driver_fcurve_ptr);
  this->source_set(driver_fcurve_ptr);
}

StringRefNull DriverChannel::label() const
{
  const ID *animated_id = this->tags().data_of_first_tag<ID>(ChannelTagType::ANIMATED_ID);
  if (!animated_id) {
    return this->label_;
  }

  char local_label[1024];
  if (getname_anim_fcurve(
          local_label, const_cast<ID *>(animated_id), this->source().data_as<FCurve>()))
  {
    this->label_ = local_label;
  }

  return this->label_;
}

int DriverChannel::animated_property_icon() const
{
  return animated_property_icon_from_id_tag(this->tags(),
                                            this->source().data_as<FCurve>()->rna_path_parsed());
}

void DriverChannel::set_setting(const ChannelSettingKey setting, const bool value)
{
  this->flags_ |= ANIM_CHANNEL_DIRTY_SETTINGS;
  FCurve *fcurve = this->source().data_as<FCurve>();
  switch (setting) {
    case ChannelSettingKey::VISIBLE_ANIM_EDITOR: {
      flag_update(fcurve->flag, FCURVE_VISIBLE, value);
      break;
    }
    case ChannelSettingKey::LOCKED: {
      flag_update(fcurve->flag, FCURVE_PROTECTED, value);
      break;
    }
    case ChannelSettingKey::EVALUATE: {
      flag_update(fcurve->flag, FCURVE_MUTED, !value);
      break;
    }
    case ChannelSettingKey::MODIFIERS_ENABLED: {
      flag_update(fcurve->flag, FCURVE_MOD_OFF, !value);
      break;
    }
    default:
      break;
  }
}

void DriverChannel::change_datapoint_selection(const SelectionMode mode, const Bounds<float> range)
{
  FCurve *fcurve = this->source().data_as<FCurve>();
  change_fcurve_key_selection(*fcurve, mode, range);
}

void DriverChannel::gather_channel_data()
{
  /* Drivers don't show up in the dope sheet so there should be no need to gather key data. */
  BLI_assert_unreachable();
}

void DriverChannel::gather_channel_settings()
{
  const FCurve *fcurve = this->source().data_as<FCurve>();

  this->channel_settings_.set_state(ChannelSettingKey::VISIBLE_ANIM_EDITOR,
                                    fcurve->flag & FCURVE_VISIBLE);
  this->channel_settings_.set_state(ChannelSettingKey::LOCKED, fcurve->flag & FCURVE_PROTECTED);
  this->channel_settings_.set_state(ChannelSettingKey::EVALUATE, !(fcurve->flag & FCURVE_MUTED));

  if (!fcurve->modifiers.is_empty()) {
    this->channel_settings_.set_state(ChannelSettingKey::MODIFIERS_ENABLED,
                                      !(fcurve->flag & FCURVE_MOD_OFF));
  }
}

/* ===== GreasePencil Channel ===== */

GreasePencilChannel::GreasePencilChannel(const PointerRNA &gp_layer_ptr,
                                         const ParsedSourcePath source_rna_path,
                                         const int sorting_priority)
    : DataChannel(gp_layer_ptr.data_as<GreasePencilLayer>()->wrap().name(),
                  DataChannelType::GREASE_PENCIL,
                  source_rna_path)
{
  this->source_set(gp_layer_ptr);
  this->sorting_priority_ = sorting_priority;
}

void GreasePencilChannel::gather_channel_data()
{
  PRF_scope_with_name("ed::animfilter::GreasePencilChannel::gather_channel_data",
                      ProfileCategory::Editor);

  BLI_assert(this->data_type_ == DataChannelType::GREASE_PENCIL);

  GreasePencilLayer *gp_layer = this->source().data_as<GreasePencilLayer>();

  bke::greasepencil::Layer &layer = gp_layer->wrap();
  this->datapoints_.resize(layer.frames().size());
  int frame_index = 0;
  int prev_drawing_index = -1;
  for (const int frame : layer.sorted_keys()) {
    GreasePencilFrame *gp_frame = layer.frame_at(frame);
    if (!gp_frame) {
      /* For every key in `sorted_keys` there should be a drawing. If this doesn't hold we have to
       * tweak the `datapoints_` size after the loop. */
      BLI_assert_unreachable();
      continue;
    }
    KeyPoint &p = this->datapoints_[frame_index];
    p.frame = frame;
    p.is_selected = gp_frame->is_selected();
    /* Grease Pencil data has no useful interpolation information. */
    p.interpolation = InterpolationSummary::MIXED;
    if (frame_index > 0) {
      this->datapoints_[frame_index - 1].has_motion = gp_frame->drawing_index !=
                                                      prev_drawing_index;
    }
    prev_drawing_index = gp_frame->drawing_index;
    frame_index++;
  }
}

void GreasePencilChannel::gather_channel_settings()
{
  GreasePencilLayer *gp_layer = this->source().data_as<GreasePencilLayer>();
  bke::greasepencil::Layer &layer = gp_layer->wrap();
  /* Checking the flag explicitly since we need to separate the self visibility from the hierarchy
   * visibility. */
  bke::greasepencil::TreeNode &tree_node = layer.as_node();
  this->channel_settings_.set_state(ChannelSettingKey::VISIBLE_V3D,
                                    !(tree_node.flag & GP_LAYER_TREE_NODE_HIDE));
  if (tree_node.parent_group()) {
    this->channel_settings_.set_enabled(ChannelSettingKey::VISIBLE_V3D,
                                        tree_node.parent_group()->is_visible());
  }

  this->channel_settings_.set_state(ChannelSettingKey::LOCKED, layer.is_locked());
}

void GreasePencilChannel::set_setting(const ChannelSettingKey setting, const bool value)
{
  this->flags_ |= ANIM_CHANNEL_DIRTY_SETTINGS;
  GreasePencilLayer *gp_layer = this->source().data_as<GreasePencilLayer>();
  bke::greasepencil::Layer &layer = gp_layer->wrap();
  switch (setting) {
    case ChannelSettingKey::VISIBLE_V3D:
      layer.set_visible(value);
      break;
    case ChannelSettingKey::LOCKED:
      layer.set_locked(value);
      break;
    default:
      break;
  }
}

void GreasePencilChannel::change_datapoint_selection(const SelectionMode mode,
                                                     const Bounds<float> range)
{
  GreasePencilLayer *gp_layer = this->source().data_as<GreasePencilLayer>();
  bke::greasepencil::Layer &layer = gp_layer->wrap();
  /* not using ed::greasepencil::select_frames_range because that uses inclusive/exclusive. for its
   * selection range. */
  for (const int frame : layer.sorted_keys()) {
    if (frame < range.min) {
      continue;
    }
    if (frame > range.max) {
      break;
    }
    GreasePencilFrame *gp_frame = layer.frame_at(frame);
    if (!gp_frame) {
      BLI_assert_unreachable();
      continue;
    }
    switch (mode) {
      case SelectionMode::ADD:
        gp_frame->flag |= GP_FRAME_SELECTED;
        break;

      case SelectionMode::SUBTRACT:
        gp_frame->flag &= ~GP_FRAME_SELECTED;
        break;

      case SelectionMode::INVERT:
        gp_frame->flag ^= GP_FRAME_SELECTED;
        break;
    }
    layer.tag_frames_map_changed();
  }
}

/* ===== ChannelTagStack ======= */

void ChannelTagStack::push(const ChannelTag &tag)
{
  tags_.append(tag);
}

void ChannelTagStack::pop()
{
  tags_.pop_last();
};

bool ChannelTagStack::is_empty() const
{
  return tags_.is_empty();
}
/** \return the number of tags in the set. */
int64_t ChannelTagStack::size() const
{
  return tags_.size();
}

const ChannelTag *ChannelTagStack::find_type(const ChannelTagType t) const
{
  for (const ChannelTag &tag : this->tags_) {
    if (tag.tag_type() == t) {
      return &tag;
    }
  }
  return nullptr;
}

Span<ChannelTag> ChannelTagStack::snapshot() const
{
  return tags_.as_span();
}

/* ===== ChannelTagSet ======= */

void ChannelTagSet::set(const Span<ChannelTag> tags)
{
  this->tags_ = tags;
}

void ChannelTagSet::update_intersect(const ChannelTagSet &other)
{
  /* Remove all tags that 'other' doesn't have. */
  for (int i = tags_.size() - 1; i >= 0; i--) {
    if (other.tags_.contains(tags_[i])) {
      continue;
    }
    tags_.remove(i);
  }
}

Span<ChannelTag> ChannelTagSet::all() const
{
  return this->tags_;
}

bool ChannelTagSet::is_empty() const
{
  return this->tags_.is_empty();
}

const ChannelTagSet &ChannelTagSet::const_this() const
{
  return *this;
}

const ChannelTag *ChannelTagSet::first_by_type(const ChannelTagType tag_type) const
{
  /* TODO store in map so we don't have to search here. !! Measure performance before doing so.*/
  for (const ChannelTag &tag : this->tags_) {
    if (tag.tag_type() == tag_type) {
      return &tag;
    }
  }
  return nullptr;
}

ChannelTag *ChannelTagSet::first_by_type(const ChannelTagType tag_type)
{
  /* Defer to the const version, then cast the constness away. */
  return const_cast<ChannelTag *>(const_this().first_by_type(tag_type));
}

const ChannelTag *ChannelTagSet::nth_by_type(const ChannelTagType tag_type, const int n) const
{
  int counter = 0;
  for (const ChannelTag &tag : this->tags_) {
    if (tag.tag_type() == tag_type) {
      if (counter == n) {
        return &tag;
      }
      counter++;
    }
  }
  return nullptr;
}

bool ChannelTagSet::has_another_of_type(const ChannelTag *tag) const
{
  const int next_index = std::distance(tags_.begin(), tag) + 1;
  if (next_index >= tags_.size()) {
    return false;
  }
  /* TODO this assumes that tags are ordered by type which is currently not enforced. See also
   * `ChannelTagSet::by_type`. */
  const ChannelTag &next_tag = tags_[next_index];
  return tag->tag_type() == next_tag.tag_type();
}

Span<const ChannelTag> ChannelTagSet::by_type(const ChannelTagType tag_type) const
{
  /* Find the first tag of the given type. */
  int found_tag_index = -1;
  const ChannelTag *found_tag = nullptr;

  for (const int tag_index : this->tags_.index_range()) {
    found_tag = &this->tags_[tag_index];
    if (found_tag->tag_type() != tag_type) {
      continue;
    }
    found_tag_index = tag_index;
    break;
  }

  if (found_tag_index < 0) {
    BLI_assert(!found_tag);
    /* No tag of this type found. */
    return {};
  }
  BLI_assert(found_tag);

  /* Find the last tag of the given type. */
  for (int tag_index = found_tag_index + 1; tag_index < this->tags_.size(); tag_index++) {
    const ChannelTag &tag = this->tags_[tag_index];
    if (tag.tag_type() != tag_type) {
      /* Found a subsequent tag of another type, we've exhausted the tags of this type. */
      return Span<const ChannelTag>(found_tag, tag_index - found_tag_index + 1);
    }
  }

  /* TODO: This assumes that the tags are sorted by type. This happens to be the case right now due
   * to how collecing channels works but should be enforced later. Alternatively we could rewrite
   * code to maintain insertion order here but not assume tag order. */
  return Span<const ChannelTag>(found_tag, this->tags_.size() - found_tag_index);
}

Span<ChannelTag> ChannelTagSet::by_type(const ChannelTagType tag_type)
{
  /* Defer to the const version, then cast the constness away. */
  Span<const ChannelTag> found = const_this().by_type(tag_type);
  return Span<ChannelTag>(const_cast<ChannelTag *>(found.data()), found.size());
}

void insert_key_on_data_channel(ed::animfilter::DataChannel &data_channel,
                                Main &bmain,
                                const AnimationEvalContext anim_eval_context,
                                const Scene &scene)
{
  using namespace ed::animfilter;

  BLI_assert(data_channel.is_source_editable());

  const ToolSettings *ts = scene.toolsettings;
  /* We only use the cycle aware flag here because this is only used when directly inserting to a
   * single FCurve in which case INSERTKEY_MATRIX and INSERTKEY_NEEDED are not useful.*/
  const eInsertKeyFlags flag = animrig::get_keyframing_flags(&scene) & INSERTKEY_CYCLE_AWARE;

  auto insert_fcurve_key = [ts, flag](FCurve &fcu, const float fcurve_frame) {
    const float curval = evaluate_fcurve(&fcu, fcurve_frame);
    animrig::KeyframeSettings settings = animrig::get_keyframe_settings(/*from_userprefs=*/true);
    settings.keyframe_type = eBezTriple_KeyframeType(ts->keyframe_type);
    insert_vert_fcurve(&fcu, {fcurve_frame, curval}, settings, flag);
  };

  const bool grease_pencil_hold_previous = ((ts->gpencil_flags & GP_TOOL_FLAG_RETAIN_LAST) != 0);
  const float scene_frame = BKE_scene_frame_get(&scene);

  switch (data_channel.data_type()) {
    case DataChannelType::DRIVER: {
      FCurve *fcu = data_channel.source().data_as<FCurve>();
      insert_fcurve_key(*fcu, scene_frame);
      break;
    }

    case DataChannelType::FCURVE: {
      FCurveChannel &fcurve_channel = static_cast<FCurveChannel &>(data_channel);
      FCurve *fcu = data_channel.source().data_as<FCurve>();
      ID *id = data_channel.tags().data_of_first_tag<ID>(ChannelTagType::ANIMATED_ID);
      /* If an ID exists in the tags, go through the full key insertion codepath so unkeyed
       * changes on the data are recorded into keys, instead of just keying the current F-Curve
       * value. */
      if (id) {
        const std::optional<StringRefNull> channel_group = fcu->grp ?
                                                               std::optional(fcu->grp->name) :
                                                               std::nullopt;
        PointerRNA id_rna_pointer = RNA_id_pointer_create(id);
        bAction *action = data_channel.tags().data_of_first_tag<bAction>(ChannelTagType::ACTION);
        if (action) {
          /* Once layered actions are added, `animrig::insert_keyframes` is the wrong function to
           * call. The main key insertion function has to decide where keys go, which could put
           * them into a different channel than the one currently selected. What we need here is
           * to answer the question of "What value should the key have for the channel given the
           * layer stack" and insert that. */
          animrig::assert_baklava_phase_1_invariants(action->wrap());
        }
        animrig::insert_keyframes(&bmain,
                                  &id_rna_pointer,
                                  channel_group,
                                  {{fcu->rna_path(), {}, fcu->array_index}},
                                  std::nullopt,
                                  anim_eval_context,
                                  eBezTriple_KeyframeType(ts->keyframe_type),
                                  flag);
      }
      else {
        const TimeMapping fcurve_to_scene_time = fcurve_channel.get_time_mapping();
        const float fcurve_frame = fcurve_to_scene_time.unmap(scene_frame);
        insert_fcurve_key(*fcu, fcurve_frame);
      }
      break;
    }

    case DataChannelType::GREASE_PENCIL: {
      using namespace blender::bke::greasepencil;
      ID *owner_id = data_channel.source().owner_id;
      GreasePencil *grease_pencil = id_cast<GreasePencil *>(owner_id);
      Layer &layer = data_channel.source().data_as<GreasePencilLayer>()->wrap();
      bool changed = false;
      if (grease_pencil_hold_previous) {
        const std::optional<int> active_frame_number = layer.start_frame_at(scene_frame);
        if (active_frame_number) {
          /* Duplicate the active frame. */
          changed = grease_pencil->insert_duplicate_frame(
              layer, *active_frame_number, scene_frame, /*do_instance=*/false);
        }
        else {
          /* There is no active frame to hold to, or it's an end frame. Therefore just insert a
           * blank frame. */
          changed |= grease_pencil->insert_frame(layer, scene_frame) != nullptr;
        }
      }
      else {
        /* Insert a blank frame. */
        changed |= grease_pencil->insert_frame(layer, scene_frame) != nullptr;
      }

      if (changed) {
        DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
      }
      break;
    }

    case DataChannelType::SENTINEL:
      /* Don't do anything for Sentinel channels. They don't represent animation data. */
      break;
  }
}

}  // namespace blender::ed::animfilter
