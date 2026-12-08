/* SPDX-FileCopyrightText: 2008 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup blf
 */

#pragma once

#include <atomic>
#include <cmath>

#include "DNA_vec_types.h"

#include "BLF_api.hh"

#include "BLI_enum_flags.hh"
#include "BLI_map.hh"
#include "BLI_mutex.hh"
#include "BLI_vector.hh"

#include "GPU_shader_shared.hh"
#include "GPU_storage_buffer.hh"
#include "GPU_texture.hh"

#include <ft2build.h>

#include FT_MULTIPLE_MASTERS_H /* Variable font support. */

namespace blender {

struct FontBLF;
struct GlyphCacheBLF;
struct GlyphBLF;

namespace gpu {
class Batch;
class VertBuf;
}  // namespace gpu
struct GPUVertBufRaw;

namespace ocio {
class ColorSpace;
}  // namespace ocio
using ColorSpace = ocio::ColorSpace;

/** Maximum variation axes per font. */
#define BLF_VARIATIONS_MAX 16

#define MAKE_DVAR_TAG(a, b, c, d) \
  ((uint32_t(a) << 24u) | (uint32_t(b) << 16u) | (uint32_t(c) << 8u) | (uint32_t(d)))

#define BLF_VARIATION_AXIS_WEIGHT MAKE_DVAR_TAG('w', 'g', 'h', 't')  /* `wght` weight axis. */
#define BLF_VARIATION_AXIS_SLANT MAKE_DVAR_TAG('s', 'l', 'n', 't')   /* `slnt` slant axis. */
#define BLF_VARIATION_AXIS_WIDTH MAKE_DVAR_TAG('w', 'd', 't', 'h')   /* `wdth` width axis. */
#define BLF_VARIATION_AXIS_SPACING MAKE_DVAR_TAG('s', 'p', 'a', 'c') /* `spac` spacing axis. */
#define BLF_VARIATION_AXIS_OPTSIZE MAKE_DVAR_TAG('o', 'p', 's', 'z') /* `opsz` optical size. */

/* -------------------------------------------------------------------- */
/** \name Sub-Pixel Offset & Utilities
 *
 * Free-type uses fixed point precision for sub-pixel offsets.
 * Utility functions here avoid exposing the details in the BLF API.
 * \{ */

/**
 * This is an internal type that represents sub-pixel positioning,
 * users of this type are to use `ft_pix_*` functions to keep scaling/rounding in one place.
 */
using ft_pix = int32_t;

/* Macros copied from `include/freetype/internal/ftobjs.h`. */

#define FT_PIX_FLOOR(x) ((x) & ~63)
#define FT_PIX_ROUND(x) FT_PIX_FLOOR((x) + 32)
#define FT_PIX_CEIL(x) ((x) + 63)

inline int ft_pix_to_int(ft_pix v)
{
  return int(v >> 6);
}

inline int ft_pix_to_int_floor(ft_pix v)
{
  return int(v >> 6); /* No need for explicit floor as the bits are removed when shifting. */
}

inline int ft_pix_to_int_ceil(ft_pix v)
{
  return (FT_PIX_CEIL(v) >> 6);
}

inline ft_pix ft_pix_from_int(int v)
{
  return v * 64;
}

inline ft_pix ft_pix_from_float(float v)
{
  return lroundf(v * 64.0f);
}

/** \} */

#define BLF_BATCH_DRAW_LEN_MAX 128 /* in glyph */

/** Number of characters in #KerningCacheBLF.table. */
#define KERNING_CACHE_TABLE_SIZE 128

/** A value in the kerning cache that indicates it is not yet set. */
#define KERNING_ENTRY_UNSET INT_MAX

struct BatchBLF {
  /** Can only batch glyph from the same font. */
  FontBLF *font;
  gpu::Batch *batch;
  gpu::StorageBuf *glyph_buf;
  int glyph_len;
  /** Copy of `font->pos`. */
  int ofs[2];
  /** Previous call `modelmatrix`. */
  float mat[4][4];
  bool enabled, active, simple_shader;
  GlyphCacheBLF *glyph_cache;

  GlyphQuad glyph_data[BLF_BATCH_DRAW_LEN_MAX];
};

extern BatchBLF g_batch;

struct KerningCacheBLF {
  /**
   * Cache a ASCII glyph pairs. Only store the x offset we are interested in,
   * instead of the full #FT_Vector since it's not used for drawing at the moment.
   */
  int ascii_table[KERNING_CACHE_TABLE_SIZE][KERNING_CACHE_TABLE_SIZE];
};

struct GlyphCacheKey {
  uint charcode;
  uint8_t subpixel;
  friend bool operator==(const GlyphCacheKey &a, const GlyphCacheKey &b)
  {
    return a.charcode == b.charcode && a.subpixel == b.subpixel;
  }
  uint64_t hash() const
  {
    return get_default_hash(charcode, subpixel);
  }
};

/** Flags of #BLFStyle that affect glyph rendering. */
constexpr FontFlags BLF_GLYPH_STYLE_FLAGS = BLF_BOLD | BLF_ITALIC | BLF_MONOCHROME |
                                            BLF_HINTING_NONE | BLF_HINTING_SLIGHT |
                                            BLF_HINTING_FULL | BLF_RENDER_SUBPIXELAA |
                                            BLF_NO_FALLBACK;

/** Properties of the font itself, set at creation and not modified afterwards. */
enum FontPropertyFlagsBLF : int {
  BLF_FONT_NONE = 0,
  /** Intended use is monospaced, regardless of font type. */
  BLF_MONOSPACED = 1 << 0,
  /** A font within the default stack of fonts, see #global_fallback_font. */
  BLF_DEFAULT = 1 << 1,
  /** Must only be used as last font in the stack. */
  BLF_LAST_RESORT = 1 << 2,
};
ENUM_OPERATORS(FontPropertyFlagsBLF);

/** Drawing options resolved from #BLFDrawParams. */
enum DrawFlagsBLF : int {
  BLF_DRAW_NONE = 0,
  BLF_ROTATION = 1 << 0,
  BLF_CLIPPING = 1 << 1,
  BLF_SHADOW = 1 << 2,
  BLF_ASPECT = 1 << 3,
};
ENUM_OPERATORS(DrawFlagsBLF);

/**
 * Style properties that affect glyph rendering, identifying a glyph cache.
 */
struct GlyphStyleBLF {
  /** Size in pixels, rounded to 64ths. */
  float size = 0.0f;
  /** Zero for the font default. */
  int weight = 0;
  /** Only #BLF_GLYPH_STYLE_FLAGS. */
  FontFlags flags = BLF_NONE;

  friend bool operator==(const GlyphStyleBLF &a, const GlyphStyleBLF &b)
  {
    return a.size == b.size && a.weight == b.weight && a.flags == b.flags;
  }
};

/**
 * Resolved parameters for drawing, from #BLFDrawParams.
 */
struct DrawBLF {
  DrawFlagsBLF flags = BLF_DRAW_NONE;

  int pos[3] = {0, 0, 0};
  float aspect[3] = {1.0f, 1.0f, 1.0f};
  /** Angle in radians. */
  float angle = 0.0f;

  /** Use an easily identifiable bright color (yellow) so it's clear when it's not set. */
  uchar color[4] = {255, 255, 0, 255};

  FontShadowType shadow = FontShadowType::None;
  int shadow_x = 0;
  int shadow_y = 0;
  uchar shadow_color[4] = {0, 0, 0, 0};

  rcti clip_rec = {0, 0, 0, 0};
};

struct GlyphCacheBLF {
  GlyphStyleBLF style;

  /** FreeType size metrics at this size. */
  FT_Size_Metrics size_metrics;
  /** Bounds enclosing all glyphs, from the font file. */
  rctf bounds;

  /** Column width when printing monospaced. */
  int fixed_width;

  /** The glyphs. */
  Map<GlyphCacheKey, std::unique_ptr<GlyphBLF>> glyphs;

  /** Texture array, to draw the glyphs. */
  gpu::Texture *texture;
  char *bitmap_result;
  int bitmap_len;
  int bitmap_len_landed;
  int bitmap_len_alloc;

  ~GlyphCacheBLF();
};

enum class GlyphFlagBLF : uint8_t {
  None = 0,
  /**
   * Drawn over the previous base glyph, see #blf_glyph_is_combining.
   * Independent of the font size, so this is the same for a glyph at every size.
   */
  Combining = (1 << 0),
};
ENUM_OPERATORS(GlyphFlagBLF);

struct GlyphBLF {
  /** The character, as UTF32. */
  unsigned int c;

  /** Freetype2 index, to speed-up the search. */
  FT_UInt idx;

  /** Glyph bounding-box. */
  ft_pix box_xmin;
  ft_pix box_xmax;
  ft_pix box_ymin;
  ft_pix box_ymax;

  ft_pix advance_x;
  uint8_t subpixel;
  GlyphFlagBLF flags;

  /** The difference in bearings when hinting is active, zero otherwise. */
  ft_pix lsb_delta;
  ft_pix rsb_delta;

  /** Position inside the texture where this glyph is store. */
  int offset;

  /**
   * Bitmap data, from freetype. Take care that this
   * can be NULL.
   */
  unsigned char *bitmap;

  /** Glyph width and height. */
  int dims[2];
  int pitch;
  int num_channels;

  /**
   * X and Y bearing of the glyph.
   * The X bearing is from the origin to the glyph left bounding-box edge.
   * The Y bearing is from the baseline to the top of the glyph edge.
   */
  int pos[2];

  GlyphCacheBLF *glyph_cache;

  ~GlyphBLF();
};

struct FontBufInfoBLF {
  /** For draw to buffer, always set this to NULL after finish! */
  float *fbuf;

  /** The same but unsigned char. */
  unsigned char *cbuf;

  /** Buffer size, keep signed so comparisons with negative values work. */
  int dims[2];

  /**
   * The number of channels in the buffer. Can be either 1 or 4 for grayscale and color buffers
   * respectively. The red channel of the color is used in case of a grayscale buffer.
   */
  int channel_count;

  /** Color-space of the byte buffer (float is scene linear). */
  const ColorSpace *colorspace;

  /**
   * The color, the alphas is get from the glyph! (color is sRGB space). The red channel of the
   * color is used in case of a grayscale buffer.
   */
  float col_init[4];
  /** Cached conversion from 'col_init'. */
  unsigned char col_char[4];
  float col_float[4];
};

struct FontMetrics {
  /** Indicate that these values have been properly loaded. */
  bool valid;
  /** This font's default weight, 100-900, 400 is normal. */
  short weight;
  /** This font's default width, 1 is normal, 2 is twice as wide. */
  float width;
  /** This font's slant in clockwise degrees, 0 being upright. */
  float slant;
  /** This font's default spacing, 1 is normal. */
  float spacing;

  /** Number of font units in an EM square. 2048, 1024, 1000 are typical. */
  short units_per_EM; /* */
  /** Design classification from OS/2 sFamilyClass. */
  short family_class;
  /** Style classification from OS/2 fsSelection. */
  short selection_flags;
  /** Total number of glyphs in the font. */
  int num_glyphs;
  /** Minimum Unicode index, typically 0x0020. */
  short first_charindex;
  /** Maximum Unicode index, or 0xFFFF if greater than. */
  short last_charindex;

  /**
   * Positive number of font units from baseline to top of typical capitals. Can be slightly more
   * than cap height when head serifs, terminals, or apexes extend above cap line.
   */
  short ascender;
  /** Negative (!) number of font units from baseline to bottom of letters like `gjpqy`. */
  short descender;
  /** Positive number of font units between consecutive baselines. */
  short line_height;
  /** Font units from baseline to lowercase mean line, typically to top of "x". */
  short x_height;
  /** Font units from baseline to top of capital letters, specifically "H". */
  short cap_height;
  /** Ratio width to height of lowercase "O". Reliable indication of font proportion. */
  float o_proportion;
  /** Font unit maximum horizontal advance for all glyphs in font. Can help with wrapping. */
  short max_advance_width;
  /** As above but only for vertical layout fonts, otherwise is set to line_height value. */
  short max_advance_height;

  /** Negative (!) number of font units below baseline to center (!) of underlining stem. */
  short underline_position;
  /** thickness of the underline in font units. */
  short underline_thickness;
  /** Positive number of font units above baseline to the top (!) of strikeout stroke. */
  short strikeout_position;
  /** thickness of the strikeout line in font units. */
  short strikeout_thickness;
  /** EM size font units of recommended subscript letters. */
  short subscript_size;
  /** Horizontal offset before first subscript character, typically 0. */
  short subscript_xoffset;
  /** Positive number of font units above baseline for subscript characters. */
  short subscript_yoffset;
  /** EM size font units of recommended superscript letters. */
  short superscript_size;
  /** Horizontal offset before first superscript character, typically 0. */
  short superscript_xoffset;
  /** Positive (!) number of font units below baseline for subscript characters. */
  short superscript_yoffset;
};

struct FontBLF {
  /** The full path to font file or NULL when from memory. */
  char *filepath;

  /** Pointer to in-memory font, or NULL when from a file. */
  const void *mem;
  size_t mem_size;
  /** Name of in-memory fonts, for error messages. */
  char *mem_name;

  /**
   * Copied from the SFNT OS/2 table. Bit flags for unicode blocks and ranges
   * considered "functional". Cached here because face might not always exist.
   * See: https://docs.microsoft.com/en-us/typography/opentype/spec/os2#ur
   */
  uint unicode_ranges[4];

  /** Number of references to this font object. When it reaches zero, font is unloaded. */
  std::atomic<uint32_t> reference_count;

  /** Axes data for Adobe MM, TrueType GX, or OpenType variation fonts. */
  FT_MM_Var *variations;

  /** Max texture size. */
  int tex_size_max;

  FontPropertyFlagsBLF flags;

  /** Failure to load the face of this font, don't try again. Requires #blf_ft_lock. */
  bool bad_font;

  /**
   * Glyph caches for each #GlyphStyleBLF.
   * Use #blf_glyph_cache_acquire and #blf_glyph_cache_release to access.
   */
  Vector<std::unique_ptr<GlyphCacheBLF>> cache;

  /** Cache of unscaled kerning values. Will be NULL if font does not have kerning. */
  KerningCacheBLF *kerning_cache;

  /** Freetype2 lib handle. */
  FT_Library ft_lib;

  /**
   * Freetype2 face. May be freed by the FreeType cache at any time,
   * only access while holding #blf_ft_lock after #blf_ensure_face.
   */
  FT_Face face;

  /** Copy of the font->face->face_flags, in case we don't have a face loaded. */
  FT_Long face_flags;

  /** Details about the font's design and style and sizes (in un-sized font units). */
  FontMetrics metrics;

  /**
   * Design weight of the font, set at creation, so it can be read from any thread.
   * Zero when the face is loaded later, see #FaceDetails.
   */
  int default_weight;

  /** Lock for #cache, glyph caches and #kerning_cache. Take before #blf_ft_lock. */
  Mutex glyph_cache_mutex;
};

}  // namespace blender
