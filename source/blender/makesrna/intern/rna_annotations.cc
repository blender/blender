/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "DNA_gpencil_legacy_types.h"
#include "DNA_scene_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "RNA_path.hh"

#include "rna_internal.hh"

#include "WM_types.hh"

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "BLT_translation.hh"

#  include "BLI_listbase.hh"
#  include "BLI_math_base_c.hh"
#  include "BLI_memory_utils.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"
#  include "BLI_string_utils.hh"

#  include "BKE_animsys.hh"
#  include "BKE_annotations.h"
#  include "BKE_dynamic_override.hh"
#  include "BKE_global.hh"
#  include "BKE_icons.hh"
#  include "BKE_report.hh"

#  include "DEG_depsgraph.hh"

#  include "WM_api.hh"

namespace blender {

static bGPdata *rna_annotations(const PointerRNA *ptr)
{
  return reinterpret_cast<bGPdata *>(ptr->owner_id);
}

static void rna_annotation_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, nullptr);
}

/* Poll Callback to filter legacy GP Datablocks to only show those for Annotations */
bool rna_GPencil_datablocks_annotations_poll(PointerRNA * /*ptr*/, const PointerRNA value)
{
  bGPdata *gpd = static_cast<bGPdata *>(value.data);
  return (gpd->flag & GP_DATA_ANNOTATIONS) != 0;
}

static bGPDframe *rna_annotation_frame_new(bGPDlayer *layer,
                                           ReportList *reports,
                                           int frame_number,
                                           bool active)
{
  bGPDframe *frame;

  if (BKE_annotations_layer_frame_find(layer, frame_number)) {
    BKE_reportf(reports, RPT_ERROR, "Frame already exists on this frame number %d", frame_number);
    return nullptr;
  }

  frame = BKE_annotations_frame_addnew(layer, frame_number);
  if (active) {
    layer->actframe = BKE_annotations_layer_frame_get(layer, frame_number, GP_GETFRAME_USE_PREV);
  }
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, nullptr);

  return frame;
}

static void rna_annotation_frame_remove(bGPDlayer *layer,
                                        ReportList *reports,
                                        PointerRNA *frame_ptr)
{
  bGPDframe *frame = static_cast<bGPDframe *>(frame_ptr->data);
  if (BLI_findindex(&layer->frames, frame) == -1) {
    BKE_report(reports, RPT_ERROR, "Frame not found in annotation layer");
    return;
  }

  BKE_annotations_layer_frame_delete(layer, frame);
  frame_ptr->invalidate();

  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, nullptr);
}

static bGPDframe *rna_annotation_frame_copy(bGPDlayer *layer, bGPDframe *src)
{
  bGPDframe *frame = BKE_annotations_frame_duplicate(src, true);

  while (BKE_annotations_layer_frame_find(layer, frame->framenum)) {
    frame->framenum++;
  }

  BLI_addtail(&layer->frames, frame);

  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, nullptr);

  return frame;
}

static bGPDlayer *rna_annotation_layer_new(bGPdata *gpd, const char *name, bool setactive)
{
  bGPDlayer *gpl = BKE_annotations_layer_addnew(gpd, name, setactive != 0, false);

  WM_main_add_notifier(NC_GPENCIL | ND_DATA | NA_EDITED, nullptr);

  return gpl;
}

static void rna_annotation_layer_remove(bGPdata *gpd, ReportList *reports, PointerRNA *layer_ptr)
{
  bGPDlayer *layer = static_cast<bGPDlayer *>(layer_ptr->data);
  if (BLI_findindex(&gpd->layers, layer) == -1) {
    BKE_report(reports, RPT_ERROR, "Layer not found in annotation data");
    return;
  }

  BKE_annotations_layer_delete(gpd, layer);
  layer_ptr->invalidate();

  WM_main_add_notifier(NC_GPENCIL | ND_DATA | NA_EDITED, nullptr);
}

static std::optional<std::string> rna_annotation_layer_path(const PointerRNA *ptr)
{
  bGPDlayer *gpl = static_cast<bGPDlayer *>(ptr->data);
  char name_esc[sizeof(gpl->info) * 2];

  BLI_str_escape(name_esc, gpl->info);

  return fmt::format("layers[\"{}\"]", name_esc);
}

static int rna_annotation_layer_active_frame_editable(const PointerRNA *ptr,
                                                      const char ** /*r_info*/)
{
  bGPDlayer *gpl = static_cast<bGPDlayer *>(ptr->data);

  /* surely there must be other criteria too... */
  if (gpl->flag & GP_LAYER_LOCKED) {
    return 0;
  }
  return PROP_EDITABLE;
}

static void rna_annotation_layer_info_set(PointerRNA *ptr, const char *value)
{
  bGPdata *gpd = rna_annotations(ptr);
  bGPDlayer *gpl = static_cast<bGPDlayer *>(ptr->data);

  char oldname[sizeof(gpl->info)] = "";
  STRNCPY_UTF8(oldname, gpl->info);

  /* copy the new name into the name slot */
  STRNCPY_UTF8(gpl->info, value);

  BLI_uniquename(
      &gpd->layers, gpl, DATA_("GP_Layer"), '.', offsetof(bGPDlayer, info), sizeof(gpl->info));

  /* Now fix animation and dynoverride paths. */
  if (ptr->owner_id) {
    if (Main *bmain = ptr->owner_id->owner_bmain_for_write()) {
      const std::string old_infix = RNA_path_name_to_infix(oldname);
      const std::string new_infix = RNA_path_name_to_infix(gpl->info);
      BKE_animdata_fix_paths(*ptr->owner_id,
                             "layers",
                             old_infix,
                             new_infix,
                             /*verify_paths=*/true,
                             *bmain);
      bke::dynoverride::fix_rna_paths_rename(*bmain,
                                             *ptr->owner_id,
                                             "layers",
                                             old_infix,
                                             new_infix,
                                             0,
                                             0,
                                             /*verify_paths=*/true,
                                             /*infix_is_name=*/false);
    }
  }

  /* Fix mask layers. */
  for (bGPDlayer &gpl_ : gpd->layers) {
    for (bGPDlayer_Mask &mask : gpl_.mask_layers) {
      if (STREQ(mask.name, oldname)) {
        STRNCPY(mask.name, gpl->info);
      }
    }
  }
}

static int rna_annotation_active_layer_index_get(PointerRNA *ptr)
{
  bGPdata *gpd = rna_annotations(ptr);
  bGPDlayer *gpl = BKE_annotations_layer_active_get(gpd);

  return BLI_findindex(&gpd->layers, gpl);
}

static void rna_annotation_active_layer_index_set(PointerRNA *ptr, int value)
{
  bGPdata *gpd = rna_annotations(ptr);
  bGPDlayer *gpl = static_cast<bGPDlayer *>(BLI_findlink(&gpd->layers, value));

  BKE_annotations_layer_active_set(gpd, gpl);

  /* Now do standard updates... */
  DEG_id_tag_update(&gpd->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | ND_DATA | NA_EDITED | ND_SPACE_PROPERTIES, nullptr);
}

static void rna_annotation_active_layer_index_range(
    PointerRNA *ptr, int *min, int *max, int *softmin, int *softmax)
{
  bGPdata *gpd = rna_annotations(ptr);

  *min = 0;
  *max = max_ii(0, gpd->layers.count() - 1);

  *softmin = *min;
  *softmax = *max;
}

static const EnumPropertyItem *rna_annotation_active_layer_itemf(bContext *C,
                                                                 PointerRNA *ptr,
                                                                 PropertyRNA * /*prop*/,
                                                                 bool *r_free)
{
  bGPdata *gpd = rna_annotations(ptr);
  bGPDlayer *gpl;
  EnumPropertyItem *item = nullptr, item_tmp = {0};
  int totitem = 0;
  int i = 0;

  if (ELEM(nullptr, C, gpd)) {
    return rna_enum_dummy_NULL_items;
  }

  /* Existing layers */
  for (gpl = gpd->layers.first(), i = 0; gpl; gpl = gpl->next, i++) {
    item_tmp.identifier = gpl->info;
    item_tmp.name = gpl->info;
    item_tmp.value = i;

    item_tmp.icon = (gpd->flag & GP_DATA_ANNOTATIONS) ? BKE_icon_gplayer_color_ensure(gpl) :
                                                        ICON_GREASEPENCIL;

    RNA_enum_item_add(&item, &totitem, &item_tmp);
  }

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

static bGPDstroke *rna_annotation_stroke_new(bGPDframe *frame)
{
  /* Use MEM_new<T> for struct allocation. */
  bGPDstroke *stroke = MEM_new<bGPDstroke>("gp_stroke");
  if (stroke == nullptr) {
    return nullptr;
  }

  /* Set some default values. */
  stroke->thickness = 1;
  stroke->fill_opacity_fac = 1.0f;
  stroke->hardness = 1.0f;
  stroke->uv_scale = 1.0f;
  stroke->flag = GP_STROKE_3DSPACE;
  stroke->mat_nr = 0;
  stroke->caps[0] = GP_STROKE_CAP_ROUND;
  stroke->caps[1] = GP_STROKE_CAP_ROUND;

  BLI_addtail(&frame->strokes, stroke);
  WM_main_add_notifier(NC_GPENCIL | ND_DATA, nullptr);
  return stroke;
}

static void rna_annotation_stroke_remove(bGPDframe *frame,
                                         ReportList *reports,
                                         PointerRNA *stroke_ptr)
{
  bGPDstroke *stroke = static_cast<bGPDstroke *>(stroke_ptr->data);

  if (BLI_findindex(&frame->strokes, stroke) == -1) {
    BKE_reportf(reports, RPT_ERROR, "Stroke not found in frame");
    return;
  }

  BLI_remlink(&frame->strokes, stroke);
  BKE_annotations_free_stroke(stroke);

  /* Clear ptrs. */
  stroke_ptr->data = nullptr;
  stroke_ptr->type = nullptr;

  WM_main_add_notifier(NC_GPENCIL | ND_DATA, nullptr);
}

static void rna_annotation_stroke_point_add(bGPDstroke *stroke,
                                            const int count,
                                            const float pressure,
                                            const float strength)
{
  /* Count is always >=1(RNA min set to 1). */
  if (count <= 0) {
    return;
  }

  const int old_count = stroke->totpoints;
  const int new_count = old_count + count;

  bGPDspoint *old_points = stroke->points;
  stroke->points = MEM_new_array<bGPDspoint>(new_count, "gp_stroke_points");

  /* Copy existing points using assignment (void* cast to avoid -Wclass-memaccess). */
  if (old_points && old_count > 0) {
    uninitialized_move_n(old_points, old_count, stroke->points);
  }

  for (int i = old_count; i < new_count; i++) {
    bGPDspoint *pt = &stroke->points[i];
    pt->pressure = pressure;
    pt->strength = strength;
    pt->time = 0.0f;
    pt->x = 0.0f;
    pt->y = 0.0f;
    pt->z = 0.0f;
  }

  if (old_points) {
    MEM_delete(old_points);
  }

  stroke->totpoints = new_count;

  WM_main_add_notifier(NC_GPENCIL | ND_DATA, nullptr);
}

static void rna_annotation_stroke_point_remove(bGPDstroke *stroke,
                                               ReportList *reports,
                                               const int index)
{
  if (stroke->totpoints <= 0) {
    BKE_report(reports, RPT_ERROR, "Stroke has no points");
    return;
  }

  if (index < 0 || index >= stroke->totpoints) {
    BKE_reportf(reports, RPT_ERROR, "Index %d out of range [0, %d]", index, stroke->totpoints - 1);
    return;
  }

  if (stroke->totpoints == 1) {
    BKE_report(reports, RPT_ERROR, "Cannot remove last point from stroke");
    return;
  }

  const int new_count = stroke->totpoints - 1;

  bGPDspoint *old_points = stroke->points;
  stroke->points = MEM_new_array<bGPDspoint>(new_count, "gp_stroke_points");

  /* Copy points before removed index. */
  if (index > 0) {
    uninitialized_move_n(old_points, index, stroke->points);
  }

  /* Copy points after removed index. */
  if (index < new_count) {
    uninitialized_move_n(&old_points[index + 1], new_count - index, &stroke->points[index]);
  }

  MEM_delete(old_points);

  stroke->totpoints = new_count;

  WM_main_add_notifier(NC_GPENCIL | ND_DATA, nullptr);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_annotation_strokes_api(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("AnnotationStrokes");
  rna::StructBuilder srna = rna::add_struct(brna, "AnnotationStrokes");
  srna.sdna("bGPDframe")
      .label("Annotation Strokes")
      .description("Collection of annotation strokes");

  rna::FunctionBuilder func = srna.add_function("new", "rna_annotation_stroke_new");
  func.description("Add a new annotation stroke");
  func.add_pointer("stroke")
      .struct_type("AnnotationStroke")
      .label("")
      .description("The newly created stroke")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_annotation_stroke_remove");
  func.description("Remove an annotation stroke").use_reports();
  func.add_pointer("stroke")
      .struct_type("AnnotationStroke")
      .label("")
      .description("The stroke to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_annotation_stroke_points_api(BlenderRNA *brna,
                                                 rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("AnnotationStrokePoints");
  rna::StructBuilder srna = rna::add_struct(brna, "AnnotationStrokePoints");
  srna.sdna("bGPDstroke")
      .label("Annotation Stroke Points")
      .description("Collection of annotation stroke points");

  rna::FunctionBuilder func = srna.add_function("add", "rna_annotation_stroke_point_add");
  func.description("Add point(s) to the stroke");
  func.add_int("count")
      .label("Count")
      .description("Number of points to add")
      .default_value(1)
      .range(1, INT_MAX)
      .soft_range(1, 100)
      .required();
  func.add_float("pressure")
      .label("Pressure")
      .description("Pressure/radius for new points")
      .default_value(1.0f)
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 10.0f)
      .step(1);
  func.add_float("strength")
      .label("Strength")
      .description("Color strength/opacity for new points")
      .default_value(1.0f)
      .range(0.0f, 1.0f)
      .step(1);

  func = srna.add_function("remove", "rna_annotation_stroke_point_remove");
  func.description("Remove a point from the stroke").use_reports();
  func.add_int("index")
      .label("Index")
      .description("Index of point to remove")
      .range(0, INT_MAX)
      .soft_range(0, 10000)
      .required();
}

static void rna_def_annotation_stroke_point(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "AnnotationStrokePoint");
  srna.sdna("bGPDspoint")
      .label("Annotation Stroke Point")
      .description("Data point for freehand stroke curve");

  srna.add_float_array("co", 3, PROP_XYZ)
      .sdna("x")
      .label("Coordinates")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");
}

static void rna_def_annotation_stroke(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "AnnotationStroke");
  srna.sdna("bGPDstroke")
      .label("Annotation Stroke")
      .description("Freehand curve defining part of a sketch");

  /* Points */
  prop = srna.add_collection("points")
             .sdna("points", "totpoints")
             .struct_type("AnnotationStrokePoint")
             .label("Stroke Points")
             .description("Stroke data points");
  rna_def_annotation_stroke_points_api(brna, prop);

  /* Display Mode. */
  static const EnumPropertyItem stroke_display_mode_items[] = {
      {GP_STROKE_3DSPACE, "3DSPACE", 0, "3D Space", "Stroke is in 3D space"},
      {GP_STROKE_2DSPACE,
       "2DSPACE",
       0,
       "2D Space",
       "Stroke is in 2D space, locked to the camera view"},
      {GP_STROKE_2DIMAGE, "2DIMAGE", 0, "2D Image", "Stroke is in 2D image/UV space"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("display_mode")
      .sdna_bitflag("flag")
      .items(stroke_display_mode_items)
      .label("Display Mode")
      .description("Coordinate space that stroke is in")
      .update(NC_GPENCIL | ND_DATA);
}

static void rna_def_annotation_frame(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "AnnotationFrame");
  srna.sdna("bGPDframe")
      .label("Annotation Frame")
      .description("Collection of related sketches on a particular frame");

  /* Strokes */
  prop = srna.add_collection("strokes")
             .sdna("strokes")
             .struct_type("AnnotationStroke")
             .label("Strokes")
             .description("Freehand curves defining the sketch on this frame");
  rna_def_annotation_strokes_api(brna, prop);

  /* Frame Number */
  srna.add_int("frame_number")
      .sdna("framenum")
      /* XXX NOTE: this cannot occur on the same frame as another sketch. */
      .range(-MAXFRAME, MAXFRAME)
      .label("Frame Number")
      .description("The frame on which this sketch appears")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");

  srna.add_bool("select")
      .sdna("flag", GP_FRAME_SELECT)
      .label("Select")
      .description("Frame is selected for editing in the Dope Sheet")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");
}

static void rna_def_annotation_frames_api(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("AnnotationFrames");
  rna::StructBuilder srna = rna::add_struct(brna, "AnnotationFrames");
  srna.sdna("bGPDlayer").label("Annotation Frames").description("Collection of annotation frames");

  rna::FunctionBuilder func = srna.add_function("new", "rna_annotation_frame_new");
  func.description("Add a new annotation frame").use_reports();
  func.add_int("frame_number")
      .label("Frame Number")
      .description("The frame on which this sketch appears")
      .default_value(1)
      .range(MINAFRAME, MAXFRAME)
      .required();
  func.add_bool("active").label("Active");
  func.add_pointer("frame")
      .struct_type("AnnotationFrame")
      .label("")
      .description("The newly created frame")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_annotation_frame_remove");
  func.description("Remove an annotation frame").use_reports();
  func.add_pointer("frame")
      .struct_type("AnnotationFrame")
      .label("Frame")
      .description("The frame to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("copy", "rna_annotation_frame_copy");
  func.description("Copy an annotation frame");
  func.add_pointer("source")
      .struct_type("AnnotationFrame")
      .label("Source")
      .description("The source frame")
      .never_null()
      .required();
  func.add_pointer("copy")
      .struct_type("AnnotationFrame")
      .label("")
      .description("The newly copied frame")
      .never_null()
      .function_return();
}

static void rna_def_annotation_layer(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "AnnotationLayer");
  srna.sdna("bGPDlayer")
      .label("Annotation Layer")
      .description("Collection of related sketches")
      .path_func("rna_annotation_layer_path");

  /* Name */
  srna.add_string("info")
      .label("Info")
      .description("Layer name")
      .funcs(nullptr, nullptr, "rna_annotation_layer_info_set")
      .name_property()
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .update(NC_GPENCIL | ND_DATA | NA_RENAME, "rna_annotation_update");

  /* Frames */
  prop = srna.add_collection("frames")
             .sdna("frames")
             .struct_type("AnnotationFrame")
             .label("Frames")
             .description("Sketches for this layer on different frames");
  rna_def_annotation_frames_api(brna, prop);

  /* Active Frame */
  srna.add_pointer("active_frame")
      .sdna("actframe")
      .label("Active Frame")
      .description("Frame currently being displayed for this layer")
      .editable_func("rna_annotation_layer_active_frame_editable")
      .update(NC_GPENCIL | ND_DATA);

  /* Layer Opacity (Annotations). */
  srna.add_float("annotation_opacity")
      .sdna("opacity")
      .range(0.0, 1.0f)
      .animatable(false)
      .label("Opacity")
      .description("Annotation Layer Opacity")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");

  /* Stroke Drawing Color (Annotations) */
  srna.add_float_array("color", 3, PROP_COLOR_GAMMA)
      .range(0.0f, 1.0f)
      .animatable(false)
      .label("Color")
      .description("Color for all strokes in this layer")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");

  /* Line Thickness (Annotations) */
  srna.add_int("thickness", PROP_PIXEL)
      .sdna("thickness")
      .range(1, 10)
      .animatable(false)
      .label("Thickness")
      .description("Thickness of annotation strokes")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");

  /* Onion-Skinning */
  srna.add_bool("use_annotation_onion_skinning")
      .sdna("onion_flag", GP_LAYER_ONIONSKIN)
      .animatable(false)
      .label("Onion Skinning")
      .description("Display annotation onion skins before and after the current frame")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");

  srna.add_int("annotation_onion_before_range")
      .sdna("gstep")
      .range(-1, 120)
      .animatable(false)
      .label("Frames Before")
      .description("Maximum number of frames to show before current frame")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");

  srna.add_int("annotation_onion_after_range")
      .sdna("gstep_next")
      .range(-1, 120)
      .animatable(false)
      .label("Frames After")
      .description("Maximum number of frames to show after current frame")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");

  srna.add_float_array("annotation_onion_before_color", 3, PROP_COLOR_GAMMA)
      .sdna("gcolor_prev")
      .range(0.0f, 1.0f)
      .animatable(false)
      .label("Before Color")
      .description("Base color for ghosts before the active frame")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");

  srna.add_float_array("annotation_onion_after_color", 3, PROP_COLOR_GAMMA)
      .sdna("gcolor_next")
      .range(0.0f, 1.0f)
      .animatable(false)
      .label("After Color")
      .description("Base color for ghosts after the active frame")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");

  srna.add_bool("annotation_onion_use_custom_color")
      .sdna("onion_flag", GP_LAYER_ONIONSKIN_CUSTOM_COLOR)
      .animatable(false)
      .label("Custom Onion Skin Colors")
      .description("Use custom colors for onion skinning instead of the theme")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");

  srna.add_bool("annotation_hide")
      .sdna("flag", GP_LAYER_HIDE)
      .icon(ICON_HIDE_OFF, -1)
      .animatable(false)
      .label("Hide")
      .description("Set annotation Visibility")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");

  srna.add_bool("lock")
      .sdna("flag", GP_LAYER_LOCKED)
      .icon(ICON_UNLOCKED, 1)
      .label("Locked")
      .description("Protect layer from further editing and/or frame changes")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");

  srna.add_bool("lock_frame")
      .sdna("flag", GP_LAYER_FRAMELOCK)
      .icon(ICON_UNLOCKED, 1)
      .animatable(false)
      .label("Frame Locked")
      .description("Lock current frame displayed by layer")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");

  srna.add_bool("is_ruler")
      .sdna("flag", GP_LAYER_IS_RULER)
      .label("Ruler")
      .description("This is a special ruler layer")
      .editable(false);

  srna.add_bool("select")
      .sdna("flag", GP_LAYER_SELECT)
      .label("Select")
      .description("Layer is selected for editing in the Dope Sheet")
      .update(NC_GPENCIL | ND_DATA | NA_SELECTED, "rna_annotation_update");

  /* In Front */
  srna.add_bool("show_in_front")
      .sdna_negative("flag", GP_LAYER_NO_XRAY)
      .label("In Front")
      .description("Make the layer display in front of objects")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");
}

static void rna_def_annotation_layers_api(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("AnnotationLayers");
  rna::StructBuilder srna = rna::add_struct(brna, "AnnotationLayers");
  srna.sdna("bGPdata").label("Annotation Layers").description("Collection of annotation layers");

  rna::FunctionBuilder func = srna.add_function("new", "rna_annotation_layer_new");
  func.description("Add a new annotation layer");
  func.add_string("name")
      .label("Name")
      .description("Name of the layer")
      .maxlength(MAX_NAME)
      .default_value("Layer")
      .required();
  func.add_bool("set_active")
      .label("Set Active")
      .description("Set the newly created layer to the active layer")
      .default_value(true);
  func.add_pointer("layer")
      .struct_type("AnnotationLayer")
      .label("")
      .description("The newly created layer")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_annotation_layer_remove");
  func.description("Remove a annotation layer").use_reports();
  func.add_pointer("layer")
      .struct_type("AnnotationLayer")
      .label("")
      .description("The layer to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  srna.add_int("active_index", PROP_UNSIGNED)
      .funcs("rna_annotation_active_layer_index_get",
             "rna_annotation_active_layer_index_set",
             "rna_annotation_active_layer_index_range")
      .label("Active Layer Index")
      .description("Index of active annotation layer")
      .update(NC_GPENCIL | ND_DATA | NA_SELECTED);

  /* Active Layer - As an enum (for selecting active layer for annotations) */
  srna.add_enum("active_note")
      .funcs("rna_annotation_active_layer_index_get",
             "rna_annotation_active_layer_index_set",
             "rna_annotation_active_layer_itemf")
      .items(rna_enum_dummy_DEFAULT_items) /* purely dynamic, as it maps to user-data */
      .label("Active Note")
      .description("Note/Layer to add annotation strokes to")
      .update(NC_GPENCIL | ND_DATA, "rna_annotation_update");
}

static void rna_def_annotation_data(BlenderRNA *brna)
{
  PropertyRNA *prop;

  /* NOTE: This used to be the legacy Grease Pencil ID type. */
  rna::StructBuilder srna = rna::add_struct(brna, "Annotation", "ID");
  srna.sdna("bGPdata")
      .label("Annotation")
      .description("Freehand annotation sketchbook")
      .icon(ICON_OUTLINER_DATA_GREASEPENCIL);

  /* Layers */
  prop =
      srna.add_collection("layers").sdna("layers").struct_type("AnnotationLayer").label("Layers");

  rna_def_annotation_layers_api(brna, prop);

  /* Animation Data */
  rna_def_animdata_common(srna);
}

void RNA_def_annotations(BlenderRNA *brna)
{
  rna_def_annotation_data(brna);
  rna_def_annotation_layer(brna);
  rna_def_annotation_frame(brna);
  rna_def_annotation_stroke(brna);
  rna_def_annotation_stroke_point(brna);
}

}  // namespace blender

#endif
