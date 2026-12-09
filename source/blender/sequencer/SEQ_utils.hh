/* SPDX-FileCopyrightText: 2004 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup sequencer
 */

#include "DNA_listBase.h"
#include "DNA_scene_types.h"

#include "BKE_animsys.hh"

namespace blender {

struct bSound;
struct Mask;
struct Scene;
struct SeqTimelineChannel;
struct Strip;
struct StripElem;

namespace seq {

void strip_unique_name_set(Scene *scene, ListBaseT<Strip> *seqbasep, Strip *strip);
const char *get_default_stripname_by_type(int type);
const char *strip_give_name(const Strip *strip);
ListBaseT<Strip> *get_seqbase_from_strip(Strip *strip,
                                         ListBaseT<SeqTimelineChannel> **r_channels,
                                         int *r_offset);
const Strip *strip_topmost_get(const Scene *scene, int frame);
/**
 * In cases where we don't know the strip's listbase.
 */
ListBaseT<Strip> *get_seqbase_by_strip(const Scene *scene, Strip *strip);
/**
 * Only use as last resort when the StripElem is available but not the Strip.
 * (needed for RNA)
 */
Strip *strip_from_strip_elem(ListBaseT<Strip> *seqbase, StripElem *se);
Strip *get_strip_by_name(ListBaseT<Strip> *seqbase, const char *name, bool recursive);
Mask *active_mask_get(Scene *scene);
void alpha_mode_from_file_extension(Strip *strip);

/**
 * Check if an input referenced by this strip is valid (e.g. scene for a scene strip).
 * Note that this only checks data block references, for missing media referenced
 * by paths use #media_presence_is_missing.
 */
bool strip_has_valid_data(const Strip *strip);

void set_scale_to_fit(const Strip *strip,
                      int image_width,
                      int image_height,
                      int preview_width,
                      int preview_height,
                      eSeqImageFitMethod fit_method);
/**
 * Ensure \a strip has a unique name in \a scene. If animation data exists for it, it will be
 * duplicated and mapped onto the new name.
 *
 * \param bmain: If `nullptr`, no rename of external data referencing the renamed strip will happen
 * (e.g. dynoverride rule properties, animation or drivers...).
 * \param is_copy: Whether the rename is for a new copy of the strip, or if the actual strip is
 * 'just' being renamed. This will affect attempts to also rename other data (such as animation or
 * dynamic override). See also the #driver_map parameter doc below.
 * \param driver_map: Used to update driver paths to the new name. Pass an empty map when the strip
 * is a copy and the original still carries the old name.
 * See `BKE_animdata_build_driver_target_map`.
 */
void ensure_unique_name(
    Main *bmain, Strip *strip, Scene *scene, bool is_copy, const DriverMap &driver_map);

/**
 * Check whether a strip has missing media.
 * Results of the query for this strip will be cached into #MediaPresence cache. The cache
 * will be created on demand.
 */
bool media_presence_is_missing(Scene *scene, const Strip *strip);

/**
 * Set or change the missing media cache value for a given strip.
 */
void media_presence_set_missing(Scene *scene, const Strip *strip, bool missing);

/**
 * Invalidate media presence cache for the given strip.
 */
void media_presence_invalidate_strip(Scene *scene, const Strip *strip);

/**
 * Invalidate media presence cache for the given sound.
 */
void media_presence_invalidate_sound(Scene *scene, const bSound *sound);

/**
 * Free media presence cache, if it was created.
 */
void media_presence_free(Scene *scene);

}  // namespace seq
}  // namespace blender
