/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>
#include <cstring>
#include <ctime>

#include "BLI_kdopbvh.hh"
#include "BLI_math_geom_c.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "DNA_constraint_types.h"
#include "DNA_modifier_types.h"

#include "ED_outliner.hh"

#include "rna_internal.hh" /* own include */

namespace blender {

#define MESH_DM_INFO_STR_MAX 16384

static const EnumPropertyItem space_items[] = {
    {CONSTRAINT_SPACE_WORLD, "WORLD", 0, "World Space", "The most global space in Blender"},
    {CONSTRAINT_SPACE_POSE,
     "POSE",
     0,
     "Pose Space",
     "The pose space of a bone (its armature's object space)"},
    {CONSTRAINT_SPACE_PARLOCAL,
     "LOCAL_WITH_PARENT",
     0,
     "Local With Parent",
     "The rest pose local space of a bone (this matrix includes parent transforms)"},
    {CONSTRAINT_SPACE_LOCAL, "LOCAL", 0, "Local Space", "The local space of an object/bone"},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "BLI_listbase.hh"
#  include "BLI_math_matrix_c.hh"
#  include "BLI_string.hh"

#  include "BKE_bvhutils.hh"
#  include "BKE_camera.h"
#  include "BKE_constraint.h"
#  include "BKE_context.hh"
#  include "BKE_crazyspace.hh"
#  include "BKE_customdata.hh"
#  include "BKE_global.hh"
#  include "BKE_key.hh"
#  include "BKE_layer.hh"
#  include "BKE_main.hh"
#  include "BKE_mball.hh"
#  include "BKE_mesh.hh"
#  include "BKE_mesh_runtime.hh"
#  include "BKE_modifier.hh"
#  include "BKE_object.hh"
#  include "BKE_object_types.hh"
#  include "BKE_report.hh"
#  include "BKE_vfont.hh"

#  include "ED_object.hh"
#  include "ED_screen.hh"

#  include "DNA_curve_types.h"
#  include "DNA_key_types.h"
#  include "DNA_mesh_types.h"
#  include "DNA_scene_types.h"
#  include "DNA_view3d_types.h"

#  include "DEG_depsgraph_query.hh"

#  include "MEM_guardedalloc.h"

#  include "WM_api.hh"

namespace blender {

static Base *find_view_layer_base_with_synced_ensure(
    Object *ob, bContext *C, PointerRNA *view_layer_ptr, Scene **r_scene, ViewLayer **r_view_layer)
{
  const Main *bmain = CTX_data_main(C);

  Scene *scene;
  ViewLayer *view_layer;
  if (*view_layer_ptr) {
    scene = id_cast<Scene *>(view_layer_ptr->owner_id);
    view_layer = static_cast<ViewLayer *>(view_layer_ptr->data);
  }
  else {
    scene = CTX_data_scene(C);
    view_layer = CTX_data_view_layer(C);
  }
  if (r_scene != nullptr) {
    *r_scene = scene;
  }
  if (r_view_layer != nullptr) {
    *r_view_layer = view_layer;
  }

  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  return BKE_view_layer_base_find(view_layer, ob);
}

static void rna_Object_select_set(
    Object *ob, bContext *C, ReportList *reports, bool select, PointerRNA *view_layer_ptr)
{
  Scene *scene;
  ViewLayer *view_layer;
  Base *base = find_view_layer_base_with_synced_ensure(ob, C, view_layer_ptr, &scene, &view_layer);

  if (!base) {
    if (select) {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "Object '%s' cannot be selected because it is not in View Layer '%s'!",
                  ob->id.name + 2,
                  view_layer->name);
    }
    return;
  }

  ed::object::base_select(base, select ? ed::object::BA_SELECT : ed::object::BA_DESELECT);

  DEG_id_tag_update(&scene->id, ID_RECALC_SELECT);
  WM_main_add_notifier(NC_SCENE | ND_OB_SELECT, scene);
  ED_outliner_select_sync_from_object_tag(C);
}

static bool rna_Object_select_get(Object *ob, bContext *C, PointerRNA *view_layer_ptr)
{
  Base *base = find_view_layer_base_with_synced_ensure(ob, C, view_layer_ptr, nullptr, nullptr);
  if (!base) {
    return false;
  }

  return ((base->flag & BASE_SELECTED) != 0);
}

static void rna_Object_hide_set(
    Object *ob, bContext *C, ReportList *reports, bool hide, PointerRNA *view_layer_ptr)
{
  Scene *scene;
  ViewLayer *view_layer;
  Base *base = find_view_layer_base_with_synced_ensure(ob, C, view_layer_ptr, &scene, &view_layer);
  if (!base) {
    if (hide) {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "Object '%s' cannot be hidden because it is not in View Layer '%s'!",
                  ob->id.name + 2,
                  view_layer->name);
    }
    return;
  }

  if (hide) {
    base->flag |= BASE_HIDDEN;
  }
  else {
    base->flag &= ~BASE_HIDDEN;
  }

  BKE_view_layer_need_resync_tag(view_layer);
  DEG_id_tag_update(&scene->id, ID_RECALC_BASE_FLAGS);
  WM_event_add_notifier(C, NC_SCENE | ND_OB_SELECT, scene);
}

static bool rna_Object_hide_get(Object *ob, bContext *C, PointerRNA *view_layer_ptr)
{
  Base *base = find_view_layer_base_with_synced_ensure(ob, C, view_layer_ptr, nullptr, nullptr);
  if (!base) {
    return false;
  }

  return ((base->flag & BASE_HIDDEN) != 0);
}

static bool rna_Object_visible_get(Object *ob,
                                   bContext *C,
                                   PointerRNA *view_layer_ptr,
                                   View3D *v3d)
{
  Base *base = find_view_layer_base_with_synced_ensure(ob, C, view_layer_ptr, nullptr, nullptr);
  if (v3d == nullptr) {
    v3d = CTX_wm_view3d(C);
  }

  if (!base) {
    return false;
  }

  return BASE_VISIBLE(v3d, base);
}

static bool rna_Object_holdout_get(Object *ob, bContext *C, PointerRNA *view_layer_ptr)
{
  Base *base = find_view_layer_base_with_synced_ensure(ob, C, view_layer_ptr, nullptr, nullptr);
  if (!base) {
    return false;
  }

  return ((base->flag & BASE_HOLDOUT) != 0) || ((ob->visibility_flag & OB_HOLDOUT) != 0);
}

static bool rna_Object_indirect_only_get(Object *ob, bContext *C, PointerRNA *view_layer_ptr)
{
  Base *base = find_view_layer_base_with_synced_ensure(ob, C, view_layer_ptr, nullptr, nullptr);
  if (!base) {
    return false;
  }

  return ((base->flag & BASE_INDIRECT_ONLY) != 0);
}

static Base *rna_Object_local_view_property_helper(bScreen *screen,
                                                   View3D *v3d,
                                                   ViewLayer *view_layer,
                                                   Object *ob,
                                                   ReportList *reports,
                                                   Scene **r_scene)
{
  wmWindow *win = nullptr;
  if (v3d->localvd == nullptr) {
    BKE_report(reports, RPT_ERROR, "Viewport not in local view");
    return nullptr;
  }
  const Main *bmain = screen->id.owner_bmain();
  if (!bmain) {
    BKE_report(reports, RPT_ERROR, "Can not call this function on non-original data");
    return nullptr;
  }

  if (view_layer == nullptr) {
    win = ED_screen_window_find(screen, bmain->wm.first());
    view_layer = WM_window_get_active_view_layer(win);
  }

  BKE_view_layer_synced_ensure(
      *bmain, win ? WM_window_get_active_scene(win) : nullptr, view_layer);
  Base *base = BKE_view_layer_base_find(view_layer, ob);
  if (base == nullptr) {
    BKE_reportf(
        reports, RPT_WARNING, "Object %s not in view layer %s", ob->id.name + 2, view_layer->name);
  }
  if (r_scene != nullptr && win != nullptr) {
    *r_scene = win->scene;
  }
  return base;
}

static bool rna_Object_local_view_get(Object *ob, ReportList *reports, View3D *v3d)
{
  if (v3d->localvd == nullptr) {
    BKE_report(reports, RPT_ERROR, "Viewport not in local view");
    return false;
  }

  return ((ob->base_local_view_bits & v3d->local_view_uid) != 0);
}

static void rna_Object_local_view_set(Object *ob,
                                      ReportList *reports,
                                      PointerRNA *v3d_ptr,
                                      bool state)
{
  bScreen *screen = id_cast<bScreen *>(v3d_ptr->owner_id);
  View3D *v3d = static_cast<View3D *>(v3d_ptr->data);
  Scene *scene;
  Base *base = rna_Object_local_view_property_helper(screen, v3d, nullptr, ob, reports, &scene);
  if (base == nullptr) {
    return; /* Error reported. */
  }
  const short local_view_bits_prev = base->local_view_bits;
  SET_FLAG_FROM_TEST(base->local_view_bits, state, v3d->local_view_uid);
  if (local_view_bits_prev != base->local_view_bits) {
    DEG_id_tag_update(&scene->id, ID_RECALC_BASE_FLAGS);
    ScrArea *area = ED_screen_area_find_with_spacedata(
        screen, reinterpret_cast<SpaceLink *>(v3d), true);
    if (area) {
      ED_area_tag_redraw(area);
    }
  }
}

static bool rna_Object_visible_in_viewport_get(Object *ob, View3D *v3d)
{
  return BKE_object_is_visible_in_viewport(v3d, ob);
}

/* Convert a given matrix from a space to another (using the object and/or a bone as
 * reference). */
static void rna_Object_mat_convert_space(Object *ob,
                                         ReportList *reports,
                                         bPoseChannel *pchan,
                                         const float mat[16],
                                         float mat_ret[16],
                                         int from,
                                         int to)
{
  copy_m4_m4(reinterpret_cast<float (*)[4]>(mat_ret),
             reinterpret_cast<float (*)[4]>(const_cast<float *>(mat)));

  BLI_assert(!ELEM(from, CONSTRAINT_SPACE_OWNLOCAL));
  BLI_assert(!ELEM(to, CONSTRAINT_SPACE_OWNLOCAL));

  /* Error in case of invalid from/to values when pchan is nullptr */
  if (pchan == nullptr) {
    if (ELEM(from, CONSTRAINT_SPACE_POSE, CONSTRAINT_SPACE_PARLOCAL)) {
      const char *identifier = nullptr;
      RNA_enum_identifier(space_items, from, &identifier);
      BKE_reportf(reports,
                  RPT_ERROR,
                  "'from_space' '%s' is invalid when no pose bone is given!",
                  identifier);
      return;
    }
    if (ELEM(to, CONSTRAINT_SPACE_POSE, CONSTRAINT_SPACE_PARLOCAL)) {
      const char *identifier = nullptr;
      RNA_enum_identifier(space_items, to, &identifier);
      BKE_reportf(reports,
                  RPT_ERROR,
                  "'to_space' '%s' is invalid when no pose bone is given!",
                  identifier);
      return;
    }
  }
  /* These checks are extra security, they should never occur. */
  if (from == CONSTRAINT_SPACE_CUSTOM) {
    const char *identifier = nullptr;
    RNA_enum_identifier(space_items, from, &identifier);
    BKE_reportf(reports,
                RPT_ERROR,
                "'from_space' '%s' is invalid when no custom space is given!",
                identifier);
    return;
  }
  if (to == CONSTRAINT_SPACE_CUSTOM) {
    const char *identifier = nullptr;
    RNA_enum_identifier(space_items, to, &identifier);
    BKE_reportf(reports,
                RPT_ERROR,
                "'to_space' '%s' is invalid when no custom space is given!",
                identifier);
    return;
  }

  BKE_constraint_mat_convertspace(
      ob, pchan, nullptr, reinterpret_cast<float (*)[4]>(mat_ret), from, to, false);
}

static void rna_Object_calc_matrix_camera(Object *ob,
                                          Depsgraph *depsgraph,
                                          float mat_ret[16],
                                          int width,
                                          int height,
                                          float scalex,
                                          float scaley)
{
  const Object *ob_eval = DEG_get_evaluated(depsgraph, ob);
  CameraParams params;

  /* setup parameters */
  BKE_camera_params_init(&params);
  BKE_camera_params_from_object(&params, ob_eval);

  /* Compute matrix, view-plane, etc. */
  BKE_camera_params_compute_viewplane(&params, width, height, scalex, scaley);
  BKE_camera_params_compute_matrix(&params);

  copy_m4_m4(reinterpret_cast<float (*)[4]>(mat_ret), params.winmat);
}

static void rna_Object_camera_fit_coords(Object *ob,
                                         Depsgraph *depsgraph,
                                         const float *cos,
                                         int cos_num,
                                         float co_ret[3],
                                         float *scale_ret)
{
  BKE_camera_view_frame_fit_to_coords(
      depsgraph, reinterpret_cast<const float (*)[3]>(cos), cos_num / 3, ob, co_ret, scale_ret);
}

static void rna_Object_crazyspace_eval(Object *object,
                                       ReportList *reports,
                                       Depsgraph *depsgraph,
                                       Scene *scene)
{
  BKE_crazyspace_api_eval(depsgraph, scene, object, reports);
}

static void rna_Object_crazyspace_displacement_to_deformed(Object *object,
                                                           ReportList *reports,
                                                           const int vertex_index,
                                                           const float displacement[3],
                                                           float r_displacement_deformed[3])
{
  BKE_crazyspace_api_displacement_to_deformed(
      object, reports, vertex_index, displacement, r_displacement_deformed);
}

static void rna_Object_crazyspace_displacement_to_original(Object *object,
                                                           ReportList *reports,
                                                           const int vertex_index,
                                                           const float displacement_deformed[3],
                                                           float r_displacement[3])
{
  BKE_crazyspace_api_displacement_to_original(
      object, reports, vertex_index, displacement_deformed, r_displacement);
}

static void rna_Object_crazyspace_eval_clear(Object *object)
{
  BKE_crazyspace_api_eval_clear(object);
}

/* copied from Mesh_getFromObject and adapted to RNA interface */
static Mesh *rna_Object_to_mesh(Object *object,
                                ReportList *reports,
                                bool preserve_all_data_layers,
                                Depsgraph *depsgraph)
{
  /* TODO(sergey): Make it more re-usable function, de-duplicate with
   * rna_Main_meshes_new_from_object. */
  switch (object->type) {
    case OB_FONT:
    case OB_CURVES_LEGACY:
    case OB_SURF:
    case OB_MBALL:
    case OB_MESH:
      break;
    default:
      BKE_report(reports, RPT_ERROR, "Object does not have geometry data");
      return nullptr;
  }

  return BKE_object_to_mesh(depsgraph, object, preserve_all_data_layers);
}

static void rna_Object_to_mesh_clear(Object *object)
{
  BKE_object_to_mesh_clear(object);
}

static Curve *rna_Object_to_curve(Object *object,
                                  ReportList *reports,
                                  Depsgraph *depsgraph,
                                  bool apply_modifiers)
{
  if (!ELEM(object->type, OB_FONT, OB_CURVES_LEGACY)) {
    BKE_report(reports, RPT_ERROR, "Object is not a curve or a text");
    return nullptr;
  }

  if (depsgraph == nullptr) {
    BKE_report(reports, RPT_ERROR, "Invalid depsgraph");
    return nullptr;
  }

  return BKE_object_to_curve(object, depsgraph, apply_modifiers);
}

static void rna_Object_to_curve_clear(Object *object)
{
  BKE_object_to_curve_clear(object);
}

static PointerRNA rna_Object_shape_key_add(
    Object *ob, bContext *C, ReportList *reports, const char *name, bool from_mix)
{
  Main *bmain = CTX_data_main(C);
  KeyBlock *kb = nullptr;

  if ((kb = BKE_object_shapekey_insert(bmain, ob, name, from_mix))) {
    /* Set the initial blend value. */
    kb->curval = 1.0f;
    CLAMP(kb->curval, kb->slidermin, kb->slidermax);

    PointerRNA keyptr = RNA_pointer_create_discrete(
        id_cast<ID *>(BKE_key_from_object(ob)), RNA_ShapeKey, kb);
    WM_event_add_notifier(C, NC_OBJECT | ND_DRAW, ob);

    DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
    DEG_relations_tag_update(bmain);

    return keyptr;
  }
  else {
    BKE_reportf(reports, RPT_ERROR, "Object '%s' does not support shapes", ob->id.name + 2);
    return {};
  }
}

static void rna_Object_shape_key_remove(Object *ob,
                                        Main *bmain,
                                        ReportList *reports,
                                        PointerRNA *kb_ptr)
{
  KeyBlock *kb = static_cast<KeyBlock *>(kb_ptr->data);
  Key *key = BKE_key_from_object(ob);

  if ((key == nullptr) || BLI_findindex(&key->block, kb) == -1) {
    BKE_report(reports, RPT_ERROR, "ShapeKey not found");
    return;
  }

  if (!BKE_object_shapekey_remove(bmain, ob, kb)) {
    BKE_report(reports, RPT_ERROR, "Could not remove ShapeKey");
    return;
  }

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, ob);

  kb_ptr->invalidate();
}

static void rna_Object_shape_key_clear(Object *ob, Main *bmain)
{
  BKE_object_shapekey_free(bmain, ob);

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, ob);
}

static CollectionVector rna_Object_shape_keys_selected(Object *ob)
{
  Key *key = BKE_key_from_object(ob);
  if (key == nullptr) {
    return CollectionVector();
  }

  CollectionVector selected_keys;
  for (KeyBlock &kb : key->block) {
    if (kb.flag & KEYBLOCK_SEL) {
      selected_keys.items.append(RNA_pointer_create_discrete(&key->id, RNA_ShapeKey, &kb));
    }
  }
  return selected_keys;
}

#  if 0
static void rna_Mesh_assign_verts_to_group(
    Object *ob, bDeformGroup *group, int *indices, int totindex, float weight, int assignmode)
{
  if (ob->type != OB_MESH) {
    BKE_report(reports, RPT_ERROR, "Object should be of mesh type");
    return;
  }

  Mesh *mesh = (Mesh *)ob->data;
  int group_index = BLI_findlink(&ob->defbase, group);
  if (group_index == -1) {
    BKE_report(reports, RPT_ERROR, "No vertex groups assigned to mesh");
    return;
  }

  if (assignmode != WEIGHT_REPLACE && assignmode != WEIGHT_ADD && assignmode != WEIGHT_SUBTRACT) {
    BKE_report(reports, RPT_ERROR, "Bad assignment mode");
    return;
  }

  /* makes a set of dVerts corresponding to the mVerts */
  if (!mesh->dvert) {
    create_dverts(&mesh->id);
  }

  /* Loop list adding verts to group. */
  for (i = 0; i < totindex; i++) {
    if (i < 0 || i >= mesh->verts_num) {
      BKE_report(reports, RPT_ERROR, "Bad vertex index in list");
      return;
    }

    add_vert_defnr(ob, group_index, i, weight, assignmode);
  }
}
#  endif

/* don't call inside a loop */
static int mesh_corner_tri_to_face_index(Mesh *mesh_eval, const int tri_index)
{
  const Span<int> tri_faces = mesh_eval->corner_tri_faces();
  const int face_i = tri_faces[tri_index];
  const int *index_face_to_orig = static_cast<const int *>(
      CustomData_get_layer(&mesh_eval->face_data, CD_ORIGINDEX));
  return index_face_to_orig ? index_face_to_orig[face_i] : face_i;
}

/* TODO(sergey): Make the Python API more clear that evaluation might happen, or require
 * passing fully evaluated depsgraph. */
static Object *eval_object_ensure(Object *ob,
                                  bContext *C,
                                  ReportList *reports,
                                  PointerRNA *rnaptr_depsgraph)
{
  if (ob->runtime->data_eval == nullptr) {
    Object *ob_orig = ob;
    Depsgraph *depsgraph = rnaptr_depsgraph != nullptr ?
                               static_cast<Depsgraph *>(rnaptr_depsgraph->data) :
                               nullptr;
    if (depsgraph == nullptr) {
      depsgraph = CTX_data_ensure_evaluated_depsgraph(C);
    }
    if (depsgraph != nullptr) {
      ob = DEG_get_evaluated(depsgraph, ob);
    }
    if (ob == nullptr || BKE_object_get_evaluated_mesh(ob) == nullptr) {
      BKE_reportf(
          reports, RPT_ERROR, "Object '%s' has no evaluated mesh data", ob_orig->id.name + 2);
      return nullptr;
    }
  }
  return ob;
}

static void rna_Object_ray_cast(Object *ob,
                                bContext *C,
                                ReportList *reports,
                                const float origin[3],
                                const float direction[3],
                                float distance,
                                PointerRNA *rnaptr_depsgraph,
                                bool *r_success,
                                float r_location[3],
                                float r_normal[3],
                                int *r_index)
{
  bool success = false;

  /* TODO(sergey): This isn't very reliable check. It is possible to have non-nullptr pointer
   * but which is out of date, and possibly dangling one. */
  if ((ob = eval_object_ensure(ob, C, reports, rnaptr_depsgraph)) == nullptr) {
    return;
  }

  Mesh *mesh_eval = BKE_object_get_evaluated_mesh(ob);

  /* Test bounding box first (efficiency) */
  const std::optional<Bounds<float3>> bounds = mesh_eval->bounds_min_max();
  if (!bounds) {
    return;
  }
  float distmin;

  /* Needed for valid distance check from #isect_ray_aabb_v3_simple() call. */
  float direction_unit[3];
  normalize_v3_v3(direction_unit, direction);

  /* A mesh without faces has nothing to hit. */
  if (mesh_eval->faces_num > 0 &&
      isect_ray_aabb_v3_simple(
          origin, direction_unit, bounds->min, bounds->max, &distmin, nullptr) &&
      distmin <= distance)
  {
    const bke::bvh::Tree &bvh_tree = mesh_eval->bvh_tris();
    const bke::bvh::Ray ray(origin, direction_unit, distance);
    if (const std::optional<bke::bvh::RayHit> hit = bvh_tree.ray_intersect(ray)) {
      if (hit->distance <= distance) {
        *r_success = success = true;

        copy_v3_v3(r_location, hit->position(ray));
        copy_v3_v3(r_normal, math::normalize(hit->normal));
        *r_index = mesh_corner_tri_to_face_index(mesh_eval, hit->index);
      }
    }
  }
  if (success == false) {
    *r_success = false;

    zero_v3(r_location);
    zero_v3(r_normal);
    *r_index = -1;
  }
}

static void rna_Object_closest_point_on_mesh(Object *ob,
                                             bContext *C,
                                             ReportList *reports,
                                             const float origin[3],
                                             float distance,
                                             PointerRNA *rnaptr_depsgraph,
                                             bool *r_success,
                                             float r_location[3],
                                             float r_normal[3],
                                             int *r_index)
{

  if ((ob = eval_object_ensure(ob, C, reports, rnaptr_depsgraph)) == nullptr) {
    return;
  }

  Mesh *mesh_eval = BKE_object_get_evaluated_mesh(ob);

  if (mesh_eval->faces_num != 0) {
    const bke::bvh::Tree &bvh_tree = mesh_eval->bvh_tris();
    if (const std::optional<bke::bvh::ClosestPointResult> nearest = bvh_tree.closest_point(
            origin, distance))
    {
      *r_success = true;
      copy_v3_v3(r_location, nearest->position);

      const Span<float3> positions = mesh_eval->vert_positions();
      const Span<int> corner_verts = mesh_eval->corner_verts();
      const Span<int3> corner_tris = mesh_eval->corner_tris();
      const float3 normal = math::normal_tri(
          positions[corner_verts[corner_tris[nearest->index][0]]],
          positions[corner_verts[corner_tris[nearest->index][1]]],
          positions[corner_verts[corner_tris[nearest->index][2]]]);
      copy_v3_v3(r_normal, normal);
      *r_index = mesh_corner_tri_to_face_index(mesh_eval, nearest->index);
      return;
    }
  }
  *r_success = false;

  zero_v3(r_location);
  zero_v3(r_normal);
  *r_index = -1;
}

static bool rna_Object_is_modified(Object *ob, Scene *scene, int settings)
{
  return BKE_object_is_modified(scene, ob) & settings;
}

static bool rna_Object_is_deform_modified(Object *ob, Scene *scene, int settings)
{
  return BKE_object_is_deform_modified(scene, ob) & settings;
}

#  ifndef NDEBUG

#    include "BKE_mesh_runtime.hh"

void rna_Object_me_eval_info(
    Object *ob, bContext *C, int type, PointerRNA *rnaptr_depsgraph, char *result)
{
  const Mesh *mesh_eval = nullptr;
  char *ret = nullptr;

  result[0] = '\0';

  switch (type) {
    case 1:
    case 2:
      if ((ob = eval_object_ensure(ob, C, nullptr, rnaptr_depsgraph)) == nullptr) {
        return;
      }
  }

  switch (type) {
    case 0:
      if (ob->type == OB_MESH) {
        mesh_eval = id_cast<Mesh *>(ob->data);
      }
      break;
    case 1:
      mesh_eval = BKE_object_get_mesh_deform_eval(ob);
      break;
    case 2:
      mesh_eval = BKE_object_get_evaluated_mesh(ob);
      break;
  }

  if (mesh_eval) {
    ret = BKE_mesh_debug_info(mesh_eval);
    if (ret) {
      BLI_strncpy(result, ret, MESH_DM_INFO_STR_MAX);
      MEM_delete(ret);
    }
  }
}
#  else
void rna_Object_me_eval_info(Object * /*ob*/,
                             bContext * /*C*/,
                             int /*type*/,
                             PointerRNA * /*rnaptr_depsgraph*/,
                             char *result)
{
  result[0] = '\0';
}
#  endif /* NDEBUG */

static bool rna_Object_update_from_editmode(Object *ob, Main *bmain)
{
  /* fail gracefully if we aren't in edit-mode. */
  const bool result = ed::object::editmode_load(bmain, ob);
  if (result) {
    /* Loading edit mesh to mesh changes geometry, and scripts might expect it to be properly
     * informed about changes. */
    DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  }
  return result;
}

}  // namespace blender

#else /* RNA_RUNTIME */

namespace blender {

void RNA_api_object(rna::StructBuilder srna)
{
  rna::FunctionBuilder func;

  static const EnumPropertyItem mesh_type_items[] = {
      {eModifierMode_Realtime, "PREVIEW", 0, "Preview", "Apply modifier preview settings"},
      {eModifierMode_Render, "RENDER", 0, "Render", "Apply modifier render settings"},
      {0, nullptr, 0, nullptr, nullptr},
  };

#  ifndef NDEBUG
  static const EnumPropertyItem mesh_dm_info_items[] = {
      {0, "SOURCE", 0, "Source", "Source mesh"},
      {1, "DEFORM", 0, "Deform", "Objects deform mesh"},
      {2, "FINAL", 0, "Final", "Objects final mesh"},
      {0, nullptr, 0, nullptr, nullptr},
  };
#  endif

  /* Special wrapper to access the base selection value */
  func = srna.add_function("select_get", "rna_Object_select_get");
  func.description("Test if the object is selected. The selection state is per view layer.")
      .use_context();
  func.add_pointer("view_layer")
      .struct_type("ViewLayer")
      .label("")
      .description("Use this instead of the active view layer")
      .rna_pointer();
  func.add_bool("result").label("").description("Object selected").function_return();

  func = srna.add_function("select_set", "rna_Object_select_set");
  func.description("Select or deselect the object. The selection state is per view layer.")
      .use_context()
      .use_reports();
  func.add_bool("state").label("").description("Selection state to define").required();
  func.add_pointer("view_layer")
      .struct_type("ViewLayer")
      .label("")
      .description("Use this instead of the active view layer")
      .rna_pointer();

  func = srna.add_function("hide_get", "rna_Object_hide_get");
  func.description(
          "Test if the object is hidden for viewport editing. This hiding state is per view "
          "layer.")
      .use_context();
  func.add_pointer("view_layer")
      .struct_type("ViewLayer")
      .label("")
      .description("Use this instead of the active view layer")
      .rna_pointer();
  func.add_bool("result").label("").description("Object hidden").function_return();

  func = srna.add_function("hide_set", "rna_Object_hide_set");
  func.description("Hide the object for viewport editing. This hiding state is per view layer.")
      .use_context()
      .use_reports();
  func.add_bool("state").label("").description("Hide state to define").required();
  func.add_pointer("view_layer")
      .struct_type("ViewLayer")
      .label("")
      .description("Use this instead of the active view layer")
      .rna_pointer();

  func = srna.add_function("visible_get", "rna_Object_visible_get");
  func.description(
          "Test if the object is visible in the 3D viewport, taking into "
          "account all visibility settings")
      .use_context();
  func.add_pointer("view_layer")
      .struct_type("ViewLayer")
      .label("")
      .description("Use this instead of the active view layer")
      .rna_pointer();
  func.add_pointer("viewport")
      .struct_type("SpaceView3D")
      .label("")
      .description("Use this instead of the active 3D viewport");
  func.add_bool("result").label("").description("Object visible").function_return();

  func = srna.add_function("holdout_get", "rna_Object_holdout_get");
  func.description("Test if object is masked in the view layer").use_context();
  func.add_pointer("view_layer")
      .struct_type("ViewLayer")
      .label("")
      .description("Use this instead of the active view layer")
      .rna_pointer();
  func.add_bool("result").label("").description("Object holdout").function_return();

  func = srna.add_function("indirect_only_get", "rna_Object_indirect_only_get");
  func.description(
          "Test if object is set to contribute only indirectly (through "
          "shadows and reflections) in the view layer")
      .use_context();
  func.add_pointer("view_layer")
      .struct_type("ViewLayer")
      .label("")
      .description("Use this instead of the active view layer")
      .rna_pointer();
  func.add_bool("result").label("").description("Object indirect only").function_return();

  /* Local View */
  func = srna.add_function("local_view_get", "rna_Object_local_view_get");
  func.description("Get the local view state for this object").use_reports();
  func.add_pointer("viewport")
      .struct_type("SpaceView3D")
      .label("")
      .description("Viewport in local view")
      .never_null()
      .required();
  func.add_bool("result").label("").description("Object local view state").function_return();

  func = srna.add_function("local_view_set", "rna_Object_local_view_set");
  func.description("Set the local view state for this object").use_reports();
  func.add_pointer("viewport")
      .struct_type("SpaceView3D")
      .label("")
      .description("Viewport in local view")
      .never_null()
      .required()
      .rna_pointer();
  func.add_bool("state").label("").description("Local view state to define").required();

  /* Viewport */
  func = srna.add_function("visible_in_viewport_get", "rna_Object_visible_in_viewport_get");
  func.description("Check for local view and local collections for this viewport and object");
  func.add_pointer("viewport")
      .struct_type("SpaceView3D")
      .label("")
      .description("Viewport in local collections")
      .never_null()
      .required();
  func.add_bool("result").label("").description("Object viewport visibility").function_return();

  /* Matrix space conversion */
  func = srna.add_function("convert_space", "rna_Object_mat_convert_space");
  func.description("Convert (transform) the given matrix from one space to another").use_reports();
  func.add_pointer("pose_bone")
      .struct_type("PoseBone")
      .label("")
      .description(
          "Bone to use to define spaces (may be None, in which case only the two 'WORLD' and "
          "'LOCAL' spaces are usable)");
  func.add_float_array("matrix", {4, 4}, PROP_MATRIX)
      .label("")
      .description("The matrix to transform");
  func.add_float_array("matrix_return", {4, 4}, PROP_MATRIX)
      .label("")
      .description("The transformed matrix")
      .function_output();
  func.add_enum("from_space")
      .label("")
      .description("The space in which 'matrix' is currently")
      .items(space_items)
      .default_value(CONSTRAINT_SPACE_WORLD);
  func.add_enum("to_space")
      .label("")
      .description("The space to which you want to transform 'matrix'")
      .items(space_items)
      .default_value(CONSTRAINT_SPACE_WORLD);

  /* Camera-related operations */
  func = srna.add_function("calc_matrix_camera", "rna_Object_calc_matrix_camera");
  func.description(
      "Generate the camera projection matrix of this object "
      "(mostly useful for Camera and Light types)");
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("")
      .description("Depsgraph to get evaluated data from")
      .required();
  func.add_float_array("result", {4, 4}, PROP_MATRIX)
      .label("")
      .description("The camera projection matrix")
      .function_output();
  func.add_int("x")
      .label("")
      .description("Width of the render area")
      .default_value(1)
      .range(0, INT_MAX)
      .soft_range(0, 10000);
  func.add_int("y")
      .label("")
      .description("Height of the render area")
      .default_value(1)
      .range(0, INT_MAX)
      .soft_range(0, 10000);
  func.add_float("scale_x")
      .label("")
      .description("Width scaling factor")
      .default_value(1.0f)
      .range(1.0e-6f, FLT_MAX)
      .soft_range(1.0e-2f, 100.0f)
      .step(1);
  func.add_float("scale_y")
      .label("")
      .description("Height scaling factor")
      .default_value(1.0f)
      .range(1.0e-6f, FLT_MAX)
      .soft_range(1.0e-2f, 100.0f)
      .step(1);

  func = srna.add_function("camera_fit_coords", "rna_Object_camera_fit_coords");
  func.description(
      "Compute the coordinate (and scale for ortho cameras) "
      "given object should be to 'see' all given coordinates");
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("")
      .description("Depsgraph to get evaluated data from")
      .required();
  func.add_float_array("coordinates", 1)
      .dynamic()
      .label("")
      .description("Coordinates to fit in")
      .range(-FLT_MAX, FLT_MAX)
      .step(1)
      .required();
  func.add_float_array("co_return", 3, PROP_XYZ)
      .label("")
      .description("The location to aim to be able to see all given points")
      .output();
  func.add_float("scale_return")
      .label("")
      .description("The ortho scale to aim to be able to see all given points (if relevant)")
      .output();

  /* Crazy-space access. */

  func = srna.add_function("crazyspace_eval", "rna_Object_crazyspace_eval");
  func.description(
          "Compute orientation mapping between vertices of an original object and object with "
          "shape "
          "keys and deforming modifiers applied. "
          "The evaluation is to be freed with the crazyspace_eval_clear function")
      .use_reports();
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("Dependency Graph")
      .description("Evaluated dependency graph")
      .required();
  func.add_pointer("scene")
      .struct_type("Scene")
      .label("Scene")
      .description("Scene of the object")
      .required();

  func = srna.add_function("crazyspace_displacement_to_deformed",
                           "rna_Object_crazyspace_displacement_to_deformed");
  func.description(
          "Convert displacement vector from non-deformed object space to deformed object space")
      .use_reports();
  func.add_int("vertex_index").required();
  func.add_float_array("displacement", 3, PROP_XYZ);
  func.add_float_array("displacement_deformed", 3, PROP_XYZ).function_output();

  func = srna.add_function("crazyspace_displacement_to_original",
                           "rna_Object_crazyspace_displacement_to_original");
  func.description(
          "Convert displacement vector from deformed object space to non-deformed object space")
      .use_reports();
  func.add_int("vertex_index").required();
  func.add_float_array("displacement", 3, PROP_XYZ);
  func.add_float_array("displacement_original", 3, PROP_XYZ).function_output();

  func = srna.add_function("crazyspace_eval_clear", "rna_Object_crazyspace_eval_clear");
  func.description("Free evaluated state of crazyspace");

  /* mesh */
  func = srna.add_function("to_mesh", "rna_Object_to_mesh");
  func.description(
          "Create a Mesh data-block from the current state of the object. The object owns the "
          "data-block. To force free it use to_mesh_clear(). "
          "The result is temporary and cannot be used by objects from the main database.")
      .use_reports();
  func.add_bool("preserve_all_data_layers")
      .label("")
      .description(
          "Preserve all data layers in the mesh, like UV maps and vertex groups. "
          "By default Blender only computes the subset of data layers needed for viewport "
          "display and rendering, for better performance.");
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("Dependency Graph")
      .description(
          "Evaluated dependency graph which is required when preserve_all_data_layers is true");
  func.add_pointer("mesh")
      .struct_type("Mesh")
      .label("")
      .description("Mesh created from object")
      .function_return();

  func = srna.add_function("to_mesh_clear", "rna_Object_to_mesh_clear");
  func.description("Clears mesh data-block created by to_mesh()");

  /* curve */
  func = srna.add_function("to_curve", "rna_Object_to_curve");
  func.description(
          "Create a Curve data-block from the current state of the object. This only works for "
          "curve "
          "and text objects. The object owns the data-block. To force free it, use "
          "to_curve_clear(). "
          "The result is temporary and cannot be used by objects from the main database.")
      .use_reports();
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("Dependency Graph")
      .description("Evaluated dependency graph")
      .required();
  func.add_bool("apply_modifiers")
      .label("")
      .description(
          "Apply the deform modifiers on the control points of the curve. This is only "
          "supported for curve objects.");
  func.add_pointer("curve")
      .struct_type("Curve")
      .label("")
      .description("Curve created from object")
      .never_null()
      .function_return();

  func = srna.add_function("to_curve_clear", "rna_Object_to_curve_clear");
  func.description("Clears curve data-block created by to_curve()");

  /* Armature */
  func = srna.add_function("find_armature", "BKE_modifiers_is_deformed_by_armature");
  func.description("Find armature influencing this object as a parent or via a modifier");
  func.add_pointer("ob_arm")
      .struct_type("Object")
      .label("")
      .description("Armature object influencing this object or None")
      .function_return();

  /* Shape key */
  func = srna.add_function("shape_key_add", "rna_Object_shape_key_add");
  func.description("Add shape key to this object").use_context().use_reports();
  func.add_string("name")
      .label("")
      .description("Unique name for the new key-block")
      .default_value("Key"); /* optional */
  func.add_bool("from_mix")
      .label("")
      .description("Create new shape from existing mix of shapes")
      .default_value(true);
  func.add_pointer("key")
      .struct_type("ShapeKey")
      .label("")
      .description("New shape key-block")
      .never_null()
      .rna_pointer()
      .function_return();

  func = srna.add_function("shape_key_remove", "rna_Object_shape_key_remove");
  func.description("Remove a Shape Key from this object").use_main().use_reports();
  func.add_pointer("key")
      .struct_type("ShapeKey")
      .label("")
      .description("Key-block to be removed")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("shape_key_clear", "rna_Object_shape_key_clear");
  func.description("Remove all Shape Keys from this object").use_main();

  func = srna.add_function("shape_keys_selected", "rna_Object_shape_keys_selected");
  func.description("Return selected shape keys");

  func.add_collection("keyblocks").struct_type("ShapeKey").function_return();

  /* Ray Cast */
  func = srna.add_function("ray_cast", "rna_Object_ray_cast");
  func.description(
          "Cast a ray onto evaluated geometry, in object space "
          "(using context's or provided depsgraph to get evaluated mesh if needed)")
      .use_context()
      .use_reports();

  /* ray start and end */
  func.add_float_array("origin", 3, PROP_XYZ)
      .label("")
      .description("Origin of the ray, in object space")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .required();
  func.add_float_array("direction", 3, PROP_XYZ)
      .label("")
      .description("Direction of the ray, in object space")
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
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("")
      .description(
          "Depsgraph to use to get evaluated data, when called from original object "
          "(only needed if current Context's depsgraph is not suitable)")
      .rna_pointer();

  /* return location and normal */
  func.add_bool("result")
      .label("")
      .description("Whether the ray successfully hit the geometry")
      .function_output();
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

  /* Nearest Point */
  func = srna.add_function("closest_point_on_mesh", "rna_Object_closest_point_on_mesh");
  func.description(
          "Find the nearest point on evaluated geometry, in object space "
          "(using context's or provided depsgraph to get evaluated mesh if needed)")
      .use_context()
      .use_reports();

  /* location of point for test and max distance */
  func.add_float_array("origin", 3, PROP_XYZ)
      .label("")
      .description("Point to find closest geometry from (in object space)")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .required();
  /* default is sqrt(FLT_MAX) */
  func.add_float("distance")
      .label("")
      .description("Maximum distance")
      .default_value(1.844674352395373e+19)
      .range(0.0, FLT_MAX)
      .step(1);
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("")
      .description(
          "Depsgraph to use to get evaluated data, when called from original object "
          "(only needed if current Context's depsgraph is not suitable)")
      .rna_pointer();

  /* return location and normal */
  func.add_bool("result")
      .label("")
      .description("Whether closest point on geometry was found")
      .function_output();
  func.add_float_array("location", 3, PROP_XYZ)
      .label("Location")
      .description("The location on the object closest to the point")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .function_output();
  func.add_float_array("normal", 3, PROP_XYZ)
      .label("Normal")
      .description("The face normal at the closest point")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .function_output();

  func.add_int("index")
      .label("")
      .description("The face index, -1 when original data isn't available")
      .soft_range(0, 0)
      .function_output();

  /* View */

  /* utility function for checking if the object is modified */
  func = srna.add_function("is_modified", "rna_Object_is_modified");
  func.description("Determine if this object is modified from the base mesh data");
  func.add_pointer("scene")
      .struct_type("Scene")
      .label("")
      .description("Scene in which to check the object")
      .never_null()
      .required();
  func.add_enum("settings")
      .label("")
      .description("Modifier settings to apply")
      .items(mesh_type_items)
      .required();
  func.add_bool("result")
      .label("")
      .description("Whether the object is modified")
      .function_return();

  func = srna.add_function("is_deform_modified", "rna_Object_is_deform_modified");
  func.description(
      "Determine if this object is modified by a deformation from the base mesh data");
  func.add_pointer("scene")
      .struct_type("Scene")
      .label("")
      .description("Scene in which to check the object")
      .never_null()
      .required();
  func.add_enum("settings")
      .label("")
      .description("Modifier settings to apply")
      .items(mesh_type_items)
      .required();
  func.add_bool("result")
      .label("")
      .description("Whether the object is deform-modified")
      .function_return();

#  ifndef NDEBUG
  /* mesh */
  func = srna.add_function("dm_info", "rna_Object_me_eval_info");
  func.description(
          "Returns a string for original/evaluated mesh data (debug builds only, "
          "using context's or provided depsgraph to get evaluated mesh if needed)")
      .use_context();

  func.add_enum("type")
      .label("")
      .description("Modifier settings to apply")
      .items(mesh_dm_info_items)
      .required();
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("")
      .description(
          "Depsgraph to use to get evaluated data, when called from original object "
          "(only needed if current Context's depsgraph is not suitable)")
      .rna_pointer();
  /* weak!, no way to return dynamic string type */
  func.add_string("result")
      .label("")
      .description("Requested information")
      .buffer(MESH_DM_INFO_STR_MAX) /* needed for string return value */
      .function_output();
#  endif /* !NDEBUG */

  func = srna.add_function("update_from_editmode", "rna_Object_update_from_editmode");
  func.description("Load the objects edit-mode data into the object data").use_main();
  func.add_bool("result").label("").description("Success").function_return();

  func = srna.add_function("cache_release", "BKE_object_free_caches");
  func.description(
      "Release memory used by caches associated with this object. "
      "Intended to be used by render engines only.");
}

}  // namespace blender

#endif /* RNA_RUNTIME */
