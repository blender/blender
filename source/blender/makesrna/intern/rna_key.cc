/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_key_types.h"
#include "DNA_scene_types.h"

#include "BLI_math_rotation_c.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "WM_types.hh"

#include "rna_internal.hh"

namespace blender {

static const EnumPropertyItem rna_enum_keyblock_type_items_data[] = {
    {KEY_LINEAR, "KEY_LINEAR", 0, "Linear", ""},
    {KEY_CARDINAL, "KEY_CARDINAL", 0, "Cardinal", ""},
    {KEY_CATMULL_ROM, "KEY_CATMULL_ROM", 0, "Catmull-Rom", ""},
    {KEY_BSPLINE, "KEY_BSPLINE", 0, "BSpline", ""},
};

const Span<EnumPropertyItem> rna_enum_keyblock_type_items = rna_enum_keyblock_type_items_data;

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <algorithm>
#  include <cstddef>
#  include <fmt/format.h>

#  include "BLT_translation.hh"

#  include "DNA_curve_types.h"
#  include "DNA_lattice_types.h"
#  include "DNA_mesh_types.h"
#  include "DNA_object_types.h"

#  include "BLI_listbase.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"
#  include "BLI_string_utils.hh"

#  include "BKE_global.hh"
#  include "BKE_key.hh"
#  include "BKE_main.hh"

#  include "DEG_depsgraph.hh"

#  include "WM_api.hh"
#  include "WM_types.hh"

namespace blender {

static Key *rna_ShapeKey_find_key(ID *id)
{
  switch (GS(id->name)) {
    case ID_CU_LEGACY:
      return (id_cast<Curve *>(id))->key;
    case ID_KE:
      return id_cast<Key *>(id);
    case ID_LT:
      return (id_cast<Lattice *>(id))->key;
    case ID_ME:
      return (id_cast<Mesh *>(id))->key;
    case ID_OB:
      return BKE_key_from_object(id_cast<Object *>(id));
    default:
      return nullptr;
  }
}

static void rna_ShapeKey_name_set(PointerRNA *ptr, const char *value)
{
  KeyBlock *kb = static_cast<KeyBlock *>(ptr->data);

  BLI_assert(ptr->owner_id);
  /* make sure the name is truly unique */
  Key *key = rna_ShapeKey_find_key(ptr->owner_id);
  BKE_keyblock_rename(*key->id.owner_bmain_for_write(), key, kb, value);
}

static float rna_ShapeKey_frame_get(PointerRNA *ptr)
{
  KeyBlock *kb = static_cast<KeyBlock *>(ptr->data);
  return kb->pos * 100.0f; /* Because pos is ctime/100... */
}

static void rna_ShapeKey_value_set(PointerRNA *ptr, float value)
{
  KeyBlock *data = static_cast<KeyBlock *>(ptr->data);
  CLAMP(value, data->slidermin, data->slidermax);
  data->curval = value;
}

static void rna_ShapeKey_value_range(
    PointerRNA *ptr, float *min, float *max, float * /*softmin*/, float * /*softmax*/)
{
  KeyBlock *data = static_cast<KeyBlock *>(ptr->data);

  *min = data->slidermin;
  *max = data->slidermax;
}

/* epsilon for how close one end of shapekey range can get to the other */
#  define SHAPEKEY_SLIDER_TOL 0.001f

static void rna_ShapeKey_slider_min_range(
    PointerRNA *ptr, float *min, float *max, float * /*softmin*/, float * /*softmax*/)
{
  KeyBlock *data = static_cast<KeyBlock *>(ptr->data);

  *min = -10.0f;
  *max = data->slidermax - SHAPEKEY_SLIDER_TOL;
}

static void rna_ShapeKey_slider_min_set(PointerRNA *ptr, float value)
{
  KeyBlock *data = static_cast<KeyBlock *>(ptr->data);
  float min, max, softmin, softmax;

  rna_ShapeKey_slider_min_range(ptr, &min, &max, &softmin, &softmax);
  CLAMP(value, min, max);
  data->slidermin = value;
}

static void rna_ShapeKey_slider_max_range(
    PointerRNA *ptr, float *min, float *max, float * /*softmin*/, float * /*softmax*/)
{
  KeyBlock *data = static_cast<KeyBlock *>(ptr->data);

  *min = data->slidermin + SHAPEKEY_SLIDER_TOL;
  *max = 10.0f;
}

static void rna_ShapeKey_slider_max_set(PointerRNA *ptr, float value)
{
  KeyBlock *data = static_cast<KeyBlock *>(ptr->data);
  float min, max, softmin, softmax;

  rna_ShapeKey_slider_max_range(ptr, &min, &max, &softmin, &softmax);
  CLAMP(value, min, max);
  data->slidermax = value;
}

#  undef SHAPEKEY_SLIDER_TOL

/* ***** Normals accessors for shape-keys. ***** */
/* NOTE: with this we may recompute several times the same data, should we want to access verts,
 *       then faces, then loops normals... However,
 *       such case looks rather unlikely - and not worth adding some kind of caching in key-blocks.
 */

static Mesh *rna_KeyBlock_normals_get_mesh(const PointerRNA *ptr, ID *id)
{
  Key *key = rna_ShapeKey_find_key((id == nullptr && ptr != nullptr) ? ptr->owner_id : id);
  id = key ? key->from : nullptr;

  if (id != nullptr) {
    switch (GS(id->name)) {
      case ID_ME:
        return id_cast<Mesh *>(id);
      case ID_OB: {
        Object *ob = id_cast<Object *>(id);
        if (ob->type == OB_MESH) {
          return id_cast<Mesh *>(ob->data);
        }
      }
      default:
        break;
    }
  }

  return nullptr;
}

static int rna_KeyBlock_normals_vert_len(const PointerRNA *ptr,
                                         int length[RNA_MAX_ARRAY_DIMENSION])
{
  const Mesh *mesh = rna_KeyBlock_normals_get_mesh(ptr, nullptr);

  length[0] = mesh ? mesh->verts_num : 0;
  length[1] = 3;

  return (length[0] * length[1]);
}

static void rna_KeyBlock_normals_vert_calc(ID *id,
                                           KeyBlock *data,
                                           float **normals,
                                           int *normals_num)
{
  Mesh *mesh = rna_KeyBlock_normals_get_mesh(nullptr, id);

  *normals_num = (mesh ? mesh->verts_num : 0) * 3;

  if (ELEM(nullptr, mesh, data) || (mesh->verts_num == 0)) {
    *normals = nullptr;
    return;
  }

  *normals = MEM_new_array_uninitialized<float>(size_t(*normals_num), __func__);

  BKE_keyblock_mesh_calc_normals(
      data, mesh, reinterpret_cast<float (*)[3]>(*normals), nullptr, nullptr);
}

static int rna_KeyBlock_normals_poly_len(const PointerRNA *ptr,
                                         int length[RNA_MAX_ARRAY_DIMENSION])
{
  const Mesh *mesh = rna_KeyBlock_normals_get_mesh(ptr, nullptr);

  length[0] = mesh ? mesh->faces_num : 0;
  length[1] = 3;

  return (length[0] * length[1]);
}

static void rna_KeyBlock_normals_poly_calc(ID *id,
                                           KeyBlock *data,
                                           float **normals,
                                           int *normals_num)
{
  Mesh *mesh = rna_KeyBlock_normals_get_mesh(nullptr, id);

  *normals_num = (mesh ? mesh->faces_num : 0) * 3;

  if (ELEM(nullptr, mesh, data) || (mesh->faces_num == 0)) {
    *normals = nullptr;
    return;
  }

  *normals = MEM_new_array_uninitialized<float>(size_t(*normals_num), __func__);

  BKE_keyblock_mesh_calc_normals(
      data, mesh, nullptr, reinterpret_cast<float (*)[3]>(*normals), nullptr);
}

static int rna_KeyBlock_normals_loop_len(const PointerRNA *ptr,
                                         int length[RNA_MAX_ARRAY_DIMENSION])
{
  const Mesh *mesh = rna_KeyBlock_normals_get_mesh(ptr, nullptr);

  length[0] = mesh ? mesh->corners_num : 0;
  length[1] = 3;

  return (length[0] * length[1]);
}

static void rna_KeyBlock_normals_loop_calc(ID *id,
                                           KeyBlock *data,
                                           float **normals,
                                           int *normals_num)
{
  Mesh *mesh = rna_KeyBlock_normals_get_mesh(nullptr, id);

  *normals_num = (mesh ? mesh->corners_num : 0) * 3;

  if (ELEM(nullptr, mesh, data) || (mesh->corners_num == 0)) {
    *normals = nullptr;
    return;
  }

  *normals = MEM_new_array_uninitialized<float>(size_t(*normals_num), __func__);

  BKE_keyblock_mesh_calc_normals(
      data, mesh, nullptr, nullptr, reinterpret_cast<float (*)[3]>(*normals));
}

PointerRNA rna_object_shapekey_index_get(ID *id, int value)
{
  Key *key = rna_ShapeKey_find_key(id);
  KeyBlock *kb = nullptr;

  if (key && value < key->totkey) {
    kb = static_cast<KeyBlock *>(BLI_findlink(&key->block, value));
  }

  PointerRNA ptr = RNA_pointer_create_discrete(id, RNA_ShapeKey, kb);
  return ptr;
}

int rna_object_shapekey_index_set(ID *id, PointerRNA value, int current)
{
  Key *key = rna_ShapeKey_find_key(id);

  if (key) {
    int a = BLI_findindex(&key->block, value.data);
    if (a != -1) {
      return a;
    }
  }

  return current;
}

static PointerRNA rna_ShapeKey_relative_key_get(PointerRNA *ptr)
{
  KeyBlock *kb = static_cast<KeyBlock *>(ptr->data);

  return rna_object_shapekey_index_get(ptr->owner_id, kb->relative);
}

static void rna_ShapeKey_relative_key_set(PointerRNA *ptr,
                                          PointerRNA value,
                                          ReportList * /*reports*/)
{
  KeyBlock *kb = static_cast<KeyBlock *>(ptr->data);

  kb->relative = rna_object_shapekey_index_set(ptr->owner_id, value, kb->relative);
}

static void rna_ShapeKeyPoint_co_get(PointerRNA *ptr, float *values)
{
  float *vec = static_cast<float *>(ptr->data);

  values[0] = vec[0];
  values[1] = vec[1];
  values[2] = vec[2];
}

static void rna_ShapeKeyPoint_co_set(PointerRNA *ptr, const float *values)
{
  float *vec = static_cast<float *>(ptr->data);

  vec[0] = values[0];
  vec[1] = values[1];
  vec[2] = values[2];
}

static float rna_ShapeKeyCurvePoint_tilt_get(PointerRNA *ptr)
{
  float *vec = static_cast<float *>(ptr->data);
  return vec[3];
}

static void rna_ShapeKeyCurvePoint_tilt_set(PointerRNA *ptr, float value)
{
  float *vec = static_cast<float *>(ptr->data);
  vec[3] = value;
}

static float rna_ShapeKeyCurvePoint_radius_get(PointerRNA *ptr)
{
  float *vec = static_cast<float *>(ptr->data);
  return vec[4];
}

static void rna_ShapeKeyCurvePoint_radius_set(PointerRNA *ptr, float value)
{
  float *vec = static_cast<float *>(ptr->data);
  CLAMP_MIN(value, 0.0f);
  vec[4] = value;
}

static void rna_ShapeKeyBezierPoint_co_get(PointerRNA *ptr, float *values)
{
  float *vec = static_cast<float *>(ptr->data);

  values[0] = vec[0 + 3];
  values[1] = vec[1 + 3];
  values[2] = vec[2 + 3];
}

static void rna_ShapeKeyBezierPoint_co_set(PointerRNA *ptr, const float *values)
{
  float *vec = static_cast<float *>(ptr->data);

  vec[0 + 3] = values[0];
  vec[1 + 3] = values[1];
  vec[2 + 3] = values[2];
}

static void rna_ShapeKeyBezierPoint_handle_1_co_get(PointerRNA *ptr, float *values)
{
  float *vec = static_cast<float *>(ptr->data);

  values[0] = vec[0];
  values[1] = vec[1];
  values[2] = vec[2];
}

static void rna_ShapeKeyBezierPoint_handle_1_co_set(PointerRNA *ptr, const float *values)
{
  float *vec = static_cast<float *>(ptr->data);

  vec[0] = values[0];
  vec[1] = values[1];
  vec[2] = values[2];
}

static void rna_ShapeKeyBezierPoint_handle_2_co_get(PointerRNA *ptr, float *values)
{
  float *vec = static_cast<float *>(ptr->data);

  values[0] = vec[6 + 0];
  values[1] = vec[6 + 1];
  values[2] = vec[6 + 2];
}

static void rna_ShapeKeyBezierPoint_handle_2_co_set(PointerRNA *ptr, const float *values)
{
  float *vec = static_cast<float *>(ptr->data);

  vec[6 + 0] = values[0];
  vec[6 + 1] = values[1];
  vec[6 + 2] = values[2];
}

static float rna_ShapeKeyBezierPoint_tilt_get(PointerRNA *ptr)
{
  float *vec = static_cast<float *>(ptr->data);
  return vec[9];
}

static void rna_ShapeKeyBezierPoint_tilt_set(PointerRNA *ptr, float value)
{
  float *vec = static_cast<float *>(ptr->data);
  vec[9] = value;
}

static float rna_ShapeKeyBezierPoint_radius_get(PointerRNA *ptr)
{
  float *vec = static_cast<float *>(ptr->data);
  return vec[10];
}

static void rna_ShapeKeyBezierPoint_radius_set(PointerRNA *ptr, float value)
{
  float *vec = static_cast<float *>(ptr->data);
  CLAMP_MIN(value, 0.0f);
  vec[10] = value;
}

/* Indexing and iteration of Curve points through sub-curves. */
struct NurbInfo {
  Nurb *nu;
  int nurb_size, nurb_elem_step;

  /* Current index in the Nurb */
  int nurb_index;

  /* Total index as item and element. */
  int item_index, elem_index;
};

StructRNA *rna_ShapeKey_curve_point_type(Nurb *nu)
{
  if (nu->bezt) {
    return RNA_ShapeKeyBezierPoint;
  }
  return RNA_ShapeKeyCurvePoint;
}

static void rna_ShapeKey_NurbInfo_init(NurbInfo *r_info, Nurb *nu)
{
  r_info->nu = nu;

  if (nu->bezt) {
    r_info->nurb_size = nu->pntsu;
    r_info->nurb_elem_step = KEYELEM_ELEM_LEN_BEZTRIPLE;
  }
  else {
    r_info->nurb_size = nu->pntsu * nu->pntsv;
    r_info->nurb_elem_step = KEYELEM_ELEM_LEN_BPOINT;
  }
}

static void rna_ShapeKey_NurbInfo_step(NurbInfo *r_info,
                                       Nurb *nu,
                                       int *p_raw_index,
                                       bool input_elem)
{
  rna_ShapeKey_NurbInfo_init(r_info, nu);

  if (input_elem) {
    r_info->nurb_index = std::min(r_info->nurb_size, *p_raw_index / r_info->nurb_elem_step);
    *p_raw_index -= r_info->nurb_size * r_info->nurb_elem_step;
  }
  else {
    r_info->nurb_index = std::min(r_info->nurb_size, *p_raw_index);
    *p_raw_index -= r_info->nurb_size;
  }

  r_info->item_index += r_info->nurb_index;
  r_info->elem_index += r_info->nurb_index * r_info->nurb_elem_step;
}

static void rna_ShapeKey_NurbInfo_find_index(Key *key,
                                             int raw_index,
                                             bool input_elem,
                                             NurbInfo *r_info)
{
  Curve *cu = id_cast<Curve *>(key->from);

  memset(r_info, 0, sizeof(*r_info));

  for (Nurb *nu = cu->nurb.first(); nu && raw_index >= 0; nu = nu->next) {
    rna_ShapeKey_NurbInfo_step(r_info, nu, &raw_index, input_elem);
  }
}

static int rna_ShapeKey_curve_find_index(Key *key, int elem_index)
{
  NurbInfo info;
  rna_ShapeKey_NurbInfo_find_index(key, elem_index, true, &info);
  return info.item_index;
}

struct ShapeKeyCurvePoint {
  StructRNA *type;
  void *data;
};

/* Build a mapping array for Curve objects with mixed sub-curve types. */
static void rna_ShapeKey_data_begin_mixed(
    CollectionPropertyIterator *iter, PointerRNA *ptr, Key *key, KeyBlock *kb, Curve *cu)
{
  int point_count = rna_ShapeKey_curve_find_index(key, kb->totelem);

  ShapeKeyCurvePoint *points = MEM_new_array_uninitialized<ShapeKeyCurvePoint>(size_t(point_count),
                                                                               __func__);

  char *databuf = static_cast<char *>(kb->data);
  int items_left = point_count;
  NurbInfo info = {nullptr};

  for (Nurb *nu = cu->nurb.first(); nu && items_left > 0; nu = nu->next) {
    ShapeKeyCurvePoint *nurb_points = points + info.item_index;
    char *nurb_data = databuf + info.elem_index * key->elemsize;

    rna_ShapeKey_NurbInfo_step(&info, nu, &items_left, false);

    StructRNA *type = rna_ShapeKey_curve_point_type(nu);

    for (int i = 0; i < info.nurb_index; i++) {
      nurb_points[i].type = type;
      nurb_points[i].data = nurb_data + i * info.nurb_elem_step * key->elemsize;
    }
  }

  rna_iterator_array_begin(iter, ptr, points, sizeof(*points), point_count, true, nullptr);
}

static void rna_ShapeKey_data_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Key *key = rna_ShapeKey_find_key(ptr->owner_id);
  KeyBlock *kb = static_cast<KeyBlock *>(ptr->data);
  int tot = kb->totelem, size = key->elemsize;

  if (GS(key->from->name) == ID_CU_LEGACY && tot > 0) {
    Curve *cu = id_cast<Curve *>(key->from);
    StructRNA *type = nullptr;
    NurbInfo info = {nullptr};

    /* Check if all sub-curves have the same type. */
    for (Nurb &nu : cu->nurb) {
      if (type == nullptr) {
        type = rna_ShapeKey_curve_point_type(&nu);
        rna_ShapeKey_NurbInfo_init(&info, &nu);
      }
      else if (type != rna_ShapeKey_curve_point_type(&nu)) {
        type = nullptr;
        break;
      }
    }

    /* If types are mixed, build a mapping array. */
    if (type == nullptr) {
      rna_ShapeKey_data_begin_mixed(iter, ptr, key, kb, cu);
      return;
    }
    tot /= info.nurb_elem_step;
    size *= info.nurb_elem_step;
  }

  rna_iterator_array_begin(iter, ptr, kb->data, size, tot, false, nullptr);
}

static int rna_ShapeKey_data_length(PointerRNA *ptr)
{
  Key *key = rna_ShapeKey_find_key(ptr->owner_id);
  KeyBlock *kb = static_cast<KeyBlock *>(ptr->data);
  int tot = kb->totelem;

  if (GS(key->from->name) == ID_CU_LEGACY) {
    tot = rna_ShapeKey_curve_find_index(key, tot);
  }

  return tot;
}

static PointerRNA rna_ShapeKey_data_get(CollectionPropertyIterator *iter)
{
  Key *key = rna_ShapeKey_find_key(iter->parent.owner_id);
  void *ptr = rna_iterator_array_get(iter);
  StructRNA *type = RNA_ShapeKeyPoint;

  /* If data_begin allocated a mapping array, access it. */
  if (iter->internal.array.free_ptr) {
    ShapeKeyCurvePoint *point = static_cast<ShapeKeyCurvePoint *>(ptr);

    return RNA_pointer_create_with_parent(iter->parent, point->type, point->data);
  }

  if (GS(key->from->name) == ID_CU_LEGACY) {
    Curve *cu = id_cast<Curve *>(key->from);

    type = rna_ShapeKey_curve_point_type(cu->nurb.first());
  }

  return RNA_pointer_create_with_parent(iter->parent, type, ptr);
}

bool rna_ShapeKey_data_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  Key *key = rna_ShapeKey_find_key(ptr->owner_id);
  KeyBlock *kb = static_cast<KeyBlock *>(ptr->data);
  int elemsize = key->elemsize;
  char *databuf = static_cast<char *>(kb->data);

  *r_ptr = {};

  if (index < 0) {
    return false;
  }

  if (GS(key->from->name) == ID_CU_LEGACY) {
    NurbInfo info;
    rna_ShapeKey_NurbInfo_find_index(key, index, false, &info);

    if (info.nu && info.nurb_index < info.nurb_size) {
      StructRNA *type = rna_ShapeKey_curve_point_type(info.nu);

      rna_pointer_create_with_ancestors(*ptr, type, databuf + elemsize * info.elem_index, *r_ptr);
      return true;
    }
  }
  else {
    if (index < kb->totelem) {
      rna_pointer_create_with_ancestors(
          *ptr, RNA_ShapeKeyPoint, databuf + elemsize * index, *r_ptr);
      return true;
    }
  }

  return false;
}

static void rna_ShapeKey_points_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Key *key = rna_ShapeKey_find_key(ptr->owner_id);
  KeyBlock *kb = static_cast<KeyBlock *>(ptr->data);
  int tot = kb->totelem;

  if (GS(key->from->name) == ID_CU_LEGACY) {
    /* Legacy curves have only curve points and bezier points. */
    tot = 0;
  }
  rna_iterator_array_begin(iter, ptr, kb->data, key->elemsize, tot, false, nullptr);
}

static int rna_ShapeKey_points_length(PointerRNA *ptr)
{
  Key *key = rna_ShapeKey_find_key(ptr->owner_id);
  KeyBlock *kb = static_cast<KeyBlock *>(ptr->data);
  int tot = kb->totelem;

  if (GS(key->from->name) == ID_CU_LEGACY) {
    /* Legacy curves have only curve points and bezier points. */
    tot = 0;
  }

  return tot;
}

bool rna_ShapeKey_points_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  Key *key = rna_ShapeKey_find_key(ptr->owner_id);
  KeyBlock *kb = static_cast<KeyBlock *>(ptr->data);
  int elemsize = key->elemsize;
  char *databuf = static_cast<char *>(kb->data);

  *r_ptr = {};

  if (index < 0) {
    return false;
  }

  if (GS(key->from->name) == ID_CU_LEGACY) {
    /* Legacy curves have only curve points and bezier points. */
    return false;
  }
  else {
    if (index < kb->totelem) {
      rna_pointer_create_with_ancestors(
          *ptr, RNA_ShapeKeyPoint, databuf + elemsize * index, *r_ptr);
      return true;
    }
  }

  return false;
}

static std::optional<std::string> rna_ShapeKey_path(const PointerRNA *ptr)
{
  const KeyBlock *kb = static_cast<KeyBlock *>(ptr->data);
  const ID *id = ptr->owner_id;
  char name_esc[sizeof(kb->name) * 2];

  BLI_str_escape(name_esc, kb->name);

  if ((id) && (GS(id->name) != ID_KE)) {
    return fmt::format("shape_keys.key_blocks[\"{}\"]", name_esc);
  }
  return fmt::format("key_blocks[\"{}\"]", name_esc);
}

static void rna_Key_update_data(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Key *key = id_cast<Key *>(ptr->owner_id);
  Object *ob;

  for (ob = bmain->objects.first(); ob; ob = static_cast<Object *>(ob->id.next)) {
    if (BKE_key_from_object(ob) == key) {
      DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
      WM_main_add_notifier(NC_OBJECT | ND_MODIFIER, ob);
      WM_main_add_notifier(NC_ANIMATION | ND_ANIMCHAN, key);
    }
  }
}

static void rna_ShapeKey_update_minmax(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  KeyBlock *data = static_cast<KeyBlock *>(ptr->data);
  if (IN_RANGE_INCL(data->curval, data->slidermin, data->slidermax)) {
    return;
  }
  CLAMP(data->curval, data->slidermin, data->slidermax);
  rna_Key_update_data(bmain, scene, ptr);
}

static KeyBlock *rna_ShapeKeyData_find_keyblock(Key *key, const float *point)
{
  KeyBlock *kb;

  /* sanity checks */
  if (ELEM(nullptr, key, point)) {
    return nullptr;
  }

  /* We'll need to manually search through the key-blocks and check
   * if the point is somewhere in the middle of each block's data. */
  for (kb = key->block.first(); kb; kb = kb->next) {
    if (kb->data) {
      float *start = static_cast<float *>(kb->data);
      float *end;

      /* easy cases first */
      if ((start == nullptr) || (start > point)) {
        /* there's no chance point is in array */
        continue;
      }
      if (start == point) {
        /* exact match - point is first in array */
        return kb;
      }

      /* determine where end of array is
       * - elemsize is in bytes, so use (char *) cast to get array in terms of bytes
       */
      end = reinterpret_cast<float *>(reinterpret_cast<char *>(start) +
                                      (key->elemsize * kb->totelem));

      /* If point's address is less than the end,
       * then it is somewhere between start and end, so in array. */
      if (end > point) {
        /* we've found the owner of the point data */
        return kb;
      }
    }
  }

  return nullptr;
}

static int rna_ShapeKeyPoint_get_index(Key *key, KeyBlock *kb, float *point)
{
  /* if we frame the data array and point pointers as (char *), then the difference between
   * them will be in bytes. Thus, dividing through by key->elemsize (number of bytes per point)
   * gives us the offset of point from start of array.
   */
  char *start = static_cast<char *>(kb->data);
  char *pt = reinterpret_cast<char *>(point);

  return int(pt - start) / key->elemsize;
}

static std::optional<std::string> rna_ShapeKeyPoint_path(const PointerRNA *ptr)
{
  ID *id = ptr->owner_id;
  Key *key = rna_ShapeKey_find_key(ptr->owner_id);
  KeyBlock *kb;
  float *point = static_cast<float *>(ptr->data);

  /* if we can get a key block, we can construct a path */
  kb = rna_ShapeKeyData_find_keyblock(key, point);

  if (kb) {
    char name_esc_kb[sizeof(kb->name) * 2];
    int index;

    index = rna_ShapeKeyPoint_get_index(key, kb, point);

    if (ELEM(ptr->type, RNA_ShapeKeyBezierPoint, RNA_ShapeKeyCurvePoint)) {
      index = rna_ShapeKey_curve_find_index(key, index);
    }

    BLI_str_escape(name_esc_kb, kb->name);

    if (GS(id->name) == ID_KE) {
      return fmt::format("key_blocks[\"{}\"].data[{}]", name_esc_kb, index);
    }
    return fmt::format("shape_keys.key_blocks[\"{}\"].data[{}]", name_esc_kb, index);
  }
  return std::nullopt; /* XXX: there's really no way to resolve this... */
}

/* Using a custom lookup so the function does not have to create a PointerRNA on every search step
 * which is a performance issue. */
static bool rna_KeyBlock_lookup_string(PointerRNA *ptr, const char *name, PointerRNA *r_ptr)
{
  Key *key = rna_ShapeKey_find_key(ptr->owner_id);
  for (KeyBlock &kb : key->block) {
    if (!STREQ(kb.name, name)) {
      continue;
    }
    *r_ptr = RNA_pointer_create_with_parent(*ptr, RNA_ShapeKey, &kb);
    return true;
  }
  return false;
}

}  // namespace blender

#else

namespace blender {

static const float tilt_limit = DEG2RADF(21600.0f);

static void rna_def_keydata(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ShapeKeyPoint");
  srna.sdna("vec3f")
      .label("Shape Key Point")
      .description("Point in a shape key")
      .path_func("rna_ShapeKeyPoint_path");

  srna.add_float_array("co", 3, PROP_TRANSLATION)
      .sdna("x")
      .label("Location")
      .update("rna_Key_update_data");

  srna = rna::add_struct(brna, "ShapeKeyCurvePoint");
  srna.label("Shape Key Curve Point")
      .description("Point in a shape key for curves")
      /* there's nothing type specific here, so this is fine for now */
      .path_func("rna_ShapeKeyPoint_path");

  srna.add_float_array("co", 3, PROP_TRANSLATION)
      .funcs("rna_ShapeKeyPoint_co_get", "rna_ShapeKeyPoint_co_set")
      .label("Location")
      .update("rna_Key_update_data");

  srna.add_float("tilt", PROP_ANGLE)
      .funcs("rna_ShapeKeyCurvePoint_tilt_get", "rna_ShapeKeyCurvePoint_tilt_set")
      .range(-tilt_limit, tilt_limit)
      .label("Tilt")
      .description("Tilt in 3D View")
      .update("rna_Key_update_data");

  srna.add_float("radius")
      .funcs("rna_ShapeKeyCurvePoint_radius_get", "rna_ShapeKeyCurvePoint_radius_set")
      .range(0.0f, FLT_MAX)
      .label("Radius")
      .description("Radius for beveling")
      .update("rna_Key_update_data");

  srna = rna::add_struct(brna, "ShapeKeyBezierPoint");
  srna.label("Shape Key Bézier Point")
      .description("Point in a shape key for Bézier curves")
      /* there's nothing type specific here, so this is fine for now */
      .path_func("rna_ShapeKeyPoint_path");

  srna.add_float_array("co", 3, PROP_TRANSLATION)
      .funcs("rna_ShapeKeyBezierPoint_co_get", "rna_ShapeKeyBezierPoint_co_set")
      .label("Location")
      .update("rna_Key_update_data");

  srna.add_float_array("handle_left", 3, PROP_TRANSLATION)
      .funcs("rna_ShapeKeyBezierPoint_handle_1_co_get", "rna_ShapeKeyBezierPoint_handle_1_co_set")
      .label("Handle 1 Location")
      .update("rna_Key_update_data");

  srna.add_float_array("handle_right", 3, PROP_TRANSLATION)
      .funcs("rna_ShapeKeyBezierPoint_handle_2_co_get", "rna_ShapeKeyBezierPoint_handle_2_co_set")
      .label("Handle 2 Location")
      .update("rna_Key_update_data");

  srna.add_float("tilt", PROP_ANGLE)
      .funcs("rna_ShapeKeyBezierPoint_tilt_get", "rna_ShapeKeyBezierPoint_tilt_set")
      .range(-tilt_limit, tilt_limit)
      .label("Tilt")
      .description("Tilt in 3D View")
      .update("rna_Key_update_data");

  srna.add_float("radius")
      .funcs("rna_ShapeKeyBezierPoint_radius_get", "rna_ShapeKeyBezierPoint_radius_set")
      .range(0.0f, FLT_MAX)
      .label("Radius")
      .description("Radius for beveling")
      .update("rna_Key_update_data");
}

static void rna_def_keyblock(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ShapeKey");
  srna.label("Shape Key")
      .description("Shape key in a shape keys data-block")
      .sdna("KeyBlock")
      .path_func("rna_ShapeKey_path")
      .icon(ICON_SHAPEKEY_DATA);

  srna.add_string("name")
      .label("Name")
      .description("Name of Shape Key")
      .funcs(nullptr, nullptr, "rna_ShapeKey_name_set")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .update("rna_Key_update_data")
      .name_property();

  srna.add_bool("select")
      .sdna("flag", KEYBLOCK_SEL)
      .label("Select")
      .description("Shape key selection state");

  /* keys need to be sorted to edit this */
  srna.add_float("frame", PROP_TIME)
      .editable(false)
      .sdna("pos")
      .funcs("rna_ShapeKey_frame_get")
      .label("Frame")
      .description("Frame for absolute keys")
      .update("rna_Key_update_data");

  /* for now, this is editable directly, as users can set this even if they're not animating them
   * (to test results) */
  srna.add_float("value", PROP_FACTOR)
      .sdna("curval")
      .overridable_library()
      .default_value(0.0f)
      .funcs(nullptr, "rna_ShapeKey_value_set", "rna_ShapeKey_value_range")
      .soft_range(-10.0f, 10.0f)
      .label("Value")
      .description("Value of shape key at the current frame")
      .update(ND_KEYS, "rna_Key_update_data");

  srna.add_enum("interpolation")
      .sdna("type")
      .items(rna_enum_keyblock_type_items)
      .label("Interpolation")
      .description("Interpolation type for absolute shape keys")
      .update("rna_Key_update_data");

  srna.add_string("vertex_group")
      .sdna("vgroup")
      .label("Vertex Group")
      .description("Vertex weight group, to blend with basis shape")
      .update("rna_Key_update_data");

  srna.add_pointer("relative_key")
      .struct_type("ShapeKey")
      .editable()
      .never_null()
      .no_ownership()
      .funcs("rna_ShapeKey_relative_key_get", "rna_ShapeKey_relative_key_set")
      .label("Relative Key")
      .description("Shape used as a relative key")
      .update("rna_Key_update_data");

  srna.add_bool("mute")
      .sdna("flag", KEYBLOCK_MUTE)
      .overridable_library()
      .label("Mute")
      .description("Toggle the effect of the shape key")
      .icon(ICON_CHECKBOX_HLT, -1)
      .update("rna_Key_update_data");

  srna.add_bool("lock_shape")
      .sdna("flag", KEYBLOCK_LOCKED_SHAPE)
      .label("Lock Shape")
      .description("Protect the shape key from accidental sculpting and editing")
      .icon(ICON_UNLOCKED, 1)
      .update("rna_Key_update_data");

  srna.add_float("slider_min")
      .sdna("slidermin")
      .range(-10.0f, 10.0f)
      .funcs(nullptr, "rna_ShapeKey_slider_min_set", "rna_ShapeKey_slider_min_range")
      .label("Slider Min")
      .description("Lowest value allowed by the shape key slider")
      .update("rna_ShapeKey_update_minmax");

  srna.add_float("slider_max")
      .sdna("slidermax")
      .range(-10.0f, 10.0f)
      .default_value(1.0f)
      .funcs(nullptr, "rna_ShapeKey_slider_max_set", "rna_ShapeKey_slider_max_range")
      .label("Slider Max")
      .description("Highest value allowed by the shape key slider")
      .update("rna_ShapeKey_update_minmax");

  srna.add_collection("data")
      .sdna("data", "totelem")
      .struct_type("UnknownType")
      .override_ignore()
      .label("Data")
      .funcs("rna_ShapeKey_data_begin",
             nullptr,
             nullptr,
             "rna_ShapeKey_data_get",
             "rna_ShapeKey_data_length",
             "rna_ShapeKey_data_lookup_int");

  srna.add_collection("points")
      .sdna("data")
      .struct_type("ShapeKeyPoint")
      .override_ignore()
      .label("Points")
      .description(
          "Optimized access to shape keys point data, when using "
          "foreach_get/foreach_set accessors. "
          "Warning: Does not support legacy Curve shape keys.")
      .funcs("rna_ShapeKey_points_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_ShapeKey_points_length",
             "rna_ShapeKey_points_lookup_int");

  /* XXX multi-dim dynamic arrays are very badly supported by (py)rna currently,
   *     those are defined for the day it works better, for now user will get a 1D tuple.
   */
  rna::FunctionBuilder func = srna.add_function("normals_vertex_get",
                                                "rna_KeyBlock_normals_vert_calc");
  func.description("Compute local space vertices' normals for this shape key").use_self_id();
  func.add_float_array("normals" /*, PROP_DIRECTION*/, {0, 0})
      .output()
      .range(-1.0f, 1.0f)
      .dynamic("rna_KeyBlock_normals_vert_len");

  func = srna.add_function("normals_polygon_get", "rna_KeyBlock_normals_poly_calc");
  func.description("Compute local space faces' normals for this shape key").use_self_id();
  func.add_float_array("normals" /*, PROP_DIRECTION*/, {0, 0})
      .output()
      .range(-1.0f, 1.0f)
      .dynamic("rna_KeyBlock_normals_poly_len");

  func = srna.add_function("normals_split_get", "rna_KeyBlock_normals_loop_calc");
  func.description("Compute local space face corners' normals for this shape key").use_self_id();
  func.add_float_array("normals" /*, PROP_DIRECTION*/, {0, 0})
      .output()
      .range(-1.0f, 1.0f)
      .dynamic("rna_KeyBlock_normals_loop_len");
}

static void rna_def_key(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "Key", "ID");
  srna.label("Key")
      .description("Shape keys data-block containing different shapes of geometric data-blocks")
      .icon(ICON_SHAPEKEY_DATA);

  srna.add_pointer("reference_key")
      .never_null()
      .editable(false)
      .sdna("refkey")
      .label("Reference Key");

  srna.add_collection("key_blocks")
      .sdna("block")
      .overridable_library()
      .struct_type("ShapeKey")
      .label("Key Blocks")
      .description("Shape keys")
      .funcs(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, "rna_KeyBlock_lookup_string");

  rna_def_animdata_common(srna);

  srna.add_pointer("user")
      .never_null()
      .override_no_comparison()
      .sdna("from")
      .label("User")
      .description("Data-block using these shape keys");

  srna.add_bool("use_relative")
      .sdna("type", KEY_RELATIVE)
      .label("Relative")
      .description(
          "Make shape keys relative, "
          "otherwise play through shapes as a sequence using the evaluation time")
      .update("rna_Key_update_data");

  srna.add_float("eval_time")
      .sdna("ctime")
      .range(MINFRAME, MAXFRAME)
      .overridable_library()
      .label("Evaluation Time")
      .description("Evaluation time for absolute shape keys")
      .update("rna_Key_update_data");
}

void RNA_def_key(BlenderRNA *brna)
{
  rna_def_key(brna);
  rna_def_keyblock(brna);
  rna_def_keydata(brna);
}

}  // namespace blender

#endif
