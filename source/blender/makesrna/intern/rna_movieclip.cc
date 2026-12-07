/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_movieclip_types.h"
#include "DNA_scene_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh"

#include "BKE_movieclip.hh"

#include "WM_types.hh"

#include "MOV_enums.hh"
#include "MOV_read.hh"

#ifdef RNA_RUNTIME

#  include "DEG_depsgraph.hh"

#  include "ED_clip.hh"

#  include "DNA_screen_types.h"
#  include "DNA_space_types.h"

#  include "BKE_scene.hh"

#  include "SEQ_relations.hh"

namespace blender {

static void rna_MovieClip_reload_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);

  DEG_id_tag_update(&clip->id, ID_RECALC_SOURCE);
}

static void rna_MovieClip_size_get(PointerRNA *ptr, int *values)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);

  values[0] = clip->lastsize[0];
  values[1] = clip->lastsize[1];
}

static float rna_MovieClip_fps_get(PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  return BKE_movieclip_get_fps(clip);
}

static void rna_MovieClip_use_proxy_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  MovieClip *clip = id_cast<MovieClip *>(ptr->owner_id);
  BKE_movieclip_clear_cache(clip);
  seq::relations_invalidate_movieclip_strips(bmain, clip);
}

static void rna_MovieClipUser_proxy_render_settings_update(Main *bmain,
                                                           Scene * /*scene*/,
                                                           PointerRNA *ptr)
{
  ID *id = ptr->owner_id;
  MovieClipUser *user = static_cast<MovieClipUser *>(ptr->data);

  /* when changing render settings of space clip user
   * clear cache for clip, so all the memory is available
   * for new render settings
   */
  if (GS(id->name) == ID_SCR) {
    bScreen *screen = id_cast<bScreen *>(id);
    ScrArea *area;
    SpaceLink *sl;

    for (area = screen->areabase.first(); area; area = area->next) {
      for (sl = area->spacedata.first(); sl; sl = sl->next) {
        if (sl->spacetype == SPACE_CLIP) {
          SpaceClip *sc = reinterpret_cast<SpaceClip *>(sl);

          if (&sc->user == user) {
            MovieClip *clip = ED_space_clip_get_clip(sc);

            if (clip && (clip->flag & MCLIP_USE_PROXY)) {
              BKE_movieclip_clear_cache(clip);
              seq::relations_invalidate_movieclip_strips(bmain, clip);
            }

            break;
          }
        }
      }
    }
  }
}

static PointerRNA rna_MovieClip_metadata_get(MovieClip *clip)
{
  if (clip == nullptr || clip->anim == nullptr) {
    return {};
  }

  IDProperty *metadata = MOV_load_metadata(clip->anim);
  if (metadata == nullptr) {
    return {};
  }

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, RNA_IDPropertyWrapPtr, metadata);
  return ptr;
}

static std::optional<std::string> rna_MovieClipUser_path(const PointerRNA *ptr)
{
  if (ptr->owner_id) {
    // MovieClipUser *mc_user = ptr->data;

    switch (GS(ptr->owner_id->name)) {
      case ID_CA:
        return rna_CameraBackgroundImage_image_or_movieclip_user_path(ptr);
      default:
        break;
    }
  }

  return "";
}

}  // namespace blender

#else

namespace blender {

static void rna_def_movieclip_proxy(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MovieClipProxy");
  srna.label("Movie Clip Proxy")
      .description("Proxy parameters for a movie clip")
      .sdna("MovieClipProxy");

  /* build proxy sized */
  srna.add_bool("build_25")
      .sdna("build_size_flag", MCLIP_PROXY_SIZE_25)
      .animatable(false)
      .label("25%")
      .description("Build proxy resolution 25% of the original footage dimension");

  srna.add_bool("build_50")
      .sdna("build_size_flag", MCLIP_PROXY_SIZE_50)
      .animatable(false)
      .label("50%")
      .description("Build proxy resolution 50% of the original footage dimension");

  srna.add_bool("build_75")
      .sdna("build_size_flag", MCLIP_PROXY_SIZE_75)
      .animatable(false)
      .label("75%")
      .description("Build proxy resolution 75% of the original footage dimension");

  srna.add_bool("build_100")
      .sdna("build_size_flag", MCLIP_PROXY_SIZE_100)
      .animatable(false)
      .label("100%")
      .description("Build proxy resolution 100% of the original footage dimension");

  srna.add_bool("build_undistorted_25")
      .sdna("build_size_flag", MCLIP_PROXY_UNDISTORTED_SIZE_25)
      .animatable(false)
      .label("25%")
      .description("Build proxy resolution 25% of the original undistorted footage dimension");

  srna.add_bool("build_undistorted_50")
      .sdna("build_size_flag", MCLIP_PROXY_UNDISTORTED_SIZE_50)
      .animatable(false)
      .label("50%")
      .description("Build proxy resolution 50% of the original undistorted footage dimension");

  srna.add_bool("build_undistorted_75")
      .sdna("build_size_flag", MCLIP_PROXY_UNDISTORTED_SIZE_75)
      .animatable(false)
      .label("75%")
      .description("Build proxy resolution 75% of the original undistorted footage dimension");

  srna.add_bool("build_undistorted_100")
      .sdna("build_size_flag", MCLIP_PROXY_UNDISTORTED_SIZE_100)
      .animatable(false)
      .label("100%")
      .description("Build proxy resolution 100% of the original undistorted footage dimension");

  /* quality of proxied image */
  srna.add_int("quality", PROP_UNSIGNED)
      .sdna("quality")
      .animatable(false)
      .label("Quality")
      .description("JPEG quality of proxy images")
      .soft_range(1, 100);

  /* directory */
  srna.add_string("directory", PROP_DIRPATH)
      .sdna("dir")
      .path_supports_blend_relative()
      .animatable(false)
      .label("Directory")
      .description("Location to store the proxy files")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_MovieClip_reload_update");
}

static void rna_def_movieclipUser(BlenderRNA *brna)
{
  static const EnumPropertyItem clip_render_size_items[] = {
      {MCLIP_PROXY_RENDER_SIZE_25, "PROXY_25", 0, "25%", ""},
      {MCLIP_PROXY_RENDER_SIZE_50, "PROXY_50", 0, "50%", ""},
      {MCLIP_PROXY_RENDER_SIZE_75, "PROXY_75", 0, "75%", ""},
      {MCLIP_PROXY_RENDER_SIZE_100, "PROXY_100", 0, "100%", ""},
      {MCLIP_PROXY_RENDER_SIZE_FULL, "FULL", 0, "None, full render", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MovieClipUser");
  srna.label("Movie Clip User")
      .description("Parameters defining how a MovieClip data-block is used by another data-block")
      .path_func("rna_MovieClipUser_path");

  RNA_define_lib_overridable(true);

  srna.add_int("frame_current", PROP_TIME)
      .sdna("framenr")
      .range(MINAFRAME, MAXFRAME)
      .label("Current Frame")
      .description("Current frame number in movie or image sequence");

  /* render size */
  srna.add_enum("proxy_render_size")
      .sdna("render_size")
      .items(clip_render_size_items)
      .label("Proxy Render Size")
      .description("Display preview using full resolution or different proxy resolutions")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_MovieClipUser_proxy_render_settings_update");

  /* render undistorted */
  srna.add_bool("use_render_undistorted")
      .sdna("render_flag", MCLIP_PROXY_RENDER_UNDISTORT)
      .label("Render Undistorted")
      .description("Render preview using undistorted proxy")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_MovieClipUser_proxy_render_settings_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_movieClipScopes(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MovieClipScopes");
  srna.label("MovieClipScopes").description("Scopes for statistical view of a movie clip");
}

static void rna_def_movieclip(BlenderRNA *brna)
{
  static const EnumPropertyItem clip_source_items[] = {
      {MCLIP_SRC_SEQUENCE, "SEQUENCE", 0, "Image Sequence", "Multiple image files, as a sequence"},
      {MCLIP_SRC_MOVIE, "MOVIE", 0, "Movie File", "Movie file"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MovieClip", "ID");
  srna.label("MovieClip")
      .description("MovieClip data-block referencing an external movie file")
      .icon(ICON_SEQUENCE);

  srna.add_string("filepath", PROP_FILEPATH)
      .sdna("filepath")
      .label("File Path")
      .description("Filename of the movie or sequence file")
      .path_supports_blend_relative()
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_MovieClip_reload_update");

  srna.add_pointer("tracking").never_null().struct_type("MovieTracking");

  srna.add_pointer("proxy").never_null().struct_type("MovieClipProxy");

  /* use proxy */
  srna.add_bool("use_proxy")
      .sdna("flag", MCLIP_USE_PROXY)
      .animatable(false)
      .label("Use Proxy")
      .description("Use a preview proxy for this clip")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_MovieClip_use_proxy_update");

  srna.add_int_array("size", 2, PROP_XYZ)
      .label("Size")
      .description("Width and height in pixels, zero when image data cannot be loaded")
      .soft_range(0, 0)
      .funcs("rna_MovieClip_size_get")
      .editable(false);

  srna.add_float_array("display_aspect", 2, PROP_XYZ)
      .sdna("aspx")
      .range(0.1f, FLT_MAX)
      .soft_range(0.1f, 5000.0f)
      .step(1)
      .precision(2)
      .animatable(false)
      .label("Display Aspect")
      .description("Display Aspect for this clip, does not affect rendering")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* source */
  srna.add_enum("source")
      .items(clip_source_items)
      .label("Source")
      .description("Where the clip comes from")
      .editable(false);

  /* custom proxy directory */
  srna.add_bool("use_proxy_custom_directory")
      .sdna("flag", MCLIP_USE_PROXY_CUSTOM_DIR)
      .animatable(false)
      .label("Proxy Custom Directory")
      .description("Create proxy images in a custom directory (default is movie location)")
      .update(NC_MOVIECLIP | ND_DISPLAY, "rna_MovieClip_reload_update");

  /* annotations */
  srna.add_pointer("annotation")
      .sdna("gpd")
      .struct_type("Annotation")
      .funcs(nullptr, nullptr, nullptr, "rna_GPencil_datablocks_annotations_poll")
      .editable()
      .id_refcount()
      .label("Annotation")
      .description("Annotation data for this movie clip")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* start_frame */
  srna.add_int("frame_start")
      .sdna("start_frame")
      .label("Start Frame")
      .description(
          "Global scene frame number at which this movie starts playing "
          "(affects all data associated with a clip)")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* frame_offset */
  srna.add_int("frame_offset")
      .sdna("frame_offset")
      .label("Frame Offset")
      .description(
          "Offset of footage first frame relative to its file name "
          "(affects only how footage is loading, does not change data associated with a clip)")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* length */
  srna.add_int("frame_duration")
      .editable(false)
      .sdna("len")
      .label("Duration")
      .description("Detected duration of movie clip in frames");

  /* FPS */
  srna.add_float("fps")
      .editable(false)
      .funcs("rna_MovieClip_fps_get")
      .label("Frame Rate")
      .description("Detected frame rate of the movie clip in frames per second");

  /* color management */
  srna.add_pointer("colorspace_settings")
      .never_null()
      .sdna("colorspace_settings")
      .struct_type("ColorManagedInputColorspaceSettings")
      .label("Color Space Settings")
      .description("Input color space settings");

  /* metadata */
  rna::FunctionBuilder func = srna.add_function("metadata", "rna_MovieClip_metadata_get");
  func.description("Retrieve metadata of the movie file");
  /* return type */
  func.add_pointer("metadata")
      .struct_type("IDPropertyWrapPtr")
      .label("")
      .description("Dict-like object containing the metadata")
      .rna_pointer()
      .function_return();

  rna_def_animdata_common(srna);
}

void RNA_def_movieclip(BlenderRNA *brna)
{
  rna_def_movieclip(brna);
  rna_def_movieclip_proxy(brna);
  rna_def_movieclipUser(brna);
  rna_def_movieClipScopes(brna);
}

}  // namespace blender

#endif
