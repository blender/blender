/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup bke
 *
 * UDIM tiles of images, and the tile tokens in their file paths.
 */

#include "DNA_listBase.h"

#include "BLI_compiler_attrs.hh"
#include "BLI_span.hh"

namespace blender {

struct Image;
struct ImageTile;
struct ImageUser;
struct LinkData;

#define IMA_UDIM_MAX 2000

enum eUDIM_TILE_FORMAT {
  UDIM_TILE_FORMAT_NONE = 0,
  UDIM_TILE_FORMAT_UDIM = 1,
  UDIM_TILE_FORMAT_UVTILE = 2
};

/* -------------------------------------------------------------------- */
/** \name Tiles
 * \{ */

ImageTile *BKE_image_tile_get(Image *ima, int tile_number);
ImageTile *BKE_image_tile_from_iuser(Image *ima, const ImageUser *iuser);
/**
 * Get tile index for tiled images.
 * \return The string length.
 */
int BKE_image_tile_label(const Image *ima, const ImageTile *tile, MutableCStr label);
ImageTile *BKE_image_tile_add(Image *ima, int tile_number, const char *label);
bool BKE_image_tile_remove(Image *ima, ImageTile *tile);
void BKE_image_tile_reassign(Image *ima, ImageTile *tile, int new_tile_number);
void BKE_image_tiles_sort(Image *ima);
bool BKE_image_tile_fill(Image *ima, ImageTile *tile);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Tile Coordinates
 * \{ */

int BKE_image_tile_from_uv(Image *ima, const float uv[2], float r_uv[2], float r_ofs[2]);
void BKE_image_tile_uv(const Image *ima, const int tile_number, float r_uv[2]);
/**
 * Return the tile_number for the closest UDIM tile to `co`.
 */
int BKE_image_tile_find_nearest(const Image *image, const float co[2], float r_uv_offset[2])
    ATTR_NONNULL(2, 3);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Tile File Paths
 * \{ */

/**
 * Checks whether the given filepath refers to a UDIM tiled texture.
 * If yes, the range from the lowest to the highest tile is returned.
 *
 * \param filepath: may be modified to ensure a UDIM token is present.
 * \param tiles: may be filled even if the result ultimately is false!
 */
bool BKE_image_tiles_info(char *filepath,
                          ListBaseT<LinkData> *tiles,
                          int *r_tile_start,
                          int *r_tile_range);
/**
 * Checks if the filename portion of the path contains a UDIM token.
 */
bool BKE_image_tile_token_exists(char *filepath);
/**
 * Ensures that `filename` contains a UDIM token if we find a supported format pattern.
 * \note This must only be the name component (without slashes).
 */
void BKE_image_tile_token_ensure(MutableCStr filepath);
void BKE_image_tile_token_ensure_filename_only(MutableCStr filename);
/**
 * When provided with an absolute virtual `filepath`, check to see if at least
 * one concrete file exists.
 * NOTE: This function requires directory traversal and may be inefficient in time-critical,
 * or iterative, code paths.
 */
bool BKE_image_tile_filepath_exists(const char *filepath);
/**
 * Retrieves the UDIM token format and returns the pattern from the provided `filepath`.
 * The returned pattern is typically passed to either #BKE_image_tile_number_from_filepath or
 * #BKE_image_tile_filepath_from_number.
 */
[[nodiscard]] char *BKE_image_tile_strformat(const char *filepath,
                                             eUDIM_TILE_FORMAT *r_tile_format) ATTR_MALLOC;
bool BKE_image_tile_number_from_filepath(const char *filepath,
                                         const char *pattern,
                                         eUDIM_TILE_FORMAT tile_format,
                                         int *r_tile_number);
void BKE_image_tile_filepath_from_number(char *filepath,
                                         const char *pattern,
                                         eUDIM_TILE_FORMAT tile_format,
                                         int tile_number);

/** \} */

}  // namespace blender
