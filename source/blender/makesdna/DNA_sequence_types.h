/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
/** \file
 * \ingroup DNA
 *
 * Structs for use by the 'Sequencer' (Video Editor)
 *
 * Note on terminology
 * - #Strip: video/effect/audio data you can select and manipulate in the sequencer.
 * - #StripData: The data referenced by the #Strip
 * - Meta Strip (STRIP_TYPE_META): Support for nesting strips.
 */

#pragma once

#include "DNA_color_types.h"
#include "DNA_defs.h"
#include "DNA_listBase.h"
#include "DNA_scene_enums.h"
#include "DNA_screen_types.h" /* for #TextboxState. */
#include "DNA_vec_types.h"    /* for #rctf */

#include "BLI_enum_flags.hh"
#include "BLI_math_constants.hh"

#include <optional>

namespace blender {

struct MovieClip;
struct Scene;
struct VFont;
struct bSound;

namespace seq {
struct EditingRuntime;
struct TextVarsRuntime;
struct StripRuntime;
struct StripModifierDataRuntime;
}  // namespace seq

enum eStripFlag : uint32_t {
  SEQ_FLAG_NONE = 0,
  SEQ_SELECT = (1 << 0),
  SEQ_LEFTSEL = (1 << 1),
  SEQ_RIGHTSEL = (1 << 2),
  /* (1 << 3) unused, set to zero by versioning code. */
  SEQ_DEINTERLACE = (1 << 4),
  SEQ_MUTE = (1 << 5),
  SEQ_FLAG_TEXT_EDITING_ACTIVE = (1 << 6),
  SEQ_REVERSE_FRAMES = (1 << 7),
  /* (1 << 8) unused, set to zero by versioning code. */
  /* (1 << 9) unused, set to zero by versioning code. */
  /* (1 << 10) unused, set to zero by versioning code. */
  SEQ_FLIPX = (1 << 11),
  SEQ_FLIPY = (1 << 12),
  SEQ_MAKE_FLOAT = (1 << 13),
  SEQ_LOCK = (1 << 14),
  SEQ_USE_PROXY = (1 << 15),
  /* (1 << 16) unused, set to zero by versioning code. */
  SEQ_AUTO_PLAYBACK_RATE = (1 << 17),
  SEQ_SINGLE_FRAME_CONTENT = (1 << 18),
  SEQ_SHOW_RETIMING = (1 << 19),
  /* (1 << 20) unused, set to zero by versioning code. */
  SEQ_MULTIPLY_ALPHA = (1 << 21),

  SEQ_USE_EFFECT_DEFAULT_FADE = (1 << 22),
  /* (1 << 23) unused, set to zero by versioning code. */

  /* Flags for whether those properties are animated or not */
  SEQ_AUDIO_VOLUME_ANIMATED = (1 << 24),
  SEQ_AUDIO_PITCH_ANIMATED = (1 << 25),
  SEQ_AUDIO_PAN_ANIMATED = (1 << 26),
  SEQ_AUDIO_DRAW_WAVEFORM = (1 << 27),

  /* Don't include annotations in OpenGL previews of Scene strips. */
  SEQ_SCENE_NO_ANNOTATION = (1 << 28),
  SEQ_USE_VIEWS = (1 << 29),

  /* Access scene strips directly (like a meta-strip). */
  SEQ_SCENE_STRIPS = (1 << 30),

  SEQ_AUDIO_PITCH_CORRECTION = (1u << 31),

  /* Convenience flag for all selection flags. */
  STRIP_ALLSEL = SEQ_SELECT | SEQ_LEFTSEL | SEQ_RIGHTSEL
};
ENUM_OPERATORS(eStripFlag);

enum eStripProxyStorageFlag : uint8_t {
  SEQ_STORAGE_PROXY_NONE = 0,
  SEQ_STORAGE_PROXY_CUSTOM_FILE = (1 << 1), /* Store proxy in custom directory. */
  SEQ_STORAGE_PROXY_CUSTOM_DIR = (1 << 2),  /* Store proxy in custom file. */
};
ENUM_OPERATORS(eStripProxyStorageFlag);

/**
 * \warning has to be same as `IMB_imbuf.hh` `IMB_PROXY_*`.
 */
enum eStripProxyBuildSize : uint16_t {
  SEQ_PROXY_IMAGE_SIZE_NONE = 0,
  SEQ_PROXY_IMAGE_SIZE_25 = 1 << 0,
  SEQ_PROXY_IMAGE_SIZE_50 = 1 << 1,
  SEQ_PROXY_IMAGE_SIZE_75 = 1 << 2,
  SEQ_PROXY_IMAGE_SIZE_100 = 1 << 3,
};
ENUM_OPERATORS(eStripProxyBuildSize);

enum eStripProxyBuildFlag : uint16_t {
  SEQ_PROXY_BUILD_FLAG_NONE = 0,
  SEQ_PROXY_SKIP_EXISTING = 1,
};
ENUM_OPERATORS(eStripProxyBuildFlag);

enum eStripAlphaMode : uint8_t {
  SEQ_ALPHA_STRAIGHT = 0,
  SEQ_ALPHA_PREMUL = 1,
};

/**
 * Note: update #Strip::is_effect when adding new effect types.
 */
enum StripType : uint32_t {
  STRIP_TYPE_IMAGE = 0,
  STRIP_TYPE_META = 1,
  STRIP_TYPE_SCENE = 2,
  STRIP_TYPE_MOVIE = 3,
  STRIP_TYPE_SOUND = 4,
  STRIP_TYPE_SOUND_HD = 5, /* DEPRECATED */
  STRIP_TYPE_MOVIECLIP = 6,
  STRIP_TYPE_MASK = 7,

  STRIP_TYPE_CROSS = 8,
  STRIP_TYPE_ADD = 9,
  STRIP_TYPE_SUB = 10,
  STRIP_TYPE_ALPHAOVER = 11,
  STRIP_TYPE_ALPHAUNDER = 12,
  STRIP_TYPE_GAMCROSS = 13,
  STRIP_TYPE_MUL = 14,
  /* Removed (behavior was the same as alpha-over), only used when reading old files. */
  STRIP_TYPE_OVERDROP_REMOVED = 15,
  STRIP_TYPE_COMPOSITOR = 16,
  /* STRIP_TYPE_PLUGIN = 24, */ /* Removed. */
  STRIP_TYPE_WIPE = 25,
  STRIP_TYPE_GLOW = 26,
  /* Removed in 5.0, used only for versioning. */
  STRIP_TYPE_TRANSFORM_LEGACY = 27,
  STRIP_TYPE_COLOR = 28,
  STRIP_TYPE_SPEED = 29,
  STRIP_TYPE_MULTICAM = 30,
  STRIP_TYPE_ADJUSTMENT = 31,
  STRIP_TYPE_GAUSSIAN_BLUR = 40,
  STRIP_TYPE_TEXT = 41,
  STRIP_TYPE_COLORMIX = 42,
};

enum eStripMovieClipFlag : uint32_t {
  SEQ_MOVIECLIP_NONE = 0,
  SEQ_MOVIECLIP_RENDER_UNDISTORTED = 1 << 0,
  SEQ_MOVIECLIP_RENDER_STABILIZED = 1 << 1,
};
ENUM_OPERATORS(eStripMovieClipFlag);

enum StripBlendMode : uint32_t {
  STRIP_BLEND_REPLACE = 0,

  STRIP_BLEND_CROSS = 8,
  STRIP_BLEND_ADD = 9,
  STRIP_BLEND_SUB = 10,
  STRIP_BLEND_ALPHAOVER = 11,
  STRIP_BLEND_ALPHAUNDER = 12,
  STRIP_BLEND_GAMCROSS = 13,
  STRIP_BLEND_MUL = 14,
  /* Removed (behavior was the same as alpha-over), only used when reading old files. */
  STRIP_BLEND_OVERDROP_REMOVED = 15,

  STRIP_BLEND_SCREEN = 43,
  STRIP_BLEND_LIGHTEN = 44,
  STRIP_BLEND_DODGE = 45,
  STRIP_BLEND_DARKEN = 46,
  STRIP_BLEND_COLOR_BURN = 47,
  STRIP_BLEND_LINEAR_BURN = 48,
  STRIP_BLEND_OVERLAY = 49,
  STRIP_BLEND_HARD_LIGHT = 50,
  STRIP_BLEND_SOFT_LIGHT = 51,
  STRIP_BLEND_PIN_LIGHT = 52,
  STRIP_BLEND_LIN_LIGHT = 53,
  STRIP_BLEND_VIVID_LIGHT = 54,
  STRIP_BLEND_HUE = 55,
  STRIP_BLEND_SATURATION = 56,
  STRIP_BLEND_VALUE = 57,
  STRIP_BLEND_BLEND_COLOR = 58,
  STRIP_BLEND_DIFFERENCE = 59,
  STRIP_BLEND_EXCLUSION = 60,
};

#define STRIP_HAS_PATH(_strip) \
  (ELEM((_strip)->type, STRIP_TYPE_MOVIE, STRIP_TYPE_IMAGE, STRIP_TYPE_SOUND, STRIP_TYPE_SOUND_HD))

enum StripColorTag : int8_t {
  STRIP_COLOR_NONE = -1,
  STRIP_COLOR_01,
  STRIP_COLOR_02,
  STRIP_COLOR_03,
  STRIP_COLOR_04,
  STRIP_COLOR_05,
  STRIP_COLOR_06,
  STRIP_COLOR_07,
  STRIP_COLOR_08,
  STRIP_COLOR_09,

  STRIP_COLOR_TOT,
};

enum eStripTransformFilter : int32_t {
  SEQ_TRANSFORM_FILTER_AUTO = -1,
  SEQ_TRANSFORM_FILTER_NEAREST = 0,
  SEQ_TRANSFORM_FILTER_BILINEAR = 1,
  SEQ_TRANSFORM_FILTER_BOX = 2,
  SEQ_TRANSFORM_FILTER_CUBIC_BSPLINE = 3,
  SEQ_TRANSFORM_FILTER_CUBIC_MITCHELL = 4,
};

enum eSeqChannelFlag : uint32_t {
  SEQ_CHANNEL_NONE = 0,
  SEQ_CHANNEL_LOCK = (1 << 0),
  SEQ_CHANNEL_MUTE = (1 << 1),
};
ENUM_OPERATORS(eSeqChannelFlag);

enum eModColorBalanceMethod : uint32_t {
  SEQ_COLOR_BALANCE_METHOD_LIFTGAMMAGAIN = 0,
  SEQ_COLOR_BALANCE_METHOD_SLOPEOFFSETPOWER = 1,
};

enum eModColorBalanceInverseFlag : uint32_t {
  SEQ_COLOR_BALANCE_INVERSE_NONE = 0,
  SEQ_COLOR_BALANCE_INVERSE_GAIN = 1 << 0,
  SEQ_COLOR_BALANCE_INVERSE_GAMMA = 1 << 1,
  SEQ_COLOR_BALANCE_INVERSE_LIFT = 1 << 2,
  SEQ_COLOR_BALANCE_INVERSE_SLOPE = 1 << 3,
  SEQ_COLOR_BALANCE_INVERSE_OFFSET = 1 << 4,
  SEQ_COLOR_BALANCE_INVERSE_POWER = 1 << 5,
};
ENUM_OPERATORS(eModColorBalanceInverseFlag);

/* -------------------------------------------------------------------- */
/** \name Strip & Editing Structs
 * \{ */

struct StripElem {
  /** File name concatenated onto #StripData::dirpath. */
  char filename[/*FILE_MAXFILE*/ 256] = "";
  /** Ignore when zeroed. */
  int orig_width = 0, orig_height = 0;
  float orig_fps = 0;
};

struct StripCrop {
  int top = 0;
  int bottom = 0;
  int left = 0;
  int right = 0;
};

struct StripTransform {
  float xofs = 0;
  float yofs = 0;
  float scale_x = 1.0f;
  float scale_y = 1.0f;
  float rotation = 0;
  /**
   * Relative 0-1 range, where (0,0) is the bottom-left of the image.
   * NOTE: Do not access directly outside of internal transform code!
   * Either call #image_transform_origin_get, or convert to absolute view-space pixel offset from
   * the preview center with #image_transform_origin_preview_offset_get.
   */
  float origin[2] = {0.5, 0.5};
  eStripTransformFilter filter = SEQ_TRANSFORM_FILTER_AUTO;
};

struct StripColorBalance {
  eModColorBalanceMethod method = SEQ_COLOR_BALANCE_METHOD_LIFTGAMMAGAIN;
  float lift[3] = {1.0, 1.0, 1.0};
  float gamma[3] = {1.0, 1.0, 1.0};
  float gain[3] = {1.0, 1.0, 1.0};
  float slope[3] = {1.0, 1.0, 1.0};
  float offset[3] = {1.0, 1.0, 1.0};
  float power[3] = {1.0, 1.0, 1.0};
  eModColorBalanceInverseFlag flag = SEQ_COLOR_BALANCE_INVERSE_NONE;
  char _pad[4] = {};
};

struct StripProxy {
  /** Custom directory for index and proxy files (defaults to "BL_proxy"). */
  char dirpath[/*FILE_MAXDIR*/ 768] = "";
  /** Custom file. */
  char filename[/*FILE_MAXFILE*/ 256] = "";
  struct MovieReader *anim = nullptr; /* Custom proxy anim file. */

  short quality = 50; /* Proxy build quality. */

  eStripProxyBuildSize build_size_flags =
      SEQ_PROXY_IMAGE_SIZE_NONE; /* which proxy sizes to build. */
  eStripProxyBuildFlag build_flags = SEQ_PROXY_BUILD_FLAG_NONE;
  eStripProxyStorageFlag storage = SEQ_STORAGE_PROXY_NONE;
  char _pad = 0;
};

struct StripData {
  struct StripData *next = nullptr, *prev = nullptr;
  /**
   * Only used as an array in IMAGE sequences(!),
   * and as a 1-element array in MOVIE sequences,
   * NULL for all other strip-types.
   */
  StripElem *stripdata = nullptr;
  /* The size of the `stripdata` array. */
  int stripdata_num = 0;

  char _pad[4] = {};

  char dirpath[/*FILE_MAXDIR*/ 768] = "";
  StripProxy *proxy = nullptr;
  StripCrop *crop = nullptr;
  StripTransform *transform = nullptr;
  /* Replaced by #ColorBalanceModifierData::color_balance in 2.64. */
  DNA_DEPRECATED StripColorBalance *color_balance_legacy = nullptr;

  /* Color management */
  ColorManagedColorspaceSettings colorspace_settings;
};

enum eSeqRetimingKeyFlag : uint32_t {
  SEQ_RETIMING_FLAG_NONE = 0,
  SEQ_SPEED_TRANSITION_IN = (1 << 0),
  SEQ_SPEED_TRANSITION_OUT = (1 << 1),
  SEQ_FREEZE_FRAME_IN = (1 << 2),
  SEQ_FREEZE_FRAME_OUT = (1 << 3),
  SEQ_KEY_SELECTED = (1 << 4),
};
ENUM_OPERATORS(eSeqRetimingKeyFlag);

struct SeqRetimingKey {
  double strip_frame_index = 0;
  eSeqRetimingKeyFlag flag = SEQ_RETIMING_FLAG_NONE;
  float retiming_factor = 0; /* Value between 0-1 mapped to original content range. */

  double original_strip_frame_index = 0; /* Used for transition keys only. */
  float original_retiming_factor = 0;    /* Used for transition keys only. */
  char _pad[4] = {};
};

#define STRIP_NAME_MAXSTR 64

/**
 * `Strip` is the basic struct used by any strip.
 * Each strip uses a different `Strip` struct.
 */
struct Strip {
  struct Strip *next = nullptr, *prev = nullptr;
  /** Name, set by default and needs to be unique, for RNA paths. */
  char name[/*STRIP_NAME_MAXSTR*/ 64] = "";

  eStripFlag flag = SEQ_FLAG_NONE;
  StripType type = STRIP_TYPE_IMAGE;
  /** The length of the contents of this strip before handles are applied. To be used with
   * #source_duration() and #source_duration_set(). */
  int len = 0;
  /**
   * Start frame of contents of strip in absolute frame coordinates.
   * For meta-strips start of first strip startdisp.
   */
  float start = 0;
  /**
   * Frame distance from content start to left handle, and from right handle to content end,
   * meaning these can be negative if hold frames are visible.
   */
  float startofs = 0, endofs = 0;
  /** Replaced by `startofs` and `endofs` in 3.3. */
  DNA_DEPRECATED float startstill_legacy = 0;
  DNA_DEPRECATED float endstill_legacy = 0;
  /** The current channel index of the strip in the timeline. */
  int channel = 0;
  /** Starting and ending points of the effect strip. Undefined for other strip types. */
  int startdisp = 0, enddisp = 0;
  float sat = 1.0f;
  float mul = 1.0f;

  /** Stream-index for movie or sound files with several streams. */
  short streamindex = 0;
  short _pad1 = {};
  /** For multi-camera source selection. */
  int multicam_source = 0;
  eStripMovieClipFlag clip_flag = SEQ_MOVIECLIP_NONE;

  StripData *data = nullptr;

  /** These ID vars should never be NULL but can be when linked libraries fail to load,
   * so check on access. */
  /* For SCENE strips. */
  struct Scene *scene = nullptr;
  /** Override scene camera. */
  struct Object *scene_camera = nullptr;
  /** View layer to render for SCENE strips. Initialized to scene's default render view layer.
   * If `strip->scene` is set, then this should not be `nullptr`! */
  char *scene_view_layer_name = nullptr;
  /** For MOVIECLIP strips. */
  struct MovieClip *clip = nullptr;
  /** For MASK strips. */
  struct Mask *mask = nullptr;

  /** Only for transition effect strips. Allows keyframing custom fade progression over time. */
  float effect_fader = 0;
  /** Moved to #SpeedControlVars::speed_fader in 3.0. */
  DNA_DEPRECATED float speed_fader_legacy = 0;

  /** Effect strip inputs (`nullptr` if not an effect strip). */
  struct Strip *input1 = nullptr, *input2 = nullptr;

  /** List of strips for meta-strips. */
  ListBaseT<Strip> seqbase = {nullptr, nullptr};
  /** List of channels for meta-strips. */
  ListBaseT<struct SeqTimelineChannel> channels = {nullptr, nullptr};

  /* List of one-way strip connections (they are required to point back to this strip). */
  ListBaseT<struct StripConnection> connections = {nullptr, nullptr};

  /** The linked "bSound" object. */
  struct bSound *sound = nullptr;
  float volume = 1.0f;

  /** Pitch ranges from -0.1 to 10, replaced in 3.3 with #Strip::speed_factor on sound strips.
   * Pan ranges from -2 to 2. */
  DNA_DEPRECATED float pitch_legacy = 0;
  float pan = 0;
  float strobe = 1.0f;

  float sound_offset = 0;
  char _pad4[4] = {};

  /** Struct pointer for effect settings. */
  void *effectdata = nullptr;

  /** Frame offset from start/end of video file content to be ignored and invisible to the VSE. */
  int anim_startofs = 0, anim_endofs = 0;

  StripBlendMode blend_mode = STRIP_BLEND_ALPHAOVER;
  float blend_opacity = 100.0f;

  StripColorTag color_tag = STRIP_COLOR_NONE;

  eStripAlphaMode alpha_mode = SEQ_ALPHA_STRAIGHT;
  char _pad2[2] = {};
  int _pad9 = {};

  /* is sfra needed anymore? - it looks like its only used in one place */
  /** Starting frame according to the timeline of the scene. */
  int sfra = 0;

  /* Multiview */
  eImageFormat_ViewsFormat views_format = {};
  char _pad3[3] = {};
  struct Stereo3dFormat *stereo3d_format = nullptr;

  struct IDProperty *prop = nullptr;
  /** System-defined custom properties storage. */
  struct IDProperty *system_properties = nullptr;

  /* Modifiers */
  ListBaseT<struct StripModifierData> modifiers = {nullptr, nullptr};

  /* Playback rate of original video file in frames per second, for movie strips only. */
  float media_playback_rate = 0;
  float speed_factor = 1.0f;

  struct SeqRetimingKey *retiming_keys = nullptr;
  int retiming_keys_num = 0;
  char _pad6[4] = {};

  seq::StripRuntime *runtime = nullptr;

#ifdef __cplusplus
  bool is_effect() const;
  int effect_num_inputs_get() const;
  bool is_effect_with_inputs() const
  {
    return this->effect_num_inputs_get() != 0;
  }

  /** Timeline frame where the content starts. Setting it will also move strip handles. */
  float content_start() const;
  void content_start_set(const Scene *scene, int timeline_frame);

  /** Timeline frame where the underlying content ends. */
  float content_end(const Scene *scene) const;

  /** Timeline frames spanned by the content after frame rate adjustment and retiming. */
  int content_duration(const Scene *scene) const;

  /**
   * Number of frames in the source before any frame rate adjustment or retiming.
   * For single-image strips and effects, this is always 1.
   */
  int source_duration() const;
  /**
   * Initialize or update the number of frames in the strip's source. Setting the source duration
   * is done when strips are first created, but can also be done to "fake" a certain duration for
   * various reasons.
   */
  void source_duration_set(int new_source_duration);

  /** Timeline frames of the handles. Setting them does not move the content. */
  int left_handle() const;
  int right_handle(const Scene *scene) const;
  void left_handle_set(const Scene *scene, int timeline_frame);
  void right_handle_set(const Scene *scene, int timeline_frame);

  /**
   * Set both left and right handles of a strip at once.
   * \note #left_frame must be less than #right_frame.
   */
  void handles_set(const Scene *scene, int left_frame, int right_frame);

  /** Frame distance from the right handle to the content end. */
  float end_offset() const;
  void end_offset_set(float new_end_offset);

  /** Set the strip's channel, clamped between 1 and #MAX_CHANNELS. */
  void channel_set(int channel);

  /**
   * Test if this strip would be rendered at the given frame.
   *
   * \return true if \a timeline_frame lies in the strip's [left_handle, right_handle) range, i.e.
   * inclusive start and exclusive end.
   */
  bool intersects_frame(const Scene *scene, int timeline_frame) const;

  /** Ratio of media playback rate to scene fps with auto playback rate set, 1.0f otherwise. */
  float source_playback_rate_factor(float scene_fps) const;

  /** Frame rate of the source media, or 0 if unsupported or it can't be loaded. */
  float source_fps(Scene *scene);

  /**
   * Sound offset rounded to whole frames, or 0 for non-sound strips.
   * This is mostly used in places where subframe data is not allowed (like re-timing key
   * positions).
   */
  int rounded_sound_offset(float scene_fps) const;
#endif
};

struct MetaStack {
  struct MetaStack *next = nullptr, *prev = nullptr;
  /**
   * The meta-strip that contains `parent_strip`. May be null (that means it is the top-most
   * strips).
   */
  Strip *old_strip = nullptr;
  Strip *parent_strip = nullptr;
  /* The startdisp/enddisp when entering the metastrip. */
  int disp_range[2] = {};
};

struct SeqTimelineChannel {
  SeqTimelineChannel *next = nullptr, *prev = nullptr;
  char name[64] = "";
  int index = 0;
  eSeqChannelFlag flag = SEQ_CHANNEL_NONE;

#ifdef __cplusplus
  bool is_locked() const
  {
    return (this->flag & SEQ_CHANNEL_LOCK) != 0;
  }
  bool is_muted() const
  {
    return (this->flag & SEQ_CHANNEL_MUTE) != 0;
  }
#endif
};

struct StripConnection {
  struct StripConnection *next = nullptr, *prev = nullptr;
  Strip *strip_ref = nullptr;
};

enum eEditingOverlayFrameFlag : uint32_t {
  SEQ_EDIT_OVERLAY_FRAME_NONE = 0,
  SEQ_EDIT_OVERLAY_FRAME_SHOW = 1,
  SEQ_EDIT_OVERLAY_FRAME_ABS = 2,
};
ENUM_OPERATORS(eEditingOverlayFrameFlag);

enum eEditingShowMissingMediaFlag : uint32_t {
  SEQ_EDIT_SHOW_NONE = 0,
  SEQ_EDIT_SHOW_MISSING_MEDIA = 1 << 0,
};
ENUM_OPERATORS(eEditingShowMissingMediaFlag);

#define STRIP_OFSBOTTOM 0.05f
#define STRIP_OFSTOP 0.95f

enum eEditingProxyStorageMode : uint32_t {
  SEQ_EDIT_PROXY_NONE = 0,
  /** Store proxies in project directory. */
  SEQ_EDIT_PROXY_DIR_STORAGE = 1,
};

enum eEditingCacheFlag : uint32_t {
  SEQ_CACHE_NONE = 0,
  SEQ_CACHE_STORE_RAW = (1 << 0),
  SEQ_CACHE_UNUSED_1 = (1 << 1), /* Was SEQ_CACHE_STORE_PREPROCESSED */
  SEQ_CACHE_UNUSED_2 = (1 << 2), /* Was SEQ_CACHE_STORE_COMPOSITE */
  SEQ_CACHE_STORE_FINAL_OUT = (1 << 3),

  /* For lookup purposes */
  SEQ_CACHE_ALL_TYPES = SEQ_CACHE_STORE_RAW | SEQ_CACHE_STORE_FINAL_OUT,

  SEQ_CACHE_UNUSED_4 = (1 << 4), /* Was SEQ_CACHE_OVERRIDE */
  SEQ_CACHE_UNUSED_5 = (1 << 5),
  SEQ_CACHE_UNUSED_6 = (1 << 6),
  SEQ_CACHE_UNUSED_7 = (1 << 7),
  SEQ_CACHE_UNUSED_8 = (1 << 8),
  SEQ_CACHE_UNUSED_9 = (1 << 9),

  SEQ_CACHE_PREFETCH_ENABLE = (1 << 10),
  SEQ_CACHE_UNUSED_11 = (1 << 11), /* Was SEQ_CACHE_DISK_CACHE_ENABLE */
};
ENUM_OPERATORS(eEditingCacheFlag);

struct Editing {
  /**
   * The current meta-strip being edited and/or viewed, may be null, in which case the top-most
   * strips are used.
   */
  Strip *current_meta_strip = nullptr;

  /** Pointer to the top-most strips. */
  ListBaseT<Strip> seqbase = {nullptr, nullptr};
  ListBaseT<MetaStack> metastack = {nullptr, nullptr};
  ListBaseT<SeqTimelineChannel> channels = {nullptr, nullptr};

  Strip *act_strip = nullptr;
  char proxy_dir[/*FILE_MAX*/ 1024] = "";

  eEditingProxyStorageMode proxy_storage = SEQ_EDIT_PROXY_NONE;

  int overlay_frame_ofs = 0, overlay_frame_abs = 0;
  eEditingOverlayFrameFlag overlay_frame_flag = SEQ_EDIT_OVERLAY_FRAME_NONE;
  rctf overlay_frame_rect = {};

  eEditingShowMissingMediaFlag show_missing_media_flag = SEQ_EDIT_SHOW_MISSING_MEDIA;
  eEditingCacheFlag cache_flag = SEQ_CACHE_PREFETCH_ENABLE | SEQ_CACHE_STORE_FINAL_OUT |
                                 SEQ_CACHE_STORE_RAW;

  seq::EditingRuntime *runtime = nullptr;

#if defined(__cplusplus) && !defined(DNA_NO_EXTERNAL_CONSTRUCTORS)
  Editing();
  ~Editing();
#endif
#ifdef __cplusplus
  /** Access currently displayed strips, from root sequence or a meta-strip. */
  ListBaseT<Strip> *current_strips();
  ListBaseT<Strip> *current_strips() const;

  /** Access currently displayed channels, from root sequence or a meta-strip. */
  ListBaseT<SeqTimelineChannel> *current_channels();
  ListBaseT<SeqTimelineChannel> *current_channels() const;

  std::optional<int> edit_point() const;
  void edit_point_set(Scene *scene, std::optional<int> frame);
#endif
};

/** \} */

/* -------------------------------------------------------------------- */
/** \name Effect Variable Structs
 * \{ */

enum eEffectWipeType : uint16_t {
  SEQ_WIPE_SINGLE,
  SEQ_WIPE_DOUBLE,
  SEQ_WIPE_IRIS,
  SEQ_WIPE_CLOCK,
};

enum eEffectSpeedControlFlags : uint32_t {
  SEQ_SPEED_NONE = 0,
  SEQ_SPEED_UNUSED_2 = 1 << 0, /* Cleared. */
  SEQ_SPEED_UNUSED_1 = 1 << 1, /* Cleared. */
  SEQ_SPEED_UNUSED_3 = 1 << 2, /* Cleared. */
  SEQ_SPEED_USE_INTERPOLATION = 1 << 3,
};
ENUM_OPERATORS(eEffectSpeedControlFlags);

enum eEffectSpeedControlType : uint32_t {
  SEQ_SPEED_STRETCH = 0,
  SEQ_SPEED_MULTIPLY = 1,
  SEQ_SPEED_LENGTH = 2,
  SEQ_SPEED_FRAME_NUMBER = 3,
};

enum eEffectTextFlags : uint8_t {
  SEQ_TEXT_NONE = 0,
  SEQ_TEXT_SHADOW = (1 << 0),
  SEQ_TEXT_BOX = (1 << 1),
  SEQ_TEXT_BOLD = (1 << 2),
  SEQ_TEXT_ITALIC = (1 << 3),
  SEQ_TEXT_OUTLINE = (1 << 4),
  SEQ_TEXT_USE_ABSOLUTE_LINE_SPACING = (1 << 5),
};
ENUM_OPERATORS(eEffectTextFlags);

enum eEffectTextAlignX : uint8_t {
  SEQ_TEXT_ALIGN_X_LEFT = 0,
  SEQ_TEXT_ALIGN_X_CENTER = 1,
  SEQ_TEXT_ALIGN_X_RIGHT = 2,
};

enum eEffectTextAnchorX : uint8_t {
  SEQ_TEXT_ANCHOR_X_LEFT = 0,
  SEQ_TEXT_ANCHOR_X_CENTER = 1,
  SEQ_TEXT_ANCHOR_X_RIGHT = 2,
};

enum eEffectTextAnchorY : uint8_t {
  SEQ_TEXT_ANCHOR_Y_TOP = 0,
  SEQ_TEXT_ANCHOR_Y_CENTER = 1,
  SEQ_TEXT_ANCHOR_Y_BOTTOM = 2,
};

enum eModTonemapType : uint32_t {
  SEQ_TONEMAP_RH_SIMPLE = 0,
  SEQ_TONEMAP_RD_PHOTORECEPTOR = 1,
};

enum ePitchMode : uint32_t {
  PITCH_MODE_SEMITONES = 0,
  PITCH_MODE_RATIO = 1,
};

enum ePitchQuality : uint32_t {
  PITCH_QUALITY_HIGH = 0,
  PITCH_QUALITY_FAST = 1,
  PITCH_QUALITY_CONSISTENT = 2,
};

struct WipeVars {
  float edgeWidth = 0, angle = 0;
  short forward = 0;
  eEffectWipeType wipetype = SEQ_WIPE_SINGLE;
};

struct GlowVars {
  /** Minimum intensity to trigger a glow. */
  float fMini = 0.25f;
  float fClamp = 1.0f;
  /** Amount to multiply glow intensity. */
  float fBoost = 0.5f;
  /** Radius of glow blurring. */
  float dDist = 3.0f;
  int dQuality = 3;
  /** SHOW/HIDE glow buffer. */
  int bNoComp = 0;
};

/* Removed in 5.0. Only used in versioning and blend reading. */
struct TransformVarsLegacy {
  float ScalexIni = {};
  float ScaleyIni = {};
  float xIni = 0;
  float yIni = 0;
  float rotIni = 0;
  int percent = 0;
  int interpolation = 0;
  /** Preserve aspect/ratio when scaling. */
  int uniform_scale = 0;
};

struct SolidColorVars {
  float col[3] = {0.5, 0.5, 0.5};
  int width = 1;
  int height = 1;
};

struct SpeedControlVars {
  DNA_DEFINE_CXX_METHODS(SpeedControlVars)

  float *frameMap = nullptr;
  /** Replaced by `speed_fader_*` fields in 3.0. */
  DNA_DEPRECATED float globalSpeed_legacy = 0;
  eEffectSpeedControlFlags flags = SEQ_SPEED_NONE;

  eEffectSpeedControlType speed_control_type = SEQ_SPEED_STRETCH;

  float speed_fader = 1.0f;
  float speed_fader_length = 0;
  float speed_fader_frame_number = 0;
};

struct GaussianBlurVars {
  float size_x = 9.0f;
  float size_y = 9.0f;
};

struct TextVars {
  DNA_DEFINE_CXX_METHODS(TextVars)

  char *text_ptr = nullptr;
  /**
   * Text length in bytes, not including terminating zero
   * (The `strlen` of text).
   */
  int text_len_bytes = 0;
  char _pad2[4] = {};

  struct VFont *text_font = nullptr;
  int text_blf_id = -1;
  float text_size = 60.0f;
  float space_line = 1.0f;
  float abs_space_line = 60.0f;
  float color[4] = {1.0, 1.0, 1.0, 1.0};
  float shadow_color[4] = {0.0, 0.0, 0.0, 0.7};
  float box_color[4] = {0.2, 0.2, 0.2, 0.7};
  float outline_color[4] = {0.0, 0.0, 0.0, 0.7};
  float loc[2] = {0.5, 0.5};
  float wrap_width = 1.0f;
  float box_margin = 0.01f;
  float box_roundness = 0;
  float shadow_angle = DEG2RADF(65.0f);
  float shadow_offset = 0.04f;
  float shadow_blur = 0;
  float outline_width = 0.05f;
  eEffectTextFlags flag = SEQ_TEXT_NONE;
  eEffectTextAlignX align = SEQ_TEXT_ALIGN_X_CENTER;
  char _pad[2] = {};

  /** Offsets in characters (unicode code-points) for #TextVars::text_ptr. */
  int cursor_offset = 0;
  int selection_start_offset = 0;
  int selection_end_offset = 0;

  /** Replaced by `anchor_y` in 4.4. */
  DNA_DEPRECATED char align_y_legacy = 0;

  eEffectTextAnchorX anchor_x = SEQ_TEXT_ANCHOR_X_CENTER;
  eEffectTextAnchorY anchor_y = SEQ_TEXT_ANCHOR_Y_CENTER;
  char _pad1[1] = {};
  seq::TextVarsRuntime *runtime = nullptr;

  /* Fixed size text buffer, only exists for forward/backward compatibility.
   * #TextVars::text_ptr and #TextVars::text_len_bytes are used for full text. */
  char text_legacy[512] = "";

  /** UI textbox state. */
  TextboxState textbox_state;
};

#define STRIP_FONT_NOT_LOADED -2

struct ColorMixVars {
  StripBlendMode blend_effect = STRIP_BLEND_OVERLAY;
  /** Blend factor [0.0f, 1.0f]. */
  float factor = 1.0f;
};

struct CompositorEffectVars {
  struct bNodeTree *node_group = nullptr;
  struct IDProperty *system_properties = nullptr;
};

/** \} */

/* -------------------------------------------------------------------- */
/** \name Strip Modifiers
 * \{ */

enum eStripModifierType : uint32_t {
  eSeqModifierType_None = 0,
  eSeqModifierType_ColorBalance = 1,
  eSeqModifierType_Curves = 2,
  eSeqModifierType_HueCorrect = 3,
  eSeqModifierType_BrightContrast = 4,
  eSeqModifierType_Mask = 5,
  eSeqModifierType_WhiteBalance = 6,
  eSeqModifierType_Tonemap = 7,
  eSeqModifierType_SoundEqualizer = 8,
  eSeqModifierType_Compositor = 9,
  eSeqModifierType_Pitch = 10,
  eSeqModifierType_Echo = 11,
  eSeqModifierType_Compressor = 12,
  /* Keep last. */
  NUM_STRIP_MODIFIER_TYPES,
};

enum eStripModifierFlag : uint32_t {
  STRIP_MODIFIER_FLAG_NONE = 0,
  STRIP_MODIFIER_FLAG_MUTE = (1 << 0),
  STRIP_MODIFIER_FLAG_EXPANDED = (1 << 1),
  STRIP_MODIFIER_FLAG_ACTIVE = (1 << 2),
  STRIP_MODIFIER_FLAG_SHOW_PREVIEW = (1 << 3),
};
ENUM_OPERATORS(eStripModifierFlag);

enum eModMaskInput : uint32_t {
  STRIP_MASK_INPUT_STRIP = 0,
  STRIP_MASK_INPUT_ID = 1,
};

enum eModMaskTime : uint32_t {
  /* Mask animation will be remapped relative to the strip start frame. */
  STRIP_MASK_TIME_RELATIVE = 0,
  /* Global (scene) frame number will be used to access the mask. */
  STRIP_MASK_TIME_ABSOLUTE = 1,
};

enum SequencerCompositorModifierFlag : uint8_t {
  SEQ_COMP_MOD_NONE = 0,
  SEQ_COMP_MOD_HIDE_DATABLOCK_SELECTOR = (1 << 0),
};
ENUM_OPERATORS(SequencerCompositorModifierFlag);

struct StripModifierData {
  struct StripModifierData *next = nullptr, *prev = nullptr;
  eStripModifierType type = eSeqModifierType_None;
  eStripModifierFlag flag = STRIP_MODIFIER_FLAG_NONE;
  char name[/*MAX_NAME*/ 64] = "";

  /* Mask input, either strip or mask ID. */
  eModMaskInput mask_input_type = STRIP_MASK_INPUT_STRIP;
  eModMaskTime mask_time = STRIP_MASK_TIME_RELATIVE;

  struct Strip *mask_strip = nullptr;
  struct Mask *mask_id = nullptr;

  int persistent_uid = 0;
  /**
   * Bits that can be used for open-states of layout panels in the modifier.
   */
  uint16_t layout_panel_open_flag = 0;
  uint16_t ui_expand_flag = 0;

  struct IDProperty *system_properties = nullptr;

  blender::seq::StripModifierDataRuntime *runtime = nullptr;

#ifdef __cplusplus
  bool is_type_sound() const;
#endif
};

struct ColorBalanceModifierData {
  StripModifierData modifier;

  StripColorBalance color_balance;
  float color_multiply = 1.0f;
};

struct CurvesModifierData {
  StripModifierData modifier;

  struct CurveMapping curve_mapping;
};

struct HueCorrectModifierData {
  StripModifierData modifier;

  struct CurveMapping curve_mapping;
};

struct BrightContrastModifierData {
  StripModifierData modifier;

  float bright = 0;
  float contrast = 0;
};

struct SequencerMaskModifierData {
  StripModifierData modifier;
};

struct WhiteBalanceModifierData {
  StripModifierData modifier;

  float white_value[3] = {1.0f, 1.0f, 1.0f};
  char _pad[4] = {};
};

struct SequencerTonemapModifierData {
  StripModifierData modifier;

  /* Same as tone-map compositor node. */
  float key = 0.18f, offset = 1.0f, gamma = 1.0f;
  float intensity = 0, contrast = 0, adaptation = 1.0f, correction = 0;
  eModTonemapType type = SEQ_TONEMAP_RD_PHOTORECEPTOR;
};

struct SequencerCompositorModifierData {
  StripModifierData modifier;

  SequencerCompositorModifierFlag flag = SEQ_COMP_MOD_NONE;
  char _pad[7] = {};

  struct bNodeTree *node_group = nullptr;
};

/** \} */

/* -------------------------------------------------------------------- */
/** \name Sound Modifiers
 * \{ */

struct EQCurveMappingData {
  struct EQCurveMappingData *next = nullptr, *prev = nullptr;
  struct CurveMapping curve_mapping;
};

struct SoundEqualizerModifierData {
  StripModifierData modifier;
  ListBaseT<EQCurveMappingData> graphics = {nullptr, nullptr};
};

struct PitchModifierData {
  StripModifierData modifier;
  ePitchMode mode = PITCH_MODE_SEMITONES;
  int semitones = 0;
  int cents = 0;
  float ratio = 1.0f;
  char preserve_formant = 0;
  char _pad[3] = {};
  ePitchQuality quality = PITCH_QUALITY_HIGH;
};

struct EchoModifierData {
  StripModifierData modifier;
  float delay = 1.0f;
  float feedback = 0.5f;
  float mix = 0.5f;
  char _pad[4] = {};
};

struct CompressorModifierData {
  StripModifierData modifier;
  float threshold = -16.0f;
  float ratio = 3.0f;
  float knee = 15.0f;
  float attack = 0.006f;
  float release = 0.44f;
  float makeup_gain = 0.0f;
};

/** \} */

}  // namespace blender
