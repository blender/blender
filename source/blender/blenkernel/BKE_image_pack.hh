/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup bke
 *
 * Packing image files and buffers into the blend file, and autosave of image buffers.
 */

#include <cstddef>

namespace blender {

struct Image;
struct Main;
struct ReportList;

/* -------------------------------------------------------------------- */
/** \name Packing
 * \{ */

bool BKE_image_has_packedfile(const Image *image);
/**
 * High-level pack function.
 *
 * Packs image data, handling dirty state and raw data input.
 * Does nothing if image is already packed and not dirty (unless data is provided).
 */
void BKE_image_packfile_ensure(
    Main *bmain, Image *image, ReportList *reports, const char *data, int data_len);
void BKE_image_packfiles(ReportList *reports, Image *ima, const char *basepath);
void BKE_image_packfiles_from_mem(ReportList *reports, Image *ima, char *data, size_t data_len);
/**
 * Pack image buffers to memory, replacing existing packed files. Multi-layer images are not
 * supported, they keep their packed files and an error is reported.
 */
bool BKE_image_memorypack(Image *ima, ReportList *reports);
void BKE_image_free_packedfiles(Image *image);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Autosave
 * \{ */

/**
 * Pack the current buffer data as part of the autosave process.
 *
 * \see BKE_image_memorypack
 */
bool BKE_image_autosave_memorypack(Image *ima);
/**
 * Populate the runtime cache for an image based on the autosave information.
 */
void BKE_image_populate_cache_from_autosave(Image *ima);
/**
 * Clear the autosave information.
 *
 * \note At minimum, this should be called anytime the `packedfiles` list would be written to.
 */
void BKE_image_clear_autosave(Image *image);

/** \} */

}  // namespace blender
