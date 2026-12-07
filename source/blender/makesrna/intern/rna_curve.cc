/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_curve_types.h"
#include "DNA_key_types.h"
#include "DNA_scene_types.h"

#include "BLI_math_rotation_c.hh"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "WM_types.hh"

namespace blender {

#ifndef RNA_RUNTIME
static const EnumPropertyItem beztriple_handle_type_items[] = {
    {HD_FREE, "FREE", 0, "Free", ""},
    {HD_VECT, "VECTOR", 0, "Vector", ""},
    {HD_ALIGN, "ALIGNED", 0, "Aligned", ""},
    {HD_AUTO, "AUTO", 0, "Auto", ""},
    {0, nullptr, 0, nullptr, nullptr},
};
#endif

const EnumPropertyItem rna_enum_keyframe_handle_type_items[] = {
    {HD_FREE, "FREE", ICON_HANDLE_FREE, "Free", "Completely independent manually set handle"},
    {HD_ALIGN,
     "ALIGNED",
     ICON_HANDLE_ALIGNED,
     "Aligned",
     "Manually set handle with rotation locked together with its pair"},
    {HD_VECT,
     "VECTOR",
     ICON_HANDLE_VECTOR,
     "Vector",
     "Automatic handles that create straight lines"},
    {HD_AUTO,
     "AUTO",
     ICON_HANDLE_AUTO,
     "Automatic",
     "Automatic handles that create smooth curves"},
    {HD_AUTO_ANIM,
     "AUTO_CLAMPED",
     ICON_HANDLE_AUTOCLAMPED,
     "Auto Clamped",
     "Automatic handles that create smooth curves which only change direction at keyframes"},
    {0, nullptr, 0, nullptr, nullptr},
};

/* NOTE: this is a near exact duplicate of `gpencil_interpolation_type_items`,
 * Changes here will likely apply there too. */

const EnumPropertyItem rna_enum_beztriple_interpolation_mode_items[] = {
    /* Interpolation. */
    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_ID_ACTION, "Interpolation"),
                          N_("Standard transitions between keyframes")),
    {BEZT_IPO_CONST,
     "CONSTANT",
     ICON_IPO_CONSTANT,
     "Constant",
     "No interpolation, value of A gets held until B is encountered"},
    {BEZT_IPO_LIN,
     "LINEAR",
     ICON_IPO_LINEAR,
     "Linear",
     "Straight-line interpolation between A and B (i.e. no ease in/out)"},
    {BEZT_IPO_BEZ,
     "BEZIER",
     ICON_IPO_BEZIER,
     "Bézier",
     "Smooth interpolation between A and B, with some control over curve shape"},

    /* Easing. */
    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_ID_ACTION, "Easing (by strength)"),
                          N_("Predefined inertial transitions, useful for motion graphics "
                             "(from least to most \"dramatic\")")),
    {BEZT_IPO_SINE,
     "SINE",
     ICON_IPO_SINE,
     "Sinusoidal",
     "Sinusoidal easing (weakest, almost linear but with a slight curvature)"},
    {BEZT_IPO_QUAD, "QUAD", ICON_IPO_QUAD, "Quadratic", "Quadratic easing"},
    {BEZT_IPO_CUBIC, "CUBIC", ICON_IPO_CUBIC, "Cubic", "Cubic easing"},
    {BEZT_IPO_QUART, "QUART", ICON_IPO_QUART, "Quartic", "Quartic easing"},
    {BEZT_IPO_QUINT, "QUINT", ICON_IPO_QUINT, "Quintic", "Quintic easing"},
    {BEZT_IPO_EXPO, "EXPO", ICON_IPO_EXPO, "Exponential", "Exponential easing (dramatic)"},
    {BEZT_IPO_CIRC,
     "CIRC",
     ICON_IPO_CIRC,
     "Circular",
     "Circular easing (strongest and most dynamic)"},

    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_ID_ACTION, "Dynamic Effects"),
                          N_("Simple physics-inspired easing effects")),
    {BEZT_IPO_BACK, "BACK", ICON_IPO_BACK, "Back", "Cubic easing with overshoot and settle"},
    {BEZT_IPO_BOUNCE,
     "BOUNCE",
     ICON_IPO_BOUNCE,
     "Bounce",
     "Exponentially decaying parabolic bounce, like when objects collide"},
    {BEZT_IPO_ELASTIC,
     "ELASTIC",
     ICON_IPO_ELASTIC,
     "Elastic",
     "Exponentially decaying sine wave, like an elastic band"},

    {0, nullptr, 0, nullptr, nullptr},
};

#ifndef RNA_RUNTIME
static const EnumPropertyItem curve_type_items[] = {
    {CU_POLY, "POLY", 0, "Poly", ""},
    {CU_BEZIER, "BEZIER", 0, "Bézier", ""},
    {CU_NURBS, "NURBS", 0, "Ease", ""},
    {0, nullptr, 0, nullptr, nullptr},
};
#endif

static const EnumPropertyItem curve3d_fill_mode_items[] = {
    {0, "FULL", 0, "Full", ""},
    {CU_BACK, "BACK", 0, "Back", ""},
    {CU_FRONT, "FRONT", 0, "Front", ""},
    {CU_FRONT | CU_BACK, "HALF", 0, "Half", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem fill_solver_items[] = {
    {CU_FILL_SOLVER_SWEEP_LINE,
     "SWEEP_LINE",
     0,
     "Sweep Line",
     "Fast without support for self-intersection"},
    {CU_FILL_SOLVER_CDT,
     "CDT",
     0,
     "Delaunay",
     "Constrained Delaunay Triangulation (CDT), robust with support for self-intersections"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem fill_rule_items[] = {
    {CU_FILL_RULE_EVEN_ODD,
     "EVEN_ODD",
     0,
     "Even-Odd",
     "Alternate inside/outside based on crossing count"},
    {CU_FILL_RULE_NONZERO,
     "NONZERO",
     0,
     "Non-Zero",
     "Overlapping curves with the same winding direction are filled as a union"},
    {0, nullptr, 0, nullptr, nullptr},
};

#ifdef RNA_RUNTIME
static const EnumPropertyItem curve2d_fill_mode_items[] = {
    {0, "NONE", 0, "None", ""},
    {CU_BACK, "BACK", 0, "Back", ""},
    {CU_FRONT, "FRONT", 0, "Front", ""},
    {CU_FRONT | CU_BACK, "BOTH", 0, "Both", ""},
    {0, nullptr, 0, nullptr, nullptr},
};
#endif

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "DNA_object_types.h"

#  include "BLI_listbase.hh"
#  include "BLI_math_vector_c.hh"
#  include "BLI_string_utf8.hh"

#  include "BKE_curve.hh"
#  include "BKE_curveprofile.h"
#  include "BKE_lib_id.hh"
#  include "BKE_main.hh"
#  include "BKE_vfont.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "WM_api.hh"

#  include "MEM_guardedalloc.h"

#  include "ED_curve.hh" /* for BKE_curve_nurbs_get */

namespace blender {

/* highly irritating but from RNA we can't know this */
static Nurb *curve_nurb_from_point(Curve *cu, const void *point, int *nu_index, int *pt_index)
{
  ListBaseT<Nurb> *nurbs = BKE_curve_nurbs_get(cu);
  Nurb *nu;
  int i = 0;

  for (nu = nurbs->first(); nu; nu = nu->next, i++) {
    if (nu->type == CU_BEZIER) {
      if (point >= static_cast<void *>(nu->bezt) &&
          point < static_cast<void *>(nu->bezt + nu->pntsu))
      {
        break;
      }
    }
    else {
      if (point >= static_cast<void *>(nu->bp) &&
          point < static_cast<void *>(nu->bp + (nu->pntsu * nu->pntsv)))
      {
        break;
      }
    }
  }

  if (nu) {
    if (nu_index) {
      *nu_index = i;
    }

    if (pt_index) {
      if (nu->type == CU_BEZIER) {
        *pt_index = int(static_cast<const BezTriple *>(point) - nu->bezt);
      }
      else {
        *pt_index = int(static_cast<const BPoint *>(point) - nu->bp);
      }
    }
  }

  return nu;
}

static StructRNA *rna_Curve_refine(PointerRNA *ptr)
{
  const Curve *cu = static_cast<Curve *>(ptr->data);
  switch (cu->ob_type) {
    case OB_FONT: {
      return RNA_TextCurve;
    }
    case OB_SURF: {
      return RNA_SurfaceCurve;
    }
    default: {
      return RNA_Curve;
    }
  }
}

static void rna_BezTriple_handle1_get(PointerRNA *ptr, float *values)
{
  BezTriple *bezt = static_cast<BezTriple *>(ptr->data);
  copy_v3_v3(values, bezt->vec[0]);
}

static void rna_BezTriple_handle1_set(PointerRNA *ptr, const float *values)
{
  BezTriple *bezt = static_cast<BezTriple *>(ptr->data);
  copy_v3_v3(bezt->vec[0], values);
}

static void rna_BezTriple_handle2_get(PointerRNA *ptr, float *values)
{
  BezTriple *bezt = static_cast<BezTriple *>(ptr->data);
  copy_v3_v3(values, bezt->vec[2]);
}

static void rna_BezTriple_handle2_set(PointerRNA *ptr, const float *values)
{
  BezTriple *bezt = static_cast<BezTriple *>(ptr->data);
  copy_v3_v3(bezt->vec[2], values);
}

static void rna_BezTriple_ctrlpoint_get(PointerRNA *ptr, float *values)
{
  BezTriple *bezt = static_cast<BezTriple *>(ptr->data);
  copy_v3_v3(values, bezt->vec[1]);
}

static void rna_BezTriple_ctrlpoint_set(PointerRNA *ptr, const float *values)
{
  BezTriple *bezt = static_cast<BezTriple *>(ptr->data);
  copy_v3_v3(bezt->vec[1], values);
}

static void rna_Curve_texspace_set(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Curve *cu = static_cast<Curve *>(ptr->data);

  if (cu->texspace_flag & CU_TEXSPACE_FLAG_AUTO) {
    BKE_curve_texspace_calc(cu);
  }
}

static int rna_Curve_texspace_editable(const PointerRNA *ptr, const char ** /*r_info*/)
{
  Curve *cu = static_cast<Curve *>(ptr->data);
  return (cu->texspace_flag & CU_TEXSPACE_FLAG_AUTO) ? PropertyFlag(0) : PROP_EDITABLE;
}

static void rna_Curve_texspace_location_get(PointerRNA *ptr, float *values)
{
  Curve *cu = static_cast<Curve *>(ptr->data);

  BKE_curve_texspace_ensure(cu);

  copy_v3_v3(values, cu->texspace_location);
}

static void rna_Curve_texspace_location_set(PointerRNA *ptr, const float *values)
{
  Curve *cu = static_cast<Curve *>(ptr->data);

  copy_v3_v3(cu->texspace_location, values);
}

static void rna_Curve_texspace_size_get(PointerRNA *ptr, float *values)
{
  Curve *cu = static_cast<Curve *>(ptr->data);

  BKE_curve_texspace_ensure(cu);

  copy_v3_v3(values, cu->texspace_size);
}

static void rna_Curve_texspace_size_set(PointerRNA *ptr, const float *values)
{
  Curve *cu = static_cast<Curve *>(ptr->data);

  copy_v3_v3(cu->texspace_size, values);
}

static void rna_Curve_material_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  *min = 0;
  *max = max_ii(0, cu->totcol - 1);
}

/* simply offset by don't expose -1 */
static int rna_ChariInfo_material_index_get(PointerRNA *ptr)
{
  CharInfo *info = static_cast<CharInfo *>(ptr->data);
  return info->mat_nr ? info->mat_nr : 0;
}

static void rna_ChariInfo_material_index_set(PointerRNA *ptr, int value)
{
  CharInfo *info = static_cast<CharInfo *>(ptr->data);
  info->mat_nr = value;
}

static void rna_Curve_active_textbox_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  *min = 0;
  *max = max_ii(0, cu->totbox - 1);
}

static void rna_Curve_dimension_set(PointerRNA *ptr, int value)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  if (value == CU_3D) {
    cu->flag |= CU_3D;
  }
  else {
    cu->flag &= ~CU_3D;
    BKE_curve_dimension_update(cu);
  }
}

static const EnumPropertyItem *rna_Curve_fill_mode_itemf(bContext * /*C*/,
                                                         PointerRNA *ptr,
                                                         PropertyRNA * /*prop*/,
                                                         bool * /*r_free*/)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);

  /* cast to quiet warning it IS a const still */
  return static_cast<const EnumPropertyItem *>((cu->flag & CU_3D) ? curve3d_fill_mode_items :
                                                                    curve2d_fill_mode_items);
}

static int rna_Nurb_length(PointerRNA *ptr)
{
  Nurb *nu = static_cast<Nurb *>(ptr->data);
  if (nu->type == CU_BEZIER) {
    return 0;
  }
  return nu->pntsv > 0 ? nu->pntsu * nu->pntsv : nu->pntsu;
}

static void rna_Nurb_type_set(PointerRNA *ptr, int value)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  Nurb *nu = static_cast<Nurb *>(ptr->data);
  const int pntsu_prev = nu->pntsu;

  if (BKE_nurb_type_convert(nu, eNurbType(value), true, nullptr)) {
    if (nu->pntsu != pntsu_prev) {
      cu->actvert = CU_ACT_NONE;
    }
  }
}

static void rna_BPoint_array_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Nurb *nu = static_cast<Nurb *>(ptr->data);
  rna_iterator_array_begin(iter,
                           ptr,
                           static_cast<void *>(nu->bp),
                           sizeof(BPoint),
                           nu->pntsv > 0 ? nu->pntsu * nu->pntsv : nu->pntsu,
                           0,
                           nullptr);
}

static void rna_Curve_update_data_id(Main * /*bmain*/, Scene * /*scene*/, ID *id)
{
  DEG_id_tag_update(id, 0);
  WM_main_add_notifier(NC_GEOM | ND_DATA, id);
}

static void rna_Curve_update_data(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_Curve_update_data_id(bmain, scene, ptr->owner_id);
}

static void rna_Curve_update_deps(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  DEG_relations_tag_update(bmain);
  rna_Curve_update_data(bmain, scene, ptr);
}

static void rna_Curve_update_points(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  Nurb *nu = curve_nurb_from_point(cu, ptr->data, nullptr, nullptr);

  if (nu) {
    BKE_nurb_handles_calc(nu);
  }

  rna_Curve_update_data(bmain, scene, ptr);
}

static PointerRNA rna_Curve_bevelObject_get(PointerRNA *ptr)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  Object *ob = cu->bevobj;

  if (ob) {
    return RNA_id_pointer_create(reinterpret_cast<ID *>(ob));
  }

  return {};
}

static void rna_Curve_bevelObject_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  Object *ob = static_cast<Object *>(value.data);

  if (ob) {
    /* If bevel object has got the save curve, as object, for which it's set as bevobj,
     * there could be an infinite loop in curve evaluation. */
    if (ob->type == OB_CURVES_LEGACY && ob->data != id_cast<ID *>(cu)) {
      cu->bevobj = ob;
      id_lib_extern(&ob->id);
    }
  }
  else {
    cu->bevobj = nullptr;
  }
}

/**
 * Special update function for setting the number of segments of the curve
 * that also resamples the segments in the custom profile.
 */
static void rna_Curve_bevel_resolution_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Curve *cu = static_cast<Curve *>(ptr->data);

  if (cu->bevel_mode == CU_BEV_MODE_CURVE_PROFILE) {
    BKE_curveprofile_init(cu->bevel_profile, cu->bevresol + 1);
  }

  rna_Curve_update_data(bmain, scene, ptr);
}

static void rna_Curve_bevel_mode_set(PointerRNA *ptr, int value)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);

  if (value == CU_BEV_MODE_CURVE_PROFILE) {
    if (cu->bevel_profile == nullptr) {
      cu->bevel_profile = BKE_curveprofile_add(PROF_PRESET_LINE);
      BKE_curveprofile_init(cu->bevel_profile, cu->bevresol + 1);
    }
  }

  cu->bevel_mode = eCurveBevelMode(value);
}

static bool rna_Curve_otherObject_poll(PointerRNA *ptr, PointerRNA value)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  Object *ob = static_cast<Object *>(value.data);

  if (ob) {
    if (ob->type == OB_CURVES_LEGACY && ob->data != id_cast<ID *>(cu)) {
      return 1;
    }
  }

  return 0;
}

static PointerRNA rna_Curve_taperObject_get(PointerRNA *ptr)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  Object *ob = cu->taperobj;

  if (ob) {
    return RNA_id_pointer_create(reinterpret_cast<ID *>(ob));
  }

  return {};
}

static void rna_Curve_taperObject_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  Object *ob = static_cast<Object *>(value.data);

  if (ob) {
    /* If taper object has got the save curve, as object, for which it's set as bevobj,
     * there could be an infinite loop in curve evaluation. */
    if (ob->type == OB_CURVES_LEGACY && ob->data != id_cast<ID *>(cu)) {
      cu->taperobj = ob;
      id_lib_extern(&ob->id);
    }
  }
  else {
    cu->taperobj = nullptr;
  }
}

static void rna_Curve_resolution_u_update_data(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  ListBaseT<Nurb> *nurbs = BKE_curve_nurbs_get(cu);

  for (Nurb &nu : *nurbs) {
    nu.resolu = cu->resolu;
  }

  rna_Curve_update_data(bmain, scene, ptr);
}

static void rna_Curve_resolution_v_update_data(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  ListBaseT<Nurb> *nurbs = BKE_curve_nurbs_get(cu);

  for (Nurb &nu : *nurbs) {
    nu.resolv = cu->resolv;
  }

  rna_Curve_update_data(bmain, scene, ptr);
}

static float rna_Curve_offset_get(PointerRNA *ptr)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  return cu->offset - 1.0f;
}

static void rna_Curve_offset_set(PointerRNA *ptr, float value)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  cu->offset = 1.0f + value;
}

static int rna_Curve_body_length(PointerRNA *ptr);
static void rna_Curve_body_get(PointerRNA *ptr, char *value)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  memcpy(value, cu->str, rna_Curve_body_length(ptr) + 1);
}

static int rna_Curve_body_length(PointerRNA *ptr)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  return cu->len;
}

/* TODO: how to handle editmode? */
static void rna_Curve_body_set(PointerRNA *ptr, const char *value)
{
  size_t len_bytes;
  size_t len_chars = BLI_strlen_utf8_ex(value, &len_bytes);

  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);

  cu->len_char32 = len_chars;
  cu->len = len_bytes;
  cu->pos = len_chars;

  if (cu->str) {
    MEM_delete(cu->str);
  }
  if (cu->strinfo) {
    MEM_delete(cu->strinfo);
  }

  cu->str = MEM_new_array_uninitialized<char>(len_bytes + sizeof(char32_t), "str");
  memcpy(cu->str, value, len_bytes + 1);

  cu->strinfo = MEM_new_array<CharInfo>((len_chars + 4), "strinfo");
}

static void rna_Nurb_update_cyclic_u(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Nurb *nu = static_cast<Nurb *>(ptr->data);

  if (nu->type == CU_BEZIER) {
    BKE_nurb_handles_calc(nu);
  }
  else {
    BKE_nurb_knot_calc_u(nu);
  }

  rna_Curve_update_data(bmain, scene, ptr);
}

static void rna_Nurb_update_cyclic_v(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Nurb *nu = static_cast<Nurb *>(ptr->data);

  BKE_nurb_knot_calc_v(nu);

  rna_Curve_update_data(bmain, scene, ptr);
}

static void rna_Nurb_update_knot_u(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Nurb *nu = static_cast<Nurb *>(ptr->data);

  BKE_nurb_order_clamp_u(nu);
  BKE_nurb_knot_calc_u(nu);

  rna_Curve_update_data(bmain, scene, ptr);
}

static void rna_Nurb_update_knot_v(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Nurb *nu = static_cast<Nurb *>(ptr->data);

  BKE_nurb_order_clamp_v(nu);
  BKE_nurb_knot_calc_v(nu);

  rna_Curve_update_data(bmain, scene, ptr);
}

static void rna_Curve_spline_points_add(ID *id, Nurb *nu, ReportList *reports, int number)
{
  if (nu->type == CU_BEZIER) {
    BKE_report(reports, RPT_ERROR, "Bézier spline cannot have points added");
  }
  else if (number == 0) {
    /* do nothing */
  }
  else {

    BKE_nurb_points_add(nu, number);

    /* update */
    BKE_nurb_knot_calc_u(nu);

    rna_Curve_update_data_id(nullptr, nullptr, id);
  }
}

static void rna_Curve_spline_bezpoints_add(ID *id, Nurb *nu, ReportList *reports, int number)
{
  if (nu->type != CU_BEZIER) {
    BKE_report(reports, RPT_ERROR, "Only Bézier splines can be added");
  }
  else if (number == 0) {
    /* do nothing */
  }
  else {
    BKE_nurb_bezierPoints_add(nu, number);

    /* update */
    BKE_nurb_knot_calc_u(nu);

    rna_Curve_update_data_id(nullptr, nullptr, id);
  }
}

static Nurb *rna_Curve_spline_new(Curve *cu, int type_i)
{
  Nurb *nu = MEM_new<Nurb>("spline.new");
  const eNurbType type = eNurbType(type_i);

  if (type == CU_BEZIER) {
    BezTriple *bezt = MEM_new_zeroed<BezTriple>("spline.new.bezt");
    bezt->radius = 1.0;
    nu->bezt = bezt;
  }
  else {
    BPoint *bp = MEM_new_zeroed<BPoint>("spline.new.bp");
    bp->radius = 1.0f;
    nu->bp = bp;
  }

  nu->type = type;
  nu->pntsu = 1;
  nu->pntsv = 1;

  nu->orderu = nu->orderv = 4;
  nu->resolu = cu->resolu;
  nu->resolv = cu->resolv;
  nu->flag = CU_SMOOTH;

  BLI_addtail(BKE_curve_nurbs_get(cu), nu);

  return nu;
}

static void rna_Curve_spline_remove(Curve *cu, ReportList *reports, PointerRNA *nu_ptr)
{
  Nurb *nu = static_cast<Nurb *>(nu_ptr->data);
  ListBaseT<Nurb> *nurbs = BKE_curve_nurbs_get(cu);

  if (BLI_remlink_safe(nurbs, nu) == false) {
    BKE_reportf(reports, RPT_ERROR, "Curve '%s' does not contain spline given", cu->id.name + 2);
    return;
  }

  BKE_nurb_free(nu);
  nu_ptr->invalidate();

  DEG_id_tag_update(&cu->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GEOM | ND_DATA, nullptr);
}

static void rna_Curve_spline_clear(Curve *cu)
{
  ListBaseT<Nurb> *nurbs = BKE_curve_nurbs_get(cu);

  BKE_nurbList_free(nurbs);

  DEG_id_tag_update(&cu->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GEOM | ND_DATA, nullptr);
}

static PointerRNA rna_Curve_active_spline_get(PointerRNA *ptr)
{
  Curve *cu = static_cast<Curve *>(ptr->data);
  Nurb *nu;
  ListBaseT<Nurb> *nurbs = BKE_curve_nurbs_get(cu);

  /* For curve outside editmode will set to -1,
   * should be changed to be allowed outside of editmode. */
  nu = static_cast<Nurb *>(BLI_findlink(nurbs, cu->actnu));

  if (nu) {
    return RNA_pointer_create_with_parent(*ptr, RNA_Spline, nu);
  }

  return {};
}

static void rna_Curve_active_spline_set(PointerRNA *ptr,
                                        PointerRNA value,
                                        ReportList * /*reports*/)
{
  Curve *cu = static_cast<Curve *>(ptr->data);
  Nurb *nu = static_cast<Nurb *>(value.data);
  ListBaseT<Nurb> *nubase = BKE_curve_nurbs_get(cu);

  /* -1 is ok for an unset index */
  if (nu == nullptr) {
    cu->actnu = -1;
  }
  else {
    cu->actnu = BLI_findindex(nubase, nu);
  }
}

static std::optional<std::string> rna_Curve_spline_path(const PointerRNA *ptr)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  ListBaseT<Nurb> *nubase = BKE_curve_nurbs_get(cu);
  Nurb *nu = static_cast<Nurb *>(ptr->data);
  int index = BLI_findindex(nubase, nu);

  if (index >= 0) {
    return fmt::format("splines[{}]", index);
  }
  return "";
}

/* use for both bezier and nurbs */
static std::optional<std::string> rna_Curve_spline_point_path(const PointerRNA *ptr)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  Nurb *nu;
  void *point = ptr->data;
  int nu_index, pt_index;

  nu = curve_nurb_from_point(cu, point, &nu_index, &pt_index);

  if (nu) {
    if (nu->type == CU_BEZIER) {
      return fmt::format("splines[{}].bezier_points[{}]", nu_index, pt_index);
    }
    return fmt::format("splines[{}].points[{}]", nu_index, pt_index);
  }
  return "";
}

static std::optional<std::string> rna_TextBox_path(const PointerRNA *ptr)
{
  const Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  const TextBox *tb = static_cast<TextBox *>(ptr->data);
  int index = int(tb - cu->tb);

  if (index >= 0 && index < cu->totbox) {
    return fmt::format("text_boxes[{}]", index);
  }
  return "";
}

static void rna_Curve_splines_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  rna_iterator_listbase_begin(iter, ptr, BKE_curve_nurbs_get(cu), nullptr);
}

static bool rna_Curve_is_editmode_get(PointerRNA *ptr)
{
  const Curve *cu = reinterpret_cast<const Curve *>(ptr->owner_id);
  if (cu->ob_type == OB_FONT) {
    return (cu->editfont != nullptr);
  }
  else {
    return (cu->editnurb != nullptr);
  }
}

static bool rna_TextCurve_is_select_bold_get(PointerRNA *ptr)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  if (cu->editfont != nullptr) {
    return (cu->editfont->select_char_info_flag & CU_CHINFO_BOLD);
  }
  return false;
}

static bool rna_TextCurve_is_select_italic_get(PointerRNA *ptr)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  if (cu->editfont != nullptr) {
    return (cu->editfont->select_char_info_flag & CU_CHINFO_ITALIC);
  }
  return false;
}

static bool rna_TextCurve_is_select_underline_get(PointerRNA *ptr)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  if (cu->editfont != nullptr) {
    return (cu->editfont->select_char_info_flag & CU_CHINFO_UNDERLINE);
  }
  return false;
}

static bool rna_TextCurve_is_select_smallcaps_get(PointerRNA *ptr)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  if (cu->editfont != nullptr) {
    return (cu->editfont->select_char_info_flag & CU_CHINFO_SMALLCAPS);
  }
  return false;
}

static bool rna_TextCurve_has_selection_get(PointerRNA *ptr)
{
  Curve *cu = reinterpret_cast<Curve *>(ptr->owner_id);
  if (cu->editfont != nullptr) {
    return (cu->editfont->selboxes != nullptr);
  }
  return false;
}

}  // namespace blender

#else

namespace blender {

static const float tilt_limit = DEG2RADF(21600.0f);

static void rna_def_bpoint(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SplinePoint");
  srna.sdna("BPoint").label("SplinePoint").description("Spline point without handles");

  /* Boolean values */
  srna.add_bool("select")
      .sdna("f1", SELECT)
      .label("Select")
      .description("Selection status")
      .update("rna_Curve_update_data");

  srna.add_bool("hide")
      .sdna("hide")
      .label("Hide")
      .description("Visibility status")
      .update("rna_Curve_update_data");

  /* Vector value */
  srna.add_float_array("co", 4, PROP_TRANSLATION)
      .sdna("vec")
      .label("Point")
      .description("Point coordinates")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Curve_update_data");

  srna.add_float("weight")
      .sdna("vec[3]")
      .label("Weight")
      .description("NURBS weight")
      .update("rna_Curve_update_data");

  /* Number values */
  srna.add_float("tilt", PROP_ANGLE)
      .range(-tilt_limit, tilt_limit)
      .label("Tilt")
      .description("Tilt in 3D View")
      .update("rna_Curve_update_data");

  srna.add_float("weight_softbody")
      .sdna("weight")
      .range(0.01f, 100.0f)
      .label("Weight")
      .description("Softbody goal weight")
      .update("rna_Curve_update_data");

  srna.add_float("radius")
      .sdna("radius")
      .range(0.0f, FLT_MAX)
      .label("Bevel Radius")
      .description("Radius for beveling")
      .update("rna_Curve_update_data");

  srna.path_func("rna_Curve_spline_point_path");
}

static void rna_def_beztriple(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BezierSplinePoint");
  srna.sdna("BezTriple")
      .label("Bézier Curve Point")
      .description("Bézier curve point with two handles");

  /* Boolean values */
  srna.add_bool("select_left_handle")
      .sdna("f1", SELECT)
      .label("Handle 1 selected")
      .description("Handle 1 selection status")
      .update("rna_Curve_update_data");

  srna.add_bool("select_right_handle")
      .sdna("f3", SELECT)
      .label("Handle 2 selected")
      .description("Handle 2 selection status")
      .update("rna_Curve_update_data");

  srna.add_bool("select_control_point")
      .sdna("f2", SELECT)
      .label("Control Point selected")
      .description("Control point selection status")
      .update("rna_Curve_update_data");

  srna.add_bool("hide")
      .sdna("hide")
      .label("Hide")
      .description("Visibility status")
      .update("rna_Curve_update_data");

  /* Enums */
  srna.add_enum("handle_left_type")
      .sdna("h1")
      .items(beztriple_handle_type_items)
      .label("Handle 1 Type")
      .description("Handle types")
      .update("rna_Curve_update_points");

  srna.add_enum("handle_right_type")
      .sdna("h2")
      .items(beztriple_handle_type_items)
      .label("Handle 2 Type")
      .description("Handle types")
      .update("rna_Curve_update_points");

  /* Vector values */
  srna.add_float_array("handle_left", 3, PROP_TRANSLATION)
      .funcs("rna_BezTriple_handle1_get", "rna_BezTriple_handle1_set")
      .label("Handle 1")
      .description("Coordinates of the first handle")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Curve_update_points");

  srna.add_float_array("co", 3, PROP_TRANSLATION)
      .funcs("rna_BezTriple_ctrlpoint_get", "rna_BezTriple_ctrlpoint_set")
      .label("Control Point")
      .description("Coordinates of the control point")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Curve_update_points");

  srna.add_float_array("handle_right", 3, PROP_TRANSLATION)
      .funcs("rna_BezTriple_handle2_get", "rna_BezTriple_handle2_set")
      .label("Handle 2")
      .description("Coordinates of the second handle")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Curve_update_points");

  /* Number values */
  srna.add_float("tilt", PROP_ANGLE)
      .range(-tilt_limit, tilt_limit)
      .label("Tilt")
      .description("Tilt in 3D View")
      .update("rna_Curve_update_data");

  srna.add_float("weight_softbody")
      .sdna("weight")
      .range(0.01f, 100.0f)
      .label("Weight")
      .description("Softbody goal weight")
      .update("rna_Curve_update_data");

  srna.add_float("radius")
      .sdna("radius")
      .range(0.0f, FLT_MAX)
      .label("Bevel Radius")
      .description("Radius for beveling")
      .update("rna_Curve_update_data");

  srna.path_func("rna_Curve_spline_point_path");
}

static void rna_def_path(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  /* number values */
  srna.add_int("path_duration", PROP_TIME)
      .sdna("pathlen")
      .range(1, MAXFRAME)
      .label("Path Duration")
      .description(
          "The number of frames that are needed to traverse the path, "
          "defining the maximum value for the 'Evaluation Time' setting")
      .update("rna_Curve_update_data");

  /* flags */
  srna.add_bool("use_path")
      .sdna("flag", CU_PATH)
      .label("Path")
      .description("Enable the curve to become a translation path")
      .update("rna_Curve_update_data");

  srna.add_bool("use_path_follow")
      .sdna("flag", CU_FOLLOW)
      .label("Follow")
      .description("Make curve path children rotate along the path")
      .update("rna_Curve_update_data");

  srna.add_bool("use_path_clamp")
      .sdna("flag", CU_PATH_CLAMP)
      .label("Clamp")
      .description(
          "Clamp the curve path children so they cannot travel past the start/end point of the "
          "curve")
      .update("rna_Curve_update_data");

  srna.add_bool("use_stretch")
      .sdna("flag", CU_STRETCH)
      .label("Stretch")
      .description(
          "Option for curve-deform: "
          "make deformed child stretch along entire path")
      .update("rna_Curve_update_data");

  srna.add_bool("use_deform_bounds")
      .sdna_negative("flag", CU_DEFORM_BOUNDS_OFF)
      .label("Bounds Clamp")
      .description(
          "Option for curve-deform: "
          "Use the mesh bounds to clamp the deformation")
      .update("rna_Curve_update_data");

  srna.add_bool("use_radius")
      .sdna("flag", CU_PATH_RADIUS)
      .label("Radius")
      .description(
          "Option for paths and curve-deform: "
          "apply the curve radius to objects following it "
          "and to deformed objects")
      .update("rna_Curve_update_data");
}

static void rna_def_nurbs(BlenderRNA * /*brna*/, StructRNA * /*srna*/)
{
  /* Nothing. */
}

static void rna_def_font(BlenderRNA * /*brna*/, rna::StructBuilder srna)
{
  static const EnumPropertyItem prop_align_items[] = {
      {CU_ALIGN_X_LEFT, "LEFT", ICON_ALIGN_LEFT, "Left", "Align text to the left"},
      {CU_ALIGN_X_MIDDLE, "CENTER", ICON_ALIGN_CENTER, "Center", "Center text"},
      {CU_ALIGN_X_RIGHT, "RIGHT", ICON_ALIGN_RIGHT, "Right", "Align text to the right"},
      {CU_ALIGN_X_JUSTIFY,
       "JUSTIFY",
       ICON_ALIGN_JUSTIFY,
       "Justify",
       "Align to the left and the right"},
      {CU_ALIGN_X_FLUSH,
       "FLUSH",
       ICON_ALIGN_FLUSH,
       "Flush",
       "Align to the left and the right, with equal character spacing"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_align_y_items[] = {
      {CU_ALIGN_Y_TOP, "TOP", ICON_ALIGN_TOP, "Top", "Align text to the top"},
      {CU_ALIGN_Y_TOP_BASELINE,
       "TOP_BASELINE",
       ICON_ALIGN_TOP,
       "Top Baseline",
       "Align text to the top line's baseline"},
      {CU_ALIGN_Y_CENTER, "CENTER", ICON_ALIGN_MIDDLE, "Middle", "Align text to the middle"},
      {CU_ALIGN_Y_BOTTOM_BASELINE,
       "BOTTOM_BASELINE",
       ICON_ALIGN_BOTTOM,
       "Bottom Baseline",
       "Align text to the bottom line's baseline"},
      {CU_ALIGN_Y_BOTTOM, "BOTTOM", ICON_ALIGN_BOTTOM, "Bottom", "Align text to the bottom"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_overflow_items[] = {
      {CU_OVERFLOW_NONE, "NONE", 0, "Overflow", "Let the text overflow outside the text boxes"},
      {CU_OVERFLOW_SCALE,
       "SCALE",
       0,
       "Scale to Fit",
       "Scale down the text to fit inside the text boxes"},
      {CU_OVERFLOW_TRUNCATE,
       "TRUNCATE",
       0,
       "Truncate",
       "Truncate the text that would go outside the text boxes"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* Enums */
  srna.add_enum("align_x")
      .sdna("spacemode")
      .items(prop_align_items)
      .label("Horizontal Alignment")
      .description("Text horizontal alignment from the object or text box center")
      .update("rna_Curve_update_data");

  srna.add_enum("align_y")
      .sdna("align_y")
      .items(prop_align_y_items)
      .label("Vertical Alignment")
      .description("Text vertical alignment from the object center")
      .update("rna_Curve_update_data");

  srna.add_enum("overflow")
      .sdna("overflow")
      .items(prop_overflow_items)
      .default_value(CU_OVERFLOW_NONE)
      .label("TextBox Overflow")
      .description("Handle the text behavior when it does not fit in the text boxes")
      .update("rna_Curve_update_data");

  /* number values */
  srna.add_float("size")
      .sdna("fsize")
      .range(0.0001f, 10000.0f)
      .soft_range(0.01, 10)
      .step(1)
      .label("Font Size")
      .update("rna_Curve_update_data");

  srna.add_float("small_caps_scale")
      .sdna("smallcaps_scale")
      .soft_range(0, 1.0)
      .step(1)
      .precision(2)
      .label("Small Caps")
      .description("Scale of small capitals")
      .update("rna_Curve_update_data");

  srna.add_float("space_line")
      .sdna("linedist")
      .range(0.0f, 10.0f)
      .label("Distance between lines of text")
      .update("rna_Curve_update_data");

  srna.add_float("space_word")
      .sdna("wordspace")
      .range(0.0f, 10.0f)
      .label("Spacing between words")
      .update("rna_Curve_update_data");

  srna.add_float("space_character")
      .sdna("spacing")
      .range(0.0f, 10.0f)
      .label("Global spacing between characters")
      .update("rna_Curve_update_data");

  srna.add_float("shear")
      .sdna("shear")
      .range(-1.0f, 1.0f)
      .label("Shear")
      .description("Italic angle of the characters")
      .update("rna_Curve_update_data");

  srna.add_float("offset_x", PROP_DISTANCE)
      .sdna("xof")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-50.0f, 50.0f)
      .label("X Offset")
      .description("Horizontal offset from the object origin")
      .update("rna_Curve_update_data");

  srna.add_float("offset_y", PROP_DISTANCE)
      .sdna("yof")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-50.0f, 50.0f)
      .label("Y Offset")
      .description("Vertical offset from the object origin")
      .update("rna_Curve_update_data");

  srna.add_float("underline_position")
      .sdna("ulpos")
      .range(-0.2f, 0.8f)
      .label("Underline Position")
      .description("Vertical position of underline")
      .update("rna_Curve_update_data");

  srna.add_float("underline_height")
      .sdna("ulheight")
      .range(0.0f, 0.8f)
      .label("Underline Thickness")
      .update("rna_Curve_update_data");

  srna.add_collection("text_boxes").sdna("tb", "totbox").struct_type("TextBox").label("TextBoxes");

  srna.add_int("active_textbox")
      .sdna("actbox")
      .label("Active Text Box")
      .funcs(nullptr, nullptr, "rna_Curve_active_textbox_index_range");

  /* strings */
  srna.add_string("family")
      .maxlength(MAX_ID_NAME - 2)
      .label("Object Font")
      .description(
          "Use objects as font characters (give font objects a common name "
          "followed by the character they represent, eg. 'family-a', 'family-b', etc, "
          "set this setting to 'family-', and turn on Vertex Instancing)")
      .update("rna_Curve_update_data");

  srna.add_string("body")
      .sdna("str")
      .label("Body Text")
      .description("Content of this text object")
      .funcs("rna_Curve_body_get", "rna_Curve_body_length", "rna_Curve_body_set")
      /* note that originally str did not have a limit! */
      .maxlength(8192)
      .update("rna_Curve_update_data");

  srna.add_collection("body_format")
      .sdna("strinfo", "len_char32")
      .struct_type("TextCharacterFormat")
      .label("Character Info")
      .description("Stores the style of each character");

  /* pointers */
  srna.add_pointer("follow_curve")
      .sdna("textoncurve")
      .funcs(nullptr, nullptr, nullptr, "rna_Curve_otherObject_poll")
      .editable()
      .overridable_library()
      .label("Text on Curve")
      .description("Curve deforming text object")
      .update("rna_Curve_update_deps");

  srna.add_pointer("font").sdna("vfont").label("Font").editable().overridable_library().update(
      "rna_Curve_update_data");

  srna.add_pointer("font_bold")
      .sdna("vfontb")
      .label("Font Bold")
      .editable()
      .overridable_library()
      .update("rna_Curve_update_data");

  srna.add_pointer("font_italic")
      .sdna("vfonti")
      .label("Font Italic")
      .editable()
      .overridable_library()
      .update("rna_Curve_update_data");

  srna.add_pointer("font_bold_italic")
      .sdna("vfontbi")
      .label("Font Bold Italic")
      .editable()
      .overridable_library()
      .update("rna_Curve_update_data");

  srna.add_pointer("edit_format")
      .never_null()
      .sdna("curinfo")
      .label("Edit Format")
      .description("Editing settings character formatting")
      .update("rna_Curve_update_data");

  /* flags */
  srna.add_bool("use_fast_edit")
      .sdna("flag", CU_FAST)
      .label("Fast Editing")
      .description("Don't fill polygons while editing")
      .update("rna_Curve_update_data");

  srna.add_bool("is_select_bold")
      .funcs("rna_TextCurve_is_select_bold_get")
      .label("Selected Bold")
      .description("Whether the selected text is bold")
      .editable(false);

  srna.add_bool("is_select_italic")
      .funcs("rna_TextCurve_is_select_italic_get")
      .label("Selected Italic")
      .description("Whether the selected text is italics")
      .editable(false);

  srna.add_bool("is_select_underline")
      .funcs("rna_TextCurve_is_select_underline_get")
      .label("Selected Underline")
      .description("Whether the selected text is underlined")
      .editable(false);

  srna.add_bool("is_select_smallcaps")
      .funcs("rna_TextCurve_is_select_smallcaps_get")
      .label("Selected Small Caps")
      .description("Whether the selected text is small caps")
      .editable(false);

  srna.add_bool("has_selection")
      .funcs("rna_TextCurve_has_selection_get")
      .label("Text Selected")
      .description("Whether there is any text selected")
      .editable(false);
}

static void rna_def_textbox(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "TextBox");
  srna.label("Text Box").description("Text bounding box for layout");

  /* number values */
  srna.add_float("x", PROP_DISTANCE)
      .sdna("x")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-50.0f, 50.0f)
      .label("TextBox X Offset")
      .update("rna_Curve_update_data");

  srna.add_float("y", PROP_DISTANCE)
      .sdna("y")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-50.0f, 50.0f)
      .label("TextBox Y Offset")
      .update("rna_Curve_update_data");

  srna.add_float("width", PROP_DISTANCE)
      .sdna("w")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 50.0f)
      .label("TextBox Width")
      .update("rna_Curve_update_data");

  srna.add_float("height", PROP_DISTANCE)
      .sdna("h")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 50.0f)
      .label("TextBox Height")
      .update("rna_Curve_update_data");

  srna.path_func("rna_TextBox_path");
}

static void rna_def_charinfo(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "TextCharacterFormat");
  srna.sdna("CharInfo")
      .label("Text Character Format")
      .description("Text character formatting settings");

  /* flags */
  srna.add_bool("use_bold")
      .sdna("flag", CU_CHINFO_BOLD)
      .label("Bold")
      .icon(ICON_BOLD)
      .update("rna_Curve_update_data");

  srna.add_bool("use_italic")
      .sdna("flag", CU_CHINFO_ITALIC)
      .label("Italic")
      .icon(ICON_ITALIC)
      .update("rna_Curve_update_data");

  srna.add_bool("use_underline")
      .sdna("flag", CU_CHINFO_UNDERLINE)
      .label("Underline")
      .icon(ICON_UNDERLINE)
      .update("rna_Curve_update_data");

  srna.add_bool("use_small_caps")
      .sdna("flag", CU_CHINFO_SMALLCAPS)
      .label("Small Caps")
      .icon(ICON_SMALL_CAPS)
      .update("rna_Curve_update_data");

  srna.add_int("material_index", PROP_UNSIGNED)
      // .sdna("mat_nr")
      .label("Material Index")
      .description("Material slot index of this character")
      .funcs("rna_ChariInfo_material_index_get",
             "rna_ChariInfo_material_index_set",
             "rna_Curve_material_index_range")
      .update("rna_Curve_update_data");

  srna.add_float("kerning")
      .sdna("kern")
      .label("Kerning")
      .description("Spacing between characters")
      .update("rna_Curve_update_data");
}

static void rna_def_surface(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SurfaceCurve", "Curve");
  srna.sdna("Curve")
      .label("Surface Curve")
      .description("Curve data-block used for storing surfaces")
      .icon(ICON_SURFACE_DATA);

  rna_def_nurbs(brna, srna);
}

static void rna_def_text(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "TextCurve", "Curve");
  srna.sdna("Curve")
      .label("Text Curve")
      .description("Curve data-block used for storing text")
      .icon(ICON_FONT_DATA);

  rna_def_font(brna, srna);
  rna_def_nurbs(brna, srna);
}

/* curve.splines[0].points */
static void rna_def_curve_spline_points(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  // PropertyRNA *prop;

  cprop.srna("SplinePoints");
  rna::StructBuilder srna = rna::add_struct(brna, "SplinePoints");
  srna.sdna("Nurb").label("Spline Points").description("Collection of spline points");

  rna::FunctionBuilder func = srna.add_function("add", "rna_Curve_spline_points_add");
  func.description("Add a number of points to this spline").use_self_id().use_reports();
  func.add_int("count")
      .label("Number")
      .description("Number of points to add to the spline")
      .default_value(1)
      .range(0, INT_MAX)
      .required();

#  if 0
  func = srna.add_function("remove", "rna_Curve_spline_remove");
  func
      .description("Remove a spline from a curve")
      .use_reports();
  func.add_pointer("spline")
      .struct_type("Spline")
      .label("")
      .description("The spline to remove")
      .never_null()
      .required().rna_pointer_ref();
#  endif
}

static void rna_def_curve_spline_bezpoints(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  // PropertyRNA *prop;

  cprop.srna("SplineBezierPoints");
  rna::StructBuilder srna = rna::add_struct(brna, "SplineBezierPoints");
  srna.sdna("Nurb")
      .label("Spline Bézier Points")
      .description("Collection of spline Bézier points");

  rna::FunctionBuilder func = srna.add_function("add", "rna_Curve_spline_bezpoints_add");
  func.description("Add a number of points to this spline").use_self_id().use_reports();
  func.add_int("count")
      .label("Number")
      .description("Number of points to add to the spline")
      .default_value(1)
      .range(0, INT_MAX)
      .required();

#  if 0
  func = srna.add_function("remove", "rna_Curve_spline_remove");
  func
      .description("Remove a spline from a curve")
      .use_reports();
  func.add_pointer("spline")
      .struct_type("Spline")
      .label("")
      .description("The spline to remove")
      .never_null()
      .required().rna_pointer_ref();
#  endif
}

/* curve.splines */
static void rna_def_curve_splines(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("CurveSplines");
  rna::StructBuilder srna = rna::add_struct(brna, "CurveSplines");
  srna.sdna("Curve").label("Curve Splines").description("Collection of curve splines");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Curve_spline_new");
  func.description("Add a new spline to the curve");
  func.add_enum("type")
      .label("")
      .description("type for the new spline")
      .items(curve_type_items)
      .default_value(CU_POLY)
      .required();
  func.add_pointer("spline")
      .struct_type("Spline")
      .label("")
      .description("The newly created spline")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Curve_spline_remove");
  func.description("Remove a spline from a curve").use_reports();
  func.add_pointer("spline")
      .struct_type("Spline")
      .label("")
      .description("The spline to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("clear", "rna_Curve_spline_clear");
  func.description("Remove all splines from a curve");

  srna.add_pointer("active")
      .struct_type("Spline")
      .funcs("rna_Curve_active_spline_get", "rna_Curve_active_spline_set")
      .editable()
      .label("Active Spline")
      .description("Active curve spline");
}

static void rna_def_curve(BlenderRNA *brna)
{

  static const EnumPropertyItem curve_twist_mode_items[] = {
      {CU_TWIST_Z_UP,
       "Z_UP",
       0,
       "Z-Up",
       "Use Z-Up axis to calculate the curve twist at each point"},
      {CU_TWIST_MINIMUM, "MINIMUM", 0, "Minimum", "Use the least twist over the entire curve"},
      {CU_TWIST_TANGENT, "TANGENT", 0, "Tangent", "Use the tangent to calculate twist"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem curve_axis_items[] = {
      {0, "2D", 0, "2D", "Clamp the Z axis of the curve"},
      {CU_3D,
       "3D",
       0,
       "3D",
       "Allow editing on the Z axis of this curve, also allows tilt and curve radius to be used"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem bevfac_mapping_items[] = {
      {CU_BEVFAC_MAP_RESOLU,
       "RESOLUTION",
       0,
       "Resolution",
       "Map the geometry factor to the number of subdivisions of a spline (U resolution)"},
      {CU_BEVFAC_MAP_SEGMENT,
       "SEGMENTS",
       0,
       "Segments",
       "Map the geometry factor to the length of a segment and to the number of subdivisions of a "
       "segment"},
      {CU_BEVFAC_MAP_SPLINE,
       "SPLINE",
       0,
       "Spline",
       "Map the geometry factor to the length of a spline"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem bevel_mode_items[] = {
      {CU_BEV_MODE_ROUND,
       "ROUND",
       0,
       "Round",
       "Use circle for the section of the curve's bevel geometry"},
      {CU_BEV_MODE_OBJECT,
       "OBJECT",
       0,
       "Object",
       "Use an object for the section of the curve's bevel geometry segment"},
      {CU_BEV_MODE_CURVE_PROFILE,
       "PROFILE",
       0,
       "Profile",
       "Use a custom profile for each quarter of curve's bevel geometry"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem curve_taper_radius_mode_items[] = {
      {CU_TAPER_RADIUS_OVERRIDE,
       "OVERRIDE",
       0,
       "Override",
       "Override the radius of the spline point with the taper radius"},
      {CU_TAPER_RADIUS_MULTIPLY,
       "MULTIPLY",
       0,
       "Multiply",
       "Multiply the radius of the spline point by the taper radius"},
      {CU_TAPER_RADIUS_ADD,
       "ADD",
       0,
       "Add",
       "Add the radius of the bevel point to the taper radius"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Curve", "ID");
  srna.label("Curve")
      .description("Curve data-block storing curves, splines and NURBS")
      .icon(ICON_CURVE_DATA)
      .refine_func("rna_Curve_refine");

  srna.add_pointer("shape_keys")
      .sdna("key")
      .overridable_library()
      .no_ownership(false)
      .label("Shape Keys");

  rna::CollectionPropertyBuilder prop_splines = srna.add_collection("splines");
#  if 0
  prop_splines.sdna("nurb");
#  else
  /* this way we get editmode nurbs too, keyframe in editmode */
  prop_splines.funcs("rna_Curve_splines_begin",
                     "rna_iterator_listbase_next",
                     "rna_iterator_listbase_end",
                     "rna_iterator_listbase_get");
#  endif
  prop_splines.struct_type("Spline").label("Splines").description(
      "Collection of splines in this curve data object");
  rna_def_curve_splines(brna, prop_splines);

  rna_def_path(brna, srna);

  srna.add_enum("bevel_mode")
      .sdna("bevel_mode")
      .items(bevel_mode_items)
      .label("Bevel Mode")
      .description("Determine how to build the curve's bevel geometry")
      .funcs(nullptr, "rna_Curve_bevel_mode_set")
      /* Use this update function so the curve profile is properly initialized when
       * switching back to "Profile" mode after changing the resolution. */
      .update("rna_Curve_bevel_resolution_update");

  srna.add_pointer("bevel_profile")
      .struct_type("CurveProfile")
      .sdna("bevel_profile")
      .label("Custom Profile Path")
      .description("The path for the curve's custom profile")
      .update("rna_Curve_update_data");

  /* Number values */
  srna.add_int("bevel_resolution")
      .sdna("bevresol")
      .range(0, 32)
      .label("Bevel Resolution")
      .description("The number of segments in each quarter-circle of the bevel")
      .update("rna_Curve_bevel_resolution_update");

  srna.add_float("offset", PropertySubType(PROP_UNIT_LENGTH))
      .sdna("offset")
      .soft_range(-1.0, 1.0)
      .step(0.1)
      .funcs("rna_Curve_offset_get", "rna_Curve_offset_set")
      .label("Offset")
      .description("Distance to move the curve parallel to its normals")
      .update("rna_Curve_update_data");

  srna.add_float("extrude", PropertySubType(PROP_UNIT_LENGTH))
      .sdna("extrude")
      .soft_range(0, 100.0)
      .step(0.1)
      .range(0.0, FLT_MAX)
      .label("Extrude")
      .description(
          "Length of the depth added in the local Z direction along the curve, "
          "perpendicular to its normals")
      .update("rna_Curve_update_data");

  srna.add_float("bevel_depth", PropertySubType(PROP_UNIT_LENGTH))
      .sdna("bevel_radius")
      .soft_range(0, 100.0)
      .step(0.1)
      .label("Bevel Depth")
      .description("Radius of the bevel geometry, not including extrusion")
      .update("rna_Curve_update_data");

  srna.add_int("resolution_u")
      .sdna("resolu")
      .animatable(false)
      .range(1, 1024)
      .soft_range(1, 64)
      .label("Resolution U")
      .description(
          "Number of computed points in the U direction between every pair of control points")
      .update("rna_Curve_resolution_u_update_data");

  srna.add_int("resolution_v")
      .sdna("resolv")
      .animatable(false)
      .soft_range(1, 64)
      .range(1, 1024)
      .label("Resolution V")
      .description(
          "The number of computed points in the V direction between every pair of control points")
      .update("rna_Curve_resolution_v_update_data");

  srna.add_int("render_resolution_u")
      .sdna("resolu_ren")
      .range(0, 1024)
      .soft_range(0, 64)
      .label("Render Resolution U")
      .description(
          "Surface resolution in U direction used while rendering (zero uses preview resolution)");

  srna.add_int("render_resolution_v")
      .sdna("resolv_ren")
      .soft_range(0, 64)
      .range(0, 1024)
      .label("Render Resolution V")
      .description(
          "Surface resolution in V direction used while rendering (zero uses preview resolution)");

  srna.add_float("eval_time", PROP_TIME)
      .sdna("ctime")
      .label("Evaluation Time")
      .description(
          "Parametric position along the length of the curve that Objects 'following' it should "
          "be "
          "at (position is evaluated by dividing by the 'Path Length' value)")
      .update("rna_Curve_update_data");

  /* pointers */
  srna.add_pointer("bevel_object")
      .struct_type("Object")
      .sdna("bevobj")
      .editable()
      .overridable_library()
      .label("Bevel Object")
      .description("The name of the Curve object that defines the bevel shape")
      .update("rna_Curve_update_deps")
      .funcs("rna_Curve_bevelObject_get",
             "rna_Curve_bevelObject_set",
             nullptr,
             "rna_Curve_otherObject_poll");

  srna.add_pointer("taper_object")
      .struct_type("Object")
      .sdna("taperobj")
      .editable()
      .overridable_library()
      .label("Taper Object")
      .description("Curve object name that defines the taper (width)")
      .update("rna_Curve_update_deps")
      .funcs("rna_Curve_taperObject_get",
             "rna_Curve_taperObject_set",
             nullptr,
             "rna_Curve_otherObject_poll");

  /* Flags */

  srna.add_enum("dimensions") /* as an enum */
      .sdna_bitflag("flag")
      .items(curve_axis_items)
      .funcs(nullptr, "rna_Curve_dimension_set")
      .label("Dimensions")
      .description("Select 2D or 3D curve type")
      .update("rna_Curve_update_data");

  srna.add_enum("fill_mode")
      .sdna_bitflag("flag")
      .items(curve3d_fill_mode_items)
      .funcs(nullptr, nullptr, "rna_Curve_fill_mode_itemf")
      .label("Fill Mode")
      .description("Mode of filling curve")
      .update("rna_Curve_update_data");

  srna.add_enum("fill_solver")
      .sdna("fill_solver")
      .items(fill_solver_items)
      .label("Fill Solver")
      .description("Triangulation solver for filling 2D curves")
      .update("rna_Curve_update_data");

  srna.add_enum("fill_rule")
      .sdna("fill_rule")
      .items(fill_rule_items)
      .label("Fill Rule")
      .description("Fill rule for Delaunay fill solver")
      .update("rna_Curve_update_data");

  srna.add_enum("twist_mode")
      .sdna("twist_mode")
      .items(curve_twist_mode_items)
      .label("Twist Method")
      .description("The type of tilt calculation for 3D Curves")
      .update("rna_Curve_update_data");

  srna.add_enum("taper_radius_mode")
      .sdna("taper_radius_mode")
      .items(curve_taper_radius_mode_items)
      .label("Taper Radius")
      .description(
          "Determine how the effective radius of the spline point is computed "
          "when a taper object is specified")
      .update("rna_Curve_update_data");

  srna.add_enum("bevel_factor_mapping_start")
      .sdna("bevfac1_mapping")
      .items(bevfac_mapping_items)
      .label("Start Mapping Type")
      .description("Determine how the geometry start factor is mapped to a spline")
      .update("rna_Curve_update_data");

  srna.add_enum("bevel_factor_mapping_end")
      .sdna("bevfac2_mapping")
      .items(bevfac_mapping_items)
      .label("End Mapping Type")
      .description("Determine how the geometry end factor is mapped to a spline")
      .update("rna_Curve_update_data");

  /* XXX: would be nice to have a better way to do this, only add for testing. */
  srna.add_float("twist_smooth")
      .sdna("twist_smooth")
      .soft_range(0, 100.0)
      .step(1)
      .precision(2)
      .label("Twist Smooth")
      .description("Smoothing iteration for tangents")
      .update("rna_Curve_update_data");

  srna.add_bool("use_fill_caps")
      .sdna("flag", CU_FILL_CAPS)
      .label("Fill Caps")
      .description("Fill caps for beveled curves")
      .update("rna_Curve_update_data");

  srna.add_bool("use_map_taper")
      .sdna("flag", CU_MAP_TAPER)
      .label("Map Taper")
      .description("Map effect of the taper object to the beveled part of the curve")
      .update("rna_Curve_update_data");

  /* texture space */
  srna.add_bool("use_auto_texspace")
      .sdna("texspace_flag", CU_TEXSPACE_FLAG_AUTO)
      .label("Auto Texture Space")
      .description("Adjust active object's texture space automatically when transforming object")
      .update(NC_OBJECT | ND_DRAW, "rna_Curve_texspace_set");

  srna.add_float_array("texspace_location", 3, PROP_TRANSLATION)
      .label("Texture Space Location")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .editable_func("rna_Curve_texspace_editable")
      .funcs("rna_Curve_texspace_location_get", "rna_Curve_texspace_location_set")
      .update("rna_Curve_update_data");

  srna.add_float_array("texspace_size", 3, PROP_XYZ)
      .proportional()
      .label("Texture Space Size")
      .editable_func("rna_Curve_texspace_editable")
      .funcs("rna_Curve_texspace_size_get", "rna_Curve_texspace_size_set")
      .update("rna_Curve_update_data");

  /* materials */
  srna.add_collection("materials")
      .sdna("mat", "totcol")
      .struct_type("Material")
      .label("Materials")
      .srna("IDMaterials") /* see rna_ID.cc */
      .funcs(nullptr,
             nullptr,
             nullptr,
             nullptr,
             nullptr,
             nullptr,
             nullptr,
             "rna_IDMaterials_assign_int");

  srna.add_float("bevel_factor_start", PROP_FACTOR)
      .sdna("bevfac1")
      .range(0, 1.0)
      .label("Geometry Start Factor")
      .description(
          "Define where along the spline the curve geometry starts (0 for the "
          "beginning, 1 for the end)")
      .update("rna_Curve_update_data");

  srna.add_float("bevel_factor_end", PROP_FACTOR)
      .sdna("bevfac2")
      .range(0, 1.0)
      .label("Geometry End Factor")
      .description(
          "Define where along the spline the curve geometry ends (0 for the "
          "beginning, 1 for the end)")
      .update("rna_Curve_update_data");

  srna.add_bool("is_editmode")
      .funcs("rna_Curve_is_editmode_get")
      .editable(false)
      .label("Is Editmode")
      .description("True when used in editmode");

  rna_def_animdata_common(srna);

  RNA_api_curve(srna);
}

static void rna_def_curve_nurb(BlenderRNA *brna)
{
  static const EnumPropertyItem spline_interpolation_items[] = {
      {KEY_LINEAR, "LINEAR", 0, "Linear", ""},
      {KEY_CARDINAL, "CARDINAL", 0, "Cardinal", ""},
      {KEY_BSPLINE, "BSPLINE", 0, "BSpline", ""},
      /* TODO: define somewhere, not one of BEZT_IPO_*. */
      {KEY_CU_EASE, "EASE", 0, "Ease", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "Spline");
  srna.sdna("Nurb").label("Spline").description(
      "Element of a curve, either NURBS, Bézier or Polyline or a character with text objects");

  prop = srna.add_collection("points")
             .sdna("bp")
             .struct_type("SplinePoint")
             .funcs("rna_BPoint_array_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_iterator_array_get",
                    "rna_Nurb_length")
             .label("Points")
             .description("Collection of points that make up this poly or nurbs spline");
  rna_def_curve_spline_points(brna, prop);

  prop = srna.add_collection("bezier_points")
             .struct_type("BezierSplinePoint")
             .sdna("bezt", "pntsu")
             .label("Bézier Points")
             .description("Collection of points for Bézier curves only");
  rna_def_curve_spline_bezpoints(brna, prop);

  srna.add_enum("tilt_interpolation")
      .sdna("tilt_interp")
      .items(spline_interpolation_items)
      .label("Tilt Interpolation")
      .description("The type of tilt interpolation for 3D, Bézier curves")
      .update("rna_Curve_update_data");

  srna.add_enum("radius_interpolation")
      .sdna("radius_interp")
      .items(spline_interpolation_items)
      .label("Radius Interpolation")
      .description("The type of radius interpolation for Bézier curves")
      .update("rna_Curve_update_data");

  srna.add_enum("type")
      .items(curve_type_items)
      .funcs(nullptr, "rna_Nurb_type_set")
      .label("Type")
      .description("The interpolation type for this curve element")
      .update("rna_Curve_update_data");

  srna.add_int("point_count_u", PROP_UNSIGNED)
      .editable(false) /* Editing this needs knot recalc. */
      .sdna("pntsu")
      .label("Points U")
      .description("Total number points for the curve or surface in the U direction")
      .update("rna_Curve_update_data");

  srna.add_int("point_count_v", PROP_UNSIGNED)
      .editable(false) /* Editing this needs knot recalc. */
      .sdna("pntsv")
      .label("Points V")
      .description("Total number points for the surface on the V direction")
      .update("rna_Curve_update_data");

  srna.add_int("order_u")
      .sdna("orderu")
      .animatable(false)
      .range(2, 64)
      .soft_range(2, 6)
      .label("Order U")
      .description(
          "NURBS order in the U direction. Higher values make each point "
          "influence a greater area, but have worse performance.")
      .update("rna_Nurb_update_knot_u");

  srna.add_int("order_v")
      .sdna("orderv")
      .animatable(false)
      .range(2, 64)
      .soft_range(2, 6)
      .label("Order V")
      .description(
          "NURBS order in the V direction. Higher values make each point "
          "influence a greater area, but have worse performance.")
      .update("rna_Nurb_update_knot_v");

  srna.add_int("resolution_u")
      .sdna("resolu")
      .animatable(false)
      .range(1, 1024)
      .soft_range(1, 64)
      .label("Resolution U")
      .description("Curve or Surface subdivisions per segment")
      .update("rna_Curve_update_data");

  srna.add_int("resolution_v")
      .sdna("resolv")
      .animatable(false)
      .range(1, 1024)
      .soft_range(1, 64)
      .label("Resolution V")
      .description("Surface subdivisions per segment")
      .update("rna_Curve_update_data");

  srna.add_bool("use_cyclic_u")
      .sdna("flagu", CU_NURB_CYCLIC)
      .animatable(false)
      .label("Cyclic U")
      .description("Make this curve or surface a closed loop in the U direction")
      .update("rna_Nurb_update_cyclic_u");

  srna.add_bool("use_cyclic_v")
      .sdna("flagv", CU_NURB_CYCLIC)
      .animatable(false)
      .label("Cyclic V")
      .description("Make this surface a closed loop in the V direction")
      .update("rna_Nurb_update_cyclic_v");

  srna.add_bool("use_endpoint_u")
      .sdna("flagu", CU_NURB_ENDPOINT)
      .animatable(false)
      .label("Endpoint U")
      .description("Make this nurbs curve or surface meet the endpoints in the U direction")
      .update("rna_Nurb_update_knot_u");

  srna.add_bool("use_endpoint_v")
      .sdna("flagv", CU_NURB_ENDPOINT)
      .animatable(false)
      .label("Endpoint V")
      .description("Make this nurbs surface meet the endpoints in the V direction")
      .update("rna_Nurb_update_knot_v");

  srna.add_bool("use_bezier_u")
      .sdna("flagu", CU_NURB_BEZIER)
      .animatable(false)
      .label("Bézier U")
      .description("Make this nurbs curve or surface act like a Bézier spline in the U direction")
      .update("rna_Nurb_update_knot_u");

  srna.add_bool("use_bezier_v")
      .sdna("flagv", CU_NURB_BEZIER)
      .animatable(false)
      .label("Bézier V")
      .description("Make this nurbs surface act like a Bézier spline in the V direction")
      .update("rna_Nurb_update_knot_v");

  srna.add_bool("use_smooth")
      .sdna("flag", CU_SMOOTH)
      .label("Smooth")
      .description("Smooth the normals of the surface or beveled curve")
      .update("rna_Curve_update_data");

  srna.add_bool("hide")
      .sdna("hide", 1)
      .label("Hide")
      .description("Hide this curve in Edit mode")
      .update("rna_Curve_update_data");

  srna.add_int("material_index", PROP_UNSIGNED)
      .sdna("mat_nr")
      .label("Material Index")
      .description("Material slot index of this curve")
      .funcs(nullptr, nullptr, "rna_Curve_material_index_range")
      .update("rna_Curve_update_data");

  srna.add_int("character_index", PROP_UNSIGNED)
      .sdna("charidx")
      .editable(false) /* Editing this needs knot recalc. */
      .label("Character Index")
      .description("Location of this character in the text data (only for text curves)")
      .update("rna_Curve_update_data");

  srna.path_func("rna_Curve_spline_path");

  RNA_api_curve_nurb(srna);
}

void RNA_def_curve(BlenderRNA *brna)
{
  rna_def_curve(brna);
  rna_def_surface(brna);
  rna_def_text(brna);
  rna_def_textbox(brna);
  rna_def_charinfo(brna);
  rna_def_bpoint(brna);
  rna_def_beztriple(brna);
  rna_def_curve_nurb(brna);
}

}  // namespace blender

#endif
