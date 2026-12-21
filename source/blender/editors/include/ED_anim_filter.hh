/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup editors
 */
#pragma once

#include <iostream>
#include <limits>
#include <optional>
#include <type_traits>
#include <variant>

#include "BLI_bounds.hh"
#include "BLI_function_ref.hh"
#include "BLI_linear_allocator.hh"
#include "BLI_map.hh"
#include "BLI_set.hh"
#include "BLI_unique_hash.hh"
#include "BLI_vector.hh"

#include "BKE_global.hh"

#include "DNA_ID_enums.h"
#include "DNA_action_types.h"

#include "RNA_path.hh"
#include "RNA_types.hh"

#include "ED_anim_api.hh"

namespace blender {

struct bContext;
struct FCurve;
struct GreasePencil;
struct GreasePencilLayer;
struct IDNameLib_Map;
struct Panel;

namespace ui {
class AbstractTreeView;
}

namespace ed::animfilter {

class AnimationChannel;
struct AnimationChannelUIState;

enum class ChannelTagType {
  FCURVE_GROUP,
  ACTION_STRIP,
  ACTION_LAYER,
  ACTION_SLOT,
  ACTION,
  BONE,
  /**
   * The ID animated by the channel that has this tag.
   *
   * For F-Curve and Driver channels, this is the ID that they animate. For Grease Pencil channels
   * this also applies; by the nature of GP it is the GP datablock itself.
   */
  ANIMATED_ID,
  /* An individual shape key (`KeyBlock`). */
  SHAPE_KEY,
  GREASEPENCIL_GROUP,
  /* Tags that are not used for building the channel hierarchy, but rather to pass more metadata to
     animation channels. */
  ACTION_CHANNELBAG,
};

using ParsedSourcePath = blender::ParsedRNAPath<6>;

class ChannelTag {
  ChannelTagType tag_type_;
  std::string label_;
  PointerRNA source_data_;

  /* RNA path to the source data, relative to the source's owner_id. If the source is an ID the
   * path is an empty ParsedSourcePath. This is to distinguish "unknown" from "empty". */
  std::optional<ParsedSourcePath> source_rna_path_;

  /* See AnimationChannel::sorting_priority_. */
  int priority_;

 public:
  ChannelTag(ChannelTagType type,
             StringRef label,
             const PointerRNA &source_data,
             std::optional<ParsedSourcePath> source_rna_path,
             int sort_priority_ = 0 /*AnimationChannel::DEFAULT_SORTING*/);

  bool operator==(const ChannelTag &other) const
  {
    return other.tag_type_ == this->tag_type_ &&
           other.source_data_.type == this->source_data_.type &&
           other.source_data_.owner_id == this->source_data_.owner_id &&
           other.source_data_.data == this->source_data_.data && other.label_ == this->label_;
  }
  bool operator!=(const ChannelTag &other) const
  {
    return !(*this == other);
  }

  /* This operator has to be consistent with the above operator==, to ensure that the sorting by
   * tags, and the equality comparison of tags in the channel grouping code, are consistent with
   * each other. */
  bool operator<(const ChannelTag &other) const
  {
    if (tag_type_ != other.tag_type_) {
      return tag_type_ < other.tag_type_;
    }
    if (label_ != other.label_) {
      return label_ < other.label_;
    }
    /* Order the RNA pointer. This is a bit arbitrary, as those are all pointers. The most
     * important part is that it gives a total ordering where unequal (according to operator==)
     * values are ordered consistently.*/
    return std::tie(source_data_.type, source_data_.owner_id, source_data_.data) <
           std::tie(other.source_data_.type, other.source_data_.owner_id, other.source_data_.data);
  }
  ChannelTagType tag_type() const
  {
    return this->tag_type_;
  }
  StringRefNull label() const
  {
    return this->label_;
  }
  const PointerRNA &source_data() const
  {
    return this->source_data_;
  }
  std::optional<ParsedRNAPathRef> source_rna_path() const
  {
    return this->source_rna_path_;
  }
  int sort_priority() const
  {
    return this->priority_;
  }
  int set_sort_priority(int priority)
  {
    return this->priority_ = priority;
  }

  uint64_t hash() const
  {
    return get_default_hash(this->tag_type_,
                            this->label_,
                            this->source_data_.type,
                            this->source_data_.owner_id,
                            this->source_data_.data);
  }
};

class ChannelTagStack final {
  Vector<ChannelTag> tags_;

 public:
  void push(const ChannelTag &tag);
  void pop();
  bool is_empty() const;
  /** \return the number of tags in the set. */
  int64_t size() const;

  const ChannelTag *find_type(const ChannelTagType t) const;
  Span<ChannelTag> snapshot() const;
};

/* See eBezTriple_Interpolation. */
enum class InterpolationSummary : uint8_t {
  NONE,
  MIXED,
  LINEAR,
  CONSTANT,
  BEZIER,
};

enum class KeyframeHandleSummary : uint8_t {
  /* Used when the data does not support handles or the KeyPoint is a mix of various
   * handle types. For legacy reasons this has to stay in the order it is in. `KeyList` assumes
   * this to be sorted for draw priority. */
  UNSPECIFIED,
  AUTO_CLAMP,
  AUTO,
  VECTOR,
  ALIGNED,
  FREE,
};

/* See eKeyframeExtremeDrawOpts. Note that we use fewer values here. The old enum has many values
 * that are not actually used anymore. */
enum class KeyframeExtremeSummary : uint8_t {
  MIXED,
  MAXIMUM,
  MINIMUM,
};

/* A point in time with various properties. */
struct KeyPoint {
  float frame = std::numeric_limits<float>::infinity();
  bool is_selected = false;
  /* Records if there is motion to the *next* KeyPoint. */
  bool has_motion = false;
  InterpolationSummary interpolation = InterpolationSummary::NONE;
  eBezTriple_KeyframeType key_type = BEZT_KEYTYPE_KEYFRAME;
  /* Not using eBezTriple_Handle because that has no "None" case. */
  KeyframeHandleSummary handle_type = KeyframeHandleSummary::UNSPECIFIED;
  KeyframeExtremeSummary extreme_type = KeyframeExtremeSummary::MIXED;

  /** Construct default KeyPoint at infinity. */
  constexpr KeyPoint() = default;
  /** Construct a KeyPoint at a specific frame. */
  explicit constexpr KeyPoint(const float frame) : frame(frame) {}

  uint64_t hash() const
  {
    return get_default_hash(frame);
  }

  bool operator<(const KeyPoint &other) const
  {
    return this->frame < other.frame;
  }

  bool operator==(const KeyPoint &other) const
  {
    /* Equality is given if the keys are on the same frame. */
    return this->frame == other.frame;
  }

  /**
   * Combine the values of the given point with the values of this point. The points don't need to
   * be on the same frame. In case `other` has a lower frame, that frame value is copied.
   */
  void merge(const KeyPoint &other);
};

/* Key into the `states_` array of ChannelSettings. The order here controls the drawing order left
 * to right in the UI. */
enum class ChannelSettingKey : uint8_t {
  /* For FCurves, controls if modifiers are on. Only used if modifiers actually exist. */
  MODIFIERS_ENABLED,
  /* Controls visibility of a channel in animation editors. */
  VISIBLE_ANIM_EDITOR,
  /* Controls visibility in the 3D viewport. That has to be a different setting from
     `VISIBLE_ANIM_EDITOR` to control the drawing of this setting more granularly. We need it in
     the Dope Sheet but not in the Graph Editor. */
  VISIBLE_V3D,
  /* Locks a channel against user edits. */
  LOCKED,
  /* Controls if a channel is evaluated. See FCURVE_MUTED. */
  EVALUATE,
  /* Keep last. */
  _MAX,
};
ENUM_OPERATORS(ChannelSettingKey);

enum class ChannelSettingValue : uint8_t {
  OFF,
  ON,
  MIXED,
  UNDEFINED,
};

struct ChannelSettingState {
  ChannelSettingValue value = ChannelSettingValue::UNDEFINED;
  /* Set to false if the setting has no effect. */
  bool enabled = true;

  bool is_defined() const
  {
    return value != ChannelSettingValue::UNDEFINED;
  }
  void merge(const ChannelSettingState &other);
};

class ChannelSettings {
  ChannelSettingState states_[size_t(ChannelSettingKey::_MAX)];

 public:
  ChannelSettings() = default;

  void merge(const ChannelSettings &other);
  ChannelSettingState get_state(ChannelSettingKey key) const;
  void set_state(ChannelSettingKey key, bool value);
  /**
   * See `ChannelSettingState::enabled`.
   */
  void set_enabled(ChannelSettingKey key, bool value);
};

class ChannelTagSet {
 private:
  Vector<ChannelTag> tags_;

 public:
  ChannelTagSet() = default;
  ChannelTagSet(const ChannelTagSet &) = default;
  ChannelTagSet(ChannelTagSet &&) noexcept = default;
  ChannelTagSet &operator=(const ChannelTagSet &) = default;
  ChannelTagSet &operator=(ChannelTagSet &&) = default;

  void set(const Span<ChannelTag> tags);
  void update_intersect(const ChannelTagSet &other);

  Span<ChannelTag> all() const;
  bool is_empty() const;

  const ChannelTag *first_by_type(ChannelTagType tag_type) const;
  ChannelTag *first_by_type(ChannelTagType tag_type);
  const ChannelTag *nth_by_type(ChannelTagType tag_type, int n) const;
  /* Returns true if there is another tag in this set after the given tag of the same type. */
  bool has_another_of_type(const ChannelTag *tag) const;
  Span<const ChannelTag> by_type(ChannelTagType tag_type) const;
  /* Returns all `ChannelTag`s of the given type. */
  Span<ChannelTag> by_type(ChannelTagType tag_type);

  /**
   * Convenience function for first_by_type(tag_type)->source_data().
   *
   * \returns nullptr if the tag does not exist or doesn't have data (although the latter is a
   * bug, because the caller expected this tag to have data).
   */
  PointerRNA source_of_first_tag(const ChannelTagType tag_type) const
  {
    const ChannelTag *tag = this->first_by_type(tag_type);
    if (!tag) {
      return {};
    }
    BLI_assert(tag->source_data().has_data());
    return tag->source_data();
  }

  /**
   * Convenience function for source_of_first_tag(tag_type).data_as<T>().
   *
   * \returns nullptr if the tag does not exist or doesn't have data (although the latter is a
   * bug, because the caller expected this tag to have data).
   */
  template<typename T> T *data_of_first_tag(const ChannelTagType tag_type) const
  {
    return this->source_of_first_tag(tag_type).data_as<T>();
  }

 private:
  const ChannelTagSet &const_this() const;
};

/**
 * Identifier for an AnimationChannel.
 *
 * Data is copied into the identifier, because these identifiers are designed to out-live the
 * channels they identify. This copying should be fast, as it just consists of some numbers and a
 * bunch of UString instances.
 *
 * Note that these are not perfect identifiers, in that they cannot always distinguish between
 * repeats of the same data. The owner_id of the parent channel is included in the identifier, as a
 * discriminator for these kind of duplications. This helps to distinguish between the same Action
 * nested under each data-block it animates. However, if those data-block share the same action
 * slot, and thus show the same F-Curves, these will all get the same identifier. This is a
 * limitation that would be great to solve one day.
 */
class ChannelIdentifier {
 public:
  /**
   * Owner ID of the channel source. It would be tempting to use an ID* here directly. However,
   * such pointers _must_ be remappable, for example to set to nullptr when the ID is deleted. This
   * means that any struct using an ID* is inherently mutable, but this struct is meant to serve as
   * a mapping key and thus MUST be immutable.
   */
  unsigned int owner_session_uid = 0;
  /** Path from the ID to the channel source data. */
  ParsedSourcePath source_rna_path = {};

  /**
   * Owner ID of this channel's parent channel (so the summary channel directly above it).
   *
   * This is used as a weak measure to be able to distinguish a repeat of the same channel, for
   * example an Action nested underneath each Object it identifies. Ideally the entire chain would
   * be encoded here, but that would make channel identifiers more complex, and comparisons more
   * costly. Also blend file reading/writing will be more complex, as each session_uid would have
   * to be translated to an ID* for storage (and back when reading).
   *
   * It is assumed that these nestings are under different IDs, which is why the parent's
   * source_rna_path is not included here.
   */
  unsigned int parent_session_uid = 0;

  bool operator==(const ChannelIdentifier &other) const;
  uint64_t hash() const;

  /** Stream operator for debug prints, which needs a bmain for looking up the session UID. */
  void stream_to(std::ostream &stream, Main *bmain) const;
  /** Stream operator for debug prints, which needs an idmap for looking up the session UID. */
  void stream_to(std::ostream &stream, IDNameLib_Map *idmap) const;
};

/**
 * Runtime data containing animation channel UI state.
 * Used by any editor showing animation channels.
 *
 * Fields that need persisting to the blend file need to be mirrored in #SpaceChannelDNAState
 * in source/blender/makesdna/DNA_action_types.h.
 */
struct AnimationChannelUIState {
  /** Whether the channel should be collapsed or not.
   *
   * Uses 'is_collapsed' (and not 'is_expanded') following AbstractTreeViewItem.
   */
  bool is_collapsed = false;

  /**
   * A 'timestamp' that's set from #SpaceAction_Runtime::last_used, used to detect the
   * least-recently-used ones for culling the remembered states.
   */
  int32_t last_used = 0;
};

enum class SelectionMode {
  ADD = 0,
  SUBTRACT = 1,
  INVERT = 2,
  /* There is no REPLACE mode since that is a 2 step procedure of SUBTRACT on all and then ADD the
     relevant keys. This is also not particularly useful to do on a per channel basis. */
};

/* Abstracts data access to a struct type. This avoids checking the RNA type in various
 * functions. To add a new channel type, implement a class inheriting `AbstractChannelAPI` and add
 * a new return path in `create_channel_api`. */
class AbstractChannelAPI {
 public:
  virtual ~AbstractChannelAPI() = default;
  /**
   * Set the selection state of the data represented by this channel.
   *
   * \param is_selected: the selection state itself.
   * \param do_select_secondary: write the selection state to the 'secondary data' represented by
   * this channel. For example, an ActionGroup (aka FCurve-group) itself can be selected, and when
   * it represents the animation data for a pose bone, that pose bone is the 'secondary data'.
   */
  virtual void set_selected(const bContext &C, bool is_selected, bool do_sync_to_secondary) = 0;
  virtual bool is_selected() const = 0;

  /**
   * Set the 'active' state of the channel. This can only enable 'active', not disable it.
   * It is up to the implementation to ensure (if necessary) that only one thing is marked 'active'
   * and the other ones are not.
   *
   * This is not a pure-virtual function, but rather a no-op on this class. This means that
   * subclasses can opt in on this feature.
   */
  virtual void set_active(const bContext &C, bool do_sync_to_secondary);
};

/**
 * Allocates a channel api for the given type.
 * Memory has to be handled by the caller.
 */
std::unique_ptr<AbstractChannelAPI> create_channel_api(const AnimationChannel &channel);

class AnimationChannel {
 public:
  /**
   * Sentinel value for #sorting_priority_, indicating that this channel should not be sorted.
   *
   * This intentionally has the lowest possible value, so that all sortable channels are sorted
   * above unsortable channels.
   */
  constexpr static int NO_SORTING = std::numeric_limits<int>::lowest();
  constexpr static int DEFAULT_SORTING = 0;
  constexpr static ID_Type IDTYPE_UNKNOWN = ID_Type(0);

 protected:
  AnimationChannelType type_ = AnimationChannelType::UNKNOWN;
  AnimationChannelFlags flags_ = ANIM_CHANNEL_DIRTY_DATA | ANIM_CHANNEL_DIRTY_SETTINGS;
  /* Mutable so that a call to label() can store its result. Labels should NOT be used as
   * identifier/key for AnimationChannel instances. */
  mutable std::string label_;

  /* The RNA path that identifies the source of this channel, relative to source_.owner_id. */
  std::optional<ParsedSourcePath> source_rna_path_;

  Vector<KeyPoint> datapoints_;
  ChannelSettings channel_settings_;
  /* Higher numbers will be sorted before lower numbers. In case the values are equal a fallback is
   * used. A special value #NO_SORTING indicates that the channel should not be sorted relative to
   * other NO_SORTING channels. */
  int sorting_priority_ = DEFAULT_SORTING;

  /**
   * The tags of a DataChannel are defined by its source.
   * The tags of a SummaryChannel are the intersection of its child channels.
   */
  ChannelTagSet tags_;

 private:
  /* The source of this channel. */
  PointerRNA source_;
  mutable ID_Type source_id_type_ = IDTYPE_UNKNOWN;

  /* Provides a function interface for the `source_` data. It is created on the fly when necessary,
   * as it may depend on this channel's children (see #SummaryChannel::first_tag_of_child). */
  mutable std::unique_ptr<AbstractChannelAPI> channel_api_;

  /**
   * For channels that have a parent channel, this is set to that channel's source_.owner_id.
   *
   * This is used to construct the ChannelIdentifier for this channel.
   */
  unsigned int parent_session_uid_ = 0; /* MAIN_ID_SESSION_UID_UNSET */

  /* Cached identifier to avoid regenerating the same one over and over again. */
  mutable std::optional<ChannelIdentifier> identifier_;

 public:
  AnimationChannel(AnimationChannelType type, StringRef label);
  AnimationChannel(const AnimationChannel &other);
  AnimationChannel(AnimationChannel &&other);
  virtual ~AnimationChannel() = default;

  /* Remove assignment operators. If we need them, they need to be implemented properly. Since
   * they're easy to get out of sync when new fields are added, and we don't need them now, they
   * are deleted as a safety net. */
  AnimationChannel &operator=(const AnimationChannel &) = delete;
  AnimationChannel &operator=(AnimationChannel &&) = delete;

  virtual uint64_t hash() const;

  const ChannelIdentifier &identifier() const;

  void parent_identifier_set(const ChannelIdentifier &ident)
  {
    this->parent_session_uid_ = ident.owner_session_uid;
  }

  AnimationChannelType type() const
  {
    return this->type_;
  }
  virtual StringRefNull label() const
  {
    return this->label_;
  }

  PointerRNA source() const
  {
    return this->source_;
  }
  PointerRNA *source_ptr()
  {
    return &this->source_;
  }
  bool source_is_id() const;
  ID_Type source_id_type() const;
  bool source_is_type(const StructRNA *rna_type) const;
  bool is_source_editable() const;

  /**
   * Return the icon for the channel's animated property.
   *
   * This is made for #FCurveChannel and #DriverChannel to provide an icon, but is not specific to
   * those classes. The function is named "animated property icon" to clearly distinguish it from
   * "source type icon".
   *
   * \return 0 if no icon could be found, or this function was not implemented.
   */
  virtual int animated_property_icon() const
  {
    return 0;
  }

  AnimationChannelFlags &flags()
  {
    return this->flags_;
  }
  /** This channels datapoints. The frame is always in scene time. */
  Span<KeyPoint> datapoints();
  const ChannelSettings &channel_settings();

  int sorting_priority() const
  {
    return this->sorting_priority_;
  }

  const ChannelTagSet &tags() const
  {
    return this->tags_;
  }
  ChannelTagSet &tags()
  {
    return this->tags_;
  }

  std::optional<ParsedRNAPathRef> source_rna_path() const
  {
    return this->source_rna_path_;
  }

  /**
   * Returns the RNA path used to sort this channel
   *
   * By default the sorting is done based on the source RNA path, but some types sort by an aspect
   * of their data (like #FCurveChannel using the F-Curve's data path, not its source path). */
  virtual std::optional<ParsedSourcePath> sorting_rna_path() const
  {
    return this->source_rna_path_;
  }

  bool is_selected() const
  {
    if (!this->channel_api_) {
      this->channel_api_ = create_channel_api(*this);
    }
    return this->channel_api_->is_selected();
  };

  /**
   * Returns true if the given setting is ON. If the setting is OFF, MIXED or UNDEFINED, returns
   * false.
   *
   * \note that this cannot be const because it may have to do a lookup of child channel settings
   * which caches the result.
   */
  bool is_setting_on(ChannelSettingKey setting);

  /**
   * Selects the channel itself (in contrast to selecting its datapoints).
   *
   * If selection syncing is used (do_sync_to_secondary is on) this can also select the secondary
   * data (if that is selectable). For example, an ActionGroup channel can have a Pose Bone as
   * secondary data.
   */
  void set_selected(const bContext &C, const bool is_selected, const bool do_sync_to_secondary)
  {
    if (!this->channel_api_) {
      this->channel_api_ = create_channel_api(*this);
    }
    this->channel_api_->set_selected(C, is_selected, do_sync_to_secondary);
  };

  /**
   * Enables that setting on the underlying data. For unsupported keys this can be a no-op.
   */
  virtual void set_setting(ChannelSettingKey setting, bool value) = 0;

  /**
   * Change the selection of datapoints in the given range.
   * Range is inclusive/inclusive.
   */
  virtual void change_datapoint_selection(SelectionMode mode,
                                          Bounds<float> range = {-INFINITY, INFINITY}) = 0;

  /**
   * Return the closest datapoint or a nullptr if no datapoint is in the given
   * range.
   */
  const KeyPoint *closest_datapoint(float frame, Bounds<float> range = {-INFINITY, INFINITY});

 protected:
  /**
   * Collects all datapoints across time to build up the `datapoints_` vector.
   */
  virtual void gather_channel_data() = 0;
  /**
   * Populates the `channel_settings_` with the settings from the underlying source data.
   */
  virtual void gather_channel_settings() = 0;

  /* Set source_ and source_id_type_ from this RNA pointer. */
  void source_set(const PointerRNA &source_ptr);
  void source_set(PointerRNA &&source_ptr);
};

using ChannelUIStateMap = Map<ChannelIdentifier, AnimationChannelUIState>;

/* This is the class responsible for generating the tree structure. Each channel only tracks its
 * children, which allows us to generate multiple summary trees for the same data channels. */
class SummaryChannel final : public AnimationChannel {
  Vector<AnimationChannel *> children_;

  /**
   * Pointer to the space's UI state map. This is used to lazily look up this channel's UI state.
   */
  ChannelUIStateMap *ui_state_map_ = nullptr;
  bool is_ui_state_map_used_ = false;
  /* The tag type for which this channel was created. Not every summary channel is created for a
   * tag so this is not always set. */
  std::optional<ChannelTagType> tag_type_;

  /** Collapsed/expanded state, if known. */
  std::optional<bool> is_collapsed_ = {};
  bool is_default_collapsed_ = false;

 public:
  SummaryChannel(StringRef label);
  SummaryChannel(const ChannelTag *tag);
  ~SummaryChannel() final = default;

  /**
   * The pointer will always be valid.
   */
  Span<AnimationChannel *> children() const;
  void add_child(AnimationChannel &child);

  /**
   * Perform finalization of the channel after the channel grouping is completed.
   *
   * This is recursive, as it calls the same function on its child SummaryChannels.
   *
   * This is named after the call site, rather than after its specific functionality, as it's
   * intentionally doing multiple things. This way, the recursion only has to happen once.
   *
   * - Determine the default UI state. This depends on the children, and so can only be done after
   * grouping is complete.
   * - Push this channel's identifier to its children. This ensures that any channel identifiers
   *   built for these channels include a value that is unique at least some aspects of their
   *   parent channel.
   *
   * \param collapse_leaf_summaries determines if summary channels containing only data channels
   * are collapsed or expanded.
   *
   * \see #ChannelIdentifier::parent_session_uid
   */
  void finalize_after_grouping(bool collapse_leaf_summaries);

  /**
   * Remove all sentinel channels from the children of this summary channel.
   *
   * WARNING: in order to be O(N), this rearranges the children while removing!
   * This should be run *prior* to channel sorting!
   */
  void remove_sentinel_children();

  /**
   * Sort the children of this summary channel.
   */
  void sort_children();

  void set_setting(ChannelSettingKey setting, bool value) override;
  void change_datapoint_selection(SelectionMode mode,
                                  Bounds<float> range = {-INFINITY, INFINITY}) override;

  /** Let the channel know where to find its UI state. */
  void ui_state_map_set(ChannelUIStateMap *ui_state_map);
  /**
   * Return the collapsed/expanded state.
   * \note this is not thread-safe, as it can lazily load the UI state.
   */
  bool is_collapsed() const;

  /**
   * Set the channel's collapsed/expanded state.
   * \note this is not saved to the ui_state_map, as writing to that map needs the space data.
   */
  void set_collapsed(bool is_collapsed);

  std::optional<ChannelTagType> tag_type() const
  {
    return tag_type_;
  }

 protected:
  void gather_channel_data() override;
  void gather_channel_settings() override;

  /** Update the properties of this channel from the UI state. */
  void ui_state_ensure();
};

enum DataChannelFlags {
  DATACHANNEL_FLAG_PINNED = 1 << 0,
};

enum class DataChannelType {
  FCURVE,
  GREASE_PENCIL,
  /* Drivers are kept separate from FCurves because the relationship should really be that a
   * driver *has an* FCurve instead of *is an* FCurve. */
  DRIVER,
  /* A "sentinel" is a data channel that does NOT actually represent any animation data itself, but
   * DOES represent Blender data that needs to be visible in animation editors. Used for keeping
   * tags around for creating summary channels, when there is no leaf animation data for a real
   * data channel.
   *
   * Currently this is only used for shape keys in the Shape Key mode of the Dope Sheet, as that
   * should list all shape keys even when they are not (yet) animated.
   *
   * These channel are only used internally in the animation filtering system, and are removed from
   * the summary channels that were created from them (if any). They are still listed in
   * #ChannelArena::data_channels, though. */
  SENTINEL,
};

class DataChannel : public AnimationChannel {
 protected:
  /* While this could read the AnimationChannel::source_ for its type, the RNA types can't be put
   * into a switch statement which is why I (christoph) ended up keeping this. */
  DataChannelType data_type_;
  DataChannelFlags datachannel_flags_ = DataChannelFlags(0);

 public:
  DataChannel(StringRef label, DataChannelType data_type, const ParsedSourcePath &source_rna_path);
  ~DataChannel() override = default;

  bool operator==(const DataChannel &other) const
  {
    /* TODO compare data instead of pointers. */
    return &other == this;
  }

  uint64_t hash() const override
  {
    return get_default_hash(AnimationChannel::hash(), this->data_type_, this->flags_);
  }

  /**
   * Return a hash that is purely based on this datachannel, and does _not_ include fields that are
   * manipulated by the channel grouping. Most notably, contrary to #hash(), this does not include
   * #AnimationChannel::parent_session_uid_.
   */
  void datachannel_hash(UniqueHashBytes &hash) const;

  DataChannelType data_type() const
  {
    return this->data_type_;
  }
};

class FCurveChannel : public DataChannel {
  /* Maps from FCurve to Scene time. Having a single mapping value per FCurve channel has
   * implications. When instancing strips, we'll need separate channels per strip even if the
   * FCurves are identical. This is further complicated when the strip references an action. With
   * the NLA this is not a problem yet because only one strip at a time can be in "edit mode". */
  TimeMapping fcurve_to_scene_time_;

  /**
   * This priority ensures that when they appear under the same SummaryChannel, F-Curves are
   * sorted lower than Groups (which use DEFAULT_SORTING). This can happen when some but not all
   * F-Curves are in groups.
   *
   * It is the 'base' priority, because certain RNA properties will get a higher priority to ensure
   * location/rotation/scale is always sorted that way.
   */
  constexpr static int BASE_SORTING_PRIORITY = DEFAULT_SORTING - 10000;

 public:
  FCurveChannel(const PointerRNA &fcurve_ptr, ParsedSourcePath source_rna_path);

  /** Construct a label for the F-Curve, depending on its tags. */
  StringRefNull label() const override;
  int animated_property_icon() const override;

  std::optional<ParsedSourcePath> sorting_rna_path() const override;

  void set_setting(ChannelSettingKey setting, bool value) override;
  void change_datapoint_selection(SelectionMode mode,
                                  Bounds<float> range = {-INFINITY, INFINITY}) override;

  /**
   * Looks for an ID in the channel tags. Returns the first one found.
   */

  void set_time_mapping(const TimeMapping &time_mapping)
  {
    this->fcurve_to_scene_time_ = time_mapping;
  }

  TimeMapping get_time_mapping() const
  {
    return this->fcurve_to_scene_time_;
  }

 protected:
  void gather_channel_data() override;
  void gather_channel_settings() override;
};

class DriverChannel : public DataChannel {
 public:
  DriverChannel(const PointerRNA &driver_fcurve_ptr, const ParsedSourcePath source_rna_path);

  StringRefNull label() const override;
  int animated_property_icon() const override;

  void set_setting(ChannelSettingKey setting, bool value) override;
  void change_datapoint_selection(SelectionMode mode,
                                  Bounds<float> range = {-INFINITY, INFINITY}) override;

 protected:
  void gather_channel_data() override;
  void gather_channel_settings() override;
};

class GreasePencilChannel : public DataChannel {
 public:
  GreasePencilChannel(const PointerRNA &gp_layer_ptr,
                      ParsedSourcePath source_rna_path,
                      int sorting_priority);

  void set_setting(ChannelSettingKey setting, bool value) override;
  void change_datapoint_selection(SelectionMode mode,
                                  Bounds<float> range = {-INFINITY, INFINITY}) override;

 protected:
  void gather_channel_data() override;
  void gather_channel_settings() override;
};

class SentinelChannel : public DataChannel {
 public:
  /**
   * Constructor.
   *
   * For sentinel channels the `PointerRNA` and `ParsedSourcePath` parameters
   * generally match the item that the deepest (child-most in terms of real
   * data) channel tag has.
   */
  SentinelChannel(const PointerRNA &data_ptr, ParsedSourcePath source_rna_path)
      : DataChannel("__SENTINEL__", DataChannelType::SENTINEL, source_rna_path)
  {
    this->source_set(data_ptr);
  }

  void set_setting(ChannelSettingKey /* setting */, bool /* value */) override
  {
    /* Settings aren't relevant to sentinel channels. */
  }
  void change_datapoint_selection(SelectionMode /* mode */,
                                  Bounds<float> /* range */ = {-INFINITY, INFINITY}) override
  {
    /* Sentinel channels have no data. */
  }

 protected:
  void gather_channel_data() override
  {
    /* Sentinel channels have no data. */
  }
  void gather_channel_settings() override
  {
    /* Settings aren't relevant to sentinel channels. */
  }
};

/**
 * Filters for data channel collection.
 *
 * \see #get_filters()
 */
struct CollectionFilters {
  bool only_selected = true;
  /* Show keys of hidden objects/bones. This is only used if `only_selected` is false. */
  bool show_hidden = false;
  bool only_errors = false;
  /**
   * Skip any IDs that an object modifier points to.
   * See the comment on ADS_FILTER_NOMODIFIERS. I (christoph) don't think this is a useful
   * setting, but it is kept for backwards compatibility. */
  bool ignore_modifier_ids = false;

  /* For searching by free text (channelbox header input). */
  bool use_filter_text_invert = false;
  StringRefNull filter_text = "";

  /* Bespoke flag for shape key mode of dopesheet.
   * Show only the fcurve for the Key's eval time property.
   * This is specifically used when the shape keys are non-relative. */
  bool only_shape_key_eval_time = false;
  /* Bespoke flag for shape key mode of dopesheet.
   * Show only fcurves for properties that belong to shape keys.
   * This is specifically used when the shape keys are relative. */
  bool only_shape_keys = false;

  /* Limit the returned data to only channels of the given type.
   * If empty, all channel types are returned. */
  Set<DataChannelType> channel_type_allowlist;
  /* Any id types put here will be ignored in the channel collection process. */
  Set<ID_Type> id_type_blocklist;

  bool text_matches_filter(StringRefNull text) const;
  bool is_data_channel_allowed(DataChannelType channel_type) const;

  bool operator==(const CollectionFilters &) const = default;
  bool operator!=(const CollectionFilters &) const = default;
};

/**
 * Parameters for data channel grouping into summary channels.
 *
 * Since these are space-dependent, there is no generic function that creates these instances.
 */
struct GroupingParameters {
  Vector<ChannelTagType> tag_order;

  /**
   * If true, summary/group creation is skipped if it would move all chilren to a subgroup.
   */
  bool use_minimal_grouping = false;

  /**
   * If true, summaries with only data channels as children are collapsed by default. If false, all
   * summaries are expanded.
   */
  bool collapse_leaf_summaries = false;

  bool operator==(const GroupingParameters &) const = default;
  bool operator!=(const GroupingParameters &) const = default;
};

/**
 * Based on the filter options, determine whether 'selection syncing' is on.
 *
 * This ensures that, for example, when an ActionGroup is selected that represents a pose bone,
 * the pose bone itself is also selected.
 */
bool do_sync_channel_selection_to_secondary(const CollectionFilters &filters);

/**
 * Arena Allocator for animation channels.
 *
 * WARNING: when adding fields to this struct, make sure the move constructor and assignment
 * operator also take it into account, or their values will be lost.
 */
class ChannelArena {
 private:
  LinearAllocator<> allocator_;

  /**
   * Channel identifier for the active channel.
   *
   * This is set by the channel tree view items (see #ChannelItem::on_activate()). When the
   * ChannelArena is rebuilt, it is copied from the old to the new one (see
   * #ed::action::get_summary_tree()).
   */
  std::optional<ChannelIdentifier> active_channel_ident_ = {};

  /**
   * Cached pointer to the active channel.
   *
   * Stored as std::optional so that the distinction between "uninitialized" (no value) and "does
   * not exist" (nullptr as value) can be made.
   */
  std::optional<AnimationChannel *> active_channel_ = {};

 public:
  /* Data channels allocated by our linear allocator. */
  Vector<DataChannel *> data_channels;
  /**
   * All summary channels are stored here, the first one is the root of the hierarchy.
   * To get it, call #root().
   */
  Vector<SummaryChannel *> summary_channels;

  CollectionFilters filters = {};
  GroupingParameters grouping_params = {};

  /**
   * Hash of the data channels.
   *
   * This is based on #DataChannel::datachannel_hash(), which includes ID pointers. This is
   * intentional, as remapped/deleted IDs will invalidate this hash, forcing a rebuild of any
   * cached ChannelArena.
   */
  UniqueHash datachannel_hash = {};

  ChannelArena() = default;
  ChannelArena(const ChannelArena &) = delete;
  ChannelArena(ChannelArena &&other);
  ~ChannelArena();
  ChannelArena &operator=(const ChannelArena &) = delete;
  ChannelArena &operator=(ChannelArena &&other);

  /**
   * Allocate a data channel.
   *
   * It is returned, and also stored in #data_channels. It is destructed & freed when this
   * ChannelArena is destructed.
   */
  template<typename ChannelType, typename... ConstructorArgs>
  ChannelType *allocate_data_channel(ConstructorArgs &&...args)
  {
    static_assert(std::is_base_of_v<DataChannel, ChannelType>,
                  "ChannelType must be a subclass of DataChannel");

    /* destruct_ptr<> causes the channel to be destructed when it goes out of scope. That's
     * avoided here (hence the call to channel.release()) and instead the channels are all
     * destructed when the ChannelArena itself is destructed. */
    destruct_ptr<ChannelType> channel = allocator_.construct<ChannelType>(
        std::forward<ConstructorArgs>(args)...);
    this->data_channels.append(channel.get());
    return channel.release();
  }

  /**
   * Discard the last data channel that was allocated wtih #allocate_data_channel().
   *
   * This does not free the memory, but it does call the channel's destructor. Once the
   * ChannelArena itself is destructed, the memory will be freed.
   */
  void discard_last_data_channel()
  {
    DataChannel *last_channel = this->data_channels.pop_last();
    last_channel->~DataChannel();
  }

  /**
   * Allocate a summary channel.
   *
   * It is returned, and also stored in #summary_channels. It is destructed & freed when this
   * ChannelArena is destructed.
   */
  template<typename... ConstructorArgs>
  SummaryChannel *allocate_summary_channel(ConstructorArgs &&...args)
  {
    /* destruct_ptr<> causes the channel to be destructed when it goes out of scope. That's
     * avoided here (hence the call to channel.release()) and instead the channels are all
     * destructed when the ChannelArena itself is destructed. */
    destruct_ptr<SummaryChannel> channel = allocator_.construct<SummaryChannel>(
        std::forward<ConstructorArgs>(args)...);
    this->summary_channels.append(channel.get());
    return channel.release();
  }

  /**
   * Return the total number of channels (data + summary).
   */
  int64_t num_channels() const
  {
    return this->summary_channels.size() + this->data_channels.size();
  }

  /**
   * Return the root summary channel, if there is one.
   */
  SummaryChannel *root()
  {
    return this->summary_channels.is_empty() ? nullptr : this->summary_channels[0];
  }

  /**
   * Reset the cached data summaries on the SummaryChannels.
   */
  void mark_channel_data_dirty();

  /** Compute & store #data_channel_hash. */
  void compute_datachannel_hash();

  /**
   * Return whether this ChannelArena represents the same data as the given arena.
   *
   * This assumes that the grouping phase is deterministic and only depends on #data_channels,
   * #filters, and #tag_order.
   */
  bool is_same_as(const ChannelArena &other) const;

  std::optional<ChannelIdentifier> active_channel_identifier() const;
  void active_channel_identifier_set(std::optional<ChannelIdentifier> channel_identifier);

  /**
   * Return the first AnimationChannel that matches the given identifier.
   * \returns nullptr if none can be found.
   */
  AnimationChannel *channel_for_identifier(const ChannelIdentifier &identifier);

  /**
   * Return the first AnimationChannel that matches the active channel identifier.
   * \returns nullptr if none can be found.
   *
   * \see #active_channel_identifier()
   */
  AnimationChannel *active_channel();
};

/**
 * Collect all channels for the Action Editor.
 *
 * \param collection_filters determines which types of data channels are collected. See
 * `get_filters`.
 */
void collect_action_editor_channels(const bContext &C, ChannelArena &arena);

/**
 * Collect all channels for the Shape Key mode of the Dope Sheet.
 *
 * Ensures that all shape keys have channels even when unanimated, which is unique
 * to Shape Key mode.
 */
void collect_shape_key_editor_channels(const bContext &C, ChannelArena &arena);

/**
 * Collect all channels in the given context, for Dope Sheet and Graph Editor.
 *
 * \param collection_filters determines which types of data channels are collected. See
 * `get_filters`.
 */
void collect_animation_channels(const bContext &C, ChannelArena &arena);

/**
 * Construct the filters from the given dopesheet settings.
 */
CollectionFilters get_filters(const bDopeSheet &ads);

/**
 * Group the arena's data channels by setting parent child relationships.
 *
 * The summary channels are stored in `arena.summary_channels`.
 *
 * Assumes that `arena.filters` and `arena.tag_order` are set correctly by the caller.
 */
void group_channels(ChannelArena &arena);

/* Various settings influencing how the channel tree behaves. */
struct ChannelTreeSettings {
  /* Controls the visibility of the top level SummaryChannel. */
  bool show_summary = true;
  /* Any setting in here is not drawn as an icon on the channels. */
  Set<ChannelSettingKey> setting_blocklist;
  /* Draw a small rect in front of the channel name indicating the channel color. */
  bool show_channel_color_rect = false;
  /* Some channels can also be visually grouped with a single color. This setting draws that color
   * as a small rectangle. */
  bool show_channel_group_color_rect = false;
  bool do_selection_syncing = false;
  /* Draw property sliders for fcurve channels that resolve to a property. */
  bool show_property_sliders = false;

  /* Whether the channel tree is for the shape key editor.
   * \see ChannelTreeView::is_shape_key_editor() */
  bool is_shape_key_editor = false;

  ChannelTreeSettings(const CollectionFilters &filters)
  {
    /* Selection syncing is implicitly enabled when certain filter criteria are met. */
    do_selection_syncing = do_sync_channel_selection_to_secondary(filters);
  }
};

std::unique_ptr<ui::AbstractTreeView> build_channel_tree_view(
    ChannelArena &arena, const ChannelTreeSettings &tree_settings);

/**
 * Does a linear depth first search through the tree starting at either the root or its children
 * depending on `visit_root`. Only counts visible channels, i.e. under expanded parents.
 * This assumes that the channel height is known which, at the time of writing, is guaranteed
 * due to how the drawing code is set up. See `draw_dopesheet_key_area`.
 *
 * \see ANIM_UI_get_channel_index
 *
 * \returns the channel with the given `search_index` or nullptr if that index does not exist.
 */
AnimationChannel *get_channel_by_index(const SummaryChannel *root,
                                       bool visit_root,
                                       int search_index);

struct AnimfilterSpaceRuntime {
  /* Store the UI states of channels so it is remembered across recreations of
   * the same channel. */
  ChannelUIStateMap channel_states;
  /** A counter that is incremented every time the channel states above are used. */
  int32_t last_used = 0;
  /* Runtime cache for channels in the channel box. */
  std::optional<ChannelArena> channel_arena;
  std::optional<ChannelIdentifier> active_channel_ident = {};

  void copy_ui_state_from(const AnimfilterSpaceRuntime &other);

  /**
   * Ensures there is an entry for this channel in the UI state map, returning that entry so it can
   * be updated. This also sets the entry's `last_used` field to #last_used.
   */
  AnimationChannelUIState &channel_state_for_update(const ChannelIdentifier &channel_key);

  using build_tree_fn = FunctionRef<std::optional<ed::animfilter::ChannelArena>(
      const bContext &C, const ed::animfilter::ChannelArena *cached_arena)>;
  /**
   * Get the ChannelArena for this space.
   *
   * \param build_summary_tree_fn callback function that is used to construct a new summary tree
   * for the space. It gets a pointer to the cached ChannelArena (can be nullptr), in which case
   * the callback is expected to do a hash comparison to see if it is necessary to replace the
   * cached ChannelArena with a new one.
   *
   * \see #ed::action::build_summary_tree
   * \see #ed::graph::build_summary_tree
   */
  ed::animfilter::ChannelArena &get_summary_tree(const bContext &C,
                                                 build_tree_fn build_summary_tree_fn);
};

/**
 * Trims the ChannelUIStateMap to only the N most recent updated channels.
 */
void channel_state_trim(ChannelUIStateMap &channel_states);

/**
 * Container for either a reference or an owned copy a ChannelArena.
 */
class ChannelArenaMaybeOwner {
  /* Allow std::monostate so that this type can be default-initialised. All instances returned by
   * #get_summary_tree_for_context() are expected to have a non-monostate value. */
  using variant = std::variant<std::monostate, std::reference_wrapper<ChannelArena>, ChannelArena>;
  variant storage_;

  /** Constructor that ensures in-place construction of an owned ChannelArena. */
  template<typename T, typename... Args>
  explicit ChannelArenaMaybeOwner(std::in_place_type_t<T> /*in_place*/, Args &&...args)
      : storage_(std::in_place_type<T>, std::forward<Args>(args)...)
  {
  }

  static ChannelArena *get_ptr(variant &variant);

 public:
  /**
   * Wrap a ChannelArena that is cached somewhere, i.e. not owned by this ChannelArenaMaybeOwner.
   */
  static ChannelArenaMaybeOwner from_cached(ChannelArena &arena);
  /**
   * Wrap a ChannelArena that is owned by this ChannelArenaMaybeOwner, and thus will be destructed
   * along with this ChannelArenaMaybeOwner.
   */
  static ChannelArenaMaybeOwner from_temporary(ChannelArena &&arena);

  ChannelArena *operator->();
  ChannelArena &operator*();

  bool has_value() const;

  /**
   * Return true when this is a borrowed reference, i.e. when the ChannelArena is not owned by this
   * ChannelArenaMaybeOwner.
   */
  bool is_borrowed() const;
};

/**
 * Get the animation channels as hierarchy with summary channels (i.e. not only data channels).
 *
 * Depending on the current space of the context, this may return a borrowed reference to the
 * cached-on-the-space channels, or a copy that's owned by the caller. The ChannelArenaMaybeOwner
 * type transparently handles those.
 */
ChannelArenaMaybeOwner get_summary_tree_for_context(const bContext &C);

/**
 * Syncs flags responsible for channel display from one dopesheet to the other.
 * Used when switching between the Dope Sheet and Graph Editor in the same area. Channel display is
 * expected to stay the same.
 */
void sync_dopesheet(const bDopeSheet &from, bDopeSheet &to);

/**
 * Sync Anim filter runtime data between spaces.
 *
 * This function is used to sync between the Graph Editor and Dope Sheet. Animators want to set
 * up different expanded/collapsed states per editor, so this function does not copy the channel UI
 * states.
 */
void sync_runtime(const AnimfilterSpaceRuntime &from, AnimfilterSpaceRuntime &to);

void sync_region_sizes(const ListBaseT<ARegion> &from, ListBaseT<ARegion> &to);

/**
 * Deletes the underlying data of the `data_channel`. The channel itself is not deleted.
 *
 * \param deleted_data Before deleting data, it is checked if the pointer is already in this set.
 * The pointer of the deleted data (if any) is also added to this set. This is because multiple
 * channels can point to the same source data potentially leading to double frees.
 */
void delete_datachannel_source(DataChannel &data_channel, Set<void *> &deleted_data);

/**
 * Tags the depsgraph to update the ID relevant for the given channel.
 */
void tag_id_for_update(AnimationChannel &channel);

/**
 * Inserts a keyframe into the animation data of the given data channel.
 *
 * Inserts the key at the current scene frame. If the data channel is an F-Curve and has an
 * ANIMATED_ID tag, the current value of the animated property is used.
 *
 * This handles not only FCurve channels, but also the other types of data channels
 * (e.g. GreasePencil).
 */
void insert_key_on_data_channel(DataChannel &data_channel,
                                Main &bmain,
                                const AnimationEvalContext anim_eval_context,
                                const Scene &scene);

}  // namespace ed::animfilter
}  // namespace blender
