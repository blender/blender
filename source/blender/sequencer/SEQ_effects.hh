/* SPDX-FileCopyrightText: 2004 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "DNA_sequence_types.h"
#include "DNA_vec_types.h"

#include "BLI_math_vector_types.hh"
#include "BLI_mutex.hh"
#include "BLI_vector.hh"

#include <mutex>

namespace blender {

/** \file
 * \ingroup sequencer
 */

struct Main;
struct Scene;
struct Strip;
struct VFont;

namespace seq {

struct RenderData;

void effect_ensure_initialized(Strip *strip);
void effect_free(Strip *strip);

void compositor_effect_nodes_update_interface(Main &bmain, Scene &sequencer_scene, Strip &strip);

/**
 * For a compositor strip, compute per-input usage of the node group:
 * whether input is used and whether it should be displayed in the UI.
 */
void compositor_effect_nodes_input_usages(const Scene &sequencer_scene,
                                          Strip &strip,
                                          Vector<bool> &r_used,
                                          Vector<bool> &r_visible);

/* Returns the minimum number of inputs needed by the effect type.
 * Note: some effects (compositor) will return zero; they can
 * take variable number of inputs. */
int effect_type_get_min_num_inputs(StripType type);
bool strip_type_is_effect(StripType type);
bool effect_is_transition(StripType type);

void effect_text_font_set(Strip *strip, VFont *font);
bool effects_can_render_text(const Strip *strip);
void text_effect_update_runtime(const RenderData *context, TextVars &text, const int2 image_size);
/**
 * Adjust properties stored relative to the image size so that the text box exactly fills an image
 * of \a new_size, which was previously laid out against an image of \a old_size.
 */
void text_effect_adjust_relative(TextVars &text, const int2 old_size, const int2 new_size);
int text_effect_font_get(TextVars &text);
std::recursive_mutex &text_runtime_mutex_get();

struct CharInfo {
  /** Character offset within text buffer. */
  int index = 0;
  /** Byte offset within text buffer. */
  int offset = 0;
  /** Size of the character in bytes. */
  int byte_length = 0;
  /** Pixel offset of character origin. */
  float2 position{0.0f, 0.0f};
  /** FreeType pixel offset for drawing next character after this one. */
  int advance_x = 0;
  /** Indicate that the next character after this one should be on a new line. */
  bool do_wrap = false;
};

struct LineInfo {
  Vector<CharInfo> characters;
  /** Pixel width. */
  int width;
};

struct TextVarsRuntime {
  Vector<LineInfo> lines;

  int2 image_size;
  rcti text_boundbox; /* Bound-box used for box drawing and selection. */
  int line_height;
  int font_descender;
  int character_count;
  /** Font ID and size in pixels, see #text_effect_font_style. */
  int font;
  float font_size;
};

}  // namespace seq
}  // namespace blender
