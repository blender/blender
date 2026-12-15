/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup blf
 */

#pragma once

#include <optional>

#include "BLF_enums.hh"

#include "BLI_array.hh"
#include "BLI_bounds_types.hh"
#include "BLI_compiler_attrs.hh"
#include "BLI_function_ref.hh"
#include "BLI_math_vector_types.hh"
#include "BLI_string_ref.hh"
#include "BLI_sys_types.hh"
#include "BLI_vector.hh"

#include "DNA_listBase.h"
#include "DNA_vec_types.h"

namespace blender {

/** Name of sub-directory inside #BLENDER_DATAFILES that contains font files. */
#define BLF_DATAFILES_FONTS_DIR "fonts"

/** File name of the default variable-width font. */
#define BLF_DEFAULT_PROPORTIONAL_FONT "Inter.woff2"

/** File name of the default fixed-pitch font. */
#define BLF_DEFAULT_MONOSPACED_FONT "DejaVuSansMono.woff2"

struct Nurb;
struct ResultBLF;
struct rcti;
struct rctf;

namespace ocio {
class ColorSpace;
}  // namespace ocio
using ColorSpace = ocio::ColorSpace;

/**
 * Text style: everything that affects glyph shapes and text layout.
 */
struct BLFStyle {
  int fontid = -1;
  /** Size in pixels, with any interface scale already applied. */
  float size = 0.0f;
  /** Weight class: 100 (Thin) - 400 (Normal) - 900 (Heavy). Zero uses the font default. */
  int weight = 0;
  /** Text style options. */
  FontFlags flags = BLF_NONE;
  /** Wrap width in pixels with #BLF_WORD_WRAP, -1 for no limit. */
  int wrap_width = -1;
  BLFWrapMode wrap_mode = BLFWrapMode::Minimal;
};

/**
 * Parameters for drawing text, that do not affect layout.
 */
struct BLFDrawParams {
  float3 position = float3(0.0f);
  /** sRGB color with straight alpha. */
  float4 color = float4(1.0f);

  FontShadowType shadow = FontShadowType::None;
  int2 shadow_offset = int2(0);
  float4 shadow_color = float4(0.0f, 0.0f, 0.0f, 1.0f);

  /** Rotation in radians. Only for GPU drawing. */
  float angle = 0.0f;
  /** Scale. Only for GPU drawing. */
  float3 aspect = float3(1.0f);
  /** Skip glyphs not fully inside this rectangle. Only for GPU drawing. */
  std::optional<rcti> clip_rect;
};

/**
 * Image buffer to draw text into, with either 4 (RGBA) or 1 (grayscale) channels.
 * For grayscale, the red channel of the color is used.
 */
struct BLFBuffer {
  /** Scene linear float pixels. */
  float *float_data = nullptr;
  /** Byte pixels in #colorspace, sRGB if not set. */
  uchar *byte_data = nullptr;
  int2 size = int2(0);
  int channels = 4;
  const ColorSpace *colorspace = nullptr;
};

/**
 * Dimensions of a font at a size, see #BLF_metrics.
 */
struct BLFMetrics {
  /** Positive distance from the baseline to the top of typical capitals. */
  int ascender = 0;
  /** Negative distance from the baseline to the bottom of letters like `gjpqy`. */
  int descender = 0;
  /** Distance between baselines of consecutive lines. */
  int line_height = 0;
  /** Maximum horizontal advance of all glyphs. */
  int max_advance = 0;
  /** Width of a character column for monospaced text. */
  float fixed_width = 0.0f;
  /**
   * Bounds enclosing all glyphs, relative to the origin and baseline. Expect negative
   * values, as glyphs can extend below the baseline and left of the origin. These are set
   * in the font file rather than computed from the glyphs, so it is usually better to
   * measure the actual text instead.
   */
  rctf bounds = {0.0f, 0.0f, 0.0f, 0.0f};
};

/**
 * Result of drawing/evaluating the string
 */
struct ResultBLF {
  /**
   * Number of lines drawn when #BLF_WORD_WRAP is enabled (both wrapped and `\n` newline).
   */
  int lines;
  /**
   * The 'cursor' position on completion (ignoring character boundbox).
   */
  int width;
};

/* -------------------------------------------------------------------- */
/** \name Fonts
 *
 * Loading fonts and the functions taking a #BLFStyle are thread-safe. The font must stay
 * loaded while in use. GPU drawing is limited to the main thread.
 * \{ */

int BLF_init();
void BLF_exit();

void BLF_cache_clear();

/**
 * Optional cache flushing function, called before #blf_batch_draw.
 */
void BLF_cache_flush_set_fn(void (*cache_flush_fn)());

/**
 * Loads a font, or returns an already loaded font and increments its reference count.
 * Each load must be matched by an unload.
 */
int BLF_load(const char *filepath) ATTR_WARN_UNUSED_RESULT ATTR_NONNULL(1);
/**
 * Same as #BLF_load, for a font in memory. Fonts are identified by the memory pointer,
 * which must remain valid while the font is loaded.
 * \param name: Only used for error messages.
 */
int BLF_load_mem(const char *name, const unsigned char *mem, int mem_size) ATTR_WARN_UNUSED_RESULT
    ATTR_NONNULL(1, 2);

bool BLF_is_loaded_id(int fontid) ATTR_WARN_UNUSED_RESULT;

/**
 * Decreases font reference count, if it reaches zero the font is unloaded.
 * Returns true if font got unloaded.
 */
bool BLF_unload(int fontid);

[[nodiscard]] char *BLF_display_name_from_file(const char *filepath) ATTR_MALLOC ATTR_NONNULL(1);

[[nodiscard]] char *BLF_display_name_from_id(int fontid) ATTR_MALLOC;

/**
 * Get the metrics needed for the initial sizing of text objects.
 */
bool BLF_get_vfont_metrics(int fontid, float *ascend_ratio, float *em_ratio, float *scale);

#define BLF_VFONT_METRICS_SCALE_DEFAULT float(1.0 / 1000.0)
#define BLF_VFONT_METRICS_EM_RATIO_DEFAULT 1.0f
#define BLF_VFONT_METRICS_ASCEND_RATIO_DEFAULT 0.8f

/**
 * Convert a character's outlines into curves.
 * \return success if the character was found and converted.
 */
bool BLF_character_to_curves(int fontid,
                             unsigned int unicode,
                             ListBaseT<Nurb> *nurbsbase,
                             const float scale,
                             bool use_fallback,
                             float *r_advance,
                             rctf *r_bounds);

/**
 * Check if font supports a particular glyph.
 */
bool BLF_has_glyph(int fontid, unsigned int unicode) ATTR_WARN_UNUSED_RESULT;

/**
 * \return the font's default design weight (100-900).
 */
int BLF_default_weight(int fontid) ATTR_WARN_UNUSED_RESULT;

/**
 * \return true if the font has a variable (multiple master) weight axis.
 */
bool BLF_has_variable_weight(int fontid) ATTR_WARN_UNUSED_RESULT;

/** \} */

/* -------------------------------------------------------------------- */
/** \name Drawing
 * \{ */

/**
 * Batch draw-calls together as long as
 * the model-view matrix and the font remain unchanged.
 */
void BLF_batch_draw_begin();
void BLF_batch_draw_flush();
void BLF_batch_draw_end();

/* Discard any batching in process and restart.
 * Only used as a workaround for glitchy driver sync. */
void BLF_batch_discard();

void BLF_draw(const BLFStyle &style,
              const BLFDrawParams &params,
              StringRef str,
              ResultBLF *r_info = nullptr);
/**
 * Use fixed column width, but an UTF8 character may occupy multiple columns.
 * \return The number of columns.
 */
int BLF_draw_mono(const BLFStyle &style,
                  const BLFDrawParams &params,
                  StringRef str,
                  int char_width,
                  int tab_columns);

/**
 * Draw the string into an image buffer. Thread-safe.
 */
void BLF_draw_buffer(const BLFStyle &style,
                     const BLFDrawParams &params,
                     const BLFBuffer &buffer,
                     StringRef str,
                     ResultBLF *r_info = nullptr);

/**
 * \param color: Icon color, white when null.
 */
void BLF_draw_svg_icon(uint icon_id,
                       float x,
                       float y,
                       float size,
                       const float color[4] = nullptr,
                       float outline_alpha = 1.0f,
                       bool multicolor = false,
                       FunctionRef<void(std::string &)> edit_source_cb = nullptr);

Array<uchar> BLF_svg_icon_bitmap(uint icon_id,
                                 float size,
                                 int *r_width,
                                 int *r_height,
                                 bool multicolor = false,
                                 FunctionRef<void(std::string &)> edit_source_cb = nullptr);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Measuring
 * \{ */

/**
 * Bounding box of the string, without position applied.
 */
void BLF_boundbox(const BLFStyle &style, StringRef str, rcti *r_box, ResultBLF *r_info = nullptr)
    ATTR_NONNULL(3);

/**
 * Width of the string bounding box.
 *
 * \note May be zero, see #BLF_width_and_height.
 */
float BLF_width(const BLFStyle &style,
                StringRef str,
                ResultBLF *r_info = nullptr) ATTR_WARN_UNUSED_RESULT;
/**
 * Height of the string bounding box.
 *
 * \note May be zero, see #BLF_width_and_height.
 */
float BLF_height(const BLFStyle &style,
                 StringRef str,
                 ResultBLF *r_info = nullptr) ATTR_WARN_UNUSED_RESULT;
/**
 * Width and height of the string bounding box.
 *
 * \note May be zero for non-empty strings, depending on the font (see: #167687).
 * \note Blank-space (empty glyphs) have no height.
 */
void BLF_width_and_height(const BLFStyle &style, StringRef str, float *r_width, float *r_height)
    ATTR_NONNULL(3, 4);

/**
 * Get the string byte offset that fits within a given width.
 */
size_t BLF_width_to_strlen(const BLFStyle &style, StringRef str, float width, float *r_width)
    ATTR_WARN_UNUSED_RESULT;
/**
 * Same as #BLF_width_to_strlen but search from the string end.
 */
size_t BLF_width_to_rstrlen(const BLFStyle &style, StringRef str, float width, float *r_width)
    ATTR_WARN_UNUSED_RESULT;

/**
 * Split the string into lines that fit within the given width.
 */
Vector<StringRef> BLF_string_wrap(const BLFStyle &style,
                                  StringRef str,
                                  int max_pixel_width,
                                  BLFWrapMode mode = BLFWrapMode::Minimal);

/**
 * Call \a callback for each character, and once more for the null terminator at the end.
 */
void BLF_info_foreach_glyph(
    const BLFStyle &style,
    StringRef str,
    FunctionRef<void(int index, size_t byte_offset, int byte_len, int advance_x)> callback);

/**
 * Get the byte offset within a string, selected by mouse at a horizontal location.
 */
size_t BLF_str_offset_from_cursor_position(const BLFStyle &style,
                                           StringRef str,
                                           int location_x) ATTR_WARN_UNUSED_RESULT;

/**
 * Return bounds of the glyph rect at the string offset.
 */
bool BLF_str_offset_to_glyph_bounds(const BLFStyle &style,
                                    const char *str,
                                    size_t str_offset,
                                    rcti *r_glyph_bounds) ATTR_NONNULL(2, 4);

/**
 * Return left edge of text cursor (caret), given a character offset and cursor width.
 */
int BLF_str_offset_to_cursor(const BLFStyle &style,
                             StringRef str,
                             size_t str_offset,
                             int cursor_width);

/**
 * Return bounds of selection boxes. There is just one normally but there could
 * be more for multi-line and when containing text of differing directions.
 */
Vector<Bounds<int>> BLF_str_selection_boxes(const BLFStyle &style,
                                            StringRef str,
                                            size_t sel_start,
                                            size_t sel_length);

/**
 * Dimensions of the font at the style size, independent of the text.
 */
BLFMetrics BLF_metrics(const BLFStyle &style) ATTR_WARN_UNUSED_RESULT;

/** \} */

/* `blf_thumbs.cc` */

/**
 * This function is used for generating thumbnail previews.
 */
bool BLF_thumb_preview(const char *filepath, unsigned char *buf, int w, int h, int channels)
    ATTR_NONNULL();

/* `blf_default.cc` */

/**
 * Default style for interface text: font, size in points without interface scale,
 * and flags like hinting from the preferences. Along with the monospaced font used with it.
 * Takes over the references to both fonts, releasing those of the previous default.
 */
void BLF_default_style_set(const BLFStyle &style, int mono_fontid);
/**
 * Default style with interface scale applied. The font is -1 when not set.
 */
BLFStyle BLF_default_style();
/**
 * Same as #BLF_default_style, with the monospaced interface font at its default weight.
 */
BLFStyle BLF_default_mono_style();

/* `blf_font_default.cc` */

/**
 * Built-in proportional and monospaced fonts. These are loaded on first use and remain
 * loaded until #BLF_exit, so they can be used without loading and unloading. Thread-safe.
 */
int BLF_builtin_font();
int BLF_builtin_mono_font();

/** Load the built-in fonts, adding a reference that must be released with #BLF_unload. */
int BLF_load_default();
int BLF_load_mono_default();
/** Load fonts used as fallback for missing glyphs, kept until #BLF_exit. */
void BLF_load_font_stack();

}  // namespace blender
