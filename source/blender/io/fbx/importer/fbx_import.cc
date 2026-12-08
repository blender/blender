/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup fbx
 */

#include "BKE_camera.h"
#include "BKE_layer.hh"
#include "BKE_lib_id.hh"
#include "BKE_library.hh"
#include "BKE_light.h"
#include "BKE_mesh.hh"
#include "BKE_object.hh"
#include "BKE_object_types.hh"
#include "BKE_report.hh"

#include "BLI_fileops.hh"
#include "BLI_math_matrix.hh"
#include "BLI_math_matrix_c.hh"
#include "BLI_math_rotation_c.hh"
#include "BLI_set.hh"
#include "BLI_task.hh"

#include "DEG_depsgraph.hh"
#include "DEG_depsgraph_build.hh"

#include "DNA_camera_types.h"
#include "DNA_collection_types.h"
#include "DNA_light_types.h"
#include "DNA_mesh_types.h"
#include "DNA_object_types.h"
#include "DNA_scene_types.h"

#include "IO_fbx.hh"

#include "fbx_import.hh"
#include "fbx_import_anim.hh"
#include "fbx_import_armature.hh"
#include "fbx_import_material.hh"
#include "fbx_import_mesh.hh"
#include "fbx_import_util.hh"

#include "CLG_log.h"

namespace blender {

static CLG_LogRef LOG = {"io.fbx"};

namespace io::fbx {

struct FbxImportContext {
  Main *bmain;
  const ufbx_scene &fbx;
  const FBXImportParams &params;
  std::string base_dir;
  FbxElementMapping mapping;

  FbxImportContext(Main *main, const ufbx_scene *fbx, const FBXImportParams &params)
      : bmain(main), fbx(*fbx), params(params)
  {
    char basedir[FILE_MAX];
    BLI_path_split_dir_part(params.filepath, basedir);
    base_dir = basedir;

    ufbx_transform root_tr;
    root_tr.translation = ufbx_zero_vec3;
    root_tr.rotation = this->fbx.metadata.root_rotation;
    root_tr.scale.x = root_tr.scale.y = root_tr.scale.z = this->fbx.metadata.root_scale;
    this->mapping.global_conv_matrix = ufbx_transform_to_matrix(&root_tr);

    this->init_axis_conversion();
  }

  void init_axis_conversion();
  void adjust_axis_conversion();
  void import_globals(Scene *scene) const;
  void import_meshes();
  void import_cameras();
  void import_lights();
  void import_empties();
  void import_armatures();
  void import_animation(double fps);

  void setup_hierarchy();
};

/* Conversion between axis conventions maps each axis onto another axis (possibly negated),
 * round the matrix entries so that conversion is exact.
 * Returns whether the matrix is not identity. */
static bool round_axis_matrix(ufbx_matrix &matrix)
{
  bool is_identity = true;
  for (int col = 0; col < 3; col++) {
    for (int row = 0; row < 3; row++) {
      ufbx_real &value = matrix.cols[col].v[row];
      value = std::round(value);
      is_identity &= value == (col == row ? 1.0 : 0.0);
    }
  }
  return !is_identity;
}

void FbxImportContext::init_axis_conversion()
{
  /* Rotation from file axes to Blender axes, as applied by ufbx to top-level nodes. */
  ufbx_transform file_rotation = ufbx_identity_transform;
  file_rotation.rotation = this->fbx.metadata.root_rotation;
  const ufbx_matrix file_matrix = ufbx_transform_to_matrix(&file_rotation);

  /* Rotation that we want. */
  ufbx_matrix matrix = file_matrix;
  if (this->params.use_manual_orientation) {
    float manual[3][3];
    mat3_from_axis_conversion(
        IO_AXIS_Y, IO_AXIS_Z, this->params.forward_axis, this->params.up_axis, manual);
    for (int col = 0; col < 3; col++) {
      for (int row = 0; row < 3; row++) {
        matrix.cols[col].v[row] = manual[col][row];
      }
    }
    /* Rotate the scene by what is left after undoing the rotation done by ufbx. */
    const ufbx_matrix file_matrix_inv = ufbx_matrix_invert(&file_matrix);
    ufbx_matrix scene_matrix = ufbx_matrix_mul(&matrix, &file_matrix_inv);
    if (round_axis_matrix(scene_matrix)) {
      this->mapping.rotate_scene = true;
      this->mapping.scene_matrix = scene_matrix;
      this->mapping.scene_rotation = ufbx_matrix_to_transform(&scene_matrix).rotation;
    }
  }

  if (this->params.bake_space_transform && round_axis_matrix(matrix)) {
    this->mapping.bake_axes = true;
    this->mapping.bake_axes_matrix = matrix;
    this->mapping.bake_axes_rotation = ufbx_matrix_to_transform(&matrix).rotation;
  }
}

void FbxImportContext::adjust_axis_conversion()
{
  if (!this->mapping.rotate_scene && !this->mapping.bake_axes) {
    return;
  }

  /* ufbx applied the axes rotation to top-level nodes.
   * - manual orientation: rotate all top-level objects,
   * - baking: move the rotation into object data, by rotating the data and applying the inverse
   *   rotation to the object. Children of such objects then need the rotation applied to their
   *   transform, since their parent space got rotated. Bones were already rotated while creating
   *   them.
   * Object animation gets the same treatment when importing it. */
  float4x4 scene_rotation;
  matrix_to_m44(this->mapping.scene_matrix, scene_rotation.ptr());
  float4x4 rotation;
  matrix_to_m44(this->mapping.bake_axes_matrix, rotation.ptr());
  const float4x4 rotation_inv = math::transpose(rotation);

  Set<Mesh *> meshes;
  for (Object *obj : this->mapping.imported_objects) {
    const bool rotates_scene = this->mapping.rotate_scene && obj->parent == nullptr;
    const bool rotates_data = this->mapping.bake_axes && bake_axes_rotates_object_data(*obj);
    const bool rotates_parent = this->mapping.bake_axes && bake_axes_rotates_parent_space(*obj);
    if (rotates_data && obj->type == OB_MESH && obj->data != nullptr) {
      meshes.add(id_cast<Mesh *>(obj->data));
    }
    if (!rotates_scene && !rotates_data && !rotates_parent) {
      continue;
    }
    float4x4 local;
    BKE_object_to_mat4(obj, local.ptr());
    if (rotates_scene) {
      local = scene_rotation * local;
    }
    if (rotates_parent) {
      local = rotation * local;
      const float4x4 parent_inverse = rotation * float4x4(obj->parentinv) * rotation_inv;
      copy_m4_m4(obj->parentinv, parent_inverse.ptr());
    }
    if (rotates_data) {
      local = local * rotation_inv;
    }
    BKE_object_apply_mat4(obj, local.ptr(), true, false);
    BKE_object_to_mat4(obj, obj->runtime->object_to_world.ptr());
  }
  for (Mesh *mesh : meshes) {
    bke::mesh_transform(*mesh, rotation, true);
  }
}

void FbxImportContext::import_globals(Scene *scene) const
{
  /* Set scene frame-rate to that of FBX file. */
  double fps = this->fbx.settings.frames_per_second;
  scene->r.frs_sec = roundf(fps);
  scene->r.frs_sec_base = scene->r.frs_sec / fps;
}

void FbxImportContext::import_meshes()
{
  io::fbx::import_meshes(*this->bmain, this->fbx, this->mapping, this->params);
}

static bool should_import_camera(const ufbx_scene &fbx, const ufbx_camera *camera)
{
  BLI_assert(camera->instances.count > 0);
  const ufbx_node *node = camera->instances[0];
  /* Files produced by MotionBuilder have several cameras at the root,
   * which just map to "viewports" and should not get imported. */
  if (node->node_depth == 1 && node->children.count == 0 &&
      STREQ("MotionBuilder", fbx.metadata.original_application.name.data))
  {
    if (STREQ(node->name.data, camera->name.data)) {
      if (STREQ("Producer Perspective", node->name.data) ||
          STREQ("Producer Front", node->name.data) || STREQ("Producer Back", node->name.data) ||
          STREQ("Producer Right", node->name.data) || STREQ("Producer Left", node->name.data) ||
          STREQ("Producer Top", node->name.data) || STREQ("Producer Bottom", node->name.data))
      {
        return false;
      }
    }
  }
  return true;
}

void FbxImportContext::import_cameras()
{
  for (const ufbx_camera *fcam : this->fbx.cameras) {
    if (fcam->instances.count == 0) {
      continue; /* Ignore if not used by any objects. */
    }
    if (!should_import_camera(this->fbx, fcam)) {
      continue;
    }
    const ufbx_node *node = fcam->instances[0];

    Camera *bcam = BKE_camera_add(this->bmain, get_fbx_name(fcam->name, "Camera"));
    if (this->params.use_custom_props) {
      read_custom_properties(fcam->props, bcam->id, this->params.props_enum_as_string);
    }

    bcam->type = fcam->projection_mode == UFBX_PROJECTION_MODE_ORTHOGRAPHIC ? CAM_ORTHO :
                                                                              CAM_PERSP;
    bcam->dof.focus_distance = ufbx_find_real(&fcam->props, "FocusDistance", 10.0f) *
                               this->fbx.metadata.geometry_scale * this->fbx.metadata.root_scale;
    if (ufbx_find_bool(&fcam->props, "UseDepthOfField", false)) {
      bcam->dof.flag |= CAM_DOF_ENABLED;
    }
    bcam->lens = fcam->focal_length_mm;
    constexpr double m_to_in = 0.0393700787;
    bcam->sensor_x = fcam->film_size_inch.x / m_to_in;
    bcam->sensor_y = fcam->film_size_inch.y / m_to_in;

    /* Note: do not use `fcam->orthographic_extent` to match Python importer behavior, which was
     * not taking ortho units into account. */
    bcam->ortho_scale = ufbx_find_real(&fcam->props, "OrthoZoom", 1.0);

    bcam->shiftx = ufbx_find_real(&fcam->props, "FilmOffsetX", 0.0) / (m_to_in * bcam->sensor_x);
    bcam->shifty = ufbx_find_real(&fcam->props, "FilmOffsetY", 0.0) / (m_to_in * bcam->sensor_x);
    bcam->clip_start = fcam->near_plane * this->fbx.metadata.root_scale;
    bcam->clip_end = fcam->far_plane * this->fbx.metadata.root_scale;

    Object *obj = BKE_object_add_only_object(this->bmain, OB_CAMERA, get_fbx_name(node->name));
    obj->data = id_cast<ID *>(bcam);
    if (!node->visible) {
      obj->visibility_flag |= OB_HIDE_VIEWPORT;
    }
    if (this->params.use_custom_props) {
      read_custom_properties(node->props, obj->id, this->params.props_enum_as_string);
    }
    node_matrix_to_obj(node, obj, this->mapping);
    this->mapping.el_to_object.add(&node->element, obj);
    this->mapping.imported_objects.add(obj);
  }
}

void FbxImportContext::import_lights()
{
  for (const ufbx_light *flight : this->fbx.lights) {
    if (flight->instances.count == 0) {
      continue; /* Ignore if not used by any objects. */
    }
    const ufbx_node *node = flight->instances[0];

    Light *lamp = BKE_light_add(this->bmain, get_fbx_name(flight->name, "Light"));
    if (this->params.use_custom_props) {
      read_custom_properties(flight->props, lamp->id, this->params.props_enum_as_string);
    }
    switch (flight->type) {
      case UFBX_LIGHT_POINT:
        lamp->type = LA_LOCAL;
        break;
      case UFBX_LIGHT_DIRECTIONAL:
        lamp->type = LA_SUN;
        break;
      case UFBX_LIGHT_SPOT:
        lamp->type = LA_SPOT;
        lamp->spotsize = DEG2RAD(flight->outer_angle);
        lamp->spotblend = 1.0f - flight->inner_angle / flight->outer_angle;
        break;
      default:
        break;
    }

    lamp->r = flight->color.x;
    lamp->g = flight->color.y;
    lamp->b = flight->color.z;
    lamp->energy = flight->intensity;
    lamp->exposure = ufbx_find_real(&flight->props, "Exposure", 0.0);
    lamp->mode = flight->cast_shadows ? (lamp->mode | LA_SHADOW) : (lamp->mode & ~LA_SHADOW);

    Object *obj = BKE_object_add_only_object(this->bmain, OB_LAMP, get_fbx_name(node->name));
    obj->data = id_cast<ID *>(lamp);
    if (!node->visible) {
      obj->visibility_flag |= OB_HIDE_VIEWPORT;
    }

    if (this->params.use_custom_props) {
      read_custom_properties(node->props, obj->id, this->params.props_enum_as_string);
    }
    node_matrix_to_obj(node, obj, this->mapping);
    this->mapping.el_to_object.add(&node->element, obj);
    this->mapping.imported_objects.add(obj);
  }
}

void FbxImportContext::import_armatures()
{
  io::fbx::import_armatures(*this->bmain, this->fbx, this->mapping, this->params);
}

void FbxImportContext::import_empties()
{
  /* Create empties for fbx nodes. */
  for (const ufbx_node *node : this->fbx.nodes) {
    /* Ignore root, bones and nodes for which we have created objects already. */
    if (node->is_root || this->mapping.node_is_blender_bone.contains(node) ||
        this->mapping.el_to_object.contains(&node->element))
    {
      continue;
    }
    /* Ignore nodes at root for cameras (normally already imported, except for ignored cameras)
     * and camera switchers. */
    if (ELEM(node->attrib_type, UFBX_ELEMENT_CAMERA, UFBX_ELEMENT_CAMERA_SWITCHER) &&
        node->node_depth == 1 && node->children.count == 0)
    {
      continue;
    }
    Object *obj = BKE_object_add_only_object(this->bmain, OB_EMPTY, get_fbx_name(node->name));
    obj->data = nullptr;
    if (!node->visible) {
      obj->visibility_flag |= OB_HIDE_VIEWPORT;
    }
    if (this->params.use_custom_props) {
      read_custom_properties(node->props, obj->id, this->params.props_enum_as_string);
    }
    node_matrix_to_obj(node, obj, this->mapping);
    this->mapping.el_to_object.add(&node->element, obj);
    this->mapping.imported_objects.add(obj);
  }
}

void FbxImportContext::import_animation(double fps)
{
  if (this->params.use_anim) {
    io::fbx::import_animations(
        *this->bmain, this->fbx, this->mapping, fps, this->params.anim_offset);
  }
}

void FbxImportContext::setup_hierarchy()
{
  for (const auto &item : this->mapping.el_to_object.items()) {
    if (item.value->parent != nullptr) {
      continue; /* Parent is already set up (e.g. armature). */
    }
    const ufbx_node *node = ufbx_as_node(item.key);
    if (node == nullptr) {
      continue;
    }
    if (node->parent) {
      Object *obj_par = this->mapping.el_to_object.lookup_default(&node->parent->element, nullptr);
      if (!ELEM(obj_par, nullptr, item.value)) {
        item.value->parent = obj_par;
      }
    }
  }
}

static void fbx_task_run_fn(void * /* user */,
                            ufbx_thread_pool_context ctx,
                            uint32_t /* group */,
                            uint32_t start_index,
                            uint32_t count)
{
  threading::parallel_for_each(IndexRange(start_index, count), [&](const int64_t index) {
    ufbx_thread_pool_run_task(ctx, index);
  });
}

static void fbx_task_wait_fn(void * /* user */,
                             ufbx_thread_pool_context /* ctx */,
                             uint32_t /* group */,
                             uint32_t /* max_index */)
{
  /* Empty implementation; #fbx_task_run_fn already waits for the tasks.
   * This means that only one fbx "task group" is effectively scheduled at once. */
}

void importer_main(Main *bmain, Scene *scene, ViewLayer *view_layer, const FBXImportParams &params)
{
  FILE *file = BLI_fopen(params.filepath, "rb");
  if (!file) {
    CLOG_ERROR(&LOG, "Failed to open FBX file '%s'", params.filepath);
    BKE_reportf(params.reports, RPT_ERROR, "FBX Import: Cannot open file '%s'", params.filepath);
    return;
  }

  ufbx_load_opts opts = {};
  opts.filename.data = params.filepath;
  opts.filename.length = strlen(params.filepath);
  opts.evaluate_skinning = false;
  opts.evaluate_caches = false;
  opts.load_external_files = false;
  opts.clean_skin_weights = true;
  opts.use_blender_pbr_material = true;
  if (params.use_custom_normals) {
    /* Preserve invalid normal indices so the importer can discard the affected layer. */
    opts.index_error_handling = UFBX_INDEX_ERROR_HANDLING_NO_INDEX;
  }

  opts.geometry_transform_handling = UFBX_GEOMETRY_TRANSFORM_HANDLING_MODIFY_GEOMETRY;
  opts.pivot_handling = UFBX_PIVOT_HANDLING_ADJUST_TO_ROTATION_PIVOT;

  opts.space_conversion = params.bake_space_transform ? UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY :
                                                        UFBX_SPACE_CONVERSION_ADJUST_TRANSFORMS;
  opts.target_axes.right = UFBX_COORDINATE_AXIS_POSITIVE_X;
  opts.target_axes.up = UFBX_COORDINATE_AXIS_POSITIVE_Z;
  opts.target_axes.front = UFBX_COORDINATE_AXIS_NEGATIVE_Y;
  const float scene_unit_meters = scene->unit.system == USER_UNIT_NONE ? 1.0f :
                                                                         scene->unit.scale_length;
  opts.target_unit_meters = scene_unit_meters / params.global_scale;

  opts.target_camera_axes.right = UFBX_COORDINATE_AXIS_POSITIVE_X;
  opts.target_camera_axes.up = UFBX_COORDINATE_AXIS_POSITIVE_Y;
  opts.target_camera_axes.front = UFBX_COORDINATE_AXIS_POSITIVE_Z;
  opts.target_light_axes.right = UFBX_COORDINATE_AXIS_POSITIVE_X;
  opts.target_light_axes.up = UFBX_COORDINATE_AXIS_POSITIVE_Y;
  opts.target_light_axes.front = UFBX_COORDINATE_AXIS_POSITIVE_Z;

  /* Setup ufbx threading to go through our own task system. */
  opts.thread_opts.pool.run_fn = fbx_task_run_fn;
  opts.thread_opts.pool.wait_fn = fbx_task_wait_fn;

  ufbx_error fbx_error;
  ufbx_scene *fbx = ufbx_load_stdio(file, &opts, &fbx_error);
  fclose(file);

  if (!fbx) {
    CLOG_ERROR(&LOG,
               "Failed to import FBX file '%s': '%s'\n",
               params.filepath,
               fbx_error.description.data);
    BKE_reportf(params.reports,
                RPT_ERROR,
                "FBX Import: Cannot import file '%s': '%s'",
                params.filepath,
                fbx_error.description.data);
    return;
  }

  if (view_layer) {
    LayerCollection *lc = BKE_layer_collection_get_active_editable(view_layer);
    if (!ID_IS_EDITABLE(lc->collection)) {
      BKE_report(
          params.reports,
          RPT_WARNING,
          "Could not find an editable collection in current scene, imported data will not be "
          "instantiated");
    }
  }

  //@TODO: do we need to sort objects by name? (faster to create within blender)

  FbxImportContext ctx(bmain, fbx, params);

  const double fps = fbx->settings.frames_per_second;
  if (scene) {
    ctx.import_globals(scene);
  }

  import_materials(*bmain, ctx.fbx, ctx.mapping, params, ctx.base_dir);
  ctx.import_armatures();
  ctx.import_meshes();
  ctx.import_cameras();
  ctx.import_lights();
  ctx.import_empties();
  ctx.setup_hierarchy();
  setup_skinned_mesh_parenting(ctx.mapping);
  ctx.adjust_axis_conversion();
  ctx.import_animation(fps);

  ufbx_free_scene(fbx);

  if (scene && view_layer) {
    /* Add objects to collection. */
    LayerCollection *lc = BKE_layer_collection_get_active_editable(view_layer);
    for (Object *obj : ctx.mapping.imported_objects) {
      BKE_collection_object_add(bmain, lc->collection, obj);
    }

    /* Select objects, sync layers etc. */
    BKE_view_layer_base_deselect_all(*bmain, scene, view_layer);
    BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
    bool has_instantiated_object = false;
    bool has_uninstantiated_object = false;
    for (Object *obj : ctx.mapping.imported_objects) {
      Base *base = BKE_view_layer_base_find(view_layer, obj);
      if (!base) {
        /* Object not instantiated in current viewlayer. */
        has_uninstantiated_object = true;
        continue;
      }
      has_instantiated_object = true;
      BKE_view_layer_base_select_and_set_active(view_layer, base);

      int flags = ID_RECALC_TRANSFORM | ID_RECALC_GEOMETRY | ID_RECALC_ANIMATION |
                  ID_RECALC_BASE_FLAGS;
      DEG_id_tag_update_ex(bmain, &obj->id, flags);
    }

    if (has_instantiated_object && has_uninstantiated_object) {
      CLOG_ERROR(&LOG, "Some imported objects were not instantiated, while others were");
    }

    DEG_id_tag_update(&lc->collection->id, ID_RECALC_SYNC_TO_EVAL);

    DEG_id_tag_update(&scene->id, ID_RECALC_BASE_FLAGS);
  }

  DEG_relations_tag_update(bmain);
}

}  // namespace io::fbx
}  // namespace blender
