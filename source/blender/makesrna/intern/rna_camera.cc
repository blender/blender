/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_camera_types.h"
#include "DNA_text_types.h"

#include "BLI_math_rotation_c.hh"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "BLI_path_utils.hh"
#  include "BLI_string.hh"

#  include "BKE_camera.h"
#  include "BKE_image.hh"
#  include "BKE_lib_id.hh"
#  include "BKE_main.hh"
#  include "BKE_object.hh"
#  include "BKE_report.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "SEQ_relations.hh"

#  include "RE_engine.h"

namespace blender {

static float rna_Camera_angle_get(PointerRNA *ptr)
{
  const Camera *cam = id_cast<const Camera *>(ptr->owner_id);
  float sensor = BKE_camera_sensor_size(cam->sensor_fit, cam->sensor_x, cam->sensor_y);
  return focallength_to_fov(cam->lens, sensor);
}

static void rna_Camera_angle_set(PointerRNA *ptr, float value)
{
  Camera *cam = id_cast<Camera *>(ptr->owner_id);
  float sensor = BKE_camera_sensor_size(cam->sensor_fit, cam->sensor_x, cam->sensor_y);
  cam->lens = fov_to_focallength(value, sensor);
}

static float rna_Camera_angle_x_get(PointerRNA *ptr)
{
  const Camera *cam = id_cast<const Camera *>(ptr->owner_id);
  return focallength_to_fov(cam->lens, cam->sensor_x);
}

static void rna_Camera_angle_x_set(PointerRNA *ptr, float value)
{
  Camera *cam = id_cast<Camera *>(ptr->owner_id);
  cam->lens = fov_to_focallength(value, cam->sensor_x);
}

static float rna_Camera_angle_y_get(PointerRNA *ptr)
{
  const Camera *cam = id_cast<const Camera *>(ptr->owner_id);
  return focallength_to_fov(cam->lens, cam->sensor_y);
}

static void rna_Camera_angle_y_set(PointerRNA *ptr, float value)
{
  Camera *cam = id_cast<Camera *>(ptr->owner_id);
  cam->lens = fov_to_focallength(value, cam->sensor_y);
}

static void rna_Camera_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Camera *camera = id_cast<Camera *>(ptr->owner_id);

  DEG_id_tag_update(&camera->id, 0);
}

static void rna_Camera_dependency_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Camera *camera = id_cast<Camera *>(ptr->owner_id);
  DEG_relations_tag_update(bmain);
  DEG_id_tag_update(&camera->id, 0);
}

static void rna_Camera_custom_update(Main * /*bmain*/, Scene *scene, PointerRNA *ptr)
{
  Camera *camera = id_cast<Camera *>(ptr->owner_id);
  RenderEngineType *engine_type = (scene != nullptr) ? RE_engines_find(scene->r.engine) : nullptr;

  if (engine_type && engine_type->update_custom_camera) {
    /* auto update camera */
    RenderEngine *engine = RE_engine_create(engine_type);
    engine_type->update_custom_camera(engine, camera);
    RE_engine_free(engine);
  }

  DEG_id_tag_update(&camera->id, 0);
}

static void rna_Camera_custom_mode_set(PointerRNA *ptr, int value)
{
  Camera *camera = id_cast<Camera *>(ptr->owner_id);

  if (camera->custom_mode != eCamera_CustomMode(value)) {
    camera->custom_mode = eCamera_CustomMode(value);
    camera->custom_filepath[0] = '\0';

    /* replace text data-block by filepath */
    if (camera->custom_shader) {
      Text *text = reinterpret_cast<Text *>(camera->custom_shader);

      if (value == CAM_CUSTOM_SHADER_EXTERNAL && text->filepath) {
        STRNCPY(camera->custom_filepath, text->filepath);
        BLI_path_abs(camera->custom_filepath, ID_BLEND_PATH_FROM_GLOBAL(&text->id));
        BLI_path_rel(camera->custom_filepath, ID_BLEND_PATH_FROM_GLOBAL(&camera->id));
      }

      id_us_min(&camera->custom_shader->id);
      camera->custom_shader = nullptr;
    }

    /* remove any bytecode */
    if (camera->custom_bytecode) {
      MEM_delete(camera->custom_bytecode);
      camera->custom_bytecode = nullptr;
    }
    camera->custom_bytecode_hash[0] = '\0';
  }
}

static void rna_Camera_custom_bytecode_get(PointerRNA *ptr, char *value)
{
  Camera *camera = id_cast<Camera *>(ptr->owner_id);
  strcpy(value, (camera->custom_bytecode) ? camera->custom_bytecode : "");
}

static int rna_Camera_custom_bytecode_length(PointerRNA *ptr)
{
  Camera *camera = id_cast<Camera *>(ptr->owner_id);
  return (camera->custom_bytecode) ? strlen(camera->custom_bytecode) : 0;
}

static void rna_Camera_custom_bytecode_set(PointerRNA *ptr, const char *value)
{
  Camera *camera = id_cast<Camera *>(ptr->owner_id);
  if (camera->custom_bytecode) {
    MEM_delete(camera->custom_bytecode);
  }

  if (value && value[0]) {
    camera->custom_bytecode = BLI_strdup(value);
  }
  else {
    camera->custom_bytecode = nullptr;
  }
}

static CameraBGImage *rna_Camera_background_images_new(Camera *cam)
{
  CameraBGImage *bgpic = BKE_camera_background_image_new(cam);

  WM_main_add_notifier(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT, cam);

  return bgpic;
}

static void rna_Camera_background_images_remove(Camera *cam,
                                                ReportList *reports,
                                                PointerRNA *bgpic_ptr)
{
  CameraBGImage *bgpic = static_cast<CameraBGImage *>(bgpic_ptr->data);
  if (BLI_findindex(&cam->bg_images, bgpic) == -1) {
    BKE_report(reports, RPT_ERROR, "Background image cannot be removed");
  }

  BKE_camera_background_image_remove(cam, bgpic);
  bgpic_ptr->invalidate();

  WM_main_add_notifier(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT, cam);
}

static void rna_CameraBackgroundImage_image_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  CameraBGImage *bgpic = static_cast<CameraBGImage *>(ptr->data);
  BKE_image_signal(bmain, bgpic->ima, &bgpic->iuser, IMA_SIGNAL_USER_NEW_IMAGE);
}

static void rna_Camera_background_images_clear(Camera *cam)
{
  BKE_camera_background_image_clear(cam);

  WM_main_add_notifier(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT, cam);
}

static std::optional<std::string> rna_Camera_background_image_path(const PointerRNA *ptr)
{
  const CameraBGImage *bgpic = static_cast<const CameraBGImage *>(ptr->data);
  const Camera *camera = id_cast<const Camera *>(ptr->owner_id);

  const int bgpic_index = BLI_findindex(&camera->bg_images, bgpic);

  if (bgpic_index >= 0) {
    return fmt::format("background_images[{}]", bgpic_index);
  }

  return std::nullopt;
}

std::optional<std::string> rna_CameraBackgroundImage_image_or_movieclip_user_path(
    const PointerRNA *ptr)
{
  const char *user = static_cast<const char *>(ptr->data);
  const Camera *camera = id_cast<const Camera *>(ptr->owner_id);

  int bgpic_index = BLI_findindex(&camera->bg_images, user - offsetof(CameraBGImage, iuser));
  if (bgpic_index >= 0) {
    return fmt::format("background_images[{}].image_user", bgpic_index);
  }

  bgpic_index = BLI_findindex(&camera->bg_images, user - offsetof(CameraBGImage, cuser));
  if (bgpic_index >= 0) {
    return fmt::format("background_images[{}].clip_user", bgpic_index);
  }

  return std::nullopt;
}

static bool rna_Camera_background_images_override_apply(
    Main *bmain, RNAPropertyOverrideApplyContext &rnaapply_ctx)
{
  PointerRNA *ptr_dst = &rnaapply_ctx.ptr_dst;
  PointerRNA *ptr_src = &rnaapply_ctx.ptr_src;
  PropertyRNA *prop_dst = rnaapply_ctx.prop_dst;
  IDOverrideLibraryPropertyOperation *opop = rnaapply_ctx.liboverride_operation;

  BLI_assert_msg(opop->operation == LIBOVERRIDE_OP_INSERT_AFTER,
                 "Unsupported RNA override operation on background images collection");

  Camera *cam_dst = id_cast<Camera *>(ptr_dst->owner_id);
  const Camera *cam_src = id_cast<const Camera *>(ptr_src->owner_id);

  /* Remember that insertion operations are defined and stored in correct order, which means that
   * even if we insert several items in a row, we always insert first one, then second one, etc.
   * So we should always find 'anchor' constraint in both _src *and* _dst. */
  CameraBGImage *bgpic_anchor = static_cast<CameraBGImage *>(
      BLI_findlink(&cam_dst->bg_images, opop->subitem_reference_index));

  /* If `bgpic_anchor` is nullptr, `bgpic_src` will be inserted in first position. */
  const CameraBGImage *bgpic_src = static_cast<const CameraBGImage *>(
      BLI_findlink(&cam_src->bg_images, opop->subitem_local_index));

  if (bgpic_src == nullptr) {
    BLI_assert(bgpic_src != nullptr);
    return false;
  }

  CameraBGImage *bgpic_dst = BKE_camera_background_image_copy(bgpic_src, 0);

  /* This handles nullptr anchor as expected by adding at head of list. */
  BLI_insertlinkafter(&cam_dst->bg_images, bgpic_anchor, bgpic_dst);

  if (bmain) {
    RNA_property_update_main(bmain, nullptr, ptr_dst, prop_dst);
  }
  return true;
}

static void rna_Camera_dof_update(Main *bmain, Scene *scene, PointerRNA * /*ptr*/)
{
  seq::relations_invalidate_scene_strips(bmain, scene);
  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, scene);
}

std::optional<std::string> rna_CameraDOFSettings_path(const PointerRNA *ptr)
{
  /* if there is ID-data, resolve the path using the index instead of by name,
   * since the name used is the name of the texture assigned, but the texture
   * may be used multiple times in the same stack
   */
  if (ptr->owner_id) {
    if (GS(ptr->owner_id->name) == ID_CA) {
      return "dof";
    }
  }

  return "";
}

static void rna_CameraDOFSettings_aperture_blades_set(PointerRNA *ptr, const int value)
{
  CameraDOFSettings *dofsettings = static_cast<CameraDOFSettings *>(ptr->data);

  if (ELEM(value, 1, 2)) {
    if (dofsettings->aperture_blades == 0) {
      dofsettings->aperture_blades = 3;
    }
    else {
      dofsettings->aperture_blades = 0;
    }
  }
  else {
    dofsettings->aperture_blades = value;
  }
}

}  // namespace blender

#else

namespace blender {

static void rna_def_camera_background_image(BlenderRNA *brna)
{
  static const EnumPropertyItem bgpic_source_items[] = {
      {CAM_BGIMG_SOURCE_IMAGE, "IMAGE", 0, "Image", ""},
      {CAM_BGIMG_SOURCE_MOVIE, "MOVIE_CLIP", 0, "Movie Clip", ""},
      {CAM_BGIMG_SOURCE_RENDER_RESULT,
       "RENDER_RESULT",
       0,
       "Render Result",
       "Render result of the scene"},
      {CAM_BGIMG_SOURCE_VIEWER_NODE,
       "VIEWER_NODE",
       0,
       "Viewer Node",
       "Active compositor Viewer node of the scene"},
  };

  static const EnumPropertyItem bgpic_camera_frame_items[] = {
      {0, "STRETCH", 0, "Stretch", ""},
      {CAM_BGIMG_FLAG_CAMERA_ASPECT, "FIT", 0, "Fit", ""},
      {CAM_BGIMG_FLAG_CAMERA_ASPECT | CAM_BGIMG_FLAG_CAMERA_CROP, "CROP", 0, "Crop", ""},
  };

  static const EnumPropertyItem bgpic_display_depth_items[] = {
      {0, "BACK", 0, "Back", ""},
      {CAM_BGIMG_FLAG_FOREGROUND, "FRONT", 0, "Front", ""},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "CameraBackgroundImage");
  srna.sdna("CameraBGImage")
      .label("Background Image")
      .description("Image and settings for display in the 3D View background")
      .path_func("rna_Camera_background_image_path");

  srna.add_bool("is_override_data")
      .label("Override Background Image")
      .description(
          "In a local override camera, whether this background image comes from "
          "the linked reference camera, or is local to the override")
      .editable(false)
      .sdna_negative("flag", CAM_BGIMG_FLAG_OVERRIDE_LIBRARY_LOCAL);

  RNA_define_lib_overridable(true);

  srna.add_enum("source")
      .sdna("source")
      .items(bgpic_source_items)
      .label("Background Source")
      .description("Data source used for background")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_pointer("image")
      .sdna("ima")
      .label("Image")
      .description("Image displayed and edited in this space")
      .editable()
      .overridable_library()
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT, "rna_CameraBackgroundImage_image_update");

  srna.add_pointer("clip")
      .sdna("clip")
      .label("MovieClip")
      .description("Movie clip displayed and edited in this space")
      .editable()
      .overridable_library()
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_pointer("image_user")
      .never_null()
      .struct_type("ImageUser")
      .sdna("iuser")
      .label("Image User")
      .description("Parameters defining which layer, pass and frame of the image is displayed")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_pointer("clip_user")
      .never_null()
      .struct_type("MovieClipUser")
      .sdna("cuser")
      .label("Clip User")
      .description("Parameters defining which frame of the movie clip is displayed")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_float_array("offset", 2, PROP_XYZ)
      .sdna("offset")
      .label("Offset")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(0.1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_float("scale")
      .sdna("scale")
      .label("Scale")
      .description("Scale the background image")
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 10.0)
      .step(0.100)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_float("rotation", PROP_ANGLE)
      .sdna("rotation")
      .label("Rotation")
      .description("Rotation for the background image (ortho view only)")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("use_flip_x")
      .sdna("flag", CAM_BGIMG_FLAG_FLIP_X)
      .label("Flip Horizontally")
      .description("Flip the background image horizontally")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("use_flip_y")
      .sdna("flag", CAM_BGIMG_FLAG_FLIP_Y)
      .label("Flip Vertically")
      .description("Flip the background image vertically")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_float("alpha", PROP_FACTOR)
      .sdna("alpha")
      .label("Opacity")
      .description("Image opacity to blend the image against the background color")
      .range(0.0, 1.0)
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_expanded")
      .no_deg_update()
      .sdna("flag", CAM_BGIMG_FLAG_EXPANDED)
      .label("Show Expanded")
      .description("Show the details in the user interface")
      .icon(ICON_RIGHTARROW, 1);

  srna.add_bool("use_camera_clip")
      .sdna("flag", CAM_BGIMG_FLAG_CAMERACLIP)
      .label("Camera Clip")
      .description("Use movie clip from active scene camera")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_background_image")
      .sdna_negative("flag", CAM_BGIMG_FLAG_DISABLED)
      .label("Show Background Image")
      .description("Show this image as background")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_on_foreground")
      .sdna("flag", CAM_BGIMG_FLAG_FOREGROUND)
      .label("Show On Foreground")
      .description("Show this image in front of objects in viewport")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  /* expose 1 flag as a enum of 2 items */
  srna.add_enum("display_depth")
      .sdna_bitflag("flag")
      .items(bgpic_display_depth_items)
      .label("Depth")
      .description("Display under or over everything")
      .translation_context(BLT_I18NCONTEXT_ID_CAMERA)
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  /* expose 2 flags as a enum of 3 items */
  srna.add_enum("frame_method")
      .sdna_bitflag("flag")
      .items(bgpic_camera_frame_items)
      .default_value(CAM_BGIMG_FLAG_CAMERA_ASPECT)
      .label("Frame Method")
      .description("How the image fits in the camera frame")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  RNA_define_lib_overridable(false);
}

static void rna_def_camera_background_images(BlenderRNA *brna,
                                             rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("CameraBackgroundImages");
  rna::StructBuilder srna = rna::add_struct(brna, "CameraBackgroundImages");
  srna.sdna("Camera").label("Background Images").description("Collection of background images");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Camera_background_images_new");
  func.description("Add new background image");
  func.add_pointer("image")
      .struct_type("CameraBackgroundImage")
      .label("")
      .description("Image displayed as viewport background")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Camera_background_images_remove");
  func.description("Remove background image").use_reports();
  func.add_pointer("image")
      .struct_type("CameraBackgroundImage")
      .label("")
      .description("Image displayed as viewport background")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("clear", "rna_Camera_background_images_clear");
  func.description("Remove all background images");
}

static void rna_def_camera_stereo_data(BlenderRNA *brna)
{
  static const EnumPropertyItem convergence_mode_items[] = {
      {CAM_S3D_OFFAXIS, "OFFAXIS", 0, "Off-Axis", "Off-axis frustums converging in a plane"},
      {CAM_S3D_PARALLEL, "PARALLEL", 0, "Parallel", "Parallel cameras with no convergence"},
      {CAM_S3D_TOE,
       "TOE",
       0,
       "Toe-in",
       "Rotated cameras, looking at the same point at the convergence distance"},
  };

  static const EnumPropertyItem pivot_items[] = {
      {CAM_S3D_PIVOT_LEFT, "LEFT", 0, "Left", ""},
      {CAM_S3D_PIVOT_RIGHT, "RIGHT", 0, "Right", ""},
      {CAM_S3D_PIVOT_CENTER, "CENTER", 0, "Center", ""},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "CameraStereoData");
  srna.sdna("CameraStereoSettings")
      .nested(brna, "Camera")
      .label("Stereo")
      .description("Stereoscopy settings for a Camera data-block");

  RNA_define_lib_overridable(true);

  srna.add_enum("convergence_mode")
      .items(convergence_mode_items)
      .label("Mode")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_enum("pivot").items(pivot_items).label("Pivot").update(NC_OBJECT | ND_DRAW);

  srna.add_float("interocular_distance", PROP_DISTANCE)
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1e4f)
      .step(1)
      .label("Interocular Distance")
      .description(
          "Set the distance between the eyes - the stereo plane distance / 30 should be fine")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("convergence_distance", PROP_DISTANCE)
      .range(0.00001f, FLT_MAX)
      .soft_range(0.00001f, 15.0f)
      .step(1)
      .label("Convergence Plane Distance")
      .description(
          "The converge point for the stereo cameras "
          "(often the distance between a projector and the projection screen)")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("use_spherical_stereo")
      .sdna("flag", CAM_S3D_SPHERICAL)
      .label("Spherical Stereo")
      .description(
          "Render every pixel rotating the camera around the "
          "middle of the interocular distance")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("use_pole_merge")
      .sdna("flag", CAM_S3D_POLE_MERGE)
      .label("Use Pole Merge")
      .description("Fade interocular distance to 0 after the given cutoff angle")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("pole_merge_angle_from", PROP_ANGLE)
      .range(0.0f, M_PI_2)
      .label("Pole Merge Start Angle")
      .description("Angle at which interocular distance starts to fade to 0")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("pole_merge_angle_to", PROP_ANGLE)
      .range(0.0f, M_PI_2)
      .label("Pole Merge End Angle")
      .description("Angle at which interocular distance is 0")
      .update(NC_OBJECT | ND_DRAW);

  RNA_define_lib_overridable(false);
}

static void rna_def_camera_dof_settings_data(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CameraDOFSettings");
  srna.sdna("CameraDOFSettings")
      .path_func("rna_CameraDOFSettings_path")
      .label("Depth of Field")
      .description("Depth of Field settings");

  RNA_define_lib_overridable(true);

  srna.add_bool("use_dof")
      .sdna("flag", CAM_DOF_ENABLED)
      .label("Depth of Field")
      .description("Use Depth of Field")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_dof_update");

  srna.add_pointer("focus_object")
      .struct_type("Object")
      .sdna("focus_object")
      .editable()
      .overridable_library()
      .label("Focus Object")
      .description("Use this object to define the depth of field focal point")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_dependency_update");

  srna.add_string("focus_subtarget")
      .sdna("focus_subtarget")
      .label("Focus Bone")
      .description("Use this armature bone to define the depth of field focal point")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_dependency_update");

  srna.add_float("focus_distance", PROP_DISTANCE)
      // .sdna("focus_distance")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 5000.0f)
      .step(1)
      .precision(4)
      .label("Focus Distance")
      .description("Distance to the focus point for depth of field")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_dof_update");

  srna.add_float("aperture_fstop")
      .label("F-Stop")
      .description(
          "F-Stop ratio (lower numbers give more defocus, higher numbers give a sharper image)")
      .range(0.0f, FLT_MAX)
      .soft_range(0.1f, 128.0f)
      .precision(1)
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_dof_update");

  srna.add_int("aperture_blades")
      .label("Blades")
      .description("Number of blades in aperture for polygonal bokeh (at least 3)")
      .range(0, 16)
      .funcs(nullptr, "rna_CameraDOFSettings_aperture_blades_set")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_dof_update");

  srna.add_float("aperture_rotation", PROP_ANGLE)
      .label("Rotation")
      .description("Rotation of blades in aperture")
      .range(-M_PI, M_PI)
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_dof_update");

  srna.add_float("aperture_ratio")
      .label("Ratio")
      .description("Distortion to simulate anamorphic lens bokeh")
      .range(0.01f, FLT_MAX)
      .soft_range(0.01f, 2.0f)
      .step(0.1)
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_dof_update");

  RNA_define_lib_overridable(false);
}

void RNA_def_camera(BlenderRNA *brna)
{
  PropertyRNA *prop;
  static const EnumPropertyItem prop_type_items[] = {
      {CAM_PERSP, "PERSP", 0, "Perspective", ""},
      {CAM_ORTHO, "ORTHO", 0, "Orthographic", ""},
      {CAM_PANO, "PANO", 0, "Panoramic", ""},
      {CAM_CUSTOM, "CUSTOM", 0, "Custom", ""},
  };
  static const EnumPropertyItem prop_lens_unit_items[] = {
      {0, "MILLIMETERS", 0, "Millimeters", "Specify focal length of the lens in millimeters"},
      {CAM_ANGLETOGGLE,
       "FOV",
       0,
       "Field of View",
       "Specify the lens as the field of view's angle"},
  };
  static const EnumPropertyItem sensor_fit_items[] = {
      {CAMERA_SENSOR_FIT_AUTO,
       "AUTO",
       0,
       "Auto",
       "Fit to the sensor width or height depending on image resolution"},
      {CAMERA_SENSOR_FIT_HOR, "HORIZONTAL", 0, "Horizontal", "Fit to the sensor width"},
      {CAMERA_SENSOR_FIT_VERT, "VERTICAL", 0, "Vertical", "Fit to the sensor height"},
  };

  static const EnumPropertyItem panorama_type_items[] = {
      {CAM_PANORAMA_EQUIRECTANGULAR,
       "EQUIRECTANGULAR",
       0,
       "Equirectangular",
       "Spherical camera for environment maps, also known as Lat Long panorama"},
      {CAM_PANORAMA_EQUIANGULAR_CUBEMAP_FACE,
       "EQUIANGULAR_CUBEMAP_FACE",
       0,
       "Equiangular Cubemap Face",
       "Single face of an equiangular cubemap"},
      {CAM_PANORAMA_MIRRORBALL,
       "MIRRORBALL",
       0,
       "Mirror Ball",
       "Mirror ball mapping for environment maps"},
      {CAM_PANORAMA_FISHEYE_EQUIDISTANT,
       "FISHEYE_EQUIDISTANT",
       0,
       "Fisheye Equidistant",
       "Ideal for fulldomes, ignore the sensor dimensions"},
      {CAM_PANORAMA_FISHEYE_EQUISOLID,
       "FISHEYE_EQUISOLID",
       0,
       "Fisheye Equisolid",
       "Similar to most fisheye modern lens, takes sensor dimensions into consideration"},
      {CAM_PANORAMA_FISHEYE_LENS_POLYNOMIAL,
       "FISHEYE_LENS_POLYNOMIAL",
       0,
       "Fisheye Lens Polynomial",
       "Defines the lens projection as polynomial to allow real world camera lenses to be "
       "mimicked"},
      {CAM_PANORAMA_CENTRAL_CYLINDRICAL,
       "CENTRAL_CYLINDRICAL",
       0,
       "Central Cylindrical",
       "Projection onto a virtual cylinder from its center, similar as a rotating panoramic "
       "camera"},
  };

  static const EnumPropertyItem custom_mode_items[] = {
      {CAM_CUSTOM_SHADER_INTERNAL, "INTERNAL", 0, "Internal", "Use internal text data-block"},
      {CAM_CUSTOM_SHADER_EXTERNAL, "EXTERNAL", 0, "External", "Use external file"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Camera", "ID");
  srna.label("Camera")
      .description("Camera data-block for storing camera settings")
      .icon(ICON_CAMERA_DATA);

  RNA_define_lib_overridable(true);

  /* Enums */
  srna.add_enum("type")
      .items(prop_type_items)
      .label("Type")
      .description("Camera types")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_enum("sensor_fit")
      .sdna("sensor_fit")
      .items(sensor_fit_items)
      .label("Sensor Fit")
      .description("Method to fit image and field of view angle inside the sensor")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  /* Number values */

  srna.add_float("passepartout_alpha", PROP_FACTOR)
      .sdna("passepartalpha")
      .label("Passepartout Alpha")
      .description("Opacity (alpha) of the darkened overlay in Camera view")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_float("angle_x", PROP_ANGLE)
      .range(DEG2RAD(0.367), DEG2RAD(172.847))
      .animatable(false)
      .label("Horizontal FOV")
      .description("Camera lens horizontal field of view")
      .funcs("rna_Camera_angle_x_get", "rna_Camera_angle_x_set")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("angle_y", PROP_ANGLE)
      .range(DEG2RAD(0.367), DEG2RAD(172.847))
      .animatable(false)
      .label("Vertical FOV")
      .description("Camera lens vertical field of view")
      .funcs("rna_Camera_angle_y_get", "rna_Camera_angle_y_set")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("angle", PROP_ANGLE)
      .range(DEG2RAD(0.367), DEG2RAD(172.847))
      .animatable(false)
      .label("Field of View")
      .description("Camera lens field of view")
      .funcs("rna_Camera_angle_get", "rna_Camera_angle_set")
      .default_value(0.6911504f)
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("clip_start", PROP_DISTANCE)
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .label("Clip Start")
      .description("Camera near clipping distance")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("clip_end", PROP_DISTANCE)
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .label("Clip End")
      .description("Camera far clipping distance")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("lens", PROP_DISTANCE_CAMERA)
      .sdna("lens")
      .range(1.0f, FLT_MAX)
      .soft_range(1.0f, 5000.0f)
      .step(100)
      .precision(4)
      .label("Focal Length")
      .description("Perspective Camera focal length value in millimeters")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("sensor_width", PROP_DISTANCE_CAMERA)
      .sdna("sensor_x")
      .range(1.0f, FLT_MAX)
      .soft_range(1.0f, 100.0f)
      .step(100)
      .precision(4)
      .label("Sensor Width")
      .description("Horizontal size of the image sensor area in millimeters")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("sensor_height", PROP_DISTANCE_CAMERA)
      .sdna("sensor_y")
      .range(1.0f, FLT_MAX)
      .soft_range(1.0f, 100.0f)
      .step(100)
      .precision(4)
      .label("Sensor Height")
      .description("Vertical size of the image sensor area in millimeters")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("ortho_scale")
      .sdna("ortho_scale")
      .range(FLT_MIN, FLT_MAX)
      .soft_range(0.001f, 10000.0f)
      .label("Orthographic Scale")
      .description("Orthographic Camera scale (similar to zoom)")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("display_size", PROP_DISTANCE)
      .sdna("drawsize")
      .range(0.01f, 1000.0f)
      .soft_range(0.01, 100)
      .step(1)
      .precision(2)
      .label("Display Size")
      .description("Apparent size of the Camera object in the 3D View")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("shift_x")
      .sdna("shiftx")
      .soft_range(-2.0, 2.0)
      .step(1)
      .label("Shift X")
      .description("Camera horizontal shift")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("shift_y")
      .sdna("shifty")
      .soft_range(-2.0, 2.0)
      .step(1)
      .label("Shift Y")
      .description("Camera vertical shift")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  /* Stereo Settings */
  srna.add_pointer("stereo")
      .never_null()
      .sdna("stereo")
      .struct_type("CameraStereoData")
      .label("Stereo");

  /* flag */
  srna.add_bool("show_limits")
      .sdna("flag", CAM_SHOWLIMITS)
      .label("Show Limits")
      .description("Display the clipping range and focus point on the camera")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("show_mist")
      .sdna("flag", CAM_SHOWMIST)
      .label("Show Mist")
      .description("Display a line from the Camera to indicate the mist area")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("show_passepartout")
      .sdna("flag", CAM_SHOWPASSEPARTOUT)
      .label("Show Passepartout")
      .description("Show a darkened overlay outside the image area in Camera view")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_safe_areas")
      .sdna("flag", CAM_SHOW_SAFE_MARGINS)
      .label("Show Safe Areas")
      .description("Show TV title safe and action safe areas in Camera view")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_safe_center")
      .sdna("flag", CAM_SHOW_SAFE_CENTER)
      .label("Show Center-Cut Safe Areas")
      .description("Show safe areas to fit content in a different aspect ratio")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_name")
      .sdna("flag", CAM_SHOWNAME)
      .label("Show Name")
      .description("Show the active Camera's name in Camera view")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_sensor")
      .sdna("flag", CAM_SHOWSENSOR)
      .label("Show Sensor Size")
      .description("Show sensor size (film gate) in Camera view")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_background_images")
      .sdna("flag", CAM_SHOW_BG_IMAGE)
      .label("Display Background Images")
      .description("Display reference images behind objects in the 3D View")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_enum("lens_unit")
      .sdna_bitflag("flag")
      .items(prop_lens_unit_items)
      .label("Lens Unit")
      .description("Unit to edit lens in for the user interface");

  /* Composition Guides */
  srna.add_float_array("composition_guide_color", 4, PROP_COLOR)
      .label("Composition Guide Color")
      .description("Color and alpha for compositional guide overlays")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_composition_center")
      .sdna("composition_guide_flags", COMPOSITION_GUIDES_CENTER)
      .label("Center")
      .description("Display center composition guide inside the camera view")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_composition_center_diagonal")
      .sdna("composition_guide_flags", COMPOSITION_GUIDES_CENTER_DIAG)
      .label("Center Diagonal")
      .description("Display diagonal center composition guide inside the camera view")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_composition_thirds")
      .sdna("composition_guide_flags", COMPOSITION_GUIDES_THIRDS)
      .label("Thirds")
      .description("Display rule of thirds composition guide inside the camera view")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_composition_golden")
      .sdna("composition_guide_flags", COMPOSITION_GUIDES_GOLDEN)
      .label("Golden Ratio")
      .description("Display golden ratio composition guide inside the camera view")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_composition_golden_tria_a")
      .sdna("composition_guide_flags", COMPOSITION_GUIDES_GOLDEN_TRI_A)
      .label("Golden Triangle A")
      .description("Display golden triangle A composition guide inside the camera view")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_composition_golden_tria_b")
      .sdna("composition_guide_flags", COMPOSITION_GUIDES_GOLDEN_TRI_B)
      .label("Golden Triangle B")
      .description("Display golden triangle B composition guide inside the camera view")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_composition_harmony_tri_a")
      .sdna("composition_guide_flags", COMPOSITION_GUIDES_HARMONY_TRI_A)
      .label("Harmonious Triangle A")
      .description("Display harmony A composition guide inside the camera view")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  srna.add_bool("show_composition_harmony_tri_b")
      .sdna("composition_guide_flags", COMPOSITION_GUIDES_HARMONY_TRI_B)
      .label("Harmonious Triangle B")
      .description("Display harmony B composition guide inside the camera view")
      .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  /* Panoramic settings. */
  srna.add_enum("panorama_type")
      .items(panorama_type_items)
      .label("Panorama Type")
      .description("Distortion to use for the calculation")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("fisheye_fov", PROP_ANGLE)
      .range(0.1745, 10.0 * M_PI)
      .soft_range(0.1745, 2.0 * M_PI)
      .step(3)
      .precision(2)
      .label("Field of View")
      .description("Field of view for the fisheye lens")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("fisheye_lens")
      .range(0.01, 100.0)
      .soft_range(0.01, 15.0)
      .step(3)
      .precision(2)
      .label("Fisheye Lens")
      .description("Lens focal length (mm)")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("latitude_min", PROP_ANGLE)
      .range(-0.5 * M_PI, 0.5 * M_PI)
      .step(3)
      .precision(2)
      .label("Min Latitude")
      .description("Minimum latitude (vertical angle) for the equirectangular lens")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("latitude_max", PROP_ANGLE)
      .range(-0.5 * M_PI, 0.5 * M_PI)
      .step(3)
      .precision(2)
      .label("Max Latitude")
      .description("Maximum latitude (vertical angle) for the equirectangular lens")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("longitude_min", PROP_ANGLE)
      .soft_range(-M_PI, M_PI)
      .step(3)
      .precision(2)
      .label("Min Longitude")
      .description("Minimum longitude (horizontal angle) for the equirectangular lens")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("longitude_max", PROP_ANGLE)
      .soft_range(-M_PI, M_PI)
      .step(3)
      .precision(2)
      .label("Max Longitude")
      .description("Maximum longitude (horizontal angle) for the equirectangular lens")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("fisheye_polynomial_k0", PROP_ANGLE)
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(0.1)
      .precision(6)
      .label("Fisheye Polynomial K0")
      .description("Coefficient K0 of the lens polynomial")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("fisheye_polynomial_k1", PROP_ANGLE)
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(0.1)
      .precision(6)
      .label("Fisheye Polynomial K1")
      .description("Coefficient K1 of the lens polynomial")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("fisheye_polynomial_k2", PROP_ANGLE)
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(0.1)
      .precision(6)
      .label("Fisheye Polynomial K2")
      .description("Coefficient K2 of the lens polynomial")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("fisheye_polynomial_k3", PROP_ANGLE)
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(0.1)
      .precision(6)
      .label("Fisheye Polynomial K3")
      .description("Coefficient K3 of the lens polynomial")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("fisheye_polynomial_k4", PROP_ANGLE)
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(0.1)
      .precision(6)
      .label("Fisheye Polynomial K4")
      .description("Coefficient K4 of the lens polynomial")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("central_cylindrical_range_u_min", PROP_ANGLE)
      .soft_range(-M_PI, M_PI)
      .step(3)
      .precision(2)
      .label("Min Longitude")
      .description("Minimum Longitude value for the central cylindrical lens")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("central_cylindrical_range_u_max", PROP_ANGLE)
      .soft_range(-M_PI, M_PI)
      .step(3)
      .precision(2)
      .label("Max Longitude")
      .description("Maximum Longitude value for the central cylindrical lens")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("central_cylindrical_range_v_min", PROP_DISTANCE)
      .soft_range(-10.0f, 10.0f)
      .step(0.1f)
      .label("Min Height")
      .description("Minimum Height value for the central cylindrical lens")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("central_cylindrical_range_v_max", PROP_DISTANCE)
      .soft_range(-10.0f, 10.0f)
      .step(0.1f)
      .label("Max Height")
      .description("Maximum Height value for the central cylindrical lens")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_float("central_cylindrical_radius", PROP_DISTANCE)
      .range(0.00001f, FLT_MAX)
      .soft_range(0.00001f, 10.0f)
      .step(0.1f)
      .label("Cylinder Radius")
      .description("Radius of the virtual cylinder")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  /* Custom camera. */
  srna.add_string("custom_filepath", PROP_FILEPATH)
      .label("Custom File Path")
      .description("Path to the shader defining the custom camera")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_custom_update");

  srna.add_pointer("custom_shader")
      .struct_type("Text")
      .editable()
      .id_refcount()
      .label("Custom Shader")
      .description("Shader defining the custom camera")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_custom_update");

  srna.add_enum("custom_mode")
      .funcs(nullptr, "rna_Camera_custom_mode_set")
      .items(custom_mode_items)
      .label("Custom shader source")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_string("custom_bytecode")
      .funcs("rna_Camera_custom_bytecode_get",
             "rna_Camera_custom_bytecode_length",
             "rna_Camera_custom_bytecode_set")
      .label("Custom Bytecode")
      .description("Compiled bytecode of the custom shader")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  srna.add_string("custom_bytecode_hash")
      .label("Custom Bytecode Hash")
      .description(
          "Hash of the compiled bytecode of the custom shader, for quick equality checking")
      .update(NC_OBJECT | ND_DRAW, "rna_Camera_update");

  /* pointers */
  srna.add_pointer("dof")
      .never_null()
      .struct_type("CameraDOFSettings")
      .label("Depth Of Field")
      .update(NC_OBJECT | ND_DRAW);

  prop = srna.add_collection("background_images")
             .sdna("bg_images")
             .struct_type("CameraBackgroundImage")
             .label("Background Images")
             .description("List of background images")
             .override_library_insertion()
             .override_no_prop_name()
             .override_funcs(nullptr, nullptr, "rna_Camera_background_images_override_apply")
             .update(NC_CAMERA | ND_DRAW_RENDER_VIEWPORT);

  RNA_define_lib_overridable(false);

  rna_def_animdata_common(srna);

  rna_def_camera_background_image(brna);
  rna_def_camera_background_images(brna, prop);

  /* Nested Data. */
  RNA_define_animate_sdna(true);

  /* *** Animated *** */
  rna_def_camera_stereo_data(brna);
  rna_def_camera_dof_settings_data(brna);

  /* Camera API */
  RNA_api_camera(srna);
}

}  // namespace blender

#endif
