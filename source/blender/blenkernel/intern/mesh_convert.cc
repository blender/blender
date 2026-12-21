/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#include "CLG_log.h"

#include "MEM_guardedalloc.h"

#include "DNA_curve_types.h"
#include "DNA_key_types.h"
#include "DNA_material_types.h"
#include "DNA_object_types.h"
#include "DNA_pointcloud_types.h"
#include "DNA_scene_types.h"

#include "BLI_index_range.hh"
#include "BLI_listbase.hh"
#include "BLI_math_base.hh"
#include "BLI_span.hh"
#include "BLI_string.hh"
#include "BLI_utildefines.hh"

#include "BLT_translation.hh"

#include "BKE_curves.hh"
#include "BKE_deform.hh"
#include "BKE_displist.h"
#include "BKE_editmesh.hh"
#include "BKE_geometry_set.hh"
#include "BKE_geometry_set_instances.hh"
#include "BKE_key.hh"
#include "BKE_lib_id.hh"
#include "BKE_lib_query.hh"
#include "BKE_main.hh"
#include "BKE_material.hh"
#include "BKE_mball.hh"
#include "BKE_mesh.hh"
#include "BKE_mesh_edges.hh"
#include "BKE_mesh_runtime.hh"
#include "BKE_mesh_wrapper.hh"
#include "BKE_modifier.hh"
#include "BKE_object_types.hh"
/* these 2 are only used by conversion functions */
#include "BKE_curve.hh"
/* -- */
#include "BKE_object.hh"
/* -- */
#include "BKE_pointcloud.hh"

#include "BKE_curve_to_mesh.hh"

#include "DEG_depsgraph.hh"
#include "DEG_depsgraph_query.hh"

namespace blender {

static CLG_LogRef LOG = {"geom.mesh.convert"};

static Mesh *mesh_nurbs_displist_to_mesh(const Curve *cu, const ListBaseT<DispList> *dispbase)
{
  using namespace blender::bke;
  int a, b, ofs;
  const bool conv_polys = (
      /* 2D polys are filled with #DispList.type == #DL_INDEX3. */
      (CU_DO_2DFILL(cu) == false) ||
      /* surf polys are never filled */
      (cu->ob_type == OB_SURF));

  /* count */
  int totvert = 0;
  int totedge = 0;
  int faces_num = 0;
  int totloop = 0;
  for (const DispList &dl : *dispbase) {
    if (dl.type == DL_SEGM) {
      totvert += dl.parts * dl.nr;
      totedge += dl.parts * (dl.nr - 1);
    }
    else if (dl.type == DL_POLY) {
      if (conv_polys) {
        totvert += dl.parts * dl.nr;
        totedge += dl.parts * dl.nr;
      }
    }
    else if (dl.type == DL_SURF) {
      if (dl.parts != 0) {
        int tot;
        totvert += dl.parts * dl.nr;
        tot = (((dl.flag & DL_CYCL_U) ? 1 : 0) + (dl.nr - 1)) *
              (((dl.flag & DL_CYCL_V) ? 1 : 0) + (dl.parts - 1));
        faces_num += tot;
        totloop += tot * 4;
      }
    }
    else if (dl.type == DL_INDEX3) {
      int tot;
      totvert += dl.nr;
      tot = dl.parts;
      faces_num += tot;
      totloop += tot * 3;
    }
  }

  if (totvert == 0) {
    return BKE_mesh_new_nomain(0, 0, 0, 0);
  }

  Mesh *mesh = BKE_mesh_new_nomain(totvert, totedge, faces_num, totloop);
  MutableSpan<float3> positions = mesh->vert_positions_for_write();
  MutableSpan<int2> edges = mesh->edges_for_write();
  MutableSpan<int> face_offsets = mesh->face_offsets_for_write();
  MutableSpan<int> corner_verts = mesh->corner_verts_for_write();

  MutableAttributeAccessor attributes = mesh->attributes_for_write();
  SpanAttributeWriter<int> material_indices = attributes.ensure_for_write_only_span<int>(
      "material_index", AttrDomain::Face);
  SpanAttributeWriter<bool> sharp_faces = attributes.ensure_for_write_span<bool>("sharp_face",
                                                                                 AttrDomain::Face);
  const StringRef uv_name = DATA_("UVMap");
  SpanAttributeWriter<float2> uv_attribute = attributes.ensure_for_write_span<float2>(
      uv_name, AttrDomain::Corner);
  mesh->uv_maps_active_set(uv_name);
  mesh->uv_maps_default_set(uv_name);
  MutableSpan<float2> uv_map = uv_attribute.span;

  int dst_vert = 0;
  int dst_edge = 0;
  int dst_poly = 0;
  int dst_loop = 0;
  for (const DispList &dl : *dispbase) {
    const bool is_smooth = (dl.rt & CU_SMOOTH) != 0;

    if (dl.type == DL_SEGM) {
      const int startvert = dst_vert;
      a = dl.parts * dl.nr;
      const float *data = dl.verts;
      while (a--) {
        copy_v3_v3(positions[dst_vert], data);
        data += 3;
        dst_vert++;
      }

      for (a = 0; a < dl.parts; a++) {
        ofs = a * dl.nr;
        for (b = 1; b < dl.nr; b++) {
          edges[dst_edge][0] = startvert + ofs + b - 1;
          edges[dst_edge][1] = startvert + ofs + b;

          dst_edge++;
        }
      }
    }
    else if (dl.type == DL_POLY) {
      if (conv_polys) {
        const int startvert = dst_vert;
        a = dl.parts * dl.nr;
        const float *data = dl.verts;
        while (a--) {
          copy_v3_v3(positions[dst_vert], data);
          data += 3;
          dst_vert++;
        }

        for (a = 0; a < dl.parts; a++) {
          ofs = a * dl.nr;
          for (b = 0; b < dl.nr; b++) {
            edges[dst_edge][0] = startvert + ofs + b;
            if (b == dl.nr - 1) {
              edges[dst_edge][1] = startvert + ofs;
            }
            else {
              edges[dst_edge][1] = startvert + ofs + b + 1;
            }
            dst_edge++;
          }
        }
      }
    }
    else if (dl.type == DL_INDEX3) {
      const int startvert = dst_vert;
      a = dl.nr;
      const float *data = dl.verts;
      while (a--) {
        copy_v3_v3(positions[dst_vert], data);
        data += 3;
        dst_vert++;
      }

      a = dl.parts;
      const int *index = dl.index;
      while (a--) {
        corner_verts[dst_loop + 0] = startvert + index[0];
        corner_verts[dst_loop + 1] = startvert + index[2];
        corner_verts[dst_loop + 2] = startvert + index[1];
        face_offsets[dst_poly] = dst_loop;
        material_indices.span[dst_poly] = dl.col;

        for (int i = 0; i < 3; i++) {
          uv_map[dst_loop + i][0] = (corner_verts[dst_loop + i] - startvert) / float(dl.nr - 1);
          uv_map[dst_loop + i][1] = 0.0f;
        }

        sharp_faces.span[dst_poly] = !is_smooth;
        dst_poly++;
        dst_loop += 3;
        index += 3;
      }
    }
    else if (dl.type == DL_SURF) {
      const int startvert = dst_vert;
      a = dl.parts * dl.nr;
      const float *data = dl.verts;
      while (a--) {
        copy_v3_v3(positions[dst_vert], data);
        data += 3;
        dst_vert++;
      }

      for (a = 0; a < dl.parts; a++) {

        if ((dl.flag & DL_CYCL_V) == 0 && a == dl.parts - 1) {
          break;
        }

        int p1, p2, p3, p4;
        if (dl.flag & DL_CYCL_U) {    /* p2 -> p1 -> */
          p1 = startvert + dl.nr * a; /* p4 -> p3 -> */
          p2 = p1 + dl.nr - 1;        /* -----> next row */
          p3 = p1 + dl.nr;
          p4 = p2 + dl.nr;
          b = 0;
        }
        else {
          p2 = startvert + dl.nr * a;
          p1 = p2 + 1;
          p4 = p2 + dl.nr;
          p3 = p1 + dl.nr;
          b = 1;
        }
        if ((dl.flag & DL_CYCL_V) && a == dl.parts - 1) {
          p3 -= dl.parts * dl.nr;
          p4 -= dl.parts * dl.nr;
        }

        for (; b < dl.nr; b++) {
          corner_verts[dst_loop + 0] = p1;
          corner_verts[dst_loop + 1] = p3;
          corner_verts[dst_loop + 2] = p4;
          corner_verts[dst_loop + 3] = p2;
          face_offsets[dst_poly] = dst_loop;
          material_indices.span[dst_poly] = dl.col;

          int orco_sizeu = dl.nr - 1;
          int orco_sizev = dl.parts - 1;

          /* exception as handled in convertblender.c too */
          if (dl.flag & DL_CYCL_U) {
            orco_sizeu++;
            if (dl.flag & DL_CYCL_V) {
              orco_sizev++;
            }
          }
          else if (dl.flag & DL_CYCL_V) {
            orco_sizev++;
          }

          for (int i = 0; i < 4; i++) {
            /* find uv based on vertex index into grid array */
            int v = corner_verts[dst_loop + i] - startvert;

            uv_map[dst_loop + i][0] = (v / dl.nr) / float(orco_sizev);
            uv_map[dst_loop + i][1] = (v % dl.nr) / float(orco_sizeu);

            /* cyclic correction */
            if (ELEM(i, 1, 2) && uv_map[dst_loop + i][0] == 0.0f) {
              uv_map[dst_loop + i][0] = 1.0f;
            }
            if (ELEM(i, 0, 1) && uv_map[dst_loop + i][1] == 0.0f) {
              uv_map[dst_loop + i][1] = 1.0f;
            }
          }

          sharp_faces.span[dst_poly] = !is_smooth;
          dst_poly++;
          dst_loop += 4;

          p4 = p3;
          p3++;
          p2 = p1;
          p1++;
        }
      }
    }
  }

  if (faces_num) {
    mesh_calc_edges(*mesh, true, false);
  }

  material_indices.finish();
  sharp_faces.finish();
  uv_attribute.finish();

  return mesh;
}

/**
 * Copy evaluated texture space from curve to mesh.
 *
 * \note We disable auto texture space feature since that will cause texture space to evaluate
 * differently for curve and mesh, since curves use control points and handles to calculate the
 * bounding box, and mesh uses the tessellated curve.
 */
static void mesh_copy_texture_space_from_curve_type(const Curve *cu, Mesh *mesh)
{
  mesh->texspace_flag = eMesh_TexSpaceFlag(cu->texspace_flag & ~CU_TEXSPACE_FLAG_AUTO);
  copy_v3_v3(mesh->texspace_location, cu->texspace_location);
  copy_v3_v3(mesh->texspace_size, cu->texspace_size);
  BKE_mesh_texspace_calc(mesh);
}

Mesh *BKE_mesh_new_nomain_from_curve_displist(const Object *ob,
                                              const ListBaseT<DispList> *dispbase)
{
  const Curve *cu = id_cast<const Curve *>(ob->data);

  Mesh *mesh = mesh_nurbs_displist_to_mesh(cu, dispbase);
  mesh_copy_texture_space_from_curve_type(cu, mesh);
  mesh->mat = MEM_dupalloc(cu->mat);
  mesh->totcol = cu->totcol;

  return mesh;
}

Mesh *BKE_mesh_new_nomain_from_curve(const Object *ob)
{
  ListBaseT<DispList> disp = {nullptr, nullptr};

  if (ob->runtime->curve_cache) {
    disp = ob->runtime->curve_cache->disp;
  }

  return BKE_mesh_new_nomain_from_curve_displist(ob, &disp);
}

struct EdgeLink {
  EdgeLink *next, *prev;
  const void *edge;
};

struct VertLink {
  Link *next, *prev;
  uint index;
};

static void prependPolyLineVert(ListBaseT<VertLink> *lb, uint index)
{
  VertLink *vl = MEM_new_zeroed<VertLink>("VertLink");
  vl->index = index;
  BLI_addhead(lb, vl);
}

static void appendPolyLineVert(ListBaseT<VertLink> *lb, uint index)
{
  VertLink *vl = MEM_new_zeroed<VertLink>("VertLink");
  vl->index = index;
  BLI_addtail(lb, vl);
}

void BKE_mesh_to_curve_nurblist(const Mesh *mesh,
                                ListBaseT<Nurb> *nurblist,
                                const int edge_users_test)
{
  const Span<float3> positions = mesh->vert_positions();
  const Span<int2> mesh_edges = mesh->edges();
  const OffsetIndices polys = mesh->faces();
  const Span<int> corner_edges = mesh->corner_edges();

  /* only to detect edge polylines */
  int *edge_users;

  ListBaseT<EdgeLink> edges = {nullptr, nullptr};

  /* get boundary edges */
  edge_users = MEM_new_array_zeroed<int>(mesh_edges.size(), __func__);
  for (const int i : polys.index_range()) {
    for (const int edge : corner_edges.slice(polys[i])) {
      edge_users[edge]++;
    }
  }

  /* create edges from all faces (so as to find edges not in any faces) */
  for (const int i : mesh_edges.index_range()) {
    if (edge_users[i] == edge_users_test) {
      EdgeLink *edl = MEM_new_zeroed<EdgeLink>("EdgeLink");
      edl->edge = &mesh_edges[i];

      BLI_addtail(&edges, edl);
    }
  }
  MEM_delete(edge_users);

  if (edges.first()) {
    while (edges.first()) {
      /* each iteration find a polyline and add this as a nurbs poly spline */

      ListBaseT<VertLink> polyline = {nullptr, nullptr}; /* store a list of VertLink's */
      bool closed = false;
      int faces_num = 0;
      int2 &edge_current = *static_cast<int2 *>(const_cast<void *>((edges.last())->edge));
      uint startVert = edge_current[0];
      uint endVert = edge_current[1];
      bool ok = true;

      appendPolyLineVert(&polyline, startVert);
      faces_num++;
      appendPolyLineVert(&polyline, endVert);
      faces_num++;
      BLI_freelinkN(&edges, edges.last());

      while (ok) { /* while connected edges are found... */
        EdgeLink *edl = edges.last();
        ok = false;
        while (edl) {
          EdgeLink *edl_prev = edl->prev;

          const int2 &edge = *static_cast<int2 *>(const_cast<void *>(edl->edge));

          if (edge[0] == endVert) {
            endVert = edge[1];
            appendPolyLineVert(&polyline, endVert);
            faces_num++;
            BLI_freelinkN(&edges, edl);
            ok = true;
          }
          else if (edge[1] == endVert) {
            endVert = edge[0];
            appendPolyLineVert(&polyline, endVert);
            faces_num++;
            BLI_freelinkN(&edges, edl);
            ok = true;
          }
          else if (edge[0] == startVert) {
            startVert = edge[1];
            prependPolyLineVert(&polyline, startVert);
            faces_num++;
            BLI_freelinkN(&edges, edl);
            ok = true;
          }
          else if (edge[1] == startVert) {
            startVert = edge[0];
            prependPolyLineVert(&polyline, startVert);
            faces_num++;
            BLI_freelinkN(&edges, edl);
            ok = true;
          }

          edl = edl_prev;
        }
      }

      /* Now we have a polyline, make into a curve */
      if (startVert == endVert) {
        BLI_freelinkN(&polyline, polyline.last());
        faces_num--;
        closed = true;
      }

      /* --- nurbs --- */
      {
        Nurb *nu;
        BPoint *bp;
        VertLink *vl;

        /* create new 'nurb' within the curve */
        nu = MEM_new<Nurb>(__func__);

        nu->pntsu = faces_num;
        nu->pntsv = 1;
        nu->orderu = 4;
        nu->flagu = CU_NURB_ENDPOINT | (closed ? CU_NURB_CYCLIC : eNurbKnotFlag{}); /* endpoint */
        nu->resolu = 12;

        nu->bp = MEM_new_array_zeroed<BPoint>(faces_num, "bpoints");

        /* add points */
        vl = polyline.first();
        int i;
        for (i = 0, bp = nu->bp; i < faces_num;
             i++, bp++, vl = reinterpret_cast<VertLink *>(vl->next))
        {
          copy_v3_v3(bp->vec, positions[vl->index]);
          bp->f1 = SELECT;
          bp->radius = bp->weight = 1.0;
        }
        polyline.free_no_destruct();

        /* add nurb to curve */
        BLI_addtail(nurblist, nu);
      }
      /* --- done with nurbs --- */
    }
  }
}

void BKE_mesh_to_curve(Main *bmain, Depsgraph *depsgraph, Scene * /*scene*/, Object *ob)
{
  const Object *ob_eval = DEG_get_evaluated(depsgraph, ob);
  if (!ob_eval) {
    return;
  }
  Mesh *mesh_eval = BKE_object_get_evaluated_mesh(ob_eval);
  if (!mesh_eval) {
    return;
  }
  BKE_mesh_wrapper_ensure_mdata(mesh_eval);

  ListBaseT<Nurb> nurblist = {nullptr, nullptr};

  BKE_mesh_to_curve_nurblist(mesh_eval, &nurblist, 0);
  BKE_mesh_to_curve_nurblist(mesh_eval, &nurblist, 1);

  if (nurblist.first()) {
    Curve *cu = BKE_curve_add(bmain, ob->id.name + 2, OB_CURVES_LEGACY);
    cu->flag |= CU_3D;

    cu->nurb = nurblist;

    id_us_min(&(id_cast<Mesh *>(ob->data))->id);
    ob->data = id_cast<ID *>(cu);
    ob->type = OB_CURVES_LEGACY;

    BKE_object_free_derived_caches(ob);
  }
}

void BKE_mesh_to_pointcloud(Main *bmain, Depsgraph *depsgraph, Scene * /*scene*/, Object *ob)
{
  using namespace blender::bke;
  BLI_assert(ob->type == OB_MESH);
  const Object *ob_eval = DEG_get_evaluated(depsgraph, ob);
  if (!ob_eval) {
    return;
  }
  Mesh *mesh_eval = BKE_object_get_evaluated_mesh(ob_eval);
  if (!mesh_eval) {
    return;
  }

  BKE_mesh_wrapper_ensure_mdata(mesh_eval);
  PointCloud *pointcloud = BKE_pointcloud_add(bmain, ob->id.name + 2);
  pointcloud->totpoint = mesh_eval->verts_num;

  const AttributeAccessor src_attributes = mesh_eval->attributes();
  MutableAttributeAccessor dst_attributes = pointcloud->attributes_for_write();
  copy_attributes(src_attributes,
                  AttrDomain::Point,
                  AttrDomain::Point,
                  attribute_filter_from_skip_ref({".select_vert", ".select_edge", ".select_poly"}),
                  dst_attributes);

  if (const GAttributeReader src = src_attributes.lookup(".select_vert")) {
    const AttrType type = cpp_type_to_attribute_type(src.varray.type());
    if (src.sharing_info && src.varray.is_span()) {
      const bke::AttributeInitShared init(src.varray.get_internal_span().data(),
                                          *src.sharing_info);
      dst_attributes.add(".selection", AttrDomain::Point, type, init);
    }
    else {
      dst_attributes.add(".selection", AttrDomain::Point, type, AttributeInitVArray(src.varray));
    }
  }

  BKE_id_materials_copy(bmain, ob->data, id_cast<ID *>(pointcloud));

  id_us_min(&(id_cast<Mesh *>(ob->data))->id);
  ob->data = id_cast<ID *>(pointcloud);
  ob->type = OB_POINTCLOUD;

  BKE_object_free_derived_caches(ob);
}

void BKE_pointcloud_to_mesh(Main *bmain, Depsgraph *depsgraph, Scene * /*scene*/, Object *ob)
{
  using namespace blender::bke;
  BLI_assert(ob->type == OB_POINTCLOUD);

  const Object *ob_eval = DEG_get_evaluated(depsgraph, ob);
  const GeometrySet geometry = object_get_evaluated_geometry_set(*ob_eval);

  Mesh *mesh = BKE_mesh_add(bmain, ob->id.name + 2);
  if (const PointCloud *points = geometry.get_pointcloud()) {
    mesh->verts_num = points->totpoint;
    const AttributeAccessor src_attributes = points->attributes();
    MutableAttributeAccessor dst_attributes = mesh->attributes_for_write();
    copy_attributes(src_attributes,
                    AttrDomain::Point,
                    AttrDomain::Point,
                    attribute_filter_from_skip_ref({".selection"}),
                    dst_attributes);

    if (const GAttributeReader src = src_attributes.lookup(".selection")) {
      const AttrType type = cpp_type_to_attribute_type(src.varray.type());
      if (src.sharing_info && src.varray.is_span()) {
        const bke::AttributeInitShared init(src.varray.get_internal_span().data(),
                                            *src.sharing_info);
        dst_attributes.add(".select_vert", AttrDomain::Point, type, init);
      }
      else {
        const AttributeInitVArray init(src.varray);
        dst_attributes.add(".select_vert", AttrDomain::Point, type, init);
      }
    }
  }

  BKE_id_materials_copy(bmain, ob->data, id_cast<ID *>(mesh));

  id_us_min(&(id_cast<PointCloud *>(ob->data))->id);
  ob->data = id_cast<ID *>(mesh);
  ob->type = OB_MESH;

  bke::mesh_ensure_active_uv_map(*mesh);

  BKE_object_free_derived_caches(ob);
}

/* Create a temporary object to be used for nurbs-to-mesh conversion. */
static Object *object_for_curve_to_mesh_create(const Object *object)
{
  const Curve *curve = id_cast<const Curve *>(object->data);

  /* Create a temporary object which can be evaluated and modified by generic
   * curve evaluation (hence the #LIB_ID_COPY_SET_COPIED_ON_WRITE flag). */
  Object *temp_object = id_cast<Object *>(BKE_id_copy_ex(
      nullptr, &object->id, nullptr, LIB_ID_COPY_LOCALIZE | LIB_ID_COPY_SET_COPIED_ON_WRITE));

  /* Remove all modifiers, since we don't want them to be applied. */
  BKE_object_free_modifiers(temp_object, LIB_ID_CREATE_NO_USER_REFCOUNT);

  /* Need to create copy of curve itself as well, since it will be changed by the curve evaluation
   * process. NOTE: Copies the data, but not the shape-keys. */
  temp_object->data = BKE_id_copy_ex(nullptr,
                                     static_cast<const ID *>(object->data),
                                     nullptr,
                                     LIB_ID_COPY_LOCALIZE | LIB_ID_COPY_SET_COPIED_ON_WRITE);
  Curve *temp_curve = id_cast<Curve *>(temp_object->data);

  /* Make sure texture space is calculated for a copy of curve, it will be used for the final
   * result. */
  BKE_curve_texspace_calc(temp_curve);

  /* Temporarily set edit so we get updates from edit mode, but also because for text data-blocks
   * copying it while in edit mode gives invalid data structures. */
  temp_curve->editfont = curve->editfont;
  temp_curve->editnurb = curve->editnurb;

  return temp_object;
}

static void object_for_curve_to_mesh_free(Object *temp_object)
{
  /* Clear edit mode pointers that were explicitly copied to the temporary curve. */
  ID *final_object_data = temp_object->data;
  if (GS(final_object_data->name) == ID_CU_LEGACY) {
    Curve &curve = *reinterpret_cast<Curve *>(final_object_data);
    curve.editfont = nullptr;
    curve.editnurb = nullptr;
  }

  /* Only free the final object data if it is *not* stored in the #data_eval field. This is still
   * necessary because #temp_object's data could be replaced by a #Curve data-block that isn't also
   * assigned to #data_eval. */
  const bool object_data_stored_in_data_eval = final_object_data ==
                                               temp_object->runtime->data_eval;

  BKE_id_free(nullptr, temp_object);
  if (!object_data_stored_in_data_eval) {
    BKE_id_free(nullptr, final_object_data);
  }
}

/**
 * Populate `object->runtime->curve_cache` which is then used to create the mesh.
 */
static void curve_to_mesh_eval_ensure(Object &object)
{
  BLI_assert(GS(object.data->name) == ID_CU_LEGACY);
  Curve &curve = *id_cast<Curve *>(object.data);
  /* Clear all modifiers for the bevel object.
   *
   * This is because they can not be reliably evaluated for an original object (at least because
   * the state of dependencies is not know).
   *
   * So we create temporary copy of the object which will use same data as the original bevel, but
   * will have no modifiers. */
  Object bevel_object = dna::shallow_zero_initialize();
  bke::ObjectRuntime bevel_runtime;
  if (curve.bevobj != nullptr) {
    bevel_object = dna::shallow_copy(*curve.bevobj);
    bevel_runtime = *curve.bevobj->runtime;
    bevel_object.runtime = &bevel_runtime;

    bevel_object.modifiers.clear_no_delete();
    BKE_object_runtime_reset(&bevel_object);
    curve.bevobj = &bevel_object;
  }

  /* Same thing for taper. */
  Object taper_object = dna::shallow_zero_initialize();
  bke::ObjectRuntime taper_runtime;
  if (curve.taperobj != nullptr) {
    taper_object = dna::shallow_copy(*curve.taperobj);
    taper_runtime = *curve.taperobj->runtime;
    taper_object.runtime = &taper_runtime;

    taper_object.modifiers.clear_no_delete();
    BKE_object_runtime_reset(&taper_object);
    curve.taperobj = &taper_object;
  }

  /* NOTE: We don't have dependency graph or scene here, so we pass nullptr. This is all fine since
   * they are only used for modifier stack, which we have explicitly disabled for all objects.
   *
   * TODO(sergey): This is a very fragile logic, but proper solution requires re-writing quite a
   * bit of internal functions (#BKE_mesh_nomain_to_mesh) and also Mesh From Curve operator.
   * Brecht says hold off with that. */
  BKE_displist_make_curveTypes(nullptr, nullptr, &object, true);

  if (bevel_object.runtime) {
    BKE_object_runtime_free_data(&bevel_object);
  }
  if (taper_object.runtime) {
    BKE_object_runtime_free_data(&taper_object);
  }
}

static const Curves *get_evaluated_curves_from_object(const Object *object)
{
  if (bke::GeometrySet *geometry_set_eval = object->runtime->geometry_set_eval) {
    return geometry_set_eval->get_curves();
  }
  return nullptr;
}

static Mesh *mesh_new_from_evaluated_curve_type_object(const Object *evaluated_object)
{
  if (const Mesh *mesh = BKE_object_get_evaluated_mesh(evaluated_object)) {
    return BKE_mesh_copy_for_eval(*mesh);
  }
  if (const Curves *curves = get_evaluated_curves_from_object(evaluated_object)) {
    return bke::curve_to_wire_mesh(curves->geometry.wrap());
  }
  return nullptr;
}

static Mesh *mesh_new_from_curve_type_object(const Object *object)
{
  /* If the object is evaluated, it should either have an evaluated mesh or curve data already.
   * The mesh can be duplicated, or the curve converted to wire mesh edges. */
  if (DEG_is_evaluated(object)) {
    return mesh_new_from_evaluated_curve_type_object(object);
  }

  /* Otherwise, create a temporary "fake" evaluated object and try again. This might have
   * different results, since in order to avoid having adverse affects to other original objects,
   * modifiers are cleared. An alternative would be to create a temporary depsgraph only for this
   * object and its dependencies. */
  Object *temp_object = object_for_curve_to_mesh_create(object);
  ID *temp_data = temp_object->data;
  curve_to_mesh_eval_ensure(*temp_object);

  /* If evaluating the curve replaced object data with different data, free the original data. */
  if (temp_data != temp_object->data) {
    if (GS(temp_data->name) == ID_CU_LEGACY) {
      /* Clear edit mode pointers that were explicitly copied to the temporary curve. */
      Curve *curve = reinterpret_cast<Curve *>(temp_data);
      curve->editfont = nullptr;
      curve->editnurb = nullptr;
    }
    BKE_id_free(nullptr, temp_data);
  }

  Mesh *mesh = mesh_new_from_evaluated_curve_type_object(temp_object);

  object_for_curve_to_mesh_free(temp_object);

  return mesh;
}

static Mesh *mesh_new_from_mball_object(Object *object)
{
  /* NOTE: We can only create mesh for a polygonized meta ball. This figures out all original meta
   * balls and all evaluated child meta balls (since polygonization is only stored in the mother
   * ball).
   *
   * Create empty mesh so script-authors don't run into None objects. */
  if (!DEG_is_evaluated(object)) {
    return BKE_id_new_nomain<Mesh>((object->data)->name + 2);
  }

  const Mesh *mesh_eval = BKE_object_get_evaluated_mesh(object);
  if (mesh_eval == nullptr) {
    return BKE_id_new_nomain<Mesh>((object->data)->name + 2);
  }

  return BKE_mesh_copy_for_eval(*mesh_eval);
}

static Mesh *mesh_new_from_mesh(Object *object, const Mesh *mesh, const bool ensure_subdivision)
{
  /* While we could copy this into the new mesh,
   * add the data to 'mesh' so future calls to this function don't need to re-convert the data. */
  if (mesh->runtime->wrapper_type == ME_WRAPPER_TYPE_BMESH) {
    BKE_mesh_wrapper_ensure_mdata(const_cast<Mesh *>(mesh));
  }
  else if (ensure_subdivision) {
    mesh = BKE_mesh_wrapper_ensure_subdivision(const_cast<Mesh *>(mesh));
  }

  Mesh *mesh_result = id_cast<Mesh *>(BKE_id_copy_ex(
      nullptr, &mesh->id, nullptr, LIB_ID_CREATE_NO_MAIN | LIB_ID_CREATE_NO_USER_REFCOUNT));
  /* NOTE: Materials should already be copied. */
  /* Copy original mesh name. This is because edit meshes might not have one properly set name. */
  STRNCPY(mesh_result->id.name, object->data->name);
  return mesh_result;
}

static Mesh *mesh_new_from_mesh_object_with_layers(Depsgraph *depsgraph,
                                                   Object *object,
                                                   const bool preserve_origindex,
                                                   const bool ensure_subdivision)
{
  if (DEG_is_original(object)) {
    return mesh_new_from_mesh(object, id_cast<Mesh *>(object->data), ensure_subdivision);
  }

  if (depsgraph == nullptr) {
    return nullptr;
  }

  Object object_for_eval = dna::shallow_copy(*object);
  bke::ObjectRuntime runtime = *object->runtime;
  object_for_eval.runtime = &runtime;

  if (object_for_eval.runtime->data_orig != nullptr) {
    object_for_eval.data = object_for_eval.runtime->data_orig;
  }

  Scene *scene = DEG_get_evaluated_scene(depsgraph);
  CustomData_MeshMasks mask = CD_MASK_MESH;
  if (preserve_origindex) {
    mask.vmask |= CD_MASK_ORIGINDEX;
    mask.emask |= CD_MASK_ORIGINDEX;
    mask.lmask |= CD_MASK_ORIGINDEX;
    mask.pmask |= CD_MASK_ORIGINDEX;
  }

  Mesh *result = bke::mesh_create_eval_final(depsgraph, scene, &object_for_eval, &mask);

  if (ensure_subdivision) {
    /* Returns a borrowed reference which is still owned by `result`.
     * Steal the reference from `result` which can then be freed. */
    Mesh *result_maybe_subdiv = BKE_mesh_wrapper_ensure_subdivision(result);
    if (result != result_maybe_subdiv) {
      /* Expected, but assert this is the case. */
      BLI_assert(result->runtime->mesh_eval == result_maybe_subdiv);
      if (result->runtime->mesh_eval == result_maybe_subdiv) {
        result->runtime->mesh_eval = nullptr;
        BKE_id_free(nullptr, result);
        result = result_maybe_subdiv;
        /* Don't inherit shape keys, they are not valid anymore.
         * See #mesh_build_data for why they are on the subdiv wrapper at all. */
        result->key = nullptr;
      }
    }
  }

  return result;
}

static Mesh *mesh_new_from_mesh_object(Depsgraph *depsgraph,
                                       Object *object,
                                       const bool preserve_all_data_layers,
                                       const bool preserve_origindex,
                                       const bool use_subdivision)
{
  /* This function tries to reevaluate the object from the original data. If the original object
   * was not a mesh object, this won't work because it uses mesh object evaluation which assumes
   * the type of the original object data. */
  if (!(object->runtime->data_orig && GS(object->runtime->data_orig->name) != ID_ME) &&
      (preserve_all_data_layers || preserve_origindex))
  {
    return mesh_new_from_mesh_object_with_layers(
        depsgraph, object, preserve_origindex, use_subdivision);
  }
  const Mesh *mesh_input = id_cast<const Mesh *>(object->data);
  /* If we are in edit mode, use evaluated mesh from edit structure, matching to what
   * viewport is using for visualization. */
  if (mesh_input->runtime->edit_mesh != nullptr) {
    if (const Mesh *editmesh_eval_final = BKE_object_get_editmesh_eval_final(object)) {
      mesh_input = editmesh_eval_final;
    }
  }
  return mesh_new_from_mesh(object, mesh_input, use_subdivision);
}

Mesh *BKE_mesh_new_from_object(Depsgraph *depsgraph,
                               Object *object,
                               const bool preserve_all_data_layers,
                               const bool preserve_origindex,
                               const bool ensure_subdivision)
{
  Mesh *new_mesh = nullptr;
  switch (object->type) {
    case OB_FONT:
    case OB_CURVES_LEGACY:
    case OB_SURF:
      new_mesh = mesh_new_from_curve_type_object(object);
      break;
    case OB_MBALL:
      new_mesh = mesh_new_from_mball_object(object);
      break;
    case OB_MESH:
      new_mesh = mesh_new_from_mesh_object(
          depsgraph, object, preserve_all_data_layers, preserve_origindex, ensure_subdivision);
      break;
    default:
      /* Object does not have geometry data. */
      return nullptr;
  }
  if (new_mesh == nullptr) {
    /* Happens in special cases like request of mesh for non-mother meta ball. */
    return nullptr;
  }

  /* The result must have 0 users, since it's just a mesh which is free-dangling data-block.
   * All the conversion functions are supposed to ensure mesh is not counted. */
  BLI_assert(new_mesh->id.us == 0);

  /* It is possible that mesh came from modifier stack evaluation, which preserves edit_mesh
   * pointer (which allows draw manager to access edit mesh when drawing). Normally this does
   * not cause ownership problems because evaluated object runtime is keeping track of the real
   * ownership.
   *
   * Here we are constructing a mesh which is supposed to be independent, which means no shared
   * ownership is allowed, so we make sure edit mesh is reset to nullptr (which is similar to as if
   * one duplicates the objects and applies all the modifiers). */
  new_mesh->runtime->edit_mesh = nullptr;

  /* Object slots overriding material. */
  if (new_mesh->mat != nullptr && object->matbits != nullptr) {
    const bool is_evaluated = DEG_is_evaluated(object);
    const int slots_num = math::min<int>(new_mesh->totcol, object->totcol);
    for (int i = 0; i < slots_num; i++) {
      if (object->matbits[i]) {
        new_mesh->mat[i] = is_evaluated ? BKE_object_material_get_eval(object, i + 1) :
                                          BKE_object_material_get(object, i + 1);
      }
    }
  }

  return new_mesh;
}

static int foreach_libblock_make_original_callback(LibraryIDLinkCallbackData *cb_data)
{
  ID **id_p = cb_data->id_pointer;
  if (*id_p == nullptr) {
    return IDWALK_RET_NOP;
  }
  *id_p = DEG_get_original(*id_p);

  return IDWALK_RET_NOP;
}

static int foreach_libblock_make_usercounts_callback(LibraryIDLinkCallbackData *cb_data)
{
  ID **id_p = cb_data->id_pointer;
  if (*id_p == nullptr) {
    return IDWALK_RET_NOP;
  }

  const LibraryForeachIDCallbackFlag cb_flag = cb_data->cb_flag;
  if (cb_flag & IDWALK_CB_USER) {
    id_us_plus(*id_p);
  }
  else if (cb_flag & IDWALK_CB_USER_ONE) {
    /* NOTE: in that context, that one should not be needed (since there should be at least already
     * one USER_ONE user of that ID), but better be consistent. */
    id_us_ensure_real(*id_p);
  }
  return IDWALK_RET_NOP;
}

Mesh *BKE_mesh_new_from_object_to_bmain(Main *bmain,
                                        Depsgraph *depsgraph,
                                        Object *object,
                                        bool preserve_all_data_layers)
{
  BLI_assert(ELEM(object->type, OB_FONT, OB_CURVES_LEGACY, OB_SURF, OB_MBALL, OB_MESH));

  Mesh *mesh = BKE_mesh_new_from_object(depsgraph, object, preserve_all_data_layers, false, true);
  if (mesh == nullptr) {
    /* Unable to convert the object to a mesh, return an empty one. */
    Mesh *mesh_in_bmain = BKE_mesh_add(bmain, (object->data)->name + 2);
    id_us_min(&mesh_in_bmain->id);
    return mesh_in_bmain;
  }

  /* Make sure mesh only points to original data-blocks. Also increase user count of materials and
   * other possibly referenced data-blocks.
   *
   * Changing to original data-blocks is required to have bmain in a consistent state, where
   * everything is only allowed to reference original data-blocks.
   *
   * Note that user-count updates have to be done *after* the mesh has been transferred to Main
   * database (since doing reference-counting on non-Main IDs is forbidden). */
  BKE_library_foreach_ID_link(
      nullptr, &mesh->id, foreach_libblock_make_original_callback, nullptr, IDWALK_NOP);

  /* Add the mesh to 'bmain'. We do it in a bit longer way since there is no simple and clear way
   * of adding existing data-blocks to the 'bmain'. So we create new empty mesh (which guarantees
   * all the naming and order and flags) and move the temporary mesh in place there. */
  Mesh *mesh_in_bmain = BKE_mesh_add(bmain, mesh->id.name + 2);

  /* NOTE: BKE_mesh_nomain_to_mesh() does not copy materials and instead preserves them in the
   * destination mesh. So we "steal" materials before calling it.
   *
   * TODO(sergey): We really ought to have a function which gets an ID and accepts it into #Main.
   */
  mesh_in_bmain->mat = mesh->mat;
  mesh_in_bmain->totcol = mesh->totcol;
  mesh->mat = nullptr;

  BKE_mesh_nomain_to_mesh(mesh, mesh_in_bmain, nullptr);

  /* Anonymous attributes shouldn't exist on original data. */
  mesh_in_bmain->attributes_for_write().remove_anonymous();

  /* User-count is required because so far mesh was in a limbo, where library management does
   * not perform any user management (i.e. copy of a mesh will not increase users of materials). */
  BKE_library_foreach_ID_link(
      nullptr, &mesh_in_bmain->id, foreach_libblock_make_usercounts_callback, nullptr, IDWALK_NOP);

  /* Make sure user count from BKE_mesh_add() is the one we expect here and bring it down to 0. */
  BLI_assert(mesh_in_bmain->id.us == 1);
  id_us_min(&mesh_in_bmain->id);

  return mesh_in_bmain;
}

static void copy_loose_vert_hint(const Mesh &src, Mesh &dst)
{
  const auto &src_cache = src.runtime->loose_verts_cache;
  if (src_cache.is_cached() && src_cache.data().mask.is_empty()) {
    dst.tag_loose_verts_none();
  }
}

static void copy_loose_edge_hint(const Mesh &src, Mesh &dst)
{
  const auto &src_cache = src.runtime->loose_edges_cache;
  if (src_cache.is_cached() && src_cache.data().mask.is_empty()) {
    dst.tag_loose_edges_none();
  }
}

static void copy_overlapping_hint(const Mesh &src, Mesh &dst)
{
  if (src.no_overlapping_topology()) {
    dst.tag_overlapping_none();
  }
}

static KeyBlock *keyblock_ensure_from_uid(Key &key, const int uid, const StringRefNull name)
{
  if (KeyBlock *kb = BKE_keyblock_find_uid(&key, uid)) {
    return kb;
  }
  KeyBlock *kb = BKE_keyblock_add(&key, name.c_str());
  kb->uid = uid;
  return kb;
}

static int find_object_active_key_uid(const Key &key, const Object &object)
{
  const int active_kb_index = object.shapenr - 1;
  const KeyBlock *kb = static_cast<const KeyBlock *>(BLI_findlink(&key.block, active_kb_index));
  if (!kb) {
    CLOG_ERROR(&LOG, "Could not find object's active shapekey %d", active_kb_index);
    return -1;
  }
  return kb->uid;
}

static void move_shapekey_layers_to_keyblocks(const Mesh &mesh,
                                              const CustomData &custom_data,
                                              Key &key_dst,
                                              const int actshape_uid)
{
  using namespace blender::bke;
  for (const int i : IndexRange(CustomData_number_of_layers(&custom_data, CD_SHAPEKEY))) {
    const int layer_index = CustomData_get_layer_index_n(&custom_data, CD_SHAPEKEY, i);
    const CustomDataLayer &layer = custom_data.layers[layer_index];

    KeyBlock *kb = keyblock_ensure_from_uid(key_dst, layer.uid, layer.name);
    MEM_delete(static_cast<float3 *>(kb->data));

    kb->totelem = mesh.verts_num;
    kb->data = MEM_new_array_uninitialized<float3>(size_t(kb->totelem), __func__);
    MutableSpan<float3> kb_coords(static_cast<float3 *>(kb->data), kb->totelem);
    if (kb->uid == actshape_uid) {
      mesh.attributes().lookup<float3>("position").varray.materialize(kb_coords);
    }
    else {
      kb_coords.copy_from({static_cast<const float3 *>(layer.data), mesh.verts_num});
    }
  }

  for (KeyBlock &kb : key_dst.block) {
    if (kb.totelem != mesh.verts_num) {
      MEM_delete(static_cast<float3 *>(kb.data));
      kb.totelem = mesh.verts_num;
      kb.data = MEM_new_array_zeroed<float3>(kb.totelem, __func__);
      CLOG_ERROR(&LOG, "Data for shape key '%s' on mesh missing from evaluated mesh ", kb.name);
    }
  }
}

void BKE_mesh_nomain_to_mesh(Mesh *mesh_src, Mesh *mesh_dst, Object *ob, bool process_shape_keys)
{
  using namespace blender::bke;
  BLI_assert(mesh_src->id.tag & ID_TAG_NO_MAIN);
  if (ob) {
    BLI_assert(id_cast<ID *>(mesh_dst) == ob->data);
  }

  const bool verts_num_changed = mesh_dst->verts_num != mesh_src->verts_num;

  BKE_mesh_clear_geometry_and_metadata(mesh_dst);

  mesh_dst->verts_num = mesh_src->verts_num;
  mesh_dst->edges_num = mesh_src->edges_num;
  mesh_dst->faces_num = mesh_src->faces_num;
  mesh_dst->corners_num = mesh_src->corners_num;

  /* Using #CD_MASK_MESH ensures that only data that should exist in Main meshes is moved. */
  const CustomData_MeshMasks mask = CD_MASK_MESH;
  mesh_dst->attribute_storage.wrap() = std::move(mesh_src->attribute_storage.wrap());
  CustomData_init_from(
      &mesh_src->vert_data, &mesh_dst->vert_data, mask.vmask, mesh_src->verts_num);
  CustomData_init_from(
      &mesh_src->edge_data, &mesh_dst->edge_data, mask.emask, mesh_src->edges_num);
  CustomData_init_from(
      &mesh_src->face_data, &mesh_dst->face_data, mask.pmask, mesh_src->faces_num);
  CustomData_init_from(
      &mesh_src->corner_data, &mesh_dst->corner_data, mask.lmask, mesh_src->corners_num);
  std::swap(mesh_dst->face_offset_indices, mesh_src->face_offset_indices);
  std::swap(mesh_dst->runtime->face_offsets_sharing_info,
            mesh_src->runtime->face_offsets_sharing_info);

  /* Make sure attribute names are moved. */
  std::swap(mesh_dst->active_color_attribute, mesh_src->active_color_attribute);
  std::swap(mesh_dst->default_color_attribute, mesh_src->default_color_attribute);
  std::swap(mesh_dst->active_uv_map_attribute, mesh_src->active_uv_map_attribute);
  std::swap(mesh_dst->stencil_uv_map_attribute, mesh_src->stencil_uv_map_attribute);
  std::swap(mesh_dst->clone_uv_map_attribute, mesh_src->clone_uv_map_attribute);
  std::swap(mesh_dst->default_uv_map_attribute, mesh_src->default_uv_map_attribute);
  std::swap(mesh_dst->vertex_group_names, mesh_src->vertex_group_names);
  mesh_dst->mselect = std::exchange(mesh_src->mselect, nullptr);
  mesh_dst->totselect = std::exchange(mesh_src->totselect, 0);
  mesh_validate_selection_history(*mesh_dst);

  BKE_mesh_copy_parameters(mesh_dst, mesh_src);
  mesh_dst->act_face = IndexRange(mesh_src->faces_num).contains(mesh_src->act_face) ?
                           mesh_src->act_face :
                           -1;

  /* For original meshes, shape key data is stored in the #Key data-block, so it
   * must be moved from the storage in #CustomData layers used for evaluation. */
  if (process_shape_keys) {
    if (Key *key_dst = mesh_dst->key) {
      if (CustomData_has_layer(&mesh_src->vert_data, CD_SHAPEKEY)) {
        /* If no object, set to -1 so we don't mess up any shapekey layers. */
        const int uid_active = ob ? find_object_active_key_uid(*key_dst, *ob) : -1;
        move_shapekey_layers_to_keyblocks(*mesh_dst, mesh_src->vert_data, *key_dst, uid_active);
      }
      else if (verts_num_changed) {
        CLOG_WARN(&LOG, "Shape key data lost when replacing mesh '%s' in Main", mesh_src->id.name);
        id_us_min(&mesh_dst->key->id);
        mesh_dst->key = nullptr;
      }
    }
  }

  /* Caches can have a large memory impact and aren't necessarily used, so don't indiscriminately
   * store all of them in the #Main data-base mesh. However, some caches are quite small and
   * copying them is "free" relative to how much work would be required if the data was needed. */
  copy_loose_vert_hint(*mesh_src, *mesh_dst);
  copy_loose_edge_hint(*mesh_src, *mesh_dst);
  copy_overlapping_hint(*mesh_src, *mesh_dst);

  BKE_id_free(nullptr, mesh_src);
}

void BKE_mesh_nomain_to_meshkey(Mesh *mesh_src, Mesh *mesh_dst, KeyBlock *kb)
{
  BLI_assert(mesh_src->id.tag & ID_TAG_NO_MAIN);

  const int totvert = mesh_src->verts_num;

  if (totvert == 0 || mesh_dst->verts_num == 0 || mesh_dst->verts_num != totvert) {
    return;
  }

  if (kb->data) {
    MEM_delete(static_cast<float3 *>(kb->data));
  }
  kb->data = MEM_new_array_uninitialized<float3>(size_t(mesh_dst->verts_num), "kb->data");
  kb->totelem = totvert;
  MutableSpan(static_cast<float3 *>(kb->data), kb->totelem).copy_from(mesh_src->vert_positions());
}

}  // namespace blender
