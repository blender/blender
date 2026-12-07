/* SPDX-FileCopyrightText: 2011 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup blf
 *
 * API for loading default font files.
 */

#include <cstdio>

#include "BLF_api.hh"

#include "BLI_fileops.hh"
#include "BLI_path_utils.hh"

#include "BKE_appdir.hh"

#include "blf_internal.hh"
#include "blf_internal_types.hh"

#ifdef WIN32
#  include "BLI_winstuff.hh"
#endif

namespace blender {

static int blf_load_font_default(const char *filename, const FontPropertyFlagsBLF flags)
{
  const std::optional<std::string> dir = BKE_appdir_folder_id(BLENDER_DATAFILES,
                                                              BLF_DATAFILES_FONTS_DIR);
  if (!dir.has_value()) {
    fprintf(stderr,
            "%s: 'fonts' data path not found for '%s', will not be able to display text\n",
            __func__,
            filename);
    return -1;
  }

  char filepath[FILE_MAX];
  BLI_path_join(filepath, dir->c_str(), filename);

  return blf_load_ex(filepath, flags);
}

/* Built-in fonts and fallback font stack, loaded on first use and kept until #BLF_exit. */
struct BuiltinFonts {
  Mutex mutex;
  std::optional<int> proportional;
  std::optional<int> mono;
  bool font_stack_loaded = false;
};

static BuiltinFonts &builtin_fonts()
{
  static BuiltinFonts fonts;
  return fonts;
}

static int builtin_font_get(std::optional<int> &font_id,
                            const char *filename,
                            const FontPropertyFlagsBLF flags)
{
  std::lock_guard lock(builtin_fonts().mutex);
  if (!font_id) {
    font_id = blf_load_font_default(filename, flags);
  }
  return *font_id;
}

int BLF_builtin_font()
{
  return builtin_font_get(
      builtin_fonts().proportional, BLF_DEFAULT_PROPORTIONAL_FONT, BLF_DEFAULT);
}

int BLF_builtin_mono_font()
{
  return builtin_font_get(
      builtin_fonts().mono, BLF_DEFAULT_MONOSPACED_FONT, BLF_DEFAULT | BLF_MONOSPACED);
}

int BLF_load_default()
{
  const int font_id = BLF_builtin_font();
  blf_add_reference(font_id);
  return font_id;
}

int BLF_load_mono_default()
{
  const int font_id = BLF_builtin_mono_font();
  blf_add_reference(font_id);
  return font_id;
}

static void blf_load_datafiles_dir()
{
  const char *datafiles_fonts_dir = BLF_DATAFILES_FONTS_DIR SEP_STR;
  const std::optional<std::string> path = BKE_appdir_folder_id(BLENDER_DATAFILES,
                                                               datafiles_fonts_dir);
  if (!path.has_value()) {
    fprintf(stderr, "Font data directory \"%s\" could not be detected!\n", datafiles_fonts_dir);
    return;
  }

  direntry *file_list;
  uint file_list_num = BLI_filelist_dir_contents(path->c_str(), &file_list);
  for (int i = 0; i < file_list_num; i++) {
    if (S_ISDIR(file_list[i].s.st_mode)) {
      continue;
    }

    const char *filepath = file_list[i].path;
    if (!BLI_path_extension_check_n(filepath, ".ttf", ".otf", ".woff", ".woff2", nullptr)) {
      continue;
    }

    /* Attempt to load the font. */
    const int font_id = blf_load_ex(filepath, BLF_DEFAULT);
    if (font_id == -1) {
      fprintf(stderr, "Unable to load font: %s\n", filepath);
    }
  }
  BLI_filelist_free(file_list, file_list_num);
}

void BLF_load_font_stack()
{
  BLF_builtin_font();
  BLF_builtin_mono_font();
  {
    std::lock_guard lock(builtin_fonts().mutex);
    if (builtin_fonts().font_stack_loaded) {
      return;
    }
    builtin_fonts().font_stack_loaded = true;
  }
  blf_load_datafiles_dir();
}

void blf_font_default_exit()
{
  BuiltinFonts &fonts = builtin_fonts();
  std::lock_guard lock(fonts.mutex);
  fonts.proportional.reset();
  fonts.mono.reset();
  fonts.font_stack_loaded = false;
}

}  // namespace blender
