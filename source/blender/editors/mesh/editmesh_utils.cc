/* SPDX-FileCopyrightText: 2004 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edmesh
 */

#include <algorithm>
#include <optional>

#include "MEM_guardedalloc.h"

#include "DNA_key_types.h"
#include "DNA_mesh_types.h"
#include "DNA_object_types.h"

#include "BLI_array.hh"
#include "BLI_index_mask.hh"
#include "BLI_kdtree_new.hh"
#include "BLI_listbase.hh"
#include "BLI_math_matrix_c.hh"
#include "BLI_math_vector_c.hh"

#include "BKE_attribute.h"
#include "BKE_context.hh"
#include "BKE_customdata.hh"
#include "BKE_editmesh.hh"
#include "BKE_editmesh_bvh.hh"
#include "BKE_layer.hh"
#include "BKE_mesh.hh"
#include "BKE_mesh_mapping.hh"
#include "BKE_report.hh"

#include "DEG_depsgraph.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#include "ED_mesh.hh"
#include "ED_screen.hh"
#include "ED_transform_snap_object_context.hh"
#include "ED_uvedit.hh"
#include "ED_view3d.hh"

#include "mesh_intern.hh" /* own include */

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Redo API
 * \{ */

/* Mesh backup implementation.
 * This would greatly benefit from some sort of binary diffing
 * just as the undo stack would.
 * So leaving this as an interface for further work */

BMBackup EDBM_redo_state_store(BMesh *bm)
{
  BMBackup backup;
  backup.bmcopy = BM_mesh_copy(bm);
  return backup;
}

void EDBM_redo_state_restore(BMBackup *backup, EditMesh *em, BMesh *bm, bool recalc_looptris)
{
  BM_mesh_data_free(bm);
  BMesh *tmpbm = BM_mesh_copy(backup->bmcopy);
  *bm = *tmpbm;
  MEM_delete(tmpbm);
  tmpbm = nullptr;

  if (recalc_looptris) {
    BKE_editmesh_looptris_calc(em, bm);
  }
}

void EDBM_redo_state_restore_and_free(BMBackup *backup,
                                      EditMesh *em,
                                      BMesh *bm,
                                      bool recalc_looptris)
{
  BM_mesh_data_free(bm);
  *bm = *backup->bmcopy;
  MEM_delete(backup->bmcopy);
  backup->bmcopy = nullptr;
  if (recalc_looptris) {
    BKE_editmesh_looptris_calc(em, bm);
  }
}

void EDBM_redo_state_free(BMBackup *backup)
{
  if (backup->bmcopy) {
    BM_mesh_data_free(backup->bmcopy);
    MEM_delete(backup->bmcopy);
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name BMesh Operator (BMO) API Wrapper
 * \{ */

bool EDBM_op_init(BMesh *bm, BMOperator *bmop, wmOperator *op, const char *fmt, ...)
{
  va_list list;

  va_start(list, fmt);

  if (!BMO_op_vinitf(bm, bmop, BMO_FLAG_DEFAULTS, fmt, list)) {
    BKE_reportf(op->reports, RPT_ERROR, "Parse error in %s", __func__);
    va_end(list);
    return false;
  }

  va_end(list);

  return true;
}

bool EDBM_op_finish(BMesh *bm, BMOperator *bmop, wmOperator *op, const bool do_report)
{
  const char *errmsg;

#ifndef NDEBUG
  struct StatePrev {
    int verts_len, edges_len, loops_len, faces_len;
  };
  StatePrev em_state_prev = {
      bm->totvert,
      bm->totedge,
      bm->totloop,
      bm->totface,
  };
#endif

  BMO_op_finish(bm, bmop);

  bool changed = false;
  bool changed_was_set = false;

  eBMOpErrorLevel level;
  while (BMO_error_pop(bm, &errmsg, nullptr, &level)) {
    eReportType type = RPT_INFO;
    switch (level) {
      case BMO_ERROR_CANCEL: {
        changed_was_set = true;
        break;
      }
      case BMO_ERROR_WARN: {
        type = RPT_WARNING;
        changed_was_set = true;
        changed = true;
        break;
      }
      case BMO_ERROR_FATAL: {
        type = RPT_ERROR;
        changed_was_set = true;
        changed = true;
        break;
      }
    }

    if (do_report) {
      BKE_report(op->reports, type, errmsg);
    }
  }
  if (changed_was_set == false) {
    changed = true;
  }

#ifndef NDEBUG
  if (changed == false) {
    BLI_assert(
        (em_state_prev.verts_len == bm->totvert) && (em_state_prev.edges_len == bm->totedge) &&
        (em_state_prev.loops_len == bm->totloop) && (em_state_prev.faces_len == bm->totface));
  }
#endif

  return changed;
}

bool EDBM_op_callf(BMesh *bm, wmOperator *op, const char *fmt, ...)
{
  BMOperator bmop;
  va_list list;

  va_start(list, fmt);

  if (!BMO_op_vinitf(bm, &bmop, BMO_FLAG_DEFAULTS, fmt, list)) {
    BKE_reportf(op->reports, RPT_ERROR, "Parse error in %s", __func__);
    va_end(list);
    return false;
  }

  BMO_op_exec(bm, &bmop);

  va_end(list);
  return EDBM_op_finish(bm, &bmop, op, true);
}

bool EDBM_op_vcall_and_selectf(BMesh *bm,
                               wmOperator *op,
                               const char *select_slot_out,
                               const bool select_extend,
                               const char *fmt,
                               va_list list)
{
  BMOperator bmop;

  if (!BMO_op_vinitf(bm, &bmop, BMO_FLAG_DEFAULTS, fmt, list)) {
    BKE_reportf(op->reports, RPT_ERROR, "Parse error in %s", __func__);
    return false;
  }

  BMO_op_exec(bm, &bmop);

  BMOpSlot *slot_select_out = BMO_slot_get(bmop.slots_out, select_slot_out);
  char hflag = slot_select_out->slot_subtype.elem & BM_ALL_NOLOOP;
  BLI_assert(hflag != 0);

  if (select_extend == false) {
    BM_mesh_elem_hflag_disable_all(bm, BM_VERT | BM_EDGE | BM_FACE, BM_ELEM_SELECT, false);
  }

  BMO_slot_buffer_hflag_enable(bm, bmop.slots_out, select_slot_out, hflag, BM_ELEM_SELECT, true);

  return EDBM_op_finish(bm, &bmop, op, true);
}

bool EDBM_op_call_and_selectf(BMesh *bm,
                              wmOperator *op,
                              const char *select_slot_out,
                              const bool select_extend,
                              const char *fmt,
                              ...)
{
  va_list list;
  va_start(list, fmt);
  const bool result = EDBM_op_vcall_and_selectf(bm, op, select_slot_out, select_extend, fmt, list);
  va_end(list);
  return result;
}

bool EDBM_op_call_silentf(BMesh *bm, const char *fmt, ...)
{
  BMOperator bmop;
  va_list list;

  va_start(list, fmt);

  if (!BMO_op_vinitf(bm, &bmop, BMO_FLAG_DEFAULTS, fmt, list)) {
    va_end(list);
    return false;
  }

  BMO_op_exec(bm, &bmop);

  va_end(list);
  return EDBM_op_finish(bm, &bmop, nullptr, false);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Edit BMesh API
 *
 * Make/Clear/Free functions.
 * \{ */

/**
 * Return a 1-based index compatible with #Object::shapenr,
 * ensuring the "Basis" index is *always* returned when the mesh has any shape keys.
 *
 * In this case it's important entering and exiting edit-mode both behave
 * as if the basis shape key is active, see: #42360, #43998.
 *
 * \note While this could be handled by versioning, there is still the potential for
 * the value to become zero at run-time, so clamp it at the point of toggling edit-mode.
 */
static int object_shapenr_basis_index_ensured(const Object *ob)
{
  const Mesh *mesh = id_cast<const Mesh *>(ob->data);
  if ((ob->shapenr == 0) && (mesh->key && !mesh->key->block.is_empty())) [[unlikely]] {
    return 1;
  }
  return ob->shapenr;
}

void EDBM_mesh_make(Object *ob, const int select_mode, const bool add_key_index)
{
  Mesh *mesh = id_cast<Mesh *>(ob->data);
  EDBM_mesh_make_from_mesh(ob, mesh, select_mode, add_key_index);
}

void EDBM_mesh_make_from_mesh(Object *ob,
                              Mesh *src_mesh,
                              const int select_mode,
                              const bool add_key_index)
{
  Mesh *mesh = id_cast<Mesh *>(ob->data);
  BMeshCreateParams create_params{};
  create_params.use_toolflags = true;
  /* Clamp the index, so the behavior of enter & exit edit-mode matches, see #43998. */
  const int shapenr = object_shapenr_basis_index_ensured(ob);

  AttributeOwner owner = AttributeOwner::from_id(const_cast<ID *>(&mesh->id));
  const std::string attributes_active_name = BKE_attributes_active_name_get(owner).value_or("");

  BMesh *bm = BKE_mesh_to_bmesh(src_mesh, shapenr, add_key_index, &create_params);

  if (mesh->runtime->edit_mesh) {
    /* this happens when switching shape keys */
    EDBM_mesh_free_data(mesh->runtime->edit_mesh.get());
    mesh->runtime->edit_mesh.reset();
  }

  /* Executing operators re-tessellates,
   * so we can avoid doing here but at some point it may need to be added back. */
  mesh->runtime->edit_mesh = std::make_shared<EditMesh>();
  mesh->runtime->edit_mesh->bm = bm;

  mesh->runtime->edit_mesh->selectmode = bm->selectmode = select_mode;
  mesh->runtime->edit_mesh->mat_nr = (ob->actcol > 0) ? ob->actcol - 1 : 0;

  /* we need to flush selection because the mode may have changed from when last in editmode */
  EDBM_selectmode_flush(bm, select_mode);

  if (bm->uv_select_sync_valid) {
    if (select_mode & (SCE_SELECT_VERTEX | SCE_SELECT_EDGE)) {
      /* Flush the UV selection too, so it matches the mesh. */
      BM_mesh_uvselect_mode_flush(bm);
    }
    else {
      /* The select mode may also have changed to face only, where a separate UV selection can't
       * be represented, matching what #EDBM_selectmode_set does when switching mode in edit-mode.
       */
      EDBM_uvselect_clear(bm);
    }
  }

  /* Conversion to edit-mesh may have modified the attribute layers.
   * Re-resolve the active attribute by name to keep it stable. */
  if (!attributes_active_name.empty()) {
    BLI_assert(bke::allow_procedural_attribute_access(attributes_active_name));
    BKE_attributes_active_set(owner, attributes_active_name);
  }
  else {
    BLI_assert(mesh->attributes_active_index == -1);
    mesh->attributes_active_index = -1;
  }
}

void EDBM_mesh_load_ex(Main *bmain, Object *ob, bool free_data)
{
  Mesh *mesh = id_cast<Mesh *>(ob->data);
  BMesh *bm = BKE_editmesh_bmesh_ensure(mesh);

  /* Workaround for #42360, 'ob->shapenr' should be 1 in this case.
   * however this isn't synchronized between objects at the moment. */
  if ((ob->shapenr == 0) && (object_shapenr_basis_index_ensured(ob) > 0)) [[unlikely]] {
    bm->shapenr = 1;
  }

  BMeshToMeshParams params{};
  params.calc_object_remap = true;
  params.update_shapekey_indices = !free_data;
  BM_mesh_bm_to_me(bmain, bm, mesh, &params);
}

void EDBM_mesh_load(Main *bmain, Object *ob)
{
  EDBM_mesh_load_ex(bmain, ob, true);
}

void EDBM_mesh_free_data(EditMesh *em)
{
  /* These tables aren't used yet, so it's not strictly necessary
   * to 'end' them but if someone tries to start using them,
   * having these in place will save a lot of pain. */
  ED_mesh_mirror_spatial_table_end(nullptr);
  ED_mesh_mirror_topo_table_end(nullptr);

  BKE_editmesh_free_data(em);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Selection Utilities
 * \{ */

void EDBM_selectmode_to_scene(bContext *C)
{
  Scene *scene = CTX_data_scene(C);
  Object *obedit = CTX_data_edit_object(C);
  EditMesh *em = BKE_editmesh_from_object(obedit);

  if (!em) {
    return;
  }

  scene->toolsettings->selectmode = em->selectmode;

  /* Request redraw of header buttons (to show new select mode) */
  WM_event_add_notifier(C, NC_SCENE | ND_TOOLSETTINGS, scene);
}

void EDBM_selectmode_flush_ex(BMesh *bm, const short selectmode)
{
  BM_mesh_select_mode_flush_ex(bm, selectmode, BMSelectFlushFlag_All);
}

void EDBM_selectmode_flush(BMesh *bm, const short selectmode)
{
  EDBM_selectmode_flush_ex(bm, selectmode);
}

void EDBM_select_flush_from_verts(BMesh *bm, const short selectmode, const bool select)
{
  /* Function below doesn't use. just do this to keep the values in sync. */
  bm->selectmode = selectmode;
  BM_mesh_select_flush_from_verts(bm, select);
}

void EDBM_select_more(BMesh *bm, const short selectmode, const bool use_face_step)
{
  BMOperator bmop;
  const bool use_faces = (selectmode == SCE_SELECT_FACE);

  BMO_op_initf(bm,
               &bmop,
               BMO_FLAG_DEFAULTS,
               "region_extend geom=%hvef use_contract=%b use_faces=%b use_face_step=%b",
               BM_ELEM_SELECT,
               false,
               use_faces,
               use_face_step);
  BMO_op_exec(bm, &bmop);
  /* Don't flush selection in edge/vertex mode. */
  BMO_slot_buffer_hflag_enable(
      bm, bmop.slots_out, "geom.out", BM_ALL_NOLOOP, BM_ELEM_SELECT, use_faces ? true : false);
  BMO_op_finish(bm, &bmop);

  EDBM_selectmode_flush(bm, selectmode);
  EDBM_uvselect_clear(bm);
}

void EDBM_select_less(BMesh *bm, const short selectmode, const bool use_face_step)
{
  BMOperator bmop;
  const bool use_faces = (selectmode == SCE_SELECT_FACE);

  BMO_op_initf(bm,
               &bmop,
               BMO_FLAG_DEFAULTS,
               "region_extend geom=%hvef use_contract=%b use_faces=%b use_face_step=%b",
               BM_ELEM_SELECT,
               true,
               use_faces,
               use_face_step);
  BMO_op_exec(bm, &bmop);
  /* Don't flush selection in edge/vertex mode. */
  BMO_slot_buffer_hflag_disable(
      bm, bmop.slots_out, "geom.out", BM_ALL_NOLOOP, BM_ELEM_SELECT, use_faces ? true : false);
  BMO_op_finish(bm, &bmop);

  EDBM_selectmode_flush(bm, selectmode);
  EDBM_uvselect_clear(bm);

  /* only needed for select less, ensure we don't have isolated elements remaining */
  BM_mesh_select_mode_clean(bm);
}

void EDBM_flag_disable_all(BMesh *bm, const char hflag)
{
  BM_mesh_elem_hflag_disable_all(bm, BM_VERT | BM_EDGE | BM_FACE, hflag, false);

  /* Keep this as there is no need to maintain UV selection when all are disabled. */
  if (hflag & BM_ELEM_SELECT) {
    EDBM_uvselect_clear(bm);
  }
}

void EDBM_flag_enable_all(BMesh *bm, const char hflag)
{
  BM_mesh_elem_hflag_enable_all(bm, BM_VERT | BM_EDGE | BM_FACE, hflag, true);

  /* Keep this as there is no need to maintain UV selection when all are enabled. */
  if (hflag & BM_ELEM_SELECT) {
    EDBM_uvselect_clear(bm);
  }
}

bool EDBM_uvselect_clear(BMesh *bm)
{
  return BM_mesh_uvselect_clear(bm);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name UV Vertex Map API
 * \{ */

UvVertMap *BM_uv_vert_map_create(BMesh *bm, const bool use_select, const bool respect_hide)
{
  /* NOTE: delimiting on alternate face-winding was once supported and could be useful
   * in some cases. If this is need see: D17137 to restore support. */
  BMVert *ev;
  BMFace *efa;
  BMLoop *l;
  BMIter iter, liter;
  uint a;
  const int cd_loop_uv_offset = CustomData_get_offset(&bm->ldata, CD_PROP_FLOAT2);

  BM_mesh_elem_index_ensure(bm, BM_VERT | BM_FACE);

  const int totverts = bm->totvert;
  int totuv = 0;

  /* generate UvMapVert array */
  BM_ITER_MESH (efa, &iter, bm, BM_FACES_OF_MESH) {
    if (use_select && !BM_elem_flag_test(efa, BM_ELEM_SELECT)) {
      continue;
    }
    if (respect_hide && BM_elem_flag_test(efa, BM_ELEM_HIDDEN)) {
      continue;
    }
    totuv += efa->len;
  }

  if (totuv == 0) {
    return nullptr;
  }
  UvVertMap *vmap = MEM_new_zeroed<UvVertMap>("UvVertMap");
  if (!vmap) {
    return nullptr;
  }

  vmap->vert = MEM_new_array_zeroed<UvMapVert *>(totverts, "UvMapVert_pt");
  UvMapVert *buf = vmap->buf = MEM_new_array_zeroed<UvMapVert>(totuv, "UvMapVert");

  if (!vmap->vert || !vmap->buf) {
    BM_uv_vert_map_free(vmap);
    return nullptr;
  }

  BM_ITER_MESH_INDEX (efa, &iter, bm, BM_FACES_OF_MESH, a) {
    if (use_select && !BM_elem_flag_test(efa, BM_ELEM_SELECT)) {
      continue;
    }
    if (respect_hide && BM_elem_flag_test(efa, BM_ELEM_HIDDEN)) {
      continue;
    }
    int i;
    BM_ITER_ELEM_INDEX (l, &liter, efa, BM_LOOPS_OF_FACE, i) {
      buf->loop_of_face_index = i;
      buf->face_index = a;
      buf->separate = false;

      buf->next = vmap->vert[BM_elem_index_get(l->v)];
      vmap->vert[BM_elem_index_get(l->v)] = buf;
      buf++;
    }
  }

  /* sort individual uvs for each vert */
  BM_ITER_MESH_INDEX (ev, &iter, bm, BM_VERTS_OF_MESH, a) {
    UvMapVert *newvlist = nullptr, *vlist = vmap->vert[a];
    UvMapVert *iterv, *v, *lastv, *next;
    const float *uv, *uv2;

    while (vlist) {
      v = vlist;
      vlist = vlist->next;
      v->next = newvlist;
      newvlist = v;

      efa = BM_face_at_index(bm, v->face_index);

      l = static_cast<BMLoop *>(
          BM_iter_at_index(bm, BM_LOOPS_OF_FACE, efa, v->loop_of_face_index));
      uv = BM_ELEM_CD_GET_FLOAT_P(l, cd_loop_uv_offset);

      lastv = nullptr;
      iterv = vlist;

      while (iterv) {
        next = iterv->next;
        efa = BM_face_at_index(bm, iterv->face_index);
        l = static_cast<BMLoop *>(
            BM_iter_at_index(bm, BM_LOOPS_OF_FACE, efa, iterv->loop_of_face_index));
        uv2 = BM_ELEM_CD_GET_FLOAT_P(l, cd_loop_uv_offset);

        if (compare_v2v2(uv2, uv, STD_UV_CONNECT_LIMIT)) {
          if (lastv) {
            lastv->next = next;
          }
          else {
            vlist = next;
          }
          iterv->next = newvlist;
          newvlist = iterv;
        }
        else {
          lastv = iterv;
        }

        iterv = next;
      }

      newvlist->separate = true;
    }

    vmap->vert[a] = newvlist;
  }

  return vmap;
}

UvMapVert *BM_uv_vert_map_at_index(UvVertMap *vmap, uint v)
{
  return vmap->vert[v];
}

UvElement **BM_uv_element_map_ensure_head_table(UvElementMap *element_map)
{
  if (element_map->head_table) {
    return element_map->head_table;
  }

  /* For each UvElement, locate the "separate" UvElement that precedes it in the linked list. */
  element_map->head_table = MEM_new_array_uninitialized<UvElement *>(element_map->total_uvs,
                                                                     __func__);
  UvElement **head_table = element_map->head_table;
  for (int i = 0; i < element_map->total_uvs; i++) {
    UvElement *head = element_map->storage + i;
    if (head->separate) {
      UvElement *element = head;
      while (element) {
        head_table[element - element_map->storage] = head;
        element = element->next;
        if (element && element->separate) {
          break;
        }
      }
    }
  }
  return element_map->head_table;
}

int *BM_uv_element_map_ensure_unique_index(UvElementMap *element_map)
{
  if (!element_map->unique_index_table) {
    element_map->unique_index_table = MEM_new_array_zeroed<int>(element_map->total_uvs, __func__);

    int j = 0;
    for (int i = 0; i < element_map->total_uvs; i++) {
      UvElement *element = element_map->storage + i;
      if (!element->separate) {
        continue;
      }
      BLI_assert(0 <= j);
      BLI_assert(j < element_map->total_unique_uvs);
      while (element) {
        element_map->unique_index_table[element - element_map->storage] = j;
        element = element->next;
        if (!element || element->separate) {
          break;
        }
      }
      j++;
    }
    BLI_assert(j == element_map->total_unique_uvs);
  }

  return element_map->unique_index_table;
}

int BM_uv_element_get_unique_index(UvElementMap *element_map, UvElement *child)
{
  int *unique_index = BM_uv_element_map_ensure_unique_index(element_map);
  int index = child - element_map->storage;
  BLI_assert(0 <= index);
  BLI_assert(index < element_map->total_uvs);
  return unique_index[index];
}

#define INVALID_ISLAND uint(-1)

static void bm_uv_assign_island(UvElementMap *element_map,
                                UvElement *element,
                                int nisland,
                                uint *map,
                                UvElement *islandbuf,
                                int islandbufsize)
{
  element->island = nisland;
  map[element - element_map->storage] = islandbufsize;

  /* Copy *element to islandbuf[islandbufsize]. */
  islandbuf[islandbufsize].l = element->l;
  islandbuf[islandbufsize].separate = element->separate;
  islandbuf[islandbufsize].loop_of_face_index = element->loop_of_face_index;
  islandbuf[islandbufsize].island = element->island;
  islandbuf[islandbufsize].flag = element->flag;
}

static int bm_uv_edge_select_build_islands(UvElementMap *element_map,
                                           const Scene *scene,
                                           const BMesh *bm,
                                           UvElement *islandbuf,
                                           uint *map,
                                           bool uv_selected,
                                           const BMUVOffsets &offsets)
{
  BM_uv_element_map_ensure_head_table(element_map);

  int total_uvs = element_map->total_uvs;

  /* Depth first search the graph, building islands as we go. */
  int nislands = 0;
  int islandbufsize = 0;
  int stack_upper_bound = total_uvs;
  UvElement **stack_uv = MEM_new_array_uninitialized<UvElement *>(stack_upper_bound, __func__);
  int stacksize_uv = 0;
  for (int i = 0; i < total_uvs; i++) {
    UvElement *element = element_map->storage + i;
    if (element->island != INVALID_ISLAND) {
      /* Unique UV (element and all its children) are already part of an island. */
      continue;
    }

    /* Create a new island, i.e. nislands++. */

    BLI_assert(element->separate); /* Ensure we're the head of this unique UV. */

    /* Seed the graph search. */
    stack_uv[stacksize_uv++] = element;
    while (element) {
      bm_uv_assign_island(element_map, element, nislands, map, islandbuf, islandbufsize++);
      element = element->next;
      if (element && element->separate) {
        break;
      }
    }

    /* Traverse the graph. */
    while (stacksize_uv) {
      BLI_assert(stacksize_uv < stack_upper_bound);
      element = stack_uv[--stacksize_uv];
      while (element) {

        /* Scan forwards around the BMFace that contains element->l. */
        if (!uv_selected || uvedit_edge_select_test(scene, bm, element->l, offsets)) {
          UvElement *next = BM_uv_element_get(element_map, element->l->next);
          if (next && next->island == INVALID_ISLAND) {
            UvElement *tail = element_map->head_table[next - element_map->storage];
            stack_uv[stacksize_uv++] = tail;
            while (tail) {
              bm_uv_assign_island(element_map, tail, nislands, map, islandbuf, islandbufsize++);
              tail = tail->next;
              if (tail && tail->separate) {
                break;
              }
            }
          }
        }

        /* Scan backwards around the BMFace that contains element->l. */
        if (!uv_selected || uvedit_edge_select_test(scene, bm, element->l->prev, offsets)) {
          UvElement *prev = BM_uv_element_get(element_map, element->l->prev);
          if (prev && prev->island == INVALID_ISLAND) {
            UvElement *tail = element_map->head_table[prev - element_map->storage];
            stack_uv[stacksize_uv++] = tail;
            while (tail) {
              bm_uv_assign_island(element_map, tail, nislands, map, islandbuf, islandbufsize++);
              tail = tail->next;
              if (tail && tail->separate) {
                break;
              }
            }
          }
        }

        /* The same for all the UvElements in this unique UV. */
        element = element->next;
        if (element && element->separate) {
          break;
        }
      }
    }
    nislands++;
  }
  BLI_assert(islandbufsize == total_uvs);

  MEM_SAFE_DELETE(stack_uv);
  MEM_SAFE_DELETE(element_map->head_table);

  return nislands;
}

static void bm_uv_build_islands(UvElementMap *element_map,
                                BMesh *bm,
                                const Scene *scene,
                                bool uv_selected)
{
  int totuv = element_map->total_uvs;
  int nislands = 0;
  int islandbufsize = 0;

  /* map holds the map from current vmap->buf to the new, sorted map */
  uint *map = MEM_new_array_uninitialized<uint>(totuv, __func__);
  BMFace **stack = MEM_new_array_uninitialized<BMFace *>(bm->totface, __func__);
  UvElement *islandbuf = MEM_new_array_zeroed<UvElement>(totuv, __func__);
  /* Island number for BMFaces. */
  int *island_number = MEM_new_array_zeroed<int>(bm->totface, __func__);
  std::fill_n(island_number, bm->totface, INVALID_ISLAND);

  const BMUVOffsets uv_offsets = BM_uv_map_offsets_get(bm);

  const bool use_uv_edge_connectivity = scene->toolsettings->uv_flag & UV_FLAG_SELECT_SYNC ?
                                            scene->toolsettings->selectmode & SCE_SELECT_EDGE :
                                            scene->toolsettings->uv_selectmode & UV_SELECT_EDGE;
  if (use_uv_edge_connectivity) {
    nislands = bm_uv_edge_select_build_islands(
        element_map, scene, bm, islandbuf, map, uv_selected, uv_offsets);
    islandbufsize = totuv;
  }

  for (int i = 0; i < totuv; i++) {
    if (element_map->storage[i].island == INVALID_ISLAND) {
      int stacksize = 0;
      element_map->storage[i].island = nislands;
      stack[0] = element_map->storage[i].l->f;
      island_number[BM_elem_index_get(stack[0])] = nislands;
      stacksize = 1;

      while (stacksize > 0) {
        BMFace *efa = stack[--stacksize];

        BMLoop *l;
        BMIter liter;
        BM_ITER_ELEM (l, &liter, efa, BM_LOOPS_OF_FACE) {
          if (uv_selected && !uvedit_uv_select_test(scene, bm, l, uv_offsets)) {
            continue;
          }

          UvElement *initelement = element_map->vertex[BM_elem_index_get(l->v)];

          for (UvElement *element = initelement; element; element = element->next) {
            if (element->separate) {
              initelement = element;
            }

            if (element->l->f == efa) {
              /* found the uv corresponding to our face and vertex.
               * Now fill it to the buffer */
              bm_uv_assign_island(element_map, element, nislands, map, islandbuf, islandbufsize++);

              for (element = initelement; element; element = element->next) {
                if (element->separate && element != initelement) {
                  break;
                }

                if (island_number[BM_elem_index_get(element->l->f)] == INVALID_ISLAND) {
                  stack[stacksize++] = element->l->f;
                  island_number[BM_elem_index_get(element->l->f)] = nislands;
                }
              }
              break;
            }
          }
        }
      }

      nislands++;
    }
  }

  MEM_SAFE_DELETE(island_number);

  /* remap */
  for (int i = 0; i < bm->totvert; i++) {
    /* important since we may do selection only. Some of these may be nullptr */
    if (element_map->vertex[i]) {
      element_map->vertex[i] = &islandbuf[map[element_map->vertex[i] - element_map->storage]];
    }
  }

  element_map->island_indices = MEM_new_array_zeroed<int>(nislands, __func__);
  element_map->island_total_uvs = MEM_new_array_zeroed<int>(nislands, __func__);
  element_map->island_total_unique_uvs = MEM_new_array_zeroed<int>(nislands, __func__);
  int j = 0;
  for (int i = 0; i < totuv; i++) {
    UvElement *next = element_map->storage[i].next;
    islandbuf[map[i]].next = next ? &islandbuf[map[next - element_map->storage]] : nullptr;

    if (islandbuf[i].island != j) {
      j++;
      element_map->island_indices[j] = i;
    }
    BLI_assert(islandbuf[i].island == j);
    element_map->island_total_uvs[j]++;
    if (islandbuf[i].separate) {
      element_map->island_total_unique_uvs[j]++;
    }
  }

  MEM_SAFE_DELETE(element_map->storage);
  element_map->storage = islandbuf;
  islandbuf = nullptr;
  element_map->total_islands = nislands;
  MEM_SAFE_DELETE(stack);
  MEM_SAFE_DELETE(map);
}

/** Return true if `loop` has UV co-ordinates which match `luv_a` and `luv_b`. */
static bool loop_uv_match(BMLoop *loop,
                          const float luv_a[2],
                          const float luv_b[2],
                          int cd_loop_uv_offset)
{
  const float *luv_c = BM_ELEM_CD_GET_FLOAT_P(loop, cd_loop_uv_offset);
  const float *luv_d = BM_ELEM_CD_GET_FLOAT_P(loop->next, cd_loop_uv_offset);
  return compare_v2v2(luv_a, luv_c, STD_UV_CONNECT_LIMIT) &&
         compare_v2v2(luv_b, luv_d, STD_UV_CONNECT_LIMIT);
}

/**
 * Utility function to implement #seam_connected.
 *
 * Given `edge`, `luv_anchor` & `luv_fan` find if `needle` is connected without
 * seams or disjoint UVs which would delimit causing them not to be considered connected.
 *
 * \note The term *anchor* is used for the vertex at the center of a face-fan
 * which is being stepped over. Even though every connected face may have a different UV,
 * loops are only stepped onto which match the initial `luv_anchor`.
 *
 * \param edge: Search for `needle` in all loops connected to `edge` (recursively).
 * \param luv_anchor: The UV of the anchor (vertex that's being stepped around).
 * \param luv_fan: The UV of the outer edge, this changes as the fan is stepped over.
 * \param needle: Search for this loop, also defines the vertex at the center of the face-fan.
 * \param visited: A set of edges to prevent recursing down the same edge multiple times.
 * \param cd_loop_uv_offset: The UV layer.
 * \return true if there are edges that fan between them that are seam-free.
 */
static bool seam_connected_recursive(BMEdge *edge,
                                     const float luv_anchor[2],
                                     const float luv_fan[2],
                                     const BMLoop *needle,
                                     Set<const BMEdge *> &visited,
                                     const int cd_loop_uv_offset)
{
  BMVert *anchor = needle->v;
  BLI_assert(edge->v1 == anchor || edge->v2 == anchor);

  if (BM_elem_flag_test(edge, BM_ELEM_SEAM)) {
    return false; /* Edge is a seam, don't traverse. */
  }

  if (!visited.add(edge)) {
    return false; /* Already visited. */
  }

  BMLoop *loop;
  BMIter liter;
  BM_ITER_ELEM (loop, &liter, edge, BM_LOOPS_OF_EDGE) {
    if (loop->v == anchor) {
      if (!loop_uv_match(loop, luv_anchor, luv_fan, cd_loop_uv_offset)) {
        continue; /* `loop` is disjoint in UV space. */
      }

      if (loop == needle) {
        return true; /* Success. */
      }

      const float *luv_far = BM_ELEM_CD_GET_FLOAT_P(loop->prev, cd_loop_uv_offset);
      if (seam_connected_recursive(
              loop->prev->e, luv_anchor, luv_far, needle, visited, cd_loop_uv_offset))
      {
        return true;
      }
    }
    else {
      BLI_assert(loop->next->v == anchor);
      if (!loop_uv_match(loop, luv_fan, luv_anchor, cd_loop_uv_offset)) {
        continue; /* `loop` is disjoint in UV space. */
      }

      if (loop->next == needle) {
        return true; /* Success. */
      }

      const float *luv_far = BM_ELEM_CD_GET_FLOAT_P(loop->next->next, cd_loop_uv_offset);
      if (seam_connected_recursive(
              loop->next->e, luv_anchor, luv_far, needle, visited, cd_loop_uv_offset))
      {
        return true;
      }
    }
  }

  return false;
}

/**
 * Given `loop_a` and `loop_b` originate from the same vertex and share a UV,
 *
 * \return true if there are edges that fan between them that are seam-free.
 * return false otherwise.
 */
static bool seam_connected(BMLoop *loop_a,
                           BMLoop *loop_b,
                           Set<const BMEdge *> &visited,
                           int cd_loop_uv_offset)
{
  BLI_assert(loop_a && loop_b);
  BLI_assert(loop_a != loop_b);
  BLI_assert(loop_a->v == loop_b->v);

  visited.clear();

  const float *luv_anchor = BM_ELEM_CD_GET_FLOAT_P(loop_a, cd_loop_uv_offset);
  const float *luv_next_fan = BM_ELEM_CD_GET_FLOAT_P(loop_a->next, cd_loop_uv_offset);
  bool result = seam_connected_recursive(
      loop_a->e, luv_anchor, luv_next_fan, loop_b, visited, cd_loop_uv_offset);
  if (!result) {
    /* Search around `loop_a` in the opposite direction, as one of the edges may be delimited by
     * a boundary, seam or disjoint UV, or itself be one of these. See: #103670, #103787. */
    const float *luv_prev_fan = BM_ELEM_CD_GET_FLOAT_P(loop_a->prev, cd_loop_uv_offset);
    result = seam_connected_recursive(
        loop_a->prev->e, luv_anchor, luv_prev_fan, loop_b, visited, cd_loop_uv_offset);
  }

  return result;
}

UvElementMap *BM_uv_element_map_create(BMesh *bm,
                                       const Scene *scene,
                                       const bool uv_selected,
                                       const bool use_winding,
                                       const bool use_seams,
                                       const bool do_islands)
{
  /* In uv sync selection, all UVs (from unhidden geometry) are visible. */
  const bool face_selected = !(scene->toolsettings->uv_flag & UV_FLAG_SELECT_SYNC);

  BMVert *ev;
  BMFace *efa;
  BMIter iter, liter;

  const BMUVOffsets offsets = BM_uv_map_offsets_get(bm);
  if (offsets.uv < 0) {
    return nullptr;
  }

  BM_mesh_elem_index_ensure(bm, BM_VERT | BM_FACE);

  /* Count total uvs. */
  int totuv = 0;
  BM_ITER_MESH (efa, &iter, bm, BM_FACES_OF_MESH) {
    if (BM_elem_flag_test(efa, BM_ELEM_HIDDEN)) {
      continue;
    }

    if (face_selected && !BM_elem_flag_test(efa, BM_ELEM_SELECT)) {
      continue;
    }

    if (!uv_selected) {
      totuv += efa->len;
    }
    else {
      BMLoop *l;
      BM_ITER_ELEM (l, &liter, efa, BM_LOOPS_OF_FACE) {
        if (uvedit_uv_select_test(scene, bm, l, offsets)) {
          totuv++;
        }
      }
    }
  }

  if (totuv == 0) {
    return nullptr;
  }

  UvElementMap *element_map = MEM_new_zeroed<UvElementMap>("UvElementMap");
  element_map->total_uvs = totuv;
  element_map->vertex = MEM_new_array_zeroed<UvElement *>(bm->totvert, "UvElementVerts");
  element_map->storage = MEM_new_array_zeroed<UvElement>(totuv, "UvElement");

  bool *winding = use_winding ? MEM_new_array_zeroed<bool>(bm->totface, "winding") : nullptr;

  UvElement *buf = element_map->storage;
  int j;
  BM_ITER_MESH_INDEX (efa, &iter, bm, BM_FACES_OF_MESH, j) {

    if (BM_elem_flag_test(efa, BM_ELEM_HIDDEN)) {
      continue;
    }

    if (face_selected && !BM_elem_flag_test(efa, BM_ELEM_SELECT)) {
      continue;
    }

    int i;
    BMLoop *l;
    BM_ITER_ELEM_INDEX (l, &liter, efa, BM_LOOPS_OF_FACE, i) {
      if (uv_selected && !uvedit_uv_select_test(scene, bm, l, offsets)) {
        continue;
      }

      buf->l = l;
      buf->island = INVALID_ISLAND;
      buf->loop_of_face_index = i;

      /* Insert to head of linked list associated with BMVert. */
      buf->next = element_map->vertex[BM_elem_index_get(l->v)];
      element_map->vertex[BM_elem_index_get(l->v)] = buf;

      buf++;
    }

    if (winding) {
      winding[j] = BM_face_calc_area_uv_signed(efa, offsets.uv) > 0;
    }
  }

  Set<const BMEdge *> seam_visited_set;

  /* For each BMVert, sort associated linked list into unique uvs. */
  int ev_index;
  BM_ITER_MESH_INDEX (ev, &iter, bm, BM_VERTS_OF_MESH, ev_index) {
    UvElement *newvlist = nullptr;
    UvElement *vlist = element_map->vertex[ev_index];
    while (vlist) {

      /* Detach head from unsorted list. */
      UvElement *v = vlist;
      vlist = vlist->next;
      v->next = newvlist;
      newvlist = v;

      const float *uv = static_cast<const float *>(BM_ELEM_CD_GET_VOID_P(v->l, offsets.uv));
      bool uv_vert_sel = uvedit_uv_select_test(scene, bm, v->l, offsets);

      UvElement *lastv = nullptr;
      UvElement *iterv = vlist;

      /* Scan through unsorted list, finding UvElements which are connected to `v`. */
      while (iterv) {
        UvElement *next = iterv->next;

        bool connected = true; /* Assume connected unless we can prove otherwise. */

        if (connected) {
          /* Are the two UVs close together? */
          const float *uv2 = BM_ELEM_CD_GET_FLOAT_P(iterv->l, offsets.uv);
          connected = compare_v2v2(uv2, uv, STD_UV_CONNECT_LIMIT);
        }

        if (connected) {
          /* Check if the uv loops share the same selection state (if not, they are not connected
           * as they have been ripped or other edit commands have separated them). */
          const bool uv2_vert_sel = uvedit_uv_select_test(scene, bm, iterv->l, offsets);
          connected = (uv_vert_sel == uv2_vert_sel);
        }

        if (connected && use_winding) {
          connected = winding[BM_elem_index_get(iterv->l->f)] ==
                      winding[BM_elem_index_get(v->l->f)];
        }

        if (connected && use_seams) {
          connected = seam_connected(iterv->l, v->l, seam_visited_set, offsets.uv);
        }

        if (connected) {
          if (lastv) {
            lastv->next = next;
          }
          else {
            vlist = next;
          }
          iterv->next = newvlist;
          newvlist = iterv;
        }
        else {
          lastv = iterv;
        }

        iterv = next;
      }

      element_map->total_unique_uvs++;
      newvlist->separate = true;
    }

    /* Write back sorted list. */
    element_map->vertex[ev_index] = newvlist;
  }

  if (!use_seams) {
    BLI_assert(seam_visited_set.is_empty());
  }
  MEM_SAFE_DELETE(winding);

  /* at this point, every UvElement in vert points to a UvElement sharing the same vertex.
   * Now we should sort uv's in islands. */
  if (do_islands) {
    bm_uv_build_islands(element_map, bm, scene, uv_selected);
  }

  /* TODO: Confirm element_map->total_unique_uvs doesn't require recalculating. */
  element_map->total_unique_uvs = 0;
  for (int i = 0; i < element_map->total_uvs; i++) {
    if (element_map->storage[i].separate) {
      element_map->total_unique_uvs++;
    }
  }

  return element_map;
}

void BM_uv_vert_map_free(UvVertMap *vmap)
{
  if (vmap) {
    if (vmap->vert) {
      MEM_delete(vmap->vert);
    }
    if (vmap->buf) {
      MEM_delete(vmap->buf);
    }
    MEM_delete(vmap);
  }
}

void BM_uv_element_map_free(UvElementMap *element_map)
{
  if (element_map) {
    MEM_SAFE_DELETE(element_map->storage);
    MEM_SAFE_DELETE(element_map->vertex);
    MEM_SAFE_DELETE(element_map->head_table);
    MEM_SAFE_DELETE(element_map->unique_index_table);
    MEM_SAFE_DELETE(element_map->island_indices);
    MEM_SAFE_DELETE(element_map->island_total_uvs);
    MEM_SAFE_DELETE(element_map->island_total_unique_uvs);
    MEM_SAFE_DELETE(element_map);
  }
}

UvElement *BM_uv_element_get(const UvElementMap *element_map, const BMLoop *l)
{
  UvElement *element = element_map->vertex[BM_elem_index_get(l->v)];
  while (element) {
    if (element->l == l) {
      return element;
    }
    element = element->next;
  }

  return nullptr;
}

UvElement *BM_uv_element_get_head(UvElementMap *element_map, UvElement *child)
{
  if (!child) {
    return nullptr;
  }

  return element_map->vertex[BM_elem_index_get(child->l->v)];
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Data Layer Checks
 * \{ */

bool EDBM_uv_check(const Mesh *mesh)
{
  if (!mesh->runtime->edit_mesh) {
    return false;
  }
  const BMesh *bm = BKE_editmesh_bmesh_get(mesh);
  if (!bm->totface) {
    return false;
  }
  if (!CustomData_has_layer(&bm->ldata, CD_PROP_FLOAT2)) {
    return false;
  }
  return true;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Mirror Cache API
 * \{ */

static BMVert *cache_mirr_intptr_as_bmvert(const intptr_t *index_lookup, int index)
{
  intptr_t eve_i = index_lookup[index];
  return (eve_i == -1) ? nullptr : reinterpret_cast<BMVert *>(eve_i);
}

/**
 * Mirror editing API, usage:
 *
 * \code{.c}
 * EDBM_verts_mirror_cache_begin(em, ...);
 *
 * BM_ITER_MESH (v, &iter, bm, BM_VERTS_OF_MESH) {
 *     v_mirror = EDBM_verts_mirror_get(em, v);
 *     e_mirror = EDBM_verts_mirror_get_edge(em, e);
 *     f_mirror = EDBM_verts_mirror_get_face(em, f);
 * }
 *
 * EDBM_verts_mirror_cache_end(em);
 * \endcode
 */

/* BM_SEARCH_MAXDIST is too big, copied from 2.6x MOC_THRESH, should become a preference. */
#define BM_SEARCH_MAXDIST_MIRR 0.00002f
#define BM_CD_LAYER_ID "__mirror_index"

void EDBM_verts_mirror_cache_begin_ex(EditMesh *em,
                                      BMesh *bm,
                                      const int axis,
                                      const bool use_self,
                                      const bool use_select,
                                      const bool respecthide,
                                      /* extra args */
                                      const bool use_topology,
                                      float maxdist,
                                      int *r_index)
{
  BMIter iter;
  BMVert *v;
  int cd_vmirr_offset = 0;
  int i;
  const float maxdist_sq = square_f(maxdist);

  /* one or the other is used depending if topo is enabled */
  Array<float3> positions;
  std::optional<KDTree<float3>> tree;
  MirrTopoStore_t mesh_topo_store = {nullptr, -1, -1, false};

  BM_mesh_elem_table_ensure(bm, BM_VERT);

  if (r_index == nullptr) {
    const char *layer_id = BM_CD_LAYER_ID;
    em->mirror_cdlayer = CustomData_get_named_layer_index(&bm->vdata, CD_PROP_INT32, layer_id);
    if (em->mirror_cdlayer == -1) {
      BM_data_layer_add_named(bm, &bm->vdata, CD_PROP_INT32, layer_id);
      em->mirror_cdlayer = CustomData_get_named_layer_index(&bm->vdata, CD_PROP_INT32, layer_id);
    }

    cd_vmirr_offset = CustomData_get_n_offset(
        &bm->vdata,
        CD_PROP_INT32,
        em->mirror_cdlayer - CustomData_get_layer_index(&bm->vdata, CD_PROP_INT32));

    bm->vdata.layers[em->mirror_cdlayer].flag |= CD_FLAG_TEMPORARY;
  }

  BM_mesh_elem_index_ensure(bm, BM_VERT);

  if (use_topology) {
    ED_mesh_mirrtopo_init(bm, nullptr, &mesh_topo_store, true);
  }
  else {
    positions.reinitialize(bm->totvert);
    Vector<int> indices;
    BM_ITER_MESH_INDEX (v, &iter, bm, BM_VERTS_OF_MESH, i) {
      if (respecthide && BM_elem_flag_test(v, BM_ELEM_HIDDEN)) {
        continue;
      }

      positions[i] = v->co;
      indices.append(i);
    }
    tree.emplace(positions, indices.as_span());
  }

#define VERT_INTPTR(_v, _i) \
  (r_index ? &r_index[_i] : static_cast<int *>(BM_ELEM_CD_GET_VOID_P(_v, cd_vmirr_offset)))

  BM_ITER_MESH_INDEX (v, &iter, bm, BM_VERTS_OF_MESH, i) {
    if (respecthide && BM_elem_flag_test(v, BM_ELEM_HIDDEN)) {
      continue;
    }

    if (use_select && !BM_elem_flag_test(v, BM_ELEM_SELECT)) {
      continue;
    }

    BLI_assert(BM_elem_index_get(v) == i);
    BMVert *v_mirr;
    int *idx = VERT_INTPTR(v, i);

    if (use_topology) {
      v_mirr = cache_mirr_intptr_as_bmvert(mesh_topo_store.index_lookup, i);
      if (v_mirr != nullptr) {
        if (respecthide && BM_elem_flag_test(v_mirr, BM_ELEM_HIDDEN)) {
          v_mirr = nullptr;
        }
      }
    }
    else {
      int i_mirr;
      float co[3];
      copy_v3_v3(co, v->co);
      co[axis] *= -1.0f;

      v_mirr = nullptr;
      i_mirr = tree->find_nearest(co);
      if (i_mirr != -1) {
        BMVert *v_test = BM_vert_at_index(bm, i_mirr);
        if (len_squared_v3v3(co, v_test->co) < maxdist_sq) {
          v_mirr = v_test;
        }
      }
    }

    if (v_mirr && (use_self || (v_mirr != v))) {
      const int i_mirr = BM_elem_index_get(v_mirr);
      *idx = i_mirr;
      idx = VERT_INTPTR(v_mirr, i_mirr);
      *idx = i;
    }
    else {
      *idx = -1;
    }
  }

#undef VERT_INTPTR

  if (use_topology) {
    ED_mesh_mirrtopo_free(&mesh_topo_store);
  }
}

void EDBM_verts_mirror_cache_begin(EditMesh *em,
                                   BMesh *bm,
                                   const int axis,
                                   const bool use_self,
                                   const bool use_select,
                                   const bool respecthide,
                                   const bool use_topology)
{
  EDBM_verts_mirror_cache_begin_ex(em,
                                   bm,
                                   axis,
                                   use_self,
                                   use_select,
                                   respecthide,
                                   /* extra args */
                                   use_topology,
                                   BM_SEARCH_MAXDIST_MIRR,
                                   nullptr);
}

BMVert *EDBM_verts_mirror_get(EditMesh *em, BMesh *bm, BMVert *v)
{
  const int *mirr = static_cast<const int *>(
      CustomData_bmesh_get_layer_n(&bm->vdata, v->head.data, em->mirror_cdlayer));

  BLI_assert(em->mirror_cdlayer != -1); /* invalid use */

  if (mirr && *mirr >= 0 && *mirr < bm->totvert) {
    if (!bm->vtable) {
      printf(
          "err: should only be called between "
          "EDBM_verts_mirror_cache_begin and EDBM_verts_mirror_cache_end");
      return nullptr;
    }

    return bm->vtable[*mirr];
  }

  return nullptr;
}

BMEdge *EDBM_verts_mirror_get_edge(EditMesh *em, BMesh *bm, BMEdge *e)
{
  BMVert *v1_mirr, *v2_mirr;
  if ((v1_mirr = EDBM_verts_mirror_get(em, bm, e->v1)) &&
      (v2_mirr = EDBM_verts_mirror_get(em, bm, e->v2)) &&
      /* While highly unlikely, a zero length central edges vertices can match, see #89342. */
      LIKELY(v1_mirr != v2_mirr))
  {
    return BM_edge_exists(v1_mirr, v2_mirr);
  }

  return nullptr;
}

BMFace *EDBM_verts_mirror_get_face(EditMesh *em, BMesh *bm, BMFace *f)
{
  Array<BMVert *, BM_DEFAULT_NGON_STACK_SIZE> v_mirr_arr(f->len);

  BMLoop *l_iter, *l_first;
  uint i = 0;

  l_iter = l_first = BM_FACE_FIRST_LOOP(f);
  do {
    if ((v_mirr_arr[i++] = EDBM_verts_mirror_get(em, bm, l_iter->v)) == nullptr) {
      return nullptr;
    }
  } while ((l_iter = l_iter->next) != l_first);

  return BM_face_exists(v_mirr_arr.data(), v_mirr_arr.size());
}

void EDBM_verts_mirror_cache_clear(EditMesh *em, BMesh *bm, BMVert *v)
{
  int *mirr = static_cast<int *>(
      CustomData_bmesh_get_layer_n(&bm->vdata, v->head.data, em->mirror_cdlayer));

  BLI_assert(em->mirror_cdlayer != -1); /* invalid use */

  if (mirr) {
    *mirr = -1;
  }
}

void EDBM_verts_mirror_cache_end(EditMesh *em)
{
  em->mirror_cdlayer = -1;
}

void EDBM_verts_mirror_apply(EditMesh *em, BMesh *bm, const int sel_from, const int sel_to)
{
  BMIter iter;
  BMVert *v;

  BLI_assert((bm->vtable != nullptr) && ((bm->elem_table_dirty & BM_VERT) == 0));

  BM_ITER_MESH (v, &iter, bm, BM_VERTS_OF_MESH) {
    if (BM_elem_flag_test(v, BM_ELEM_SELECT) == sel_from) {
      BMVert *mirr = EDBM_verts_mirror_get(em, bm, v);
      if (mirr) {
        if (BM_elem_flag_test(mirr, BM_ELEM_SELECT) == sel_to) {
          copy_v3_v3(mirr->co, v->co);
          mirr->co[0] *= -1.0f;
        }
      }
    }
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Hide/Reveal API
 * \{ */

bool EDBM_mesh_hide(BMesh *bm, const short selectmode, bool swap)
{
  BMIter iter;
  BMElem *ele;
  int itermode;
  char hflag_swap = swap ? BM_ELEM_SELECT : 0;
  bool changed = false;

  if (selectmode & SCE_SELECT_VERTEX) {
    itermode = BM_VERTS_OF_MESH;
  }
  else if (selectmode & SCE_SELECT_EDGE) {
    itermode = BM_EDGES_OF_MESH;
  }
  else {
    itermode = BM_FACES_OF_MESH;
  }

  BM_ITER_MESH (ele, &iter, bm, itermode) {
    if (!BM_elem_flag_test(ele, BM_ELEM_HIDDEN)) {
      if (BM_elem_flag_test(ele, BM_ELEM_SELECT) ^ hflag_swap) {
        BM_elem_hide_set(bm, ele, true);
        changed = true;
      }
    }
  }

  /* Hiding unselected. */
  if (swap) {
    /* In face select mode, also hide loose edges that aren't part of any visible face. */
    if (itermode == BM_FACES_OF_MESH) {
      BMEdge *e;
      BM_ITER_MESH (e, &iter, bm, BM_EDGES_OF_MESH) {
        if (!BM_edge_is_wire(e)) {
          continue;
        }
        if (!BM_elem_flag_test(e, BM_ELEM_HIDDEN) && !BM_elem_flag_test(e, BM_ELEM_SELECT)) {
          BM_elem_hide_set(bm, (BMElem *)e, true);
          changed = true;
        }
      }
    }
    /* In edge or face select mode, also hide isolated verts that aren't connected to an edge. */
    if (ELEM(itermode, BM_EDGES_OF_MESH, BM_FACES_OF_MESH)) {
      BMVert *v;
      BM_ITER_MESH (v, &iter, bm, BM_VERTS_OF_MESH) {
        if (v->e) {
          continue;
        }
        if (!BM_elem_flag_test(v, BM_ELEM_HIDDEN) && !BM_elem_flag_test(v, BM_ELEM_SELECT)) {
          BM_elem_hide_set(bm, (BMElem *)v, true);
          changed = true;
        }
      }
    }
  }

  if (changed) {
    EDBM_selectmode_flush(bm, selectmode);
    EDBM_uvselect_clear(bm);
  }
  return changed;

  /* original hide flushing comment (OUTDATED):
   * hide happens on least dominant select mode, and flushes up, not down!
   * (helps preventing errors in subsurf) */
  /* - vertex hidden, always means edge is hidden too
   * - edge hidden, always means face is hidden too
   * - face hidden, only set face hide
   * - then only flush back down what's absolute hidden
   */
}

bool EDBM_mesh_reveal(BMesh *bm, const short selectmode, bool select)
{
  const char iter_types[3] = {
      BM_VERTS_OF_MESH,
      BM_EDGES_OF_MESH,
      BM_FACES_OF_MESH,
  };

  const bool sels[3] = {
      (selectmode & SCE_SELECT_VERTEX) != 0,
      (selectmode & SCE_SELECT_EDGE) != 0,
      (selectmode & SCE_SELECT_FACE) != 0,
  };
  int i;
  bool changed = false;

  /* Use tag flag to remember what was hidden before all is revealed.
   * BM_ELEM_HIDDEN --> BM_ELEM_TAG */
  for (i = 0; i < 3; i++) {
    BMIter iter;
    BMElem *ele;

    BM_ITER_MESH (ele, &iter, bm, iter_types[i]) {
      if (BM_elem_flag_test(ele, BM_ELEM_HIDDEN)) {
        BM_elem_flag_enable(ele, BM_ELEM_TAG);
        changed = true;
      }
      else {
        BM_elem_flag_disable(ele, BM_ELEM_TAG);
      }
    }
  }

  if (!changed) {
    return false;
  }

  /* Reveal everything */
  EDBM_flag_disable_all(bm, BM_ELEM_HIDDEN);

  /* Select relevant just-revealed elements */
  for (i = 0; i < 3; i++) {
    BMIter iter;
    BMElem *ele;

    if (!sels[i]) {
      continue;
    }

    BM_ITER_MESH (ele, &iter, bm, iter_types[i]) {
      if (BM_elem_flag_test(ele, BM_ELEM_TAG)) {
        BM_elem_select_set(bm, ele, select);
      }
    }
  }

  if (bm->uv_select_sync_valid) {
    /* NOTE(@ideasman42): this could/should use the "sticky" tool setting.
     * Although in practice it's OK to assume "connected" sticky in this case. */
    const int cd_loop_uv_offset = CustomData_get_offset(&bm->ldata, CD_PROP_FLOAT2);
    if (cd_loop_uv_offset == -1) {
      /* Not expected but not an error either, clear if the UV's have been removed. */
      EDBM_uvselect_clear(bm);
    }
    else {
      BMIter iter;
      BMFace *f;

      if (selectmode & SCE_SELECT_VERTEX) {
        BM_ITER_MESH (f, &iter, bm, BM_FACES_OF_MESH) {
          BMLoop *l_iter, *l_first;
          l_iter = l_first = BM_FACE_FIRST_LOOP(f);
          do {
            if (BM_elem_flag_test(l_iter->v, BM_ELEM_TAG)) {
              BM_loop_vert_uvselect_set_shared(bm, l_iter, select, cd_loop_uv_offset);
            }
          } while ((l_iter = l_iter->next) != l_first);
        }
      }
      else if (selectmode & SCE_SELECT_EDGE) {
        BM_ITER_MESH (f, &iter, bm, BM_FACES_OF_MESH) {
          BMLoop *l_iter, *l_first;
          l_iter = l_first = BM_FACE_FIRST_LOOP(f);
          do {
            if (BM_elem_flag_test(l_iter->e, BM_ELEM_TAG)) {
              BM_loop_edge_uvselect_set_shared(bm, l_iter, select, cd_loop_uv_offset);
            }
          } while ((l_iter = l_iter->next) != l_first);
        }
      }
      else {
        BM_ITER_MESH (f, &iter, bm, BM_FACES_OF_MESH) {
          if (BM_elem_flag_test(f, BM_ELEM_TAG)) {
            BM_face_uvselect_set_shared(bm, f, select, cd_loop_uv_offset);
          }
        }
      }

      BM_mesh_uvselect_mode_flush(bm);
    }
  }

  EDBM_selectmode_flush(bm, selectmode);

  /* hidden faces can have invalid normals */
  EDBM_mesh_normals_update(bm);

  return true;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Update API
 * \{ */

void EDBM_mesh_normals_update_ex(BMesh *bm, const BMeshNormalsUpdate_Params *params)
{
  BM_mesh_normals_update_ex(bm, params);
}

void EDBM_mesh_normals_update(BMesh *bm)
{
  BMeshNormalsUpdate_Params params{};
  params.face_normals = true;
  EDBM_mesh_normals_update_ex(bm, &params);
}

void EDBM_stats_update(BMesh *bm)
{
  const char iter_types[3] = {
      BM_VERTS_OF_MESH,
      BM_EDGES_OF_MESH,
      BM_FACES_OF_MESH,
  };

  BMIter iter;
  BMElem *ele;
  int *tots[3];
  int i;

  tots[0] = &bm->totvertsel;
  tots[1] = &bm->totedgesel;
  tots[2] = &bm->totfacesel;

  bm->totvertsel = bm->totedgesel = bm->totfacesel = 0;

  for (i = 0; i < 3; i++) {
    ele = static_cast<BMElem *>(BM_iter_new(&iter, bm, iter_types[i], nullptr));
    for (; ele; ele = static_cast<BMElem *>(BM_iter_step(&iter))) {
      if (BM_elem_flag_test(ele, BM_ELEM_SELECT)) {
        (*tots[i])++;
      }
    }
  }
}

void EDBM_update(Mesh *mesh, const EDBMUpdate_Params *params)
{
  EditMesh *em = mesh->runtime->edit_mesh.get();
  BMesh *bm = BKE_editmesh_bmesh_get_for_write(mesh);
  /* Order of calling isn't important. */
  DEG_id_tag_update(&mesh->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GEOM | ND_DATA, &mesh->id);

  if (params->calc_normals && params->calc_looptris) {
    /* Calculating both has some performance gains. */
    BKE_editmesh_looptris_and_normals_calc(em, bm);
  }
  else {
    if (params->calc_normals) {
      EDBM_mesh_normals_update(bm);
    }

    if (params->calc_looptris) {
      BKE_editmesh_looptris_calc(em, bm);
    }
  }

  if (params->is_destructive) {
    /* TODO(@ideasman42): we may be able to remove this now! */
    // BM_mesh_elem_table_free(bm, BM_ALL_NOLOOP);
  }
  else {
    /* in debug mode double check we didn't need to recalculate */
    BLI_assert(BM_mesh_elem_table_check(bm) == true);
  }
  if (bm->spacearr_dirty & BM_SPACEARR_BMO_SET) {
    BM_lnorspace_invalidate(bm, false);
    bm->spacearr_dirty &= ~BM_SPACEARR_BMO_SET;
  }

#ifndef NDEBUG
  {
    for (BMEditSelection &ese : bm->selected) {
      BLI_assert(BM_elem_flag_test(ese.ele, BM_ELEM_SELECT));
    }
  }
#endif
}

void EDBM_update_extern(Mesh *mesh, const bool do_tessellation, const bool is_destructive)
{
  /* Python may assign `BMesh.select_mode`, apply it to the edit-mesh.
   * Since Python doesn't expose the edit-mesh, see: #166007. */
  EditMesh *em = mesh->runtime->edit_mesh.get();
  const BMesh *bm = BKE_editmesh_bmesh_get(mesh);
  if (em->selectmode != bm->selectmode) {
    em->selectmode = bm->selectmode;
    DEG_id_tag_update(&mesh->id, ID_RECALC_SELECT);
    WM_main_add_notifier(NC_GEOM | ND_SELECT, &mesh->id);
  }

  EDBMUpdate_Params params{};
  params.calc_looptris = do_tessellation;
  params.calc_normals = false;
  params.is_destructive = is_destructive;
  EDBM_update(mesh, &params);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Operator Helpers
 * \{ */

bool EDBM_view3d_poll(bContext *C)
{
  if (ED_operator_editmesh(C) && ED_operator_view3d_active(C)) {
    return true;
  }

  return false;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name BMesh Element API
 * \{ */

BMElem *EDBM_elem_from_selectmode(EditMesh *em, BMVert *eve, BMEdge *eed, BMFace *efa)
{
  if ((em->selectmode & SCE_SELECT_VERTEX) && eve) {
    return reinterpret_cast<BMElem *>(eve);
  }
  if ((em->selectmode & SCE_SELECT_EDGE) && eed) {
    return reinterpret_cast<BMElem *>(eed);
  }
  if ((em->selectmode & SCE_SELECT_FACE) && efa) {
    return reinterpret_cast<BMElem *>(efa);
  }
  return nullptr;
}

int EDBM_elem_to_index_any(BMesh *bm, BMElem *ele)
{
  int index = BM_elem_index_get(ele);

  if (ele->head.htype == BM_VERT) {
    BLI_assert(!(bm->elem_index_dirty & BM_VERT));
  }
  else if (ele->head.htype == BM_EDGE) {
    BLI_assert(!(bm->elem_index_dirty & BM_EDGE));
    index += bm->totvert;
  }
  else if (ele->head.htype == BM_FACE) {
    BLI_assert(!(bm->elem_index_dirty & BM_FACE));
    index += bm->totvert + bm->totedge;
  }
  else {
    BLI_assert(0);
  }

  return index;
}

BMElem *EDBM_elem_from_index_any(BMesh *bm, uint index)
{
  if (index < bm->totvert) {
    return reinterpret_cast<BMElem *>(BM_vert_at_index_find_or_table(bm, index));
  }
  index -= bm->totvert;
  if (index < bm->totedge) {
    return reinterpret_cast<BMElem *>(BM_edge_at_index_find_or_table(bm, index));
  }
  index -= bm->totedge;
  if (index < bm->totface) {
    return reinterpret_cast<BMElem *>(BM_face_at_index_find_or_table(bm, index));
  }

  return nullptr;
}

int EDBM_elem_to_index_any_multi(const Main &bmain,
                                 const Scene *scene,
                                 ViewLayer *view_layer,
                                 EditMesh *em,
                                 BMElem *ele,
                                 int *r_object_index)
{
  int elem_index = -1;
  *r_object_index = -1;
  Vector<Base *> bases = BKE_view_layer_array_from_bases_in_edit_mode(
      bmain, scene, view_layer, nullptr);
  for (const int base_index : bases.index_range()) {
    Base *base_iter = bases[base_index];
    if (BKE_editmesh_from_object(base_iter->object) == em) {
      BMesh *bm = BKE_editmesh_bmesh_ensure(base_iter->object);
      *r_object_index = base_index;
      elem_index = EDBM_elem_to_index_any(bm, ele);
      break;
    }
  }
  return elem_index;
}

BMElem *EDBM_elem_from_index_any_multi(const Main &bmain,
                                       const Scene *scene,
                                       ViewLayer *view_layer,
                                       uint object_index,
                                       uint elem_index,
                                       Object **r_obedit)
{
  Vector<Base *> bases = BKE_view_layer_array_from_bases_in_edit_mode(
      bmain, scene, view_layer, nullptr);
  *r_obedit = nullptr;
  Object *obedit = (object_index < bases.size()) ? bases[object_index]->object : nullptr;
  if (obedit != nullptr) {
    BMesh *bm = BKE_editmesh_bmesh_ensure(obedit);
    BMElem *ele = EDBM_elem_from_index_any(bm, elem_index);
    if (ele != nullptr) {
      *r_obedit = obedit;
      return ele;
    }
  }
  return nullptr;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name BMesh BVH API
 * \{ */

static BMFace *edge_ray_cast(const BMBVHTree *tree,
                             const float co[3],
                             const float dir[3],
                             float *r_hitout,
                             const BMEdge *e,
                             float *r_dist)
{
  BMFace *f = BKE_bmbvh_ray_cast(tree, co, dir, 0.0f, r_dist, r_hitout, nullptr);

  if (f && BM_edge_in_face(e, f)) {
    return nullptr;
  }

  return f;
}

static void scale_point(float c1[3], const float p[3], const float s)
{
  sub_v3_v3(c1, p);
  mul_v3_fl(c1, s);
  add_v3_v3(c1, p);
}

bool BMBVH_EdgeVisible(const BMBVHTree *tree,
                       const BMEdge *e,
                       const Depsgraph *depsgraph,
                       const ARegion *region,
                       const View3D *v3d,
                       const Object *obedit)
{
  BMFace *f;
  float co1[3], co2[3], co3[3], dir1[3], dir2[3], dir3[3];
  float origin[3], invmat[4][4];
  float epsilon = 0.01f;
  float end[3];
  const float mval_f[2] = {
      region->winx / 2.0f,
      region->winy / 2.0f,
  };

  ED_view3d_win_to_segment_clipped(depsgraph, region, v3d, mval_f, origin, end, false);

  invert_m4_m4(invmat, obedit->object_to_world().ptr());
  mul_m4_v3(invmat, origin);

  copy_v3_v3(co1, e->v1->co);
  mid_v3_v3v3(co2, e->v1->co, e->v2->co);
  copy_v3_v3(co3, e->v2->co);

  scale_point(co1, co2, 0.99);
  scale_point(co3, co2, 0.99);

  /* OK, idea is to generate rays going from the three points on the edge (v1, mid, v2) to the
   * camera origin. */
  sub_v3_v3v3(dir1, origin, co1);
  sub_v3_v3v3(dir2, origin, co2);
  sub_v3_v3v3(dir3, origin, co3);

  /* This prevents the ray shooting behind the camera. */
  float dist1 = len_v3(dir1);
  float dist2 = len_v3(dir2);
  float dist3 = len_v3(dir3);

  normalize_v3_length(dir1, epsilon);
  normalize_v3_length(dir2, epsilon);
  normalize_v3_length(dir3, epsilon);

  /* Offset coordinates slightly along view vectors,
   * to avoid hitting the faces that own the edge. */
  add_v3_v3v3(co1, co1, dir1);
  add_v3_v3v3(co2, co2, dir2);
  add_v3_v3v3(co3, co3, dir3);

  normalize_v3(dir1);
  normalize_v3(dir2);
  normalize_v3(dir3);

  /* do three samplings: left, middle, right */
  f = edge_ray_cast(tree, co1, dir1, nullptr, e, &dist1);
  if (f && !edge_ray_cast(tree, co2, dir2, nullptr, e, &dist2)) {
    return true;
  }
  if (f && !edge_ray_cast(tree, co3, dir3, nullptr, e, &dist3)) {
    return true;
  }
  if (!f) {
    return true;
  }

  return false;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name BMesh Vertex Projection API
 * \{ */

void EDBM_project_snap_verts(bContext *C, Depsgraph *depsgraph, ARegion *region, Object *obedit)
{
  using namespace blender::ed;
  BMIter iter;
  BMVert *eve;

  ED_view3d_init_mats_rv3d(obedit, static_cast<RegionView3D *>(region->regiondata));
  BMesh *bm = BKE_editmesh_bmesh_ensure(obedit);

  const Scene *scene = CTX_data_scene(C);
  transform::SnapObjectContext *snap_context = transform::snap_object_context_create();

  eSnapTargetOP target_op = SCE_SNAP_TARGET_NOT_ACTIVE;
  const int snap_flag = scene->toolsettings->snap_flag;

  SET_FLAG_FROM_TEST(
      target_op, !(snap_flag & SCE_SNAP_TO_INCLUDE_EDITED), SCE_SNAP_TARGET_NOT_EDITED);
  SET_FLAG_FROM_TEST(
      target_op, !(snap_flag & SCE_SNAP_TO_INCLUDE_NONEDITED), SCE_SNAP_TARGET_NOT_NONEDITED);
  SET_FLAG_FROM_TEST(
      target_op, (snap_flag & SCE_SNAP_TO_ONLY_SELECTABLE), SCE_SNAP_TARGET_ONLY_SELECTABLE);

  BM_ITER_MESH (eve, &iter, bm, BM_VERTS_OF_MESH) {
    if (BM_elem_flag_test(eve, BM_ELEM_SELECT)) {
      float mval[2], co_proj[3];
      if (ED_view3d_project_float_object(region, eve->co, mval, V3D_PROJ_TEST_NOP) ==
          V3D_PROJ_RET_OK)
      {
        transform::SnapObjectParams params{};
        params.snap_target_select = target_op;
        params.edit_mode_type = transform ::SNAP_GEOM_FINAL;
        params.occlusion_test = transform ::SNAP_OCCLUSION_AS_SEEM;
        if (transform::snap_object_project_view3d(snap_context,
                                                  depsgraph,
                                                  region,
                                                  CTX_wm_view3d(C),
                                                  SCE_SNAP_TO_FACE,
                                                  &params,
                                                  nullptr,
                                                  mval,
                                                  nullptr,
                                                  nullptr,
                                                  co_proj,
                                                  nullptr))
        {
          mul_v3_m4v3(eve->co, obedit->world_to_object().ptr(), co_proj);
        }
      }
    }
  }

  transform::snap_object_context_destroy(snap_context);
}

/** \} */

bool EDBM_smooth_vert(BMesh *bm, wmOperator *op)
{
  return EDBM_op_callf(bm,
                       op,
                       "smooth_vert verts=%hv factor=%f mirror_clip_x=%b mirror_clip_y=%b "
                       "mirror_clip_z=%b "
                       "clip_dist=%f use_axis_x=%b use_axis_y=%b use_axis_z=%b",
                       BM_ELEM_TAG,
                       1.0,
                       false,
                       false,
                       false,
                       0.1,
                       true,
                       true,
                       true);
}

/* -------------------------------------------------------------------- */
/** \name Evaluated Mesh Mapping
 * \{ */

namespace ed::mesh {

IndexMask visible_mapped_elements(const Span<int> orig_indices,
                                  const Span<bool> hide,
                                  const int eval_num,
                                  IndexMaskMemory &memory)
{
  if (orig_indices.is_empty()) {
    /* The evaluated elements are the original elements. */
    return hide.is_empty() ? IndexMask(eval_num) : IndexMask::from_bools_inverse(hide, memory);
  }
  return IndexMask::from_predicate(IndexMask(eval_num), memory, [&](const int i) {
    const int orig = orig_indices[i];
    return orig != ORIGINDEX_NONE && (hide.is_empty() || !hide[orig]);
  });
}

}  // namespace ed::mesh

/** \} */

}  // namespace blender
