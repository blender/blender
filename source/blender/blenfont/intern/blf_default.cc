/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup blf
 *
 * Default API, that uses Blender's user preferences for the default size.
 */

#include "DNA_userdef_types.h"

#include "BLF_api.hh"

#include "blf_internal.hh"

namespace blender {

/* Default style for interface text, with size in points without interface scale. */
static BLFStyle &default_style()
{
  static BLFStyle style = []() {
    BLFStyle style;
    /* Keep in sync with `UI_DEFAULT_TEXT_POINTS`. */
    style.size = 11.0f;
    return style;
  }();
  return style;
}

static int &default_mono_font()
{
  static int font_id = -1;
  return font_id;
}

void BLF_default_style_set(const BLFStyle &style, const int mono_fontid)
{
  /* Release references to the previous fonts. */
  for (const int font_id : {default_style().fontid, default_mono_font()}) {
    if (font_id != -1) {
      BLF_unload(font_id);
    }
  }
  default_style() = style;
  default_mono_font() = mono_fontid;
}

void blf_default_style_exit()
{
  /* All fonts are freed already. */
  default_style().fontid = -1;
  default_mono_font() = -1;
}

BLFStyle BLF_default_style()
{
  BLFStyle style = default_style();
  style.size *= UI_SCALE_FAC;
  return style;
}

BLFStyle BLF_default_mono_style()
{
  BLFStyle style = BLF_default_style();
  style.fontid = default_mono_font();
  /* The weight is for the proportional font, use the monospaced font's own design weight. */
  style.weight = 0;
  return style;
}

}  // namespace blender
