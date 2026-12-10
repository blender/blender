/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup spinfo
 */

#include <cstdio>
#include <cstring>

#include <fmt/format.h>

#include "MEM_guardedalloc.h"

#include "DNA_armature_types.h"
#include "DNA_curve_types.h"
#include "DNA_grease_pencil_types.h"
#include "DNA_lattice_types.h"
#include "DNA_mesh_types.h"
#include "DNA_meta_types.h"
#include "DNA_pointcloud_types.h"
#include "DNA_scene_types.h"
#include "DNA_space_enums.h"
#include "DNA_windowmanager_types.h"

#include "BLF_api.hh"

#include "BLI_array_utils.hh"
#include "BLI_enum_flags.hh"
#include "BLI_listbase.hh"
#include "BLI_math_geom_c.hh"
#include "BLI_set.hh"
#include "BLI_span.hh"
#include "BLI_string.hh"
#include "BLI_string_utf8.hh"
#include "BLI_timecode.hh"

#include "BLT_translation.hh"

#include "BKE_action.hh"
#include "BKE_armature.hh"
#include "BKE_blender_version.h"
#include "BKE_curve.hh"
#include "BKE_curves.hh"
#include "BKE_editmesh.hh"
#include "BKE_grease_pencil.hh"
#include "BKE_key.hh"
#include "BKE_layer.hh"
#include "BKE_main.hh"
#include "BKE_mesh.hh"
#include "BKE_object.hh"
#include "BKE_paint.hh"
#include "BKE_paint_bvh.hh"
#include "BKE_scene.hh"
#include "BKE_subdiv_ccg.hh"
#include "BKE_subdiv_modifier.hh"

#include "DEG_depsgraph_query.hh"

#include "ED_info.hh"

#include "WM_api.hh"

#include "GPU_capabilities.hh"

namespace blender {

/**
 * Due to their implementation, certain modes (i.e. mesh painting & sculpting) typically only work
 * on a single object at a time, switching between them as necessary, the `active` elements here
 * are intended there to distinguish between other modes, and selection where necessary.
 */
struct SceneStats {
  uint64_t totvert, totvertsel, totvertactive;
  uint64_t totedge, totedgesel;
  uint64_t totface, totfacesel, totfaceactive;
  uint64_t totbone, totbonesel;
  uint64_t totobj, totobjsel;
  uint64_t totlamp, totlampsel;
  uint64_t tottri, tottrisel, tottriactive;
  uint64_t totgplayer, totgpframe, totgpstroke;
  uint64_t totpoints, totpointsel;
  uint64_t totcurves, totcurvesel;
};

struct SceneStatsFmt {
  /* Totals */
  char totvert[BLI_STR_FORMAT_UINT64_GROUPED_SIZE], totvertsel[BLI_STR_FORMAT_UINT64_GROUPED_SIZE],
      totvertactive[BLI_STR_FORMAT_UINT64_GROUPED_SIZE];
  char totface[BLI_STR_FORMAT_UINT64_GROUPED_SIZE], totfacesel[BLI_STR_FORMAT_UINT64_GROUPED_SIZE];
  char totedge[BLI_STR_FORMAT_UINT64_GROUPED_SIZE], totedgesel[BLI_STR_FORMAT_UINT64_GROUPED_SIZE],
      totfaceactive[BLI_STR_FORMAT_UINT64_GROUPED_SIZE];
  char totbone[BLI_STR_FORMAT_UINT64_GROUPED_SIZE], totbonesel[BLI_STR_FORMAT_UINT64_GROUPED_SIZE];
  char totobj[BLI_STR_FORMAT_UINT64_GROUPED_SIZE], totobjsel[BLI_STR_FORMAT_UINT64_GROUPED_SIZE];
  char totlamp[BLI_STR_FORMAT_UINT64_GROUPED_SIZE], totlampsel[BLI_STR_FORMAT_UINT64_GROUPED_SIZE];
  char tottri[BLI_STR_FORMAT_UINT64_GROUPED_SIZE], tottrisel[BLI_STR_FORMAT_UINT64_GROUPED_SIZE],
      tottriactive[BLI_STR_FORMAT_UINT64_GROUPED_SIZE];
  char totgplayer[BLI_STR_FORMAT_UINT64_GROUPED_SIZE],
      totgpframe[BLI_STR_FORMAT_UINT64_GROUPED_SIZE];
  char totgpstroke[BLI_STR_FORMAT_UINT64_GROUPED_SIZE];
  char totpoints[BLI_STR_FORMAT_UINT64_GROUPED_SIZE],
      totpointsel[BLI_STR_FORMAT_UINT64_GROUPED_SIZE];
  char totcurves[BLI_STR_FORMAT_UINT64_GROUPED_SIZE],
      totcurvesel[BLI_STR_FORMAT_UINT64_GROUPED_SIZE];
};

static bool stats_mesheval(const Mesh *mesh_eval, bool is_selected, SceneStats *stats)
{
  if (mesh_eval == nullptr) {
    return false;
  }

  int totvert, totedge, totface, totloop;

  /* Get multires stats. */
  if (const std::unique_ptr<SubdivCCG> &subdiv_ccg = mesh_eval->runtime->subdiv_ccg) {
    BKE_subdiv_ccg_topology_counters(*subdiv_ccg, totvert, totedge, totface, totloop);
  }
  else {
    /* Get CPU subdivided mesh if it exists. */
    const SubsurfRuntimeData *subsurf_runtime_data = nullptr;
    if (mesh_eval->runtime->mesh_eval) {
      mesh_eval = mesh_eval->runtime->mesh_eval;
    }
    else {
      subsurf_runtime_data = mesh_eval->runtime->subsurf_runtime_data;
    }

    /* Get GPU subdivision stats if they exist. If there is no 3D viewport or the mesh is
     * hidden it will not be subdivided, fall back to unsubdivided in that case. */
    if (subsurf_runtime_data && subsurf_runtime_data->has_gpu_subdiv &&
        subsurf_runtime_data->stats_totvert)
    {
      totvert = subsurf_runtime_data->stats_totvert;
      totedge = subsurf_runtime_data->stats_totedge;
      totface = subsurf_runtime_data->stats_faces_num;
      totloop = subsurf_runtime_data->stats_totloop;
    }
    else {
      totvert = mesh_eval->verts_num;
      totedge = mesh_eval->edges_num;
      totface = mesh_eval->faces_num;
      totloop = mesh_eval->corners_num;
    }
  }

  stats->totvert += totvert;
  stats->totedge += totedge;
  stats->totface += totface;

  const int tottri = poly_to_tri_count(totface, totloop);
  stats->tottri += tottri;

  if (is_selected) {
    stats->totvertsel += totvert;
    stats->totedgesel += totedge;
    stats->totfacesel += totface;
    stats->tottrisel += tottri;
  }
  return true;
}

static void stats_object(Object *ob,
                         const View3D *v3d_local,
                         SceneStats *stats,
                         Set<const Mesh *> &objects_gset)
{
  if ((ob->base_flag & BASE_ENABLED_AND_VISIBLE_IN_DEFAULT_VIEWPORT) == 0) {
    return;
  }

  if (v3d_local && !BKE_object_is_visible_in_viewport(v3d_local, ob)) {
    return;
  }

  const bool is_selected = (ob->base_flag & BASE_SELECTED) != 0;

  stats->totobj++;
  if (is_selected) {
    stats->totobjsel++;
  }

  switch (ob->type) {
    case OB_MESH: {
      /* we assume evaluated mesh is already built, this strictly does stats now. */
      const Mesh *mesh_eval = BKE_object_get_evaluated_mesh_no_subsurf(ob);
      if ((ob->base_flag & BASE_FROM_DUPLI) && !objects_gset.add(mesh_eval)) {
        break;
      }
      stats_mesheval(mesh_eval, is_selected, stats);
      break;
    }
    case OB_LAMP:
      stats->totlamp++;
      if (is_selected) {
        stats->totlampsel++;
      }
      break;
    case OB_GREASE_PENCIL: {
      if (!is_selected) {
        break;
      }

      const GreasePencil *grease_pencil = id_cast<GreasePencil *>(ob->data);

      for (const GreasePencilDrawingBase *drawing_base : grease_pencil->drawings()) {
        const GreasePencilDrawing *drawing = reinterpret_cast<const GreasePencilDrawing *>(
            drawing_base);
        const bke::CurvesGeometry &curves = drawing->wrap().strokes();

        stats->totpoints += curves.points_num();
        stats->totgpstroke += curves.curves_num();
      }

      for (const bke::greasepencil::Layer *layer : grease_pencil->layers()) {
        stats->totgpframe += layer->frames().size();
      }

      stats->totgplayer += grease_pencil->layers().size();
      break;
    }
    case OB_CURVES: {
      const Curves &curves_id = *id_cast<Curves *>(ob->data);
      const bke::CurvesGeometry &curves = curves_id.geometry.wrap();
      stats->totpoints += curves.points_num();
      break;
    }
    case OB_POINTCLOUD:
    case OB_VOLUME: {
      break;
    }
    default:
      break;
  }
}

static void stats_object_edit(Object *obedit, SceneStats *stats)
{
  if (obedit->type == OB_MESH) {
    const BMesh *bm = BKE_editmesh_bmesh_get(obedit);

    stats->totvert += bm->totvert;
    stats->totedge += bm->totedge;
    stats->totface += bm->totface;
    stats->tottri += poly_to_tri_count(bm->totface, bm->totloop);

    int selected[3];
    BKE_mesh_count_selected_items(id_cast<const Mesh *>(obedit->data), selected);
    stats->totvertsel += selected[0];
    stats->totedgesel += selected[1];
    stats->totfacesel += selected[2];
  }
  else if (obedit->type == OB_ARMATURE) {
    /* Armature Edit */
    bArmature *arm = id_cast<bArmature *>(obedit->data);

    for (EditBone &ebo : *arm->edbo) {
      stats->totbone++;

      if ((ebo.flag & BONE_CONNECTED) && ebo.parent) {
        stats->totvert--;
      }

      if (ebo.flag & BONE_TIPSEL) {
        stats->totvertsel++;
      }
      if (ebo.flag & BONE_ROOTSEL) {
        stats->totvertsel++;
      }

      if (ebo.flag & BONE_SELECTED) {
        stats->totbonesel++;
      }

      /* if this is a connected child and its parent is being moved, remove our root */
      if ((ebo.flag & BONE_CONNECTED) && (ebo.flag & BONE_ROOTSEL) && ebo.parent &&
          (ebo.parent->flag & BONE_TIPSEL))
      {
        stats->totvertsel--;
      }

      stats->totvert += 2;
    }
  }
  else if (ELEM(obedit->type, OB_CURVES_LEGACY, OB_SURF)) { /* OB_FONT has no cu->editnurb */
    /* Curve Edit */
    Curve *cu = id_cast<Curve *>(obedit->data);
    BezTriple *bezt;
    BPoint *bp;
    int a;
    ListBaseT<Nurb> *nurbs = BKE_curve_editNurbs_get(cu);

    for (Nurb &nu : *nurbs) {
      int selection_count = stats->totpointsel;
      if (nu.type == CU_BEZIER) {
        bezt = nu.bezt;
        a = nu.pntsu;
        while (a--) {
          stats->totpoints += 3;
          if (bezt->f1 & SELECT) {
            stats->totpointsel++;
          }
          if (bezt->f2 & SELECT) {
            stats->totpointsel++;
          }
          if (bezt->f3 & SELECT) {
            stats->totpointsel++;
          }
          bezt++;
        }
        selection_count = (stats->totpointsel - selection_count) == (nu.pntsu * 3);
      }
      else {
        bp = nu.bp;
        a = nu.pntsu * nu.pntsv;
        while (a--) {
          stats->totpoints++;
          if (bp->f1 & SELECT) {
            stats->totpointsel++;
          }
          bp++;
        }
        selection_count = (stats->totpointsel - selection_count) == (nu.pntsu * nu.pntsv);
      }
      stats->totcurves++;
      stats->totcurvesel += selection_count;
    }
  }
  else if (obedit->type == OB_MBALL) {
    /* MetaBall Edit */
    MetaBall *mball = id_cast<MetaBall *>(obedit->data);

    for (MetaElem &ml : *mball->editelems) {
      stats->totvert++;
      if (ml.flag & SELECT) {
        stats->totvertsel++;
      }
    }
  }
  else if (obedit->type == OB_LATTICE) {
    /* Lattice Edit */
    Lattice *lt = id_cast<Lattice *>(obedit->data);
    Lattice *editlatt = lt->editlatt->latt;
    BPoint *bp;
    int a;

    bp = editlatt->def;

    a = editlatt->pntsu * editlatt->pntsv * editlatt->pntsw;
    while (a--) {
      stats->totvert++;
      if (bp->f1 & SELECT) {
        stats->totvertsel++;
      }
      bp++;
    }
  }
  else if (obedit->type == OB_CURVES) {
    const Curves &curves_id = *id_cast<Curves *>(obedit->data);
    const bke::CurvesGeometry &curves = curves_id.geometry.wrap();
    if (const bke::AttributeReader selection = curves.attributes().lookup<bool>(".selection")) {
      const OffsetIndices points_by_curve = curves.points_by_curve();
      struct SelectionCounts {
        int point;
        int curve;
      };
      const SelectionCounts counts = threading::parallel_reduce(
          points_by_curve.index_range(),
          2048,
          SelectionCounts{0, 0},
          [&](const IndexRange range, SelectionCounts value) {
            for (const int curve : range) {
              if (selection.domain == bke::AttrDomain::Point) {
                const int selected_points = array_utils::count_booleans(*selection,
                                                                        points_by_curve[curve]);
                value.point += selected_points;
                value.curve += (selected_points > 0);
              }
              else {
                const bool selected = selection.varray[curve];
                value.point += selected ? points_by_curve[curve].size() : 0;
                value.curve += selected;
              }
            }
            return value;
          },
          [&](const SelectionCounts &a, const SelectionCounts &b) {
            return SelectionCounts{a.point + b.point, a.curve + b.curve};
          });
      stats->totpointsel += counts.point;
      stats->totcurvesel += counts.curve;
    }
    else {
      stats->totpointsel += curves.points_num();
      stats->totcurvesel += curves.curves_num();
    }

    stats->totpoints += curves.points_num();
    stats->totcurves += curves.curves_num();
  }
  else if (obedit->type == OB_POINTCLOUD) {
    PointCloud &pointcloud = *id_cast<PointCloud *>(obedit->data);
    const VArray<bool> selection = *pointcloud.attributes().lookup_or_default<bool>(
        ".selection", bke::AttrDomain::Point, true);
    stats->totvertsel = array_utils::count_booleans(selection);
    stats->totpoints = pointcloud.totpoint;
  }
}

static void stats_object_pose(const Object *ob, SceneStats *stats)
{
  if (ob->pose) {
    bArmature *arm = id_cast<bArmature *>(ob->data);

    for (bPoseChannel &pchan : ob->pose->chanbase) {
      stats->totbone++;
      if ((pchan.flag & POSE_SELECTED)) {
        if (BKE_pose_is_bonecoll_visible(arm, &pchan)) {
          stats->totbonesel++;
        }
      }
    }
  }
}

static bool stats_is_object_dynamic_topology_sculpt(const Object *ob)
{
  return (ob->mode == OB_MODE_SCULPT && ob->runtime->sculpt_session &&
          ob->runtime->sculpt_session->bm);
}

static void stats_object_mesh_paint(const Object *ob, SceneStats *stats)
{
  const SculptSession *ss = ob->runtime->sculpt_session;
  const bke::pbvh::Tree *pbvh = bke::object::pbvh_get(*ob);
  if (ss == nullptr || pbvh == nullptr) {
    return;
  }

  switch (pbvh->type()) {
    case bke::pbvh::Type::Mesh: {
      const Mesh &mesh = *id_cast<const Mesh *>(ob->data);
      stats->totvertactive = mesh.verts_num;
      stats->totfaceactive = mesh.faces_num;
      break;
    }
    case bke::pbvh::Type::BMesh:
      stats->totvertactive = ob->runtime->sculpt_session->bm->totvert;
      stats->tottriactive = ob->runtime->sculpt_session->bm->totface;
      break;
    case bke::pbvh::Type::Grids:
      stats->totvertactive = BKE_sculpt_get_grid_num_verts(*ob);
      stats->totfaceactive = BKE_sculpt_get_grid_num_faces(*ob);
      break;
  }
}

/* Statistics displayed in info header. Called regularly on scene changes. */
static void stats_update(const Main *bmain,
                         Depsgraph *depsgraph,
                         const Scene *scene,
                         ViewLayer *view_layer,
                         View3D *v3d_local,
                         SceneStats *stats)
{
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  const Object *ob = BKE_view_layer_active_object_get(view_layer);
  const Object *obedit = BKE_view_layer_edit_object_get(view_layer);

  memset(stats, 0x0, sizeof(*stats));

  if (obedit && (ob->type != OB_GREASE_PENCIL)) {
    /* Edit Mode. */
    FOREACH_OBJECT_BEGIN (bmain, scene, view_layer, ob_iter) {
      if (ob_iter->base_flag & BASE_ENABLED_AND_VISIBLE_IN_DEFAULT_VIEWPORT) {
        if (ob_iter->mode & OB_MODE_EDIT) {
          stats_object_edit(ob_iter, stats);
          stats->totobjsel++;
        }
        else {
          /* Skip hidden objects in local view that are not in edit-mode,
           * an exception for edit-mode, in most other modes these would be considered hidden. */
          if (v3d_local && !BKE_object_is_visible_in_viewport(v3d_local, ob_iter)) {
            continue;
          }
        }
        stats->totobj++;
      }
    }
    FOREACH_OBJECT_END;
  }
  else if (ob && (ob->mode & OB_MODE_POSE)) {
    /* Pose Mode. */
    FOREACH_OBJECT_BEGIN (bmain, scene, view_layer, ob_iter) {
      if (ob_iter->base_flag & BASE_ENABLED_AND_VISIBLE_IN_DEFAULT_VIEWPORT) {
        if (ob_iter->mode & OB_MODE_POSE) {
          stats_object_pose(ob_iter, stats);
          stats->totobjsel++;
        }
        else {
          /* See comment for edit-mode. */
          if (v3d_local && !BKE_object_is_visible_in_viewport(v3d_local, ob_iter)) {
            continue;
          }
        }
        stats->totobj++;
      }
    }
    FOREACH_OBJECT_END;
  }
  else if (ob && BKE_object_use_sculptsession(ob->mode)) {
    stats_object_mesh_paint(ob, stats);
  }
  else if (ob && ob->mode == OB_MODE_SCULPT_CURVES) {
    const Curves &curves_id = *id_cast<Curves *>(ob->data);
    const bke::CurvesGeometry &curves = curves_id.geometry.wrap();
    stats->totvertactive += curves.points_num();
  }
  else {
    /* Objects. */
    Set<const Mesh *> objects_gset;
    DEGObjectIterSettings deg_iter_settings{};
    deg_iter_settings.depsgraph = depsgraph;
    deg_iter_settings.flags = DEG_OBJECT_ITER_FOR_RENDER_ENGINE_FLAGS;
    DEG_OBJECT_ITER_BEGIN (&deg_iter_settings, ob_iter) {
      stats_object(ob_iter, v3d_local, stats, objects_gset);
    }
    DEG_OBJECT_ITER_END;
  }
}

void ED_info_stats_clear(wmWindowManager *wm, ViewLayer *view_layer)
{
  MEM_SAFE_DELETE(view_layer->stats);

  for (wmWindow &win : wm->windows) {
    ViewLayer *view_layer_test = WM_window_get_active_view_layer(&win);
    if (view_layer != view_layer_test) {
      continue;
    }
    const bScreen *screen = WM_window_get_active_screen(&win);
    for (ScrArea &area : screen->areabase) {
      if (area.spacetype == SPACE_VIEW3D) {
        View3D *v3d = area.spacedata.first_as<View3D>();
        if (v3d->localvd) {
          ED_view3d_local_stats_free(v3d);
        }
      }
    }
  }
}

void ED_view3d_local_stats_free(View3D *v3d)
{
  MEM_SAFE_DELETE(v3d->runtime.local_stats);
}

static bool format_stats(
    Main *bmain, Scene *scene, ViewLayer *view_layer, View3D *v3d_local, SceneStatsFmt *stats_fmt)
{
  /* Create stats if they don't already exist. */
  SceneStats **stats_p = (v3d_local) ? &v3d_local->runtime.local_stats : &view_layer->stats;
  if (*stats_p == nullptr) {
    /* Don't access dependency graph if interface is marked as locked. */
    wmWindowManager *wm = bmain->wm.first();
    if (wm->runtime->is_interface_locked) {
      return false;
    }
    Depsgraph *depsgraph = BKE_scene_ensure_depsgraph(bmain, scene, view_layer);
    *stats_p = MEM_new_uninitialized<SceneStats>(__func__);
    stats_update(bmain, depsgraph, scene, view_layer, v3d_local, *stats_p);
  }

  SceneStats *stats = *stats_p;

  /* Generate formatted numbers. */
#define SCENE_STATS_FMT_INT(_id) BLI_str_format_uint64_grouped(stats_fmt->_id, stats->_id)

  SCENE_STATS_FMT_INT(totvert);
  SCENE_STATS_FMT_INT(totvertsel);
  SCENE_STATS_FMT_INT(totvertactive);

  SCENE_STATS_FMT_INT(totedge);
  SCENE_STATS_FMT_INT(totedgesel);

  SCENE_STATS_FMT_INT(totface);
  SCENE_STATS_FMT_INT(totfacesel);
  SCENE_STATS_FMT_INT(totfaceactive);

  SCENE_STATS_FMT_INT(totbone);
  SCENE_STATS_FMT_INT(totbonesel);

  SCENE_STATS_FMT_INT(totobj);
  SCENE_STATS_FMT_INT(totobjsel);

  SCENE_STATS_FMT_INT(totlamp);
  SCENE_STATS_FMT_INT(totlampsel);

  SCENE_STATS_FMT_INT(tottri);
  SCENE_STATS_FMT_INT(tottrisel);
  SCENE_STATS_FMT_INT(tottriactive);

  SCENE_STATS_FMT_INT(totgplayer);
  SCENE_STATS_FMT_INT(totgpframe);
  SCENE_STATS_FMT_INT(totgpstroke);

  SCENE_STATS_FMT_INT(totpoints);
  SCENE_STATS_FMT_INT(totpointsel);
  SCENE_STATS_FMT_INT(totcurves);
  SCENE_STATS_FMT_INT(totcurvesel);

#undef SCENE_STATS_FMT_INT
  return true;
}

static void get_stats_string(char *info,
                             int len,
                             size_t *ofs,
                             const Main &bmain,
                             const Scene *scene,
                             ViewLayer *view_layer,
                             SceneStatsFmt *stats_fmt)
{
  BKE_view_layer_synced_ensure(bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);
  eObjectMode object_mode = ob ? ob->mode : OB_MODE_OBJECT;
  LayerCollection *layer_collection = BKE_view_layer_active_collection_get(view_layer);

  if (object_mode == OB_MODE_OBJECT) {
    *ofs += BLI_snprintf_utf8_rlen(info + *ofs,
                                   len - *ofs,
                                   "%s | ",
                                   BKE_collection_ui_name_get(layer_collection->collection));
  }

  if (ob) {
    *ofs += BLI_snprintf_utf8_rlen(info + *ofs, len - *ofs, "%s | ", ob->id.name + 2);
  }

  if ((ob) && (ob->type == OB_GREASE_PENCIL)) {
    *ofs += BLI_snprintf_utf8_rlen(info + *ofs,
                                   len - *ofs,

                                   IFACE_("Layers:%s | Frames:%s | Strokes:%s | Points:%s"),
                                   stats_fmt->totgplayer,
                                   stats_fmt->totgpframe,
                                   stats_fmt->totgpstroke,
                                   stats_fmt->totpoints);
    return;
  }

  if (ob && ob->mode == OB_MODE_EDIT) {
    if (BKE_keyblock_from_object(ob)) {
      *ofs += BLI_strncpy_utf8_rlen(info + *ofs, IFACE_("(Key) "), len - *ofs);
    }

    if (ob->type == OB_MESH) {
      *ofs += BLI_snprintf_utf8_rlen(info + *ofs,
                                     len - *ofs,

                                     IFACE_("Verts:%s/%s | Edges:%s/%s | Faces:%s/%s | Tris:%s"),
                                     stats_fmt->totvertsel,
                                     stats_fmt->totvert,
                                     stats_fmt->totedgesel,
                                     stats_fmt->totedge,
                                     stats_fmt->totfacesel,
                                     stats_fmt->totface,
                                     stats_fmt->tottri);
    }
    else if (ob->type == OB_ARMATURE) {
      *ofs += BLI_snprintf_utf8_rlen(info + *ofs,
                                     len - *ofs,

                                     IFACE_("Joints:%s/%s | Bones:%s/%s"),
                                     stats_fmt->totvertsel,
                                     stats_fmt->totvert,
                                     stats_fmt->totbonesel,
                                     stats_fmt->totbone);
    }
    else if (ob->type == OB_CURVES) {
      *ofs += BLI_snprintf_utf8_rlen(info + *ofs,
                                     len - *ofs,
                                     IFACE_("Points:%s/%s"),
                                     stats_fmt->totvertsel,
                                     stats_fmt->totpoints);
    }
    else if (ob->type == OB_POINTCLOUD) {
      *ofs += BLI_snprintf_utf8_rlen(info + *ofs,
                                     len - *ofs,
                                     IFACE_("Points:%s/%s"),
                                     stats_fmt->totvertsel,
                                     stats_fmt->totpoints);
    }
    else {
      *ofs += BLI_snprintf_utf8_rlen(info + *ofs,
                                     len - *ofs,
                                     IFACE_("Verts:%s/%s"),
                                     stats_fmt->totvertsel,
                                     stats_fmt->totvert);
    }
  }
  else if (ob && (object_mode & OB_MODE_POSE)) {
    *ofs += BLI_snprintf_utf8_rlen(
        info + *ofs, len - *ofs, IFACE_("Bones:%s/%s"), stats_fmt->totbonesel, stats_fmt->totbone);
  }
  else if (ob && (ob->type == OB_CURVES)) {
    const char *count = (object_mode == OB_MODE_SCULPT_CURVES) ? stats_fmt->totvertactive :
                                                                 stats_fmt->totpoints;
    *ofs += BLI_snprintf_utf8_rlen(info + *ofs, len - *ofs, IFACE_("Points:%s"), count);
  }
  else if (ob && BKE_object_use_sculptsession(ob->mode)) {
    if (stats_is_object_dynamic_topology_sculpt(ob)) {
      *ofs += BLI_snprintf_utf8_rlen(info + *ofs,
                                     len - *ofs,

                                     IFACE_("Verts:%s | Tris:%s"),
                                     stats_fmt->totvertactive,
                                     stats_fmt->tottriactive);
    }
    else {
      *ofs += BLI_snprintf_utf8_rlen(info + *ofs,
                                     len - *ofs,

                                     IFACE_("Verts:%s | Faces:%s"),
                                     stats_fmt->totvertactive,
                                     stats_fmt->totfaceactive);
    }
  }
  else {
    *ofs += BLI_snprintf_utf8_rlen(info + *ofs,
                                   len - *ofs,

                                   IFACE_("Verts:%s | Faces:%s | Tris:%s"),
                                   stats_fmt->totvert,
                                   stats_fmt->totface,
                                   stats_fmt->tottri);
  }

  if (!STREQ(&stats_fmt->totobj[0], "0")) {
    *ofs += BLI_snprintf_utf8_rlen(info + *ofs,
                                   len - *ofs,

                                   IFACE_(" | Objects:%s/%s"),
                                   stats_fmt->totobjsel,
                                   stats_fmt->totobj);
  }
}

const char *ED_info_statusbar_string_ex(Main *bmain,
                                        Scene *scene,
                                        ViewLayer *view_layer,
                                        const char statusbar_flag)
{
  char formatted_mem[BLI_STR_FORMAT_INT64_BYTE_UNIT_SIZE];
  size_t ofs = 0;
  static char info[384];
  int len = sizeof(info);

  info[0] = '\0';

  /* Scene statistics. */
  if (statusbar_flag & STATUSBAR_SHOW_STATS) {
    SceneStatsFmt stats_fmt;
    if (format_stats(bmain, scene, view_layer, nullptr, &stats_fmt)) {
      get_stats_string(info + ofs, len, &ofs, *bmain, scene, view_layer, &stats_fmt);
    }
  }

  /* Scene Duration. */
  if (statusbar_flag & STATUSBAR_SHOW_SCENE_DURATION) {
    if (info[0]) {
      ofs += BLI_snprintf_utf8_rlen(info + ofs, len - ofs, " | ");
    }
    const int relative_current_frame = (scene->r.cfra - scene->r.sfra) + 1;
    const int frame_count = (scene->r.efra - scene->r.sfra) + 1;
    char timecode[32];
    BLI_timecode_string_from_time(
        timecode, -2, FRA2TIME(frame_count), scene->frames_per_second(), U.timecode_style);
    const std::string scene_duration = fmt::format(
        fmt::runtime(IFACE_("Duration: {} (Frame {}/{})")),
        timecode,
        relative_current_frame,
        frame_count);
    ofs += BLI_strncpy_utf8_rlen(info + ofs, scene_duration.c_str(), len - ofs);
  }

  /* Memory status. */
  if (statusbar_flag & STATUSBAR_SHOW_MEMORY) {
    if (info[0]) {
      ofs += BLI_snprintf_utf8_rlen(info + ofs, len - ofs, " | ");
    }
    uintptr_t mem_in_use = MEM_get_memory_in_use();
    BLI_str_format_byte_unit(formatted_mem, mem_in_use, false);
    ofs += BLI_snprintf_utf8_rlen(info + ofs, len - ofs, IFACE_("Memory: %s"), formatted_mem);
  }

  /* GPU VRAM status. */
  if ((statusbar_flag & STATUSBAR_SHOW_VRAM) && GPU_mem_stats_supported()) {
    int gpu_free_mem_kb, gpu_tot_mem_kb;
    GPU_mem_stats_get(&gpu_tot_mem_kb, &gpu_free_mem_kb);
    float gpu_total_gb = gpu_tot_mem_kb / 1048576.0f;
    float gpu_free_gb = gpu_free_mem_kb / 1048576.0f;
    if (info[0]) {
      ofs += BLI_snprintf_utf8_rlen(info + ofs, len - ofs, " | ");
    }
    if (gpu_free_mem_kb && gpu_tot_mem_kb) {
      ofs += BLI_snprintf_utf8_rlen(info + ofs,
                                    len - ofs,

                                    IFACE_("VRAM: %.1f/%.1f GiB"),
                                    gpu_total_gb - gpu_free_gb,
                                    gpu_total_gb);
    }
    else {
      /* Can only show amount of GPU VRAM available. */
      ofs += BLI_snprintf_utf8_rlen(
          info + ofs, len - ofs, IFACE_("VRAM: %.1f GiB Free"), gpu_free_gb);
    }
  }

  /* Blender version. */
  if (statusbar_flag & STATUSBAR_SHOW_VERSION) {
    if (info[0]) {
      ofs += BLI_snprintf_utf8_rlen(info + ofs, len - ofs, " | ");
    }
    ofs += BLI_snprintf_utf8_rlen(
        info + ofs, len - ofs, IFACE_("%s"), BKE_blender_version_string_compact());
  }

  return info;
}

const char *ED_info_statusbar_string(Main *bmain, Scene *scene, ViewLayer *view_layer)
{
  return ED_info_statusbar_string_ex(bmain, scene, view_layer, U.statusbar_flag);
}

const char *ED_info_statistics_string(Main *bmain, Scene *scene, ViewLayer *view_layer)
{
  const eUserpref_StatusBar_Flag statistics_status_bar_flag = STATUSBAR_SHOW_STATS |
                                                              STATUSBAR_SHOW_MEMORY |
                                                              STATUSBAR_SHOW_VERSION |
                                                              STATUSBAR_SHOW_SCENE_DURATION;

  return ED_info_statusbar_string_ex(bmain, scene, view_layer, statistics_status_bar_flag);
}

static void stats_row(const BLFStyle &style,
                      const BLFDrawParams &params,
                      int col1,
                      const char *key,
                      int col2,
                      const char *value1,
                      const char *value2,
                      int *y,
                      int height)
{
  *y -= height;
  BLFDrawParams row_params = params;
  row_params.position = float3(col1, *y, 0.0f);
  BLF_draw(style, row_params, key);
  char values[128];
  SNPRINTF_UTF8(values, (value2) ? "%s / %s" : "%s", value1, value2);
  row_params.position = float3(col2, *y, 0.0f);
  BLF_draw(style, row_params, values);
}

void ED_info_draw_stats(Main *bmain,
                        Scene *scene,
                        ViewLayer *view_layer,
                        View3D *v3d_local,
                        const BLFStyle &style,
                        const BLFDrawParams &params,
                        int x,
                        int *y,
                        int height)
{
  BLI_assert(v3d_local == nullptr || v3d_local->localvd != nullptr);
  SceneStatsFmt stats_fmt;
  if (!format_stats(bmain, scene, view_layer, v3d_local, &stats_fmt)) {
    return;
  }

  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);
  eObjectMode object_mode = ob ? ob->mode : OB_MODE_OBJECT;

  /* Translated labels for each stat row. */
  enum {
    OBJ,
    VERTS,
    EDGES,
    FACES,
    TRIS,
    JOINTS,
    BONES,
    LAYERS,
    FRAMES,
    STROKES,
    POINTS,
    LIGHTS,
    CURVES,
    MAX_LABELS_COUNT
  };
  char labels[MAX_LABELS_COUNT][64];

  STRNCPY_UTF8(labels[OBJ], IFACE_("Objects"));
  STRNCPY_UTF8(labels[VERTS], IFACE_("Vertices"));
  STRNCPY_UTF8(labels[EDGES], IFACE_("Edges"));
  STRNCPY_UTF8(labels[FACES], IFACE_("Faces"));
  STRNCPY_UTF8(labels[TRIS], IFACE_("Triangles"));
  STRNCPY_UTF8(labels[JOINTS], IFACE_("Joints"));
  STRNCPY_UTF8(labels[BONES], IFACE_("Bones"));
  STRNCPY_UTF8(labels[LAYERS], IFACE_("Layers"));
  STRNCPY_UTF8(labels[FRAMES], IFACE_("Frames"));
  STRNCPY_UTF8(labels[STROKES], IFACE_("Strokes"));
  STRNCPY_UTF8(labels[POINTS], IFACE_("Points"));
  STRNCPY_UTF8(labels[LIGHTS], IFACE_("Lights"));
  STRNCPY_UTF8(labels[CURVES], IFACE_("Curves"));

  int longest_label = 0;
  for (int i = 0; i < MAX_LABELS_COUNT; ++i) {
    longest_label = max_ii(longest_label, BLF_width(style, labels[i]));
  }

  int col1 = x;
  int col2 = x + longest_label + (0.5f * U.widget_unit);

  /* Add some extra margin above this section. */
  *y -= (0.6f * height);

  bool any_objects = !STREQ(&stats_fmt.totobj[0], "0");
  bool any_selected = !STREQ(&stats_fmt.totobjsel[0], "0");

  if (any_selected) {
    stats_row(
        style, params, col1, labels[OBJ], col2, stats_fmt.totobjsel, stats_fmt.totobj, y, height);
  }
  else if (any_objects) {
    stats_row(style, params, col1, labels[OBJ], col2, stats_fmt.totobj, nullptr, y, height);
    /* Show scene totals if nothing is selected. */
    stats_row(style, params, col1, labels[VERTS], col2, stats_fmt.totvert, nullptr, y, height);
    stats_row(style, params, col1, labels[EDGES], col2, stats_fmt.totedge, nullptr, y, height);
    stats_row(style, params, col1, labels[FACES], col2, stats_fmt.totface, nullptr, y, height);
    stats_row(style, params, col1, labels[TRIS], col2, stats_fmt.tottri, nullptr, y, height);
    return;
  }
  else if (object_mode != OB_MODE_SCULPT_CURVES && !BKE_object_use_sculptsession(object_mode)) {
    /* No objects in scene. */
    stats_row(style, params, col1, labels[OBJ], col2, stats_fmt.totobj, nullptr, y, height);
    return;
  }

  if ((ob) && ob->type == OB_GREASE_PENCIL) {
    stats_row(style, params, col1, labels[LAYERS], col2, stats_fmt.totgplayer, nullptr, y, height);
    stats_row(style, params, col1, labels[FRAMES], col2, stats_fmt.totgpframe, nullptr, y, height);
    stats_row(
        style, params, col1, labels[STROKES], col2, stats_fmt.totgpstroke, nullptr, y, height);
    stats_row(style, params, col1, labels[POINTS], col2, stats_fmt.totpoints, nullptr, y, height);
  }
  else if (ob && ob->mode == OB_MODE_EDIT) {
    if (ob->type == OB_MESH) {
      stats_row(style,
                params,
                col1,
                labels[VERTS],
                col2,
                stats_fmt.totvertsel,
                stats_fmt.totvert,
                y,
                height);
      stats_row(style,
                params,
                col1,
                labels[EDGES],
                col2,
                stats_fmt.totedgesel,
                stats_fmt.totedge,
                y,
                height);
      stats_row(style,
                params,
                col1,
                labels[FACES],
                col2,
                stats_fmt.totfacesel,
                stats_fmt.totface,
                y,
                height);
      stats_row(style, params, col1, labels[TRIS], col2, stats_fmt.tottri, nullptr, y, height);
    }
    else if (ob->type == OB_ARMATURE) {
      stats_row(style,
                params,
                col1,
                labels[JOINTS],
                col2,
                stats_fmt.totvertsel,
                stats_fmt.totvert,
                y,
                height);
      stats_row(style,
                params,
                col1,
                labels[BONES],
                col2,
                stats_fmt.totbonesel,
                stats_fmt.totbone,
                y,
                height);
    }
    else if (ob->type == OB_POINTCLOUD) {
      stats_row(style,
                params,
                col1,
                labels[POINTS],
                col2,
                stats_fmt.totvertsel,
                stats_fmt.totpoints,
                y,
                height);
    }
    else if (ELEM(ob->type, OB_CURVES_LEGACY, OB_SURF, OB_CURVES)) {
      stats_row(style,
                params,
                col1,
                labels[POINTS],
                col2,
                stats_fmt.totpointsel,
                stats_fmt.totpoints,
                y,
                height);
      stats_row(style,
                params,
                col1,
                labels[CURVES],
                col2,
                stats_fmt.totcurvesel,
                stats_fmt.totcurves,
                y,
                height);
    }
    else if (ob->type != OB_FONT) {
      stats_row(style,
                params,
                col1,
                labels[VERTS],
                col2,
                stats_fmt.totvertsel,
                stats_fmt.totvert,
                y,
                height);
    }
  }
  else if (ob && BKE_object_use_sculptsession(object_mode)) {
    if (stats_is_object_dynamic_topology_sculpt(ob)) {
      stats_row(
          style, params, col1, labels[VERTS], col2, stats_fmt.totvertactive, nullptr, y, height);
      stats_row(
          style, params, col1, labels[TRIS], col2, stats_fmt.tottriactive, nullptr, y, height);
    }
    else {
      stats_row(
          style, params, col1, labels[VERTS], col2, stats_fmt.totvertactive, nullptr, y, height);
      stats_row(
          style, params, col1, labels[FACES], col2, stats_fmt.totfaceactive, nullptr, y, height);
    }
  }
  else if (ob && (object_mode & OB_MODE_SCULPT_CURVES)) {
    stats_row(
        style, params, col1, labels[VERTS], col2, stats_fmt.totvertactive, nullptr, y, height);
  }
  else if (ob && (object_mode & OB_MODE_POSE)) {
    stats_row(style,
              params,
              col1,
              labels[BONES],
              col2,
              stats_fmt.totbonesel,
              stats_fmt.totbone,
              y,
              height);
  }
  else if ((ob) && (ob->type == OB_LAMP)) {
    stats_row(style,
              params,
              col1,
              labels[LIGHTS],
              col2,
              stats_fmt.totlampsel,
              stats_fmt.totlamp,
              y,
              height);
  }
  else if ((object_mode == OB_MODE_OBJECT) && ob && ELEM(ob->type, OB_MESH, OB_FONT)) {
    /* Object mode with the active object a mesh or text object. */
    stats_row(style,
              params,
              col1,
              labels[VERTS],
              col2,
              stats_fmt.totvertsel,
              stats_fmt.totvert,
              y,
              height);
    stats_row(style,
              params,
              col1,
              labels[EDGES],
              col2,
              stats_fmt.totedgesel,
              stats_fmt.totedge,
              y,
              height);
    stats_row(style,
              params,
              col1,
              labels[FACES],
              col2,
              stats_fmt.totfacesel,
              stats_fmt.totface,
              y,
              height);
    stats_row(
        style, params, col1, labels[TRIS], col2, stats_fmt.tottrisel, stats_fmt.tottri, y, height);
  }
}

}  // namespace blender
