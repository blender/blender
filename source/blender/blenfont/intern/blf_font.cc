/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup blf
 *
 * Deals with drawing text to OpenGL or bitmap buffers.
 *
 * Also low level functions for managing \a FontBLF.
 */

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <ft2build.h>

#include FT_FREETYPE_H
#include FT_CACHE_H /* FreeType Cache. */
#include FT_GLYPH_H
#include FT_MULTIPLE_MASTERS_H /* Variable font support. */
#include FT_TRUETYPE_IDS_H     /* Code-point coverage constants. */
#include FT_TRUETYPE_TABLES_H  /* For TT_OS2 */

#include "MEM_guardedalloc.h"

#include "DNA_vec_types.h"

#include "BLI_math_bits.hh"
#include "BLI_math_color_blend.hh"
#include "BLI_math_matrix_c.hh"
#include "BLI_mutex.hh"
#include "BLI_path_utils.hh"
#include "BLI_rect.hh"
#include "BLI_string.hh"
#include "BLI_string_cursor_utf8.hh"
#include "BLI_string_utf8.hh"
#include "BLI_vector.hh"

#include "BLF_api.hh"

#include "GPU_batch.hh"
#include "GPU_matrix.hh"
#include "GPU_state.hh"

#include "blf_internal.hh"
#include "blf_internal_types.hh"

#include "BLI_strict_flags.hh" /* IWYU pragma: keep. Keep last. */

namespace blender {

#ifdef WIN32
#  define FT_New_Face FT_New_Face__win32_compat
#endif

/* Batching buffer for drawing. */

BatchBLF g_batch;

/* `freetype2` handle ONLY for this file! */
static FT_Library ft_lib = nullptr;
static FTC_Manager ftc_manager = nullptr;
static FTC_CMapCache ftc_charmap_cache = nullptr;

/* Lock for all FreeType access. The cache manager is not thread-safe, and any lookup in it can
 * free faces and sizes of other fonts when the cache is full. */
static Mutex ft_mutex;

/* May be set to #widgetbase_draw_cache_flush. */
static void (*blf_draw_cache_flush)() = nullptr;

/* -------------------------------------------------------------------- */
/** \name FreeType Caching
 * \{ */

std::unique_lock<Mutex> blf_ft_lock()
{
  return std::unique_lock<Mutex>(ft_mutex);
}

static void blf_setup_face(FontBLF *font);

/**
 * Called when a face is removed by the cache. FreeType will call #FT_Done_Face.
 */
static void blf_face_finalizer(void *object)
{
  FT_Face face = static_cast<FT_Face>(object);
  FontBLF *font = static_cast<FontBLF *>(face->generic.data);
  font->face = nullptr;
}

/**
 * Validate a newly created face, and select its character map. Done for every
 * face the cache creates, as not only #blf_ensure_face creates it, but any
 * cache lookup could.
 */
static FT_Error blf_face_init(const FontBLF *font, FT_Face face)
{
  if (!(face->face_flags & FT_FACE_FLAG_SCALABLE)) {
    return FT_Err_Unimplemented_Feature;
  }

  FT_Error err = FT_Select_Charmap(face, FT_ENCODING_UNICODE);
  if (err) {
    err = FT_Select_Charmap(face, FT_ENCODING_APPLE_ROMAN);
  }
  if (err && face->num_charmaps > 0) {
    err = FT_Select_Charmap(face, face->charmaps[0]->encoding);
  }
  if (err) {
    return FT_Err_Invalid_CharMap_Handle;
  }

  if (font->filepath) {
    char *mfile = blf_dir_metrics_search(font->filepath);
    if (mfile) {
      err = FT_Attach_File(face, mfile);
      if (err) {
        fprintf(stderr,
                "FT_Attach_File failed to load '%s' with error %d\n",
                font->filepath,
                int(err));
      }
      MEM_delete(mfile);
    }
  }

  return FT_Err_Ok;
}

/**
 * Called in response to #FTC_Manager_LookupFace, with #ft_mutex locked.
 * Now add a face to our font.
 *
 * \note Unused arguments are kept to match #FTC_Face_Requester function signature.
 */
static FT_Error blf_cache_face_requester(FTC_FaceID faceID,
                                         FT_Library lib,
                                         FT_Pointer /*req_data*/,
                                         FT_Face *face)
{
  FontBLF *font = static_cast<FontBLF *>(faceID);
  int err = FT_Err_Cannot_Open_Resource;

  if (font->filepath) {
    err = FT_New_Face(lib, font->filepath, 0, face);
  }
  else if (font->mem) {
    err = FT_New_Memory_Face(
        lib, static_cast<const FT_Byte *>(font->mem), FT_Long(font->mem_size), 0, face);
  }

  if (err == FT_Err_Ok) {
    err = blf_face_init(font, *face);
    if (err != FT_Err_Ok) {
      FT_Done_Face(*face);
    }
  }
  if (err != FT_Err_Ok) {
    /* Clear this on error to avoid exception in FTC_Manager_LookupFace. */
    *face = nullptr;
    return err;
  }

  font->face = *face;
  font->face->generic.data = font;
  font->face->generic.finalizer = blf_face_finalizer;

  /* More FontBLF setup now that we have a face. */
  blf_setup_face(font);
  return FT_Err_Ok;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name FreeType Utilities (Internal)
 * \{ */

uint blf_get_char_index(FontBLF *font, const uint charcode)
{
  return FTC_CMapCache_Lookup(ftc_charmap_cache, font, -1, charcode);
}

/* Convert a FreeType 26.6 value representing an unscaled design size to fractional pixels. */
static ft_pix blf_unscaled_F26Dot6_to_pixels(const GlyphCacheBLF *gc, const FT_Pos value)
{
  /* Scale value by font size using integer-optimized multiplication. */
  FT_Long scaled = FT_MulFix(value, gc->size_metrics.x_scale);

  /* Copied from FreeType's FT_Get_Kerning (with FT_KERNING_DEFAULT), scaling down. */
  /* Kerning distances at small PPEM values so that they don't become too big. */
  if (gc->size_metrics.x_ppem < 25) {
    scaled = FT_MulDiv(scaled, gc->size_metrics.x_ppem, 25);
  }

  return ft_pix(scaled);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Glyph Batching
 * \{ */

/**
 * Draw-calls are precious! make them count!
 * Since most of the Text elements are not covered by other UI elements, we can
 * group some strings together and render them in one draw-call. This behavior
 * is on demand only, between #BLF_batch_draw_begin() and #BLF_batch_draw_end().
 */
static void blf_batch_draw_init()
{
  g_batch.glyph_buf = GPU_storagebuf_create_ex(
      sizeof(g_batch.glyph_data), nullptr, GPU_USAGE_STREAM, __func__);
  g_batch.glyph_len = 0;
  /* We render a quad as a triangle strip and instance it for each glyph. */
  g_batch.batch = GPU_batch_create_procedural(GPU_PRIM_TRI_STRIP, 4);
}

static void blf_batch_draw_exit()
{
  GPU_BATCH_DISCARD_SAFE(g_batch.batch);
  if (g_batch.glyph_buf) {
    GPU_storagebuf_free(g_batch.glyph_buf);
  }
}

void blf_batch_draw_begin(FontBLF *font, const DrawBLF &draw)
{
  if (g_batch.batch == nullptr) {
    blf_batch_draw_init();
  }

  const bool font_changed = (g_batch.font != font);
  const bool simple_shader = ((draw.flags & (BLF_ROTATION | BLF_ASPECT)) == 0);
  const bool shader_changed = (simple_shader != g_batch.simple_shader);

  g_batch.active = g_batch.enabled && simple_shader;

  if (simple_shader) {
    /* Offset is applied to each glyph. */
    g_batch.ofs[0] = draw.pos[0];
    g_batch.ofs[1] = draw.pos[1];
  }
  else {
    /* Offset is baked in model-view matrix. */
    zero_v2_int(g_batch.ofs);
  }

  if (g_batch.active) {
    float gpumat[4][4];
    GPU_matrix_model_view_get(gpumat);

    bool mat_changed = equals_m4m4(gpumat, g_batch.mat) == false;

    if (mat_changed) {
      /* Model view matrix is no longer the same.
       * Flush cache but with the previous matrix. */
      GPU_matrix_push();
      GPU_matrix_set(g_batch.mat);
    }

    /* Flush cache if configuration is not the same. */
    if (mat_changed || font_changed || shader_changed) {
      blf_batch_draw();
      g_batch.simple_shader = simple_shader;
      g_batch.font = font;
    }
    else {
      /* Nothing changed continue batching. */
      return;
    }

    if (mat_changed) {
      GPU_matrix_pop();
      /* Save for next `memcmp`. */
      memcpy(g_batch.mat, gpumat, sizeof(g_batch.mat));
    }
  }
  else {
    /* Flush cache. */
    blf_batch_draw();
    g_batch.font = font;
    g_batch.simple_shader = simple_shader;
  }
}

static gpu::Texture *blf_batch_cache_texture_load()
{
  GlyphCacheBLF *gc = g_batch.glyph_cache;
  BLI_assert(gc);
  BLI_assert(gc->bitmap_len > 0);

  if (gc->bitmap_len > gc->bitmap_len_landed) {
    const int tex_width = GPU_texture_width(gc->texture);

    int bitmap_len_landed = gc->bitmap_len_landed;
    int remain = gc->bitmap_len - bitmap_len_landed;
    int offset_x = bitmap_len_landed % tex_width;
    int offset_y = bitmap_len_landed / tex_width;

    /* TODO(@germano): Update more than one row in a single call. */
    while (remain) {
      int remain_row = tex_width - offset_x;
      int width = remain > remain_row ? remain_row : remain;
      GPU_texture_update_sub(gc->texture,
                             GPU_DATA_UBYTE,
                             &gc->bitmap_result[bitmap_len_landed],
                             offset_x,
                             offset_y,
                             0,
                             width,
                             1,
                             0);

      bitmap_len_landed += width;
      remain -= width;
      offset_x = 0;
      offset_y += 1;
    }

    gc->bitmap_len_landed = bitmap_len_landed;
  }

  return gc->texture;
}

void blf_batch_draw()
{
  if (g_batch.glyph_len == 0) {
    return;
  }

  GPU_blend(GPU_BLEND_ALPHA);

  /* We need to flush widget base first to ensure correct ordering. */
  if (blf_draw_cache_flush != nullptr) {
    blf_draw_cache_flush();
  }

  gpu::Texture *texture = blf_batch_cache_texture_load();
  GPU_storagebuf_usage_size_set(g_batch.glyph_buf, size_t(g_batch.glyph_len) * sizeof(GlyphQuad));
  GPU_storagebuf_update(g_batch.glyph_buf, g_batch.glyph_data);
  GPU_storagebuf_bind(g_batch.glyph_buf, 0);

  GPU_batch_program_set_builtin(g_batch.batch, GPU_SHADER_TEXT);
  GPU_batch_texture_bind(g_batch.batch, "glyph", texture);
  /* Setup texture width mask and shift, so that shader can avoid costly divisions. */
  int tex_width = GPU_texture_width(texture);
  BLI_assert_msg(is_power_of_2_i(tex_width), "Font texture width must be power of two");
  int width_shift = 31 - bitscan_reverse_i(tex_width);
  GPU_batch_uniform_1i(g_batch.batch, "glyph_tex_width_mask", tex_width - 1);
  GPU_batch_uniform_1i(g_batch.batch, "glyph_tex_width_shift", width_shift);
  GPU_batch_draw_advanced(g_batch.batch, 0, 4, 0, g_batch.glyph_len);

  GPU_blend(GPU_BLEND_NONE);

  GPU_texture_unbind(texture);
  g_batch.glyph_len = 0;
}

static void blf_batch_draw_end()
{
  if (!g_batch.active) {
    blf_batch_draw();
  }
}

void BLF_batch_discard()
{
  if (g_batch.glyph_buf) {
    GPU_storagebuf_free(g_batch.glyph_buf);
    g_batch.glyph_buf = GPU_storagebuf_create_ex(
        sizeof(g_batch.glyph_data), nullptr, GPU_USAGE_STREAM, __func__);
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Glyph Stepping Utilities (Internal)
 * \{ */

BLI_INLINE ft_pix blf_kerning(FontBLF *font,
                              const GlyphCacheBLF *gc,
                              const GlyphBLF *g_prev,
                              const GlyphBLF *g)
{
  ft_pix adjustment = 0;

  /* Small adjust if there is hinting. */
  adjustment += g->lsb_delta - ((g_prev) ? g_prev->rsb_delta : 0);

  if (FT_HAS_KERNING(font) && font->kerning_cache && g_prev) {
    FT_Vector delta = {KERNING_ENTRY_UNSET};

    /* Get unscaled kerning value from our cache if ASCII. */
    if ((g_prev->c < KERNING_CACHE_TABLE_SIZE) && (g->c < KERNING_CACHE_TABLE_SIZE)) {
      delta.x = font->kerning_cache->ascii_table[g->c][g_prev->c];
    }

    /* If not ASCII or not found in cache, ask FreeType for kerning. */
    if (delta.x == KERNING_ENTRY_UNSET) [[unlikely]] {
      delta.x = 0;
      std::unique_lock lock = blf_ft_lock();
      if (blf_ensure_face(font)) {
        /* Note that this function sets delta values to zero on any error. */
        FT_Get_Kerning(font->face, g_prev->idx, g->idx, FT_KERNING_UNSCALED, &delta);
      }
    }

    /* If ASCII we save this value to our cache for quicker access next time. */
    if ((g_prev->c < KERNING_CACHE_TABLE_SIZE) && (g->c < KERNING_CACHE_TABLE_SIZE)) {
      font->kerning_cache->ascii_table[g->c][g_prev->c] = int(delta.x);
    }

    if (delta.x != 0) {
      /* Convert unscaled design units to pixels and move pen. */
      adjustment += blf_unscaled_F26Dot6_to_pixels(gc, delta.x);
    }
  }

  return adjustment;
}

/**
 * Wrap #BLI_str_utf8_as_unicode_step_safe, composing decomposed (NFD) Hangul into syllables.
 * Needed as fonts give each Jamo a full advance, see #168149.
 */
static uint blf_utf8_step_compose_hangul(const char *str, const size_t str_len, size_t *i_p)
{
  uint charcode = BLI_str_utf8_as_unicode_step_safe(str, str_len, i_p);

  const auto step_if_in_range = [&](const uint first, const uint last) -> uint {
    size_t i = *i_p;
    if (i < str_len) {
      const uint next = BLI_str_utf8_as_unicode_step_safe(str, str_len, &i);
      if (next >= first && next <= last) {
        *i_p = i;
        return next;
      }
    }
    return 0;
  };

  /* Compose Hangul Jamo into syllables,
   * see "Conjoining Jamo Behavior" (section 3.12) in the Unicode standard:
   * https://www.unicode.org/versions/Unicode13.0.0/ch03.pdf#G24646 */
  if (charcode >= 0x1100 && charcode <= 0x1112) {
    if (const uint vowel = step_if_in_range(0x1161, 0x1175)) {
      charcode = 0xAC00 + ((charcode - 0x1100) * 21 + (vowel - 0x1161)) * 28;
    }
  }
  /* Add the trailing consonant, if the syllable does not have one already. */
  if (charcode >= 0xAC00 && charcode <= 0xD7A3 && (charcode - 0xAC00) % 28 == 0) {
    if (const uint tail = step_if_in_range(0x11A8, 0x11C2)) {
      charcode += tail - 0x11A7;
    }
  }
  return charcode;
}

/**
 * Wrap #BLI_str_find_prev_char_utf8,
 * stepping over all characters #blf_utf8_step_compose_hangul would compose.
 */
static const char *blf_utf8_find_prev_compose_hangul(const char *s, const char *str)
{
  const char *s_prev = BLI_str_find_prev_char_utf8(s, str);
  const char *s_test = s_prev;
  /* A syllable is at most 3 characters. */
  for (int n = 0; n < 2 && s_test > str; n++) {
    s_test = BLI_str_find_prev_char_utf8(s_test, str);
    size_t i = 0;
    blf_utf8_step_compose_hangul(s_test, size_t(s - s_test), &i);
    if (s_test + i == s) {
      s_prev = s_test;
    }
  }
  return s_prev;
}

BLI_INLINE GlyphBLF *blf_glyph_from_utf8_and_step(FontBLF *font,
                                                  GlyphCacheBLF *gc,
                                                  const GlyphBLF *g_prev,
                                                  const char *str,
                                                  const size_t str_len,
                                                  size_t *i_p,
                                                  int32_t *pen_x)
{
  uint charcode = blf_utf8_step_compose_hangul(str, str_len, i_p);
  /* Invalid unicode sequences return the byte value, stepping forward one.
   * This allows `latin1` to display (which is sometimes used for file-paths). */
  BLI_assert(charcode != BLI_UTF8_ERR);
  GlyphBLF *g = blf_glyph_ensure(font, gc, charcode);
  if (g && pen_x && !(font->flags & BLF_MONOSPACED)) {
    *pen_x += blf_kerning(font, gc, g_prev, g);

#ifdef BLF_SUBPIXEL_POSITION
    if (!(gc->style.flags & BLF_RENDER_SUBPIXELAA)) {
      *pen_x = FT_PIX_ROUND(*pen_x);
    }
#else
    *pen_x = FT_PIX_ROUND(*pen_x);
#endif

#ifdef BLF_SUBPIXEL_AA
    g = blf_glyph_ensure_subpixel(font, gc, g, *pen_x);
#endif
  }
  return g;
}

/**
 * A combining character, drawn over the previous base glyph.
 *
 * Detected when the glyph is added to the cache, see #GlyphFlagBLF::Combining.
 * See also: `vfont_char_is_combining` which also uses this logic.
 */
BLI_INLINE bool blf_glyph_is_combining(const GlyphBLF *g)
{
  return flag_is_set(g->flags, GlyphFlagBLF::Combining);
}

/**
 * State for stepping through glyphs in a UTF8 string.
 * Handles combining character positioning and kerning.
 */
struct GlyphStepData {
  /** Current glyph from the last step (null if step failed). */
  GlyphBLF *g = nullptr;
  /** Last non-combining glyph, used for kerning lookup. */
  const GlyphBLF *g_kerning = nullptr;
  /** Byte offset into the string (advanced by each step). */
  size_t i = 0;
  /** X position at which to draw the current glyph. */
  ft_pix pen_x = 0;
  /** Pen position after the current glyph's advance (right edge). */
  ft_pix pen_x_right = 0;
  /** Draw position of the last base character (for centering combining marks). */
  ft_pix pen_x_base = 0;
  /** Vertical offset for combining marks (raised above tall base glyphs). */
  ft_pix offset_y = 0;
  /** Accumulated top edge for stacking multiple above-marks on one base. */
  ft_pix base_ymax_accum = 0;
  /** Accumulated bottom edge for stacking multiple below-marks on one base. */
  ft_pix base_ymin_accum = 0;
};

/**
 * Step to the next glyph, handling combining character state.
 * \return true if a valid glyph was found (`step.g` is non-null).
 */
BLI_INLINE bool blf_glyph_step(
    FontBLF *font, GlyphCacheBLF *gc, GlyphStepData &step, const char *str, const size_t str_len)
{
  const ft_pix pen_x_prev = step.pen_x_right;
  step.g = blf_glyph_from_utf8_and_step(
      font, gc, step.g_kerning, str, str_len, &step.i, &step.pen_x_right);
  if (step.g != nullptr) {
    if (!blf_glyph_is_combining(step.g)) {
      /* Common case, advancing to the next character. */
      step.pen_x_base = step.pen_x_right;
      step.pen_x = step.pen_x_right;
      step.pen_x_right += step.g->advance_x;
      step.g_kerning = step.g;
      step.offset_y = 0;
      step.base_ymax_accum = step.g->box_ymax;
      step.base_ymin_accum = step.g->box_ymin;
    }
    else {
      /* Combining character: center the mark over the previous base character.
       *
       * Without GPOS data (which requires a shaping engine such as HarfBuzz),
       * combining glyphs have no base-relative positioning. We follow the
       * fallback algorithm used by HarfBuzz when GPOS tables are absent
       * (see `hb-ot-shape-fallback.cc`, `position_mark`):
       *
       * - X: center the mark bitmap over the base character's advance width.
       * - Y: place the mark at the accumulated top (above) or bottom (below)
       *   of the base, with a small gap. Successive marks stack.
       *   If the offset would push the mark the wrong direction, dampen it.
       *
       * Above/below is determined from glyph bounding boxes: the mark's
       * vertical center vs the base glyph's vertical midpoint. */
      step.pen_x_right = pen_x_prev;

      /* Horizontal: center align (matches HarfBuzz ABOVE / BELOW default). */
      const int base_center = (ft_pix_to_int(step.pen_x_base) + ft_pix_to_int(pen_x_prev)) / 2;
      const int mark_center_offset = step.g->pos[0] + step.g->dims[0] / 2;
      step.pen_x = ft_pix_from_int(base_center - mark_center_offset);

      /* Vertical: reposition above/below marks (follows HarfBuzz `position_mark`). */
      step.offset_y = 0;
      if (step.g_kerning) {
        const ft_pix mark_ymin = step.g->box_ymin;
        const ft_pix mark_ymax = step.g->box_ymax;
        const ft_pix mark_height = mark_ymax - mark_ymin;
        const ft_pix base_mid = (step.g_kerning->box_ymin + step.g_kerning->box_ymax) / 2;
        const ft_pix mark_mid = (mark_ymin + mark_ymax) / 2;
        /* Gap matches HarfBuzz `y_gap = font->y_scale / 16`. */
        const ft_pix y_gap = ft_pix_from_float(gc->style.size) / 16;

        if (mark_mid > base_mid) {
          /* Above mark. */
          step.base_ymax_accum += y_gap;
          step.offset_y = step.base_ymax_accum - mark_ymin;
          /* Don't shift down "above" marks too much (HarfBuzz dampening). */
          if ((y_gap > 0) != (step.offset_y > 0)) {
            const ft_pix correction = -step.offset_y / 2;
            step.base_ymax_accum += correction;
            step.offset_y += correction;
          }
          step.base_ymax_accum += mark_height;
        }
        else {
          /* Below mark. */
          step.base_ymin_accum -= y_gap;
          step.offset_y = step.base_ymin_accum - mark_ymax;
          /* Never shift up "below" marks (HarfBuzz dampening). */
          if ((y_gap > 0) == (step.offset_y > 0)) {
            step.base_ymin_accum -= step.offset_y;
            step.offset_y = 0;
          }
          step.base_ymin_accum -= mark_height;
        }
      }
    }
    return true;
  }
  return false;
}

/**
 * Reset pen position and kerning state when starting a new line.
 * \note `step.i` is preserved; the caller controls the byte offset.
 */
BLI_INLINE void blf_glyph_step_reset_for_newline(GlyphStepData &step)
{
  step.g = nullptr;
  step.g_kerning = nullptr;
  step.pen_x = 0;
  step.pen_x_right = 0;
  step.pen_x_base = 0;
  step.offset_y = 0;
  step.base_ymax_accum = 0;
  step.base_ymin_accum = 0;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name UTF8 Utilities (Internal)
 * \{ */

/**
 * Only assert on invalid UTF8 handling if the strings are valid UTF8.
 */
[[maybe_unused]] static int blf_str_is_utf8_valid_lazy_init(const char *str,
                                                            const size_t str_len,
                                                            int &is_utf8_valid)
{
  if (is_utf8_valid == -1) {
    is_utf8_valid = BLI_str_utf8_invalid_byte(str, str_len) == -1;
  }
  return is_utf8_valid;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Text Drawing: GPU
 * \{ */

static void blf_font_draw_ex(FontBLF *font,
                             const DrawBLF &draw,
                             GlyphCacheBLF *gc,
                             const char *str,
                             const size_t str_len,
                             ResultBLF *r_info,
                             const ft_pix pen_y)
{
  if (str_len == 0) {
    /* Early exit, don't do any immediate-mode GPU operations. */
    return;
  }

  GlyphStepData step = {};

  blf_batch_draw_begin(font, draw);

  while ((step.i < str_len) && str[step.i]) {
    if (!blf_glyph_step(font, gc, step, str, str_len)) {
      continue;
    }
    /* Do not return this loop if clipped, we want every character tested. */
    blf_glyph_draw(font,
                   draw,
                   gc,
                   step.g,
                   ft_pix_to_int_floor(step.pen_x),
                   ft_pix_to_int_floor(pen_y + step.offset_y));
  }

  blf_batch_draw_end();

  if (r_info) {
    r_info->lines = 1;
    r_info->width = ft_pix_to_int(step.pen_x_right);
  }
}

static void blf_font_draw__wrap(FontBLF *font,
                                const BLFStyle &style,
                                const DrawBLF &draw,
                                const char *str,
                                size_t str_len,
                                ResultBLF *r_info);

void blf_font_draw(FontBLF *font,
                   const BLFStyle &style,
                   const DrawBLF &draw,
                   const char *str,
                   const size_t str_len,
                   ResultBLF *r_info)
{
  if (style.flags & BLF_WORD_WRAP) {
    blf_font_draw__wrap(font, style, draw, str, str_len, r_info);
    return;
  }

  GlyphCacheBLF *gc = blf_glyph_cache_acquire(font, blf_glyph_style(font, style));
  blf_font_draw_ex(font, draw, gc, str, str_len, r_info, 0);
  blf_glyph_cache_release(font);
}

int blf_font_draw_mono(FontBLF *font,
                       const BLFStyle &style,
                       const DrawBLF &draw,
                       const char *str,
                       const size_t str_len,
                       const int char_width,
                       const int tab_columns)
{
  GlyphBLF *g;
  int columns = 0;
  ft_pix pen_x = 0, pen_y = 0;
  ft_pix char_width_fpx = ft_pix_from_int(char_width);

  size_t i = 0;

  GlyphCacheBLF *gc = blf_glyph_cache_acquire(font, blf_glyph_style(font, style));

  blf_batch_draw_begin(font, draw);

  while ((i < str_len) && str[i]) {
    g = blf_glyph_from_utf8_and_step(font, gc, nullptr, str, str_len, &i, nullptr);

    if (g == nullptr) [[unlikely]] {
      continue;
    }
    /* Do not return this loop if clipped, we want every character tested. */
    blf_glyph_draw(font, draw, gc, g, ft_pix_to_int_floor(pen_x), ft_pix_to_int_floor(pen_y));

    const int col = UNLIKELY(g->c == '\t') ? (tab_columns - (columns % tab_columns)) :
                                             BLI_wcwidth_safe(char32_t(g->c));
    columns += col;
    pen_x += char_width_fpx * col;
  }

  blf_batch_draw_end();

  blf_glyph_cache_release(font);
  return columns;
}

#ifndef WITH_HEADLESS
void blf_draw_svg_icon(FontBLF *font,
                       const DrawBLF &draw,
                       const uint icon_id,
                       const float size,
                       const float outline_alpha,
                       const bool multicolor,
                       FunctionRef<void(std::string &)> edit_source_cb)
{
  BLI_assert(outline_alpha <= 1.0f); /* Higher values overflow, caller must ensure. */

  DrawBLF icon_draw = draw;
  if (outline_alpha > 0.0f) {
    icon_draw.flags |= BLF_SHADOW;
    icon_draw.shadow = FontShadowType::Outline;
    icon_draw.shadow_x = 0;
    icon_draw.shadow_y = 0;
    icon_draw.shadow_color[0] = 0;
    icon_draw.shadow_color[1] = 0;
    icon_draw.shadow_color[2] = 0;
    icon_draw.shadow_color[3] = char(outline_alpha * 255.0f);
  }

  GlyphStyleBLF style;
  style.size = blf_size_round(size);

  GlyphCacheBLF *gc = blf_glyph_cache_acquire(font, style);
  blf_batch_draw_begin(font, icon_draw);

  GlyphBLF *g = blf_glyph_ensure_icon(gc, icon_id, multicolor, edit_source_cb);
  if (g) {
    blf_glyph_draw(font, icon_draw, gc, g, 0, 0);
  }

  blf_batch_draw_end();
  blf_glyph_cache_release(font);
}

Array<uchar> blf_svg_icon_bitmap(FontBLF *font,
                                 const uint icon_id,
                                 const float size,
                                 int *r_width,
                                 int *r_height,
                                 const bool multicolor,
                                 FunctionRef<void(std::string &)> edit_source_cb)
{
  GlyphStyleBLF style;
  style.size = blf_size_round(size);

  GlyphCacheBLF *gc = blf_glyph_cache_acquire(font, style);
  GlyphBLF *g = blf_glyph_ensure_icon(gc, icon_id, multicolor, edit_source_cb);

  if (!g) {
    blf_glyph_cache_release(font);
    *r_width = 0;
    *r_height = 0;
    return {};
  }

  *r_width = g->dims[0];
  *r_height = g->dims[1];
  Array<uchar> bitmap(g->dims[0] * g->dims[1] * 4);

  if (g->num_channels == 4) {
    memcpy(bitmap.data(), g->bitmap, size_t(bitmap.size()));
  }
  else if (g->num_channels == 1) {
    for (int64_t y = 0; y < int64_t(g->dims[1]); y++) {
      for (int64_t x = 0; x < int64_t(g->dims[0]); x++) {
        int64_t offs_in = (y * int64_t(g->pitch)) + x;
        bitmap[int64_t(offs_in * 4)] = g->bitmap[offs_in];
        bitmap[int64_t(offs_in * 4 + 1)] = g->bitmap[offs_in];
        bitmap[int64_t(offs_in * 4 + 2)] = g->bitmap[offs_in];
        bitmap[int64_t(offs_in * 4 + 3)] = g->bitmap[offs_in];
      }
    }
  }
  blf_glyph_cache_release(font);
  return bitmap;
}
#endif /* WITH_HEADLESS */

/** \} */

/* -------------------------------------------------------------------- */
/** \name Text Drawing: Buffer
 * \{ */

/**
 * Draw glyph `g` into `buf_info` pixels.
 */
static void blf_glyph_draw_buffer(const FontBufInfoBLF *buf_info,
                                  GlyphBLF *g,
                                  const ft_pix pen_x,
                                  const ft_pix pen_y_basis)
{
  /* Match the GPU path: floor pen_x then add pos[0] in integer space. */
  const int chx = ft_pix_to_int_floor(pen_x) + g->pos[0];

  /* Match the GPU path's Y calculation: baseline + pos[1] gives the top of the glyph
   * (in bottom-up coordinates). The bitmap rows start from pen_y upward. */
  const int glyph_y = ft_pix_to_int_floor(pen_y_basis) + g->pos[1] - g->dims[1];
  const int chy = glyph_y + g->dims[1];

  ft_pix pen_y = ft_pix_from_int(glyph_y);

  if ((chx + g->dims[0]) < 0 ||                  /* Out of bounds: left. */
      chx >= buf_info->dims[0] ||                /* Out of bounds: right. */
      (ft_pix_to_int(pen_y) + g->dims[1]) < 0 || /* Out of bounds: bottom. */
      ft_pix_to_int(pen_y) >= buf_info->dims[1]  /* Out of bounds: top. */
  )
  {
    return;
  }

  /* Don't draw beyond the buffer bounds. */
  int width_clip = g->dims[0];
  int height_clip = g->dims[1];
  int yb_start = g->pitch < 0 ? 0 : g->dims[1] - 1;

  if (width_clip + chx > buf_info->dims[0]) {
    width_clip -= chx + width_clip - buf_info->dims[0];
  }
  if (height_clip + ft_pix_to_int(pen_y) > buf_info->dims[1]) {
    height_clip -= ft_pix_to_int(pen_y) + height_clip - buf_info->dims[1];
  }

  /* Clip drawing below the image. */
  if (pen_y < 0) {
    yb_start += (g->pitch < 0) ? -ft_pix_to_int(pen_y) : ft_pix_to_int(pen_y);
    height_clip += ft_pix_to_int(pen_y);
    pen_y = 0;
  }

  /* Avoid conversions in the pixel writing loop. */
  const int pen_y_px = ft_pix_to_int(pen_y);

  const float *b_col_float = buf_info->col_float;
  const uchar *b_col_char = buf_info->col_char;

  if (buf_info->fbuf) {
    int yb = yb_start;
    for (int y = ((chy >= 0) ? 0 : -chy); y < height_clip; y++) {
      const int x_start = (chx >= 0) ? 0 : -chx;
      const uchar *a_ptr = g->bitmap + x_start + (yb * g->pitch);
      const int64_t buf_ofs = (int64_t(buf_info->dims[0]) * (pen_y_px + y) + (chx + x_start)) *
                              buf_info->channel_count;
      float *fbuf = buf_info->fbuf + buf_ofs;
      if (buf_info->channel_count == 4) {
        for (int x = x_start; x < width_clip; x++, a_ptr++, fbuf += 4) {
          const char a_byte = *a_ptr;
          if (a_byte) {
            const float a = (a_byte / 255.0f) * b_col_float[3];

            float font_pixel[4];
            font_pixel[0] = b_col_float[0] * a;
            font_pixel[1] = b_col_float[1] * a;
            font_pixel[2] = b_col_float[2] * a;
            font_pixel[3] = a;
            blend_color_mix_float(fbuf, fbuf, font_pixel);
          }
        }
      }
      else {
        for (int x = x_start; x < width_clip; x++, a_ptr++, fbuf++) {
          const char a_byte = *a_ptr;
          if (a_byte) {
            *fbuf = (a_byte / 255.0f) * b_col_float[0];
          }
        }
      }

      if (g->pitch < 0) {
        yb++;
      }
      else {
        yb--;
      }
    }
  }

  if (buf_info->cbuf) {
    int yb = yb_start;
    for (int y = ((chy >= 0) ? 0 : -chy); y < height_clip; y++) {
      const int x_start = (chx >= 0) ? 0 : -chx;
      const uchar *a_ptr = g->bitmap + x_start + (yb * g->pitch);
      const int64_t buf_ofs = (int64_t(buf_info->dims[0]) * (pen_y_px + y) + (chx + x_start)) *
                              buf_info->channel_count;
      uchar *cbuf = buf_info->cbuf + buf_ofs;
      if (buf_info->channel_count == 4) {
        for (int x = x_start; x < width_clip; x++, a_ptr++, cbuf += 4) {
          const char a_byte = *a_ptr;

          if (a_byte) {
            const float a = (a_byte / 255.0f) * b_col_float[3];

            uchar font_pixel[4];
            font_pixel[0] = b_col_char[0];
            font_pixel[1] = b_col_char[1];
            font_pixel[2] = b_col_char[2];
            font_pixel[3] = unit_float_to_uchar_clamp(a);
            blend_color_mix_byte(cbuf, cbuf, font_pixel);
          }
        }
      }
      else {
        for (int x = x_start; x < width_clip; x++, a_ptr++, cbuf++) {
          const char a_byte = *a_ptr;
          if (a_byte) {
            const float a = (a_byte / 255.0f) * b_col_float[0];
            *cbuf = unit_float_to_uchar_clamp(a);
          }
        }
      }

      if (g->pitch < 0) {
        yb++;
      }
      else {
        yb--;
      }
    }
  }
}

/* Sanity checks are done by BLF_draw_buffer() */
static void blf_font_draw_buffer_ex(FontBLF *font,
                                    const DrawBLF &draw,
                                    const FontBufInfoBLF &buf_info,
                                    GlyphCacheBLF *gc,
                                    const char *str,
                                    const size_t str_len,
                                    const ft_pix pen_y,
                                    ResultBLF *r_info)
{
  GlyphStepData step = {};

  /* Keep step coordinates in the same space as the GPU path (origin at 0).
   * Apply the position as an offset when drawing, matching how the GPU path
   * applies it via a matrix translation. */
  const ft_pix pos_x = ft_pix_from_int(draw.pos[0]);
  ft_pix pen_y_basis = ft_pix_from_int(draw.pos[1]) + pen_y;

  /* Another buffer specific call for color conversion. */

  while ((step.i < str_len) && str[step.i]) {
    if (!blf_glyph_step(font, gc, step, str, str_len)) {
      continue;
    }
    blf_glyph_draw_buffer(&buf_info, step.g, step.pen_x + pos_x, pen_y_basis + step.offset_y);
  }

  if (r_info) {
    r_info->lines = 1;
    r_info->width = ft_pix_to_int(step.pen_x_right);
  }
}

static void blf_font_draw_buffer__wrap(FontBLF *font,
                                       const BLFStyle &style,
                                       const DrawBLF &draw,
                                       const FontBufInfoBLF &buf_info,
                                       const char *str,
                                       size_t str_len,
                                       ResultBLF *r_info);

void blf_font_draw_buffer(FontBLF *font,
                          const BLFStyle &style,
                          const DrawBLF &draw,
                          const FontBufInfoBLF &buf_info,
                          const char *str,
                          const size_t str_len,
                          ResultBLF *r_info)
{
  if (style.flags & BLF_WORD_WRAP) {
    blf_font_draw_buffer__wrap(font, style, draw, buf_info, str, str_len, r_info);
    return;
  }

  GlyphCacheBLF *gc = blf_glyph_cache_acquire(font, blf_glyph_style(font, style));
  blf_font_draw_buffer_ex(font, draw, buf_info, gc, str, str_len, 0, r_info);
  blf_glyph_cache_release(font);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Text Evaluation: Width to String Length
 *
 * Use to implement exported functions:
 * - #BLF_width_to_strlen
 * - #BLF_width_to_rstrlen
 * \{ */

static bool blf_font_width_to_strlen_glyph_process(FontBLF *font,
                                                   GlyphCacheBLF *gc,
                                                   const GlyphBLF *g_prev,
                                                   GlyphBLF *g,
                                                   ft_pix *pen_x,
                                                   const int width_i)
{
  if (g == nullptr) [[unlikely]] {
    /* Continue the calling loop. */
    return false;
  }

  if (!(font->flags & BLF_MONOSPACED)) {
    *pen_x += blf_kerning(font, gc, g_prev, g);

#ifdef BLF_SUBPIXEL_POSITION
    if (!(gc->style.flags & BLF_RENDER_SUBPIXELAA)) {
      *pen_x = FT_PIX_ROUND(*pen_x);
    }
#else
    *pen_x = FT_PIX_ROUND(*pen_x);
#endif

#ifdef BLF_SUBPIXEL_AA
    g = blf_glyph_ensure_subpixel(font, gc, g, *pen_x);
#endif
  }

  *pen_x += g->advance_x;

  /* When true, break the calling loop. */
  return (ft_pix_to_int(*pen_x) >= width_i);
}

size_t blf_font_width_to_strlen(FontBLF *font,
                                const BLFStyle &style,
                                const char *str,
                                const size_t str_len,
                                int width,
                                int *r_width)
{
  GlyphStepData step = {};
  size_t i_prev = 0;
  ft_pix width_new = 0;

  GlyphCacheBLF *gc = blf_glyph_cache_acquire(font, blf_glyph_style(font, style));
  const int width_i = width;

  while ((step.i < str_len) && str[step.i]) {
    if (!blf_glyph_step(font, gc, step, str, str_len)) {
      continue;
    }
    if (ft_pix_to_int(step.pen_x_right) >= width_i) {
      break;
    }
    i_prev = step.i;
    width_new = step.pen_x_right;
  }

  if (r_width) {
    *r_width = ft_pix_to_int(width_new);
  }

  blf_glyph_cache_release(font);
  return i_prev;
}

size_t blf_font_width_to_rstrlen(FontBLF *font,
                                 const BLFStyle &style,
                                 const char *str,
                                 const size_t str_len,
                                 int width,
                                 int *r_width)
{
  GlyphBLF *g, *g_prev;
  ft_pix pen_x, width_new;
  size_t i, i_prev, i_tmp;
  std::optional<size_t> i_next = {};
  const char *s, *s_prev;

  GlyphCacheBLF *gc = blf_glyph_cache_acquire(font, blf_glyph_style(font, style));
#ifndef NDEBUG
  int is_utf8_valid = -1;
#endif

  i = BLI_strnlen(str, str_len);
  s = blf_utf8_find_prev_compose_hangul(&str[i], str);
  i = size_t(s - str);
  s_prev = blf_utf8_find_prev_compose_hangul(s, str);
  i_prev = size_t(s_prev - str);

  i_tmp = i;
  g = blf_glyph_from_utf8_and_step(font, gc, nullptr, str, str_len, &i_tmp, nullptr);
  for (width_new = pen_x = 0; (s != nullptr && i > 0);
       i_next = i, i = i_prev, s = s_prev, g = g_prev, g_prev = nullptr, width_new = pen_x)
  {
    s_prev = blf_utf8_find_prev_compose_hangul(s, str);
    i_prev = size_t(s_prev - str);

    i_tmp = i_prev;
    g_prev = blf_glyph_from_utf8_and_step(font, gc, nullptr, str, str_len, &i_tmp, nullptr);
    BLI_assert(i_tmp == i ||
               /* TODO: proper handling of non UTF8 strings. */
               (blf_str_is_utf8_valid_lazy_init(str, str_len, is_utf8_valid) == 0));

    /* Skip kerning when the left-neighbor is a combining character. */
    const GlyphBLF *g_prev_kerning = (g_prev && !blf_glyph_is_combining(g_prev)) ? g_prev :
                                                                                   nullptr;
    if (blf_font_width_to_strlen_glyph_process(font, gc, g_prev_kerning, g, &pen_x, width)) {
      break;
    }
  }

  if (r_width) {
    *r_width = ft_pix_to_int(width_new);
  }

  blf_glyph_cache_release(font);
  return i_next ? *i_next : i;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Text Evaluation: Glyph Bound Box with Callback
 * \{ */

static void blf_font_boundbox_ex(FontBLF *font,
                                 GlyphCacheBLF *gc,
                                 const char *str,
                                 const size_t str_len,
                                 rcti *r_box,
                                 ResultBLF *r_info,
                                 ft_pix pen_y)
{
  GlyphStepData step = {};

  ft_pix box_xmin = ft_pix_from_int(32000);
  ft_pix box_xmax = ft_pix_from_int(-32000);
  ft_pix box_ymin = ft_pix_from_int(32000);
  ft_pix box_ymax = ft_pix_from_int(-32000);

  while ((step.i < str_len) && str[step.i]) {
    if (!blf_glyph_step(font, gc, step, str, str_len)) {
      continue;
    }

    const ft_pix gbox_xmin = std::min(step.pen_x, step.pen_x + step.g->box_xmin);
    /* Mono-spaced characters should only use advance. See #130385. */
    const ft_pix gbox_xmax = (font->flags & BLF_MONOSPACED) ?
                                 step.pen_x_right :
                                 std::max(step.pen_x_right, step.pen_x + step.g->box_xmax);
    const ft_pix gbox_ymin = step.g->box_ymin + pen_y + step.offset_y;
    const ft_pix gbox_ymax = step.g->box_ymax + pen_y + step.offset_y;

    box_xmin = std::min(gbox_xmin, box_xmin);
    box_ymin = std::min(gbox_ymin, box_ymin);

    box_xmax = std::max(gbox_xmax, box_xmax);
    box_ymax = std::max(gbox_ymax, box_ymax);
  }

  if (box_xmin > box_xmax) {
    box_xmin = 0;
    box_ymin = 0;
    box_xmax = 0;
    box_ymax = 0;
  }

  r_box->xmin = ft_pix_to_int_floor(box_xmin);
  r_box->xmax = ft_pix_to_int_ceil(box_xmax);
  r_box->ymin = ft_pix_to_int_floor(box_ymin);
  r_box->ymax = ft_pix_to_int_ceil(box_ymax);

  if (r_info) {
    r_info->lines = 1;
    r_info->width = ft_pix_to_int(step.pen_x_right);
  }
}
static void blf_font_boundbox__wrap(FontBLF *font,
                                    const BLFStyle &style,
                                    const char *str,
                                    size_t str_len,
                                    rcti *r_box,
                                    ResultBLF *r_info);

void blf_font_boundbox(FontBLF *font,
                       const BLFStyle &style,
                       const char *str,
                       const size_t str_len,
                       rcti *r_box,
                       ResultBLF *r_info)
{
  if (style.flags & BLF_WORD_WRAP) {
    blf_font_boundbox__wrap(font, style, str, str_len, r_box, r_info);
    return;
  }

  GlyphCacheBLF *gc = blf_glyph_cache_acquire(font, blf_glyph_style(font, style));
  blf_font_boundbox_ex(font, gc, str, str_len, r_box, r_info, 0);
  blf_glyph_cache_release(font);
}

void blf_font_boundbox_foreach_glyph(
    FontBLF *font,
    const BLFStyle &style,
    const char *str,
    const size_t str_len,
    bool (*user_fn)(const char *str, size_t str_step_ofs, const rcti *bounds, void *user_data),
    void *user_data)
{
  if (str_len == 0 || str[0] == 0) {
    /* Early exit. */
    return;
  }

  GlyphStepData step = {};

  GlyphCacheBLF *gc = blf_glyph_cache_acquire(font, blf_glyph_style(font, style));

  while ((step.i < str_len) && str[step.i]) {
    const size_t i_curr = step.i;
    if (!blf_glyph_step(font, gc, step, str, str_len)) {
      continue;
    }
    if (blf_glyph_is_combining(step.g)) [[unlikely]] {
      /* Ignore combining characters like diacritical marks. */
      continue;
    }
    rcti bounds;
    bounds.xmin = ft_pix_to_int_floor(step.pen_x) + ft_pix_to_int_floor(step.g->box_xmin);
    bounds.xmax = ft_pix_to_int_floor(step.pen_x) + ft_pix_to_int_ceil(step.g->box_xmax);
    bounds.ymin = ft_pix_to_int_floor(step.g->box_ymin);
    bounds.ymax = ft_pix_to_int_ceil(step.g->box_ymax);

    if (user_fn(str, i_curr, &bounds, user_data) == false) {
      break;
    }
  }

  blf_glyph_cache_release(font);
}

void blf_font_info_foreach_glyph(
    FontBLF *font,
    const BLFStyle &style,
    const char *str,
    size_t str_len,
    FunctionRef<void(int index, size_t byte_offset, int byte_len, int advance_x)> callback)
{
  GlyphCacheBLF *gc = blf_glyph_cache_acquire(font, blf_glyph_style(font, style));

  size_t byte_offset = 0;
  int index = 0;
  while (byte_offset <= str_len) {
    /* After the last character, report the null terminator without reading past the string. */
    uint charcode = 0;
    size_t byte_offset_next = byte_offset + 1;
    if (byte_offset < str_len) {
      byte_offset_next = byte_offset;
      charcode = BLI_str_utf8_as_unicode_step_safe(str, str_len, &byte_offset_next);
    }
    const GlyphBLF *g = blf_glyph_ensure(font, gc, charcode);
    const int advance_x = g ? ft_pix_to_int(g->advance_x) : 0;

    callback(index, byte_offset, int(byte_offset_next - byte_offset), advance_x);

    index++;
    byte_offset = byte_offset_next;
  }

  blf_glyph_cache_release(font);
}

struct CursorPositionForeachGlyph_Data {
  /** Horizontal position to test. */
  int location_x;
  /** Write the character offset here. */
  size_t r_offset;
};

static bool blf_cursor_position_foreach_glyph(const char * /*str*/,
                                              const size_t str_step_ofs,
                                              const rcti *bounds,
                                              void *user_data)
{
  CursorPositionForeachGlyph_Data *data = static_cast<CursorPositionForeachGlyph_Data *>(
      user_data);
  if (data->location_x < (bounds->xmin + bounds->xmax) / 2) {
    data->r_offset = str_step_ofs;
    return false;
  }
  return true;
}

size_t blf_str_offset_from_cursor_position(
    FontBLF *font, const BLFStyle &style, const char *str, size_t str_len, int location_x)
{
  /* Do not early exit if location_x <= 0, as this can result in an incorrect
   * offset for RTL text. Instead of offset of character responsible for first
   * glyph you'd get offset of first character, which could be the last glyph. */
  if (!str || !str[0] || !str_len) {
    return 0;
  }

  CursorPositionForeachGlyph_Data data{};
  data.location_x = location_x;
  data.r_offset = size_t(-1);

  blf_font_boundbox_foreach_glyph(
      font, style, str, str_len, blf_cursor_position_foreach_glyph, &data);

  if (data.r_offset == size_t(-1)) {
    /* We are to the right of the string, so return position of null terminator. */
    data.r_offset = BLI_strnlen(str, str_len);
  }
  else if (BLI_str_utf8_char_width_or_error(&str[data.r_offset]) == 0) {
    /* This is a combining character, so move to previous visible valid char. */
    int offset = int(data.r_offset);
    BLI_str_cursor_step_prev_utf8(str, int(str_len), &offset);
    data.r_offset = size_t(offset);
  }

  return data.r_offset;
}

struct StrOffsetToGlyphBounds_Data {
  size_t str_offset;
  rcti bounds;
};

static bool blf_str_offset_foreach_glyph(const char * /*str*/,
                                         const size_t str_step_ofs,
                                         const rcti *bounds,
                                         void *user_data)
{
  StrOffsetToGlyphBounds_Data *data = static_cast<StrOffsetToGlyphBounds_Data *>(user_data);
  if (data->str_offset == str_step_ofs) {
    data->bounds = *bounds;
    return false;
  }
  return true;
}

void blf_str_offset_to_glyph_bounds(
    FontBLF *font, const BLFStyle &style, const char *str, size_t str_offset, rcti *r_glyph_bounds)
{
  StrOffsetToGlyphBounds_Data data{};
  data.str_offset = str_offset;
  data.bounds = {0};

  blf_font_boundbox_foreach_glyph(
      font, style, str, str_offset + 1, blf_str_offset_foreach_glyph, &data);
  *r_glyph_bounds = data.bounds;
}

int blf_str_offset_to_cursor(FontBLF *font,
                             const BLFStyle &style,
                             const char *str,
                             const size_t str_len,
                             const size_t str_offset,
                             const int cursor_width)
{
  if (!str || !str[0]) {
    return 0;
  }

  /* Right edge of the previous character, if available. */
  rcti prev = {0};
  if (str_offset > 0) {
    blf_str_offset_to_glyph_bounds(font, style, str, str_offset - 1, &prev);
  }

  /* Left edge of the next character, if available. */
  rcti next = {0};
  if (str_offset < strlen(str)) {
    blf_str_offset_to_glyph_bounds(font, style, str, str_offset, &next);
  }

  if ((prev.xmax == prev.xmin) && next.xmax) {
    /* Nothing (or a space) to the left, so align to right character. */
    return next.xmin - (cursor_width / 2);
  }
  if ((prev.xmax != prev.xmin) && !next.xmax) {
    /* End of string, so align to last character. */
    return prev.xmax - (cursor_width / 2);
  }
  if (prev.xmax && next.xmax) {
    /* Between two characters, so use the center. */
    if (next.xmin >= prev.xmax || next.xmin == next.xmax) {
      return ((prev.xmax + next.xmin) - cursor_width) / 2;
    }
    /* A nicer center if reversed order - RTL. */
    return ((next.xmax + prev.xmin) - cursor_width) / 2;
  }
  if (!str_offset) {
    /* Start of string. */
    return 0 - cursor_width;
  }
  rcti box;
  blf_font_boundbox(font, style, str, str_len, &box, nullptr);
  return BLI_rcti_size_x(&box);
}

Vector<Bounds<int>> blf_str_selection_boxes(FontBLF *font,
                                            const BLFStyle &style,
                                            const char *str,
                                            size_t str_len,
                                            size_t sel_start,
                                            size_t sel_length)
{
  Vector<Bounds<int>> boxes;
  const int start = blf_str_offset_to_cursor(font, style, str, str_len, sel_start, 0);
  const int end = blf_str_offset_to_cursor(font, style, str, str_len, sel_start + sel_length, 0);
  boxes.append(Bounds(start, end));
  return boxes;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Text Evaluation: Word-Wrap with Callback
 * \{ */

/**
 * Generic function to add word-wrap support for other existing functions.
 *
 * Wraps on spaces and respects newlines.
 * Intentionally ignores non-unix newlines, tabs and more advanced text formatting.
 *
 * \note If we want rich text - we better have a higher level API to handle that
 * (color, bold, switching fonts... etc).
 */
static void blf_font_wrap_apply(FontBLF *font,
                                const BLFStyle &style,
                                const char *str,
                                const size_t str_len,
                                const int max_pixel_width,
                                BLFWrapMode mode,
                                ResultBLF *r_info,
                                void (*callback)(FontBLF *font,
                                                 GlyphCacheBLF *gc,
                                                 const char *str,
                                                 const size_t str_len,
                                                 ft_pix pen_y,
                                                 void *userdata),
                                void *userdata)
{
  GlyphStepData step = {};
  const GlyphBLF *g_prev = nullptr;
  ft_pix pen_y = 0;
  ft_pix line_width = 0;
  int lines = 0;

  /* Size of characters not shown at the end of the wrapped line. */
  size_t clip_bytes = 0;

  GlyphCacheBLF *gc = blf_glyph_cache_acquire(font, blf_glyph_style(font, style));

  /* #Metrics::height is rounded to pixel. Force minimum of one pixel. */
  const ft_pix line_height = std::max(ft_pix(gc->size_metrics.height), ft_pix_from_int(1));

  struct WordWrapVars {
    ft_pix wrap_width;
    size_t start, last[2];
  } wrap = {max_pixel_width != -1 ? ft_pix_from_int(max_pixel_width) : INT_MAX, 0, {0, 0}};

  // printf("%s wrapping (%d, %d) `%s`:\n", __func__, str_len, strlen(str), str);
  while ((step.i < str_len) && str[step.i]) {

    /* Wrap variables. */
    const size_t i_curr = step.i;
    bool do_draw = false;

    /* Step through even when the glyph is null (e.g. line feed), since control characters
     * like `\n` still drive wrapping. `step.i` is always advanced by `blf_glyph_step`. */
    blf_glyph_step(font, gc, step, str, str_len);

    const uint codepoint = BLI_str_utf8_as_unicode_safe(&str[i_curr]);
    const uint codepoint_prev = g_prev ? g_prev->c : 0;

    /**
     * Implementation Detail (UTF8).
     *
     * Take care with single byte offsets here,
     * since this is UTF8 we can't be sure a single byte is a single character.
     *
     * This is _only_ done when we know for sure the character is ASCII (newline or a space).
     */
    /* Ensure at least one character in the wrapped line.
     * Null glyphs (control characters) contribute no width so cannot cause overflow. */
    const bool overflows = (step.g != nullptr) && step.pen_x_right >= wrap.wrap_width &&
                           step.pen_x != 0;

    if (overflows && (wrap.start != wrap.last[0])) [[unlikely]] {
      do_draw = true;
    }
    else if (bool(mode & BLFWrapMode::HardLimit) && overflows && !blf_glyph_is_combining(step.g))
        [[unlikely]]
    {
      wrap.last[0] = i_curr;
      wrap.last[1] = i_curr;
      do_draw = true;
      clip_bytes = 0;
    }
    else if (((step.i < str_len) && str[step.i]) == 0) [[unlikely]] {
      /* Need check here for trailing newline, else we draw it. */
      wrap.last[0] = step.i + ((codepoint != '\n') ? 1 : 0);
      wrap.last[1] = step.i;
      do_draw = true;
      clip_bytes = 0;
    }
    else if (codepoint == '\n') [[unlikely]] {
      wrap.last[0] = i_curr + 1;
      wrap.last[1] = step.i;
      do_draw = true;
      clip_bytes = 1;
    }
    else if (codepoint != ' ' && (g_prev ? g_prev->c == ' ' : false)) [[unlikely]] {
      wrap.last[0] = i_curr;
      wrap.last[1] = i_curr;
      clip_bytes = 1;
    }
    else if (bool(mode & BLFWrapMode::Path)) [[unlikely]] {
      if (ELEM(codepoint, SEP, ' ', '?', '&', '=')) {
        /* Break and leave at the end of line. */
        wrap.last[0] = step.i;
        wrap.last[1] = step.i;
        clip_bytes = 0;
      }
      else if (ELEM(codepoint, '-', '_', '.', '%')) {
        /* Break and move to the next line. */
        wrap.last[0] = i_curr;
        wrap.last[1] = i_curr;
        clip_bytes = 0;
      }
    }
    else if (bool(mode & BLFWrapMode::Typographical) &&
             !BLI_str_utf32_char_is_breaking_space(codepoint) &&
             BLI_str_utf32_char_is_breaking_space(codepoint_prev)) [[unlikely]]
    {
      /* Optional break after space, removing it. */
      wrap.last[0] = i_curr;
      wrap.last[1] = i_curr;
      clip_bytes = BLI_str_utf8_from_unicode_len(codepoint_prev);
    }
    else if (bool(mode & BLFWrapMode::Typographical) &&
             BLI_str_utf32_char_is_optional_break_after(codepoint, codepoint_prev)) [[unlikely]]
    {
      /* Optional break after various characters, keeping it. */
      wrap.last[0] = step.i;
      wrap.last[1] = step.i;
      clip_bytes = 0;
    }
    else if (bool(mode & BLFWrapMode::Typographical) &&
             BLI_str_utf32_char_is_optional_break_before(codepoint, codepoint_prev)) [[unlikely]]
    {
      /* Optional break before various characters. */
      wrap.last[0] = i_curr;
      wrap.last[1] = i_curr;
      clip_bytes = 0;
    }

    if (do_draw) [[unlikely]] {
#if 0
      printf("(%03d..%03d)  `%.*s`\n",
             wrap.start,
             wrap.last[0],
             (wrap.last[0] - wrap.start) - 1,
             &str[wrap.start]);
#endif

      callback(font,
               gc,
               &str[wrap.start],
               std::min(wrap.last[0] - wrap.start - clip_bytes, str_len - wrap.start),
               pen_y,
               userdata);
      line_width = step.pen_x_right;
      wrap.start = wrap.last[0];
      blf_glyph_step_reset_for_newline(step);
      step.i = wrap.last[1];
      pen_y -= line_height;
      g_prev = nullptr;
      lines += 1;
      continue;
    }

    g_prev = step.g;
  }

  // printf("done! lines: %d, width, %d\n", lines, step.pen_x_right);

  if (r_info) {
    r_info->lines = lines;
    /* Width of last line only (with wrapped lines). */
    r_info->width = ft_pix_to_int(line_width);
  }

  blf_glyph_cache_release(font);
}

struct DrawWrapData {
  const DrawBLF *draw;
  const FontBufInfoBLF *buf_info;
};

/** Utility for #blf_font_draw__wrap. */
static void blf_font_draw__wrap_cb(FontBLF *font,
                                   GlyphCacheBLF *gc,
                                   const char *str,
                                   const size_t str_len,
                                   ft_pix pen_y,
                                   void *userdata)
{
  const DrawWrapData *data = static_cast<const DrawWrapData *>(userdata);
  blf_font_draw_ex(font, *data->draw, gc, str, str_len, nullptr, pen_y);
}
static void blf_font_draw__wrap(FontBLF *font,
                                const BLFStyle &style,
                                const DrawBLF &draw,
                                const char *str,
                                const size_t str_len,
                                ResultBLF *r_info)
{
  DrawWrapData data = {&draw, nullptr};
  blf_font_wrap_apply(font,
                      style,
                      str,
                      str_len,
                      style.wrap_width,
                      style.wrap_mode,
                      r_info,
                      blf_font_draw__wrap_cb,
                      &data);
}

/** Utility for #blf_font_boundbox__wrap. */
static void blf_font_boundbox_wrap_cb(FontBLF *font,
                                      GlyphCacheBLF *gc,
                                      const char *str,
                                      const size_t str_len,
                                      ft_pix pen_y,
                                      void *userdata)
{
  rcti *box = static_cast<rcti *>(userdata);
  rcti box_single;

  blf_font_boundbox_ex(font, gc, str, str_len, &box_single, nullptr, pen_y);
  BLI_rcti_union(box, &box_single);
}
static void blf_font_boundbox__wrap(FontBLF *font,
                                    const BLFStyle &style,
                                    const char *str,
                                    const size_t str_len,
                                    rcti *r_box,
                                    ResultBLF *r_info)
{
  r_box->xmin = 32000;
  r_box->xmax = -32000;
  r_box->ymin = 32000;
  r_box->ymax = -32000;

  blf_font_wrap_apply(font,
                      style,
                      str,
                      str_len,
                      style.wrap_width,
                      style.wrap_mode,
                      r_info,
                      blf_font_boundbox_wrap_cb,
                      r_box);

  if (r_box->xmin > r_box->xmax) {
    r_box->xmin = 0;
    r_box->ymin = 0;
    r_box->xmax = 0;
    r_box->ymax = 0;
  }
}

/** Utility for #blf_font_draw_buffer__wrap. */
static void blf_font_draw_buffer__wrap_cb(FontBLF *font,
                                          GlyphCacheBLF *gc,
                                          const char *str,
                                          const size_t str_len,
                                          const ft_pix pen_y,
                                          void *userdata)
{
  const DrawWrapData *data = static_cast<const DrawWrapData *>(userdata);
  blf_font_draw_buffer_ex(font, *data->draw, *data->buf_info, gc, str, str_len, pen_y, nullptr);
}
static void blf_font_draw_buffer__wrap(FontBLF *font,
                                       const BLFStyle &style,
                                       const DrawBLF &draw,
                                       const FontBufInfoBLF &buf_info,
                                       const char *str,
                                       const size_t str_len,
                                       ResultBLF *r_info)
{
  DrawWrapData data = {&draw, &buf_info};
  blf_font_wrap_apply(font,
                      style,
                      str,
                      str_len,
                      style.wrap_width,
                      style.wrap_mode,
                      r_info,
                      blf_font_draw_buffer__wrap_cb,
                      &data);
}

/** Wrap a StringRef. */
static void blf_font_string_wrap_cb(FontBLF * /*font*/,
                                    GlyphCacheBLF * /*gc*/,
                                    const char *str,
                                    const size_t str_len,
                                    const ft_pix /*pen_y*/,
                                    void *str_list_ptr)
{
  Vector<StringRef> *list = static_cast<Vector<StringRef> *>(str_list_ptr);
  StringRef line(str, str + str_len);
  list->append(line);
}

Vector<StringRef> blf_font_string_wrap(
    FontBLF *font, const BLFStyle &style, StringRef str, int max_pixel_width, BLFWrapMode mode)
{
  Vector<StringRef> list;
  blf_font_wrap_apply(font,
                      style,
                      str.data(),
                      size_t(str.size()),
                      max_pixel_width,
                      mode,
                      nullptr,
                      blf_font_string_wrap_cb,
                      &list);
  return list;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Font Query: Attributes
 * \{ */

BLFMetrics blf_font_metrics(FontBLF *font, const BLFStyle &style)
{
  const GlyphCacheBLF *gc = blf_glyph_cache_acquire(font, blf_glyph_style(font, style));
  const FT_Size_Metrics &size_metrics = gc->size_metrics;

  BLFMetrics metrics;
  metrics.ascender = ft_pix_to_int(ft_pix(size_metrics.ascender));
  metrics.descender = ft_pix_to_int(ft_pix(size_metrics.descender));
  /* Rounded to pixel by FreeType, force minimum of one pixel. */
  metrics.line_height = ft_pix_to_int(std::max(ft_pix(size_metrics.height), ft_pix_from_int(1)));
  metrics.max_advance = ft_pix_to_int(
      std::max(ft_pix(size_metrics.max_advance), ft_pix_from_int(1)));
  metrics.fixed_width = float(gc->fixed_width);
  metrics.bounds = gc->bounds;

  blf_glyph_cache_release(font);
  return metrics;
}

char *blf_display_name(FontBLF *font)
{
  std::unique_lock lock = blf_ft_lock();
  if (!blf_ensure_face(font) || !font->face->family_name) {
    return nullptr;
  }
  return BLI_sprintfN("%s %s", font->face->family_name, font->face->style_name);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Font Subsystem Init/Exit
 * \{ */

int blf_font_init()
{
  memset(&g_batch, 0, sizeof(g_batch));
  int err = FT_Init_FreeType(&ft_lib);
  if (err == FT_Err_Ok) {
    /* Create a FreeType cache manager. */
    err = FTC_Manager_New(ft_lib,
                          BLF_CACHE_MAX_FACES,
                          BLF_CACHE_MAX_SIZES,
                          BLF_CACHE_BYTES,
                          blf_cache_face_requester,
                          nullptr,
                          &ftc_manager);
    if (err == FT_Err_Ok) {
      /* Create a character-map cache to speed up glyph index lookups. */
      err = FTC_CMapCache_New(ftc_manager, &ftc_charmap_cache);
    }
  }
  return err;
}

void blf_font_exit()
{
  if (ftc_manager) {
    FTC_Manager_Done(ftc_manager);
  }
  if (ft_lib) {
    FT_Done_FreeType(ft_lib);
  }
  blf_batch_draw_exit();
}

void BLF_cache_flush_set_fn(void (*cache_flush_fn)())
{
  blf_draw_cache_flush = cache_flush_fn;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Font New/Free
 * \{ */

static void blf_font_fill(FontBLF *font)
{
  font->flags = BLF_FONT_NONE;
  font->bad_font = false;
  font->default_weight = 0;
  font->kerning_cache = nullptr;
  font->tex_size_max = -1;
}

/**
 * NOTE(@Harley): that the data the following function creates is not yet used.
 * But do not remove it as it will be used in the near future.
 */
static void blf_font_metrics(FT_Face face, FontMetrics *metrics)
{
  /* Members with non-zero defaults. */
  metrics->weight = 400;
  metrics->width = 1.0f;

  const TT_OS2 *os2_table = static_cast<const TT_OS2 *>(FT_Get_Sfnt_Table(face, FT_SFNT_OS2));
  if (os2_table) {
    /* The default (resting) font weight. */
    if (os2_table->usWeightClass >= 1 && os2_table->usWeightClass <= 1000) {
      metrics->weight = short(os2_table->usWeightClass);
    }

    /* Width value is one of integers 1-9 with known values. */
    if (os2_table->usWidthClass >= 1 && os2_table->usWidthClass <= 9) {
      switch (os2_table->usWidthClass) {
        case 1:
          metrics->width = 0.5f;
          break;
        case 2:
          metrics->width = 0.625f;
          break;
        case 3:
          metrics->width = 0.75f;
          break;
        case 4:
          metrics->width = 0.875f;
          break;
        case 5:
          metrics->width = 1.0f;
          break;
        case 6:
          metrics->width = 1.125f;
          break;
        case 7:
          metrics->width = 1.25f;
          break;
        case 8:
          metrics->width = 1.5f;
          break;
        case 9:
          metrics->width = 2.0f;
          break;
      }
    }

    metrics->strikeout_position = short(os2_table->yStrikeoutPosition);
    metrics->strikeout_thickness = short(os2_table->yStrikeoutSize);
    metrics->subscript_size = short(os2_table->ySubscriptYSize);
    metrics->subscript_xoffset = short(os2_table->ySubscriptXOffset);
    metrics->subscript_yoffset = short(os2_table->ySubscriptYOffset);
    metrics->superscript_size = short(os2_table->ySuperscriptYSize);
    metrics->superscript_xoffset = short(os2_table->ySuperscriptXOffset);
    metrics->superscript_yoffset = short(os2_table->ySuperscriptYOffset);
    metrics->family_class = short(os2_table->sFamilyClass);
    metrics->selection_flags = short(os2_table->fsSelection);
    metrics->first_charindex = short(os2_table->usFirstCharIndex);
    metrics->last_charindex = short(os2_table->usLastCharIndex);
    if (os2_table->version > 1) {
      metrics->cap_height = short(os2_table->sCapHeight);
      metrics->x_height = short(os2_table->sxHeight);
    }
  }

  /* The Post table usually contains a slant value, but in counter-clockwise degrees. */
  const TT_Postscript *post_table = static_cast<const TT_Postscript *>(
      FT_Get_Sfnt_Table(face, FT_SFNT_POST));
  if (post_table) {
    if (post_table->italicAngle != 0) {
      metrics->slant = float(post_table->italicAngle) / -65536.0f;
    }
  }

  /* Metrics copied from those gathered by FreeType. */
  metrics->units_per_EM = short(face->units_per_EM);
  metrics->ascender = short(face->ascender);
  metrics->descender = short(face->descender);
  metrics->line_height = short(face->height);
  metrics->max_advance_width = short(face->max_advance_width);
  metrics->max_advance_height = short(face->max_advance_height);
  metrics->underline_position = short(face->underline_position);
  metrics->underline_thickness = short(face->underline_thickness);
  metrics->num_glyphs = int(face->num_glyphs);

  if (metrics->cap_height == 0) {
    /* Calculate or guess cap height if it is not set in the font. */
    FT_UInt gi = FT_Get_Char_Index(face, uint('H'));
    if (gi && FT_Load_Glyph(face, gi, FT_LOAD_NO_SCALE | FT_LOAD_NO_BITMAP) == FT_Err_Ok) {
      metrics->cap_height = short(face->glyph->metrics.height);
    }
    else {
      metrics->cap_height = short(float(metrics->units_per_EM) * 0.7f);
    }
  }

  if (metrics->x_height == 0) {
    /* Calculate or guess x-height if it is not set in the font. */
    FT_UInt gi = FT_Get_Char_Index(face, uint('x'));
    if (gi && FT_Load_Glyph(face, gi, FT_LOAD_NO_SCALE | FT_LOAD_NO_BITMAP) == FT_Err_Ok) {
      metrics->x_height = short(face->glyph->metrics.height);
    }
    else {
      metrics->x_height = short(float(metrics->units_per_EM) * 0.5f);
    }
  }

  FT_UInt gi = FT_Get_Char_Index(face, uint('o'));
  if (gi && FT_Load_Glyph(face, gi, FT_LOAD_NO_SCALE | FT_LOAD_NO_BITMAP) == FT_Err_Ok) {
    metrics->o_proportion = float(face->glyph->metrics.width) / float(face->glyph->metrics.height);
  }

  if (metrics->ascender == 0) {
    /* Set a sane value for ascender if not set in the font. */
    metrics->ascender = short(float(metrics->units_per_EM) * 0.8f);
  }

  if (metrics->descender == 0) {
    /* Set a sane value for descender if not set in the font. */
    metrics->descender = metrics->ascender - metrics->units_per_EM;
  }

  if (metrics->weight == 400 && face->style_flags & FT_STYLE_FLAG_BOLD) {
    /* Normal weight yet this is an bold font, so set a sane weight value. */
    metrics->weight = 700;
  }

  if (metrics->slant == 0.0f && face->style_flags & FT_STYLE_FLAG_ITALIC) {
    /* No slant yet this is an italic font, so set a sane slant value. */
    metrics->slant = 8.0f;
  }

  if (metrics->underline_position == 0) {
    metrics->underline_position = short(float(metrics->units_per_EM) * -0.2f);
  }

  if (metrics->underline_thickness == 0) {
    metrics->underline_thickness = short(float(metrics->units_per_EM) * 0.07f);
  }

  if (metrics->strikeout_position == 0) {
    metrics->strikeout_position = short(float(metrics->x_height) * 0.6f);
  }

  if (metrics->strikeout_thickness == 0) {
    metrics->strikeout_thickness = metrics->underline_thickness;
  }

  if (metrics->subscript_size == 0) {
    metrics->subscript_size = short(float(metrics->units_per_EM) * 0.6f);
  }

  if (metrics->subscript_yoffset == 0) {
    metrics->subscript_yoffset = short(float(metrics->units_per_EM) * 0.075f);
  }

  if (metrics->superscript_size == 0) {
    metrics->superscript_size = short(float(metrics->units_per_EM) * 0.6f);
  }

  if (metrics->superscript_yoffset == 0) {
    metrics->superscript_yoffset = short(float(metrics->units_per_EM) * 0.35f);
  }

  metrics->valid = true;
}

/**
 * Extra FontBLF setup needed after it gets a Face. Called from the blf_cache_face_requester
 * callback.
 */
static void blf_setup_face(FontBLF *font)
{
  font->face_flags = font->face->face_flags;

  if (FT_HAS_MULTIPLE_MASTERS(font) && !font->variations) {
    FT_Get_MM_Var(font->face, &(font->variations));
  }

  if (!font->metrics.valid) {
    blf_font_metrics(font->face, &font->metrics);
  }

  if (FT_HAS_KERNING(font) && !font->kerning_cache) {
    /* Create kerning cache table and fill with value indicating "unset". */
    font->kerning_cache = MEM_new_uninitialized<KerningCacheBLF>(__func__);
    for (uint i = 0; i < KERNING_CACHE_TABLE_SIZE; i++) {
      for (uint j = 0; j < KERNING_CACHE_TABLE_SIZE; j++) {
        font->kerning_cache->ascii_table[i][j] = KERNING_ENTRY_UNSET;
      }
    }
  }
}

bool blf_ensure_face(FontBLF *font)
{
  if (font->face) {
    return true;
  }

  if (font->bad_font) {
    return false;
  }

  FT_Error err = FTC_Manager_LookupFace(ftc_manager, font, &font->face);

  if (err) {
    if (ELEM(err, FT_Err_Unknown_File_Format, FT_Err_Unimplemented_Feature)) {
      printf("Format of this font file is not supported\n");
    }
    else if (err == FT_Err_Invalid_CharMap_Handle) {
      printf("Can't set a character map!\n");
    }
    else {
      printf("Error encountered while opening font file\n");
    }
    font->bad_font = true;
    return false;
  }

  return true;
}

struct FaceDetails {
  char filename[50];
  uint coverage1;
  uint coverage2;
  uint coverage3;
  uint coverage4;
};

/* Details about the fallback fonts we ship, so that we can load only when needed.
 * Fixed width fonts must not be listed, as that is detected when loading the face. */
static const FaceDetails static_face_details[] = {
    {"Noto Sans CJK Regular.woff2",
     TT_UCR_HANGUL_JAMO,
     TT_UCR_CJK_SYMBOLS | TT_UCR_HIRAGANA | TT_UCR_KATAKANA | TT_UCR_BOPOMOFO | TT_UCR_CJK_MISC |
         TT_UCR_ENCLOSED_CJK_LETTERS_MONTHS | TT_UCR_CJK_COMPATIBILITY |
         TT_UCR_CJK_UNIFIED_IDEOGRAPHS | TT_UCR_CJK_COMPATIBILITY_IDEOGRAPHS |
         TT_UCR_HANGUL_COMPATIBILITY_JAMO | TT_UCR_HANGUL,
     TT_UCR_CJK_COMPATIBILITY_FORMS | TT_UCR_HALFWIDTH_FULLWIDTH_FORMS,
     0},
    {"NotoEmoji-VariableFont_wght.woff2", 0x80000003L, 0x241E4ACL, 0x14000000L, 0x4000000L},
    {"NotoSansArabic-VariableFont_wdth,wght.woff2",
     TT_UCR_ARABIC,
     uint(TT_UCR_ARABIC_PRESENTATION_FORMS_A),
     TT_UCR_ARABIC_PRESENTATION_FORMS_B,
     0},
    {"NotoSansArmenian-VariableFont_wdth,wght.woff2", TT_UCR_ARMENIAN, 0, 0, 0},
    {"NotoSansBengali-VariableFont_wdth,wght.woff2", TT_UCR_BENGALI, 0, 0, 0},
    {"NotoSansDevanagari-Regular.woff2", TT_UCR_DEVANAGARI, 0, 0, 0},
    {"NotoSansEthiopic-Regular.woff2", 0, 0, TT_UCR_ETHIOPIC, 0},
    {"NotoSansGeorgian-VariableFont_wdth,wght.woff2", TT_UCR_GEORGIAN, 0, 0, 0},
    {"NotoSansGujarati-Regular.woff2", TT_UCR_GUJARATI, 0, 0, 0},
    {"NotoSansGurmukhi-VariableFont_wdth,wght.woff2", TT_UCR_GURMUKHI, 0, 0, 0},
    {"NotoSansHebrew-Regular.woff2", TT_UCR_HEBREW, 0, 0, 0},
    {"NotoSansJavanese-Regular.woff2", 0x80000003L, 0x2000L, 0, 0},
    {"NotoSansKannada-VariableFont_wdth,wght.woff2", TT_UCR_KANNADA, 0, 0, 0},
    {"NotoSansKhmer-VariableFont_wdth,wght.woff2", 0, 0, TT_UCR_KHMER, 0},
    {"NotoSansMalayalam-VariableFont_wdth,wght.woff2", TT_UCR_MALAYALAM, 0, 0, 0},
    {"NotoSansMath-Regular.woff2", 0, TT_UCR_MATHEMATICAL_OPERATORS, 0, 0},
    {"NotoSansMyanmar-Regular.woff2", 0, 0, TT_UCR_MYANMAR, 0},
    {"NotoSansSymbols-VariableFont_wght.woff2", 0x3L, 0x200E4B4L, 0, 0},
    {"NotoSansSymbols2-Regular.woff2", 0x80000003L, 0x200E3E4L, 0x40020L, 0x580A048L},
    {"NotoSansTamil-VariableFont_wdth,wght.woff2", TT_UCR_TAMIL, 0, 0, 0},
    {"NotoSansTelugu-VariableFont_wdth,wght.woff2", TT_UCR_TELUGU, 0, 0, 0},
    {"NotoSansThai-VariableFont_wdth,wght.woff2", TT_UCR_THAI, 0, 0, 0},
};

/**
 * Create a new font from filename OR memory pointer.
 */
static FontBLF *blf_font_new_impl(const char *filepath,
                                  const char *mem_name,
                                  const uchar *mem,
                                  const size_t mem_size,
                                  const FontPropertyFlagsBLF flags)
{
  FontBLF *font = MEM_new<FontBLF>(__func__);

  font->mem_name = mem_name ? BLI_strdup(mem_name) : nullptr;
  font->filepath = filepath ? BLI_strdup(filepath) : nullptr;
  if (mem) {
    font->mem = mem;
    font->mem_size = mem_size;
  }
  blf_font_fill(font);
  font->flags = flags;
  font->ft_lib = ft_lib;

  /* If we have static details about this font file, we don't have to load the Face yet. */
  bool face_needed = true;

  if (font->filepath) {
    const char *filename = BLI_path_basename(font->filepath);
    for (int i = 0; i < int(ARRAY_SIZE(static_face_details)); i++) {
      if (BLI_path_cmp(static_face_details[i].filename, filename) == 0) {
        const FaceDetails *static_details = &static_face_details[i];
        font->unicode_ranges[0] = static_details->coverage1;
        font->unicode_ranges[1] = static_details->coverage2;
        font->unicode_ranges[2] = static_details->coverage3;
        font->unicode_ranges[3] = static_details->coverage4;
        face_needed = false;
        break;
      }
    }
  }

  if (face_needed) {
    std::unique_lock lock = blf_ft_lock();
    if (!blf_ensure_face(font)) {
      lock.unlock();
      blf_font_free(font);
      return nullptr;
    }

    if (FT_IS_FIXED_WIDTH(font)) {
      font->flags |= BLF_MONOSPACED;
    }
    font->default_weight = font->metrics.weight;

    /* Save TrueType table with bits to quickly test most unicode block coverage. */
    const TT_OS2 *os2_table = static_cast<const TT_OS2 *>(
        FT_Get_Sfnt_Table(font->face, FT_SFNT_OS2));
    if (os2_table) {
      font->unicode_ranges[0] = uint(os2_table->ulUnicodeRange1);
      font->unicode_ranges[1] = uint(os2_table->ulUnicodeRange2);
      font->unicode_ranges[2] = uint(os2_table->ulUnicodeRange3);
      font->unicode_ranges[3] = uint(os2_table->ulUnicodeRange4);
    }
  }

  /* Detect "Last resort" fonts. They have everything. Usually except last 5 bits. */
  if (font->unicode_ranges[0] == 0xffffffffU && font->unicode_ranges[1] == 0xffffffffU &&
      font->unicode_ranges[2] == 0xffffffffU && font->unicode_ranges[3] >= 0x7FFFFFFU)
  {
    font->flags |= BLF_LAST_RESORT;
  }

  return font;
}

FontBLF *blf_font_new_from_filepath(const char *filepath, const FontPropertyFlagsBLF flags)
{
  return blf_font_new_impl(filepath, nullptr, nullptr, 0, flags);
}

FontBLF *blf_font_new_from_mem(const char *mem_name, const uchar *mem, const size_t mem_size)
{
  return blf_font_new_impl(nullptr, mem_name, mem, mem_size, BLF_FONT_NONE);
}

void blf_font_free(FontBLF *font)
{
  blf_glyph_cache_clear(font);

  if (font->kerning_cache) {
    MEM_delete(font->kerning_cache);
  }

  {
    std::unique_lock lock = blf_ft_lock();
    if (font->variations) {
      FT_Done_MM_Var(font->ft_lib, font->variations);
    }
    /* Also when there is no face currently, as sizes may remain in the cache. */
    FTC_Manager_RemoveFaceID(ftc_manager, font);
    font->face = nullptr;
  }
  if (font->filepath) {
    MEM_delete(font->filepath);
  }
  if (font->mem_name) {
    MEM_delete(font->mem_name);
  }

  MEM_delete(font);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Font Configure
 * \{ */

float blf_size_round(const float size)
{
  /* FreeType uses fixed-point integers in 64ths. */
  return float(round_fl_to_uint(size * 64.0f)) / 64.0f;
}

GlyphStyleBLF blf_glyph_style(const FontBLF *font, const BLFStyle &style)
{
  GlyphStyleBLF glyph_style;
  glyph_style.size = blf_size_round(style.size);
  /* Use the same glyph cache for the font's default weight, whether explicit or zero. */
  glyph_style.weight = (style.weight == font->default_weight) ? 0 : style.weight;
  glyph_style.flags = style.flags & BLF_GLYPH_STYLE_FLAGS;
  return glyph_style;
}

FT_Size blf_ensure_size(FontBLF *font, const float size)
{
  FTC_ScalerRec scaler = {nullptr};
  scaler.face_id = font;
  scaler.width = 0;
  scaler.height = round_fl_to_uint(size * 64.0f);
  scaler.pixel = 0;
  scaler.x_res = BLF_DPI;
  scaler.y_res = BLF_DPI;

  /* Also makes the size active on the face. */
  FT_Size ft_size = nullptr;
  if (FTC_Manager_LookupSize(ftc_manager, &scaler, &ft_size) != FT_Err_Ok) {
    BLI_assert_unreachable();
    return nullptr;
  }
  return ft_size;
}

/** \} */

}  // namespace blender
