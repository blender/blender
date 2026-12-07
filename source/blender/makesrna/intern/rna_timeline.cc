/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_scene_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh"

#include "WM_types.hh"

#ifdef RNA_RUNTIME

#  include "BKE_idprop.hh"
#  include "BKE_main.hh"
#  include "BKE_scene.hh"
#  include "BKE_screen.hh"

#  include "WM_api.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

namespace blender {

static IDProperty **rna_TimelineMarker_idprops(PointerRNA *ptr)
{
  TimeMarker *marker = static_cast<TimeMarker *>(ptr->data);
  return &marker->prop;
}

static void rna_TimelineMarker_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  WM_main_add_notifier(NC_SCENE | ND_MARKERS, nullptr);
  WM_main_add_notifier(NC_ANIMATION | ND_MARKERS, nullptr);
}

static void rna_TimelineMarker_frame_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_TimelineMarker_update(bmain, scene, ptr);
  TimeMarker *marker = static_cast<TimeMarker *>(ptr->data);
  if (marker->camera != nullptr) {
    DEG_id_tag_update(ptr->owner_id, ID_RECALC_AUDIO_LISTENER);
  }
}

static void rna_TimelineMarker_camera_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  wmWindowManager *wm = bmain->wm.first();
  Scene *scene = id_cast<Scene *>(ptr->owner_id);

  BKE_scene_camera_switch_update(scene);
  WM_windows_scene_data_sync(&wm->windows, scene);
  DEG_relations_tag_update(bmain);

  WM_main_add_notifier(NC_SCENE | ND_MARKERS, nullptr);
  WM_main_add_notifier(NC_ANIMATION | ND_MARKERS, nullptr);
  WM_main_add_notifier(NC_SCENE | NA_EDITED, scene); /* so we get view3d redraws */
}

}  // namespace blender

#else

namespace blender {

static void rna_def_timeline_marker(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "TimelineMarker");
  srna.sdna("TimeMarker")
      .label("Marker")
      .description("Marker for noting points in the timeline")
      .system_idprops_func("rna_TimelineMarker_idprops");

  /* String values */
  srna.add_string("name").label("Name").name_property().update("rna_TimelineMarker_update");

  srna.add_int("frame", PROP_TIME)
      .label("Frame")
      .description("The frame on which the timeline marker appears")
      .update("rna_TimelineMarker_frame_update");

  srna.add_bool("select")
      .sdna("flag", 1 /*SELECT*/)
      .label("Select")
      .description("Marker selection state")
      .update("rna_TimelineMarker_update");

  srna.add_pointer("camera")
      .struct_type("Object")
      .editable()
      .id_self_check()
      .overridable_library()
      .label("Camera")
      .description("Camera that becomes active on this frame")
      .update("rna_TimelineMarker_camera_update");
}

void RNA_def_timeline_marker(BlenderRNA *brna)
{
  rna_def_timeline_marker(brna);
}

}  // namespace blender

#endif
