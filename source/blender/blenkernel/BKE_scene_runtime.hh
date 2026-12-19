/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>

#include "BKE_compositor.hh"
#include "BKE_sound_types.hh"

#include "BLI_array.hh"
#include "BLI_bounds_types.hh"
#include "BLI_mutex.hh"
#include "BLI_set.hh"
#include "BLI_utility_mixins.hh"
#include "BLI_vector.hh"

#include "DNA_listBase.h"

namespace blender {

struct Depsgraph;
struct Image;
struct RenderSlot;

namespace nodes::eval_log {
class NodesEvalLog;
}  // namespace nodes::eval_log

namespace bke {

/* Runtime data specific to the compositing trees. */
class CompositorRuntime {
 public:
  /* A nodes log of the last compositor evaluation. */
  std::unique_ptr<nodes::eval_log::NodesEvalLog> nodes_evaluation_log;
  /* Cached data for the interactive compositor. */
  bke::compositor::Cache cache;
  /* A dependency graph used for interactive compositing. This is initialized the first time it is
   * needed, and then kept persistent for the lifetime of the scene. This is done to allow the
   * compositor to track changes to resources its uses as well as reduce the overhead of creating
   * the dependency graph every time it executes. */
  Depsgraph *preview_depsgraph = nullptr;

  ~CompositorRuntime();
};

/* Runtime data specific to the sequencer, e.g. when using scene strips. */
class SequencerRuntime {
 public:
  Depsgraph *depsgraph = nullptr;

  ~SequencerRuntime();
};

struct RenderSlotCacheWrite;
struct RenderSlotOutputSettings;

/* Render slots shown in the Render Viewer, see #BKE_render_slots.hh. */
class RenderSlots {
 public:
  ListBaseT<RenderSlot> list;
  int active = 0;
  /* The renderer holds the result of the active slot, for render threads to test. */
  std::atomic<bool> active_in_renderer = false;
  /* Cache file of the renderer's result, written in the background. */
  std::shared_ptr<RenderSlotCacheWrite> renderer_cache_write;
  /* Lock for reading pass pixels of cached slots on demand. */
  Mutex read_pass_buffer_mutex;

  /* Settings to show animation output files. Some scene settings are cached here after an
   * animation render, so that even if you e.g. change the output path it continues reading
   * from the old path until another animation render is done. */
  std::unique_ptr<RenderSlotOutputSettings> output_settings;

  /* Show animation output slot after the current render completes. */
  bool show_animation_after_render = false;

  RenderSlots();
  ~RenderSlots();

  /* Swap all slots and their state, except the mutex. */
  void swap(RenderSlots &other);
};

/* Audio runtime data. */
struct SoundAnimationUse;
struct SoundRecording;

enum class AudioAnimationWriteState {
  Normal,
  Bake,
};

enum class AudioAnimationCacheType {
  None,
  Automatic,
  Explicit,
};

struct SceneAudioRuntime {
  AUD_Sequence sound_scene;
  AUD_Handle playback_handle;
  AUD_Handle sound_scrub_handle;
  Set<AUD_SequenceEntry> speaker_handles;
  bool volume_update_needed = false;
  /* Set by the depsgraph when an input to this evaluated #Scene's animation cache changes. */
  bool animation_cache_dirty = true;
  /* Controls how evaluated audio updates write to Audaspace. */
  AudioAnimationWriteState animation_write_state = AudioAnimationWriteState::Normal;
  /* Automatic caches only contain directly evaluable animation. Explicit caches can also contain
   * dependency-driven values and can satisfy automatic requests while clean and compatible. */
  AudioAnimationCacheType animation_cache_type = AudioAnimationCacheType::None;
  /* Identity of the frame-change handler lists associated with the current audio cache state.
   * An empty value means that no frame-change handlers were present. */
  std::optional<uint64_t> animation_cache_frame_change_handlers_hash;
  /* Inclusive frame ranges currently stored in the evaluated Scene's audio cache, sorted and
   * separated by frames that are not stored. */
  Vector<Bounds<int>> cached_animation_frames;
  /* Audio state of rendered frames that isn't stored per frame, see
   * #BKE_sound_recording_ensure. Owned by the readers of the render's audio. */
  std::weak_ptr<SoundRecording> recording;
  /* Held by readers of the audio animation that don't lock the audio device, see
   * #BKE_sound_audio_animation_use. */
  std::weak_ptr<SoundAnimationUse> animation_use;
};

/**
 * Ring buffer of recent frame timestamps, used to display the playback frame-rate.
 * FPS is `(samples - 1) / (newest - oldest)`, see #ED_scene_fps_average_calc.
 *
 * \note Stores timestamps rather than per-sample rates on purpose: averaging `1/interval`
 * is biased by short intervals and spikes during uneven timer cadence.
 */
struct SceneFrameRateInfo {
  /** When the target FPS is not a whole number. */
  bool fps_target_is_fractional = false;

  /** The target FPS, use to reset on change. */
  float fps_target = 0.0f;
  /** Final result, ignore when -1.0. */
  float fps_average = -1.0f;

  int times_index = 0;
  /** Number of `times` set, never exceeds `times.size()`. */
  int times_num_set = 0;

  Array<double, 8> times;
};

class SceneRuntime : NonCopyable, NonMovable {
 public:
  CompositorRuntime compositor;
  SequencerRuntime sequencer;
  SceneAudioRuntime audio;

  RenderSlots render_slots;

  /* Images shown in Render Viewer editor, runtime only and not in Main. */
  Image *render_image = nullptr;
  Image *viewer_image = nullptr;

  /** Info used for presenting playback frame-rate info to the user. */
  std::unique_ptr<SceneFrameRateInfo> fps_info;

  ~SceneRuntime();
};

}  // namespace bke
}  // namespace blender
