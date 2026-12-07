/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edgreasepencil
 */

#include "BKE_attribute.hh"
#include "BKE_context.hh"
#include "BKE_curves.hh"
#include "BKE_curves_utils.hh"
#include "BKE_grease_pencil.hh"
#include "BKE_grease_pencil_fills.hh"
#include "BKE_layer.hh"
#include "BKE_object.hh"

#include "BLI_enumerable_thread_specific.hh"
#include "BLI_generic_array.hh"
#include "BLI_implicit_sharing.hh"
#include "BLI_index_mask.hh"
#include "BLI_offset_indices.hh"
#include "BLI_task.hh"

#include "DNA_object_types.h"

#include "DEG_depsgraph.hh"
#include "DEG_depsgraph_query.hh"

#include "ED_curves.hh"
#include "ED_grease_pencil.hh"
#include "ED_screen.hh"
#include "ED_select_utils.hh"
#include "ED_view3d.hh"

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "WM_api.hh"

namespace blender {

namespace ed::greasepencil {

/* -------------------------------------------------------------------- */
/** \name Selection Utility Functions
 * \{ */

inline int clamp_range(const IndexRange range, const int index)
{
  BLI_assert(!range.is_empty());
  return std::clamp(index, int(range.first()), int(range.last()));
}

/**
 * Callback for each segment. Each segment can have two point ranges, one of them may be empty.
 * Returns the total number of segments, or zero if the curve is cyclic and can be regarded as a
 * single contiguous range.
 *
 * void fn(int segment_index, IndexRange point_range1, IndexRange point_range2);
 */
template<typename Fn>
static int foreach_curve_segment(const CurveSegmentsData &segment_data,
                                 const int curve_index,
                                 const IndexRange points,
                                 Fn &&fn)
{
  if (points.is_empty()) {
    return 0;
  }

  const OffsetIndices segments_by_curve = OffsetIndices<int>(segment_data.segment_offsets);
  const IndexRange segments = segments_by_curve[curve_index];

  for (const int segment_i : segments) {
    const int segment_point_i = segment_data.segment_start_points[segment_i];
    const float segment_fraction = segment_data.segment_start_fractions[segment_i];

    if (segment_i < segments.last()) {
      const int next_segment_i = segment_i + 1;
      const int next_segment_point_i = segment_data.segment_start_points[next_segment_i];
      const float next_segment_fraction = segment_data.segment_start_fractions[next_segment_i];

      /* Start point with zero fraction is included. */
      const int first_point_i = (segment_fraction == 0.0f ?
                                     segment_point_i :
                                     clamp_range(points, segment_point_i + 1));
      const int next_first_point_i = (next_segment_fraction == 0.0f ?
                                          next_segment_point_i :
                                          clamp_range(points, next_segment_point_i + 1));
      const IndexRange points_range = IndexRange::from_begin_end(first_point_i,
                                                                 next_first_point_i);
      fn(segment_i, points_range, IndexRange());
    }
    else {
      const int first_segment_point_i = segment_data.segment_start_points[segments.first()];
      const float first_segment_fraction = segment_data.segment_start_fractions[segments.first()];
      /* Start point with zero fraction is included. */
      const int first_point_i = (segment_fraction == 0.0f ?
                                     segment_point_i :
                                     clamp_range(points, segment_point_i + 1));
      /* End point with zero fraction is excluded. */
      const int next_first_point_i = (first_segment_fraction == 0.0f ?
                                          first_segment_point_i :
                                          clamp_range(points, first_segment_point_i + 1));
      const IndexRange points_range1 = IndexRange::from_begin_end(points.first(),
                                                                  next_first_point_i);
      const IndexRange points_range2 = IndexRange::from_begin_end_inclusive(first_point_i,
                                                                            points.last());

      fn(segment_i, points_range1, points_range2);
    }
  }
  return segments.size();
}

bool apply_mask_as_selection(bke::CurvesGeometry &curves,
                             const IndexMask &selection_mask,
                             const bke::AttrDomain selection_domain,
                             const StringRef attribute_name,
                             const eSelectOp sel_op)
{
  if (selection_mask.is_empty()) {
    return false;
  }

  if (selection_domain == bke::AttrDomain::Curve) {
    const Span<StringRef> selection_attribute_names =
        ed::curves::get_curves_selection_attribute_names(curves);
    for (const StringRef selection_attribute_name : selection_attribute_names) {
      bke::GSpanAttributeWriter writer = ed::curves::ensure_selection_attribute(
          curves, selection_domain, bke::AttrType::Bool, selection_attribute_name);

      selection_mask.foreach_index(
          [&](const int64_t element_i) {
            ed::curves::apply_selection_operation_at_index(writer.span, element_i, sel_op);
          },
          exec_mode::grain_size(4096));

      writer.finish();
    }
  }
  else {
    bke::GSpanAttributeWriter writer = ed::curves::ensure_selection_attribute(
        curves, selection_domain, bke::AttrType::Bool, attribute_name);

    selection_mask.foreach_index(
        [&](const int64_t element_i) {
          ed::curves::apply_selection_operation_at_index(writer.span, element_i, sel_op);
        },
        exec_mode::grain_size(4096));

    writer.finish();
  }

  return true;
}

bool apply_mask_as_segment_selection(bke::CurvesGeometry &curves,
                                     const IndexMask &point_selection_mask,
                                     const StringRef attribute_name,
                                     const Curves2DBVHTree &tree_data,
                                     const IndexRange tree_data_range,
                                     const eSelectOp sel_op)
{
  /* Use regular selection for anything other than the ".selection" attribute. */
  if (attribute_name != ".selection") {
    return apply_mask_as_selection(
        curves, point_selection_mask, bke::AttrDomain::Point, attribute_name, sel_op);
  }

  if (point_selection_mask.is_empty()) {
    return false;
  }
  IndexMaskMemory memory;

  const OffsetIndices points_by_curve = curves.points_by_curve();
  const IndexMask changed_curve_mask = bke::curves::point_to_curve_selection(
      points_by_curve, point_selection_mask, memory);

  const Span<float2> screen_space_positions = tree_data.start_positions.as_span().slice(
      tree_data_range);

  const CurveSegmentsData segment_data = ed::greasepencil::find_curve_segments(
      curves, changed_curve_mask, screen_space_positions, tree_data, tree_data_range);

  const OffsetIndices<int> segments_by_curve = OffsetIndices<int>(segment_data.segment_offsets);
  bke::GSpanAttributeWriter attribute_writer = ed::curves::ensure_selection_attribute(
      curves, bke::AttrDomain::Point, bke::AttrType::Bool, attribute_name);

  /* Find all segments that have changed points and fill them. */
  Array<bool> changed_points(curves.points_num());
  point_selection_mask.to_bools(changed_points);

  auto test_points_range = [&](const IndexRange range) -> bool {
    for (const int point_i : range) {
      if (changed_points[point_i]) {
        return true;
      }
    }
    return false;
  };
  auto update_points_range = [&](const IndexRange range) {
    for (const int point_i : range) {
      ed::curves::apply_selection_operation_at_index(attribute_writer.span, point_i, sel_op);
    }
  };

  threading::parallel_for(segments_by_curve.index_range(), 2048, [&](const IndexRange range) {
    for (const int curve_i : range) {
      const IndexRange points = points_by_curve[curve_i];

      const int num_segments = foreach_curve_segment(
          segment_data,
          curve_i,
          points,
          [&](const int /*segment_i*/, const IndexRange points1, const IndexRange points2) {
            if (test_points_range(points1) || test_points_range(points2)) {
              update_points_range(points1);
              update_points_range(points2);
            }
          });
      if (num_segments == 0 && test_points_range(points)) {
        /* Cyclic curve without cuts, select all. */
        update_points_range(points);
      }
    }
  });

  attribute_writer.finish();
  return true;
}

bool selection_update(const ViewContext *vc,
                      const eSelectOp sel_op,
                      SelectionUpdateFunc select_operation)
{
  Object *object = (vc->obedit ? vc->obedit : vc->obact);
  const Object *ob_eval = DEG_get_evaluated(vc->depsgraph, object);
  GreasePencil &grease_pencil = *id_cast<GreasePencil *>(object->data);

  /* Get selection domain from tool settings. */
  const bke::AttrDomain selection_domain = ED_grease_pencil_selection_domain_get(
      vc->scene->toolsettings, object);
  const bool use_segment_selection = ED_grease_pencil_segment_selection_enabled(
      vc->scene->toolsettings, object);

  bool changed = false;
  const Array<Vector<ed::greasepencil::MutableDrawingInfo>> drawings_by_frame =
      ed::greasepencil::retrieve_editable_drawings_grouped_per_frame(*vc->scene, grease_pencil);

  for (const Span<ed::greasepencil::MutableDrawingInfo> drawings : drawings_by_frame) {
    if (drawings.is_empty()) {
      continue;
    }
    const int frame_number = drawings.first().frame_number;

    /* Construct BVH tree for all drawings on the same frame. */
    ed::greasepencil::Curves2DBVHTree tree_data;
    BLI_SCOPED_DEFER([&]() { ed::greasepencil::free_curves_2d_bvh_data(tree_data); });
    if (use_segment_selection) {
      tree_data = ed::greasepencil::build_curves_2d_bvh_from_visible(
          *vc, *ob_eval, grease_pencil, drawings, frame_number);
    }
    OffsetIndices tree_data_by_drawing = OffsetIndices<int>(tree_data.drawing_offsets);

    for (const int i_drawing : drawings.index_range()) {
      // TODO optimize by lazy-initializing the tree data ONLY IF the changed_element_mask is not
      // empty.

      const ed::greasepencil::MutableDrawingInfo &info = drawings[i_drawing];
      bke::CurvesGeometry &curves = info.drawing.strokes_for_write();
      const Span<StringRef> selection_attribute_names =
          ed::curves::get_curves_selection_attribute_names(curves);

      IndexMaskMemory memory;
      IndexMask elements = ed::greasepencil::retrieve_editable_elements(
          *object, info, selection_domain, memory);
      if (elements.is_empty()) {
        continue;
      }

      /* Modes that un-set all elements not in the mask. */
      if (ELEM(sel_op, SEL_OP_SET, SEL_OP_AND)) {
        for (const StringRef attribute_name : selection_attribute_names) {
          if (bke::SpanAttributeWriter<bool> selection =
                  curves.attributes_for_write().lookup_or_add_for_write_span<bool>(
                      attribute_name, selection_domain))
          {
            ed::curves::fill_selection_false(selection.span);
            changed = true;
            selection.finish();
          }
        }
      }

      for (const StringRef attribute_name : selection_attribute_names) {
        IndexMask changed_element_mask = select_operation(info, elements, attribute_name, memory);

        /* Select fills. */
        if (selection_domain == bke::AttrDomain::Curve) {
          changed_element_mask = bke::greasepencil::selected_mask_to_fills(
              changed_element_mask, curves, selection_domain, memory);
        }

        if (use_segment_selection) {
          /* Range of points in tree data matching this curve, for re-using screen space
           * positions. */
          const IndexRange tree_data_range = tree_data_by_drawing[i_drawing];
          changed |= ed::greasepencil::apply_mask_as_segment_selection(
              curves, changed_element_mask, attribute_name, tree_data, tree_data_range, sel_op);
        }
        else {
          changed |= ed::greasepencil::apply_mask_as_selection(
              curves, changed_element_mask, selection_domain, attribute_name, sel_op);
        }
      }
    }
  }

  if (changed) {
    /* Use #ID_RECALC_GEOMETRY instead of #ID_RECALC_SELECT because it is handled as a
     * generic attribute for now. */
    DEG_id_tag_update(object->data, ID_RECALC_GEOMETRY);
    WM_main_add_notifier(NC_GEOM | ND_DATA, object->data);
  }

  return changed;
}

/** \} */

static wmOperatorStatus select_all_exec(bContext *C, wmOperator *op)
{
  int action = RNA_enum_get(op->ptr, "action");
  Scene *scene = CTX_data_scene(C);
  Object *object = CTX_data_active_object(C);
  GreasePencil &grease_pencil = *id_cast<GreasePencil *>(object->data);
  bke::AttrDomain selection_domain = ED_grease_pencil_selection_domain_get(scene->toolsettings,
                                                                           object);

  const Vector<MutableDrawingInfo> drawings = retrieve_editable_drawings(*scene, grease_pencil);
  threading::parallel_for_each(drawings, [&](const MutableDrawingInfo &info) {
    IndexMaskMemory memory;
    const IndexMask selectable_elements = retrieve_editable_elements(
        *object, info, selection_domain, memory);
    if (selectable_elements.is_empty()) {
      return;
    }
    if (action == SEL_TOGGLE) {
      action = ed::curves::has_anything_selected(info.drawing.strokes(), selection_domain) ?
                   SEL_DESELECT :
                   SEL_SELECT;
    }
    ed::curves::select_all(
        info.drawing.strokes_for_write(), selectable_elements, selection_domain, action);
  });

  /* Use #ID_RECALC_GEOMETRY instead of #ID_RECALC_SELECT because it is handled as a generic
   * attribute for now. */
  DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(C, NC_GEOM | ND_DATA, &grease_pencil);

  return OPERATOR_FINISHED;
}

static void GREASE_PENCIL_OT_select_all(wmOperatorType *ot)
{
  ot->name = "(De)select All Strokes";
  ot->idname = "GREASE_PENCIL_OT_select_all";
  ot->description = "(De)select all visible strokes";

  ot->exec = select_all_exec;
  ot->poll = editable_grease_pencil_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  WM_operator_properties_select_all(ot);
}

static wmOperatorStatus select_more_exec(bContext *C, wmOperator * /*op*/)
{
  Object *object = CTX_data_active_object(C);
  GreasePencil &grease_pencil = *id_cast<GreasePencil *>(object->data);
  const ViewContext vc = ED_view3d_viewcontext_init(C, CTX_data_depsgraph_pointer(C));

  ed::greasepencil::selection_update(&vc,
                                     SEL_OP_ADD,
                                     [&](const ed::greasepencil::MutableDrawingInfo &info,
                                         const IndexMask & /*universe*/,
                                         StringRef attribute_name,
                                         IndexMaskMemory &memory) {
                                       return ed::curves::select_adjacent_mask(
                                           info.drawing.strokes(), attribute_name, false, memory);
                                     });

  /* Use #ID_RECALC_GEOMETRY instead of #ID_RECALC_SELECT because it is handled as a generic
   * attribute for now. */
  DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(C, NC_GEOM | ND_DATA, &grease_pencil);

  return OPERATOR_FINISHED;
}

static void GREASE_PENCIL_OT_select_more(wmOperatorType *ot)
{
  ot->name = "Select More";
  ot->idname = "GREASE_PENCIL_OT_select_more";
  ot->description = "Grow the selection by one point";

  ot->exec = select_more_exec;
  ot->poll = editable_grease_pencil_point_selection_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

static wmOperatorStatus select_less_exec(bContext *C, wmOperator * /*op*/)
{
  Object *object = CTX_data_active_object(C);
  GreasePencil &grease_pencil = *id_cast<GreasePencil *>(object->data);
  const ViewContext vc = ED_view3d_viewcontext_init(C, CTX_data_depsgraph_pointer(C));

  ed::greasepencil::selection_update(&vc,
                                     SEL_OP_SUB,
                                     [&](const ed::greasepencil::MutableDrawingInfo &info,
                                         const IndexMask & /*universe*/,
                                         StringRef attribute_name,
                                         IndexMaskMemory &memory) {
                                       return ed::curves::select_adjacent_mask(
                                           info.drawing.strokes(), attribute_name, true, memory);
                                     });

  /* Use #ID_RECALC_GEOMETRY instead of #ID_RECALC_SELECT because it is handled as a generic
   * attribute for now. */
  DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(C, NC_GEOM | ND_DATA, &grease_pencil);

  return OPERATOR_FINISHED;
}

static void GREASE_PENCIL_OT_select_less(wmOperatorType *ot)
{
  ot->name = "Select Less";
  ot->idname = "GREASE_PENCIL_OT_select_less";
  ot->description = "Shrink the selection by one point";

  ot->exec = select_less_exec;
  ot->poll = editable_grease_pencil_point_selection_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

static wmOperatorStatus select_linked_exec(bContext *C, wmOperator *op)
{
  Scene *scene = CTX_data_scene(C);
  Object *object = CTX_data_active_object(C);
  GreasePencil &grease_pencil = *id_cast<GreasePencil *>(object->data);
  const bool unselect = RNA_boolean_get(op->ptr, "deselect");

  const Vector<MutableDrawingInfo> drawings = retrieve_editable_drawings(*scene, grease_pencil);
  threading::parallel_for_each(drawings, [&](const MutableDrawingInfo &info) {
    IndexMaskMemory memory;
    const IndexMask selectable_strokes = ed::greasepencil::retrieve_editable_strokes(
        *object, info.drawing, info.layer_index, memory);
    if (selectable_strokes.is_empty()) {
      return;
    }
    ed::curves::select_linked(info.drawing.strokes_for_write(), selectable_strokes, unselect);
  });

  /* Use #ID_RECALC_GEOMETRY instead of #ID_RECALC_SELECT because it is handled as a generic
   * attribute for now. */
  DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(C, NC_GEOM | ND_DATA, &grease_pencil);

  return OPERATOR_FINISHED;
}

static void GREASE_PENCIL_OT_select_linked(wmOperatorType *ot)
{
  ot->name = "Select Linked";
  ot->idname = "GREASE_PENCIL_OT_select_linked";
  ot->description = "Select all points in curves with any point selection";

  ot->exec = select_linked_exec;
  ot->poll = editable_grease_pencil_point_selection_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  rna::StructBuilder srna = ot->srna;
  srna.add_bool("deselect")
      .label("Deselect linked")
      .description("Deselect linked strokes")
      .skip_save();
}

static bool select_linked_pick(bContext &C, const int2 &mval, const SelectPick_Params &params)
{
  Depsgraph *depsgraph = CTX_data_ensure_evaluated_depsgraph(&C);
  const ViewContext vc = ED_view3d_viewcontext_init(&C, depsgraph);
  Object *object = CTX_data_active_object(&C);

  ClosestGreasePencilDrawing closest = find_closest_editable_greasepencil_drawing_screen_space(
      vc, object, mval, std::nullopt, bke::AttrDomain::Curve);

  if (closest.drawing == nullptr) {
    return false;
  }

  bke::CurvesGeometry &closest_curves = closest.drawing->strokes_for_write();
  const bke::AttrDomain selection_domain = ED_grease_pencil_selection_domain_get(
      vc.scene->toolsettings, object);

  if (selection_domain == bke::AttrDomain::Point) {
    const OffsetIndices points_by_curve = closest_curves.points_by_curve();
    blender::ed::curves::foreach_selection_attribute_writer(
        closest_curves, bke::AttrDomain::Point, [&](bke::GSpanAttributeWriter &selection) {
          for (const int point : points_by_curve[closest.stroke_index]) {
            blender::ed::curves::apply_selection_operation_at_index(
                selection.span, point, params.sel_op);
          }
        });
  }
  else if (selection_domain == bke::AttrDomain::Curve) {
    bke::GSpanAttributeWriter selection = blender::ed::curves::ensure_selection_attribute(
        closest_curves, bke::AttrDomain::Curve, bke::AttrType::Bool);
    blender::ed::curves::apply_selection_operation_at_index(
        selection.span, closest.stroke_index, params.sel_op);
    selection.finish();
  }

  /* Use #ID_RECALC_GEOMETRY instead of #ID_RECALC_SELECT because it is handled as a
   * generic attribute for now. */
  DEG_id_tag_update(object->data, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(&C, NC_GEOM | ND_DATA, object->data);

  return true;
}

static wmOperatorStatus select_linked_pick_invoke(bContext *C,
                                                  wmOperator *op,
                                                  const wmEvent *event)
{
  SelectPick_Params params{};
  params.sel_op = RNA_boolean_get(op->ptr, "deselect") ? SEL_OP_SUB : SEL_OP_ADD;
  params.deselect_all = false;
  params.select_passthrough = false;

  if (!select_linked_pick(*C, event->mval, params)) {
    return OPERATOR_CANCELLED;
  }

  return OPERATOR_FINISHED;
}

static void GREASE_PENCIL_OT_select_linked_pick(wmOperatorType *ot)
{
  ot->name = "Select Linked Pick";
  ot->idname = "GREASE_PENCIL_OT_select_linked_pick";
  ot->description = "Select all points in the stroke under the cursor";

  ot->invoke = select_linked_pick_invoke;
  ot->poll = editable_grease_pencil_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  rna::StructBuilder srna = ot->srna;
  srna.add_bool("deselect")
      .label("Deselect")
      .description("Deselect stroke points rather than selecting them");
}

static wmOperatorStatus select_random_exec(bContext *C, wmOperator *op)
{
  const float ratio = RNA_float_get(op->ptr, "ratio");
  const int seed = WM_operator_properties_select_random_seed_increment_get(op);
  Scene *scene = CTX_data_scene(C);
  Object *object = CTX_data_active_object(C);
  GreasePencil &grease_pencil = *id_cast<GreasePencil *>(object->data);
  bke::AttrDomain selection_domain = ED_grease_pencil_selection_domain_get(scene->toolsettings,
                                                                           object);
  const ViewContext vc = ED_view3d_viewcontext_init(C, CTX_data_depsgraph_pointer(C));

  /* Note: For segment selection this doesn't work very well, because it is based on random point
   * selection. A segment has a high probability of getting at least one selected point and be
   * itself selected.
   * For better distribution the random value must be generated per segment and possibly weighted
   * by segment length.
   */
  ed::greasepencil::selection_update(
      &vc,
      SEL_OP_SET,
      [&](const ed::greasepencil::MutableDrawingInfo &info,
          const IndexMask & /*universe*/,
          StringRef /*attribute_name*/,
          IndexMaskMemory &memory) -> IndexMask {
        const IndexMask selectable_elements = retrieve_editable_elements(
            *object, info, selection_domain, memory);
        if (selectable_elements.is_empty()) {
          return {};
        }
        return random_mask(selectable_elements,
                           info.drawing.strokes().points_num(),
                           get_default_hash<int>(seed, info.layer_index),
                           ratio,
                           memory);
      });

  /* Use #ID_RECALC_GEOMETRY instead of #ID_RECALC_SELECT because it is handled as a generic
   * attribute for now. */
  DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(C, NC_GEOM | ND_DATA, &grease_pencil);

  return OPERATOR_FINISHED;
}

static void GREASE_PENCIL_OT_select_random(wmOperatorType *ot)
{
  ot->name = "Select Random";
  ot->idname = "GREASE_PENCIL_OT_select_random";
  ot->description = "Selects random points from the current strokes selection";

  ot->exec = select_random_exec;
  ot->poll = editable_grease_pencil_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  WM_operator_properties_select_random(ot);
}

static wmOperatorStatus select_alternate_exec(bContext *C, wmOperator *op)
{
  const bool deselect_ends = RNA_boolean_get(op->ptr, "deselect_ends");
  Scene *scene = CTX_data_scene(C);
  Object *object = CTX_data_active_object(C);
  GreasePencil &grease_pencil = *id_cast<GreasePencil *>(object->data);

  const Vector<MutableDrawingInfo> drawings = retrieve_editable_drawings(*scene, grease_pencil);
  threading::parallel_for_each(drawings, [&](const MutableDrawingInfo &info) {
    ed::curves::select_alternate(info.drawing.strokes_for_write(), deselect_ends);
  });

  /* Use #ID_RECALC_GEOMETRY instead of #ID_RECALC_SELECT because it is handled as a generic
   * attribute for now. */
  DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(C, NC_GEOM | ND_DATA, &grease_pencil);

  return OPERATOR_FINISHED;
}

static void GREASE_PENCIL_OT_select_alternate(wmOperatorType *ot)
{
  ot->name = "Select Alternate";
  ot->idname = "GREASE_PENCIL_OT_select_alternate";
  ot->description = "Select alternated points in strokes with already selected points";

  ot->exec = select_alternate_exec;
  ot->poll = editable_grease_pencil_point_selection_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  rna::StructBuilder srna = ot->srna;
  srna.add_bool("deselect_ends")
      .label("Deselect Ends")
      .description("(De)select the first and last point of each stroke");
}

enum class SelectSimilarMode {
  LAYER,
  MATERIAL,
  VERTEX_COLOR,
  RADIUS,
  OPACITY,
};

static const EnumPropertyItem select_similar_mode_items[] = {
    {int(SelectSimilarMode::LAYER), "LAYER", 0, "Layer", ""},
    {int(SelectSimilarMode::MATERIAL), "MATERIAL", 0, "Material", ""},
    {int(SelectSimilarMode::VERTEX_COLOR), "VERTEX_COLOR", 0, "Vertex Color", ""},
    {int(SelectSimilarMode::RADIUS), "RADIUS", 0, "Radius", ""},
    {int(SelectSimilarMode::OPACITY), "OPACITY", 0, "Opacity", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

template<typename T>
void insert_selected_values(Object *object,
                            const MutableDrawingInfo &info,
                            const bke::AttrDomain domain,
                            const StringRef name,
                            const eHandleDisplay handle_display,
                            Set<T> &r_value_set)
{
  T default_value;
  CPPType::get<T>().default_construct(&default_value);

  const bke::CurvesGeometry &curves = info.drawing.strokes();
  const bke::AttributeAccessor attributes = curves.attributes();
  const VArraySpan<T> values = *attributes.lookup_or_default<T>(name, domain, default_value);

  threading::EnumerableThreadSpecific<Set<T>> value_set_by_thread;
  IndexMaskMemory memory;
  if (domain == bke::AttrDomain::Point) {
    const IndexMask points = ed::greasepencil::retrieve_editable_and_all_selected_points(
        *object, info.drawing, info.layer_index, handle_display, memory);
    points.foreach_index(
        [&](const int index) {
          Set<T> &local_value_set = value_set_by_thread.local();
          local_value_set.add(values[index]);
        },
        exec_mode::grain_size(1024));
  }
  else if (domain == bke::AttrDomain::Curve) {
    const IndexMask strokes = ed::greasepencil::retrieve_editable_and_selected_strokes(
        *object, info.drawing, info.layer_index, memory);

    strokes.foreach_index(
        [&](const int index) {
          Set<T> &local_value_set = value_set_by_thread.local();
          local_value_set.add(values[index]);
        },
        exec_mode::grain_size(1024));
  }
  else {
    BLI_assert_unreachable();
  }

  for (const Set<T> &local_value_set : value_set_by_thread) {
    /* TODO is there a union function that can do this more efficiently? */
    for (const T &key : local_value_set) {
      r_value_set.add(key);
    }
  }
}

template<typename T, typename DistanceFn>
static void select_similar_by_value(Scene *scene,
                                    Object *object,
                                    GreasePencil &grease_pencil,
                                    const bke::AttrDomain selection_domain,
                                    const StringRef name,
                                    const eHandleDisplay handle_display,
                                    float threshold,
                                    DistanceFn distance_fn)
{
  using namespace blender::ed::greasepencil;

  T default_value;
  CPPType::get<T>().default_construct(&default_value);

  const Vector<MutableDrawingInfo> drawings = retrieve_editable_drawings(*scene, grease_pencil);

  Set<T> selected_values;
  for (const MutableDrawingInfo &info : drawings) {
    insert_selected_values(object, info, selection_domain, name, handle_display, selected_values);
  }

  threading::parallel_for_each(drawings, [&](const MutableDrawingInfo &info) {
    IndexMaskMemory memory;
    const IndexMask elements = ed::greasepencil::retrieve_editable_elements(
        *object, info, selection_domain, memory);
    bke::CurvesGeometry &curves = info.drawing.strokes_for_write();
    const VArraySpan<T> values = *curves.attributes().lookup_or_default<T>(
        name, selection_domain, default_value);

    Span<StringRef> selection_attribute_names = ed::curves::get_curves_selection_attribute_names(
        curves);
    for (const int i : selection_attribute_names.index_range()) {
      bke::GSpanAttributeWriter selection_writer = ed::curves::ensure_selection_attribute(
          curves, selection_domain, bke::AttrType::Bool, selection_attribute_names[i]);
      MutableSpan<bool> selection = selection_writer.span.typed<bool>();

      elements.foreach_index(
          [&](const int index) {
            if (selection[index]) {
              return;
            }
            for (const T &test_value : selected_values) {
              if (distance_fn(values[index], test_value) <= threshold) {
                selection[index] = true;
              }
            }
          },
          exec_mode::grain_size(1024));

      selection_writer.finish();
    }
  });
}

static void select_similar_by_layer(Scene *scene,
                                    Object *object,
                                    GreasePencil &grease_pencil,
                                    bke::AttrDomain domain)
{
  const Vector<MutableDrawingInfo> drawings = retrieve_editable_drawings(*scene, grease_pencil);

  Set<int> selected_layers;
  /* Layer is selected if any point is selected. */
  for (const MutableDrawingInfo &info : drawings) {
    const VArraySpan<bool> selection =
        *info.drawing.strokes().attributes().lookup_or_default<bool>(".selection", domain, true);
    for (const int i : selection.index_range()) {
      if (selection[i]) {
        selected_layers.add(info.layer_index);
        break;
      }
    }
  }

  threading::parallel_for_each(drawings, [&](const MutableDrawingInfo &info) {
    if (!selected_layers.contains(info.layer_index)) {
      return;
    }

    IndexMaskMemory memory;
    const IndexMask editable_elements = retrieve_editable_elements(*object, info, domain, memory);
    if (editable_elements.is_empty()) {
      return;
    }
    ed::curves::select_all(
        info.drawing.strokes_for_write(), editable_elements, domain, SEL_SELECT);
  });
}

static wmOperatorStatus select_similar_exec(bContext *C, wmOperator *op)
{
  const SelectSimilarMode mode = RNA_enum_get<SelectSimilarMode>(op->ptr, "mode");
  const float threshold = RNA_float_get(op->ptr, "threshold");
  Scene *scene = CTX_data_scene(C);
  View3D *v3d = CTX_wm_view3d(C);
  Object *object = CTX_data_active_object(C);
  GreasePencil &grease_pencil = *id_cast<GreasePencil *>(object->data);
  bke::AttrDomain selection_domain = ED_grease_pencil_selection_domain_get(scene->toolsettings,
                                                                           object);
  const eHandleDisplay handle_display = ed::greasepencil::view3d_handle_type_or_default(v3d);

  switch (mode) {
    case SelectSimilarMode::LAYER:
      select_similar_by_layer(scene, object, grease_pencil, selection_domain);
      break;
    case SelectSimilarMode::MATERIAL:
      select_similar_by_value<int>(
          scene,
          object,
          grease_pencil,
          selection_domain,
          "material_index",
          handle_display,
          threshold,
          [](const int a, const int b) -> float { return float(math::distance(a, b)); });
      break;
    case SelectSimilarMode::VERTEX_COLOR:
      select_similar_by_value<ColorGeometry4f>(
          scene,
          object,
          grease_pencil,
          selection_domain,
          "vertex_color",
          handle_display,
          threshold,
          [](const ColorGeometry4f &a, const ColorGeometry4f &b) -> float {
            return math::distance(float4(a), float4(b));
          });
      break;
    case SelectSimilarMode::RADIUS:
      select_similar_by_value<float>(
          scene,
          object,
          grease_pencil,
          selection_domain,
          "radius",
          handle_display,
          threshold,
          [](const float a, const float b) -> float { return math::distance(a, b); });
      break;
    case SelectSimilarMode::OPACITY:
      select_similar_by_value<float>(
          scene,
          object,
          grease_pencil,
          selection_domain,
          "opacity",
          handle_display,
          threshold,
          [](const float a, const float b) -> float { return math::distance(a, b); });
      break;
  }

  DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(C, NC_GEOM | ND_DATA, &grease_pencil);

  return OPERATOR_FINISHED;
}

static void GREASE_PENCIL_OT_select_similar(wmOperatorType *ot)
{
  ot->name = "Select Similar";
  ot->idname = "GREASE_PENCIL_OT_select_similar";
  ot->description = "Select all strokes with similar characteristics";

  ot->invoke = WM_menu_invoke;
  ot->exec = select_similar_exec;
  ot->poll = editable_grease_pencil_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_enum("mode")
                 .label("Mode")
                 .items(select_similar_mode_items)
                 .default_value(int(SelectSimilarMode::LAYER));

  srna.add_float("threshold")
      .label("Threshold")
      .default_value(0.1f)
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 10.0f)
      .step(1);
}

static wmOperatorStatus select_ends_exec(bContext *C, wmOperator *op)
{
  const int amount_start = RNA_int_get(op->ptr, "amount_start");
  const int amount_end = RNA_int_get(op->ptr, "amount_end");
  Object *object = CTX_data_active_object(C);
  GreasePencil &grease_pencil = *id_cast<GreasePencil *>(object->data);
  const ViewContext vc = ED_view3d_viewcontext_init(C, CTX_data_depsgraph_pointer(C));

  ed::greasepencil::selection_update(
      &vc,
      SEL_OP_SET,
      [&](const ed::greasepencil::MutableDrawingInfo &info,
          const IndexMask & /*universe*/,
          StringRef /*attribute_name*/,
          IndexMaskMemory &memory) {
        const IndexMask selectable_strokes = ed::greasepencil::retrieve_editable_strokes(
            *object, info.drawing, info.layer_index, memory);
        return ed::curves::end_points(
            info.drawing.strokes(), selectable_strokes, amount_start, amount_end, false, memory);
      });

  /* Use #ID_RECALC_GEOMETRY instead of #ID_RECALC_SELECT because it is handled as a generic
   * attribute for now. */
  DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(C, NC_GEOM | ND_DATA, &grease_pencil);

  return OPERATOR_FINISHED;
}

static void GREASE_PENCIL_OT_select_ends(wmOperatorType *ot)
{
  ot->name = "Select Ends";
  ot->idname = "GREASE_PENCIL_OT_select_ends";
  ot->description = "Select end points of strokes";

  ot->exec = select_ends_exec;
  ot->poll = editable_grease_pencil_point_selection_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  rna::StructBuilder srna = ot->srna;
  srna.add_int("amount_start")
      .label("Amount Start")
      .description("Number of points to select from the start")
      .range(0, INT32_MAX);
  srna.add_int("amount_end")
      .label("Amount End")
      .description("Number of points to select from the end")
      .default_value(1)
      .range(0, INT32_MAX);
}

static wmOperatorStatus select_fill_exec(bContext *C, wmOperator * /*op*/)
{
  Scene *scene = CTX_data_scene(C);
  Object *object = CTX_data_active_object(C);
  GreasePencil &grease_pencil = *blender::id_cast<GreasePencil *>(object->data);
  const bke::AttrDomain selection_domain = ED_grease_pencil_selection_domain_get(
      scene->toolsettings, object);

  const Vector<MutableDrawingInfo> drawings = retrieve_editable_drawings(*scene, grease_pencil);
  threading::parallel_for_each(drawings, [&](const MutableDrawingInfo &info) {
    IndexMaskMemory memory;
    const IndexMask selected_strokes = ed::greasepencil::retrieve_editable_and_selected_strokes(
        *object, info.drawing, info.layer_index, memory);
    if (selected_strokes.is_empty()) {
      return;
    }

    bke::CurvesGeometry &curves = info.drawing.strokes_for_write();
    bke::MutableAttributeAccessor attributes = curves.attributes_for_write();
    const VArray<int> fill_ids = *attributes.lookup<int>("fill_id", bke::AttrDomain::Curve);

    /* If the attribute does not exist then each curves is its own fill. */
    if (!fill_ids) {
      const IndexMask editable_strokes = ed::greasepencil::retrieve_editable_strokes(
          *object, info.drawing, info.layer_index, memory);
      blender::ed::curves::select_linked(curves, editable_strokes);
      return;
    }

    VectorSet<int> selected_fill_ids;
    selected_strokes.foreach_index([&](const int64_t curve_i) {
      const int fill_id = fill_ids[curve_i];
      if (fill_id != 0) {
        selected_fill_ids.add(fill_id);
      }
    });

    Array<bool> selected_curves(curves.curves_num());
    selected_strokes.to_bools(selected_curves);

    const IndexMask strokes = IndexMask::from_predicate(
        curves.curves_range(), memory, [&](const int64_t curve_i) {
          const int fill_id = fill_ids[curve_i];
          if (fill_id == 0) {
            return selected_curves[curve_i];
          }
          return selected_fill_ids.contains(fill_id);
        });

    const OffsetIndices<int> points_by_curve = curves.points_by_curve();
    const Span<StringRef> selection_attribute_names =
        ed::curves::get_curves_selection_attribute_names(curves);

    for (const int i : selection_attribute_names.index_range()) {
      bke::GSpanAttributeWriter selection = ed::curves::ensure_selection_attribute(
          curves, selection_domain, bke::AttrType::Bool, selection_attribute_names[i]);
      switch (selection_domain) {
        case bke::AttrDomain::Curve: {
          ed::curves::fill_selection_true(selection.span, strokes);
          break;
        }
        case bke::AttrDomain::Point: {
          strokes.foreach_index(
              [&](const int curve) {
                const IndexRange points = points_by_curve[curve];
                ed::curves::fill_selection_true(selection.span.slice(points));
              },
              exec_mode::grain_size(512));
          break;
        }
        default:
          BLI_assert_unreachable();
      }
      selection.finish();
    }
  });

  /* Use #ID_RECALC_GEOMETRY instead of #ID_RECALC_SELECT because it is handled as a generic
   * attribute for now. */
  DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(C, NC_GEOM | ND_DATA, &grease_pencil);

  return OPERATOR_FINISHED;
}

static void GREASE_PENCIL_OT_select_fill(wmOperatorType *ot)
{
  ot->name = "Select Fill";
  ot->idname = "GREASE_PENCIL_OT_select_fill";
  ot->description = "Select all curves in a fill";

  ot->exec = select_fill_exec;
  ot->poll = editable_grease_pencil_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

bool ensure_selection_domain(ToolSettings *ts, Object *object)
{
  bool changed = false;

  /* Convert all drawings of the active GP to the new selection domain. */
  const bke::AttrDomain domain = ED_grease_pencil_selection_domain_get(ts, object);
  GreasePencil &grease_pencil = *id_cast<GreasePencil *>(object->data);
  Span<GreasePencilDrawingBase *> drawings = grease_pencil.drawings();

  for (const int index : drawings.index_range()) {
    GreasePencilDrawingBase *drawing_base = drawings[index];
    if (drawing_base->type != GP_DRAWING) {
      continue;
    }

    GreasePencilDrawing *drawing = reinterpret_cast<GreasePencilDrawing *>(drawing_base);
    bke::CurvesGeometry &curves = drawing->wrap().strokes_for_write();
    if (curves.is_empty()) {
      continue;
    }

    bke::MutableAttributeAccessor attributes = curves.attributes_for_write();
    const std::optional<bke::AttributeMetaData> meta_data = attributes.lookup_meta_data(
        ".selection");

    /* Skip curve when the selection domain already matches, or when there is no selection
     * attribute (all/none selected). */
    if ((!meta_data) || (meta_data->domain == domain)) {
      continue;
    }

    /* When the selection domain is 'curve', ensure all *fills* with a point selection
     * are selected. */
    if (domain == bke::AttrDomain::Curve) {
      IndexMaskMemory memory;
      if (meta_data->domain == bke::AttrDomain::Point) {
        const IndexMask selected_points = ed::curves::retrieve_selected_points(curves, memory);
        const IndexMask selected_mask = bke::greasepencil::selected_mask_to_fills(
            selected_points, curves, bke::AttrDomain::Point, memory);

        for (const StringRef selection_attribute_name :
             ed::curves::get_curves_selection_attribute_names(curves))
        {
          bke::GSpanAttributeWriter selection_writer = ed::curves::ensure_selection_attribute(
              curves, bke::AttrDomain::Point, bke::AttrType::Bool, selection_attribute_name);
          curves::fill_selection_true(selection_writer.span, selected_mask);

          selection_writer.finish();
        }
      }
      else {
        BLI_assert(meta_data->domain == bke::AttrDomain::Curve);

        const IndexMask selected_curves = ed::curves::retrieve_selected_curves(curves, memory);
        const IndexMask selected_mask = bke::greasepencil::selected_mask_to_fills(
            selected_curves, curves, bke::AttrDomain::Curve, memory);

        for (const StringRef selection_attribute_name :
             ed::curves::get_curves_selection_attribute_names(curves))
        {
          bke::GSpanAttributeWriter selection_writer = ed::curves::ensure_selection_attribute(
              curves, bke::AttrDomain::Curve, bke::AttrType::Bool, selection_attribute_name);
          curves::fill_selection_true(selection_writer.span, selected_mask);

          selection_writer.finish();
        }
      }

      changed |= true;
    }

    for (const StringRef selection_attribute_name :
         ed::curves::get_curves_selection_attribute_names(curves))
    {
      /* Convert selection domain. */
      const GVArray src = *attributes.lookup(selection_attribute_name, domain);
      if (src) {
        auto *dst = new ImplicitSharedValue<GArray<>>(src.type(), src.size(), NoInitialization());
        src.materialize_to_uninitialized(dst->data.data());

        attributes.remove(selection_attribute_name);
        attributes.add(selection_attribute_name,
                       domain,
                       bke::cpp_type_to_attribute_type(dst->data.type()),
                       bke::AttributeInitShared(dst->data.data(), *dst));
        dst->remove_user_and_delete_if_last();

        changed = true;

        /* TODO: expand point selection to segments when in 'segment' mode. */
      }
    }
  }

  return changed;
}

static wmOperatorStatus select_set_mode_exec(bContext *C, wmOperator *op)
{
  using namespace blender::bke::greasepencil;

  /* Set new selection mode. */
  const int mode_new = RNA_enum_get(op->ptr, "mode");
  ToolSettings *ts = CTX_data_tool_settings(C);
  Object *ob = CTX_data_active_object(C);

  bool changed = false;
  if (BKE_object_is_mode_compat(ob, OB_MODE_EDIT)) {
    changed = (mode_new != ts->gpencil_selectmode_edit);
    ts->gpencil_selectmode_edit = eGPencil_Selectmode_types(mode_new);
  }
  else if (BKE_object_is_mode_compat(ob, OB_MODE_SCULPT_GREASE_PENCIL)) {
    changed = (mode_new != ts->gpencil_selectmode_sculpt);
    ts->gpencil_selectmode_sculpt = eGP_Sculpt_SelectMaskFlag(mode_new);
  }
  else if (BKE_object_is_mode_compat(ob, OB_MODE_VERTEX_GREASE_PENCIL)) {
    changed = (mode_new != ts->gpencil_selectmode_vertex);
    ts->gpencil_selectmode_vertex = eGP_Vertex_SelectMaskFlag(mode_new);
  }

  changed |= ensure_selection_domain(ts, ob);

  if (changed) {
    /* Use #ID_RECALC_GEOMETRY instead of #ID_RECALC_SELECT because it is handled as a generic
     * attribute for now. */
    GreasePencil &grease_pencil = *id_cast<GreasePencil *>(ob->data);
    DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
    WM_event_add_notifier(C, NC_GEOM | ND_DATA, &grease_pencil);

    WM_main_add_notifier(NC_SPACE | ND_SPACE_VIEW3D, nullptr);
  }

  return OPERATOR_FINISHED;
}

static void GREASE_PENCIL_OT_set_selection_mode(wmOperatorType *ot)
{
  ot->name = "Select Mode";
  ot->idname = __func__;
  ot->description = "Change the selection mode for Grease Pencil strokes";

  ot->exec = select_set_mode_exec;
  ot->poll = editable_grease_pencil_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_enum("mode")
                 .label("Mode")
                 .items(rna_enum_grease_pencil_selectmode_items)
                 .hidden()
                 .skip_save();
}

static wmOperatorStatus grease_pencil_material_select_exec(bContext *C, wmOperator *op)
{
  const Scene *scene = CTX_data_scene(C);
  Object *object = CTX_data_active_object(C);
  ToolSettings *ts = CTX_data_tool_settings(C);
  GreasePencil &grease_pencil = *id_cast<GreasePencil *>(object->data);
  const bool select = !RNA_boolean_get(op->ptr, "deselect");
  const int material_index = object->actcol - 1;
  const bke::AttrDomain domain = ED_grease_pencil_selection_domain_get(ts, object);

  if (material_index == -1) {
    return OPERATOR_CANCELLED;
  }

  const Vector<MutableDrawingInfo> drawings = retrieve_editable_drawings(*scene, grease_pencil);
  threading::parallel_for_each(drawings, [&](const MutableDrawingInfo &info) {
    bke::CurvesGeometry &curves = info.drawing.strokes_for_write();

    IndexMaskMemory memory;
    const IndexMask strokes = retrieve_editable_strokes_by_material(
        *object, info.drawing, material_index, memory);
    if (strokes.is_empty()) {
      return;
    }

    const OffsetIndices<int> points_by_curve = curves.points_by_curve();
    const Span<StringRef> selection_attribute_names =
        ed::curves::get_curves_selection_attribute_names(curves);

    for (const int i : selection_attribute_names.index_range()) {
      bke::GSpanAttributeWriter selection = ed::curves::ensure_selection_attribute(
          curves, domain, bke::AttrType::Bool, selection_attribute_names[i]);
      switch (domain) {
        case bke::AttrDomain::Curve: {
          index_mask::masked_fill(selection.span.typed<bool>(), select, strokes);
          break;
        }
        case bke::AttrDomain::Point: {
          strokes.foreach_index([&](const int curve_index) {
            const IndexRange points = points_by_curve[curve_index];
            ed::curves::fill_selection(selection.span.slice(points), select);
          });
          break;
        }
        default:
          BLI_assert_unreachable();
      }
      selection.finish();
    }
  });

  DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(C, NC_GEOM | ND_DATA | NA_EDITED, &grease_pencil);

  return OPERATOR_FINISHED;
}

static void GREASE_PENCIL_OT_material_select(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Select Material";
  ot->idname = "GREASE_PENCIL_OT_material_select";
  ot->description = "Select/Deselect all Grease Pencil strokes using current material";

  /* callbacks. */
  ot->exec = grease_pencil_material_select_exec;
  ot->poll = editable_grease_pencil_poll;

  /* flags. */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* props */
  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_bool("deselect")
                 .label("Deselect")
                 .description("Unselect strokes")
                 .hidden()
                 .skip_save();
}

static wmOperatorStatus grease_pencil_select_by_stroke_type_exec(bContext *C, wmOperator *op)
{
  Scene *scene = CTX_data_scene(C);
  Object *object = CTX_data_active_object(C);
  ToolSettings *ts = CTX_data_tool_settings(C);
  GreasePencil &grease_pencil = *id_cast<GreasePencil *>(object->data);

  const bke::AttrDomain selection_domain = ED_grease_pencil_selection_domain_get(ts, object);

  const bke::greasepencil::StrokeType stroke_type = RNA_enum_get<bke::greasepencil::StrokeType>(
      op->ptr, "type");
  const bool select = !RNA_boolean_get(op->ptr, "deselect");
  const int action = select ? SEL_SELECT : SEL_DESELECT;

  std::atomic<bool> changed = false;
  const Vector<MutableDrawingInfo> drawings = retrieve_editable_drawings(*scene, grease_pencil);
  threading::parallel_for_each(drawings, [&](const MutableDrawingInfo &info) {
    IndexMaskMemory memory;
    const IndexMask selectable_strokes = ed::greasepencil::retrieve_editable_strokes(
        *object, info.drawing, info.layer_index, memory);
    if (selectable_strokes.is_empty()) {
      return;
    }

    const bke::CurvesGeometry &curves = info.drawing.strokes();
    if (stroke_type == bke::greasepencil::StrokeType::Stroke) {
      if (const VArray<bool> hide_stroke = *curves.attributes().lookup<bool>(
              "hide_stroke", bke::AttrDomain::Curve))
      {
        IndexMask mask = IndexMask::from_bools_inverse(selectable_strokes, hide_stroke, memory);
        if (selection_domain == bke::AttrDomain::Point) {
          mask = IndexMask::from_ranges(curves.points_by_curve(), mask, memory);
        }
        ed::curves::select_all(info.drawing.strokes_for_write(), mask, selection_domain, action);
      }
      else {
        ed::curves::select_all(info.drawing.strokes_for_write(), selection_domain, action);
      }
      changed.store(true, std::memory_order_relaxed);
    }
    else if (stroke_type == bke::greasepencil::StrokeType::Fill) {
      if (const VArray<int> fill_id = *curves.attributes().lookup<int>("fill_id",
                                                                       bke::AttrDomain::Curve))
      {
        IndexMask mask = IndexMask::from_predicate(
            selectable_strokes, memory, [&](const int index) { return fill_id[index] != 0; });
        if (selection_domain == bke::AttrDomain::Point) {
          mask = IndexMask::from_ranges(curves.points_by_curve(), mask, memory);
        }
        ed::curves::select_all(info.drawing.strokes_for_write(), mask, selection_domain, action);
        changed.store(true, std::memory_order_relaxed);
      }
    }
  });

  if (changed) {
    /* Use #ID_RECALC_GEOMETRY instead of #ID_RECALC_SELECT because it is handled as a generic
     * attribute for now. */
    DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
    WM_event_add_notifier(C, NC_GEOM | ND_DATA, &grease_pencil);
  }

  return OPERATOR_FINISHED;
}

static const EnumPropertyItem select_by_stroke_type_items[] = {
    {int(bke::greasepencil::StrokeType::Stroke), "STROKE", 0, "Stroke", ""},
    {int(bke::greasepencil::StrokeType::Fill), "FILL", 0, "Fill", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static void GREASE_PENCIL_OT_select_by_stroke_type(wmOperatorType *ot)
{
  ot->name = "Select By Stroke Type";
  ot->idname = "GREASE_PENCIL_OT_select_by_stroke_type";
  ot->description = "Select/Deselect all strokes or fills";

  ot->exec = grease_pencil_select_by_stroke_type_exec;
  ot->poll = editable_grease_pencil_poll;

  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  rna::StructBuilder srna = ot->srna;
  ot->prop = srna.add_enum("type").label("Type").items(select_by_stroke_type_items).skip_save();

  srna.add_bool("deselect").label("Deselect").description("Unselect strokes").skip_save();
}

}  // namespace ed::greasepencil

bke::AttrDomain ED_grease_pencil_edit_selection_domain_get(const ToolSettings *tool_settings)
{
  switch (tool_settings->gpencil_selectmode_edit) {
    case GP_SELECTMODE_POINT:
      return bke::AttrDomain::Point;
    case GP_SELECTMODE_STROKE:
      return bke::AttrDomain::Curve;
    case GP_SELECTMODE_SEGMENT:
      return bke::AttrDomain::Point;
  }
  return bke::AttrDomain::Point;
}

bke::AttrDomain ED_grease_pencil_sculpt_selection_domain_get(const ToolSettings *tool_settings)
{
  const int selectmode = tool_settings->gpencil_selectmode_sculpt;
  if (selectmode & (GP_SCULPT_MASK_SELECTMODE_POINT | GP_SCULPT_MASK_SELECTMODE_SEGMENT)) {
    return bke::AttrDomain::Point;
  }
  if (selectmode & (GP_SCULPT_MASK_SELECTMODE_STROKE)) {
    return bke::AttrDomain::Curve;
  }
  return bke::AttrDomain::Point;
}

bke::AttrDomain ED_grease_pencil_vertex_selection_domain_get(const ToolSettings *tool_settings)
{
  const int selectmode = tool_settings->gpencil_selectmode_vertex;
  if (selectmode & (GP_VERTEX_MASK_SELECTMODE_POINT | GP_VERTEX_MASK_SELECTMODE_SEGMENT)) {
    return bke::AttrDomain::Point;
  }
  if (selectmode & (GP_VERTEX_MASK_SELECTMODE_STROKE)) {
    return bke::AttrDomain::Curve;
  }
  return bke::AttrDomain::Point;
}

bke::AttrDomain ED_grease_pencil_selection_domain_get(const ToolSettings *tool_settings,
                                                      const Object *object)
{
  if (object->mode & OB_MODE_EDIT) {
    return ED_grease_pencil_edit_selection_domain_get(tool_settings);
  }
  if (object->mode & OB_MODE_SCULPT_GREASE_PENCIL) {
    return ED_grease_pencil_sculpt_selection_domain_get(tool_settings);
  }
  if (object->mode & OB_MODE_VERTEX_GREASE_PENCIL) {
    return ED_grease_pencil_vertex_selection_domain_get(tool_settings);
  }
  if (object->mode & OB_MODE_PAINT_GREASE_PENCIL) {
    /* Always use curve selection in Draw Mode. */
    return bke::AttrDomain::Curve;
  }
  return bke::AttrDomain::Point;
}

bool ED_grease_pencil_any_vertex_mask_selection(const ToolSettings *tool_settings)
{
  const int selectmode = tool_settings->gpencil_selectmode_vertex;
  if (selectmode & (GP_VERTEX_MASK_SELECTMODE_POINT | GP_VERTEX_MASK_SELECTMODE_STROKE |
                    GP_VERTEX_MASK_SELECTMODE_SEGMENT))
  {
    return true;
  }
  return false;
}

bool ED_grease_pencil_edit_segment_selection_enabled(const ToolSettings *tool_settings)
{
  return tool_settings->gpencil_selectmode_edit == GP_SELECTMODE_SEGMENT;
}

bool ED_grease_pencil_sculpt_segment_selection_enabled(const ToolSettings *tool_settings)
{
  return tool_settings->gpencil_selectmode_sculpt & GP_SCULPT_MASK_SELECTMODE_SEGMENT;
}

bool ED_grease_pencil_vertex_segment_selection_enabled(const ToolSettings *tool_settings)
{
  return tool_settings->gpencil_selectmode_vertex & GP_VERTEX_MASK_SELECTMODE_SEGMENT;
}

bool ED_grease_pencil_segment_selection_enabled(const ToolSettings *tool_settings,
                                                const Object *object)
{
  if (object->mode & OB_MODE_EDIT) {
    return ED_grease_pencil_edit_segment_selection_enabled(tool_settings);
  }
  if (object->mode & OB_MODE_SCULPT_GREASE_PENCIL) {
    return ED_grease_pencil_sculpt_segment_selection_enabled(tool_settings);
  }
  if (object->mode & OB_MODE_VERTEX_GREASE_PENCIL) {
    return ED_grease_pencil_vertex_segment_selection_enabled(tool_settings);
  }
  return false;
}

void ED_operatortypes_grease_pencil_select()
{
  using namespace blender::ed::greasepencil;
  WM_operatortype_append(GREASE_PENCIL_OT_select_all);
  WM_operatortype_append(GREASE_PENCIL_OT_select_more);
  WM_operatortype_append(GREASE_PENCIL_OT_select_less);
  WM_operatortype_append(GREASE_PENCIL_OT_select_linked);
  WM_operatortype_append(GREASE_PENCIL_OT_select_linked_pick);
  WM_operatortype_append(GREASE_PENCIL_OT_select_random);
  WM_operatortype_append(GREASE_PENCIL_OT_select_alternate);
  WM_operatortype_append(GREASE_PENCIL_OT_select_similar);
  WM_operatortype_append(GREASE_PENCIL_OT_select_ends);
  WM_operatortype_append(GREASE_PENCIL_OT_select_fill);
  WM_operatortype_append(GREASE_PENCIL_OT_set_selection_mode);
  WM_operatortype_append(GREASE_PENCIL_OT_material_select);
  WM_operatortype_append(GREASE_PENCIL_OT_select_by_stroke_type);
}

}  // namespace blender
