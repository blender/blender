/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <algorithm>
#include <cstdlib>

#include "DNA_mask_types.h"
#include "DNA_object_types.h" /* SELECT */
#include "DNA_scene_types.h"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "WM_types.hh"

#ifdef RNA_RUNTIME

#  include <algorithm>
#  include <fmt/format.h>

#  include "DNA_movieclip_types.h"

#  include "BLI_listbase.hh"
#  include "BLI_math_vector_c.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

#  include "BKE_global.hh"
#  include "BKE_mask.hh"
#  include "BKE_movieclip.hh"
#  include "BKE_tracking.hh"

#  include "DEG_depsgraph.hh"

#  include "RNA_access.hh"

#  include "WM_api.hh"

namespace blender {

static void rna_Mask_update_data(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Mask *mask = id_cast<Mask *>(ptr->owner_id);

  WM_main_add_notifier(NC_MASK | ND_DATA, mask);
  DEG_id_tag_update(&mask->id, 0);
}

static void rna_Mask_update_parent(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  MaskParent *parent = static_cast<MaskParent *>(ptr->data);

  if (parent->id) {
    if (GS(parent->id->name) == ID_MC) {
      MovieClip *clip = id_cast<MovieClip *>(parent->id);
      MovieTracking *tracking = &clip->tracking;
      MovieTrackingObject *tracking_object = BKE_tracking_object_get_named(tracking,
                                                                           parent->parent);

      if (tracking_object) {
        int clip_framenr = BKE_movieclip_remap_scene_to_clip_frame(clip, scene->r.cfra);

        if (parent->type == MASK_PARENT_POINT_TRACK) {
          MovieTrackingTrack *track = BKE_tracking_object_find_track_with_name(tracking_object,
                                                                               parent->sub_parent);

          if (track) {
            MovieTrackingMarker *marker = BKE_tracking_marker_get(track, clip_framenr);
            float marker_pos_ofs[2], parmask_pos[2];
            MovieClipUser user = {};

            BKE_movieclip_user_set_frame(&user, scene->r.cfra);

            add_v2_v2v2(marker_pos_ofs, marker->pos, track->offset);

            BKE_mask_coord_from_movieclip(clip, &user, parmask_pos, marker_pos_ofs);

            copy_v2_v2(parent->parent_orig, parmask_pos);
          }
        }
        else /* if (parent->type == MASK_PARENT_PLANE_TRACK) */ {
          MovieTrackingPlaneTrack *plane_track = BKE_tracking_object_find_plane_track_with_name(
              tracking_object, parent->sub_parent);
          if (plane_track) {
            MovieTrackingPlaneMarker *plane_marker = BKE_tracking_plane_marker_get(plane_track,
                                                                                   clip_framenr);

            memcpy(parent->parent_corners_orig,
                   plane_marker->corners,
                   sizeof(parent->parent_corners_orig));
            zero_v2(parent->parent_orig);
          }
        }
      }
    }
  }

  rna_Mask_update_data(bmain, scene, ptr);
}

static StructRNA *rna_MaskParent_id_typef(PointerRNA *ptr)
{
  MaskParent *mpar = static_cast<MaskParent *>(ptr->data);

  return ID_code_to_RNA_type(mpar->id_type);
}

static void rna_MaskParent_id_type_set(PointerRNA *ptr, int value)
{
  MaskParent *mpar = static_cast<MaskParent *>(ptr->data);

  /* change ID-type to the new type */
  mpar->id_type = value;

  /* clear the id-block if the type is invalid */
  if ((mpar->id) && (GS(mpar->id->name) != mpar->id_type)) {
    mpar->id = nullptr;
  }
}

static void rna_Mask_layers_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Mask *mask = id_cast<Mask *>(ptr->owner_id);

  rna_iterator_listbase_begin(iter, ptr, &mask->masklayers, nullptr);
}

static int rna_Mask_layer_active_index_get(PointerRNA *ptr)
{
  Mask *mask = id_cast<Mask *>(ptr->owner_id);

  return mask->masklay_act;
}

static void rna_Mask_layer_active_index_set(PointerRNA *ptr, int value)
{
  Mask *mask = id_cast<Mask *>(ptr->owner_id);

  mask->masklay_act = value;
}

static void rna_Mask_layer_active_index_range(
    PointerRNA *ptr, int *min, int *max, int *softmin, int *softmax)
{
  Mask *mask = id_cast<Mask *>(ptr->owner_id);

  *min = 0;
  *max = max_ii(0, mask->masklay_tot - 1);

  *softmin = *min;
  *softmax = *max;
}

static std::optional<std::string> rna_MaskLayer_path(const PointerRNA *ptr)
{
  const MaskLayer *masklay = static_cast<MaskLayer *>(ptr->data);
  char name_esc[sizeof(masklay->name) * 2];
  BLI_str_escape(name_esc, masklay->name);
  return fmt::format("layers[\"{}\"]", name_esc);
}

static PointerRNA rna_Mask_layer_active_get(PointerRNA *ptr)
{
  Mask *mask = id_cast<Mask *>(ptr->owner_id);
  MaskLayer *masklay = BKE_mask_layer_active(mask);

  return RNA_pointer_create_with_parent(*ptr, RNA_MaskLayer, masklay);
}

static void rna_Mask_layer_active_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  Mask *mask = id_cast<Mask *>(ptr->owner_id);
  MaskLayer *masklay = static_cast<MaskLayer *>(value.data);

  BKE_mask_layer_active_set(mask, masklay);
}

static void rna_MaskLayer_splines_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  MaskLayer *masklay = static_cast<MaskLayer *>(ptr->data);

  rna_iterator_listbase_begin(iter, ptr, &masklay->splines, nullptr);
}

static void rna_MaskLayer_name_set(PointerRNA *ptr, const char *value)
{
  Mask *mask = id_cast<Mask *>(ptr->owner_id);
  MaskLayer *masklay = static_cast<MaskLayer *>(ptr->data);
  char oldname[sizeof(masklay->name)], newname[sizeof(masklay->name)];

  /* need to be on the stack */
  STRNCPY(oldname, masklay->name);
  STRNCPY_UTF8(newname, value);

  BKE_mask_layer_rename(*mask->id.owner_bmain_for_write(), mask, masklay, oldname, newname);
}

static PointerRNA rna_MaskLayer_active_spline_get(PointerRNA *ptr)
{
  MaskLayer *masklay = static_cast<MaskLayer *>(ptr->data);

  return RNA_pointer_create_with_parent(*ptr, RNA_MaskSpline, masklay->act_spline);
}

static void rna_MaskLayer_active_spline_set(PointerRNA *ptr,
                                            PointerRNA value,
                                            ReportList * /*reports*/)
{
  MaskLayer *masklay = static_cast<MaskLayer *>(ptr->data);
  MaskSpline *spline = static_cast<MaskSpline *>(value.data);
  int index = BLI_findindex(&masklay->splines, spline);

  if (index != -1) {
    masklay->act_spline = spline;
  }
  else {
    masklay->act_spline = nullptr;
  }
}

static PointerRNA rna_MaskLayer_active_spline_point_get(PointerRNA *ptr)
{
  MaskLayer *masklay = static_cast<MaskLayer *>(ptr->data);

  return RNA_pointer_create_with_parent(*ptr, RNA_MaskSplinePoint, masklay->act_point);
}

static void rna_MaskLayer_active_spline_point_set(PointerRNA *ptr,
                                                  PointerRNA value,
                                                  ReportList * /*reports*/)
{
  MaskLayer *masklay = static_cast<MaskLayer *>(ptr->data);
  MaskSpline *spline;
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(value.data);

  masklay->act_point = nullptr;

  for (spline = masklay->splines.first(); spline; spline = spline->next) {
    if (point >= spline->points && point < spline->points + spline->tot_point) {
      masklay->act_point = point;

      break;
    }
  }
}

static void rna_MaskSplinePoint_handle1_get(PointerRNA *ptr, float *values)
{
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(ptr->data);
  BezTriple *bezt = &point->bezt;
  copy_v2_v2(values, bezt->vec[0]);
}

static void rna_MaskSplinePoint_handle1_set(PointerRNA *ptr, const float *values)
{
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(ptr->data);
  BezTriple *bezt = &point->bezt;
  copy_v2_v2(bezt->vec[0], values);
}

static void rna_MaskSplinePoint_handle2_get(PointerRNA *ptr, float *values)
{
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(ptr->data);
  BezTriple *bezt = &point->bezt;
  copy_v2_v2(values, bezt->vec[2]);
}

static void rna_MaskSplinePoint_handle2_set(PointerRNA *ptr, const float *values)
{
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(ptr->data);
  BezTriple *bezt = &point->bezt;
  copy_v2_v2(bezt->vec[2], values);
}

static void rna_MaskSplinePoint_ctrlpoint_get(PointerRNA *ptr, float *values)
{
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(ptr->data);
  BezTriple *bezt = &point->bezt;
  copy_v2_v2(values, bezt->vec[1]);
}

static void rna_MaskSplinePoint_ctrlpoint_set(PointerRNA *ptr, const float *values)
{
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(ptr->data);
  BezTriple *bezt = &point->bezt;
  copy_v2_v2(bezt->vec[1], values);
}

static int rna_MaskSplinePoint_handle_type_get(PointerRNA *ptr)
{
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(ptr->data);
  BezTriple *bezt = &point->bezt;

  return bezt->h1;
}

static MaskSpline *mask_spline_from_point(Mask *mask, MaskSplinePoint *point)
{
  MaskLayer *mask_layer;
  for (mask_layer = mask->masklayers.first(); mask_layer; mask_layer = mask_layer->next) {
    MaskSpline *spline;
    for (spline = mask_layer->splines.first(); spline; spline = spline->next) {
      if (point >= spline->points && point < spline->points + spline->tot_point) {
        return spline;
      }
    }
  }
  return nullptr;
}

static void mask_point_check_stick(MaskSplinePoint *point)
{
  BezTriple *bezt = &point->bezt;
  if (bezt->h1 == HD_ALIGN && bezt->h2 == HD_ALIGN) {
    float vec[3];
    sub_v3_v3v3(vec, bezt->vec[0], bezt->vec[1]);
    add_v3_v3v3(bezt->vec[2], bezt->vec[1], vec);
  }
}

static void rna_MaskSplinePoint_handle_type_set(PointerRNA *ptr, int value)
{
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(ptr->data);
  BezTriple *bezt = &point->bezt;
  MaskSpline *spline = mask_spline_from_point(id_cast<Mask *>(ptr->owner_id), point);

  bezt->h1 = bezt->h2 = eBezTriple_Handle(value);
  mask_point_check_stick(point);
  BKE_mask_calc_handle_point(spline, point);
}

static int rna_MaskSplinePoint_handle_left_type_get(PointerRNA *ptr)
{
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(ptr->data);
  BezTriple *bezt = &point->bezt;

  return bezt->h1;
}

static void rna_MaskSplinePoint_handle_left_type_set(PointerRNA *ptr, int value)
{
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(ptr->data);
  BezTriple *bezt = &point->bezt;
  MaskSpline *spline = mask_spline_from_point(id_cast<Mask *>(ptr->owner_id), point);

  bezt->h1 = eBezTriple_Handle(value);
  mask_point_check_stick(point);
  BKE_mask_calc_handle_point(spline, point);
}

static int rna_MaskSplinePoint_handle_right_type_get(PointerRNA *ptr)
{
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(ptr->data);
  BezTriple *bezt = &point->bezt;

  return bezt->h2;
}

static void rna_MaskSplinePoint_handle_right_type_set(PointerRNA *ptr, int value)
{
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(ptr->data);
  BezTriple *bezt = &point->bezt;
  MaskSpline *spline = mask_spline_from_point(id_cast<Mask *>(ptr->owner_id), point);

  bezt->h2 = eBezTriple_Handle(value);
  mask_point_check_stick(point);
  BKE_mask_calc_handle_point(spline, point);
}

/* ** API ** */

static MaskLayer *rna_Mask_layers_new(Mask *mask, const char *name)
{
  MaskLayer *masklay = BKE_mask_layer_new(mask, name);

  WM_main_add_notifier(NC_MASK | NA_EDITED, mask);

  return masklay;
}

static void rna_Mask_layers_remove(Mask *mask, ReportList *reports, PointerRNA *masklay_ptr)
{
  MaskLayer *masklay = static_cast<MaskLayer *>(masklay_ptr->data);
  if (BLI_findindex(&mask->masklayers, masklay) == -1) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Mask layer '%s' not found in mask '%s'",
                masklay->name,
                mask->id.name + 2);
    return;
  }

  BKE_mask_layer_remove(mask, masklay);
  masklay_ptr->invalidate();

  WM_main_add_notifier(NC_MASK | NA_EDITED, mask);
}

static void rna_Mask_layers_clear(Mask *mask)
{
  BKE_mask_layer_free_list(&mask->masklayers);

  WM_main_add_notifier(NC_MASK | NA_EDITED, mask);
}

static void rna_MaskSplinePoint_handle_single_select_set(PointerRNA *ptr, bool value)
{
  Mask *mask = id_cast<Mask *>(ptr->owner_id);
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(ptr->data);

  BKE_mask_point_select_set_handle(point, MASK_WHICH_HANDLE_STICK, value);

  DEG_id_tag_update(&mask->id, ID_RECALC_SELECT);
  WM_main_add_notifier(NC_MASK | NA_SELECTED, mask);
}

static bool rna_MaskSplinePoint_handle_single_select_get(PointerRNA *ptr)
{
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(ptr->data);

  return BKE_mask_point_is_handle_selected(point, MASK_WHICH_HANDLE_STICK);
}

static MaskSpline *rna_MaskLayer_spline_new(ID *id, MaskLayer *mask_layer)
{
  Mask *mask = id_cast<Mask *>(id);
  MaskSpline *new_spline;

  new_spline = BKE_mask_spline_add(mask_layer);

  WM_main_add_notifier(NC_MASK | NA_EDITED, mask);

  return new_spline;
}

static void rna_MaskLayer_spline_remove(ID *id,
                                        MaskLayer *mask_layer,
                                        ReportList *reports,
                                        PointerRNA *spline_ptr)
{
  Mask *mask = id_cast<Mask *>(id);
  MaskSpline *spline = static_cast<MaskSpline *>(spline_ptr->data);

  if (BKE_mask_spline_remove(mask_layer, spline) == false) {
    BKE_reportf(
        reports, RPT_ERROR, "Mask layer '%s' does not contain spline given", mask_layer->name);
    return;
  }

  spline_ptr->invalidate();

  DEG_id_tag_update(&mask->id, ID_RECALC_GEOMETRY);
}

static void rna_Mask_start_frame_set(PointerRNA *ptr, int value)
{
  Mask *data = static_cast<Mask *>(ptr->data);
  /* MINFRAME not MINAFRAME, since some output formats can't taken negative frames */
  CLAMP(value, MINFRAME, MAXFRAME);
  data->sfra = value;

  if (data->sfra >= data->efra) {
    data->efra = std::min(data->sfra, MAXFRAME);
  }
}

static void rna_Mask_end_frame_set(PointerRNA *ptr, int value)
{
  Mask *data = static_cast<Mask *>(ptr->data);
  CLAMP(value, MINFRAME, MAXFRAME);
  data->efra = value;

  if (data->sfra >= data->efra) {
    data->sfra = std::max(data->efra, MINFRAME);
  }
}

static void rna_MaskSpline_points_add(ID *id, MaskSpline *spline, int count)
{
  Mask *mask = id_cast<Mask *>(id);
  MaskLayer *layer;
  int active_point_index = -1;
  int i, spline_shape_index;

  if (count <= 0) {
    return;
  }

  for (layer = mask->masklayers.first(); layer; layer = layer->next) {
    if (BLI_findindex(&layer->splines, spline) != -1) {
      break;
    }
  }

  if (!layer) {
    /* Shall not happen actually */
    BLI_assert_msg(0, "No layer found for the spline");
    return;
  }

  if (layer->act_spline == spline) {
    active_point_index = layer->act_point - spline->points;
  }

  MaskSplinePoint *new_points = MEM_new_array<MaskSplinePoint>(spline->tot_point + count,
                                                               __func__);
  std::copy_n(spline->points, spline->tot_point, new_points);
  MEM_delete(spline->points);
  spline->points = new_points;
  spline->tot_point += count;

  if (active_point_index >= 0) {
    layer->act_point = spline->points + active_point_index;
  }

  spline_shape_index = BKE_mask_layer_shape_spline_to_index(layer, spline);

  for (i = 0; i < count; i++) {
    int point_index = spline->tot_point - count + i;
    MaskSplinePoint *new_point = spline->points + point_index;
    new_point->bezt.h1 = new_point->bezt.h2 = HD_ALIGN;
    BKE_mask_calc_handle_point_auto(spline, new_point, true);
    BKE_mask_parent_init(&new_point->parent);

    /* Not efficient, but there's no other way for now */
    BKE_mask_layer_shape_changed_add(layer, spline_shape_index + point_index, true, true);
  }

  WM_main_add_notifier(NC_MASK | ND_DATA, mask);
  DEG_id_tag_update(&mask->id, 0);
}

static void rna_MaskSpline_point_remove(ID *id,
                                        MaskSpline *spline,
                                        ReportList *reports,
                                        PointerRNA *point_ptr)
{
  Mask *mask = id_cast<Mask *>(id);
  MaskSplinePoint *point = static_cast<MaskSplinePoint *>(point_ptr->data);
  MaskSplinePoint *new_point_array;
  MaskLayer *layer;
  int active_point_index = -1;
  int point_index;

  for (layer = mask->masklayers.first(); layer; layer = layer->next) {
    if (BLI_findindex(&layer->splines, spline) != -1) {
      break;
    }
  }

  if (!layer) {
    /* Shall not happen actually */
    BKE_report(reports, RPT_ERROR, "Mask layer not found for given spline");
    return;
  }

  if (point < spline->points || point >= spline->points + spline->tot_point) {
    BKE_report(reports, RPT_ERROR, "Point is not found in given spline");
    return;
  }

  if (layer->act_spline == spline) {
    active_point_index = layer->act_point - spline->points;
  }

  point_index = point - spline->points;

  new_point_array = MEM_new_array<MaskSplinePoint>(size_t(spline->tot_point) - 1,
                                                   "remove mask point");

  memcpy(new_point_array, spline->points, sizeof(MaskSplinePoint) * point_index);
  memcpy(new_point_array + point_index,
         spline->points + point_index + 1,
         sizeof(MaskSplinePoint) * (spline->tot_point - point_index - 1));

  MEM_delete(spline->points);
  spline->points = new_point_array;
  spline->tot_point--;

  if (active_point_index >= 0) {
    if (active_point_index == point_index) {
      layer->act_point = nullptr;
    }
    else if (active_point_index < point_index) {
      layer->act_point = spline->points + active_point_index;
    }
    else {
      layer->act_point = spline->points + active_point_index - 1;
    }
  }

  BKE_mask_layer_shape_changed_remove(
      layer, BKE_mask_layer_shape_spline_to_index(layer, spline) + point_index, 1);

  WM_main_add_notifier(NC_MASK | ND_DATA, mask);
  DEG_id_tag_update(&mask->id, 0);

  point_ptr->invalidate();
}

}  // namespace blender

#else

namespace blender {

static void rna_def_maskParent(BlenderRNA *brna)
{
  static const EnumPropertyItem mask_id_type_items[] = {
      {ID_MC, "MOVIECLIP", ICON_SEQUENCE, "Movie Clip", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem parent_type_items[] = {
      {MASK_PARENT_POINT_TRACK, "POINT_TRACK", 0, "Point Track", ""},
      {MASK_PARENT_PLANE_TRACK, "PLANE_TRACK", 0, "Plane Track", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MaskParent");
  srna.label("Mask Parent").description("Parenting settings for masking element");

  /* Target Properties - ID-block to Drive */
  srna.add_pointer("id")
      .struct_type("ID")
      .editable()
      .id_refcount(false)
      // .editable_func("rna_maskSpline_id_editable")
      .funcs(nullptr, nullptr, "rna_MaskParent_id_typef")
      .label("ID")
      .description("ID-block to which masking element would be parented to or to its property")
      .update("rna_Mask_update_parent");

  srna.add_enum("id_type")
      .sdna("id_type")
      .items(mask_id_type_items)
      .default_value(ID_MC)
      .funcs(nullptr, "rna_MaskParent_id_type_set")
      // .editable_func("rna_MaskParent_id_type_editable")
      .label("ID Type")
      .description("Type of ID-block that can be used")
      .update("rna_Mask_update_parent");

  /* type */
  srna.add_enum("type")
      .items(parent_type_items)
      .label("Parent Type")
      .description("Parent Type")
      .update("rna_Mask_update_parent");

  /* parent */
  srna.add_string("parent")
      .label("Parent")
      .description("Name of parent object in specified data-block to which parenting happens")
      .maxlength(MAX_ID_NAME - 2)
      .update("rna_Mask_update_parent");

  /* sub_parent */
  srna.add_string("sub_parent")
      .label("Sub Parent")
      .description("Name of parent sub-object in specified data-block to which parenting happens")
      .maxlength(MAX_ID_NAME - 2)
      .update("rna_Mask_update_parent");
}

static void rna_def_maskSplinePointUW(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MaskSplinePointUW");
  srna.label("Mask Spline UW Point")
      .description("Single point in spline segment defining feather");

  /* u */
  srna.add_float("u")
      .sdna("u")
      .range(0.0, 1.0)
      .label("U")
      .description("U coordinate of point along spline segment")
      .update("rna_Mask_update_data");

  /* weight */
  srna.add_float("weight")
      .sdna("w")
      .range(0.0, 1.0)
      .label("Weight")
      .description("Weight of feather point")
      .update("rna_Mask_update_data");

  /* select */
  srna.add_bool("select")
      .sdna("flag", SELECT)
      .label("Select")
      .description("Selection status")
      .update("rna_Mask_update_data");
}

static void rna_def_maskSplinePoint(BlenderRNA *brna)
{
  static const EnumPropertyItem handle_type_items[] = {
      {HD_AUTO, "AUTO", 0, "Auto", ""},
      {HD_VECT, "VECTOR", 0, "Vector", ""},
      {HD_ALIGN, "ALIGNED", 0, "Aligned Single", ""},
      {HD_ALIGN_DOUBLESIDE, "ALIGNED_DOUBLESIDE", 0, "Aligned", ""},
      {HD_FREE, "FREE", 0, "Free", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna_def_maskSplinePointUW(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "MaskSplinePoint");
  srna.label("Mask Spline Point").description("Single point in spline used for defining mask");

  /* Vector values */
  srna.add_float_array("handle_left", 2, PROP_TRANSLATION)
      .funcs("rna_MaskSplinePoint_handle1_get", "rna_MaskSplinePoint_handle1_set")
      .label("Handle 1")
      .description("Coordinates of the first handle")
      .update("rna_Mask_update_data");

  srna.add_float_array("co", 2, PROP_TRANSLATION)
      .funcs("rna_MaskSplinePoint_ctrlpoint_get", "rna_MaskSplinePoint_ctrlpoint_set")
      .label("Control Point")
      .description("Coordinates of the control point")
      .update("rna_Mask_update_data");

  srna.add_float_array("handle_right", 2, PROP_TRANSLATION)
      .funcs("rna_MaskSplinePoint_handle2_get", "rna_MaskSplinePoint_handle2_set")
      .label("Handle 2")
      .description("Coordinates of the second handle")
      .update("rna_Mask_update_data");

  /* handle_type */
  srna.add_enum("handle_type")
      .funcs("rna_MaskSplinePoint_handle_type_get", "rna_MaskSplinePoint_handle_type_set")
      .items(handle_type_items)
      .label("Handle Type")
      .description("Handle type")
      .update("rna_Mask_update_data");

  /* handle_type */
  srna.add_enum("handle_left_type")
      .funcs("rna_MaskSplinePoint_handle_left_type_get",
             "rna_MaskSplinePoint_handle_left_type_set")
      .items(handle_type_items)
      .label("Handle 1 Type")
      .description("Handle type")
      .update("rna_Mask_update_data");

  /* handle_right */
  srna.add_enum("handle_right_type")
      .funcs("rna_MaskSplinePoint_handle_right_type_get",
             "rna_MaskSplinePoint_handle_right_type_set")
      .items(handle_type_items)
      .label("Handle 2 Type")
      .description("Handle type")
      .update("rna_Mask_update_data");

  /* weight */
  srna.add_float("weight")
      .sdna("bezt.weight")
      .range(0.0, 1.0)
      .label("Weight")
      .description("Weight of the point")
      .update("rna_Mask_update_data");

  /* select */

  /* DEPRECATED */
  srna.add_bool("select")
      .sdna("bezt.f2", SELECT)
      .label("Select")
      .description(
          "Selection status of the control point. (Deprecated: use Select Control Point instead)")
      .update("rna_Mask_update_data");

  srna.add_bool("select_left_handle")
      .sdna("bezt.f1", SELECT)
      .label("Select Left Handle")
      .description("Selection status of the left handle")
      .update("rna_Mask_update_data");

  srna.add_bool("select_control_point")
      .sdna("bezt.f2", SELECT)
      .label("Select Control Point")
      .description("Selection status of the control point")
      .update("rna_Mask_update_data");

  srna.add_bool("select_right_handle")
      .sdna("bezt.f3", SELECT)
      .label("Select Right Handle")
      .description("Selection status of the right handle")
      .update("rna_Mask_update_data");

  srna.add_bool("select_single_handle")
      .funcs("rna_MaskSplinePoint_handle_single_select_get",
             "rna_MaskSplinePoint_handle_single_select_set")
      .label("Select Aligned Single Handle")
      .description("Selection status of the Aligned Single handle")
      .update("rna_Mask_update_data");

  /* parent */
  srna.add_pointer("parent").never_null().struct_type("MaskParent");

  /* feather points */
  srna.add_collection("feather_points")
      .struct_type("MaskSplinePointUW")
      .sdna("uw", "tot_uw")
      .label("Feather Points")
      .description("Points defining feather");
}

static void rna_def_mask_splines(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MaskSplines");
  srna.sdna("MaskLayer").label("Mask Splines").description("Collection of masking splines");

  /* Create new spline */
  rna::FunctionBuilder func = srna.add_function("new", "rna_MaskLayer_spline_new");
  func.use_self_id().description("Add a new spline to the layer");
  func.add_pointer("spline")
      .struct_type("MaskSpline")
      .label("")
      .description("The newly created spline")
      .never_null()
      .function_return();

  /* Remove the spline */
  func = srna.add_function("remove", "rna_MaskLayer_spline_remove");
  func.use_self_id().description("Remove a spline from a layer").use_reports();
  func.add_pointer("spline")
      .struct_type("MaskSpline")
      .label("")
      .description("The spline to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  /* active spline */
  srna.add_pointer("active")
      .struct_type("MaskSpline")
      .funcs("rna_MaskLayer_active_spline_get", "rna_MaskLayer_active_spline_set")
      .editable()
      .never_unlink()
      .label("Active Spline")
      .description("Active spline of masking layer");

  /* active point */
  srna.add_pointer("active_point")
      .struct_type("MaskSplinePoint")
      .funcs("rna_MaskLayer_active_spline_point_get", "rna_MaskLayer_active_spline_point_set")
      .editable()
      .never_unlink()
      .label("Active Point")
      .description("Active point of masking layer");
}

static void rna_def_maskSplinePoints(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MaskSplinePoints");
  srna.sdna("MaskSpline")
      .label("Mask Spline Points")
      .description("Collection of masking spline points");

  /* Create new point */
  rna::FunctionBuilder func = srna.add_function("add", "rna_MaskSpline_points_add");
  func.use_self_id().description("Add a number of point to this spline");
  func.add_int("count")
      .label("Number")
      .description("Number of points to add to the spline")
      .default_value(1)
      .range(0, INT_MAX)
      .required();

  /* Remove the point */
  func = srna.add_function("remove", "rna_MaskSpline_point_remove");
  func.use_self_id().description("Remove a point from a spline").use_reports();
  func.add_pointer("point")
      .struct_type("MaskSplinePoint")
      .label("")
      .description("The point to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_maskSpline(BlenderRNA *brna)
{
  static const EnumPropertyItem spline_interpolation_items[] = {
      {MASK_SPLINE_INTERP_LINEAR, "LINEAR", 0, "Linear", ""},
      {MASK_SPLINE_INTERP_EASE, "EASE", 0, "Ease", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem spline_offset_mode_items[] = {
      {MASK_SPLINE_OFFSET_EVEN, "EVEN", 0, "Even", "Calculate even feather offset"},
      {MASK_SPLINE_OFFSET_SMOOTH,
       "SMOOTH",
       0,
       "Smooth",
       "Calculate feather offset as a second curve"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna_def_maskSplinePoint(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "MaskSpline");
  srna.label("Mask spline").description("Single spline used for defining mask shape");

  /* offset mode */
  srna.add_enum("offset_mode")
      .sdna("offset_mode")
      .items(spline_offset_mode_items)
      .label("Feather Offset")
      .description("The method used for calculating the feather offset")
      .translation_context(BLT_I18NCONTEXT_ID_MASK)
      .update("rna_Mask_update_data");

  /* weight interpolation */
  srna.add_enum("weight_interpolation")
      .sdna("weight_interp")
      .items(spline_interpolation_items)
      .label("Weight Interpolation")
      .description("The type of weight interpolation for spline")
      .update("rna_Mask_update_data");

  /* cyclic */
  srna.add_bool("use_cyclic")
      .animatable(false)
      .sdna("flag", MASK_SPLINE_CYCLIC)
      .label("Cyclic")
      .description("Make this spline a closed loop")
      .update(NC_MASK | NA_EDITED, "rna_Mask_update_data");

  /* fill */
  srna.add_bool("use_fill")
      .animatable(false)
      .sdna_negative("flag", MASK_SPLINE_NOFILL)
      .label("Fill")
      .description("Make this spline filled")
      .translation_context(BLT_I18NCONTEXT_ID_MASK)
      .update(NC_MASK | NA_EDITED, "rna_Mask_update_data");

  /* self-intersection check */
  srna.add_bool("use_self_intersection_check")
      .animatable(false)
      .sdna("flag", MASK_SPLINE_NOINTERSECT)
      .label("Self Intersection Check")
      .description("Prevent feather from self-intersections")
      .update(NC_MASK | NA_EDITED, "rna_Mask_update_data");

  srna.add_collection("points")
      .struct_type("MaskSplinePoint")
      .sdna("points", "tot_point")
      .label("Points")
      .description("Collection of points")
      .srna("MaskSplinePoints");
}

static void rna_def_mask_layer(BlenderRNA *brna)
{
  static const EnumPropertyItem masklay_blend_mode_items[] = {
      {MASK_BLEND_MERGE_ADD, "MERGE_ADD", 0, "Merge Add", ""},
      {MASK_BLEND_MERGE_SUBTRACT, "MERGE_SUBTRACT", 0, "Merge Subtract", ""},
      {MASK_BLEND_ADD, "ADD", 0, "Add", ""},
      {MASK_BLEND_SUBTRACT, "SUBTRACT", 0, "Subtract", ""},
      {MASK_BLEND_LIGHTEN, "LIGHTEN", 0, "Lighten", ""},
      {MASK_BLEND_DARKEN, "DARKEN", 0, "Darken", ""},
      {MASK_BLEND_MUL, "MUL", 0, "Multiply", ""},
      {MASK_BLEND_REPLACE, "REPLACE", 0, "Replace", ""},
      {MASK_BLEND_DIFFERENCE, "DIFFERENCE", 0, "Difference", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem fill_solver_items[] = {
      {MASK_FILL_SOLVER_SWEEP_LINE,
       "SWEEP_LINE",
       0,
       "Sweep Line",
       "Fast without support for self-intersection"},
      {MASK_FILL_SOLVER_CDT,
       "CDT",
       0,
       "Delaunay",
       "Constrained Delaunay Triangulation (CDT), robust with support for self-intersections"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna_def_maskSpline(brna);
  rna_def_mask_splines(brna);
  rna_def_maskSplinePoints(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "MaskLayer");
  srna.label("Mask Layer")
      .description("Single layer used for masking pixels")
      .path_func("rna_MaskLayer_path");

  /* name */
  srna.add_string("name")
      .label("Name")
      .description("Unique name of layer")
      .funcs(nullptr, nullptr, "rna_MaskLayer_name_set")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .maxlength(MAX_ID_NAME - 2)
      .update("rna_Mask_update_data")
      .name_property();

  /* splines */
  srna.add_collection("splines")
      .funcs("rna_MaskLayer_splines_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_iterator_listbase_get")
      .struct_type("MaskSpline")
      .label("Splines")
      .description("Collection of splines which defines this layer")
      .srna("MaskSplines");

  /* restrict */
  srna.add_bool("hide")
      .sdna("visibility_flag", MASK_HIDE_VIEW)
      .label("Restrict View")
      .description("Restrict visibility in the viewport")
      .icon(ICON_RESTRICT_VIEW_OFF, -1)
      .update(NC_MASK | ND_DRAW);

  srna.add_bool("hide_select")
      .sdna("visibility_flag", MASK_HIDE_SELECT)
      .label("Restrict Select")
      .description("Restrict selection in the viewport")
      .icon(ICON_RESTRICT_SELECT_OFF, -1)
      .update(NC_MASK | ND_DRAW);

  srna.add_bool("hide_render")
      .sdna("visibility_flag", MASK_HIDE_RENDER)
      .label("Restrict Render")
      .description("Restrict renderability")
      .icon(ICON_RESTRICT_RENDER_OFF, -1)
      .update(NC_MASK | NA_EDITED);

  /* Select (for dope-sheet). */
  srna.add_bool("select")
      .sdna("flag", MASK_LAYERFLAG_SELECT)
      .label("Select")
      .description("Layer is selected for editing in the Dope Sheet");
  //  .update(NC_SCREEN | ND_MASK)

  /* render settings */
  srna.add_float("alpha")
      .sdna("alpha")
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Opacity")
      .description("Render Opacity")
      .update(NC_MASK | NA_EDITED);

  /* weight interpolation */
  srna.add_enum("blend")
      .sdna("blend")
      .items(masklay_blend_mode_items)
      .label("Blend")
      .description("Method of blending mask layers")
      .update("rna_Mask_update_data")
      .update(NC_MASK | NA_EDITED);

  srna.add_bool("invert")
      .sdna("blend_flag", MASK_BLENDFLAG_INVERT)
      .label("Invert")
      .description("Invert the mask black/white")
      .update(NC_MASK | NA_EDITED);

  srna.add_enum("falloff")
      .sdna("falloff")
      .items(rna_enum_proportional_falloff_curve_only_items)
      .label("Falloff")
      .description("Falloff type of the feather")
      .translation_context(BLT_I18NCONTEXT_ID_CURVE_LEGACY) /* Abusing id_curve :/ */
      .update(NC_MASK | NA_EDITED);

  /* filling options */
  srna.add_enum("fill_solver")
      .sdna("fill_solver")
      .items(fill_solver_items)
      .label("Fill Solver")
      .description("Triangulation solver for filling 2D curves")
      .update(NC_MASK | ND_DRAW);

  srna.add_bool("use_fill_holes")
      .sdna_negative("flag", MASK_LAYERFLAG_FILL_DISCRETE)
      .label("Calculate Holes")
      .description("Calculate holes when filling overlapping curves")
      .update(NC_MASK | NA_EDITED);

  srna.add_bool("use_fill_overlap")
      .sdna("flag", MASK_LAYERFLAG_FILL_OVERLAP)
      .label("Calculate Overlap")
      .description(
          "Calculate self intersections and overlap before filling "
          "(only for the sweep-line solver)")
      .update(NC_MASK | NA_EDITED);
}

static void rna_def_masklayers(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("MaskLayers");
  rna::StructBuilder srna = rna::add_struct(brna, "MaskLayers");
  srna.sdna("Mask").label("Mask Layers").description("Collection of layers used by mask");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Mask_layers_new");
  func.description("Add layer to this mask");
  func.add_string("name").label("Name").description("Name of new layer");
  func.add_pointer("layer")
      .struct_type("MaskLayer")
      .label("")
      .description("New mask layer")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Mask_layers_remove");
  func.use_reports().description("Remove layer from this mask");
  func.add_pointer("layer")
      .struct_type("MaskLayer")
      .label("")
      .description("Shape to be removed")
      .never_null()
      .required()
      .rna_pointer_ref();

  /* clear all layers */
  func = srna.add_function("clear", "rna_Mask_layers_clear");
  func.description("Remove all mask layers");

  /* active layer */
  srna.add_pointer("active")
      .struct_type("MaskLayer")
      .funcs("rna_Mask_layer_active_get", "rna_Mask_layer_active_set")
      .editable()
      .never_unlink()
      .label("Active Shape")
      .description("Active layer in this mask");
}

static void rna_def_mask(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna_def_mask_layer(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "Mask", "ID");
  srna.label("Mask")
      .description("Mask data-block defining mask for compositing")
      .icon(ICON_MOD_MASK);

  /* mask layers */
  prop = srna.add_collection("layers")
             .funcs("rna_Mask_layers_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_iterator_listbase_get")
             .struct_type("MaskLayer")
             .label("Layers")
             .description("Collection of layers which defines this mask");
  rna_def_masklayers(brna, prop);

  /* active masklay index */
  srna.add_int("active_layer_index")
      .sdna("masklay_act")
      .animatable(false)
      .funcs("rna_Mask_layer_active_index_get",
             "rna_Mask_layer_active_index_set",
             "rna_Mask_layer_active_index_range")
      .label("Active Shape Index")
      .description("Index of active layer in list of all mask's layers")
      .update(NC_MASK | ND_DRAW);

  /* frame range */
  srna.add_int("frame_start", PROP_TIME)
      .animatable(false)
      .sdna("sfra")
      .funcs(nullptr, "rna_Mask_start_frame_set")
      .range(MINFRAME, MAXFRAME)
      .label("Start Frame")
      .description("First frame of the mask (used for sequencer)")
      .update(NC_MASK | ND_DRAW);

  srna.add_int("frame_end", PROP_TIME)
      .animatable(false)
      .sdna("efra")
      .funcs(nullptr, "rna_Mask_end_frame_set")
      .range(MINFRAME, MAXFRAME)
      .label("End Frame")
      .description("Final frame of the mask (used for sequencer)")
      .update(NC_MASK | ND_DRAW);

  /* pointers */
  rna_def_animdata_common(srna);
}

void RNA_def_mask(BlenderRNA *brna)
{
  rna_def_maskParent(brna);
  rna_def_mask(brna);
}

}  // namespace blender

#endif
