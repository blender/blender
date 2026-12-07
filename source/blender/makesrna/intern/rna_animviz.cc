/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_action_types.h"
#include "DNA_scene_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "WM_types.hh"

namespace blender {

/* Which part of bone(s) get baked */
/* TODO: icons? */
static const EnumPropertyItem rna_enum_motionpath_bake_location_items_data[] = {
    {MOTIONPATH_BAKE_HEADS, "HEADS", 0, "Heads", "Calculate bone paths from heads"},
    {0, "TAILS", 0, "Tails", "Calculate bone paths from tails"},
#if 0
    {MOTIONPATH_BAKE_CENTERS,
     "CENTROID",
     0,
     "Centers",
     "Calculate bone paths from center of mass"},
#endif
};
const Span<EnumPropertyItem> rna_enum_motionpath_bake_location_items =
    rna_enum_motionpath_bake_location_items_data;

static const EnumPropertyItem rna_enum_motionpath_display_type_items_data[] = {
    {MOTIONPATH_TYPE_ACFRA,
     "CURRENT_FRAME",
     0,
     "Around Frame",
     "Display Paths of poses within a fixed number of frames around the current frame"},
    {MOTIONPATH_TYPE_RANGE,
     "RANGE",
     0,
     "In Range",
     "Display Paths of poses within specified range"},
};

const Span<EnumPropertyItem> rna_enum_motionpath_display_type_items =
    rna_enum_motionpath_display_type_items_data;

static const EnumPropertyItem rna_enum_motionpath_range_items_data[] = {
    {MOTIONPATH_RANGE_KEYS_ALL, "KEYS_ALL", 0, "All Keys", "From the first keyframe to the last"},
    {MOTIONPATH_RANGE_KEYS_SELECTED,
     "KEYS_SELECTED",
     0,
     "Selected Keys",
     "From the first selected keyframe to the last"},
    {MOTIONPATH_RANGE_SCENE, "SCENE", 0, "Scene Frame Range", "The entire Scene / Preview range"},
    {MOTIONPATH_RANGE_MANUAL, "MANUAL", 0, "Manual Range", "Manually determined frame range"},
};

const Span<EnumPropertyItem> rna_enum_motionpath_range_items =
    rna_enum_motionpath_range_items_data;

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "DNA_userdef_types.h"

namespace blender {

static PointerRNA rna_AnimViz_motion_paths_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_AnimVizMotionPaths, ptr->data);
}

static void rna_AnimViz_path_start_frame_set(PointerRNA *ptr, int value)
{
  bAnimVizSettings *data = static_cast<bAnimVizSettings *>(ptr->data);

  /* XXX: Watch it! Path Start > MAXFRAME/2 could be a problem. */
  data->path_sf = value;
  FRAMENUMBER_MIN_CLAMP(data->path_sf);

  CLAMP(data->path_ef, data->path_sf + 1, MAXFRAME / 2);
}

static void rna_AnimViz_path_end_frame_set(PointerRNA *ptr, int value)
{
  bAnimVizSettings *data = static_cast<bAnimVizSettings *>(ptr->data);

  data->path_ef = value;
  CLAMP_MAX(data->path_sf, data->path_ef - 1);
  if (U.flag & USER_NONEGFRAMES) {
    CLAMP_MIN(data->path_sf, 0);
    CLAMP_MIN(data->path_ef, 1);
  }
}

}  // namespace blender

#else

namespace blender {

void rna_def_motionpath_common(rna::StructBuilder srna)
{
  srna.add_pointer("motion_path")
      .sdna("mpath")
      .label("Motion Path")
      .description("Motion Path for this element");
}

static void rna_def_animviz_motionpath_vert(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MotionPathVert");
  srna.sdna("bMotionPathVert")
      .label("Motion Path Cache Point")
      .description("Cached location on path");

  srna.add_float_array("co", 3, PROP_XYZ).label("Coordinates");

  srna.add_bool("select")
      .sdna("flag", MOTIONPATH_VERT_SEL)
      .label("Select")
      .description("Path point is selected for editing");
}

static void rna_def_animviz_motion_path(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MotionPath");
  srna.sdna("bMotionPath")
      .label("Motion Path")
      .description("Cache of the world-space positions of an element over a frame range");

  /* Collections */
  srna.add_collection("points")
      .sdna("points", "length")
      .struct_type("MotionPathVert")
      .label("Motion Path Points")
      .description("Cached positions per frame");

  /* Playback Ranges */
  srna.add_int("frame_start", PROP_TIME)
      .sdna("start_frame")
      .editable(false)
      .label("Start Frame")
      .description("Starting frame of the stored range");

  srna.add_int("frame_end", PROP_TIME)
      .sdna("end_frame")
      .editable(false)
      .label("End Frame")
      .description("End frame of the stored range");

  srna.add_int("length", PROP_TIME)
      .editable(false)
      .label("Length")
      .description("Number of frames cached");

  /* Custom Color */
  srna.add_float_array("color", 3, PROP_COLOR_GAMMA)
      .label("Color Pre")
      .description("Custom color for motion path before the current frame")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ)
      .overridable_library();

  srna.add_float_array("color_post", 3, PROP_COLOR_GAMMA)
      .label("Color Post")
      .description("Custom color for motion path after the current frame")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ)
      .overridable_library();

  /* Line width */
  srna.add_int("line_thickness")
      .sdna("line_thickness")
      .range(1, 6)
      .label("Line Thickness")
      .description("Line thickness for motion path")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ)
      .overridable_library();

  /* Settings */
  srna.add_bool("use_bone_head")
      .sdna("flag", MOTIONPATH_FLAG_BHEAD)
      .editable(false) /* xxx */
      .label("Use Bone Heads")
      .description("For PoseBone paths, use the bone head location when calculating this path");

  /* FIXME: Motion Paths are not currently editable... */
  srna.add_bool("is_modified")
      .sdna("flag", MOTIONPATH_FLAG_EDIT)
      .label("Edit Path")
      .description("Path is being edited");

  /* Use custom color */
  srna.add_bool("use_custom_color")
      .sdna("flag", MOTIONPATH_FLAG_CUSTOM)
      .label("Custom Colors")
      .description("Use custom color for this motion path")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ)
      .overridable_library();

  /* Draw lines between keyframes */
  srna.add_bool("lines")
      .sdna("flag", MOTIONPATH_FLAG_LINES)
      .label("Lines")
      .description("Use straight lines between keyframe points")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ);
}

/* --- */

static void rna_def_animviz_paths(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "AnimVizMotionPaths");
  srna.sdna("bAnimVizSettings")
      .nested(brna, "AnimViz")
      .label("Motion Path Settings")
      .description("Motion Path settings for animation visualization");

  RNA_define_lib_overridable(true);

  /* Enums */
  srna.add_enum("type")
      .sdna("path_type")
      .items(rna_enum_motionpath_display_type_items)
      .label("Paths Type")
      .description("Type of range to show for Motion Paths")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ);

  srna.add_enum("range")
      .sdna("path_range")
      .items(rna_enum_motionpath_range_items)
      .label("Paths Range")
      .description("Type of range to calculate for Motion Paths")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ);

  srna.add_enum("bake_location")
      .sdna_bitflag("path_bakeflag")
      .items(rna_enum_motionpath_bake_location_items)
      .label("Bake Location")
      .description("When calculating Bone Paths, use Head or Tips")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ);

  /* Settings */
  srna.add_bool("show_frame_numbers")
      .sdna("path_viewflag", MOTIONPATH_VIEW_FNUMS)
      .label("Show Frame Numbers")
      .description("Show frame numbers on Motion Paths")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ);

  srna.add_bool("show_keyframe_highlight")
      .sdna("path_viewflag", MOTIONPATH_VIEW_KFRAS)
      .label("Highlight Keyframes")
      .description("Emphasize position of keyframes on Motion Paths")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ);

  srna.add_bool("show_keyframe_numbers")
      .sdna("path_viewflag", MOTIONPATH_VIEW_KFNOS)
      .label("Show Keyframe Numbers")
      .description("Show frame numbers of Keyframes on Motion Paths")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ);

  srna.add_bool("show_keyframe_action_all")
      .sdna("path_viewflag", MOTIONPATH_VIEW_KFACT)
      .label("All Action Keyframes")
      .description(
          "For bone motion paths, search whole Action for keyframes instead of in group"
          " with matching name only (is slower)")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ);

  srna.add_int("frame_step")
      .sdna("path_step")
      .range(1, 100)
      .label("Frame Step")
      .description(
          "Number of frames between paths shown (not for 'On Keyframes' Onion-skinning method)")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ);

  /* Playback Ranges */
  srna.add_int("frame_start", PROP_TIME)
      .sdna("path_sf")
      .funcs(nullptr, "rna_AnimViz_path_start_frame_set")
      .label("Start Frame")
      .description(
          "Starting frame of range of paths to display/calculate "
          "(not for 'Around Frame' Onion-skinning method)")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ);

  srna.add_int("frame_end", PROP_TIME)
      .sdna("path_ef")
      .funcs(nullptr, "rna_AnimViz_path_end_frame_set")
      .label("End Frame")
      .description(
          "End frame of range of paths to display/calculate "
          "(not for 'Around Frame' Onion-skinning method)")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ);

  /* Around Current Ranges */
  srna.add_int("frame_before", PROP_TIME)
      .sdna("path_bc")
      .range(1, MAXFRAMEF / 2)
      .label("Before Current")
      .description(
          "Number of frames to show before the current frame "
          "(only for 'Around Frame' Onion-skinning method)")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ);

  srna.add_int("frame_after", PROP_TIME)
      .sdna("path_ac")
      .range(1, MAXFRAMEF / 2)
      .label("After Current")
      .description(
          "Number of frames to show after the current frame "
          "(only for 'Around Frame' Onion-skinning method)")
      .update(NC_OBJECT | ND_DRAW_ANIMVIZ);

  /* Readonly Property - Do any motion paths exist/need updating? (Mainly for bone paths) */
  srna.add_bool("has_motion_paths")
      .sdna("path_bakeflag", MOTIONPATH_BAKE_HAS_PATHS)
      /* NOTE: This is really an internal state var for convenience, so don't allow edits! */
      .editable(false)
      .label("Has Motion Paths")
      .description("Are there any bone paths that will need updating (read-only)");

  /* If enabled, bakes the motion paths into camera space. */
  srna.add_bool("use_camera_space_bake")
      .sdna("path_bakeflag", MOTIONPATH_BAKE_CAMERA_SPACE)
      .label("Bake to active Camera")
      .description(
          "Motion path points will be baked into the camera space of the active camera. This "
          "means "
          "they will only look right when looking through that camera. Switching cameras using "
          "markers is not supported.");

  RNA_define_lib_overridable(false);
}

/* --- */

void rna_def_animviz_common(rna::StructBuilder srna)
{
  srna.add_pointer("animation_visualization")
      .never_null()
      .sdna("avs")
      .overridable_library()
      .label("Animation Visualization")
      .description("Animation data for this data-block");
}

static void rna_def_animviz(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "AnimViz");
  srna.sdna("bAnimVizSettings")
      .label("Animation Visualization")
      .description("Settings for the visualization of motion");

  /* motion path settings (nested struct) */
  srna.add_pointer("motion_path")
      .never_null()
      .overridable_library()
      .struct_type("AnimVizMotionPaths")
      .funcs("rna_AnimViz_motion_paths_get")
      .label("Motion Paths")
      .description("Motion Path settings for visualization");
}

/* --- */

void RNA_def_animviz(BlenderRNA *brna)
{
  rna_def_animviz(brna);
  rna_def_animviz_paths(brna);

  rna_def_animviz_motion_path(brna);
  rna_def_animviz_motionpath_vert(brna);
}

}  // namespace blender

#endif
