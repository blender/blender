/* SPDX-FileCopyrightText: 2009-2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup blf
 *
 * Main BlenFont (BLF) API, public functions for font handling.
 *
 * Wraps GPU display and FreeType.
 */

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <ft2build.h>

#include FT_FREETYPE_H
#include FT_GLYPH_H

#include "BLI_fileops.hh"
#include "BLI_math_rotation_c.hh"
#include "BLI_math_vector_c.hh"
#include "BLI_path_utils.hh"
#include "BLI_rect.hh"
#include "BLI_string.hh"
#include "BLI_threads.hh"

#include "BLF_api.hh"

#include "IMB_colormanagement.hh"

#include "GPU_matrix.hh"
#include "GPU_state.hh"

#include "blf_internal.hh"
#include "blf_internal_types.hh"

namespace blender {

#define BLF_RESULT_CHECK_INIT(r_info) \
  if (r_info) { \
    memset(r_info, 0, sizeof(*(r_info))); \
  } \
  ((void)0)

FontBLF *global_font[BLF_MAX_FONT] = {nullptr};
std::atomic<FontBLF *> global_fallback_font[BLF_MAX_FONT] = {};

/** Lock for loading and unloading, and iterating over #global_font. */
static Mutex g_blf_load_mutex;

static FontBLF *blf_get(int fontid)
{
  if (fontid >= 0 && fontid < BLF_MAX_FONT) {
    return global_font[fontid];
  }
  return nullptr;
}

int BLF_init()
{
  for (int i = 0; i < BLF_MAX_FONT; i++) {
    global_font[i] = nullptr;
  }

  return blf_font_init();
}

void BLF_exit()
{
  for (std::atomic<FontBLF *> &fallback_font : global_fallback_font) {
    fallback_font.store(nullptr);
  }

  for (int i = 0; i < BLF_MAX_FONT; i++) {
    FontBLF *font = global_font[i];
    if (font) {
      blf_font_free(font);
      global_font[i] = nullptr;
    }
  }

  blf_font_default_exit();
  blf_default_style_exit();
  blf_font_exit();
}

void BLF_cache_clear()
{
  std::lock_guard lock(g_blf_load_mutex);
  for (int i = 0; i < BLF_MAX_FONT; i++) {
    FontBLF *font = global_font[i];
    if (font) {
      blf_glyph_cache_clear(font);
    }
  }
}

/** Requires #g_blf_load_mutex. */
static int blf_search_by_mem(const uchar *mem, const int mem_size)
{
  for (int i = 0; i < BLF_MAX_FONT; i++) {
    const FontBLF *font = global_font[i];
    if (font && font->mem == mem && font->mem_size == size_t(mem_size)) {
      return i;
    }
  }

  return -1;
}

/** Requires #g_blf_load_mutex. */
static int blf_search_by_filepath(const char *filepath)
{
  for (int i = 0; i < BLF_MAX_FONT; i++) {
    const FontBLF *font = global_font[i];
    if ((font == nullptr) || (font->filepath == nullptr)) {
      continue;
    }
    if (BLI_path_cmp(font->filepath, filepath) == 0) {
      return i;
    }
  }

  return -1;
}

static int blf_search_available()
{
  /* ID 0 is never used, so the Python API can use it for the interface font. */
  for (int i = 1; i < BLF_MAX_FONT; i++) {
    if (!global_font[i]) {
      return i;
    }
  }

  return -1;
}

bool BLF_has_glyph(int fontid, uint unicode)
{
  FontBLF *font = blf_get(fontid);
  if (font) {
    std::unique_lock lock = blf_ft_lock();
    return blf_get_char_index(font, unicode) != FT_Err_Ok;
  }
  return false;
}

bool BLF_is_loaded_id(int fontid)
{
  return blf_get(fontid) != nullptr;
}

/** Requires #g_blf_load_mutex. */
static int blf_load_new(const char *filepath, const FontPropertyFlagsBLF flags)
{
  int i = blf_search_available();
  if (i == -1) {
    printf("Too many fonts!!!\n");
    return -1;
  }

  /* This isn't essential, it will just cause confusing behavior to load a font
   * that appears to succeed, then doesn't show up. */
  if (!BLI_exists(filepath)) {
    printf("Can't find font: %s\n", filepath);
    return -1;
  }

  FontBLF *font = blf_font_new_from_filepath(filepath, flags);

  if (!font) {
    printf("Can't load font: %s\n", filepath);
    return -1;
  }

  font->reference_count = 1;
  global_font[i] = font;
  return i;
}

/** Requires #g_blf_load_mutex. */
static void blf_fallback_font_add(FontBLF *font)
{
  for (std::atomic<FontBLF *> &fallback_font : global_fallback_font) {
    const FontBLF *existing = fallback_font.load(std::memory_order_relaxed);
    if (existing == font) {
      return;
    }
    if (existing == nullptr) {
      /* Release so other threads see the fully constructed font. */
      fallback_font.store(font, std::memory_order_release);
      return;
    }
  }
}

int blf_load_ex(const char *filepath, const FontPropertyFlagsBLF flags)
{
  std::lock_guard lock(g_blf_load_mutex);

  /* Check if we already load this font. */
  int i = blf_search_by_filepath(filepath);
  if (i >= 0) {
    global_font[i]->reference_count++;
  }
  else {
    i = blf_load_new(filepath, flags);
  }

  /* Also for an already loaded font, for example a bundled font used as interface font. */
  if (i >= 0 && (flags & BLF_DEFAULT)) {
    blf_fallback_font_add(global_font[i]);
  }
  return i;
}

int BLF_load(const char *filepath)
{
  return blf_load_ex(filepath, BLF_FONT_NONE);
}

void blf_add_reference(const int fontid)
{
  std::lock_guard lock(g_blf_load_mutex);
  FontBLF *font = blf_get(fontid);
  if (font) {
    font->reference_count++;
  }
}

/** Requires #g_blf_load_mutex. */
static int blf_load_mem_new(const char *name, const uchar *mem, int mem_size)
{
  int i = blf_search_available();
  if (i == -1) {
    printf("Too many fonts!!!\n");
    return -1;
  }

  if (!mem_size) {
    printf("Can't load font: %s from memory!!\n", name);
    return -1;
  }

  FontBLF *font = blf_font_new_from_mem(name, mem, mem_size);
  if (!font) {
    printf("Can't load font: %s from memory!!\n", name);
    return -1;
  }

  font->reference_count = 1;
  global_font[i] = font;
  return i;
}

int BLF_load_mem(const char *name, const uchar *mem, int mem_size)
{
  std::lock_guard lock(g_blf_load_mutex);

  /* Check if we already load this font. */
  const int i = blf_search_by_mem(mem, mem_size);
  if (i >= 0) {
    FontBLF *font = global_font[i];
    font->reference_count++;
    return i;
  }

  return blf_load_mem_new(name, mem, mem_size);
}

bool BLF_unload(int fontid)
{
  std::lock_guard lock(g_blf_load_mutex);
  FontBLF *font = blf_get(fontid);
  if (font) {
    BLI_assert(font->reference_count > 0);
    font->reference_count--;

    if (font->reference_count == 0) {
      blf_font_free(font);
      global_font[fontid] = nullptr;
      return true;
    }
  }
  return false;
}

int BLF_default_weight(int fontid)
{
  FontBLF *font = blf_get(fontid);
  if (font) {
    return font->metrics.weight;
  }
  return 400;
}

bool BLF_has_variable_weight(int fontid)
{
  const FontBLF *font = blf_get(fontid);
  if (font && font->variations) {
    for (int i = 0; i < int(font->variations->num_axis); i++) {
      if (font->variations->axis[i].tag == BLF_VARIATION_AXIS_WEIGHT) {
        return true;
      }
    }
  }
  return false;
}

/**
 * Round position to integer pixels, nudging away from half pixels.
 * \param aspect: Scale of the nudge, may be null.
 */
static void blf_position_round(float3 pos, const float aspect[3], int r_pos[3])
{
  for (int i = 0; i < 3; i++) {
    const float a = aspect ? aspect[i] : 1.0f;
    const float remainder = pos[i] - floorf(pos[i]);
    if (remainder > 0.4f && remainder < 0.6f) {
      if (remainder < 0.5f) {
        pos[i] -= 0.1f * a;
      }
      else {
        pos[i] += 0.1f * a;
      }
    }
    r_pos[i] = round_fl_to_int(pos[i]);
  }
}

void BLF_batch_draw_begin()
{
  BLI_assert(g_batch.enabled == false);
  g_batch.enabled = true;
}

void BLF_batch_draw_flush()
{
  if (g_batch.enabled) {
    blf_batch_draw();
  }
}

void BLF_batch_draw_end()
{
  BLI_assert(g_batch.enabled == true);
  blf_batch_draw(); /* Draw remaining glyphs */
  g_batch.enabled = false;
}

static DrawBLF blf_draw_from_params(const BLFDrawParams &params)
{
  DrawBLF draw;

  if (params.angle != 0.0f) {
    draw.flags |= BLF_ROTATION;
    draw.angle = params.angle;
  }
  if (params.aspect != float3(1.0f)) {
    draw.flags |= BLF_ASPECT;
    copy_v3_v3(draw.aspect, params.aspect);
  }
  if (params.clip_rect) {
    draw.flags |= BLF_CLIPPING;
    draw.clip_rec = *params.clip_rect;
  }
  if (params.shadow != FontShadowType::None) {
    draw.flags |= BLF_SHADOW;
    draw.shadow = params.shadow;
    draw.shadow_x = params.shadow_offset.x;
    draw.shadow_y = params.shadow_offset.y;
    rgba_float_to_uchar(draw.shadow_color, params.shadow_color);
  }

  rgba_float_to_uchar(draw.color, params.color);
  blf_position_round(params.position, (draw.flags & BLF_ASPECT) ? draw.aspect : nullptr, draw.pos);

  return draw;
}

static void blf_draw_gpu__start(const DrawBLF &draw)
{
  BLI_assert(BLI_thread_is_main());

  if ((draw.flags & (BLF_ROTATION | BLF_ASPECT)) == 0) {
    return; /* glyphs will be translated individually and batched. */
  }

  GPU_matrix_push();

  GPU_matrix_translate_3f(draw.pos[0], draw.pos[1], draw.pos[2]);

  if (draw.flags & BLF_ASPECT) {
    GPU_matrix_scale_3fv(draw.aspect);
  }

  if (draw.flags & BLF_ROTATION) {
    GPU_matrix_rotate_2d(RAD2DEG(draw.angle));
  }
}

static void blf_draw_gpu__end(const DrawBLF &draw)
{
  if ((draw.flags & (BLF_ROTATION | BLF_ASPECT)) != 0) {
    GPU_matrix_pop();
  }
}

void BLF_draw(const BLFStyle &style,
              const BLFDrawParams &params,
              const StringRef str,
              ResultBLF *r_info)
{
  BLF_RESULT_CHECK_INIT(r_info);

  FontBLF *font = blf_get(style.fontid);
  if (font == nullptr || str.is_empty() || str[0] == '\0') {
    return;
  }

  const DrawBLF draw = blf_draw_from_params(params);
  blf_draw_gpu__start(draw);
  blf_font_draw(font, style, draw, str.data(), str.size(), r_info);
  blf_draw_gpu__end(draw);
}

int BLF_draw_mono(const BLFStyle &style,
                  const BLFDrawParams &params,
                  const StringRef str,
                  const int char_width,
                  const int tab_columns)
{
  FontBLF *font = blf_get(style.fontid);
  if (font == nullptr || str.is_empty() || str[0] == '\0') {
    return 0;
  }

  const DrawBLF draw = blf_draw_from_params(params);
  blf_draw_gpu__start(draw);
  const int columns = blf_font_draw_mono(
      font, style, draw, str.data(), str.size(), char_width, tab_columns);
  blf_draw_gpu__end(draw);
  return columns;
}

void BLF_draw_svg_icon(uint icon_id,
                       float x,
                       float y,
                       float size,
                       const float color[4],
                       float outline_alpha,
                       bool multicolor,
                       FunctionRef<void(std::string &)> edit_source_cb)
{
#ifndef WITH_HEADLESS
  FontBLF *font = blf_get(BLF_default_style().fontid);
  if (font) {
    BLI_assert(BLI_thread_is_main());

    DrawBLF draw;
    draw.pos[0] = int(x);
    draw.pos[1] = int(y);
    draw.pos[2] = 0;
    if (color != nullptr) {
      rgba_float_to_uchar(draw.color, color);
    }
    else {
      draw.color[0] = draw.color[1] = draw.color[2] = draw.color[3] = 255;
    }

    blf_draw_svg_icon(font, draw, icon_id, size, outline_alpha, multicolor, edit_source_cb);
  }
#else
  UNUSED_VARS(icon_id, x, y, size, color, outline_alpha, multicolor, edit_source_cb);
#endif /* WITH_HEADLESS */
}

Array<uchar> BLF_svg_icon_bitmap(uint icon_id,
                                 float size,
                                 int *r_width,
                                 int *r_height,
                                 bool multicolor,
                                 FunctionRef<void(std::string &)> edit_source_cb)
{
#ifndef WITH_HEADLESS
  FontBLF *font = blf_get(BLF_default_style().fontid);
  if (font) {
    return blf_svg_icon_bitmap(font, icon_id, size, r_width, r_height, multicolor, edit_source_cb);
  }
#else
  UNUSED_VARS(icon_id, size, r_width, r_height, multicolor, edit_source_cb);
#endif /* WITH_HEADLESS */
  return {};
}

void BLF_info_foreach_glyph(
    const BLFStyle &style,
    const StringRef str,
    FunctionRef<void(int index, size_t byte_offset, int byte_len, int advance_x)> callback)
{
  FontBLF *font = blf_get(style.fontid);
  if (font != nullptr) {
    blf_font_info_foreach_glyph(font, style, str.data(), str.size(), callback);
  }
}

size_t BLF_str_offset_from_cursor_position(const BLFStyle &style,
                                           const StringRef str,
                                           const int location_x)
{
  FontBLF *font = blf_get(style.fontid);
  if (font) {
    return blf_str_offset_from_cursor_position(font, style, str.data(), str.size(), location_x);
  }
  return 0;
}

bool BLF_str_offset_to_glyph_bounds(const BLFStyle &style,
                                    const char *str,
                                    const size_t str_offset,
                                    rcti *r_glyph_bounds)
{
  FontBLF *font = blf_get(style.fontid);
  if (font) {
    blf_str_offset_to_glyph_bounds(font, style, str, str_offset, r_glyph_bounds);
    return true;
  }
  return false;
}

int BLF_str_offset_to_cursor(const BLFStyle &style,
                             const StringRef str,
                             const size_t str_offset,
                             const int cursor_width)
{
  FontBLF *font = blf_get(style.fontid);
  if (font) {
    return blf_str_offset_to_cursor(font, style, str.data(), str.size(), str_offset, cursor_width);
  }
  return 0;
}

Vector<Bounds<int>> BLF_str_selection_boxes(const BLFStyle &style,
                                            const StringRef str,
                                            const size_t sel_start,
                                            const size_t sel_length)
{
  FontBLF *font = blf_get(style.fontid);
  if (font) {
    return blf_str_selection_boxes(font, style, str.data(), str.size(), sel_start, sel_length);
  }
  return {};
}

size_t BLF_width_to_strlen(const BLFStyle &style,
                           const StringRef str,
                           const float width,
                           float *r_width)
{
  FontBLF *font = blf_get(style.fontid);
  int width_result = 0;
  const size_t ret = font ? blf_font_width_to_strlen(
                                font, style, str.data(), str.size(), int(width), &width_result) :
                            0;
  if (r_width) {
    *r_width = float(width_result);
  }
  return ret;
}

size_t BLF_width_to_rstrlen(const BLFStyle &style,
                            const StringRef str,
                            const float width,
                            float *r_width)
{
  FontBLF *font = blf_get(style.fontid);
  int width_result = 0;
  const size_t ret = font ? blf_font_width_to_rstrlen(
                                font, style, str.data(), str.size(), int(width), &width_result) :
                            0;
  if (r_width) {
    *r_width = float(width_result);
  }
  return ret;
}

void BLF_boundbox(const BLFStyle &style, const StringRef str, rcti *r_box, ResultBLF *r_info)
{
  FontBLF *font = blf_get(style.fontid);

  BLF_RESULT_CHECK_INIT(r_info);

  if (font) {
    blf_font_boundbox(font, style, str.data(), str.size(), r_box, r_info);
  }
  else {
    *r_box = {0, 0, 0, 0};
  }
}

/** Size of the string bounds. */
static float2 blf_size_impl(const BLFStyle &style, const StringRef str, ResultBLF *r_info)
{
  rcti box;
  BLF_boundbox(style, str, &box, r_info);
  return float2(BLI_rcti_size_x(&box), BLI_rcti_size_y(&box));
}

void BLF_width_and_height(const BLFStyle &style,
                          const StringRef str,
                          float *r_width,
                          float *r_height)
{
  const float2 size = blf_size_impl(style, str, nullptr);
  *r_width = size.x;
  *r_height = size.y;
}

float BLF_width(const BLFStyle &style, const StringRef str, ResultBLF *r_info)
{
  return blf_size_impl(style, str, r_info).x;
}

float BLF_height(const BLFStyle &style, const StringRef str, ResultBLF *r_info)
{
  return blf_size_impl(style, str, r_info).y;
}

BLFMetrics BLF_metrics(const BLFStyle &style)
{
  FontBLF *font = blf_get(style.fontid);
  return font ? blf_font_metrics(font, style) : BLFMetrics();
}

void blf_buffer_color_init(FontBufInfoBLF &buf_info)
{
  /* This will be written to scene linear image buffer, so convert to that. */
  IMB_colormanagement_srgb_to_scene_linear_v3(buf_info.col_float, buf_info.col_init);
  buf_info.col_float[3] = buf_info.col_init[3];

  /* Convert to the colorspace of the byte image buffer, assumed sRGB if not specified. */
  if (buf_info.colorspace) {
    float col_char[4];
    copy_v4_v4(col_char, buf_info.col_float);
    IMB_colormanagement_scene_linear_to_colorspace_v3(col_char, buf_info.colorspace);
    rgba_float_to_uchar(buf_info.col_char, col_char);
  }
  else {
    rgba_float_to_uchar(buf_info.col_char, buf_info.col_init);
  }
}

void BLF_draw_buffer(const BLFStyle &style,
                     const BLFDrawParams &params,
                     const BLFBuffer &buffer,
                     const StringRef str,
                     ResultBLF *r_info)
{
  BLF_RESULT_CHECK_INIT(r_info);
  BLI_assert(ELEM(buffer.channels, 1, 4));

  FontBLF *font = blf_get(style.fontid);
  if (font == nullptr || (buffer.float_data == nullptr && buffer.byte_data == nullptr)) {
    return;
  }

  FontBufInfoBLF buf_info = {};
  buf_info.fbuf = buffer.float_data;
  buf_info.cbuf = buffer.byte_data;
  buf_info.dims[0] = buffer.size.x;
  buf_info.dims[1] = buffer.size.y;
  buf_info.channel_count = buffer.channels;
  buf_info.colorspace = buffer.colorspace;
  copy_v4_v4(buf_info.col_init, params.color);
  blf_buffer_color_init(buf_info);

  const DrawBLF draw = blf_draw_from_params(params);
  blf_font_draw_buffer(font, style, draw, buf_info, str.data(), str.size(), r_info);
}

Vector<StringRef> BLF_string_wrap(const BLFStyle &style,
                                  StringRef str,
                                  const int max_pixel_width,
                                  BLFWrapMode mode)
{
  FontBLF *font = blf_get(style.fontid);
  if (!font) {
    return {};
  }
  return blf_font_string_wrap(font, style, str, max_pixel_width, mode);
}

char *BLF_display_name_from_file(const char *filepath)
{
  /* While listing font directories this function can be called simultaneously from a greater
   * number of threads than we want the FreeType cache to keep open at a time. Therefore open
   * with a separate FT_Library object and use FreeType calls directly to avoid any contention. */
  char *name = nullptr;
  FT_Library ft_library;
  if (FT_Init_FreeType(&ft_library) == FT_Err_Ok) {
    FT_Face face;
    if (FT_New_Face(ft_library, filepath, 0, &face) == FT_Err_Ok) {
      if (face->family_name) {
        name = BLI_sprintfN("%s %s", face->family_name, face->style_name);
      }
      FT_Done_Face(face);
    }
    FT_Done_FreeType(ft_library);
  }
  return name;
}

char *BLF_display_name_from_id(int fontid)
{
  FontBLF *font = blf_get(fontid);
  if (!font) {
    return nullptr;
  }

  return blf_display_name(font);
}

bool BLF_get_vfont_metrics(int fontid, float *ascend_ratio, float *em_ratio, float *scale)
{
  FontBLF *font = blf_get(fontid);
  if (!font) {
    return false;
  }

  std::unique_lock lock = blf_ft_lock();
  if (!blf_ensure_face(font)) {
    return false;
  }

  /* Copied without change from vfontdata_freetype.cc to ensure consistent sizing. */

  /* Blender default BFont is not "complete". */
  const bool complete_font = (font->face->ascender != 0) && (font->face->descender != 0) &&
                             (font->face->ascender != font->face->descender);

  if (complete_font) {
    /* We can get descender as well, but we simple store descender in relation to the ascender.
     * Also note that descender is stored as a negative number. */
    *ascend_ratio = float(font->face->ascender) / (font->face->ascender - font->face->descender);
  }
  else {
    *ascend_ratio = BLF_VFONT_METRICS_ASCEND_RATIO_DEFAULT;
    *em_ratio = BLF_VFONT_METRICS_EM_RATIO_DEFAULT;
  }

  /* Adjust font size */
  if (font->face->bbox.yMax != font->face->bbox.yMin) {
    *scale = float(1.0 / double(font->face->bbox.yMax - font->face->bbox.yMin));

    if (complete_font) {
      *em_ratio = float(font->face->ascender - font->face->descender) /
                  (font->face->bbox.yMax - font->face->bbox.yMin);
    }
  }
  else {
    *scale = BLF_VFONT_METRICS_SCALE_DEFAULT;
  }

  return true;
}

bool BLF_character_to_curves(int fontid,
                             uint unicode,
                             ListBaseT<Nurb> *nurbsbase,
                             const float scale,
                             bool use_fallback,
                             float *r_advance,
                             rctf *r_bounds)
{
  FontBLF *font = blf_get(fontid);
  if (!font) {
    return false;
  }
  return blf_character_to_curves(
      font, unicode, nurbsbase, scale, use_fallback, r_advance, r_bounds);
}

}  // namespace blender
