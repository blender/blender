/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "BLI_kdopbvh.hh"
#include "BLI_path_utils.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "DNA_scene_types.h"

#include "rna_internal.hh" /* own include */

#ifdef RNA_RUNTIME

#  include "DNA_screen_types.h"

#  include "BLI_math_matrix_c.hh"
#  include "BLI_math_vector_c.hh"

#  include "BKE_editmesh.hh"
#  include "BKE_global.hh"
#  include "BKE_image.hh"
#  include "BKE_image_format.hh"
#  include "BKE_main.hh"
#  include "BKE_scene.hh"
#  include "BKE_screen.hh"

#  include "DEG_depsgraph_query.hh"

#  include "ED_mesh.hh"
#  include "ED_transform.hh"
#  include "ED_transform_snap_object_context.hh"
#  include "ED_uvedit.hh"

#  include "MOV_write.hh"

#  include "SEQ_sequencer.hh"

#  include "WM_api.hh"
#  include "WM_types.hh"

#  ifdef WITH_PYTHON
#    include "BPY_extern.hh"
#  endif

namespace blender {

static void rna_Scene_frame_set(Scene *scene, Main *bmain, int frame, float subframe)
{
  double cfra = double(frame) + double(subframe);

  CLAMP(cfra, MINAFRAME, MAXFRAME);
  BKE_scene_frame_set(scene, cfra);

#  ifdef WITH_PYTHON
  BPy_BEGIN_ALLOW_THREADS;
#  endif

  for (ViewLayer *view_layer = scene->view_layers.first(); view_layer != nullptr;
       view_layer = view_layer->next)
  {
    Depsgraph *depsgraph = BKE_scene_ensure_depsgraph(bmain, scene, view_layer);
    BKE_scene_graph_update_for_newframe(depsgraph);
  }

#  ifdef WITH_PYTHON
  BPy_END_ALLOW_THREADS;
#  endif

  if (BKE_scene_camera_switch_update(scene)) {
    for (bScreen *screen = bmain->screens.first(); screen;
         screen = static_cast<bScreen *>(screen->id.next))
    {
      BKE_screen_view3d_scene_sync(screen, scene);
    }
  }

  /* don't do notifier when we're rendering, avoid some viewport crashes
   * redrawing while the data is being modified for render */
  if (!G.is_rendering) {
    /* can't use NC_SCENE|ND_FRAME because this causes wm_event_do_notifiers to call
     * BKE_scene_graph_update_for_newframe which will lose any un-keyed changes #24690. */
    // WM_main_add_notifier(NC_SCENE|ND_FRAME, scene);

    /* instead just redraw the views */
    WM_main_add_notifier(NC_WINDOW, nullptr);
  }
}

static void rna_Scene_uvedit_aspect(Scene * /*scene*/, Object *ob, float aspect[2])
{
  if ((ob->type == OB_MESH) && (ob->mode == OB_MODE_EDIT)) {
    Mesh *mesh = id_cast<Mesh *>(ob->data);
    if (EDBM_uv_check(mesh)) {
      ED_uvedit_get_aspect(ob, aspect, aspect + 1);
      return;
    }
  }

  aspect[0] = aspect[1] = 1.0f;
}

static void rna_SceneRender_get_frame_path(ID *id,
                                           RenderData *rd,
                                           Main *bmain,
                                           ReportList *reports,
                                           int frame,
                                           bool preview,
                                           const char *view,
                                           char *filepath)
{
  Scene *scene = reinterpret_cast<Scene *>(id);
  const char *suffix = BKE_scene_multiview_view_suffix_get(rd, view);

  /* avoid nullptr pointer */
  if (!suffix) {
    suffix = "";
  }

  if (BKE_imtype_is_movie(rd->im_format.imtype)) {
    BKE_blender_project_read_callback(bmain, [&](const bke::BlenderProject *project) {
      MOV_filepath_from_settings(filepath, scene, project, rd, preview != 0, suffix, reports);
    });
  }
  else {
    bke::path_templates::VariableMap template_variables;
    BKE_blender_project_read_callback(bmain, [&](const bke::BlenderProject *project) {
      BKE_add_template_variables_general(template_variables, &scene->id, project);
    });
    BKE_add_template_variables_for_render_path(template_variables, *scene);

    const char *relbase = BKE_main_blendfile_path(bmain);

    const Vector<bke::path_templates::Error> errors = BKE_image_path_from_imformat(
        filepath,
        rd->pic,
        relbase,
        &template_variables,
        (frame == INT_MIN) ? rd->cfra : frame,
        &rd->im_format,
        (rd->scemode & R_EXTENSION) != 0,
        true,
        suffix);

    if (!errors.is_empty()) {
      BKE_report_path_template_errors(reports, RPT_ERROR, rd->pic, errors);
    }
  }
}

static void rna_Scene_ray_cast(Scene * /*scene*/,
                               Depsgraph *depsgraph,
                               const float origin[3],
                               const float direction[3],
                               float ray_dist,
                               bool *r_success,
                               float r_location[3],
                               float r_normal[3],
                               int *r_index,
                               Object **r_ob,
                               float r_obmat[16])
{
  float direction_unit[3];
  normalize_v3_v3(direction_unit, direction);
  ed::transform::SnapObjectContext *sctx = ed::transform::snap_object_context_create();

  ed::transform::SnapObjectParams snap_object_params{};
  snap_object_params.snap_target_select = SCE_SNAP_TARGET_ALL;
  snap_object_params.ignore_editmode_filtering = true;

  bool ret = ed::transform::snap_object_project_ray_ex(sctx,
                                                       depsgraph,
                                                       nullptr,
                                                       &snap_object_params,
                                                       origin,
                                                       direction_unit,
                                                       &ray_dist,
                                                       r_location,
                                                       r_normal,
                                                       r_index,
                                                       (const Object **)(r_ob),
                                                       (float (*)[4])r_obmat);

  ed::transform::snap_object_context_destroy(sctx);

  if (r_ob != nullptr && *r_ob != nullptr) {
    *r_ob = DEG_get_original(*r_ob);
  }

  if (ret) {
    *r_success = true;
  }
  else {
    *r_success = false;

    unit_m4(reinterpret_cast<float (*)[4]>(r_obmat));
    zero_v3(r_location);
    zero_v3(r_normal);
  }
}

static void rna_Scene_sequencer_editing_free(Scene *scene)
{
  seq::editing_free(scene, true);
}

}  // namespace blender

#else

namespace blender {

void RNA_api_scene(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("frame_set", "rna_Scene_frame_set");
  func.description("Set scene frame updating all objects and view layers immediately");
  func.add_int("frame")
      .label("")
      .description("Frame number to set")
      .range(MINAFRAME, MAXFRAME)
      .required();
  func.add_float("subframe")
      .label("")
      .description("Subframe time, between 0.0 and 1.0")
      .range(0.0, 1.0)
      .step(1);
  func.use_main();

  func = srna.add_function("uvedit_aspect", "rna_Scene_uvedit_aspect");
  func.description("Get uv aspect for current object");
  func.add_pointer("object")
      .struct_type("Object")
      .label("")
      .description("Object")
      .never_null()
      .required();
  func.add_float_array("result", 2, PROP_XYZ)
      .label("")
      .description("aspect")
      .range(0.0f, FLT_MAX)
      .step(1)
      .function_output();

  /* Ray Cast */
  func = srna.add_function("ray_cast", "rna_Scene_ray_cast");
  func.description("Cast a ray onto evaluated geometry in world-space");

  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("")
      .description("The current dependency graph")
      .never_null()
      .required();
  /* ray start and end */
  func.add_float_array("origin", 3, PROP_XYZ)
      .label("")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .required();
  func.add_float_array("direction", 3, PROP_XYZ)
      .label("")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .required();
  func.add_float("distance")
      .label("")
      .description("Maximum distance")
      .default_value(BVH_RAYCAST_DIST_MAX)
      .range(0.0, BVH_RAYCAST_DIST_MAX)
      .step(1);
  /* return location and normal */
  func.add_bool("result").label("").function_output();
  func.add_float_array("location", 3, PROP_XYZ)
      .label("Location")
      .description("The hit location of this ray cast")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .function_output();
  func.add_float_array("normal", 3, PROP_XYZ)
      .label("Normal")
      .description("The face normal at the ray cast hit location")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .function_output();
  func.add_int("index")
      .label("")
      .description("The face index, -1 when original data isn't available")
      .soft_range(0, 0)
      .function_output();
  func.add_pointer("object")
      .struct_type("Object")
      .label("")
      .description(
          "The original (un-evaluated) object that was hit. "
          "Note that ``location``, ``normal``, and ``index`` "
          "correspond to the evaluated object's mesh.")
      .function_output();
  func.add_float_array("matrix", {4, 4}, PROP_MATRIX)
      .label("")
      .description("Matrix")
      .soft_range(0.0f, 0.0f)
      .step(1)
      .function_output();

  /* Sequencer. */
  func = srna.add_function("sequence_editor_create", "seq::editing_ensure");
  func.description("Ensure sequence editor is valid in this scene");
  func.add_pointer("sequence_editor")
      .struct_type("SequenceEditor")
      .label("")
      .description("Sequence editor data")
      .never_null()
      .function_return();

  func = srna.add_function("sequence_editor_clear", "rna_Scene_sequencer_editing_free");
  func.description("Clear sequence editor in this scene");
}

void RNA_api_scene_render(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("frame_path", "rna_SceneRender_get_frame_path");
  func.use_self_id().use_main().use_reports().description(
      "Return the absolute path to the filename to be written for a given frame");
  func.add_int("frame")
      .label("")
      .description("Frame number to use, if unset the current frame will be used")
      .default_value(INT_MIN)
      .range(INT_MIN, INT_MAX)
      .soft_range(MINAFRAME, MAXFRAME);
  func.add_bool("preview").label("Preview").description("Use preview range");
  func.add_string("view", PROP_FILEPATH)
      .label("View")
      .description("The name of the view to use to replace the \"%\" chars")
      .maxlength(FILE_MAX);
  func.add_string("filepath", PROP_FILEPATH)
      .label("File Path")
      .description("The resulting filepath from the scenes render settings")
      .buffer(FILE_MAX) /* needed for string return value */
      .function_output();
}

}  // namespace blender

#endif
