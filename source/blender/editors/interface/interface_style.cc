/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edinterface
 */

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "MEM_guardedalloc.h"

#include "DNA_userdef_types.h"

#include "BLI_listbase.hh"
#include "BLI_math_color_c.hh"
#include "BLI_rect.hh"
#include "BLI_string.hh"
#include "BLI_string_utf8.hh"
#include "BLI_utildefines.hh"

#include "BKE_global.hh"

#include "BLF_api.hh"

#include "CLG_log.h"

#include "interface_intern.hh"

#ifdef WIN32
#  include "BLI_math_base_c.hh" /* M_PI */
#endif

namespace blender::ui {

static CLG_LogRef LOG = {"ui.font"};

static BLFStyle fontstyle_blf_ex(const uiFontStyle *fs, float dpi_fac);

/* style + theme + layout-engine = UI */

/**
 * This is a complete set of layout rules, the 'state' of the Layout
 * Engine. Multiple styles are possible, defined via C or Python. Styles
 * get a name, and will typically get activated per region type, like
 * `Header`, or `Listview` or `Toolbar`. Properties of Style definitions
 * are:
 *
 * - default column properties, internal spacing, aligning, min/max width
 * - button alignment rules (for groups)
 * - label placement rules
 * - internal labeling or external labeling default
 * - default minimum widths for buttons/labels (in amount of characters)
 * - font types, styles and relative sizes for Panel titles, labels, etc.
 */

/* ********************************************** */

static uiStyle *style_new(ListBaseT<uiStyle> *styles, const char *name, short uifont_id)
{
  uiStyle *style = MEM_new_zeroed<uiStyle>(__func__);

  BLI_addtail(styles, style);
  STRNCPY_UTF8(style->name, name);

  style->panelzoom = 1.0; /* unused */

  style->paneltitle.uifont_id = uifont_id;
  style->paneltitle.points = UI_DEFAULT_TITLE_POINTS;
  style->paneltitle.character_weight = 400;

  style->grouplabel.uifont_id = uifont_id;
  style->grouplabel.points = UI_DEFAULT_TITLE_POINTS;
  style->grouplabel.character_weight = 400;

  style->widget.uifont_id = uifont_id;
  style->widget.points = UI_DEFAULT_TEXT_POINTS;
  style->widget.character_weight = 400;

  style->tooltip.uifont_id = uifont_id;
  style->tooltip.points = UI_DEFAULT_TOOLTIP_POINTS;
  style->tooltip.character_weight = 400;

  style->columnspace = 8;
  style->templatespace = 5;
  style->boxspace = 5;
  style->buttonspacex = 8;
  style->buttonspacey = 2;
  style->panelspace = 8;
  style->panelouter = 4;

  return style;
}

/* *************** draw ************************ */

static BLFStyle fontstyle_blf_ex(const uiFontStyle *fs, const float dpi_fac)
{
  /* Only a single interface font is supported, so #uiFontStyle.uifont_id is ignored. */
  const BLFStyle default_style = BLF_default_style();
  BLFStyle style;
  style.fontid = default_style.fontid;
  style.size = fs->points * dpi_fac;
  style.weight = fs->character_weight;
  style.flags = default_style.flags;
  if (fs->bold) {
    style.flags |= BLF_BOLD;
  }
  if (fs->italic) {
    style.flags |= BLF_ITALIC;
  }
  return style;
}

BLFStyle fontstyle_blf(const uiFontStyle *fs)
{
  return fontstyle_blf_ex(fs, UI_SCALE_FAC);
}

/**
 * Set the text shadow from the theme, does nothing when the theme shadow_type is set to 'NONE'.
 * \param use_outline: Always draw an outline without offset, see #FontStyleDrawParams.
 */
static void fontstyle_shadow_set(BLFDrawParams &params, const bool use_outline = false)
{
  const ThemeUI &tui = theme::theme_get()->tui;
  rgba_uchar_to_float(params.shadow_color, tui.text_shadow_color);

  if (use_outline) {
    params.shadow = FontShadowType::Outline;
    params.shadow_offset = int2(0);
    return;
  }

  params.shadow = FontShadowType(tui.text_shadow_type);
  params.shadow_offset = int2(int(UI_SCALE_FAC * tui.text_shadow_offset[0]),
                              int(UI_SCALE_FAC * tui.text_shadow_offset[1]));
}

void fontstyle_draw_ex(const uiFontStyle *fs,
                       const rcti *rect,
                       const char *str,
                       const size_t str_len,
                       const uchar col[4],
                       const FontStyleDrawParams *fs_params,
                       int *r_xofs,
                       int *r_yofs,
                       ResultBLF *r_info)
{
  int xofs = 0, yofs;

  BLFStyle style = fontstyle_blf(fs);
  if (fs_params->use_mono) {
    style.fontid = BLF_default_mono_style().fontid;
    style.weight = 0;
  }
  BLFDrawParams params;
  if (fs_params->word_clip) {
    params.clip_rect = *rect;
  }
  if (fs_params->use_shadow) {
    fontstyle_shadow_set(params, fs_params->use_outline);
  }
  if (fs_params->word_wrap == 1) {
    style.flags |= BLF_WORD_WRAP;
    style.wrap_width = fs_params->wrap_width;
    style.wrap_mode = fs_params->wrap_mode;
  }

  const StringRef text(str, BLI_strnlen(str, str_len));

  if (fs_params->word_wrap == 1) {
    /* Draw from bound-box top. */
    yofs = BLI_rcti_size_y(rect) - BLF_metrics(style).line_height;
  }
  else {
    /* Draw from bound-box center. */
    const BLFMetrics metrics = BLF_metrics(style);
    const int height = metrics.ascender + metrics.descender;
    yofs = ceil(0.5f * (BLI_rcti_size_y(rect) - height));
  }

  if (fs_params->align == UI_STYLE_TEXT_CENTER) {
    xofs = floor(0.5f * (BLI_rcti_size_x(rect) - BLF_width(style, text)));
  }
  else if (fs_params->align == UI_STYLE_TEXT_RIGHT) {
    xofs = BLI_rcti_size_x(rect) - BLF_width(style, text);
  }

  yofs = std::max(0, yofs);
  xofs = std::max(0, xofs);

  params.position = float3(rect->xmin + xofs, rect->ymin + yofs, 0.0f);
  rgba_uchar_to_float(params.color, col);

  BLF_draw(style, params, text, r_info);

  if (r_xofs) {
    *r_xofs = xofs;
  }
  if (r_yofs) {
    *r_yofs = yofs;
  }
}

void fontstyle_draw(const uiFontStyle *fs,
                    const rcti *rect,
                    const char *str,
                    const size_t str_len,
                    const uchar col[4],
                    const FontStyleDrawParams *fs_params)
{
  fontstyle_draw_ex(fs, rect, str, str_len, col, fs_params, nullptr, nullptr, nullptr);
}

void fontstyle_draw_multiline_clipped_ex(const uiFontStyle *fs,
                                         const rcti *rect,
                                         const char *str,
                                         const uchar col[4],
                                         const FontStyleAlign align,
                                         int *r_xofs,
                                         int *r_yofs,
                                         ResultBLF *r_info)
{
  int xofs = 0, yofs;

  const BLFStyle style = fontstyle_blf(fs);
  BLFDrawParams params;
  /* Recommended for testing: Results should be the same with or without BLF clipping since the
   * string is wrapped and shortened to fit. Disabling it can help spot issues. */
  params.clip_rect = *rect;
  fontstyle_shadow_set(params);
  rgba_uchar_to_float(params.color, col);

  const int max_width = BLI_rcti_size_x(rect);
  const int max_height = BLI_rcti_size_y(rect);
  const BLFMetrics metrics = BLF_metrics(style);
  const int line_height = metrics.line_height;
  const int max_line_count = max_height / line_height;

  char str_buf[UI_MAX_DRAW_STR];
  const Vector<StringRef> lines = text_clip_multiline_middle(
      fs, str, str_buf, max_width, max_line_count);

  BLI_assert(lines.size() <= max_line_count);

  /* Draw so that overall text is centered vertically. */
  yofs = (max_height + lines.size() * line_height) / 2.0f - metrics.ascender -
         /* Not sure subtracting the descender is always wanted,
          * gives best results where this is currently used. */
         metrics.descender / 2.0f;
  yofs = std::max(0, yofs);

  ResultBLF line_result = {0, 0};
  /* Draw each line with the given alignment. */
  for (StringRef line : lines) {
    /* String wrapping might have trailing/leading white-space. */
    line = line.trim();

    if (align == UI_STYLE_TEXT_CENTER) {
      xofs = floor(0.5f * (max_width - BLF_width(style, line)));
    }
    else if (align == UI_STYLE_TEXT_RIGHT) {
      xofs = max_width - BLF_width(style, line);
    }
    xofs = std::max(0, xofs);

    params.position = float3(rect->xmin + xofs, rect->ymin + yofs, 0.0f);
    BLF_draw(style, params, line, &line_result);

    yofs -= line_height;
  }

  if (r_info) {
    r_info->width = rect->xmin + xofs + line_result.width;
    r_info->lines = lines.size();
  }

  if (r_xofs) {
    *r_xofs = xofs;
  }
  if (r_yofs) {
    *r_yofs = yofs;
  }
}

void fontstyle_draw_multiline_clipped(const uiFontStyle *fs,
                                      const rcti *rect,
                                      const char *str,
                                      const uchar col[4],
                                      const FontStyleAlign align)
{
  fontstyle_draw_multiline_clipped_ex(fs, rect, str, col, align, nullptr, nullptr, nullptr);
}

void fontstyle_draw_rotated(const uiFontStyle *fs,
                            const rcti *rect,
                            const char *str,
                            const uchar col[4])
{
  float height;
  int xofs, yofs;
  rcti txtrect;

  const BLFStyle style = fontstyle_blf(fs);

  const BLFMetrics metrics = BLF_metrics(style);
  height = metrics.ascender + metrics.descender;
  /* becomes x-offset when rotated */
  xofs = ceil(0.5f * (BLI_rcti_size_y(rect) - height));

  /* ignore UI_STYLE, always aligned to top */

  /* Rotate counter-clockwise for now (assumes left-to-right language). */
  xofs += height;
  yofs = BLF_width(style, str) + 5;

  /* translate rect to vertical */
  txtrect.xmin = rect->xmin - BLI_rcti_size_y(rect);
  txtrect.ymin = rect->ymin - BLI_rcti_size_x(rect);
  txtrect.xmax = rect->xmin;
  txtrect.ymax = rect->ymin;

  BLFDrawParams params;
  /* clip is very strict, so we give it some space */
  /* clipping is done without rotation, so make rect big enough to contain both positions */
  params.clip_rect = rcti{
      txtrect.xmin - 1, rect->xmax + 1, txtrect.ymin - yofs - xofs - 4, rect->ymax + 4};
  params.position = float3(txtrect.xmin + xofs, txtrect.ymax - yofs, 0.0f);
  params.angle = M_PI_2;
  rgba_uchar_to_float(params.color, col);
  fontstyle_shadow_set(params);

  BLF_draw(style, params, str);
}

void fontstyle_draw_simple(
    const uiFontStyle *fs, float x, float y, const char *str, const uchar col[4])
{
  BLFDrawParams params;
  params.position = float3(x, y, 0.0f);
  rgba_uchar_to_float(params.color, col);
  BLF_draw(fontstyle_blf(fs), params, str);
}

void fontstyle_draw_simple_backdrop(const uiFontStyle *fs,
                                    float x,
                                    float y,
                                    const StringRef str,
                                    const float col_fg[4],
                                    const float col_bg[4])
{
  const BLFStyle style = fontstyle_blf(fs);

  {
    const int width = BLF_width(style, str);
    const BLFMetrics metrics = BLF_metrics(style);
    const int height = metrics.line_height;
    const int decent = metrics.descender;
    const float margin = height / 4.0f;

    rctf rect;
    rect.xmin = x - margin;
    rect.xmax = x + width + margin;
    rect.ymin = (y + decent) - margin;
    rect.ymax = (y + decent) + height + margin;
    draw_roundbox_corner_set(CNR_ALL);
    draw_roundbox_4fv(&rect, true, margin, col_bg);
  }

  BLFDrawParams params;
  params.position = float3(x, y, 0.0f);
  params.color = float4(col_fg);
  BLF_draw(style, params, str);
}

/* ************** helpers ************************ */

const uiStyle *style_get()
{
#if 0
  uiStyle *style = nullptr;
  /* offset is two struct uiStyle pointers */
  style = BLI_findstring(&U.uistyles, "Unifont Style", sizeof(style) * 2);
  return (style != nullptr) ? style : U.uistyles.first;
#else
  return U.uistyles.first();
#endif
}

const uiStyle *style_get_dpi()
{
  const uiStyle *style = style_get();
  static uiStyle _style;

  _style = *style;

  _style.columnspace = short(UI_SCALE_FAC * _style.columnspace);
  _style.templatespace = short(UI_SCALE_FAC * _style.templatespace);
  _style.boxspace = short(UI_SCALE_FAC * _style.boxspace);
  _style.buttonspacex = short(UI_SCALE_FAC * _style.buttonspacex);
  _style.buttonspacey = short(UI_SCALE_FAC * _style.buttonspacey);
  _style.panelspace = short(UI_SCALE_FAC * _style.panelspace);
  _style.panelouter = short(UI_SCALE_FAC * _style.panelouter);

  return &_style;
}

int fontstyle_string_width(const uiFontStyle *fs, const char *str)
{
  return int(BLF_width(fontstyle_blf(fs), str));
}

int fontstyle_string_width_with_block_aspect(const uiFontStyle *fs,
                                             const StringRef str,
                                             const float aspect)
{
  /* FIXME(@ideasman42): the final scale of the font is rounded which should be accounted for.
   * Failing to do so causes bad alignment when zoomed out very far in the node-editor. */
  return int(BLF_width(fontstyle_blf_ex(fs, UI_SCALE_FAC / aspect), str) * aspect);
}

int fontstyle_height_max(const uiFontStyle *fs)
{
  return BLF_metrics(fontstyle_blf(fs)).line_height;
}

/* ************** init exit ************************ */

void style_init()
{
  const uiStyle *style = U.uistyles.first();

  /* Recover from uninitialized DPI. */
  if (U.dpi == 0) {
    U.dpi = 72;
  }
  CLAMP(U.dpi, 48, 144);

  /* Load the built-in and fallback fonts, which stay loaded until exit. */
  BLF_load_font_stack();

  /* Release previously loaded fonts. Fonts that are still in use elsewhere remain loaded. */
  BLF_default_style_set(BLFStyle(), -1);

  uiFont *font_first = U.uifonts.first();

  /* default builtin */
  if (font_first == nullptr) {
    font_first = MEM_new_zeroed<uiFont>(__func__);
    BLI_addtail(&U.uifonts, font_first);
  }

  if (U.font_path_ui[0]) {
    STRNCPY(font_first->filepath, U.font_path_ui);
    font_first->uifont_id = UIFONT_CUSTOM1;
  }
  else {
    STRNCPY(font_first->filepath, "default");
    font_first->uifont_id = UIFONT_DEFAULT;
  }

  /* The default style takes over the font references. */
  BLFStyle default_style;
  if (font_first->uifont_id == UIFONT_DEFAULT) {
    font_first->blf_id = BLF_load_default();
  }
  else {
    font_first->blf_id = BLF_load(font_first->filepath);
    if (font_first->blf_id == -1) {
      font_first->blf_id = BLF_load_default();
    }
  }
  default_style.fontid = font_first->blf_id;

  if (font_first->blf_id == -1) {
    if (G.debug & G_DEBUG) {
      CLOG_WARN(&LOG, "%s: error, no fonts available", __func__);
    }
  }

  if (style == nullptr) {
    style = style_new(&U.uistyles, "Default Style", UIFONT_DEFAULT);
  }

  BLF_cache_flush_set_fn(widgetbase_draw_cache_flush);

  default_style.size = style->widget.points;
  default_style.weight = style->widget.character_weight;

  int mono_font_id = -1;
  if (U.font_path_ui_mono[0]) {
    mono_font_id = BLF_load(U.font_path_ui_mono);
  }
  if (mono_font_id == -1) {
    mono_font_id = BLF_load_mono_default();
  }

  /* Set default flags based on UI preferences (not render fonts) */
  {
    FontFlags flag_enable = BLF_NONE;

    if (U.text_render & USER_TEXT_HINTING_NONE) {
      flag_enable |= BLF_HINTING_NONE;
    }
    else if (U.text_render & USER_TEXT_HINTING_SLIGHT) {
      flag_enable |= BLF_HINTING_SLIGHT;
    }
    else if (U.text_render & USER_TEXT_HINTING_FULL) {
      flag_enable |= BLF_HINTING_FULL;
    }

    if (U.text_render & USER_TEXT_DISABLE_AA) {
      flag_enable |= BLF_MONOCHROME;
    }
    else {
      if (U.text_render & USER_TEXT_RENDER_SUBPIXELAA) {
        flag_enable |= BLF_RENDER_SUBPIXELAA;
      }
    }

    default_style.flags = flag_enable;
  }
  BLF_default_style_set(default_style, mono_font_id);
}

}  // namespace blender::ui
