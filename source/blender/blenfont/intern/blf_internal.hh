/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup blf
 */

#pragma once

#include <atomic>

#include "BLF_enums.hh"

#include "BLI_array.hh"
#include "BLI_bounds_types.hh"
#include "BLI_function_ref.hh"
#include "BLI_mutex.hh"
#include "BLI_string_ref.hh"
#include "BLI_vector.hh"

#include "DNA_listBase.h"

namespace blender {

struct BLFMetrics;
struct BLFStyle;
struct DrawBLF;
struct FontBLF;
enum FontPropertyFlagsBLF : int;
struct FontBufInfoBLF;
struct GlyphBLF;
struct GlyphCacheBLF;
struct GlyphStyleBLF;
struct Nurb;
struct ResultBLF;
struct rcti;
struct rctf;

/**
 * Max number of FontBLFs in memory. Every font has a glyph cache per style,
 * so the same font does not need to be loaded multiple times for different sizes.
 */
#define BLF_MAX_FONT 64

/**
 * If enabled, glyphs positions are on 64ths of a pixel. Disabled, they are on whole pixels.
 */
#define BLF_SUBPIXEL_POSITION

/**
 * If enabled, glyphs are rendered at multiple horizontal sub-pixel positions.
 */
#define BLF_SUBPIXEL_AA

/** Maximum number of opened FT_Face objects managed by cache. 0 is default of 2. */
#define BLF_CACHE_MAX_FACES 8
/** Maximum number of opened FT_Size objects managed by cache. 0 is default of 4 */
#define BLF_CACHE_MAX_SIZES 16
/** Maximum number of bytes to use for cached data nodes. 0 is default of 200,000. */
#define BLF_CACHE_BYTES 0x100000

/**
 * Offset from icon id to Unicode Supplementary Private Use Area-B,
 * added with Unicode 2.0. 65,536 code-points at U+100000..U+10FFFF.
 */
#define BLF_ICON_OFFSET 0x100000L

/**
 * We assume square pixels at a fixed DPI of 72, scaling only the size. Therefore
 * font size = points = pixels, i.e. a size of 20 will result in a 20-pixel EM square.
 * Although we could use the actual monitor DPI instead, we would then have to scale
 * the size to cancel that out. Other libraries like Skia use this same fixed value.
 */
#define BLF_DPI 72

/** Font array. */
extern FontBLF *global_font[BLF_MAX_FONT];

/**
 * Fonts of the default stack used as fallback for missing glyphs, in load order and
 * terminated by null. These keep a reference until #BLF_exit, so any thread can read
 * them without locking.
 */
extern std::atomic<FontBLF *> global_fallback_font[BLF_MAX_FONT];

/**
 * Lock for all access to the FreeType library, cache manager and font faces.
 * When also locking #FontBLF::glyph_cache_mutex, that must be locked first.
 */
std::unique_lock<Mutex> blf_ft_lock();

void blf_batch_draw_begin(FontBLF *font, const DrawBLF &draw);
void blf_batch_draw();

/**
 * Some font have additional file with metrics information,
 * in general, the extension of the file is: `.afm` or `.pfm`
 */
char *blf_dir_metrics_search(const char *filepath);

int blf_font_init();
void blf_font_exit();

/**
 * Return glyph id from char-code. Requires #blf_ft_lock.
 */
uint blf_get_char_index(FontBLF *font, uint charcode);

/**
 * Create an FT_Face for this font if not already existing. Requires #blf_ft_lock.
 */
bool blf_ensure_face(FontBLF *font);

/**
 * Load a font like #BLF_load, with properties that are set when the font is newly created.
 * An already loaded font keeps its properties, except that #BLF_DEFAULT always adds it to
 * #global_fallback_font. That reference must then be kept until #BLF_exit.
 */
int blf_load_ex(const char *filepath, FontPropertyFlagsBLF flags);
/** Add a reference to a loaded font, released with #BLF_unload. */
void blf_add_reference(int fontid);

/** Clear references to the built-in fonts and default style, as all fonts are freed. */
void blf_font_default_exit();
void blf_default_style_exit();

/** Round size to the 64ths of a pixel used by FreeType. */
float blf_size_round(float size);
GlyphStyleBLF blf_glyph_style(const FontBLF *font, const BLFStyle &style);

/** Convert the sRGB #FontBufInfoBLF::col_init to the buffer color spaces. */
void blf_buffer_color_init(FontBufInfoBLF &buf_info);

FontBLF *blf_font_new_from_filepath(const char *filepath, FontPropertyFlagsBLF flags);
FontBLF *blf_font_new_from_mem(const char *mem_name, const unsigned char *mem, size_t mem_size);

/* Functions below with #BLF_WORD_WRAP support handle the wrapping internally. */

void blf_font_draw(FontBLF *font,
                   const BLFStyle &style,
                   const DrawBLF &draw,
                   const char *str,
                   size_t str_len,
                   ResultBLF *r_info);

/**
 * \param outline_alpha: Alpha value between 0 and 1.
 */
void blf_draw_svg_icon(FontBLF *font,
                       const DrawBLF &draw,
                       uint icon_id,
                       float size,
                       float outline_alpha = 1.0f,
                       bool multicolor = false,
                       FunctionRef<void(std::string &)> edit_source_cb = nullptr);

Array<uchar> blf_svg_icon_bitmap(FontBLF *font,
                                 uint icon_id,
                                 float size,
                                 int *r_width,
                                 int *r_height,
                                 bool multicolor = false,
                                 FunctionRef<void(std::string &)> edit_source_cb = nullptr);

Vector<StringRef> blf_font_string_wrap(
    FontBLF *font, const BLFStyle &style, StringRef str, int max_pixel_width, BLFWrapMode mode);

/**
 * Use fixed column width, but an UTF8 character may occupy multiple columns.
 */
int blf_font_draw_mono(FontBLF *font,
                       const BLFStyle &style,
                       const DrawBLF &draw,
                       const char *str,
                       size_t str_len,
                       int char_width,
                       int tab_columns);
void blf_font_draw_buffer(FontBLF *font,
                          const BLFStyle &style,
                          const DrawBLF &draw,
                          const FontBufInfoBLF &buf_info,
                          const char *str,
                          size_t str_len,
                          ResultBLF *r_info);
size_t blf_font_width_to_strlen(FontBLF *font,
                                const BLFStyle &style,
                                const char *str,
                                size_t str_len,
                                int width,
                                int *r_width);
size_t blf_font_width_to_rstrlen(FontBLF *font,
                                 const BLFStyle &style,
                                 const char *str,
                                 size_t str_len,
                                 int width,
                                 int *r_width);
void blf_font_boundbox(FontBLF *font,
                       const BLFStyle &style,
                       const char *str,
                       size_t str_len,
                       rcti *r_box,
                       ResultBLF *r_info);
BLFMetrics blf_font_metrics(FontBLF *font, const BLFStyle &style);

[[nodiscard]] char *blf_display_name(FontBLF *font) ATTR_MALLOC;

void blf_font_boundbox_foreach_glyph(
    FontBLF *font,
    const BLFStyle &style,
    const char *str,
    size_t str_len,
    bool (*user_fn)(const char *str, size_t str_step_ofs, const rcti *bounds, void *user_data),
    void *user_data);

void blf_font_info_foreach_glyph(
    FontBLF *font,
    const BLFStyle &style,
    const char *str,
    size_t str_len,
    FunctionRef<void(int index, size_t byte_offset, int byte_len, int advance_x)> callback);

size_t blf_str_offset_from_cursor_position(
    FontBLF *font, const BLFStyle &style, const char *str, size_t str_len, int location_x);

void blf_str_offset_to_glyph_bounds(FontBLF *font,
                                    const BLFStyle &style,
                                    const char *str,
                                    size_t str_offset,
                                    rcti *r_glyph_bounds);

Vector<Bounds<int>> blf_str_selection_boxes(FontBLF *font,
                                            const BLFStyle &style,
                                            const char *str,
                                            size_t str_len,
                                            size_t sel_start,
                                            size_t sel_length);

int blf_str_offset_to_cursor(FontBLF *font,
                             const BLFStyle &style,
                             const char *str,
                             size_t str_len,
                             size_t str_offset,
                             int cursor_width);

void blf_font_free(FontBLF *font);

GlyphCacheBLF *blf_glyph_cache_acquire(FontBLF *font, const GlyphStyleBLF &style);
void blf_glyph_cache_release(FontBLF *font);
void blf_glyph_cache_clear(FontBLF *font);

/**
 * Create (or load from cache) a fully-rendered bitmap glyph.
 */
GlyphBLF *blf_glyph_ensure(FontBLF *font, GlyphCacheBLF *gc, uint charcode, uint8_t subpixel = 0);

#ifdef BLF_SUBPIXEL_AA
GlyphBLF *blf_glyph_ensure_subpixel(FontBLF *font, GlyphCacheBLF *gc, GlyphBLF *g, int32_t pen_x);
#endif

GlyphBLF *blf_glyph_ensure_icon(GlyphCacheBLF *gc,
                                uint icon_id,
                                bool color = false,
                                FunctionRef<void(std::string &)> edit_source_cb = nullptr);

/* blf_glyph.cc */
void blf_glyph_draw(
    FontBLF *font, const DrawBLF &draw, GlyphCacheBLF *gc, GlyphBLF *g, int x, int y);

#ifdef FT_FREETYPE_H
/**
 * Look up the FreeType size and make it active on the font face.
 * Requires #blf_ft_lock and #blf_ensure_face.
 */
FT_Size blf_ensure_size(FontBLF *font, float size);

/**
 * Return a glyph index from `charcode`. Not found returns zero, which is a valid
 * printable character (`.notdef` or `tofu`). With fallback, font is allowed to change.
 * Requires #blf_ft_lock.
 */
FT_UInt blf_glyph_index_from_charcode(FontBLF **font, uint charcode, bool use_fallback);
/** Requires #blf_ft_lock. */
FT_GlyphSlot blf_glyph_render_outline(FontBLF *settings_font,
                                      const GlyphStyleBLF &style,
                                      FontBLF *glyph_font,
                                      FT_UInt glyph_index,
                                      uint charcode,
                                      int fixed_width);
#endif

/* blf_glyph_curves.cc */

/**
 * Convert a character's outlines into curves.
 * \return success if the character was found and converted.
 */
bool blf_character_to_curves(FontBLF *font,
                             unsigned int unicode,
                             ListBaseT<Nurb> *nurbsbase,
                             const float scale,
                             bool use_fallback,
                             float *r_advance,
                             rctf *r_bounds);

}  // namespace blender

#ifdef WIN32
/* `blf_font_win32_compat.cc` */

#  ifdef FT_FREETYPE_H
extern FT_Error FT_New_Face__win32_compat(FT_Library library,
                                          const char *pathname,
                                          FT_Long face_index,
                                          FT_Face *aface);
#  endif
#endif
