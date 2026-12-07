/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <climits>
#include <cstdlib>

#include "BLT_translation.hh"

#include "BKE_tracking.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_path.hh"

#include "rna_internal.hh"

#include "DNA_movieclip_types.h"
#include "DNA_object_types.h" /* SELECT */
#include "DNA_scene_types.h"
#include "DNA_tracking_types.h"

#include "WM_types.hh"

#ifdef RNA_RUNTIME

#  include "BLI_listbase.hh"
#  include "BLI_math_vector_c.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

#  include "BKE_anim_data.hh"
#  include "BKE_animsys.hh"
#  include "BKE_dynamic_override.hh"
#  include "BKE_global.hh"
#  include "BKE_movieclip.hh"
#  include "BKE_node_tree_update.hh"
#  include "BKE_report.hh"

#  include "DEG_depsgraph.hh"

#  include "WM_api.hh"

namespace blender {

static std::optional<std::string> rna_tracking_path(const PointerRNA * /*ptr*/)
{
  return "tracking";
}

static std::optional<std::string> rna_trackingSettings_path(const PointerRNA * /*ptr*/)
{
  return "tracking.settings";
}

static void rna_tracking_defaultSettings_patternUpdate(Main * /*bmain*/,
                                                       Scene * /*scene*/,
                                                       PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTracking *tracking = &clip->tracking;
  MovieTrackingSettings *settings = &tracking->settings;

  if (settings->default_search_size < settings->default_pattern_size) {
    settings->default_search_size = settings->default_pattern_size;
  }
}

static void rna_tracking_defaultSettings_searchUpdate(Main * /*bmain*/,
                                                      Scene * /*scene*/,
                                                      PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTracking *tracking = &clip->tracking;
  MovieTrackingSettings *settings = &tracking->settings;

  if (settings->default_pattern_size > settings->default_search_size) {
    settings->default_pattern_size = settings->default_search_size;
  }
}

static std::optional<std::string> rna_trackingTrack_path(const PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingTrack *track = static_cast<MovieTrackingTrack *>(ptr->data);
  /* Escaped object name, escaped track name, rest of the path. */
  char rna_path[MAX_NAME * 4 + 64];
  BKE_tracking_get_rna_path_for_track(&clip->tracking, track, rna_path);
  return rna_path;
}

static void rna_trackingTracks_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingObject *tracking_camera_object = BKE_tracking_object_get_camera(&clip->tracking);

  rna_iterator_listbase_begin(iter, ptr, &tracking_camera_object->tracks, nullptr);
}

static void rna_trackingPlaneTracks_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingObject *tracking_camera_object = BKE_tracking_object_get_camera(&clip->tracking);

  rna_iterator_listbase_begin(iter, ptr, &tracking_camera_object->plane_tracks, nullptr);
}

static PointerRNA rna_trackingReconstruction_get(PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingObject *tracking_camera_object = BKE_tracking_object_get_camera(&clip->tracking);

  return RNA_pointer_create_with_parent(
      *ptr, RNA_MovieTrackingReconstruction, &tracking_camera_object->reconstruction);
}

static void rna_trackingObjects_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);

  rna_iterator_listbase_begin(iter, ptr, &clip->tracking.objects, nullptr);
}

static int rna_tracking_active_object_index_get(PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);

  return clip->tracking.objectnr;
}

static void rna_tracking_active_object_index_set(PointerRNA *ptr, int value)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);

  clip->tracking.objectnr = value;
  BKE_tracking_dopesheet_tag_update(&clip->tracking);
}

static void rna_tracking_active_object_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);

  *min = 0;
  *max = max_ii(0, clip->tracking.tot_object - 1);
}

static PointerRNA rna_tracking_active_track_get(PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  const MovieTrackingObject *tracking_object = BKE_tracking_object_get_active(&clip->tracking);

  return RNA_pointer_create_with_parent(
      *ptr, RNA_MovieTrackingTrack, tracking_object->active_track);
}

static void rna_tracking_active_track_set(PointerRNA *ptr, PointerRNA value, ReportList *reports)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingTrack *track = static_cast<MovieTrackingTrack *>(value.data);
  MovieTrackingObject *tracking_object = BKE_tracking_object_get_active(&clip->tracking);
  int index = BLI_findindex(&tracking_object->tracks, track);

  if (index != -1) {
    tracking_object->active_track = track;
  }
  else {
    BKE_reportf(reports,
                RPT_ERROR,
                "Track '%s' is not found in the tracking object %s",
                track->name,
                tracking_object->name);
  }
}

static PointerRNA rna_tracking_active_plane_track_get(PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  const MovieTrackingObject *tracking_object = BKE_tracking_object_get_active(&clip->tracking);

  return RNA_pointer_create_with_parent(
      *ptr, RNA_MovieTrackingPlaneTrack, tracking_object->active_plane_track);
}

static void rna_tracking_active_plane_track_set(PointerRNA *ptr,
                                                PointerRNA value,
                                                ReportList *reports)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingPlaneTrack *plane_track = static_cast<MovieTrackingPlaneTrack *>(value.data);
  MovieTrackingObject *tracking_object = BKE_tracking_object_get_active(&clip->tracking);
  int index = BLI_findindex(&tracking_object->plane_tracks, plane_track);

  if (index != -1) {
    tracking_object->active_plane_track = plane_track;
  }
  else {
    BKE_reportf(reports,
                RPT_ERROR,
                "Plane track '%s' is not found in the tracking object %s",
                plane_track->name,
                tracking_object->name);
  }
}

static PointerRNA rna_tracking_object_active_track_get(PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  const MovieTrackingObject *tracking_object = BKE_tracking_object_get_active(&clip->tracking);

  return RNA_pointer_create_with_parent(
      *ptr, RNA_MovieTrackingTrack, tracking_object->active_track);
}

static void rna_tracking_object_active_track_set(PointerRNA *ptr,
                                                 PointerRNA value,
                                                 ReportList *reports)
{
  MovieTrackingTrack *track = static_cast<MovieTrackingTrack *>(value.data);
  MovieTrackingObject *tracking_object = static_cast<MovieTrackingObject *>(ptr->data);
  int index = BLI_findindex(&tracking_object->tracks, track);

  if (index != -1) {
    tracking_object->active_track = track;
  }
  else {
    BKE_reportf(reports,
                RPT_ERROR,
                "Track '%s' is not found in the tracking object %s",
                track->name,
                tracking_object->name);
  }
}

static PointerRNA rna_tracking_object_active_plane_track_get(PointerRNA *ptr)
{
  MovieTrackingObject *tracking_object = static_cast<MovieTrackingObject *>(ptr->data);

  return RNA_pointer_create_with_parent(
      *ptr, RNA_MovieTrackingPlaneTrack, tracking_object->active_plane_track);
}

static void rna_tracking_object_active_plane_track_set(PointerRNA *ptr,
                                                       PointerRNA value,
                                                       ReportList *reports)
{
  MovieTrackingPlaneTrack *plane_track = static_cast<MovieTrackingPlaneTrack *>(value.data);
  MovieTrackingObject *tracking_object = static_cast<MovieTrackingObject *>(ptr->data);
  int index = BLI_findindex(&tracking_object->plane_tracks, plane_track);

  if (index != -1) {
    tracking_object->active_plane_track = plane_track;
  }
  else {
    BKE_reportf(reports,
                RPT_ERROR,
                "Plane track '%s' is not found in the tracking object %s",
                plane_track->name,
                tracking_object->name);
  }
}

static void rna_trackingTrack_name_set(PointerRNA *ptr, const char *value)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingTrack *track = static_cast<MovieTrackingTrack *>(ptr->data);
  MovieTrackingObject *tracking_object = BKE_tracking_find_object_for_track(&clip->tracking,
                                                                            track);
  /* Store old name, for the animation fix later. */
  char old_name[sizeof(track->name)];
  STRNCPY_UTF8(old_name, track->name);
  /* Update the name, */
  STRNCPY_UTF8(track->name, value);
  BKE_tracking_track_unique_name(&tracking_object->tracks, track);
  /* Fix animation and dynoverride paths. */
  char rna_path_prefix[MAX_NAME * 2 + 64];
  BKE_tracking_get_rna_path_prefix_for_track(&clip->tracking, track, rna_path_prefix);
  if (Main *bmain = clip->id.owner_bmain_for_write()) {
    const std::string old_infix = RNA_path_name_to_infix(old_name);
    const std::string new_infix = RNA_path_name_to_infix(track->name);
    BKE_animdata_fix_paths(clip->id,
                           rna_path_prefix,
                           old_infix,
                           new_infix,
                           /* verify_paths= */ true,
                           *bmain);
    bke::dynoverride::fix_rna_paths_rename(*bmain,
                                           clip->id,
                                           rna_path_prefix,
                                           old_infix,
                                           new_infix,
                                           0,
                                           0,
                                           /*verify_paths=*/true,
                                           /*infix_is_name=*/false);
  }
}

static bool rna_trackingTrack_select_get(PointerRNA *ptr)
{
  MovieTrackingTrack *track = static_cast<MovieTrackingTrack *>(ptr->data);

  return TRACK_SELECTED(track);
}

static void rna_trackingTrack_select_set(PointerRNA *ptr, bool value)
{
  MovieTrackingTrack *track = static_cast<MovieTrackingTrack *>(ptr->data);

  if (value) {
    track->flag |= TRACK_SELECT;
    track->pat_flag |= TRACK_SELECT;
    track->search_flag |= TRACK_SELECT;
  }
  else {
    track->flag &= ~TRACK_SELECT;
    track->pat_flag &= ~TRACK_SELECT;
    track->search_flag &= ~TRACK_SELECT;
  }
}

static void rna_trackingPlaneMarker_frame_set(PointerRNA *ptr, int value)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTracking *tracking = &clip->tracking;
  MovieTrackingPlaneMarker *plane_marker = static_cast<MovieTrackingPlaneMarker *>(ptr->data);
  MovieTrackingPlaneTrack *plane_track_of_marker = nullptr;

  for (MovieTrackingObject &tracking_object : tracking->objects) {
    for (MovieTrackingPlaneTrack &plane_track : tracking_object.plane_tracks) {
      if (plane_marker >= plane_track.markers &&
          plane_marker < plane_track.markers + plane_track.markersnr)
      {
        plane_track_of_marker = &plane_track;
        break;
      }
    }

    if (plane_track_of_marker) {
      break;
    }
  }

  if (plane_track_of_marker) {
    MovieTrackingPlaneMarker new_plane_marker = *plane_marker;
    new_plane_marker.framenr = value;

    BKE_tracking_plane_marker_delete(plane_track_of_marker, plane_marker->framenr);
    BKE_tracking_plane_marker_insert(plane_track_of_marker, &new_plane_marker);
  }
}

static std::optional<std::string> rna_trackingPlaneTrack_path(const PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingPlaneTrack *plane_track = static_cast<MovieTrackingPlaneTrack *>(ptr->data);
  /* Escaped object name, escaped track name, rest of the path. */
  char rna_path[MAX_NAME * 4 + 64];
  BKE_tracking_get_rna_path_for_plane_track(&clip->tracking, plane_track, rna_path);
  return rna_path;
}

static void rna_trackingPlaneTrack_name_set(PointerRNA *ptr, const char *value)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingPlaneTrack *plane_track = static_cast<MovieTrackingPlaneTrack *>(ptr->data);
  MovieTrackingObject *tracking_object = BKE_tracking_find_object_for_plane_track(&clip->tracking,
                                                                                  plane_track);
  /* Store old name, for the animation fix later. */
  char old_name[sizeof(plane_track->name)];
  STRNCPY(old_name, plane_track->name);
  /* Update the name, */
  STRNCPY(plane_track->name, value);
  BKE_tracking_plane_track_unique_name(&tracking_object->plane_tracks, plane_track);
  /* Fix animation and dynoverrides paths. */
  if (Main *bmain = clip->id.owner_bmain_for_write()) {
    char rna_path[MAX_NAME * 2 + 64];
    BKE_tracking_get_rna_path_prefix_for_plane_track(&clip->tracking, plane_track, rna_path);
    const std::string old_infix = RNA_path_name_to_infix(old_name);
    const std::string new_infix = RNA_path_name_to_infix(plane_track->name);
    BKE_animdata_fix_paths(clip->id,
                           rna_path,
                           old_infix,
                           new_infix,
                           /* verify_paths= */ true,
                           *bmain);
    bke::dynoverride::fix_rna_paths_rename(*bmain,
                                           clip->id,
                                           rna_path,
                                           old_infix,
                                           new_infix,
                                           0,
                                           0,
                                           /*verify_paths=*/true,
                                           /*infix_is_name=*/false);
  }
}

static std::optional<std::string> rna_trackingCamera_path(const PointerRNA * /*ptr*/)
{
  return "tracking.camera";
}

static float rna_trackingCamera_focal_mm_get(PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingCamera *camera = &clip->tracking.camera;
  float val = camera->focal;

  if (clip->lastsize[0]) {
    val = val * camera->sensor_width / float(clip->lastsize[0]);
  }

  return val;
}

static void rna_trackingCamera_focal_mm_set(PointerRNA *ptr, float value)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingCamera *camera = &clip->tracking.camera;

  if (clip->lastsize[0]) {
    value = clip->lastsize[0] * value / camera->sensor_width;
  }

  if (value >= 0.0001f) {
    camera->focal = value;
  }
}

static void rna_trackingCamera_principal_point_pixels_get(PointerRNA *ptr,
                                                          float *r_principal_point_pixels)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  BKE_tracking_camera_principal_point_pixel_get(clip, r_principal_point_pixels);
}

static void rna_trackingCamera_principal_point_pixels_set(PointerRNA *ptr,
                                                          const float *principal_point_pixels)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  BKE_tracking_camera_principal_point_pixel_set(clip, principal_point_pixels);
}

static std::optional<std::string> rna_trackingStabilization_path(const PointerRNA * /*ptr*/)
{
  return "tracking.stabilization";
}

static bool rna_track_2d_stabilization(CollectionPropertyIterator * /*iter*/, void *data)
{
  MovieTrackingTrack *track = static_cast<MovieTrackingTrack *>(data);

  if ((track->flag & TRACK_USE_2D_STAB) == 0) {
    return true;
  }

  return false;
}

static bool rna_track_2d_stabilization_rotation(CollectionPropertyIterator * /*iter*/, void *data)
{
  MovieTrackingTrack *track = static_cast<MovieTrackingTrack *>(data);

  if ((track->flag & TRACK_USE_2D_STAB_ROT) == 0) {
    return true;
  }

  return false;
}

static void rna_tracking_stabTracks_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingObject *tracking_camera_object = BKE_tracking_object_get_camera(&clip->tracking);
  rna_iterator_listbase_begin(
      iter, ptr, &tracking_camera_object->tracks, rna_track_2d_stabilization);
}

static int rna_tracking_stabTracks_active_index_get(PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  return clip->tracking.stabilization.act_track;
}

static void rna_tracking_stabTracks_active_index_set(PointerRNA *ptr, int value)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  clip->tracking.stabilization.act_track = value;
}

static void rna_tracking_stabTracks_active_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);

  *min = 0;
  *max = max_ii(0, clip->tracking.stabilization.tot_track - 1);
}

static void rna_tracking_stabRotTracks_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingObject *tracking_camera_object = BKE_tracking_object_get_camera(&clip->tracking);
  rna_iterator_listbase_begin(
      iter, ptr, &tracking_camera_object->tracks, rna_track_2d_stabilization_rotation);
}

static int rna_tracking_stabRotTracks_active_index_get(PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  return clip->tracking.stabilization.act_rot_track;
}

static void rna_tracking_stabRotTracks_active_index_set(PointerRNA *ptr, int value)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  clip->tracking.stabilization.act_rot_track = value;
}

static void rna_tracking_stabRotTracks_active_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);

  *min = 0;
  *max = max_ii(0, clip->tracking.stabilization.tot_rot_track - 1);
}

static void rna_tracking_flushUpdate(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);

  BKE_ntree_update_tag_id_changed(bmain, &clip->id);
  BKE_ntree_update(*bmain);

  WM_main_add_notifier(NC_SCENE | ND_NODES, nullptr);
  WM_main_add_notifier(NC_SCENE, nullptr);
  DEG_id_tag_update(&clip->id, 0);
}

static void rna_tracking_resetIntrinsics(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTracking *tracking = &clip->tracking;

  if (tracking->camera.intrinsics) {
    BKE_tracking_distortion_free(static_cast<MovieDistortion *>(tracking->camera.intrinsics));
    tracking->camera.intrinsics = nullptr;
  }
}

static void rna_trackingObject_tracks_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  MovieTrackingObject *tracking_object = static_cast<MovieTrackingObject *>(ptr->data);
  rna_iterator_listbase_begin(iter, ptr, &tracking_object->tracks, nullptr);
}

static void rna_trackingObject_plane_tracks_begin(CollectionPropertyIterator *iter,
                                                  PointerRNA *ptr)
{
  MovieTrackingObject *tracking_object = static_cast<MovieTrackingObject *>(ptr->data);
  rna_iterator_listbase_begin(iter, ptr, &tracking_object->plane_tracks, nullptr);
}

static PointerRNA rna_trackingObject_reconstruction_get(PointerRNA *ptr)
{
  MovieTrackingObject *tracking_object = static_cast<MovieTrackingObject *>(ptr->data);
  return RNA_pointer_create_with_parent(
      *ptr, RNA_MovieTrackingReconstruction, &tracking_object->reconstruction);
}

static PointerRNA rna_tracking_active_object_get(PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingObject *tracking_object = static_cast<MovieTrackingObject *>(
      BLI_findlink(&clip->tracking.objects, clip->tracking.objectnr));

  return RNA_pointer_create_with_parent(*ptr, RNA_MovieTrackingObject, tracking_object);
}

static void rna_tracking_active_object_set(PointerRNA *ptr,
                                           PointerRNA value,
                                           ReportList * /*reports*/)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingObject *tracking_object = static_cast<MovieTrackingObject *>(value.data);
  const int index = BLI_findindex(&clip->tracking.objects, tracking_object);

  if (index != -1) {
    clip->tracking.objectnr = index;
  }
  else {
    clip->tracking.objectnr = 0;
  }
}

static void rna_trackingObject_name_set(PointerRNA *ptr, const char *value)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingObject *tracking_object = static_cast<MovieTrackingObject *>(ptr->data);

  STRNCPY_UTF8(tracking_object->name, value);

  BKE_tracking_object_unique_name(&clip->tracking, tracking_object);
}

static void rna_trackingObject_flushUpdate(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);

  WM_main_add_notifier(NC_OBJECT | ND_TRANSFORM, nullptr);
  DEG_id_tag_update(&clip->id, 0);
}

static void rna_trackingMarker_frame_set(PointerRNA *ptr, int value)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTracking *tracking = &clip->tracking;
  MovieTrackingMarker *marker = static_cast<MovieTrackingMarker *>(ptr->data);
  MovieTrackingTrack *track_of_marker = nullptr;

  for (MovieTrackingObject &tracking_object : tracking->objects) {
    for (MovieTrackingTrack &track : tracking_object.tracks) {
      if (marker >= track.markers && marker < track.markers + track.markersnr) {
        track_of_marker = &track;
        break;
      }
    }

    if (track_of_marker) {
      break;
    }
  }

  if (track_of_marker) {
    MovieTrackingMarker new_marker = *marker;
    new_marker.framenr = value;

    BKE_tracking_marker_delete(track_of_marker, marker->framenr);
    BKE_tracking_marker_insert(track_of_marker, &new_marker);
  }
}

static void rna_tracking_markerPattern_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  MovieTrackingMarker *marker = static_cast<MovieTrackingMarker *>(ptr->data);

  BKE_tracking_marker_clamp_search_size(marker);
}

static void rna_tracking_markerSearch_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  MovieTrackingMarker *marker = static_cast<MovieTrackingMarker *>(ptr->data);

  BKE_tracking_marker_clamp_search_size(marker);
}

static void rna_tracking_markerPattern_boundbox_get(PointerRNA *ptr, float *values)
{
  MovieTrackingMarker *marker = static_cast<MovieTrackingMarker *>(ptr->data);
  float min[2], max[2];

  BKE_tracking_marker_pattern_minmax(marker, min, max);

  copy_v2_v2(values, min);
  copy_v2_v2(values + 2, max);
}

static std::optional<std::string> rna_trackingDopesheet_path(const PointerRNA * /*ptr*/)
{
  return "tracking.dopesheet";
}

static void rna_trackingDopesheet_tagUpdate(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  MovieTrackingDopesheet *dopesheet = &clip->tracking.dopesheet;

  dopesheet->ok = 0;
}

/* API */

static MovieTrackingTrack *add_track_to_base(MovieClip *clip,
                                             MovieTracking *tracking,
                                             ListBaseT<MovieTrackingTrack> *tracksbase,
                                             const char *name,
                                             int frame)
{
  int width, height;
  MovieClipUser user = {};
  MovieTrackingTrack *track;

  user.framenr = 1;

  BKE_movieclip_get_size(clip, &user, &width, &height);

  track = BKE_tracking_track_add(tracking, tracksbase, 0, 0, frame, width, height);

  if (name && name[0]) {
    STRNCPY_UTF8(track->name, name);
    BKE_tracking_track_unique_name(tracksbase, track);
  }

  return track;
}

static MovieTrackingTrack *rna_trackingTracks_new(ID *id,
                                                  MovieTracking *tracking,
                                                  const char *name,
                                                  int frame)
{
  MovieClip *clip = id_cast<MovieClip *>(id);
  MovieTrackingObject *tracking_camera_object = BKE_tracking_object_get_camera(&clip->tracking);
  MovieTrackingTrack *track = add_track_to_base(
      clip, tracking, &tracking_camera_object->tracks, name, frame);

  WM_main_add_notifier(NC_MOVIECLIP | NA_EDITED, clip);

  return track;
}

static MovieTrackingTrack *rna_trackingObject_tracks_new(ID *id,
                                                         MovieTrackingObject *tracking_object,
                                                         const char *name,
                                                         int frame)
{
  MovieClip *clip = id_cast<MovieClip *>(id);
  MovieTrackingTrack *track = add_track_to_base(
      clip, &clip->tracking, &tracking_object->tracks, name, frame);

  WM_main_add_notifier(NC_MOVIECLIP | NA_EDITED, nullptr);

  return track;
}

static MovieTrackingObject *rna_trackingObject_new(MovieTracking *tracking, const char *name)
{
  MovieTrackingObject *tracking_object = BKE_tracking_object_add(tracking, name);

  WM_main_add_notifier(NC_MOVIECLIP | NA_EDITED, nullptr);

  return tracking_object;
}

static void rna_trackingObject_remove(MovieTracking *tracking,
                                      ReportList *reports,
                                      PointerRNA *object_ptr)
{
  MovieTrackingObject *tracking_object = static_cast<MovieTrackingObject *>(object_ptr->data);
  if (BKE_tracking_object_delete(tracking, tracking_object) == false) {
    BKE_reportf(reports, RPT_ERROR, "MovieTracking '%s' cannot be removed", tracking_object->name);
    return;
  }

  object_ptr->invalidate();

  WM_main_add_notifier(NC_MOVIECLIP | NA_EDITED, nullptr);
}

static MovieTrackingMarker *rna_trackingMarkers_find_frame(MovieTrackingTrack *track,
                                                           int framenr,
                                                           bool exact)
{
  if (exact) {
    return BKE_tracking_marker_get_exact(track, framenr);
  }
  else {
    return BKE_tracking_marker_get(track, framenr);
  }
}

static MovieTrackingMarker *rna_trackingMarkers_insert_frame(MovieTrackingTrack *track,
                                                             int framenr,
                                                             const float co[2])
{
  MovieTrackingMarker marker = {}, *new_marker;

  marker.framenr = framenr;
  copy_v2_v2(marker.pos, co);

  /* a bit arbitrary, but better than creating markers with zero pattern
   * which is forbidden actually
   */
  copy_v2_v2(marker.pattern_corners[0], track->markers[0].pattern_corners[0]);
  copy_v2_v2(marker.pattern_corners[1], track->markers[0].pattern_corners[1]);
  copy_v2_v2(marker.pattern_corners[2], track->markers[0].pattern_corners[2]);
  copy_v2_v2(marker.pattern_corners[3], track->markers[0].pattern_corners[3]);

  new_marker = BKE_tracking_marker_insert(track, &marker);

  WM_main_add_notifier(NC_MOVIECLIP | NA_EDITED, nullptr);

  return new_marker;
}

static void rna_trackingMarkers_delete_frame(MovieTrackingTrack *track, int framenr)
{
  if (track->markersnr == 1) {
    return;
  }

  BKE_tracking_marker_delete(track, framenr);

  WM_main_add_notifier(NC_MOVIECLIP | NA_EDITED, nullptr);
}

static MovieTrackingPlaneMarker *rna_trackingPlaneMarkers_find_frame(
    MovieTrackingPlaneTrack *plane_track, int framenr, bool exact)
{
  if (exact) {
    return BKE_tracking_plane_marker_get_exact(plane_track, framenr);
  }
  else {
    return BKE_tracking_plane_marker_get(plane_track, framenr);
  }
}

static MovieTrackingPlaneMarker *rna_trackingPlaneMarkers_insert_frame(
    MovieTrackingPlaneTrack *plane_track, int framenr)
{
  MovieTrackingPlaneMarker plane_marker = {}, *new_plane_marker;

  plane_marker.framenr = framenr;

  /* a bit arbitrary, but better than creating zero markers */
  copy_v2_v2(plane_marker.corners[0], plane_track->markers[0].corners[0]);
  copy_v2_v2(plane_marker.corners[1], plane_track->markers[0].corners[1]);
  copy_v2_v2(plane_marker.corners[2], plane_track->markers[0].corners[2]);
  copy_v2_v2(plane_marker.corners[3], plane_track->markers[0].corners[3]);

  new_plane_marker = BKE_tracking_plane_marker_insert(plane_track, &plane_marker);

  WM_main_add_notifier(NC_MOVIECLIP | NA_EDITED, nullptr);

  return new_plane_marker;
}

static void rna_trackingPlaneMarkers_delete_frame(MovieTrackingPlaneTrack *plane_track,
                                                  int framenr)
{
  if (plane_track->markersnr == 1) {
    return;
  }

  BKE_tracking_plane_marker_delete(plane_track, framenr);

  WM_main_add_notifier(NC_MOVIECLIP | NA_EDITED, nullptr);
}

static MovieTrackingObject *find_object_for_reconstruction(
    MovieTracking *tracking, MovieTrackingReconstruction *reconstruction)
{
  for (MovieTrackingObject &tracking_object : tracking->objects) {
    if (&tracking_object.reconstruction == reconstruction) {
      return &tracking_object;
    }
  }

  return nullptr;
}

static MovieReconstructedCamera *rna_trackingCameras_find_frame(
    ID *id, MovieTrackingReconstruction *reconstruction, int framenr)
{
  MovieClip *clip = id_cast<MovieClip *>(id);
  MovieTracking *tracking = &clip->tracking;
  MovieTrackingObject *tracking_object = find_object_for_reconstruction(tracking, reconstruction);
  return BKE_tracking_camera_get_reconstructed(tracking, tracking_object, framenr);
}

static void rna_trackingCameras_matrix_from_frame(ID *id,
                                                  MovieTrackingReconstruction *reconstruction,
                                                  int framenr,
                                                  float matrix[16])
{
  float mat[4][4];

  MovieClip *clip = id_cast<MovieClip *>(id);
  MovieTracking *tracking = &clip->tracking;
  MovieTrackingObject *tracking_object = find_object_for_reconstruction(tracking, reconstruction);
  BKE_tracking_camera_get_reconstructed_interpolate(tracking, tracking_object, framenr, mat);

  memcpy(matrix, mat, sizeof(float[4][4]));
}

}  // namespace blender

#else

namespace blender {

static const EnumPropertyItem tracker_motion_model[] = {
    {TRACK_MOTION_MODEL_HOMOGRAPHY,
     "Perspective",
     0,
     "Perspective",
     "Search for markers that are perspectively deformed (homography) between frames"},
    {TRACK_MOTION_MODEL_AFFINE,
     "Affine",
     0,
     "Affine",
     "Search for markers that are affine-deformed (t, r, k, and skew) between frames"},
    {TRACK_MOTION_MODEL_TRANSLATION_ROTATION_SCALE,
     "LocRotScale",
     0,
     "Location, Rotation & Scale",
     "Search for markers that are translated, rotated, and scaled between frames"},
    {TRACK_MOTION_MODEL_TRANSLATION_SCALE,
     "LocScale",
     0,
     "Location & Scale",
     "Search for markers that are translated and scaled between frames"},
    {TRACK_MOTION_MODEL_TRANSLATION_ROTATION,
     "LocRot",
     0,
     "Location & Rotation",
     "Search for markers that are translated and rotated between frames"},
    {TRACK_MOTION_MODEL_TRANSLATION,
     "Loc",
     0,
     "Location",
     "Search for markers that are translated between frames"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem pattern_match_items[] = {
    {TRACK_MATCH_KEYFRAME, "KEYFRAME", 0, "Keyframe", "Track pattern from keyframe to next frame"},
    {TRACK_MATCH_PREVIOUS_FRAME,
     "PREV_FRAME",
     0,
     "Previous frame",
     "Track pattern from current frame to next frame"},
    {0, nullptr, 0, nullptr, nullptr},
};

static void rna_def_trackingSettings(BlenderRNA *brna)
{
  static const EnumPropertyItem speed_items[] = {
      {0, "FASTEST", 0, "Fastest", "Track as fast as possible"},
      {TRACKING_SPEED_DOUBLE, "DOUBLE", 0, "Double", "Track with double speed"},
      {TRACKING_SPEED_REALTIME, "REALTIME", 0, "Realtime", "Track with realtime speed"},
      {TRACKING_SPEED_HALF, "HALF", 0, "Half", "Track with half of realtime speed"},
      {TRACKING_SPEED_QUARTER, "QUARTER", 0, "Quarter", "Track with quarter of realtime speed"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem cleanup_items[] = {
      {int(TrackingCleanAction::Select), "SELECT", 0, "Select", "Select unclean tracks"},
      {int(TrackingCleanAction::DeleteTrack),
       "DELETE_TRACK",
       0,
       "Delete Track",
       "Delete unclean tracks"},
      {int(TrackingCleanAction::DeleteSegment),
       "DELETE_SEGMENTS",
       0,
       "Delete Segments",
       "Delete unclean segments of tracks"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingSettings");
  srna.path_func("rna_trackingSettings_path")
      .label("Movie tracking settings")
      .description("Match moving settings");

  /* speed */
  srna.add_enum("speed")
      .animatable(false)
      .items(speed_items)
      .label("Speed")
      .description(
          "Limit speed of tracking to make visual feedback easier "
          "(this does not affect the tracking quality)")
      .translation_context(BLT_I18NCONTEXT_ID_MOVIECLIP);

  /* use keyframe selection */
  srna.add_bool("use_keyframe_selection")
      .animatable(false)
      .sdna("reconstruction_flag", TRACKING_USE_KEYFRAME_SELECTION)
      .label("Keyframe Selection")
      .description("Automatically select keyframes when solving camera/object motion");

  /* intrinsics refinement during bundle adjustment */

  srna.add_bool("refine_intrinsics_focal_length")
      .sdna("refine_camera_intrinsics", REFINE_FOCAL_LENGTH)
      .animatable(false)
      .label("Refine Focal Length")
      .description("Refine focal length during camera solving");

  srna.add_bool("refine_intrinsics_principal_point")
      .sdna("refine_camera_intrinsics", REFINE_PRINCIPAL_POINT)
      .animatable(false)
      .label("Refine Principal Point")
      .description("Refine principal point during camera solving");

  srna.add_bool("refine_intrinsics_radial_distortion")
      .sdna("refine_camera_intrinsics", REFINE_RADIAL_DISTORTION)
      .animatable(false)
      .label("Refine Radial")
      .description("Refine radial coefficients of distortion model during camera solving");

  srna.add_bool("refine_intrinsics_tangential_distortion")
      .sdna("refine_camera_intrinsics", REFINE_TANGENTIAL_DISTORTION)
      .animatable(false)
      .label("Refine Tangential")
      .description("Refine tangential coefficients of distortion model during camera solving");

  /* tool settings */

  /* distance */
  srna.add_float("distance")
      .animatable(false)
      .sdna("dist")
      .default_value(1.0f)
      .label("Distance")
      .description("Distance between two bundles used for scene scaling");

  /* frames count */
  srna.add_int("clean_frames")
      .animatable(false)
      .sdna("clean_frames")
      .range(0, INT_MAX)
      .label("Tracked Frames")
      .description("Effect on tracks which are tracked less than the specified amount of frames");

  /* re-projection error */
  srna.add_float("clean_error")
      .animatable(false)
      .sdna("clean_error")
      .range(0, FLT_MAX)
      .label("Reprojection Error")
      .description("Effect on tracks which have a larger re-projection error");

  /* cleanup action */
  srna.add_enum("clean_action")
      .sdna("clean_action")
      .animatable(false)
      .items(cleanup_items)
      .label("Action")
      .description("Cleanup action to execute");

  /* solver settings */
  srna.add_bool("use_tripod_solver")
      .animatable(false)
      .sdna("motion_flag", TRACKING_MOTION_TRIPOD)
      .label("Tripod Motion")
      .description("Use special solver to track a stable camera position, such as a tripod");

  /* default_limit_frames */
  srna.add_int("default_frames_limit")
      .animatable(false)
      .sdna("default_frames_limit")
      .range(0, SHRT_MAX)
      .label("Frames Limit")
      .description("Every tracking cycle, this number of frames are tracked");

  /* default_pattern_match */
  srna.add_enum("default_pattern_match")
      .animatable(false)
      .sdna("default_pattern_match")
      .items(pattern_match_items)
      .label("Pattern Match")
      .description("Track pattern from given frame when tracking marker to next frame");

  /* default_margin */
  srna.add_int("default_margin", PROP_PIXEL)
      .animatable(false)
      .sdna("default_margin")
      .range(0, 300)
      .label("Margin")
      .description("Default distance from image boundary at which marker stops tracking");

  /* default_tracking_motion_model */
  srna.add_enum("default_motion_model")
      .animatable(false)
      .items(tracker_motion_model)
      .label("Motion Model")
      .description("Default motion model to use for tracking");

  /* default_use_brute */
  srna.add_bool("use_default_brute")
      .sdna("default_algorithm_flag", TRACK_ALGORITHM_FLAG_USE_BRUTE)
      .label("Prepass")
      .description("Use a brute-force translation-only initialization when tracking")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* default_use_brute */
  srna.add_bool("use_default_mask")
      .sdna("default_algorithm_flag", TRACK_ALGORITHM_FLAG_USE_MASK)
      .label("Use Mask")
      .description(
          "Use a Grease Pencil data-block as a mask to use only specified areas of pattern "
          "when tracking")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* default_use_normalization */
  srna.add_bool("use_default_normalization")
      .sdna("default_algorithm_flag", TRACK_ALGORITHM_FLAG_USE_NORMALIZATION)
      .label("Normalize")
      .description("Normalize light intensities while tracking (slower)")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* default minimal correlation */
  srna.add_float("default_correlation_min")
      .animatable(false)
      .sdna("default_minimum_correlation")
      .range(0.0f, 1.0f)
      .step(0.05)
      .label("Correlation")
      .description(
          "Default minimum value of correlation between matched pattern and reference "
          "that is still treated as successful tracking");

  /* default pattern size */
  srna.add_int("default_pattern_size")
      .animatable(false)
      .sdna("default_pattern_size")
      .range(5, 1000)
      .update("rna_tracking_defaultSettings_patternUpdate")
      .label("Pattern Size")
      .description("Size of pattern area for newly created tracks");

  /* default search size */
  srna.add_int("default_search_size")
      .animatable(false)
      .sdna("default_search_size")
      .range(5, 1000)
      .update("rna_tracking_defaultSettings_searchUpdate")
      .label("Search Size")
      .description("Size of search area for newly created tracks");

  /* default use_red_channel */
  srna.add_bool("use_default_red_channel")
      .sdna_negative("default_flag", TRACK_DISABLE_RED)
      .label("Use Red Channel")
      .description("Use red channel from footage for tracking")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* default_use_green_channel */
  srna.add_bool("use_default_green_channel")
      .sdna_negative("default_flag", TRACK_DISABLE_GREEN)
      .label("Use Green Channel")
      .description("Use green channel from footage for tracking")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* default_use_blue_channel */
  srna.add_bool("use_default_blue_channel")
      .sdna_negative("default_flag", TRACK_DISABLE_BLUE)
      .label("Use Blue Channel")
      .description("Use blue channel from footage for tracking")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  srna.add_float("default_weight", PROP_FACTOR)
      .range(0.0f, 1.0f)
      .label("Weight")
      .description("Influence of newly created track on a final solution");

  /* ** object tracking ** */

  /* object distance */
  srna.add_float("object_distance")
      .animatable(false)
      .sdna("object_distance")
      .label("Distance")
      .description("Distance between two bundles used for object scaling")
      .range(0.001, 10000)
      .default_value(1.0f)
      .step(1);
}

static void rna_def_trackingCamera(BlenderRNA *brna)
{
  static const EnumPropertyItem distortion_model_items[] = {
      {TRACKING_DISTORTION_MODEL_POLYNOMIAL,
       "POLYNOMIAL",
       0,
       "Polynomial",
       "Radial distortion model which fits common cameras"},
      {TRACKING_DISTORTION_MODEL_DIVISION,
       "DIVISION",
       0,
       "Divisions",
       "Division distortion model which "
       "better represents wide-angle cameras"},
      {TRACKING_DISTORTION_MODEL_NUKE, "NUKE", 0, "Nuke", "Nuke distortion model"},
      {TRACKING_DISTORTION_MODEL_BROWN, "BROWN", 0, "Brown", "Brown-Conrady distortion model"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem camera_units_items[] = {
      {CAMERA_UNITS_PX, "PIXELS", 0, "px", "Use pixels for units of focal length"},
      {CAMERA_UNITS_MM, "MILLIMETERS", 0, "mm", "Use millimeters for units of focal length"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingCamera");
  srna.path_func("rna_trackingCamera_path")
      .label("Movie tracking camera data")
      .description("Match-moving camera data for tracking");

  /* Distortion model */
  srna.add_enum("distortion_model")
      .animatable(false)
      .items(distortion_model_items)
      .label("Distortion Model")
      .description("Distortion model used for camera lenses")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_resetIntrinsics");

  /* Sensor */
  srna.add_float("sensor_width")
      .sdna("sensor_width")
      .animatable(false)
      .range(0.0f, 500.0f)
      .label("Sensor")
      .description("Width of CCD sensor in millimeters")
      .update(NC_MOVIECLIP | NA_EDITED);

  /* Focal Length */
  srna.add_float("focal_length")
      .sdna("focal")
      .animatable(false)
      .range(0.0001f, FLT_MAX)
      .soft_range(0.0001f, 5000.0f)
      .step(1)
      .precision(2)
      .funcs("rna_trackingCamera_focal_mm_get", "rna_trackingCamera_focal_mm_set")
      .label("Focal Length")
      .description("Camera's focal length")
      .update(NC_MOVIECLIP | NA_EDITED);

  /* Focal Length in pixels */
  srna.add_float("focal_length_pixels")
      .sdna("focal")
      .animatable(false)
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 5000.0f)
      .step(1)
      .precision(2)
      .label("Focal Length")
      .description("Camera's focal length")
      .update(NC_MOVIECLIP | NA_EDITED);

  /* Units */
  srna.add_enum("units")
      .sdna("units")
      .animatable(false)
      .items(camera_units_items)
      .label("Units")
      .description("Units used for camera focal length");

  /* Principal Point */
  srna.add_float_array("principal_point", 2)
      .sdna("principal_point")
      .range(-1, 1)
      .step(0.1)
      .animatable(false)
      .label("Principal Point")
      .description("Optical center of lens")
      .update(NC_MOVIECLIP | NA_EDITED);

  /* Principal Point, in pixels */
  srna.add_float_array("principal_point_pixels", 2, PROP_PIXEL)
      .animatable(false)
      .funcs("rna_trackingCamera_principal_point_pixels_get",
             "rna_trackingCamera_principal_point_pixels_set")
      .label("Principal Point")
      .description("Optical center of lens in pixels")
      .update(NC_MOVIECLIP | NA_EDITED);

  /* Radial distortion parameters */
  srna.add_float("k1")
      .sdna("k1")
      .animatable(false)
      .soft_range(-10, 10)
      .step(0.1)
      .label("K1")
      .description("First coefficient of third order polynomial radial distortion")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_flushUpdate");

  srna.add_float("k2")
      .sdna("k2")
      .animatable(false)
      .soft_range(-10, 10)
      .step(0.1)
      .label("K2")
      .description("Second coefficient of third order polynomial radial distortion")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_flushUpdate");

  srna.add_float("k3")
      .sdna("k3")
      .animatable(false)
      .soft_range(-10, 10)
      .step(0.1)
      .label("K3")
      .description("Third coefficient of third order polynomial radial distortion")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_flushUpdate");

  /* Division distortion parameters */
  srna.add_float("division_k1")
      .animatable(false)
      .soft_range(-10, 10)
      .step(0.1)
      .label("K1")
      .description("First coefficient of second order division distortion")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_flushUpdate");

  srna.add_float("division_k2")
      .animatable(false)
      .soft_range(-10, 10)
      .step(0.1)
      .label("K2")
      .description("Second coefficient of second order division distortion")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_flushUpdate");

  /* Nuke distortion parameters */
  srna.add_float("nuke_k1")
      .animatable(false)
      .soft_range(-10, 10)
      .step(0.1)
      .label("K1")
      .description("First coefficient of second order Nuke distortion")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_flushUpdate");

  srna.add_float("nuke_k2")
      .animatable(false)
      .soft_range(-10, 10)
      .step(0.1)
      .label("K2")
      .description("Second coefficient of second order Nuke distortion")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_flushUpdate");

  srna.add_float("nuke_p1")
      .animatable(false)
      .soft_range(-10, 10)
      .step(0.1)
      .label("P1")
      .description("First coefficient of tangential Nuke distortion")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_flushUpdate");

  srna.add_float("nuke_p2")
      .animatable(false)
      .soft_range(-10, 10)
      .step(0.1)
      .label("P2")
      .description("Second coefficient of tangential Nuke distortion")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_flushUpdate");

  /* Brown-Conrady distortion parameters */
  srna.add_float("brown_k1")
      .animatable(false)
      .soft_range(-10, 10)
      .step(0.1)
      .label("K1")
      .description("First coefficient of fourth order Brown-Conrady radial distortion")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_flushUpdate");

  srna.add_float("brown_k2")
      .animatable(false)
      .soft_range(-10, 10)
      .step(0.1)
      .label("K2")
      .description("Second coefficient of fourth order Brown-Conrady radial distortion")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_flushUpdate");

  srna.add_float("brown_k3")
      .animatable(false)
      .soft_range(-10, 10)
      .step(0.1)
      .label("K3")
      .description("Third coefficient of fourth order Brown-Conrady radial distortion")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_flushUpdate");

  srna.add_float("brown_k4")
      .animatable(false)
      .soft_range(-10, 10)
      .step(0.1)
      .label("K4")
      .description("Fourth coefficient of fourth order Brown-Conrady radial distortion")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_flushUpdate");

  srna.add_float("brown_p1")
      .animatable(false)
      .soft_range(-10, 10)
      .step(0.1)
      .label("P1")
      .description("First coefficient of second order Brown-Conrady tangential distortion")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_flushUpdate");

  srna.add_float("brown_p2")
      .animatable(false)
      .soft_range(-10, 10)
      .step(0.1)
      .label("P2")
      .description("Second coefficient of second order Brown-Conrady tangential distortion")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_flushUpdate");

  /* pixel aspect */
  srna.add_float("pixel_aspect", PROP_XYZ)
      .sdna("pixel_aspect")
      .animatable(false)
      .range(0.1f, FLT_MAX)
      .soft_range(0.1f, 5000.0f)
      .step(1)
      .precision(2)
      .default_value(1.0f)
      .label("Pixel Aspect Ratio")
      .description("Pixel aspect ratio")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_tracking_flushUpdate");
}

static void rna_def_trackingMarker(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingMarker");
  srna.label("Movie tracking marker data").description("Match-moving marker data for tracking");

  /* position */
  srna.add_float_array("co", 2, PROP_TRANSLATION)
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .sdna("pos")
      .label("Position")
      .description("Marker position at frame in normalized coordinates")
      .update(NC_MOVIECLIP | NA_EDITED);

  /* frame */
  srna.add_int("frame")
      .sdna("framenr")
      .label("Frame")
      .description("Frame number marker is keyframed on")
      .funcs(nullptr, "rna_trackingMarker_frame_set")
      .update(NC_MOVIECLIP | NA_EDITED);

  /* enable */
  srna.add_bool("mute")
      .sdna("flag", MARKER_DISABLED)
      .label("Mode")
      .description("Is marker muted for current frame")
      .update(NC_MOVIECLIP | NA_EDITED);

  /* pattern */
  srna.add_float_array("pattern_corners", {4, 2}, PROP_MATRIX)
      .sdna("pattern_corners")
      .animatable(false)
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Pattern Corners")
      .description(
          "Array of coordinates which represents pattern's corners in "
          "normalized coordinates relative to marker position")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_markerPattern_update");

  srna.add_float_array("pattern_bound_box", {2, 2})
      .editable(false)
      .funcs("rna_tracking_markerPattern_boundbox_get")
      .label("Pattern Bounding Box")
      .description("Pattern area bounding box in normalized coordinates");

  /* search */
  srna.add_float_array("search_min", 2, PROP_TRANSLATION)
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .sdna("search_min")
      .animatable(false)
      .label("Search Min")
      .description(
          "Left-bottom corner of search area in normalized coordinates relative "
          "to marker position")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_markerSearch_update");

  srna.add_float_array("search_max", 2, PROP_TRANSLATION)
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .sdna("search_max")
      .animatable(false)
      .label("Search Max")
      .description(
          "Right-bottom corner of search area in normalized coordinates relative "
          "to marker position")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_tracking_markerSearch_update");

  /* is marker keyframed */
  srna.add_bool("is_keyed")
      .animatable(false)
      .sdna_negative("flag", MARKER_TRACKED)
      .label("Keyframed")
      .description("Whether the position of the marker is keyframed or tracked");
}

static void rna_def_trackingMarkers(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("MovieTrackingMarkers");
  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingMarkers");
  srna.sdna("MovieTrackingTrack")
      .label("Movie Tracking Markers")
      .description("Collection of markers for movie tracking track");

  rna::FunctionBuilder func = srna.add_function("find_frame", "rna_trackingMarkers_find_frame");
  func.description("Get marker for specified frame");
  func.add_int("frame")
      .label("Frame")
      .description("Frame number to find marker for")
      .default_value(1)
      .range(MINFRAME, MAXFRAME)
      .required();
  func.add_bool("exact")
      .label("Exact")
      .description("Get marker at exact frame number rather than get estimated marker")
      .default_value(true);
  func.add_pointer("marker")
      .struct_type("MovieTrackingMarker")
      .label("")
      .description("Marker for specified frame")
      .function_return();

  func = srna.add_function("insert_frame", "rna_trackingMarkers_insert_frame");
  func.description("Insert a new marker at the specified frame");
  func.add_int("frame")
      .label("Frame")
      .description("Frame number to insert marker to")
      .default_value(1)
      .range(MINFRAME, MAXFRAME)
      .required();
  func.add_float_array("co", 2, PROP_XYZ)
      .label("Coordinate")
      .description(
          "Place new marker at the given frame using specified in normalized space coordinates")
      .range(-1.0, 1.0)
      .step(1);
  func.add_pointer("marker")
      .struct_type("MovieTrackingMarker")
      .label("")
      .description("Newly created marker")
      .never_null()
      .function_return();

  func = srna.add_function("delete_frame", "rna_trackingMarkers_delete_frame");
  func.description("Delete marker at specified frame");
  func.add_int("frame")
      .label("Frame")
      .description("Frame number to delete marker from")
      .default_value(1)
      .range(MINFRAME, MAXFRAME)
      .required();
}

static void rna_def_trackingTrack(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna_def_trackingMarker(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingTrack");
  srna.path_func("rna_trackingTrack_path")
      .label("Movie tracking track data")
      .description("Match-moving track data for tracking")
      .icon(ICON_ANIM_DATA);

  /* name */
  srna.add_string("name")
      .label("Name")
      .description("Unique name of track")
      .funcs(nullptr, nullptr, "rna_trackingTrack_name_set")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .maxlength(MAX_ID_NAME - 2)
      .update(NC_MOVIECLIP | NA_EDITED)
      .name_property();

  /* limit frames */
  srna.add_int("frames_limit")
      .animatable(false)
      .sdna("frames_limit")
      .animatable(false)
      .range(0, SHRT_MAX)
      .label("Frames Limit")
      .description("Every tracking cycle, this number of frames are tracked");

  /* pattern match */
  srna.add_enum("pattern_match")
      .animatable(false)
      .sdna("pattern_match")
      .animatable(false)
      .items(pattern_match_items)
      .label("Pattern Match")
      .description("Track pattern from given frame when tracking marker to next frame");

  /* margin */
  srna.add_int("margin", PROP_PIXEL)
      .animatable(false)
      .sdna("margin")
      .animatable(false)
      .range(0, 300)
      .label("Margin")
      .description("Distance from image boundary at which marker stops tracking");

  /* tracking motion model */
  srna.add_enum("motion_model")
      .animatable(false)
      .items(tracker_motion_model)
      .animatable(false)
      .label("Motion Model")
      .description("Default motion model to use for tracking");

  /* minimum correlation */
  srna.add_float("correlation_min")
      .animatable(false)
      .sdna("minimum_correlation")
      .range(0.0f, 1.0f)
      .step(0.05)
      .label("Correlation")
      .description(
          "Minimal value of correlation between matched pattern and reference "
          "that is still treated as successful tracking");

  /* use_brute */
  srna.add_bool("use_brute")
      .sdna("algorithm_flag", TRACK_ALGORITHM_FLAG_USE_BRUTE)
      .animatable(false)
      .label("Prepass")
      .description("Use a brute-force translation only pre-track before refinement")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* use_brute */
  srna.add_bool("use_mask")
      .sdna("algorithm_flag", TRACK_ALGORITHM_FLAG_USE_MASK)
      .label("Use Mask")
      .description(
          "Use a Grease Pencil data-block as a mask to use only specified areas of pattern "
          "when tracking")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* use_normalization */
  srna.add_bool("use_normalization")
      .sdna("algorithm_flag", TRACK_ALGORITHM_FLAG_USE_NORMALIZATION)
      .animatable(false)
      .label("Normalize")
      .description("Normalize light intensities while tracking (slower)")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* markers */
  prop = srna.add_collection("markers")
             .struct_type("MovieTrackingMarker")
             .sdna("markers", "markersnr")
             .label("Markers")
             .description("Collection of markers in track")
             .translation_context(BLT_I18NCONTEXT_ID_MOVIECLIP);
  rna_def_trackingMarkers(brna, prop);

  /* ** channels ** */

  /* use_red_channel */
  srna.add_bool("use_red_channel")
      .sdna_negative("flag", TRACK_DISABLE_RED)
      .animatable(false)
      .label("Use Red Channel")
      .description("Use red channel from footage for tracking")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* use_green_channel */
  srna.add_bool("use_green_channel")
      .sdna_negative("flag", TRACK_DISABLE_GREEN)
      .animatable(false)
      .label("Use Green Channel")
      .description("Use green channel from footage for tracking")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* use_blue_channel */
  srna.add_bool("use_blue_channel")
      .sdna_negative("flag", TRACK_DISABLE_BLUE)
      .animatable(false)
      .label("Use Blue Channel")
      .description("Use blue channel from footage for tracking")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* preview_grayscale */
  srna.add_bool("use_grayscale_preview")
      .sdna("flag", TRACK_PREVIEW_GRAYSCALE)
      .animatable(false)
      .label("Grayscale")
      .description("Display what the tracking algorithm sees in the preview")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* preview_alpha */
  srna.add_bool("use_alpha_preview")
      .sdna("flag", TRACK_PREVIEW_ALPHA)
      .animatable(false)
      .label("Alpha")
      .description("Apply track's mask on displaying preview")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* has bundle */
  srna.add_bool("has_bundle")
      .sdna("flag", TRACK_HAS_BUNDLE)
      .editable(false)
      .label("Has Bundle")
      .description("True if track has a valid bundle");

  /* bundle position */
  srna.add_float_array("bundle", 3, PROP_TRANSLATION)
      .sdna("bundle_pos")
      .editable(false)
      .label("Bundle")
      .description("Position of bundle reconstructed from this track")
      .translation_context(BLT_I18NCONTEXT_ID_MOVIECLIP)
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT);

  /* hide */
  srna.add_bool("hide")
      .sdna("flag", TRACK_HIDDEN)
      .animatable(false)
      .label("Hide")
      .description("Track is hidden")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* select */
  srna.add_bool("select")
      .funcs("rna_trackingTrack_select_get", "rna_trackingTrack_select_set")
      .label("Select")
      .description("Track is selected")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* select_anchor */
  srna.add_bool("select_anchor")
      .sdna("flag", SELECT)
      .label("Select Anchor")
      .description("Track's anchor point is selected")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* select_pattern */
  srna.add_bool("select_pattern")
      .sdna("pat_flag", SELECT)
      .label("Select Pattern")
      .description("Track's pattern area is selected")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* select_search */
  srna.add_bool("select_search")
      .sdna("search_flag", SELECT)
      .label("Select Search")
      .description("Track's search area is selected")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* locked */
  srna.add_bool("lock")
      .sdna("flag", TRACK_LOCKED)
      .animatable(false)
      .label("Lock")
      .description("Track is locked and all changes to it are disabled")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* custom color */
  srna.add_bool("use_custom_color")
      .sdna("flag", TRACK_CUSTOMCOLOR)
      .animatable(false)
      .label("Custom Color")
      .description("Use custom color instead of theme-defined")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* color */
  srna.add_float_array("color", 3, PROP_COLOR_GAMMA)
      .range(0.0f, 1.0f)
      .label("Color")
      .description("Color of the track in the Movie Clip Editor and the 3D viewport after a solve")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* average error */
  srna.add_float("average_error")
      .sdna("error")
      .editable(false)
      .label("Average Error")
      .description("Average error of re-projection");

  /* Annotations */
  srna.add_pointer("annotation")
      .sdna("gpd")
      .struct_type("Annotation")
      .funcs(nullptr, nullptr, nullptr, "rna_GPencil_datablocks_annotations_poll")
      .editable()
      .id_refcount()
      .label("Annotation")
      .description("Annotation data for this track")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* weight */
  srna.add_float("weight", PROP_FACTOR)
      .sdna("weight")
      .range(0.0f, 1.0f)
      .label("Weight")
      .description("Influence of this track on a final solution");

  /* weight_stab */
  srna.add_float("weight_stab", PROP_FACTOR)
      .sdna("weight_stab")
      .range(0.0f, 1.0f)
      .label("Stab Weight")
      .description("Influence of this track on 2D stabilization");

  /* offset */
  srna.add_float_array("offset", 2, PROP_TRANSLATION)
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .sdna("offset")
      .label("Offset")
      .description("Offset of track from the parenting point")
      .update(NC_MOVIECLIP | NA_EDITED);
}

static void rna_def_trackingPlaneMarker(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingPlaneMarker");
  srna.label("Movie Tracking Plane Marker Data")
      .description("Match-moving plane marker data for tracking");

  /* frame */
  srna.add_int("frame")
      .sdna("framenr")
      .label("Frame")
      .description("Frame number marker is keyframed on")
      .funcs(nullptr, "rna_trackingPlaneMarker_frame_set")
      .update(NC_MOVIECLIP | NA_EDITED);

  /* Corners */
  srna.add_float_array("corners", {4, 2}, PROP_MATRIX)
      .sdna("corners")
      .animatable(false)
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .label("Corners")
      .description(
          "Array of coordinates which represents UI rectangle corners in "
          "frame normalized coordinates")
      .update(NC_MOVIECLIP | NA_EDITED);

  /* enable */
  srna.add_bool("mute")
      .sdna("flag", PLANE_MARKER_DISABLED)
      .label("Mode")
      .description("Is marker muted for current frame")
      .update(NC_MOVIECLIP | NA_EDITED);
}

static void rna_def_trackingPlaneMarkers(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("MovieTrackingPlaneMarkers");
  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingPlaneMarkers");
  srna.sdna("MovieTrackingPlaneTrack")
      .label("Movie Tracking Plane Markers")
      .description("Collection of markers for movie tracking plane track");

  rna::FunctionBuilder func = srna.add_function("find_frame",
                                                "rna_trackingPlaneMarkers_find_frame");
  func.description("Get plane marker for specified frame");
  func.add_int("frame")
      .label("Frame")
      .description("Frame number to find marker for")
      .default_value(1)
      .range(MINFRAME, MAXFRAME)
      .required();
  func.add_bool("exact")
      .label("Exact")
      .description("Get plane marker at exact frame number rather than get estimated marker")
      .default_value(true);
  func.add_pointer("plane_marker")
      .struct_type("MovieTrackingPlaneMarker")
      .label("")
      .description("Plane marker for specified frame")
      .function_return();

  func = srna.add_function("insert_frame", "rna_trackingPlaneMarkers_insert_frame");
  func.description("Insert a new plane marker at the specified frame");
  func.add_int("frame")
      .label("Frame")
      .description("Frame number to insert marker to")
      .default_value(1)
      .range(MINFRAME, MAXFRAME)
      .required();
  func.add_pointer("plane_marker")
      .struct_type("MovieTrackingPlaneMarker")
      .label("")
      .description("Newly created plane marker")
      .never_null()
      .function_return();

  func = srna.add_function("delete_frame", "rna_trackingPlaneMarkers_delete_frame");
  func.description("Delete plane marker at specified frame");
  func.add_int("frame")
      .label("Frame")
      .description("Frame number to delete plane marker from")
      .default_value(1)
      .range(MINFRAME, MAXFRAME)
      .required();
}

static void rna_def_trackingPlaneTrack(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna_def_trackingPlaneMarker(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingPlaneTrack");
  srna.path_func("rna_trackingPlaneTrack_path")
      .label("Movie tracking plane track data")
      .description("Match-moving plane track data for tracking")
      .icon(ICON_ANIM_DATA);

  /* name */
  srna.add_string("name")
      .label("Name")
      .description("Unique name of track")
      .funcs(nullptr, nullptr, "rna_trackingPlaneTrack_name_set")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .maxlength(MAX_ID_NAME - 2)
      .update(NC_MOVIECLIP | NA_EDITED)
      .name_property();

  /* markers */
  prop = srna.add_collection("markers")
             .struct_type("MovieTrackingPlaneMarker")
             .sdna("markers", "markersnr")
             .label("Markers")
             .description("Collection of markers in track")
             .translation_context(BLT_I18NCONTEXT_ID_MOVIECLIP);
  rna_def_trackingPlaneMarkers(brna, prop);

  /* select */
  srna.add_bool("select")
      .sdna("flag", SELECT)
      .label("Select")
      .description("Plane track is selected")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* auto keyframing */
  srna.add_bool("use_auto_keying")
      .sdna("flag", PLANE_TRACK_AUTOKEY)
      .animatable(false)
      .label("Auto Keyframe")
      .description("Automatic keyframe insertion when moving plane corners")
      .icon(ICON_REC);

  /* image */
  srna.add_pointer("image")
      .struct_type("Image")
      .editable()
      .label("Image")
      .description("Image displayed in the track during editing in clip editor")
      .update(NC_MOVIECLIP | ND_DISPLAY)
      .funcs(nullptr, nullptr, nullptr, "rna_Image_no_renderresult_or_viewer_poll");

  /* image opacity */
  srna.add_float("image_opacity", PROP_FACTOR)
      .animatable(false)
      .range(0.0, 1.0)
      .label("Image Opacity")
      .description("Opacity of the image")
      .update(NC_MOVIECLIP | ND_DISPLAY);
}

static void rna_def_trackingStabilization(BlenderRNA *brna)
{
  static const EnumPropertyItem filter_items[] = {
      {TRACKING_FILTER_NEAREST,
       "NEAREST",
       0,
       "Nearest",
       "No interpolation, use nearest neighbor pixel"},
      {TRACKING_FILTER_BILINEAR,
       "BILINEAR",
       0,
       "Bilinear",
       "Simple interpolation between adjacent pixels"},
      {TRACKING_FILTER_BICUBIC, "BICUBIC", 0, "Bicubic", "High quality pixel interpolation"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingStabilization");
  srna.path_func("rna_trackingStabilization_path")
      .label("Movie tracking stabilization data")
      .description("2D stabilization based on tracking markers");

  /* 2d stabilization */
  srna.add_bool("use_2d_stabilization")
      .sdna("flag", TRACKING_2D_STABILIZATION)
      .animatable(false)
      .label("Use 2D Stabilization")
      .description("Use 2D stabilization for footage")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_tracking_flushUpdate");

  /* use_stabilize_rotation */
  srna.add_bool("use_stabilize_rotation")
      .animatable(false)
      .sdna("flag", TRACKING_STABILIZE_ROTATION)
      .label("Stabilize Rotation")
      .description("Stabilize detected rotation around center of frame")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_tracking_flushUpdate");

  /* use_stabilize_scale */
  srna.add_bool("use_stabilize_scale")
      .animatable(false)
      .sdna("flag", TRACKING_STABILIZE_SCALE)
      .label("Stabilize Scale")
      .description("Compensate any scale changes relative to center of rotation")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_tracking_flushUpdate");

  /* tracks */
  srna.add_collection("tracks")
      .funcs("rna_tracking_stabTracks_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_iterator_listbase_get")
      .struct_type("MovieTrackingTrack")
      .label("Translation Tracks")
      .description("Collection of tracks used for 2D stabilization (translation)")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_tracking_flushUpdate");

  /* active track index */
  srna.add_int("active_track_index")
      .sdna("act_track")
      .animatable(false)
      .funcs("rna_tracking_stabTracks_active_index_get",
             "rna_tracking_stabTracks_active_index_set",
             "rna_tracking_stabTracks_active_index_range")
      .label("Active Track Index")
      .description("Index of active track in translation stabilization tracks list");

  /* tracks used for rotation stabilization */
  srna.add_collection("rotation_tracks")
      .funcs("rna_tracking_stabRotTracks_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_iterator_listbase_get")
      .struct_type("MovieTrackingTrack")
      .label("Rotation Tracks")
      .description("Collection of tracks used for 2D stabilization (translation)")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_tracking_flushUpdate");

  /* active rotation track index */
  srna.add_int("active_rotation_track_index")
      .sdna("act_rot_track")
      .animatable(false)
      .funcs("rna_tracking_stabRotTracks_active_index_get",
             "rna_tracking_stabRotTracks_active_index_set",
             "rna_tracking_stabRotTracks_active_index_range")
      .label("Active Rotation Track Index")
      .description("Index of active track in rotation stabilization tracks list");

  /* anchor frame */
  srna.add_int("anchor_frame")
      .sdna("anchor_frame")
      .animatable(false)
      .range(MINFRAME, MAXFRAME)
      .label("Anchor Frame")
      .description(
          "Reference point to anchor stabilization "
          "(other frames will be adjusted relative to this frame's position)")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_tracking_flushUpdate");

  /* target position */
  srna.add_float_array("target_position", 2, PROP_TRANSLATION)
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1) /* increment in steps of 0.01 and show 3 digit after point */
      .sdna("target_pos")
      .label("Expected Position")
      .description(
          "Known relative offset of original shot, will be subtracted "
          "(e.g. for panning shot, can be animated)")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* target rotation */
  srna.add_float("target_rotation", PROP_ANGLE)
      .sdna("target_rot")
      .range(-FLT_MAX, FLT_MAX)
      .label("Expected Rotation")
      .description(
          "Rotation present on original shot, will be compensated (e.g. for deliberate tilting)")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* target scale */
  srna.add_float("target_scale", PROP_FACTOR)
      .sdna("scale")
      .range(FLT_EPSILON, FLT_MAX)
      .soft_range(0.01f, 10.0f)
      .step(0.001f) /* increment in steps of 0.001. Show 3 digit after point */
      .label("Expected Scale")
      .description("Explicitly scale resulting frame to compensate zoom of original shot")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_tracking_flushUpdate");

  /* Auto-scale. */
  srna.add_bool("use_autoscale")
      .sdna("flag", TRACKING_AUTOSCALE)
      .animatable(false)
      .label("Autoscale")
      .description("Automatically scale footage to cover unfilled areas when stabilizing")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_tracking_flushUpdate");

  /* max scale */
  srna.add_float("scale_max", PROP_FACTOR)
      .sdna("maxscale")
      .range(0.0f, 10.0f)
      .label("Maximal Scale")
      .description("Limit the amount of automatic scaling")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_tracking_flushUpdate");

  /* influence_location */
  srna.add_float("influence_location", PROP_FACTOR)
      .sdna("locinf")
      .range(0.0f, 1.0f)
      .label("Location Influence")
      .description("Influence of stabilization algorithm on footage location")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_tracking_flushUpdate");

  /* influence_scale */
  srna.add_float("influence_scale", PROP_FACTOR)
      .sdna("scaleinf")
      .range(0.0f, 1.0f)
      .label("Scale Influence")
      .description("Influence of stabilization algorithm on footage scale")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_tracking_flushUpdate");

  /* influence_rotation */
  srna.add_float("influence_rotation", PROP_FACTOR)
      .sdna("rotinf")
      .range(0.0f, 1.0f)
      .label("Rotation Influence")
      .description("Influence of stabilization algorithm on footage rotation")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_tracking_flushUpdate");

  /* filter */
  srna.add_enum("filter_type")
      .sdna("filter")
      .items(filter_items)
      .label("Interpolate")
      .description("Interpolation to use for sub-pixel shifts and rotations due to stabilization")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_tracking_flushUpdate");

  /* UI display : show participating tracks */
  srna.add_bool("show_tracks_expanded")
      .animatable(false)
      .sdna("flag", TRACKING_SHOW_STAB_TRACKS)
      .label("Show Tracks")
      .description("Show UI list of tracks participating in stabilization")
      .icon(ICON_RIGHTARROW, 1);
}

static void rna_def_reconstructedCamera(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MovieReconstructedCamera");
  srna.label("Movie tracking reconstructed camera data")
      .description("Match-moving reconstructed camera data from tracker");

  /* frame */
  srna.add_int("frame").editable(false).sdna("framenr").label("Frame").description(
      "Frame number marker is keyframed on");

  /* matrix */
  srna.add_float_array("matrix", {4, 4}, PROP_MATRIX)
      .sdna("mat")
      .editable(false)
      .label("Matrix")
      .description("Worldspace transformation matrix");

  /* average_error */
  srna.add_float("average_error")
      .sdna("error")
      .editable(false)
      .label("Average Error")
      .description("Average error of reconstruction");
}

static void rna_def_trackingReconstructedCameras(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingReconstructedCameras");
  srna.sdna("MovieTrackingReconstruction")
      .label("Reconstructed Cameras")
      .description("Collection of solved cameras");

  rna::FunctionBuilder func = srna.add_function("find_frame", "rna_trackingCameras_find_frame");
  func.use_self_id().description("Find a reconstructed camera for a give frame number");
  func.add_int("frame")
      .label("Frame")
      .description("Frame number to find camera for")
      .default_value(1)
      .range(MINFRAME, MAXFRAME);
  func.add_pointer("camera")
      .struct_type("MovieReconstructedCamera")
      .label("")
      .description("Camera for a given frame")
      .function_return();

  func = srna.add_function("matrix_from_frame", "rna_trackingCameras_matrix_from_frame");
  func.use_self_id().description("Return interpolated camera matrix for a given frame");
  func.add_int("frame")
      .label("Frame")
      .description("Frame number to find camera for")
      .default_value(1)
      .range(MINFRAME, MAXFRAME);
  func.add_float_array("matrix", {4, 4}, PROP_MATRIX)
      .label("Matrix")
      .description("Interpolated camera matrix for a given frame")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .function_output();
}

static void rna_def_trackingReconstruction(BlenderRNA *brna)
{
  rna_def_reconstructedCamera(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingReconstruction");
  srna.label("Movie tracking reconstruction data")
      .description("Match-moving reconstruction data from tracker");

  /* is_valid */
  srna.add_bool("is_valid")
      .editable(false)
      .sdna("flag", TRACKING_RECONSTRUCTED)
      .label("Reconstructed")
      .description("Whether the tracking data contains valid reconstruction information");

  /* average_error */
  srna.add_float("average_error")
      .sdna("error")
      .editable(false)
      .label("Average Error")
      .description("Average error of reconstruction");

  /* cameras */
  srna.add_collection("cameras")
      .struct_type("MovieReconstructedCamera")
      .sdna("cameras", "camnr")
      .label("Cameras")
      .description("Collection of solved cameras")
      .srna("MovieTrackingReconstructedCameras");
}

static void rna_def_trackingTracks(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingTracks");
  srna.sdna("MovieTracking")
      .label("Movie Tracks")
      .description("Collection of movie tracking tracks");

  rna::FunctionBuilder func = srna.add_function("new", "rna_trackingTracks_new");
  func.use_self_id().description("Create new motion track in this movie clip");
  func.add_string("name").label("").description("Name of new track");
  func.add_int("frame")
      .label("Frame")
      .description("Frame number to add track on")
      .default_value(1)
      .range(MINFRAME, MAXFRAME);
  func.add_pointer("track")
      .struct_type("MovieTrackingTrack")
      .label("")
      .description("Newly created track")
      .never_null()
      .function_return();

  /* active track */
  srna.add_pointer("active")
      .struct_type("MovieTrackingTrack")
      .funcs("rna_tracking_active_track_get", "rna_tracking_active_track_set")
      .editable()
      .never_unlink()
      .label("Active Track")
      .description(
          "Active track in this tracking data object. "
          "Deprecated, use objects[name].tracks.active")
      .translation_context(BLT_I18NCONTEXT_ID_MOVIECLIP)
      .update(NC_MOVIECLIP | ND_SELECT);
}

static void rna_def_trackingPlaneTracks(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingPlaneTracks");
  srna.sdna("MovieTracking")
      .label("Movie Plane Tracks")
      .description("Collection of movie tracking plane tracks");

  /* TODO(sergey): Add API to create new plane tracks */

  /* active plane track */
  srna.add_pointer("active")
      .struct_type("MovieTrackingPlaneTrack")
      .funcs("rna_tracking_active_plane_track_get", "rna_tracking_active_plane_track_set")
      .editable()
      .never_unlink()
      .label("Active Plane Track")
      .description(
          "Active plane track in this tracking data object. "
          "Deprecated, use objects[name].plane_tracks.active")
      .update(NC_MOVIECLIP | ND_SELECT);
}

static void rna_def_trackingObjectTracks(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingObjectTracks");
  srna.sdna("MovieTrackingObject")
      .label("Movie Tracks")
      .description("Collection of movie tracking tracks");

  rna::FunctionBuilder func = srna.add_function("new", "rna_trackingObject_tracks_new");
  func.use_self_id().description("create new motion track in this movie clip");
  func.add_string("name").label("").description("Name of new track");
  func.add_int("frame")
      .label("Frame")
      .description("Frame number to add tracks on")
      .default_value(1)
      .range(MINFRAME, MAXFRAME);
  func.add_pointer("track")
      .struct_type("MovieTrackingTrack")
      .label("")
      .description("Newly created track")
      .never_null()
      .function_return();

  /* active track */
  srna.add_pointer("active")
      .struct_type("MovieTrackingTrack")
      .funcs("rna_tracking_object_active_track_get", "rna_tracking_object_active_track_set")
      .editable()
      .never_unlink()
      .label("Active Track")
      .description("Active track in this tracking data object")
      .translation_context(BLT_I18NCONTEXT_ID_MOVIECLIP)
      .update(NC_MOVIECLIP | ND_SELECT);
}

static void rna_def_trackingObjectPlaneTracks(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingObjectPlaneTracks");
  srna.sdna("MovieTrackingObject")
      .label("Plane Tracks")
      .description("Collection of tracking plane tracks");

  /* active track */
  srna.add_pointer("active")
      .struct_type("MovieTrackingTrack")
      .funcs("rna_tracking_object_active_plane_track_get",
             "rna_tracking_object_active_plane_track_set")
      .editable()
      .never_unlink()
      .label("Active Track")
      .description("Active track in this tracking data object")
      .translation_context(BLT_I18NCONTEXT_ID_MOVIECLIP)
      .update(NC_MOVIECLIP | ND_SELECT);
}

static void rna_def_trackingObject(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingObject");
  srna.label("Movie tracking object data")
      .description("Match-moving object tracking and reconstruction data");

  /* name */
  srna.add_string("name")
      .label("Name")
      .description("Unique name of object")
      .funcs(nullptr, nullptr, "rna_trackingObject_name_set")
      .maxlength(MAX_ID_NAME - 2)
      .update(NC_MOVIECLIP | NA_EDITED)
      .name_property();

  /* is_camera */
  srna.add_bool("is_camera")
      .editable(false)
      .sdna("flag", TRACKING_OBJECT_CAMERA)
      .label("Camera")
      .description("Object is used for camera tracking")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* tracks */
  srna.add_collection("tracks")
      .funcs("rna_trackingObject_tracks_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_iterator_listbase_get")
      .struct_type("MovieTrackingTrack")
      .label("Tracks")
      .description("Collection of tracks in this tracking data object")
      .srna("MovieTrackingObjectTracks");

  /* plane tracks */
  srna.add_collection("plane_tracks")
      .funcs("rna_trackingObject_plane_tracks_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_iterator_listbase_get")
      .struct_type("MovieTrackingPlaneTrack")
      .label("Plane Tracks")
      .description("Collection of plane tracks in this tracking data object")
      .srna("MovieTrackingObjectPlaneTracks");

  /* reconstruction */
  srna.add_pointer("reconstruction")
      .never_null()
      .struct_type("MovieTrackingReconstruction")
      .funcs("rna_trackingObject_reconstruction_get");

  /* scale */
  srna.add_float("scale")
      .animatable(false)
      .sdna("scale")
      .range(0.0001f, 10000.0f)
      .step(1)
      .precision(4)
      .default_value(1.0f)
      .label("Scale")
      .description("Scale of object solution in camera space")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_trackingObject_flushUpdate");

  /* keyframe_a */
  srna.add_int("keyframe_a")
      .animatable(false)
      .sdna("keyframe1")
      .label("Keyframe A")
      .description("First keyframe used for reconstruction initialization")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* keyframe_b */
  srna.add_int("keyframe_b")
      .animatable(false)
      .sdna("keyframe2")
      .label("Keyframe B")
      .description("Second keyframe used for reconstruction initialization")
      .update(NC_MOVIECLIP | ND_DISPLAY);
}

static void rna_def_trackingObjects(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("MovieTrackingObjects");
  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingObjects");
  srna.sdna("MovieTracking")
      .label("Movie Objects")
      .description("Collection of movie tracking objects");

  rna::FunctionBuilder func = srna.add_function("new", "rna_trackingObject_new");
  func.description("Add tracking object to this movie clip");
  func.add_string("name").label("").description("Name of new object").required();
  func.add_pointer("object")
      .struct_type("MovieTrackingObject")
      .label("")
      .description("New motion tracking object")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_trackingObject_remove");
  func.use_reports().description("Remove tracking object from this movie clip");
  func.add_pointer("object")
      .struct_type("MovieTrackingObject")
      .label("")
      .description("Motion tracking object to be removed")
      .never_null()
      .required()
      .rna_pointer_ref();

  /* active object */
  srna.add_pointer("active")
      .struct_type("MovieTrackingObject")
      .funcs("rna_tracking_active_object_get", "rna_tracking_active_object_set")
      .editable()
      .never_unlink()
      .label("Active Object")
      .description("Active object in this tracking data object");
}

static void rna_def_trackingDopesheet(BlenderRNA *brna)
{
  static const EnumPropertyItem sort_items[] = {
      {TRACKING_DOPE_SORT_NAME, "NAME", 0, "Name", "Sort channels by their names"},
      {TRACKING_DOPE_SORT_LONGEST,
       "LONGEST",
       0,
       "Longest",
       "Sort channels by longest tracked segment"},
      {TRACKING_DOPE_SORT_TOTAL,
       "TOTAL",
       0,
       "Total",
       "Sort channels by overall amount of tracked segments"},
      {TRACKING_DOPE_SORT_AVERAGE_ERROR,
       "AVERAGE_ERROR",
       0,
       "Average Error",
       "Sort channels by average reprojection error of tracks after solve"},
      {TRACKING_DOPE_SORT_START, "START", 0, "Start Frame", "Sort channels by first frame number"},
      {TRACKING_DOPE_SORT_END, "END", 0, "End Frame", "Sort channels by last frame number"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MovieTrackingDopesheet");
  srna.path_func("rna_trackingDopesheet_path")
      .label("Movie Tracking Dopesheet")
      .description("Match-moving dopesheet data");

  /* dopesheet sort */
  srna.add_enum("sort_method")
      .sdna("sort_method")
      .items(sort_items)
      .label("Dopesheet Sort Field")
      .description("Method to be used to sort channels in dopesheet view")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_trackingDopesheet_tagUpdate");

  /* invert_dopesheet_sort */
  srna.add_bool("use_invert_sort")
      .sdna("flag", TRACKING_DOPE_SORT_INVERSE)
      .label("Invert Dopesheet Sort")
      .description("Invert sort order of dopesheet channels")
      .update(NC_MOVIECLIP | NA_EDITED, "rna_trackingDopesheet_tagUpdate");

  /* show_only_selected */
  srna.add_bool("show_only_selected")
      .sdna("flag", TRACKING_DOPE_SELECTED_ONLY)
      .label("Only Show Selected")
      .description("Only include channels relating to selected objects and data")
      .icon(ICON_RESTRICT_SELECT_OFF)
      .update(NC_MOVIECLIP | NA_EDITED, "rna_trackingDopesheet_tagUpdate");

  /* show_hidden */
  srna.add_bool("show_hidden")
      .sdna("flag", TRACKING_DOPE_SHOW_HIDDEN)
      .label("Display Hidden")
      .description("Include channels from objects/bone that are not visible")
      .icon(ICON_GHOST_ENABLED)
      .update(NC_MOVIECLIP | NA_EDITED, "rna_trackingDopesheet_tagUpdate");
}

static void rna_def_tracking(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna_def_trackingSettings(brna);
  rna_def_trackingCamera(brna);
  rna_def_trackingTrack(brna);
  rna_def_trackingPlaneTrack(brna);
  rna_def_trackingTracks(brna);
  rna_def_trackingPlaneTracks(brna);
  rna_def_trackingObjectTracks(brna);
  rna_def_trackingObjectPlaneTracks(brna);
  rna_def_trackingStabilization(brna);
  rna_def_trackingReconstructedCameras(brna);
  rna_def_trackingReconstruction(brna);
  rna_def_trackingObject(brna);
  rna_def_trackingDopesheet(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "MovieTracking");
  srna.path_func("rna_tracking_path")
      .label("Movie tracking data")
      .description("Match-moving data for tracking");

  /* settings */
  srna.add_pointer("settings").never_null().struct_type("MovieTrackingSettings");

  /* camera properties */
  srna.add_pointer("camera").never_null().struct_type("MovieTrackingCamera");

  /* tracks */
  srna.add_collection("tracks")
      .funcs("rna_trackingTracks_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_iterator_listbase_get")
      .struct_type("MovieTrackingTrack")
      .label("Tracks")
      .description(
          "Collection of tracks in this tracking data object. "
          "Deprecated, use objects[name].tracks")
      .srna("MovieTrackingTracks");

  /* tracks */
  srna.add_collection("plane_tracks")
      .funcs("rna_trackingPlaneTracks_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_iterator_listbase_get")
      .struct_type("MovieTrackingPlaneTrack")
      .label("Plane Tracks")
      .description(
          "Collection of plane tracks in this tracking data object. "
          "Deprecated, use objects[name].plane_tracks")
      .srna("MovieTrackingPlaneTracks");

  /* stabilization */
  srna.add_pointer("stabilization").never_null().struct_type("MovieTrackingStabilization");

  /* reconstruction */
  srna.add_pointer("reconstruction")
      .sdna("reconstruction_legacy")
      .funcs("rna_trackingReconstruction_get")
      .struct_type("MovieTrackingReconstruction");

  /* objects */
  prop = srna.add_collection("objects")
             .funcs("rna_trackingObjects_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_iterator_listbase_get")
             .struct_type("MovieTrackingObject")
             .label("Objects")
             .description("Collection of objects in this tracking data object");
  rna_def_trackingObjects(brna, prop);

  /* active object index */
  srna.add_int("active_object_index")
      .sdna("objectnr")
      .animatable(false)
      .funcs("rna_tracking_active_object_index_get",
             "rna_tracking_active_object_index_set",
             "rna_tracking_active_object_index_range")
      .label("Active Object Index")
      .description("Index of active object")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* dopesheet */
  srna.add_pointer("dopesheet").never_null().struct_type("MovieTrackingDopesheet");
}

void RNA_def_tracking(BlenderRNA *brna)
{
  rna_def_tracking(brna);
}

}  // namespace blender

#endif
