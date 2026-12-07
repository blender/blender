/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "DNA_curves_types.h"
#include "DNA_meshdata_types.h"
#include "DNA_scene_types.h"

#include "ED_object_vgroup.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "WM_api.hh"

#include "rna_internal.hh" /* own include */

namespace blender {

const EnumPropertyItem rna_enum_tree_node_move_type_items[] = {
    {-1, "DOWN", 0, "Down", ""},
    {1, "UP", 0, "Up", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

}

#ifdef RNA_RUNTIME

#  include "BLI_listbase.hh"

#  include "BKE_attribute.hh"
#  include "BKE_context.hh"
#  include "BKE_curves.hh"
#  include "BKE_deform.hh"
#  include "BKE_geometry_compare.hh"
#  include "BKE_grease_pencil.hh"
#  include "BKE_grease_pencil_vertex_groups.hh"
#  include "BKE_report.hh"
#  include "DNA_meshdata_types.h"

#  include "DEG_depsgraph.hh"

#  include "rna_curves_utils.hh"

namespace blender {

static void rna_GreasePencilDrawing_add_curves(ID *grease_pencil_id,
                                               GreasePencilDrawing *drawing_ptr,
                                               ReportList *reports,
                                               const int *sizes,
                                               const int sizes_num)
{
  bke::greasepencil::Drawing &drawing = drawing_ptr->wrap();
  bke::CurvesGeometry &curves = drawing.strokes_for_write();
  if (!rna_CurvesGeometry_add_curves(curves, reports, sizes, sizes_num)) {
    return;
  }

  /* Default to `POLY` curves for the newly added ones. */
  drawing.strokes_for_write().curve_types_for_write().take_back(sizes_num).fill(CURVE_TYPE_POLY);
  drawing.strokes_for_write().update_curve_types();

  drawing.tag_topology_changed();

  /* Avoid updates for importers. */
  if (grease_pencil_id->us > 0) {
    DEG_id_tag_update(grease_pencil_id, ID_RECALC_GEOMETRY);
    WM_main_add_notifier(NC_GEOM | ND_DATA, grease_pencil_id);
  }
}

static void rna_GreasePencilDrawing_remove_curves(ID *grease_pencil_id,
                                                  GreasePencilDrawing *drawing_ptr,
                                                  ReportList *reports,
                                                  const int *indices_ptr,
                                                  const int indices_num)
{
  bke::greasepencil::Drawing &drawing = drawing_ptr->wrap();
  bke::CurvesGeometry &curves = drawing.strokes_for_write();
  if (!rna_CurvesGeometry_remove_curves(curves, reports, indices_ptr, indices_num)) {
    return;
  }

  drawing.tag_topology_changed();

  /* Avoid updates for importers. */
  if (grease_pencil_id->us > 0) {
    DEG_id_tag_update(grease_pencil_id, ID_RECALC_GEOMETRY);
    WM_main_add_notifier(NC_GEOM | ND_DATA, grease_pencil_id);
  }
}

static void rna_GreasePencilDrawing_resize_curves(ID *grease_pencil_id,
                                                  GreasePencilDrawing *drawing_ptr,
                                                  ReportList *reports,
                                                  const int *sizes_ptr,
                                                  const int sizes_num,
                                                  const int *indices_ptr,
                                                  const int indices_num)
{
  bke::greasepencil::Drawing &drawing = drawing_ptr->wrap();
  bke::CurvesGeometry &curves = drawing.strokes_for_write();
  if (!rna_CurvesGeometry_resize_curves(
          curves, reports, sizes_ptr, sizes_num, indices_ptr, indices_num))
  {
    return;
  }

  drawing.tag_topology_changed();

  /* Avoid updates for importers. */
  if (grease_pencil_id->us > 0) {
    DEG_id_tag_update(grease_pencil_id, ID_RECALC_GEOMETRY);
    WM_main_add_notifier(NC_GEOM | ND_DATA, grease_pencil_id);
  }
}

static void rna_GreasePencilDrawing_reorder_curves(ID *grease_pencil_id,
                                                   GreasePencilDrawing *drawing_ptr,
                                                   ReportList *reports,
                                                   const int *reorder_indices_ptr,
                                                   const int reorder_indices_num)
{
  bke::greasepencil::Drawing &drawing = drawing_ptr->wrap();
  bke::CurvesGeometry &curves = drawing.strokes_for_write();
  if (!rna_CurvesGeometry_reorder_curves(
          curves, reports, reorder_indices_ptr, reorder_indices_num))
  {
    return;
  }

  drawing.tag_topology_changed();

  /* Avoid updates for importers. */
  if (grease_pencil_id->us > 0) {
    DEG_id_tag_update(grease_pencil_id, ID_RECALC_GEOMETRY);
    WM_main_add_notifier(NC_GEOM | ND_DATA, grease_pencil_id);
  }
}

static void rna_GreasePencilDrawing_set_types(ID *grease_pencil_id,
                                              GreasePencilDrawing *drawing_ptr,
                                              ReportList *reports,
                                              const int type,
                                              const int *indices_ptr,
                                              const int indices_num)
{
  bke::greasepencil::Drawing &drawing = drawing_ptr->wrap();
  bke::CurvesGeometry &curves = drawing.strokes_for_write();
  if (!rna_CurvesGeometry_set_types(curves, reports, type, indices_ptr, indices_num)) {
    return;
  }
  /* Avoid updates for importers. */
  if (grease_pencil_id->us > 0) {
    DEG_id_tag_update(grease_pencil_id, ID_RECALC_GEOMETRY);
    WM_main_add_notifier(NC_GEOM | ND_DATA, grease_pencil_id);
  }
}

static void rna_GreasePencilDrawing_tag_positions_changed(GreasePencilDrawing *drawing_ptr)
{
  drawing_ptr->wrap().tag_positions_changed();
}

static void rna_GreasePencilDrawing_vertex_group_assign(ID *id,
                                                        GreasePencilDrawing *drawing_ptr,
                                                        ReportList *reports,
                                                        const char *vgroup_name,
                                                        const int *indices_ptr,
                                                        int indices_num,
                                                        float weight)
{
  GreasePencil &grease_pencil = *reinterpret_cast<GreasePencil *>(id);
  const int vgroup_index = BKE_defgroup_name_index(&grease_pencil.vertex_group_names, vgroup_name);
  if (vgroup_index == -1) {
    return;
  }

  const bDeformGroup *dg = static_cast<const bDeformGroup *>(
      BLI_findlink(&grease_pencil.vertex_group_names, vgroup_index));
  if (dg->flag & DG_LOCK_WEIGHT) {
    BKE_report(reports, RPT_ERROR, "Vertex Group is locked");
    return;
  }

  bke::CurvesGeometry &curves = drawing_ptr->wrap().strokes_for_write();
  const int def_nr = bke::greasepencil::ensure_vertex_group(vgroup_name,
                                                            curves.vertex_group_names);
  const MutableSpan<MDeformVert> dverts = curves.deform_verts_for_write();
  const int dverts_size = dverts.size();
  const Span<int> indices(indices_ptr, indices_num);

  for (const int i : indices) {
    if (i < dverts_size) {
      if (MDeformWeight *dw = BKE_defvert_ensure_index(&dverts[i], def_nr)) {
        dw->weight = weight;
      }
    }
  }
  DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, &grease_pencil);
}

static void rna_GreasePencilDrawing_vertex_group_remove(ID *id,
                                                        GreasePencilDrawing *drawing_ptr,
                                                        ReportList *reports,
                                                        const char *vgroup_name,
                                                        const int *indices_ptr,
                                                        int indices_num)
{
  GreasePencil &grease_pencil = *reinterpret_cast<GreasePencil *>(id);
  const int vgroup_index = BKE_defgroup_name_index(&grease_pencil.vertex_group_names, vgroup_name);
  if (vgroup_index == -1) {
    return;
  }

  const bDeformGroup *dg = static_cast<const bDeformGroup *>(
      BLI_findlink(&grease_pencil.vertex_group_names, vgroup_index));
  if (dg->flag & DG_LOCK_WEIGHT) {
    BKE_report(reports, RPT_ERROR, "Vertex Group is locked");
    return;
  }

  bke::CurvesGeometry &curves = drawing_ptr->wrap().strokes_for_write();
  const int def_nr = BKE_defgroup_name_index(&curves.vertex_group_names, vgroup_name);
  if (def_nr == -1) {
    return;
  }

  const MutableSpan<MDeformVert> dverts = curves.deform_verts_for_write();
  const int dverts_size = dverts.size();
  const Span<int> indices(indices_ptr, indices_num);
  for (const int i : indices) {
    if (i < dverts_size) {
      MDeformVert *dv = &dverts[i];
      if (MDeformWeight *dw = BKE_defvert_find_index(dv, def_nr)) {
        BKE_defvert_remove_group(dv, dw);
      }
    }
  }

  DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, &grease_pencil);
}

static void rna_GreasePencilDrawing_set_vertex_weights(ID *grease_pencil_id,
                                                       GreasePencilDrawing *drawing_ptr,
                                                       ReportList *reports,
                                                       const char *vertex_group_name,
                                                       const int *indices_ptr,
                                                       const int indices_num,
                                                       const float *weights_ptr,
                                                       const int weights_num,
                                                       const int assignmode)
{
  const Span<int> indices(indices_ptr, indices_num);
  const Span<float> weights(weights_ptr, weights_num);
  if (indices.size() != weights.size()) {
    BKE_report(reports, RPT_ERROR, "Indices and weights must have the same lengths");
    return;
  }
  if (!std::is_sorted(indices.begin(), indices.end())) {
    BKE_report(reports, RPT_ERROR, "Indices must be sorted in ascending order");
    return;
  }
  if (std::adjacent_find(indices.begin(), indices.end(), std::greater_equal<>()) != indices.end())
  {
    BKE_report(reports, RPT_ERROR, "Indices cannot have duplicates");
    return;
  }

  const GreasePencil &grease_pencil = *reinterpret_cast<GreasePencil *>(grease_pencil_id);
  const int vgroup_index = BKE_defgroup_name_index(&grease_pencil.vertex_group_names,
                                                   vertex_group_name);
  if (vgroup_index == -1) {
    BKE_reportf(reports, RPT_ERROR, "Vertex Group \"%s\" does not exist", vertex_group_name);
    return;
  }

  const bDeformGroup *dg = static_cast<const bDeformGroup *>(
      BLI_findlink(&grease_pencil.vertex_group_names, vgroup_index));
  if (dg->flag & DG_LOCK_WEIGHT) {
    BKE_reportf(reports, RPT_ERROR, "Vertex Group \"%s\" is locked", vertex_group_name);
    return;
  }

  bke::CurvesGeometry &curves = drawing_ptr->wrap().strokes_for_write();
  const int def_nr = bke::greasepencil::ensure_vertex_group(vertex_group_name,
                                                            curves.vertex_group_names);
  const MutableSpan<MDeformVert> dverts = curves.deform_verts_for_write();
  if (std::any_of(indices.begin(),
                  indices.end(),
                  [&](const int index) { return !dverts.index_range().contains(index); }))
  {
    BKE_reportf(reports, RPT_ERROR, "Indices must be in range");
    return;
  }

  threading::parallel_for(indices.index_range(), 2048, [&](const IndexRange range) {
    for (const int i : range) {
      const int dvert_index = indices[i];
      const float weight = weights[i];
      MDeformVert *dv = &dverts[dvert_index];
      /* Lets first check to see if this vert is already in the weight group and update it. */
      if (MDeformWeight *dw = BKE_defvert_find_index(dv, def_nr)) {
        switch (assignmode) {
          case WEIGHT_REPLACE:
            dw->weight = weight;
            break;
          case WEIGHT_ADD:
            dw->weight += weight;
            break;
          case WEIGHT_SUBTRACT:
            dw->weight -= weight;
            break;
        }
        dw->weight = std::clamp(dw->weight, 0.0f, 1.0f);
      }
      else {
        /* If the vert wasn't in the deform group then we must take a different form of action. */
        switch (assignmode) {
          case WEIGHT_SUBTRACT:
            /* If we are subtracting then we don't need to do anything. */
            return;

          case WEIGHT_REPLACE:
          case WEIGHT_ADD:
            /* If we are doing an additive assignment, then we need to create the deform weight. */
            /* We checked if the vertex was added before so no need to test again, simply add. */
            BKE_defvert_add_index_notest(dv, def_nr, std::clamp(weight, 0.0f, 1.0f));
            break;
        }
      }
    }
  });

  WM_main_add_notifier(NC_GEOM | ND_VERTEX_GROUP, nullptr);
  DEG_id_tag_update(grease_pencil_id, ID_RECALC_GEOMETRY);
}

static GreasePencilFrame *rna_Frames_frame_new(ID *id,
                                               GreasePencilLayer *layer_in,
                                               ReportList *reports,
                                               int frame_number)
{
  using namespace bke::greasepencil;
  GreasePencil &grease_pencil = *reinterpret_cast<GreasePencil *>(id);
  Layer &layer = layer_in->wrap();

  if (layer.frames().contains(frame_number)) {
    BKE_reportf(reports, RPT_ERROR, "Frame already exists on frame number %d", frame_number);
    return nullptr;
  }

  grease_pencil.insert_frame(layer, frame_number, 0, BEZT_KEYTYPE_KEYFRAME);
  DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, &grease_pencil);

  return layer.frame_at(frame_number);
}

static void rna_Frames_frame_remove(ID *id,
                                    GreasePencilLayer *layer_in,
                                    ReportList *reports,
                                    int frame_number)
{
  using namespace bke::greasepencil;
  GreasePencil &grease_pencil = *reinterpret_cast<GreasePencil *>(id);
  Layer &layer = layer_in->wrap();

  if (!layer.frames().contains(frame_number)) {
    BKE_reportf(reports, RPT_ERROR, "Frame does not exist on frame number %d", frame_number);
    return;
  }

  if (grease_pencil.remove_frames(layer, {frame_number})) {
    DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
    WM_main_add_notifier(NC_GPENCIL | NA_EDITED, &grease_pencil);
  }

  /* TODO: Use #PointerRNA::invalidate() to invalidate python objects pointing to the frame_number?
   */
}

static GreasePencilFrame *rna_Frames_frame_copy(ID *id,
                                                GreasePencilLayer *layer_in,
                                                ReportList *reports,
                                                int from_frame_number,
                                                int to_frame_number,
                                                bool instance_drawing)
{
  using namespace bke::greasepencil;
  GreasePencil &grease_pencil = *reinterpret_cast<GreasePencil *>(id);
  Layer &layer = layer_in->wrap();

  if (!layer.frames().contains(from_frame_number)) {
    BKE_reportf(reports, RPT_ERROR, "Frame does not exist on frame number %d", from_frame_number);
    return nullptr;
  }
  if (layer.frames().contains(to_frame_number)) {
    BKE_reportf(reports, RPT_ERROR, "Frame already exists on frame number %d", to_frame_number);
    return nullptr;
  }

  grease_pencil.insert_duplicate_frame(
      layer, from_frame_number, to_frame_number, instance_drawing);
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, &grease_pencil);

  return layer.frame_at(to_frame_number);
}

static GreasePencilFrame *rna_Frames_frame_move(ID *id,
                                                GreasePencilLayer *layer_in,
                                                ReportList *reports,
                                                int from_frame_number,
                                                int to_frame_number)
{
  using namespace bke::greasepencil;
  GreasePencil &grease_pencil = *reinterpret_cast<GreasePencil *>(id);
  Layer &layer = layer_in->wrap();

  if (!layer.frames().contains(from_frame_number)) {
    BKE_reportf(reports, RPT_ERROR, "Frame does not exist on frame number %d", from_frame_number);
    return nullptr;
  }
  if (layer.frames().contains(to_frame_number)) {
    BKE_reportf(reports, RPT_ERROR, "Frame already exists on frame number %d", to_frame_number);
    return nullptr;
  }

  grease_pencil.insert_duplicate_frame(layer, from_frame_number, to_frame_number, true);
  grease_pencil.remove_frames(layer, {from_frame_number});
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, &grease_pencil);

  /* TODO: Use #PointerRNA::invalidate() to invalidate python objects pointing to the
   * from_frame_number? */

  return layer.frame_at(to_frame_number);
}

static GreasePencilFrame *rna_GreasePencilLayer_get_frame_at(GreasePencilLayer *layer,
                                                             int frame_number)
{
  using namespace bke::greasepencil;
  return static_cast<Layer *>(layer)->frame_at(frame_number);
}

static GreasePencilFrame *rna_GreasePencilLayer_current_frame(GreasePencilLayer *layer,
                                                              bContext *C)
{
  using namespace bke::greasepencil;
  Scene *scene = CTX_data_scene(C);
  return static_cast<Layer *>(layer)->frame_at(scene->r.cfra);
}

static GreasePencilLayer *rna_GreasePencil_layer_new(GreasePencil *grease_pencil,
                                                     const char *name,
                                                     const bool set_active,
                                                     PointerRNA *layer_group_ptr)
{
  using namespace bke::greasepencil;
  LayerGroup *layer_group = nullptr;
  if (layer_group_ptr && *layer_group_ptr) {
    layer_group = static_cast<LayerGroup *>(layer_group_ptr->data);
  }
  Layer *layer;
  if (layer_group) {
    layer = &grease_pencil->add_layer(*layer_group, name);
  }
  else {
    layer = &grease_pencil->add_layer(name);
  }
  if (set_active) {
    grease_pencil->set_active_layer(layer);
  }

  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, grease_pencil);

  return layer;
}

static void rna_GreasePencil_layer_remove(GreasePencil *grease_pencil, PointerRNA *layer_ptr)
{
  bke::greasepencil::Layer &layer = *static_cast<bke::greasepencil::Layer *>(layer_ptr->data);
  grease_pencil->remove_layer(layer);

  layer_ptr->invalidate();
  DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | ND_DATA | NA_SELECTED, grease_pencil);
}

static void rna_GreasePencil_layer_move(GreasePencil *grease_pencil,
                                        PointerRNA *layer_ptr,
                                        const int direction)
{
  if (direction == 0) {
    return;
  }

  bke::greasepencil::TreeNode &layer_node =
      static_cast<bke::greasepencil::Layer *>(layer_ptr->data)->as_node();
  switch (direction) {
    case -1:
      grease_pencil->move_node_down(layer_node, 1);
      break;
    case 1:
      grease_pencil->move_node_up(layer_node, 1);
      break;
  }

  DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, grease_pencil);
}

static void rna_GreasePencil_layer_move_top(GreasePencil *grease_pencil, PointerRNA *layer_ptr)
{
  bke::greasepencil::TreeNode &layer_node =
      static_cast<bke::greasepencil::Layer *>(layer_ptr->data)->as_node();
  grease_pencil->move_node_top(layer_node);

  DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, grease_pencil);
}

static void rna_GreasePencil_layer_move_bottom(GreasePencil *grease_pencil, PointerRNA *layer_ptr)
{
  bke::greasepencil::TreeNode &layer_node =
      static_cast<bke::greasepencil::Layer *>(layer_ptr->data)->as_node();
  grease_pencil->move_node_bottom(layer_node);

  DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, grease_pencil);
}

static void rna_GreasePencil_layer_move_to_layer_group(GreasePencil *grease_pencil,
                                                       PointerRNA *layer_ptr,
                                                       PointerRNA *layer_group_ptr)
{
  using namespace bke::greasepencil;
  TreeNode &layer_node = static_cast<Layer *>(layer_ptr->data)->as_node();
  LayerGroup *layer_group;
  if (layer_group_ptr && *layer_group_ptr) {
    layer_group = static_cast<LayerGroup *>(layer_group_ptr->data);
  }
  else {
    layer_group = &grease_pencil->root_group();
  }
  if (layer_group == nullptr) {
    return;
  }
  grease_pencil->move_node_into(layer_node, *layer_group);

  DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, grease_pencil);
}

static PointerRNA rna_GreasePencil_layer_group_new(GreasePencil *grease_pencil,
                                                   const char *name,
                                                   PointerRNA *parent_group_ptr)
{
  using namespace bke::greasepencil;
  LayerGroup *parent_group;
  if (parent_group_ptr && *parent_group_ptr) {
    parent_group = static_cast<LayerGroup *>(parent_group_ptr->data);
  }
  else {
    parent_group = &grease_pencil->root_group();
  }
  LayerGroup *new_layer_group = &grease_pencil->add_layer_group(*parent_group, name);

  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, grease_pencil);

  PointerRNA ptr = RNA_pointer_create_discrete(
      &grease_pencil->id, RNA_GreasePencilLayerGroup, new_layer_group);
  return ptr;
}

static void rna_GreasePencil_layer_group_remove(GreasePencil *grease_pencil,
                                                PointerRNA *layer_group_ptr,
                                                bool keep_children)
{
  using namespace bke::greasepencil;
  LayerGroup &layer_group = *static_cast<LayerGroup *>(layer_group_ptr->data);
  grease_pencil->remove_group(layer_group, keep_children);

  layer_group_ptr->invalidate();
  DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | ND_DATA | NA_SELECTED, grease_pencil);
}

static void rna_GreasePencil_layer_group_move(GreasePencil *grease_pencil,
                                              PointerRNA *layer_group_ptr,
                                              int direction)
{
  if (direction == 0) {
    return;
  }

  bke::greasepencil::TreeNode &layer_group_node =
      static_cast<bke::greasepencil::LayerGroup *>(layer_group_ptr->data)->as_node();
  switch (direction) {
    case -1:
      grease_pencil->move_node_down(layer_group_node, 1);
      break;
    case 1:
      grease_pencil->move_node_up(layer_group_node, 1);
      break;
  }

  DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, grease_pencil);
}

static void rna_GreasePencil_layer_group_move_top(GreasePencil *grease_pencil,
                                                  PointerRNA *layer_group_ptr)
{
  bke::greasepencil::TreeNode &layer_group_node =
      static_cast<bke::greasepencil::LayerGroup *>(layer_group_ptr->data)->as_node();
  grease_pencil->move_node_top(layer_group_node);

  DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, grease_pencil);
}

static void rna_GreasePencil_layer_group_move_bottom(GreasePencil *grease_pencil,
                                                     PointerRNA *layer_group_ptr)
{
  bke::greasepencil::TreeNode &layer_group_node =
      static_cast<bke::greasepencil::LayerGroup *>(layer_group_ptr->data)->as_node();
  grease_pencil->move_node_bottom(layer_group_node);

  DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, grease_pencil);
}

static void rna_GreasePencil_layer_group_move_to_layer_group(GreasePencil *grease_pencil,
                                                             PointerRNA *layer_group_ptr,
                                                             PointerRNA *parent_group_ptr)
{
  using namespace bke::greasepencil;
  TreeNode &layer_group_node = static_cast<LayerGroup *>(layer_group_ptr->data)->as_node();
  LayerGroup *parent_group;
  if (parent_group_ptr && *parent_group_ptr) {
    parent_group = static_cast<LayerGroup *>(parent_group_ptr->data);
  }
  else {
    parent_group = &grease_pencil->root_group();
  }
  grease_pencil->move_node_into(layer_group_node, *parent_group);

  DEG_id_tag_update(&grease_pencil->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, grease_pencil);
}

static GreasePencilLayerMask *rna_grease_pencil_layer_mask_add(GreasePencilLayer *layer,
                                                               ReportList *reports,
                                                               GreasePencilLayer *mask_layer)
{
  if (layer == nullptr) {
    BKE_report(reports, RPT_ERROR, "Layer doesn't exist");
    return nullptr;
  }

  if (mask_layer == nullptr) {
    BKE_report(reports, RPT_ERROR, "Mask layer doesn't exist");
    return nullptr;
  }

  /* Get the mask layer's name */
  const std::string mask_layer_name = mask_layer->wrap().name();

  /* Check if this layer is already in the masks list */
  for (GreasePencilLayerMask &existing_mask : layer->masks) {
    if (existing_mask.layer_name && STREQ(existing_mask.layer_name, mask_layer_name.c_str())) {
      BKE_reportf(reports, RPT_WARNING, "Layer '%s' is already masked", mask_layer_name.c_str());
      return &existing_mask;
    }
  }

  GreasePencilLayerMask *new_mask = MEM_new<bke::greasepencil::LayerMask>(__func__,
                                                                          mask_layer_name);

  /* Add the mask to this layer's mask list */
  BLI_addtail(&layer->masks, new_mask);

  WM_main_add_notifier(NC_GPENCIL | ND_DATA | NA_SELECTED, nullptr);

  return new_mask;
}

static void rna_grease_pencil_layer_mask_remove(GreasePencilLayer *layer,
                                                ReportList *reports,
                                                PointerRNA *mask_ptr)
{
  if (layer == nullptr) {
    BKE_report(reports, RPT_ERROR, "Layer doesn't exist");
    return;
  }

  GreasePencilLayerMask *mask = static_cast<GreasePencilLayerMask *>(mask_ptr->data);
  if (mask == nullptr) {
    BKE_report(reports, RPT_ERROR, "Mask pointer doesn't exist");
    return;
  }

  /* Verify the mask belongs to this layer. */
  if (BLI_findindex(&layer->masks, mask) == -1) {
    BKE_reportf(reports, RPT_ERROR, "Mask not found in layer");
    return;
  }

  BLI_remlink(&layer->masks, mask);

  MEM_delete(&mask->wrap());

  /* Clear the RNA pointer. */
  mask_ptr->invalidate();

  WM_main_add_notifier(NC_GPENCIL | ND_DATA | NA_SELECTED, nullptr);
}

static const char *rna_GreasePencil_unit_test_compare(GreasePencil *grease_pencil_1,
                                                      GreasePencil *grease_pencil_2,
                                                      float threshold)
{
  using namespace bke::compare_geometry;
  const std::optional<GeoMismatch> mismatch = compare_grease_pencil(
      *grease_pencil_1, *grease_pencil_2, threshold);

  if (!mismatch) {
    return "Same";
  }

  return mismatch_to_string(mismatch.value());
}

}  // namespace blender

#else

namespace blender {

void RNA_api_grease_pencil(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("unit_test_compare",
                                                "rna_GreasePencil_unit_test_compare");
  func.add_pointer("grease_pencil")
      .struct_type("GreasePencil")
      .label("")
      .description("Grease Pencil to compare to");
  func.add_float("threshold", PROP_FACTOR)
      .label("Threshold")
      .description("Comparison tolerance threshold")
      .default_value(FLT_EPSILON * 60)
      .range(0.0f, FLT_MAX)
      .step(1);
  func.add_string("result")
      .label("Return value")
      .description("String description of result of comparison")
      .maxlength(64)
      .default_value("nothing")
      .function_return();
}

void RNA_api_grease_pencil_layer_masks(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("add", "rna_grease_pencil_layer_mask_add");
  func.description("Add an existing layer as a mask to this layer").use_reports();
  func.add_pointer("layer")
      .struct_type("GreasePencilLayer")
      .label("")
      .description("Layer to add as a mask")
      .never_null()
      .required();
  func.add_pointer("mask")
      .struct_type("GreasePencilLayerMask")
      .label("")
      .description("The mask entry referencing the layer")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_grease_pencil_layer_mask_remove");
  func.description("Remove a mask from the layer").use_reports();
  func.add_pointer("mask")
      .struct_type("GreasePencilLayerMask")
      .label("")
      .description("Mask to remove")
      .never_null()
      .required()
      .rna_pointer();
}

void RNA_api_grease_pencil_drawing(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("add_strokes",
                                                "rna_GreasePencilDrawing_add_curves");
  func.description("Add new strokes with provided sizes at the end").use_self_id().use_reports();
  func.add_int_array("sizes", 1)
      .dynamic()
      .label("Sizes")
      .description("The number of points in each stroke")
      .range(1, INT_MAX)
      .soft_range(1, 10000)
      .required();

  func = srna.add_function("remove_strokes", "rna_GreasePencilDrawing_remove_curves");
  func.description(
          "Remove all strokes. If indices are provided, remove only the "
          "strokes with the given indices.")
      .use_self_id()
      .use_reports();
  func.add_int_array("indices", 1)
      .dynamic()
      .label("Indices")
      .description("The indices of the strokes to remove")
      .range(0, INT_MAX)
      .soft_range(0, 10000);

  func = srna.add_function("resize_strokes", "rna_GreasePencilDrawing_resize_curves");
  func.description(
          "Resize all existing strokes. If indices are provided, resize only the strokes with the "
          "given indices. If the new size for a stroke is smaller, the stroke is trimmed. If "
          "the new size for a stroke is larger, the new end values are default initialized.")
      .use_self_id()
      .use_reports();
  func.add_int_array("sizes", 1)
      .dynamic()
      .label("Sizes")
      .description("The number of points in each stroke")
      .range(1, INT_MAX)
      .soft_range(1, 10000)
      .required();
  func.add_int_array("indices", 1)
      .dynamic()
      .label("Indices")
      .description("The indices of the stroke to resize")
      .range(0, INT_MAX)
      .soft_range(0, 10000);

  func = srna.add_function("reorder_strokes", "rna_GreasePencilDrawing_reorder_curves");
  func.description("Reorder the strokes by the new indices.").use_self_id().use_reports();
  func.add_int_array("new_indices", 1)
      .dynamic()
      .label("New indices")
      .description("The new index for each of the strokes")
      .range(0, INT_MAX)
      .soft_range(0, 10000)
      .required();

  func = srna.add_function("set_types", "rna_GreasePencilDrawing_set_types");
  func.description(
          "Set the curve type. If indices are provided, set only the "
          "types with the given curve indices.")
      .use_self_id()
      .use_reports();
  func.add_enum("type")
      .label("Type")
      .items(rna_enum_curves_type_items)
      .default_value(CURVE_TYPE_CATMULL_ROM);
  func.add_int_array("indices", 1)
      .dynamic()
      .label("Indices")
      .description("The indices of the curves to resize")
      .range(0, INT_MAX);

  func = srna.add_function("tag_positions_changed",
                           "rna_GreasePencilDrawing_tag_positions_changed");
  func.description("Indicate that the positions of points in the drawing have changed");

  func = srna.add_function("vertex_group_assign", "rna_GreasePencilDrawing_vertex_group_assign");
  func.description("Assign points to vertex group").use_self_id().use_reports();
  func.add_string("vgroup_name")
      .label("Vertex Group Name")
      .description("Name of the vertex group")
      .maxlength(MAX_NAME)
      .default_value("Group")
      .required();
  func.add_int_array("indices_ptr", 1)
      .dynamic()
      .label("Indices")
      .description("The point indices to assign the weight to")
      .soft_range(0, 0)
      .required();
  func.add_float("weight")
      .label("")
      .description("Vertex weight")
      .range(0.0f, 1.0f)
      .step(1)
      .required();

  func = srna.add_function("vertex_group_remove", "rna_GreasePencilDrawing_vertex_group_remove");
  func.description("Remove points from vertex group").use_self_id().use_reports();
  func.add_string("vgroup_name")
      .label("Vertex Group Name")
      .description("Name of the vertex group")
      .maxlength(MAX_NAME)
      .default_value("Group")
      .required();
  func.add_int_array("indices_ptr", 1)
      .dynamic()
      .label("Indices")
      .description("The point indices to remove from the vertex group")
      .soft_range(0, 0)
      .required();

  static const EnumPropertyItem assign_mode_items[] = {
      {WEIGHT_REPLACE, "REPLACE", 0, "Replace", "Replace"},
      {WEIGHT_ADD, "ADD", 0, "Add", "Add"},
      {WEIGHT_SUBTRACT, "SUBTRACT", 0, "Subtract", "Subtract"},
      {0, nullptr, 0, nullptr, nullptr},
  };
  func = srna.add_function("set_vertex_weights", "rna_GreasePencilDrawing_set_vertex_weights");
  func.description("Set the weights of vertices in a grease pencil drawing")
      .use_self_id()
      .use_reports();
  func.add_string("vertex_group_name")
      .label("Vertex Group Name")
      .description("Name of the vertex group")
      .maxlength(MAX_NAME)
      .default_value("Group")
      .required();
  func.add_int_array("indices", 1)
      .dynamic()
      .label("Indices")
      .description("The point indices in the vertex group to modify")
      .soft_range(0, 0)
      .required();
  func.add_float_array("weights", 1)
      .dynamic()
      .label("Weights")
      .description("The weight for each corresponding index in the indices array")
      .range(0.0f, 1.0f)
      .soft_range(0, 0)
      .step(1)
      .required();
  func.add_enum("assign_mode").label("").items(assign_mode_items);
}

void RNA_api_grease_pencil_frames(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("new", "rna_Frames_frame_new");
  func.description("Add a new Grease Pencil frame").use_reports().use_self_id();
  func.add_int("frame_number")
      .label("Frame Number")
      .description("The frame on which the drawing appears")
      .default_value(1)
      .range(MINAFRAME, MAXFRAME)
      .required();
  func.add_pointer("frame")
      .struct_type("GreasePencilFrame")
      .label("")
      .description("The newly created frame")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Frames_frame_remove");
  func.description("Remove a Grease Pencil frame").use_reports().use_self_id();
  func.add_int("frame_number")
      .label("Frame Number")
      .description("The frame number of the frame to remove")
      .default_value(1)
      .range(MINAFRAME, MAXFRAME)
      .required();

  func = srna.add_function("copy", "rna_Frames_frame_copy");
  func.description("Copy a Grease Pencil frame").use_reports().use_self_id();
  func.add_int("from_frame_number")
      .label("Source Frame Number")
      .description("The frame number of the source frame")
      .default_value(1)
      .range(MINAFRAME, MAXFRAME)
      .required();
  func.add_int("to_frame_number")
      .label("Frame Number of Copy")
      .description("The frame number to copy the frame to")
      .default_value(2)
      .range(MINAFRAME, MAXFRAME)
      .required();
  func.add_bool("instance_drawing")
      .label("Instance Drawing")
      .description("Let the copied frame use the same drawing as the source");
  func.add_pointer("copy")
      .struct_type("GreasePencilFrame")
      .label("")
      .description("The newly copied frame")
      .function_return();

  func = srna.add_function("move", "rna_Frames_frame_move");
  func.description("Move a Grease Pencil frame").use_reports().use_self_id();
  func.add_int("from_frame_number")
      .label("Source Frame Number")
      .description("The frame number of the source frame")
      .default_value(1)
      .range(MINAFRAME, MAXFRAME)
      .required();
  func.add_int("to_frame_number")
      .label("Target Frame Number")
      .description("The frame number to move the frame to")
      .default_value(2)
      .range(MINAFRAME, MAXFRAME)
      .required();
  func.add_pointer("moved")
      .struct_type("GreasePencilFrame")
      .label("")
      .description("The moved frame")
      .function_return();
}

void RNA_api_grease_pencil_layer(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("get_frame_at",
                                                "rna_GreasePencilLayer_get_frame_at");
  func.description("Get the frame at given frame number");
  func.add_int("frame_number")
      .label("Frame Number")
      .default_value(1)
      .range(MINAFRAME, MAXFRAME)
      .required();
  func.add_pointer("frame").struct_type("GreasePencilFrame").label("Frame").function_return();

  func = srna.add_function("current_frame", "rna_GreasePencilLayer_current_frame");
  func.description("The Grease Pencil frame at the current scene time on this layer")
      .use_context();
  func.add_pointer("frame").struct_type("GreasePencilFrame").label("").function_return();
}

void RNA_api_grease_pencil_layers(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("new", "rna_GreasePencil_layer_new");
  func.description("Add a new Grease Pencil layer");
  func.add_string("name")
      .label("Name")
      .description("Name of the layer")
      .maxlength(MAX_NAME)
      .default_value("GreasePencilLayer")
      .required();
  func.add_bool("set_active")
      .label("Set Active")
      .description("Set the newly created layer as the active layer")
      .default_value(true);
  func.add_pointer("layer_group")
      .struct_type("GreasePencilLayerGroup")
      .label("")
      .description(
          "The layer group the new layer will be created in (use None for the main stack)")
      .rna_pointer();
  func.add_pointer("layer")
      .struct_type("GreasePencilLayer")
      .label("")
      .description("The newly created layer")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_GreasePencil_layer_remove");
  func.description("Remove a Grease Pencil layer");
  func.add_pointer("layer")
      .struct_type("GreasePencilLayer")
      .label("")
      .description("The layer to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("move", "rna_GreasePencil_layer_move");
  func.description("Move a Grease Pencil layer in the layer group or main stack");
  func.add_pointer("layer")
      .struct_type("GreasePencilLayer")
      .label("")
      .description("The layer to move")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_enum("type")
      .label("")
      .description("Direction of movement")
      .items(rna_enum_tree_node_move_type_items)
      .default_value(1)
      .required();

  func = srna.add_function("move_top", "rna_GreasePencil_layer_move_top");
  func.description("Move a Grease Pencil layer to the top of the layer group or main stack");
  func.add_pointer("layer")
      .struct_type("GreasePencilLayer")
      .label("")
      .description("The layer to move")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("move_bottom", "rna_GreasePencil_layer_move_bottom");
  func.description("Move a Grease Pencil layer to the bottom of the layer group or main stack");
  func.add_pointer("layer")
      .struct_type("GreasePencilLayer")
      .label("")
      .description("The layer to move")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("move_to_layer_group", "rna_GreasePencil_layer_move_to_layer_group");
  func.description("Move a Grease Pencil layer into a layer group");
  func.add_pointer("layer")
      .struct_type("GreasePencilLayer")
      .label("")
      .description("The layer to move")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_pointer("layer_group")
      .struct_type("GreasePencilLayerGroup")
      .label("")
      .description("The layer group the layer will be moved into (use None for the main stack)")
      .required()
      .rna_pointer_ref();
}

void RNA_api_grease_pencil_layer_groups(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("new", "rna_GreasePencil_layer_group_new");
  func.description("Add a new Grease Pencil layer group");
  func.add_string("name")
      .label("Name")
      .description("Name of the layer group")
      .maxlength(MAX_NAME)
      .default_value("GreasePencilLayerGroup")
      .required();
  func.add_pointer("parent_group")
      .struct_type("GreasePencilLayerGroup")
      .label("")
      .description(
          "The parent layer group the new group will be created in (use None "
          "for the main stack)")
      .rna_pointer();
  func.add_pointer("layer_group")
      .struct_type("GreasePencilLayerGroup")
      .label("")
      .description("The newly created layer group")
      .never_null()
      .rna_pointer()
      .function_return();

  func = srna.add_function("remove", "rna_GreasePencil_layer_group_remove");
  func.description("Remove a new Grease Pencil layer group");
  func.add_pointer("layer_group")
      .struct_type("GreasePencilLayerGroup")
      .label("")
      .description("The layer group to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("keep_children")
      .label("")
      .description("Keep the children nodes of the group and only delete the group itself");

  func = srna.add_function("move", "rna_GreasePencil_layer_group_move");
  func.description("Move a layer group in the parent layer group or main stack");
  func.add_pointer("layer_group")
      .struct_type("GreasePencilLayerGroup")
      .label("")
      .description("The layer group to move")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_enum("type")
      .label("")
      .description("Direction of movement")
      .items(rna_enum_tree_node_move_type_items)
      .default_value(1)
      .required();

  func = srna.add_function("move_top", "rna_GreasePencil_layer_group_move_top");
  func.description("Move a layer group to the top of the parent layer group or main stack");
  func.add_pointer("layer_group")
      .struct_type("GreasePencilLayerGroup")
      .label("")
      .description("The layer group to move")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("move_bottom", "rna_GreasePencil_layer_group_move_bottom");
  func.description("Move a layer group to the bottom of the parent layer group or main stack");
  func.add_pointer("layer_group")
      .struct_type("GreasePencilLayerGroup")
      .label("")
      .description("The layer group to move")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("move_to_layer_group",
                           "rna_GreasePencil_layer_group_move_to_layer_group");
  func.description("Move a layer group into a parent layer group");
  func.add_pointer("layer_group")
      .struct_type("GreasePencilLayerGroup")
      .label("")
      .description("The layer group to move")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_pointer("parent_group")
      .struct_type("GreasePencilLayerGroup")
      .label("")
      .description(
          "The parent layer group the layer group will be moved into (use "
          "None for the main stack)")
      .required()
      .rna_pointer_ref();
}

}  // namespace blender

#endif
