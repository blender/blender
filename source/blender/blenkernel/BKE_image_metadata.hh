/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup bke
 *
 * Image metadata, and stamping it into image buffers.
 */

#include "BLI_span.hh"

namespace blender {

struct ImBuf;
struct Object;
struct RenderResult;
struct Scene;
struct StampData;

/* -------------------------------------------------------------------- */
/** \name Stamp Data
 *
 * Metadata fields like frame, camera and render time, for writing to image files and drawing
 * into images.
 * \{ */

/**
 * Fills in the static stamp data (i.e. everything except things that can change per frame).
 * The caller is responsible for freeing the allocated memory.
 */
StampData *BKE_stamp_info_from_scene_static(const Scene *scene);
/** Stamp data from the metadata of \a ibuf. Free with #BKE_stamp_data_free. */
StampData *BKE_stamp_data_from_imbuf(ImBuf *ibuf);
StampData *BKE_stamp_data_copy(const StampData *stamp_data);
void BKE_stamp_data_free(StampData *stamp_data);

typedef void(StampCallback)(void *data, const char *propname, MutableCStr propvalue);

/**
 * Call \a callback for each field of \a stamp_data. With \a noskip, empty fields are included.
 */
void BKE_stamp_info_callback(void *data,
                             StampData *stamp_data,
                             StampCallback callback,
                             bool noskip);
/**
 * Check whether the given metadata field name translates to a known field of a stamp.
 */
bool BKE_stamp_is_known_field(const char *field_name);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Render Result Metadata
 * \{ */

/**
 * Fill in the stamp data of \a rr from the scene. With \a allocate_only, only ensure it exists.
 */
void BKE_render_result_stamp_info(Scene *scene,
                                  Object *camera,
                                  RenderResult *rr,
                                  bool allocate_only);
/** Add a custom metadata field to the stamp data of \a rr. */
void BKE_render_result_stamp_data(RenderResult *rr, const char *key, const char *value);
/** Set the stamp data of \a rr from the metadata of \a ibuf. */
void BKE_stamp_info_from_imbuf(RenderResult *rr, ImBuf *ibuf);
/** Write the stamp data of \a rr to the metadata of \a ibuf. */
void BKE_imbuf_stamp_info(const RenderResult *rr, ImBuf *ibuf);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Drawing
 * \{ */

/**
 * Draw the stamp text into \a ibuf. Field values come from \a stamp_data_template if not null,
 * otherwise from the scene and camera at the current frame.
 */
void BKE_image_stamp_buf(Scene *scene,
                         Object *camera,
                         const StampData *stamp_data_template,
                         ImBuf *ibuf);

/** \} */

}  // namespace blender
