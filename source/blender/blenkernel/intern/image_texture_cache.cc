/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 *
 * Texture cache files written by renderers next to images, for example Cycles `.tx` files.
 */

#include "BLI_fileops.hh"
#include "BLI_path_utils.hh"
#include "BLI_string.hh"
#include "BLI_string_ref.hh"

#include "BKE_image.hh"

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Texture Cache File Discovery
 * \{ */

/* Recognize a filename written by Cycles `unique_filename_tx`, which has the form
 * `<source_basename>.<digits>-<32 hex chars>.tx` */
static bool is_texture_cache_filename(StringRef relname, StringRef source_basename)
{
  if (!relname.endswith(".tx")) {
    return false;
  }
  relname = relname.drop_known_suffix(".tx");
  if (!relname.startswith(source_basename)) {
    return false;
  }
  relname = relname.drop_known_prefix(source_basename);
  if (!relname.startswith(".")) {
    return false;
  }
  relname = relname.drop_known_prefix(".");

  int64_t dash_pos = 0;
  while (dash_pos < relname.size() && relname[dash_pos] >= '0' && relname[dash_pos] <= '9') {
    dash_pos++;
  }
  if (dash_pos == 0 || dash_pos >= relname.size() || relname[dash_pos] != '-') {
    return false;
  }
  relname = relname.drop_prefix(dash_pos + 1);

  const int64_t hex_len = 32;
  if (relname.size() != hex_len) {
    return false;
  }
  for (const char c : relname) {
    if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) {
      return false;
    }
  }
  return true;
}

static void scan_texture_cache_dir(const char *dir,
                                   const char *source_filepath_abs,
                                   StringRef source_basename,
                                   FunctionRef<void(StringRef cache_filepath)> callback)
{
  if (!BLI_is_dir(dir)) {
    return;
  }

  direntry *filelist = nullptr;
  const uint nentries = BLI_filelist_dir_contents(dir, &filelist);
  for (uint i = 0; i < nentries; i++) {
    if (!(filelist[i].type & S_IFREG)) {
      continue;
    }
    if (!is_texture_cache_filename(StringRef(filelist[i].relname), source_basename)) {
      continue;
    }
    /* Defensive check to not emit the original source file path. */
    if (STREQ(filelist[i].path, source_filepath_abs)) {
      continue;
    }
    callback(StringRef(filelist[i].path));
  }
  BLI_filelist_free(filelist, nentries);
}

void BKE_image_texture_cache_filepaths_foreach(
    const char *source_filepath_abs,
    const char *texture_cache_dir,
    FunctionRef<void(StringRef cache_filepath)> callback)
{
  char source_dir[FILE_MAX];
  char source_basename[FILE_MAXFILE];
  BLI_path_split_dir_part(source_filepath_abs, source_dir);
  BLI_path_split_file_part(source_filepath_abs, source_basename);
  if (source_basename[0] == '\0') {
    return;
  }

  /* First look in user configured cache directory. */
  char user_dir[FILE_MAX] = "";
  if (texture_cache_dir && texture_cache_dir[0] != '\0') {
    if (BLI_path_is_abs_from_cwd(texture_cache_dir)) {
      STRNCPY(user_dir, texture_cache_dir);
    }
    else {
      BLI_path_join(user_dir, source_dir, texture_cache_dir);
    }
    BLI_path_normalize(user_dir);
  }

  /* Also look in default cache directory. */
  char default_dir[FILE_MAX];
  BLI_path_join(default_dir, source_dir, "blender_tx");
  BLI_path_normalize(default_dir);

  scan_texture_cache_dir(default_dir, source_filepath_abs, source_basename, callback);
  if (user_dir[0] != '\0' && !STREQ(user_dir, default_dir)) {
    scan_texture_cache_dir(user_dir, source_filepath_abs, source_basename, callback);
  }
}

/** \} */

}  // namespace blender
