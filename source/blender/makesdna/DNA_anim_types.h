/* SPDX-FileCopyrightText: 2009 Blender Authors, Joshua Leung. All rights reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup DNA
 */

#pragma once

#include "DNA_ID.h"
#include "DNA_action_types.h"
#include "DNA_curve_types.h"
#include "DNA_listBase.h"

#include <type_traits>
#include <variant>

namespace blender {

#ifdef __cplusplus
namespace bke {
struct FCurveRuntime;
struct NlaStripRuntime;
}  // namespace bke
using FCurveRuntime = bke::FCurveRuntime;
using NlaStripRuntime = bke::NlaStripRuntime;
template<typename T> class Span;
namespace rna_path {
struct Member;
struct LookupIndex;
struct LookupKey;
using Item = std::variant<Member, LookupIndex, LookupKey>;
}  // namespace rna_path
using ParsedRNAPathRef = Span<rna_path::Item>;
#else
typedef struct FCurveRuntime FCurveRuntime;
typedef struct NlaStripRuntime NlaStripRuntime;
#endif

/* ************************************************ */
/* F-Curve DataTypes */

/* Modifiers -------------------------------------- */

/**
 * F-Curve Modifiers (fcm)
 *
 * These alter the way F-Curves behave, by altering the value that is returned
 * when evaluating the curve's data at some time (t).
 */
struct FModifier {
  struct FModifier *next = nullptr, *prev = nullptr;

  /** Containing curve, only used for updates to CYCLES. */
  struct FCurve *curve = nullptr;
  /** Pointer to modifier data. */
  void *data = nullptr;

  /** User-defined description for the modifier. */
  char name[/*MAX_NAME*/ 64] = "";
  /** Type of f-curve modifier. */
  eFModifier_Types type = {};
  /** Settings for the modifier. */
  eFModifier_Flags flag = {};
  /**
   * Expansion state for the modifier panel and its sub-panels, stored as a bit-field
   * in depth-first order. (Maximum of `sizeof(short)` total panels).
   */
  short ui_expand_flag = 0;

  char _pad[6] = {};

  /** The amount that the modifier should influence the value. */
  float influence = 0;

  /** Start frame of restricted frame-range. */
  float sfra = 0;
  /** End frame of restricted frame-range. */
  float efra = 0;
  /** Number of frames from sfra before modifier takes full influence. */
  float blendin = 0;
  /** Number of frames from efra before modifier fades out. */
  float blendout = 0;
};

/* --- */

/* Generator modifier data */
struct FMod_Generator {
  /* general generator information */
  /** Coefficients array. */
  float *coefficients = nullptr;
  /** Size of the coefficients array. */
  unsigned int arraysize = 0;

  /** Order of polynomial generated (i.e. 1 for linear, 2 for quadratic). */
  int poly_order = 0;
  /** Which 'generator' to use. */
  eFMod_Generator_Modes mode = {};

  /** Settings. */
  eFMod_Generator_Flags flag = {};
};

/**
 * 'Built-In Function' Generator modifier data
 *
 * This uses the general equation for equations:
 * y = amplitude * fn(phase_multiplier*x + phase_offset) + y_offset
 *
 * where amplitude, phase_multiplier/offset, y_offset are user-defined coefficients,
 * x is the evaluation 'time', and 'y' is the resultant value
 */
struct FMod_FunctionGenerator {
  /** Coefficients for general equation (as above). */
  float amplitude = 0;
  float phase_multiplier = 0;
  float phase_offset = 0;
  float value_offset = 0;

  eFMod_Generator_Functions type = {};
  eFMod_Generator_Flags flag = {};
};

/* envelope modifier - envelope data */
struct FCM_EnvelopeData {
  /** Min/max values for envelope at this point (absolute values). */
  float min = 0, max = 0;
  /** Time for that this sample-point occurs. */
  float time = 0;

  /** Settings for 'min' control point. */
  short f1 = 0;
  /** Settings for 'max' control point. */
  short f2 = 0;
};

/* envelope-like adjustment to values (for fade in/out) */
struct FMod_Envelope {
  /** Data-points defining envelope to apply (array). */
  FCM_EnvelopeData *data = nullptr;
  /** Number of envelope points. */
  int totvert = 0;

  /** Value that envelope's influence is centered around / based on. */
  float midval = 0;
  /** Distances from 'middle-value' for 1:1 envelope influence. */
  float min = 0, max = 0;
};

/* cycling/repetition modifier data */
/* TODO: we can only do complete cycles. */
struct FMod_Cycles {
  /** Extrapolation mode to use before first keyframe. */
  eFMod_Cycling_Modes before_mode = {};
  /** Extrapolation mode to use after last keyframe. */
  eFMod_Cycling_Modes after_mode = {};
  /** Number of 'cycles' before first keyframe to do. */
  short before_cycles = 0;
  /** Number of 'cycles' after last keyframe to do. */
  short after_cycles = 0;
};

/* limits modifier data */
struct FMod_Limits {
  /** Rect defining the min/max values. */
  rctf rect = {};
  /** Settings for limiting. */
  eFMod_Limit_Flags flag = {};
  char _pad[4] = {};
};

/* noise modifier data */
struct FMod_Noise {
  float size = 0;
  float strength = 0;
  float phase = 0;
  float offset = 0;
  float roughness = 0;
  float lacunarity = 0;

  short depth = 0;
  eFMod_Noise_Modifications modification = {};
  char legacy_noise = 0;
  char _pad[3] = {};
};

/* stepped modifier data */
struct FMod_Stepped {
  /** Number of frames each interpolated value should be held. */
  float step_size = 0;
  /** Reference frame number that stepping starts from. */
  float offset = 0;

  /** Start frame of the frame range that modifier works in. */
  float start_frame = 0;
  /** End frame of the frame range that modifier works in. */
  float end_frame = 0;

  /** Various settings. */
  eFMod_Stepped_Flags flag = {};
};

/* stepped modifier data */
typedef struct FMod_Smooth {
  /**
   * The shape of the Gaussian distribution in frames. Lower values will make it sharper.
   * This can be any value > 0.
   */
  float sigma;

  /** The number of frames to average around each keyframe. */
  int filter_width;
} FMod_Smooth;

/* Drivers -------------------------------------- */

/**
 * Driver Target (`dtar`)
 *
 * Defines how to access a dependency needed for a driver variable.
 */
struct DriverTarget {
  /** ID-block which owns the target, no user count. */
  ID *id = nullptr;

  /** RNA path defining the setting to use (for DVAR_TYPE_SINGLE_PROP). */
  char *rna_path = nullptr;

  /**
   * Name of the pose-bone to use
   * (for vars where DTAR_FLAG_STRUCT_REF is used).
   */
  char pchan_name[/*MAX_NAME*/ 64] = "";
  /** Transform channel index (for #DVAR_TYPE_TRANSFORM_CHAN). */
  eDriverTarget_TransformChannels transChan = {};

  /** Rotation channel calculation type. */
  eDriverTarget_RotationMode rotation_mode = {};
  char _pad[5] = {};

  /**
   * Flags for the validity of the target
   * (NOTE: these get reset every time the types change).
   */
  eDriverTarget_Flag flag = {};
  /** Single-bit user-visible toggles (not reset on type change). */
  eDriverTarget_Options options = {};
  /** Type of ID-block that this target can use. */
  int idtype = 0;

  /* Context-dependent property of a "Context Property" type target.
   * The `rna_path` of this property is used as a target. */
  eDriverTarget_ContextProperty context_property = {};

  /* Fall back value to use with DTAR_OPTION_USE_FALLBACK. */
  float fallback_value = 0;
};

/* --- */

/**
 * Driver Variable (`dvar`)
 *
 * A 'variable' for use as an input for the driver evaluation.
 * Defines a way of accessing some channel to use, that can be
 * referred to in the expression as a variable, thus simplifying
 * expressions and also Depsgraph building.
 */
struct DriverVar {
  struct DriverVar *next = nullptr, *prev = nullptr;

  /**
   * Name of the variable to use in py-expression
   * (must be valid python identifier).
   */
  char name[/*MAX_NAME*/ 64] = "";

  /** MAX_DRIVER_TARGETS, target slots. */
  DriverTarget targets[8];

  /** Number of targets actually used by this variable. */
  char num_targets = 0;
  /** Type of driver variable. */
  eDriverVar_Types type = {};

  /** Validation tags, etc. */
  eDriverVar_Flags flag = {};
  /** Result of previous evaluation. */
  float curval = 0;
};

/* --- */

/**
 * Channel Driver (i.e. Drivers / Expressions) (driver)
 *
 * Channel Drivers are part of the dependency system, and are executed in addition to
 * normal user-defined animation. They take the animation result of some channel(s), and
 * use that (optionally combined with its own F-Curve for modification of results) to define
 * the value of some setting semi-procedurally.
 *
 * Drivers are stored as part of F-Curve data, so that the F-Curve's RNA-path settings (for storing
 * what setting the driver will affect). The order in which they are stored defines the order that
 * they're evaluated in. This order is set by the Depsgraph's sorting stuff.
 */
struct ChannelDriver {
  /** Targets for this driver (i.e. list of DriverVar). */
  ListBaseT<DriverVar> variables = {nullptr, nullptr};

  /* python expression to execute (may call functions defined in an accessory file)
   * which relates the target 'variables' in some way to yield a single usable value
   */
  /** Expression to compile for evaluation. */
  char expression[256] = "";
  /** PyObject - compiled expression, don't save this. */
  void *expr_comp = nullptr;

  /** Compiled simple arithmetic expression. */
  struct ExprPyLike_Parsed *expr_simple = nullptr;

  /** Result of previous evaluation. */
  float curval = 0;
  /* XXX to be implemented... this is like the constraint influence setting. */
  /** Influence of driver on result. */
  float influence = 0;

  /* general settings */
  /** Type of driver. */
  eDriver_Types type = {};
  /** Settings of driver. */
  eDriver_Flags flag = {};
};

/* F-Curves -------------------------------------- */

/**
 * FPoint (fpt)
 *
 * This is the bare-minimum data required storing motion samples. Should be more efficient
 * than using BPoints, which contain a lot of other unnecessary data...
 */
struct FPoint {
  /** Time + value. */
  float vec[2];
  /** Selection info. */
  int flag;
  char _pad[4];
};

/** 'Function-Curve' - defines values over time for a given setting (fcu). */
struct FCurve {
  struct FCurve *next = nullptr, *prev = nullptr;

  /* group */
  /** Group that F-Curve belongs to. */
  bActionGroup *grp = nullptr;

  /* driver settings */
  /** Only valid for drivers (i.e. stored in AnimData not Actions). */
  ChannelDriver *driver = nullptr;
  /* evaluation settings */
  /** FCurve Modifiers. */
  ListBaseT<FModifier> modifiers = {nullptr, nullptr};

  /* motion data */
  /**
   * User-editable keyframes (array of #totvert elements).
   * \see FCurve::bezt_span()
   */
  BezTriple *bezt = nullptr;
  /** 'baked/imported' motion samples (array). */
  FPoint *fpt = nullptr;
  /** Total number of points which define the curve (i.e. size of arrays in FPoints). */
  unsigned int totvert = 0;

  /**
   * Index of active keyframe in #bezt for numerical editing in the interface. A value of
   * #FCURVE_ACTIVE_KEYFRAME_NONE indicates that the FCurve has no active keyframe.
   *
   * Do not access directly, use #BKE_fcurve_active_keyframe_index() and
   * #BKE_fcurve_active_keyframe_set() instead.
   */
  int active_keyframe_index = 0;

  /** User-editable settings for this curve. */
  eFCurve_Flags flag = {};
  /** Value-extending mode for this curve (does not cover). */
  eFCurve_Extend extend = {};
  /** Auto-handle smoothing mode. */
  eFCurve_Smoothing auto_smoothing = {};

  char _pad[5] = {};

  uint16_t local_view_bits = 0;

  /* RNA - data link */
  /**
   * When the RNA property from `rna_path` is an array, use this to access the array index.
   *
   * \note This may be negative (as it wasn't prevented in 2.91 and older).
   * Currently it silently fails to resolve the data-path in this case.
   */
  int array_index = 0;
  /**
   * Storage for #FCurve::rna_path(), which should be used to access this value instead, even via
   * `rna_path().c_str()`, except for very specific cases where the overhead of StringRefNull
   * construction must be avoided. Value should be set via #rna_path_set() or rna_path_set_move()
   */
  char *rna_path_ptr = nullptr;

  /* curve coloring (for editor) */
  /** Coloring method to use. */
  eFCurve_Coloring color_mode = {};
  /** The last-color this curve took. */
  float color[3] = {};

  float prev_norm_factor = 0, prev_offset = 0;

  bke::FCurveRuntime *runtime = nullptr;

#ifdef __cplusplus
  /**
   * RNA-path to resolve data-access, see: #RNA_path_resolve_property.
   *
   * \note String look-ups for collection and custom-properties are escaped using #BLI_str_escape.
   */
  StringRefNull rna_path() const;

  /**
   * Retrieve a pre-parsed version of the FCurve's RNA path, owned by the FCurve itself. The
   * referenced memory is only valid as long as the FCurve's path is not changed. Due to its use of
   * specialized RNA path storage types, this can be much more efficient to work with than the
   * string representation.
   * \note This path does not include FCurve::array_index.
   * \note This may return empty when an invalid RNA path that cannot be parsed is set, or when the
   * `rna_path_set` API is skipped.
   */
  ParsedRNAPathRef rna_path_parsed() const;

  /** Set the RNA path for this F-Curve, copying the given string. */
  void rna_path_set(StringRef path);

  /**
   * Set the RNA path for this F-Curve, taking ownership of the C-string, which must be allocated
   * by the guarded allocator.
   */
  void rna_path_set_move(char *path);

  /** \return the keyframe points (fcurve.bezt) as a span. */
  Span<BezTriple> bezt_span() const;
  /** \return the keyframe points (fcurve.bezt) as a mutable span. */
  MutableSpan<BezTriple> bezt_span();
#endif
};

/* ************************************************ */
/* 'Action' Data-types */

/* NOTE: Although these are part of the Animation System,
 * they are not stored here, see `DNA_action_types.h` instead. */

/* ************************************************ */
/* NLA - Non-Linear Animation */

/* NLA Strips ------------------------------------- */

/**
 * NLA Strip (strip)
 *
 * A NLA Strip is a container for the reuse of Action data, defining parameters
 * to control the remapping of the Action data to some destination.
 */
struct NlaStrip {
  struct NlaStrip *next = nullptr, *prev = nullptr;

  /** 'Child' strips (used for 'meta' strips). */
  ListBaseT<NlaStrip> strips = {nullptr, nullptr};
  /**
   * Action that is referenced by this strip (strip is 'user' of the action).
   *
   * \note Most code should not write to this field directly, but use functions from
   * `animrig::nla` instead, see ANIM_nla.hh.
   */
  bAction *act = nullptr;

  /**
   * Slot Handle to determine which animation data to look at in `act`.
   *
   * An NLA strip is limited to using a single slot in the Action.
   *
   * \note Most code should not write to this field directly, but use functions from
   * `animrig::nla` instead, see ANIM_nla.hh.
   */
  int32_t action_slot_handle = 0;
  /**
   * Slot name, primarily used for mapping to the right slot when assigning
   * another Action. Should be the same type as #ActionSlot::name.
   *
   * \see #ActionSlot::name
   *
   * \note Most code should not write to this field directly, but use functions from
   * `animrig::nla` instead, see ANIM_nla.hh.
   */
  char last_slot_identifier[/*MAX_ID_NAME*/ 258] = "";
  char _pad0[2] = {};

  /** F-Curves for controlling this strip's influence and timing */ /* TODO: move out? */
  ListBaseT<FCurve> fcurves = {nullptr, nullptr};
  /** F-Curve modifiers to be applied to the entire strip's referenced F-Curves. */
  ListBaseT<FModifier> modifiers = {nullptr, nullptr};

  /** User-Visible Identifier for Strip. */
  char name[/*MAX_NAME*/ 64] = "";

  /** Influence of strip. */
  float influence = 0;
  /** Current 'time' within action being used (automatically evaluated, but can be overridden). */
  float strip_time = 0;

  /** Extents of the strip. */
  float start = 0, end = 0;
  /** Range of the action to use. */
  float actstart = 0, actend = 0;

  /** The number of times to repeat the action range (only when no F-Curves). */
  float repeat = 0;
  /** The amount the action range is scaled by (only when no F-Curves). */
  float scale = 0;

  /** Strip blending length (only used when there are no F-Curves). */
  float blendin = 0, blendout = 0;
  /** Strip blending mode (layer-based mixing). */
  eNlaStrip_Blend_Mode blendmode = {};

  /** Strip extrapolation mode (time-based mixing). */
  eNlaStrip_Extrapolate_Mode extendmode = {};
  char _pad1[2] = {};

  /** Type of NLA strip. */
  eNlaStrip_Type type = {};

  /** Settings. */
  eNlaStrip_Flag flag = {};
  char _pad2[4] = {};

  /* Pointer to an original NLA strip. */
  struct NlaStrip *orig_strip = nullptr;

  NlaStripRuntime *runtime = nullptr;

#ifdef __cplusplus
  NlaStripRuntime &runtime_get();
#endif
};

#ifdef __cplusplus
/* Some static assertions that things that should have the same type actually do. */
static_assert(
    std::is_same_v<decltype(ActionSlot::handle), decltype(NlaStrip::action_slot_handle)>);
#endif

/* NLA Tracks ------------------------------------- */

/**
 * NLA Track (nlt)
 *
 * A track groups a bunch of 'strips', which should form a continuous set of
 * motion, on top of which other such groups can be layered. This should allow
 * for animators to work in a non-destructive manner, layering tweaks, etc. over
 * 'rough' blocks of their work.
 */
struct NlaTrack {
  struct NlaTrack *next = nullptr, *prev = nullptr;

  /** BActionStrips in this track. */
  ListBaseT<NlaStrip> strips = {nullptr, nullptr};

  /** Settings for this track. */
  eNlaTrack_Flag flag = {};
  /** Index of the track in the stack
   * \note not really useful, but we need a '_pad' var anyways! */
  int index = 0;

  /** Short user-description of this track. */
  char name[/*MAX_NAME*/ 64] = "";
};

/* ************************************ */
/* KeyingSet Data-types */

/**
 * Path for use in KeyingSet definitions (ksp)
 *
 * Paths may be either specific (specifying the exact sub-ID
 * dynamic data-block - such as PoseChannels - to act upon, ala
 * Maya's 'Character Sets' and XSI's 'Marking Sets'), or they may
 * be generic (using various placeholder template tags that will be
 * replaced with appropriate information from the context).
 */
struct KS_Path {
  struct KS_Path *next = nullptr, *prev = nullptr;

  /** ID block that keyframes are for. */
  ID *id = nullptr;
  /** Name of the group to add to. */
  char group[/*MAX_NAME*/ 64] = "";

  /** ID-type that path can be used on. */
  int idtype = 0;

  /** Group naming. */
  eKSP_Grouping groupmode = {};
  /** Various settings, etc. */
  eKSP_Settings flag = {};

  /** Dynamically (or statically in the case of predefined sets) path. */
  char *rna_path = nullptr;
  /** Index that path affects. */
  int array_index = 0;

  /** Settings to supply insert-key() with. */
  eInsertKeyFlags keyingflag = {};
  /** For each flag set, the relevant keying-flag bit overrides the default. */
  eInsertKeyFlags keyingoverride = {};
};

/* ---------------- */

/**
 * KeyingSet definition (ks)
 *
 * A KeyingSet defines a group of properties that should
 * be keyframed together, providing a convenient way for animators
 * to insert keyframes without resorting to Auto-Keyframing.
 *
 * A few 'generic' (non-absolute and dependent on templates) KeyingSets
 * are defined 'built-in' to facilitate easy animating for the casual
 * animator without the need to add extra steps to the rigging process.
 */
struct KeyingSet {
  struct KeyingSet *next = nullptr, *prev = nullptr;

  /** (KS_Path) paths to keyframe to. */
  ListBaseT<KS_Path> paths = {nullptr, nullptr};

  /** Unique name (for search, etc.). */
  char idname[/*MAX_NAME*/ 64] = "";
  /** User-viewable name for KeyingSet (for menus, etc.). */
  char name[/*MAX_NAME*/ 64] = "";
  /** (#RNA_DYN_DESCR_MAX) help text. */
  char description[1024] = "";
  /** Name of the typeinfo data used for the relative paths. */
  char typeinfo[/*MAX_NAME*/ 64] = "";

  /** Index of the active path. */
  int active_path = 0;

  /** Settings for KeyingSet. */
  eKS_Settings flag = {};

  /** Settings to supply insertkey() with. */
  eInsertKeyFlags keyingflag = {};
  /** For each flag set, the relevant keyingflag bit overrides the default. */
  eInsertKeyFlags keyingoverride = {};

  char _pad[6] = {};
};

/* ************************************************ */
/* Animation Data */

/* AnimOverride ------------------------------------- */

/**
 * Animation Override (aor)
 *
 * This is used to as temporary storage of values which have been changed by the user, but not
 * yet keyframed (thus, would get overwritten by the animation system before the user had a chance
 * to see the changes that were made).
 *
 * It is probably not needed for overriding keyframed values in most cases, as those will only get
 * evaluated on frame-change now. That situation may change in future.
 */
struct AnimOverride {
  struct AnimOverride *next = nullptr, *prev = nullptr;

  /** RNA-path to use to resolve data-access. */
  char *rna_path = nullptr;
  /** If applicable, the index of the RNA-array item to get. */
  int array_index = 0;

  /** Value to override setting with. */
  float value = 0;
};

/* AnimData ------------------------------------- */

/**
 * Animation data for some ID block (adt)
 *
 * This block of data is used to provide all of the necessary animation data for a data-block.
 * Currently, this data will not be reusable, as there shouldn't be any need to do so.
 *
 * This information should be made available for most if not all ID-blocks, which should
 * enable all of its settings to be animatable locally. Animation from 'higher-up' ID-AnimData
 * blocks may override local settings.
 *
 * This data-block should be placed immediately after the ID block where it is used, so that
 * the code which retrieves this data can do so in an easier manner.
 * See `blenkernel/intern/anim_sys.cc` for details.
 */
struct AnimData {
  /**
   * Active action - acts as the 'tweaking track' for the NLA.
   *
   * Never set this directly, use one of the assignment
   * functions in ANIM_action.hh instead.
   */
  bAction *action = nullptr;

  /**
   * Identifier for which ActionSlot of the above Action is actually animating this
   * data-block.
   *
   * Do not set this directly, use one of the assignment functions in ANIM_action.hh instead.
   *
   * This can be set to `animrig::Slot::unassigned` when no slot is assigned. Note that
   * this field being set to any other value does NOT guarantee that there is a slot with that
   * handle, as it might have been deleted from the Action.
   */
  int32_t slot_handle = 0;
  /**
   * Slot name, primarily used for mapping to the right slot when assigning
   * another Action. Should be the same type as #ActionSlot::name.
   *
   * \see #ActionSlot::name
   */
  char last_slot_identifier[/*MAX_ID_NAME*/ 258] = "";
  uint8_t _pad0[2] = {};

  /**
   * Temp-storage for the 'real' active action + slot (i.e. the ones used before
   * NLA Tweak mode took over the Action to be edited in the Animation Editors).
   */
  bAction *tmpact = nullptr;
  int32_t tmp_slot_handle = 0;
  char tmp_last_slot_identifier[/*MAX_ID_NAME*/ 258] = "";
  uint8_t _pad1[2] = {};

  /* nla-tracks */
  ListBaseT<NlaTrack> nla_tracks = {nullptr, nullptr};
  /**
   * Active NLA-track
   * (only set/used during tweaking, so no need to worry about dangling pointers).
   */
  NlaTrack *act_track = nullptr;
  /**
   * Active NLA-strip
   * (only set/used during tweaking, so no need to worry about dangling pointers).
   */
  NlaStrip *actstrip = nullptr;

  /* 'drivers' for this ID-block's settings - FCurves, but are completely
   * separate from those for animation data
   */
  /** Standard user-created Drivers/Expressions (used as part of a rig). */
  ListBaseT<FCurve> drivers = {nullptr, nullptr};
  /** Temp storage (AnimOverride) of values for settings that are animated
   * (but the value hasn't been keyframed). */
  ListBaseT<AnimOverride> overrides = {nullptr, nullptr};

  /** Runtime data, for depsgraph evaluation. */
  FCurve **driver_array = nullptr;

  /* settings for animation evaluation */
  /** User-defined settings. */
  eAnimData_Flag flag = {};

  /* settings for active action evaluation (based on NLA strip settings) */
  /** Accumulation mode for active action. */
  eNlaStrip_Blend_Mode act_blendmode = {};
  /** Extrapolation mode for active action. */
  eNlaStrip_Extrapolate_Mode act_extendmode = {};
  /** Influence for active action. */
  float act_influence = 0;

  uint8_t _pad2[4] = {};
};

#ifdef __cplusplus
/* Some static assertions that things that should have the same type actually do. */
static_assert(std::is_same_v<decltype(ActionSlot::handle), decltype(AnimData::slot_handle)>);
static_assert(
    std::is_same_v<decltype(ActionSlot::identifier), decltype(AnimData::last_slot_identifier)>);
#endif

/* Base Struct for Anim ------------------------------------- */

/**
 * Used for #BKE_animdata_from_id()
 * All ID-data-blocks which have their own 'local' AnimData
 * should have the same arrangement in their structs.
 */
struct IdAdtTemplate {
  ID id;
  AnimData *adt = nullptr;
};

}  // namespace blender
