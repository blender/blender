/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup draw
 *
 * \brief Grease Pencil API for render engines
 */

#include "BKE_attribute.hh"
#include "BKE_curves.hh"
#include "BKE_curves_utils.hh"
#include "BKE_grease_pencil.h"
#include "BKE_grease_pencil.hh"
#include "BKE_grease_pencil_fills.hh"
#include "BKE_material.hh"

#include "BLI_array_utils.hh"
#include "BLI_listbase.hh"
#include "BLI_offset_indices.hh"
#include "BLI_task.hh"
#include "BLI_task_size_hints.hh"

#include "DNA_grease_pencil_types.h"
#include "DNA_material_types.h"

#include "DRW_engine.hh"
#include "DRW_render.hh"

#include "ED_curves.hh"
#include "ED_grease_pencil.hh"

#include "GPU_batch.hh"

#include "draw_cache.hh"
#include "draw_cache_impl.hh"

#include "../engines/gpencil/gpencil_defines.hh"
#include "../engines/gpencil/gpencil_shader_shared.hh"

namespace blender::draw {

#define EDIT_CURVES_NURBS_CONTROL_POINT (1u)
#define EDIT_CURVES_BEZIER_HANDLE (1u << 1)
#define EDIT_CURVES_ACTIVE_HANDLE (1u << 2)
/* Bezier curve control point lying on the curve.
 * The one between left and right handles. */
#define EDIT_CURVES_BEZIER_KNOT (1u << 3)
#define EDIT_CURVES_HANDLE_TYPES_SHIFT (4u)

struct GreasePencilBatchCache {
  /** Instancing Data */
  gpu::VertBuf *vbo;
  gpu::VertBuf *vbo_col;
  /** Indices in material order, then stroke order with fill first. */
  gpu::IndexBuf *ibo;
  /** Batches */
  Batch *geom_batch;
  Batch *lines_batch;
  Batch *edit_points;
  Batch *edit_lines;
  Batch *edit_handles;

  /* Crazy-space point positions for original points. */
  gpu::VertBuf *edit_points_pos;
  gpu::VertBuf *edit_points_rad;
  /* Selection of original points. */
  gpu::VertBuf *edit_points_selection;
  /* vflag of original points. */
  gpu::VertBuf *edit_points_vflag;
  /* Indices of visible points. */
  gpu::IndexBuf *edit_points_indices;

  /* Crazy-space point positions for all line points. */
  gpu::VertBuf *edit_line_pos;
  /* Selection of line points. */
  gpu::VertBuf *edit_line_selection;
  /* Indices for lines segments. */
  gpu::IndexBuf *edit_line_indices;

  /* Additional data needed for shader to choose color for each point in edit_points_pos.
   * If first bit is set, then point is NURBS control point. EDIT_CURVES_NURBS_CONTROL_POINT is
   * used to set and test. If second, then point is Bezier handle point. Set and tested with
   * EDIT_CURVES_BEZIER_HANDLE.
   * In Bezier case two handle types of HandleType are also encoded.
   * Byte structure for Bezier knot point (handle middle point):
   * | left handle type | right handle type |      | BEZIER|  NURBS|
   * | 7              6 | 5               4 | 3  2 |     1 |     0 |
   *
   * If it is left or right handle point, then same handle type is repeated in both slots.
   */
  gpu::VertBuf *edit_points_info;

  gpu::IndexBuf *edit_handles_ibo;

  /** Cache is dirty. */
  bool is_dirty;
  /** Last cached frame. */
  int cache_frame;
};

/* -------------------------------------------------------------------- */
/** \name Vertex Formats
 * \{ */

/* MUST match the format below. */
struct GreasePencilStrokeVert {
  /** Position and radius packed in the same attribute. */
  float pos[3], radius;
  /** Material Index, Stroke Index, Point Index, Packed aspect + hardness + rotation. */
  int32_t mat, stroke_id, point_id, packed_asp_hard_rot;
  /** UV and opacity packed in the same attribute. */
  float uv_fill[2], u_stroke, opacity;
};

static const GPUVertFormat *grease_pencil_stroke_format()
{
  static const GPUVertFormat format = []() {
    GPUVertFormat format{};
    GPU_vertformat_attr_add(&format, "pos", gpu::VertAttrType::SFLOAT_32_32_32_32);
    GPU_vertformat_attr_add(&format, "ma", gpu::VertAttrType::SINT_32_32_32_32);
    GPU_vertformat_attr_add(&format, "uv", gpu::VertAttrType::SFLOAT_32_32_32_32);
    return format;
  }();
  return &format;
}

/* MUST match the format below. */
struct GreasePencilColorVert {
  float vcol[4]; /* Vertex color */
  float fcol[4]; /* Fill color */
};

static const GPUVertFormat *grease_pencil_color_format()
{
  static const GPUVertFormat format = []() {
    GPUVertFormat format{};
    GPU_vertformat_attr_add(&format, "col", gpu::VertAttrType::SFLOAT_32_32_32_32);
    GPU_vertformat_attr_add(&format, "fcol", gpu::VertAttrType::SFLOAT_32_32_32_32);
    return format;
  }();
  return &format;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Internal Utilities
 * \{ */

static bool grease_pencil_batch_cache_valid(const GreasePencil &grease_pencil)
{
  BLI_assert(grease_pencil.runtime != nullptr);
  const GreasePencilBatchCache *cache = grease_pencil.runtime->batch_cache;
  return (cache && cache->is_dirty == false &&
          cache->cache_frame == grease_pencil.runtime->eval_frame);
}

static GreasePencilBatchCache *grease_pencil_batch_cache_init(GreasePencil &grease_pencil)
{
  BLI_assert(grease_pencil.runtime != nullptr);
  GreasePencilBatchCache *cache = grease_pencil.runtime->batch_cache;
  if (cache == nullptr) {
    cache = MEM_new<GreasePencilBatchCache>(__func__);
    grease_pencil.runtime->batch_cache = cache;
  }
  else {
    *cache = {};
  }

  cache->is_dirty = false;
  cache->cache_frame = grease_pencil.runtime->eval_frame;

  return cache;
}

static void grease_pencil_batch_cache_clear(GreasePencil &grease_pencil)
{
  BLI_assert(grease_pencil.runtime != nullptr);
  GreasePencilBatchCache *cache = grease_pencil.runtime->batch_cache;
  if (cache == nullptr) {
    return;
  }

  MEM_SAFE_DELETE(cache->geom_batch);
  GPU_VERTBUF_DISCARD_SAFE(cache->vbo);
  GPU_VERTBUF_DISCARD_SAFE(cache->vbo_col);
  GPU_INDEXBUF_DISCARD_SAFE(cache->ibo);

  MEM_SAFE_DELETE(cache->lines_batch);
  MEM_SAFE_DELETE(cache->edit_points);
  MEM_SAFE_DELETE(cache->edit_lines);
  MEM_SAFE_DELETE(cache->edit_handles);

  GPU_VERTBUF_DISCARD_SAFE(cache->edit_points_pos);
  GPU_VERTBUF_DISCARD_SAFE(cache->edit_points_rad);
  GPU_VERTBUF_DISCARD_SAFE(cache->edit_points_selection);
  GPU_VERTBUF_DISCARD_SAFE(cache->edit_points_vflag);
  GPU_INDEXBUF_DISCARD_SAFE(cache->edit_points_indices);
  GPU_VERTBUF_DISCARD_SAFE(cache->edit_points_info);
  GPU_INDEXBUF_DISCARD_SAFE(cache->edit_handles_ibo);

  GPU_VERTBUF_DISCARD_SAFE(cache->edit_line_pos);
  GPU_VERTBUF_DISCARD_SAFE(cache->edit_line_selection);
  GPU_INDEXBUF_DISCARD_SAFE(cache->edit_line_indices);

  cache->is_dirty = true;
}

static GreasePencilBatchCache *grease_pencil_batch_cache_get(GreasePencil &grease_pencil)
{
  BLI_assert(grease_pencil.runtime != nullptr);
  GreasePencilBatchCache *cache = grease_pencil.runtime->batch_cache;
  if (!grease_pencil_batch_cache_valid(grease_pencil)) {
    grease_pencil_batch_cache_clear(grease_pencil);
    return grease_pencil_batch_cache_init(grease_pencil);
  }

  return cache;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Vertex Buffers
 * \{ */

BLI_INLINE int32_t pack_rotation_aspect_hardness_miter(const float rot,
                                                       const float asp,
                                                       const float softness,
                                                       const float miter_angle)
{
  int32_t packed = 0;
  /* Aspect uses 9 bits */
  float asp_normalized = (asp > 1.0f) ? (1.0f / asp) : asp;
  /* Use the default aspect ratio of 1 when the value is outside of the valid range. */
  if (asp_normalized <= 0.0f) {
    asp_normalized = 1.0f;
  }
  packed |= int32_t(unit_float_to_uchar_clamp(asp_normalized));
  /* Store if inverted in the 9th bit. */
  if (asp > 1.0f) {
    packed |= 1 << 8;
  }
  /* Rotation uses 9 bits */
  /* Rotation are in [-90..90] degree range, so we can encode the sign of the angle + the cosine
   * because the cosine will always be positive. */
  packed |= int32_t(unit_float_to_uchar_clamp(cosf(rot))) << 9;
  /* Store sine sign in 9th bit. */
  if (rot < 0.0f) {
    packed |= 1 << 17;
  }
  /* Hardness uses 8 bits */
  packed |= int32_t(unit_float_to_uchar_clamp(1.0f - softness)) << 18;

  /* Miter Angle uses the last 6 bits */
  if (miter_angle <= GP_STROKE_MITER_ANGLE_ROUND) {
    packed |= GP_CORNER_TYPE_ROUND_BITS << 26;
  }
  else if (miter_angle >= GP_STROKE_MITER_ANGLE_BEVEL) {
    packed |= GP_CORNER_TYPE_BEVEL_BITS << 26;
  }
  else {
    const float miter_norm = (miter_angle / M_PI);
    packed |= int32_t(clamp_i(
                  int(miter_norm * GP_CORNER_TYPE_MITER_NUMBER), 1, GP_CORNER_TYPE_MITER_NUMBER))
              << 26;
  }

  return packed;
}

[[maybe_unused]] static bool grease_pencil_batch_cache_is_edit_discarded(
    GreasePencilBatchCache *cache)
{
  return cache->edit_points_pos == nullptr && cache->edit_line_indices == nullptr &&
         cache->edit_points_indices == nullptr && cache->edit_points == nullptr &&
         cache->edit_lines == nullptr;
}

static IndexMask grease_pencil_get_editable_non_nurbs_curves(
    Object &object,
    const bke::greasepencil::Drawing &drawing,
    const int layer_index,
    IndexMaskMemory &memory)
{
  const bke::CurvesGeometry &curves = drawing.strokes();
  const IndexMask editable_strokes = ed::greasepencil::retrieve_editable_strokes(
      object, drawing, layer_index, memory);
  if (!curves.has_curve_with_type(CURVE_TYPE_NURBS)) {
    return editable_strokes;
  }

  const VArray<int8_t> types = curves.curve_types();
  return IndexMask::from_predicate(editable_strokes, memory, [&](const int64_t curve) {
    return types[curve] != CURVE_TYPE_NURBS;
  });
}

static IndexMask grease_pencil_get_visible_non_nurbs_curves(
    Object &object, const bke::greasepencil::Drawing &drawing, IndexMaskMemory &memory)
{
  const bke::CurvesGeometry &curves = drawing.strokes();

  const IndexMask visible_strokes = ed::greasepencil::retrieve_visible_strokes(
      object, drawing, memory);
  if (!curves.has_curve_with_type(CURVE_TYPE_NURBS)) {
    return visible_strokes;
  }

  const VArray<int8_t> types = curves.curve_types();
  return IndexMask::from_predicate(visible_strokes, memory, [&](const int64_t curve) {
    return types[curve] != CURVE_TYPE_NURBS;
  });
}

static void index_buf_add_line_points(const bke::greasepencil::Drawing &drawing,
                                      const IndexMask &curves_mask,
                                      MutableSpan<uint> lines_data,
                                      int *r_drawing_line_index,
                                      int *r_drawing_line_start_offset)
{
  const bke::CurvesGeometry &curves = drawing.strokes();
  const VArray<bool> cyclic = curves.cyclic();
  const OffsetIndices<int> points_by_curve_eval = curves.evaluated_points_by_curve();

  const int offset = *r_drawing_line_start_offset;
  int line_index = *r_drawing_line_index;

  /* Fill line indices. */
  curves_mask.foreach_index([&](const int curve_i) {
    const IndexRange points = points_by_curve_eval[curve_i];
    const bool is_cyclic = cyclic[curve_i];

    for (const int point : points) {
      lines_data[line_index++] = point + offset;
    }

    if (is_cyclic) {
      lines_data[line_index++] = points.first() + offset;
    }

    lines_data[line_index++] = gpu::RESTART_INDEX;
  });

  *r_drawing_line_index = line_index;
  *r_drawing_line_start_offset += curves.evaluated_points_num();
}

static void index_buf_add_points(const bke::greasepencil::Drawing &drawing,
                                 const IndexMask &curves_mask,
                                 MutableSpan<uint> points_data,
                                 int *r_drawing_point_index,
                                 int *r_drawing_start_offset)
{
  const bke::CurvesGeometry &curves = drawing.strokes();
  const OffsetIndices<int> points_by_curve = curves.points_by_curve();

  const int offset = *r_drawing_start_offset;
  int ibo_index = *r_drawing_point_index;

  /* Fill point indices. */
  curves_mask.foreach_index([&](const int curve_i) {
    const IndexRange points = points_by_curve[curve_i];
    for (const int point : points) {
      points_data[ibo_index++] = point + offset;
    }
  });

  *r_drawing_point_index = ibo_index;
  *r_drawing_start_offset += curves.points_num();
}

static IndexMask grease_pencil_get_editable_selected_nurbs_curves(
    Object &object,
    const bke::greasepencil::Drawing &drawing,
    int layer_index,
    IndexMaskMemory &memory)
{
  const bke::CurvesGeometry &curves = drawing.strokes();

  if (!curves.has_curve_with_type(CURVE_TYPE_NURBS)) {
    return IndexMask(0);
  }

  const IndexMask selected_editable_strokes =
      ed::greasepencil::retrieve_editable_and_selected_strokes(
          object, drawing, layer_index, memory);

  return bke::curves::indices_for_type(curves.curve_types(),
                                       curves.curve_type_counts(),
                                       CURVE_TYPE_NURBS,
                                       selected_editable_strokes,
                                       memory);
}

static IndexMask grease_pencil_get_visible_nurbs_curves(Object &object,
                                                        const bke::greasepencil::Drawing &drawing,
                                                        int layer_index,
                                                        IndexMaskMemory &memory)
{
  const bke::CurvesGeometry &curves = drawing.strokes();

  if (!curves.has_curve_with_type(CURVE_TYPE_NURBS)) {
    return IndexMask(0);
  }

  const IndexMask selected_editable_strokes = ed::greasepencil::retrieve_editable_strokes(
      object, drawing, layer_index, memory);

  return bke::curves::indices_for_type(curves.curve_types(),
                                       curves.curve_type_counts(),
                                       CURVE_TYPE_NURBS,
                                       selected_editable_strokes,
                                       memory);
}

static void gather_transformed_positions(const Span<float3> src,
                                         const IndexMask &mask,
                                         const float4x4 &transform,
                                         MutableSpan<float3> dst)
{
  mask.foreach_index_optimized<int>(
      [&](const int i, const int pos) { dst[pos] = math::transform_point(transform, src[i]); },
      exec_mode::grain_size(4096));
}
static void grease_pencil_cache_add_nurbs(const bke::greasepencil::Drawing &drawing,
                                          const IndexMask &nurbs_curves,
                                          const VArray<float> &selected_point,
                                          const float4x4 &layer_space_to_object_space,
                                          MutableSpan<float3> edit_line_points,
                                          MutableSpan<float> edit_line_selection,
                                          int *r_drawing_line_start_offset,
                                          int *r_total_line_ids_num)
{
  if (nurbs_curves.is_empty()) {
    return;
  }

  const bke::CurvesGeometry &curves = drawing.strokes();
  const Span<float3> positions = curves.positions();

  IndexMaskMemory memory;
  const IndexMask nurbs_points = bke::curves::curve_to_point_selection(
      curves.points_by_curve(), nurbs_curves, memory);
  const IndexRange eval_slice = IndexRange(*r_drawing_line_start_offset, nurbs_points.size());

  MutableSpan<float3> positions_eval_slice = edit_line_points.slice(eval_slice);

  gather_transformed_positions(
      positions, nurbs_points, layer_space_to_object_space, positions_eval_slice);

  MutableSpan<float> selection_eval_slice = edit_line_selection.slice(eval_slice);

  array_utils::gather(selected_point, nurbs_points, selection_eval_slice);

  /* Add one point for each NURBS point. */
  *r_drawing_line_start_offset += nurbs_points.size();
  *r_total_line_ids_num += nurbs_points.size();

  /* Add one id for the restart after every NURBS. */
  *r_total_line_ids_num += nurbs_curves.size();
}

static void index_buf_add_nurbs_lines(const bke::greasepencil::Drawing &drawing,
                                      const IndexMask &nurbs_curves,
                                      MutableSpan<uint> lines_data,
                                      int *r_drawing_line_index,
                                      int *r_drawing_line_start_offset)
{
  const bke::CurvesGeometry &curves = drawing.strokes();
  const OffsetIndices<int> points_by_curve = curves.points_by_curve();
  if (nurbs_curves.is_empty()) {
    return;
  }

  int line_index = *r_drawing_line_index;

  /* Add all NURBS points. */
  nurbs_curves.foreach_index([&](const int curve_i) {
    const IndexRange points = points_by_curve[curve_i];

    for (const int point : points.index_range()) {
      lines_data[line_index++] = point + *r_drawing_line_start_offset;
    }

    lines_data[line_index++] = gpu::RESTART_INDEX;

    *r_drawing_line_start_offset += points.size();
  });

  *r_drawing_line_index = line_index;
}

static void grease_pencil_weight_batch_ensure(Object &object,
                                              const GreasePencil &grease_pencil,
                                              const Scene &scene)
{
  using namespace blender::bke::greasepencil;

  constexpr float no_active_weight = 666.0f;

  BLI_assert(grease_pencil.runtime != nullptr);
  GreasePencilBatchCache *cache = grease_pencil.runtime->batch_cache;

  if (cache->edit_points_pos != nullptr) {
    return;
  }

  /* Should be discarded together. */
  BLI_assert(grease_pencil_batch_cache_is_edit_discarded(cache));

  /* Get active vertex group. */
  const bDeformGroup *active_defgroup = static_cast<bDeformGroup *>(BLI_findlink(
      &grease_pencil.vertex_group_names, grease_pencil.vertex_group_active_index - 1));
  const char *active_defgroup_name = (active_defgroup == nullptr) ? "" : active_defgroup->name;

  /* Get the visible drawings. */
  const Vector<ed::greasepencil::DrawingInfo> drawings =
      ed::greasepencil::retrieve_visible_drawings(scene, grease_pencil, false);

  const Span<const Layer *> layers = grease_pencil.layers();

  static const GPUVertFormat format_points_pos = GPU_vertformat_from_attribute(
      "pos", gpu::VertAttrType::SFLOAT_32_32_32);

  static const GPUVertFormat format_points_weight = GPU_vertformat_from_attribute(
      "selection", gpu::VertAttrType::SFLOAT_32);

  static const GPUVertFormat format_edit_line_pos = GPU_vertformat_from_attribute(
      "pos", gpu::VertAttrType::SFLOAT_32_32_32);

  static const GPUVertFormat format_edit_line_selection = GPU_vertformat_from_attribute(
      "selection", gpu::VertAttrType::SFLOAT_32);

  GPUUsageType vbo_flag = GPU_USAGE_STATIC | GPU_USAGE_FLAG_BUFFER_TEXTURE_ONLY;
  cache->edit_points_pos = GPU_vertbuf_create_with_format_ex(format_points_pos, vbo_flag);
  cache->edit_points_selection = GPU_vertbuf_create_with_format_ex(format_points_weight, vbo_flag);
  cache->edit_line_pos = GPU_vertbuf_create_with_format_ex(format_edit_line_pos, vbo_flag);
  cache->edit_line_selection = GPU_vertbuf_create_with_format_ex(format_edit_line_selection,
                                                                 vbo_flag);

  int visible_points_num = 0;
  int total_line_ids_num = 0;
  int total_points_num = 0;
  int total_line_points_num = 0;
  for (const ed::greasepencil::DrawingInfo &info : drawings) {
    const Layer &layer = *layers[info.layer_index];
    const bke::CurvesGeometry &curves = info.drawing.strokes();
    total_line_points_num += curves.evaluated_points_num();

    /* Do not show points for locked layers. */
    if (layer.is_locked()) {
      continue;
    }

    total_points_num += curves.points_num();

    IndexMaskMemory memory;
    const IndexMask nurbs_curves = grease_pencil_get_visible_nurbs_curves(
        object, info.drawing, info.layer_index, memory);
    const IndexMask nurbs_points = bke::curves::curve_to_point_selection(
        curves.points_by_curve(), nurbs_curves, memory);

    /* Add one point for each NURBS point. */
    total_line_points_num += nurbs_points.size();
  }

  if (total_points_num == 0) {
    return;
  }

  GPU_vertbuf_data_alloc(*cache->edit_points_pos, total_points_num);
  GPU_vertbuf_data_alloc(*cache->edit_points_selection, total_points_num);
  GPU_vertbuf_data_alloc(*cache->edit_line_pos, total_line_points_num);
  GPU_vertbuf_data_alloc(*cache->edit_line_selection, total_line_points_num);

  MutableSpan<float3> points_pos = cache->edit_points_pos->data<float3>();
  MutableSpan<float> points_weight = cache->edit_points_selection->data<float>();
  MutableSpan<float3> edit_line_points = cache->edit_line_pos->data<float3>();
  MutableSpan<float> edit_line_weight = cache->edit_line_selection->data<float>();

  int drawing_start_offset = 0;
  int drawing_line_start_offset = 0;
  for (const ed::greasepencil::DrawingInfo &info : drawings) {
    const Layer &layer = *layers[info.layer_index];
    const float4x4 layer_space_to_object_space = layer.to_object_space(object);
    const bke::CurvesGeometry &curves = info.drawing.strokes();
    const OffsetIndices<int> points_by_curve_eval = curves.evaluated_points_by_curve();
    const OffsetIndices<int> points_by_curve = curves.points_by_curve();
    const VArray<bool> cyclic = curves.cyclic();
    IndexMaskMemory memory;

    const IndexMask visible_strokes_for_points = ed::greasepencil::retrieve_editable_strokes(
        object, info.drawing, info.layer_index, memory);
    const IndexMask visible_strokes_for_lines = grease_pencil_get_visible_non_nurbs_curves(
        object, info.drawing, memory);

    const IndexRange points(drawing_start_offset, curves.points_num());
    const IndexRange points_eval(drawing_line_start_offset, curves.evaluated_points_num());

    math::transform_points(curves.evaluated_positions(),
                           layer_space_to_object_space,
                           edit_line_points.slice(points_eval));

    drawing_line_start_offset += curves.evaluated_points_num();

    /* Add one id for the restart after every curve. */
    total_line_ids_num += visible_strokes_for_lines.size();
    /* Add one id for every non-cyclic segment. */
    total_line_ids_num += offset_indices::sum_group_sizes(points_by_curve_eval,
                                                          visible_strokes_for_lines);
    /* Add one id for the last segment of every cyclic curve. */
    total_line_ids_num += array_utils::count_booleans(curves.cyclic(), visible_strokes_for_lines);

    /* Get vertex weights of the active vertex group in this drawing. */
    const VArray<float> weights = *curves.attributes().lookup_or_default<float>(
        active_defgroup_name, bke::AttrDomain::Point, no_active_weight);

    MutableSpan<float> line_weights_slice = edit_line_weight.slice(points_eval);

    /* Poly curves evaluated points match the curve points, no need to interpolate. */
    if (curves.is_single_type(CURVE_TYPE_POLY)) {
      array_utils::copy(weights, line_weights_slice);
    }
    else {
      Array<float> weights_array(curves.points_num());
      array_utils::copy(weights, weights_array.as_mutable_span());
      if (curves.has_curve_with_type(CURVE_TYPE_CATMULL_ROM)) {
        /* Interpolated attributes from Catmull Rom can go outside of the original range.
         * So clamp the weight to ensure the range. Interpolate to a separate array first, since
         * the vertex buffer data should not be read. */
        Array<float> weights_eval(line_weights_slice.size());
        curves.interpolate_to_evaluated(weights_array.as_span(), weights_eval.as_mutable_span());
        for (const int point : weights_eval.index_range()) {
          const float weight = weights_eval[point];
          line_weights_slice[point] = weight == no_active_weight ? weight :
                                                                   math::clamp(weight, 0.0f, 1.0f);
        }
      }
      else {
        curves.interpolate_to_evaluated(weights_array.as_span(), line_weights_slice);
      }
    }

    /* Do not show points for locked layers. */
    if (layer.is_locked()) {
      continue;
    }

    math::transform_points(
        curves.positions(), layer_space_to_object_space, points_pos.slice(points));
    MutableSpan<float> weights_slice = points_weight.slice(points);
    array_utils::copy(weights, weights_slice);

    drawing_start_offset += curves.points_num();

    const IndexMask nurbs_curves = grease_pencil_get_visible_nurbs_curves(
        object, info.drawing, info.layer_index, memory);
    grease_pencil_cache_add_nurbs(info.drawing,
                                  nurbs_curves,
                                  weights,
                                  layer_space_to_object_space,
                                  edit_line_points,
                                  edit_line_weight,
                                  &drawing_line_start_offset,
                                  &total_line_ids_num);

    const int drawing_visible_points_num = offset_indices::sum_group_sizes(
        points_by_curve, visible_strokes_for_points);
    visible_points_num += drawing_visible_points_num;
  }

  GPUIndexBufBuilder lines_builder;
  GPU_indexbuf_init_ex(&lines_builder, GPU_PRIM_LINE_STRIP, total_line_ids_num, total_points_num);
  MutableSpan<uint> lines_data = GPU_indexbuf_get_data(&lines_builder);
  int lines_ibo_index = 0;

  GPUIndexBufBuilder points_builder;
  GPU_indexbuf_init(&points_builder, GPU_PRIM_POINTS, visible_points_num, total_points_num);
  MutableSpan<uint> points_data = GPU_indexbuf_get_data(&points_builder);
  int points_ibo_index = 0;

  /* Fill point index buffer with data. */
  drawing_start_offset = 0;
  drawing_line_start_offset = 0;
  for (const ed::greasepencil::DrawingInfo &info : drawings) {
    const Layer &layer = *layers[info.layer_index];
    IndexMaskMemory memory;

    const IndexMask visible_strokes_for_lines = grease_pencil_get_visible_non_nurbs_curves(
        object, info.drawing, memory);
    const IndexMask visible_strokes_for_points = ed::greasepencil::retrieve_editable_strokes(
        object, info.drawing, info.layer_index, memory);

    index_buf_add_line_points(info.drawing,
                              visible_strokes_for_lines,
                              lines_data,
                              &lines_ibo_index,
                              &drawing_line_start_offset);

    /* Do not show points for locked layers. */
    if (layer.is_locked()) {
      continue;
    }

    const IndexMask nurbs_curves = grease_pencil_get_visible_nurbs_curves(
        object, info.drawing, info.layer_index, memory);
    index_buf_add_nurbs_lines(
        info.drawing, nurbs_curves, lines_data, &lines_ibo_index, &drawing_line_start_offset);
    index_buf_add_points(info.drawing,
                         visible_strokes_for_points,
                         points_data,
                         &points_ibo_index,
                         &drawing_start_offset);
  }

  cache->edit_line_indices = GPU_indexbuf_build_ex(&lines_builder, 0, INT_MAX, true);
  cache->edit_points_indices = GPU_indexbuf_build_ex(&points_builder, 0, INT_MAX, false);

  /* Create the batches. */
  cache->edit_points = MEM_new<Batch>(
      __func__,
      GPU_batch_create(GPU_PRIM_POINTS, cache->edit_points_pos, cache->edit_points_indices));
  GPU_batch_vertbuf_add(cache->edit_points->gpu_batch(), cache->edit_points_selection, false);

  cache->edit_lines = MEM_new<Batch>(
      __func__,
      GPU_batch_create(GPU_PRIM_LINE_STRIP, cache->edit_line_pos, cache->edit_line_indices));
  GPU_batch_vertbuf_add(cache->edit_lines->gpu_batch(), cache->edit_line_selection, false);

  /* Allow creation of buffer texture. */
  GPU_vertbuf_use(cache->edit_points_pos);
  GPU_vertbuf_use(cache->edit_points_selection);
  GPU_vertbuf_use(cache->edit_line_pos);
  GPU_vertbuf_use(cache->edit_line_selection);

  cache->is_dirty = false;
}

static void index_buf_add_bezier_handle_lines(const IndexMask bezier_points,
                                              const int all_points,
                                              MutableSpan<uint2> handle_lines,
                                              int *r_drawing_line_index,
                                              const int *r_drawing_line_start_offset)
{
  if (bezier_points.is_empty()) {
    return;
  }

  const int offset = *r_drawing_line_start_offset;
  int line_index = *r_drawing_line_index;

  /* Add all bezier handle lines. */
  bezier_points.foreach_index([&](const int point_i, const int pos) {
    handle_lines[line_index++] = uint2(offset + all_points + pos + bezier_points.size() * 0,
                                       offset + point_i);
    handle_lines[line_index++] = uint2(offset + all_points + pos + bezier_points.size() * 1,
                                       offset + point_i);
  });

  *r_drawing_line_index = line_index;
}

static uint32_t bezier_data_value(int8_t handle_type, bool is_active)
{
  return (handle_type << EDIT_CURVES_HANDLE_TYPES_SHIFT) | EDIT_CURVES_BEZIER_HANDLE |
         (is_active ? EDIT_CURVES_ACTIVE_HANDLE : 0);
}

static void index_buf_add_bezier_line_points(const IndexMask bezier_points,
                                             MutableSpan<uint> points_data,
                                             int *r_drawing_point_index,
                                             int *r_drawing_start_offset)
{
  if (bezier_points.is_empty()) {
    return;
  }

  const int offset = *r_drawing_start_offset;
  int ibo_index = *r_drawing_point_index;

  /* Add all bezier points. */
  for (const int point : IndexRange(bezier_points.size() * 2)) {
    points_data[ibo_index++] = point + offset;
  }

  *r_drawing_point_index = ibo_index;
  *r_drawing_start_offset += bezier_points.size() * 2;
}

/* Still use legacy vflag for GPv3 for now due to common shader defines. */
#define GREASE_PENCIL_EDIT_POINT_SELECTED (1 << 0)
#define GREASE_PENCIL_EDIT_STROKE_SELECTED (1 << 1)
#define GREASE_PENCIL_EDIT_MULTIFRAME (1 << 2)
#define GREASE_PENCIL_EDIT_STROKE_START (1 << 3)
#define GREASE_PENCIL_EDIT_STROKE_END (1 << 4)
#define GREASE_PENCIL_EDIT_POINT_DIMMED (1 << 5)

static void grease_pencil_edit_batch_ensure(Object &object,
                                            const GreasePencil &grease_pencil,
                                            const Scene &scene)
{
  using namespace blender::bke::greasepencil;
  BLI_assert(grease_pencil.runtime != nullptr);
  GreasePencilBatchCache *cache = grease_pencil.runtime->batch_cache;

  if (cache->edit_points_pos != nullptr) {
    return;
  }

  /* Should be discarded together. */
  BLI_assert(grease_pencil_batch_cache_is_edit_discarded(cache));

  /* Get the visible drawings. */
  const Vector<ed::greasepencil::DrawingInfo> drawings =
      ed::greasepencil::retrieve_visible_drawings(scene, grease_pencil, false);

  const Span<const Layer *> layers = grease_pencil.layers();

  static const GPUVertFormat format_edit_points_pos = GPU_vertformat_from_attribute(
      "pos", gpu::VertAttrType::SFLOAT_32_32_32);

  static const GPUVertFormat format_edit_points_rad = GPU_vertformat_from_attribute(
      "rad", gpu::VertAttrType::SFLOAT_32);

  static const GPUVertFormat format_edit_line_pos = GPU_vertformat_from_attribute(
      "pos", gpu::VertAttrType::SFLOAT_32_32_32);

  static const GPUVertFormat format_edit_points_selection = GPU_vertformat_from_attribute(
      "selection", gpu::VertAttrType::SFLOAT_32);

  static const GPUVertFormat format_edit_points_vflag = GPU_vertformat_from_attribute(
      "vflag", gpu::VertAttrType::UINT_32);

  static const GPUVertFormat format_edit_line_selection = GPU_vertformat_from_attribute(
      "selection", gpu::VertAttrType::SFLOAT_32);

  static const GPUVertFormat format_edit_points_info = GPU_vertformat_from_attribute(
      "data", gpu::VertAttrType::UINT_32);

  GPUUsageType vbo_flag = GPU_USAGE_STATIC | GPU_USAGE_FLAG_BUFFER_TEXTURE_ONLY;
  cache->edit_points_pos = GPU_vertbuf_create_with_format_ex(format_edit_points_pos, vbo_flag);
  cache->edit_points_rad = GPU_vertbuf_create_with_format_ex(format_edit_points_rad, vbo_flag);
  cache->edit_points_selection = GPU_vertbuf_create_with_format_ex(format_edit_points_selection,
                                                                   vbo_flag);
  cache->edit_points_vflag = GPU_vertbuf_create_with_format_ex(format_edit_points_vflag, vbo_flag);
  cache->edit_line_pos = GPU_vertbuf_create_with_format_ex(format_edit_line_pos, vbo_flag);
  cache->edit_line_selection = GPU_vertbuf_create_with_format_ex(format_edit_line_selection,
                                                                 vbo_flag);
  cache->edit_points_info = GPU_vertbuf_create_with_format_ex(format_edit_points_info, vbo_flag);

  int total_points_num = 0;
  for (const ed::greasepencil::DrawingInfo &info : drawings) {
    const Layer &layer = *layers[info.layer_index];
    /* Do not show points for locked layers. */
    if (layer.is_locked()) {
      continue;
    }

    const bke::CurvesGeometry &curves = info.drawing.strokes();
    total_points_num += curves.points_num();
  }

  int total_line_points_num = 0;
  for (const ed::greasepencil::DrawingInfo &info : drawings) {
    const bke::CurvesGeometry &curves = info.drawing.strokes();
    total_line_points_num += curves.evaluated_points_num();
  }

  int total_bezier_point_num = 0;
  for (const ed::greasepencil::DrawingInfo &info : drawings) {
    IndexMaskMemory memory;
    const IndexMask bezier_points = ed::greasepencil::retrieve_visible_bezier_handle_points(
        object, info.drawing, info.layer_index, CURVE_HANDLE_ALL, memory);

    total_bezier_point_num += bezier_points.size();
  }

  for (const ed::greasepencil::DrawingInfo &info : drawings) {
    const bke::CurvesGeometry &curves = info.drawing.strokes();

    IndexMaskMemory memory;
    const IndexMask nurbs_curves = grease_pencil_get_editable_selected_nurbs_curves(
        object, info.drawing, info.layer_index, memory);
    const IndexMask nurbs_points = bke::curves::curve_to_point_selection(
        curves.points_by_curve(), nurbs_curves, memory);

    /* Add one point for each NURBS point. */
    total_line_points_num += nurbs_points.size();
  }

  /* Add two for each bezier point, (one left, one right). */
  total_points_num += total_bezier_point_num * 2;

  if (total_points_num == 0) {
    return;
  }

  GPU_vertbuf_data_alloc(*cache->edit_points_pos, total_points_num);
  GPU_vertbuf_data_alloc(*cache->edit_points_rad, total_points_num);
  GPU_vertbuf_data_alloc(*cache->edit_points_selection, total_points_num);
  GPU_vertbuf_data_alloc(*cache->edit_points_vflag, total_points_num);
  GPU_vertbuf_data_alloc(*cache->edit_line_pos, total_line_points_num);
  GPU_vertbuf_data_alloc(*cache->edit_line_selection, total_line_points_num);
  GPU_vertbuf_data_alloc(*cache->edit_points_info, total_points_num);

  MutableSpan<float3> edit_points = cache->edit_points_pos->data<float3>();
  MutableSpan<float> edit_rad = cache->edit_points_rad->data<float>();
  MutableSpan<float> edit_points_selection = cache->edit_points_selection->data<float>();
  MutableSpan<uint32_t> edit_points_vflag = cache->edit_points_vflag->data<uint32_t>();
  MutableSpan<float3> edit_line_points = cache->edit_line_pos->data<float3>();
  MutableSpan<float> edit_line_selection = cache->edit_line_selection->data<float>();
  MutableSpan<uint32_t> edit_points_info = cache->edit_points_info->data<uint32_t>();
  edit_points_selection.fill(0.0f);
  edit_points_vflag.fill(0);
  edit_points_info.fill(0);
  edit_line_selection.fill(0.0f);
  edit_rad.fill(0.0f);

  int visible_points_num = 0;
  int total_line_ids_num = 0;
  int total_bezier_num = 0;
  int drawing_start_offset = 0;
  int drawing_line_start_offset = 0;
  for (const ed::greasepencil::DrawingInfo &info : drawings) {
    const Layer &layer = *layers[info.layer_index];
    const float4x4 layer_space_to_object_space = layer.to_object_space(object);
    const bke::CurvesGeometry &curves = info.drawing.strokes();
    const OffsetIndices<int> points_by_curve_eval = curves.evaluated_points_by_curve();
    const OffsetIndices<int> points_by_curve = curves.points_by_curve();

    const VArraySpan<float> radii = curves.radius();

    IndexMaskMemory memory;
    const IndexMask visible_strokes_for_lines = grease_pencil_get_editable_non_nurbs_curves(
        object, info.drawing, info.layer_index, memory);

    const IndexRange points(drawing_start_offset, curves.points_num());
    const IndexRange points_eval(drawing_line_start_offset, curves.evaluated_points_num());

    if (!layer.is_locked()) {
      math::transform_points(
          curves.positions(), layer_space_to_object_space, edit_points.slice(points));
      edit_rad.slice(points).copy_from(radii);
    }

    math::transform_points(curves.evaluated_positions(),
                           layer_space_to_object_space,
                           edit_line_points.slice(points_eval));

    /* Do not show selection for locked layers. */
    if (!layer.is_locked()) {

      /* Flag the start and end points. */
      for (const int curve_i : curves.curves_range()) {
        const IndexRange sub_points = points_by_curve[curve_i].shift(drawing_start_offset);
        /* Assign rather than combine flags, the vertex buffer data should not be read. */
        if (sub_points.size() == 1) {
          edit_points_vflag[sub_points.first()] = GREASE_PENCIL_EDIT_STROKE_START |
                                                  GREASE_PENCIL_EDIT_STROKE_END;
        }
        else {
          edit_points_vflag[sub_points.first()] = GREASE_PENCIL_EDIT_STROKE_START;
          edit_points_vflag[sub_points.last()] = GREASE_PENCIL_EDIT_STROKE_END;
        }
      }

      const IndexMask selected_editable_points =
          ed::greasepencil::retrieve_editable_and_selected_points(
              object, info.drawing, info.layer_index, memory);

      MutableSpan<float> selection_slice = edit_points_selection.slice(points);
      index_mask::masked_fill(selection_slice, 1.0f, selected_editable_points);

      const IndexMask selected_editable_points_with_bezier =
          ed::greasepencil::retrieve_editable_and_all_selected_points(
              object, info.drawing, info.layer_index, CURVE_HANDLE_ALL, memory);

      MutableSpan<float> line_selection_slice = edit_line_selection.slice(points_eval);

      /* Poly curves evaluated points match the curve points, no need to interpolate. */
      if (curves.is_single_type(CURVE_TYPE_POLY)) {
        index_mask::masked_fill(line_selection_slice, 1.0f, selected_editable_points_with_bezier);
      }
      else {
        Array<float> selected_points(curves.points_num(), 0.0f);
        index_mask::masked_fill(
            selected_points.as_mutable_span(), 1.0f, selected_editable_points_with_bezier);
        curves.interpolate_to_evaluated(selected_points.as_span(), line_selection_slice);
      }
    }

    drawing_line_start_offset += curves.evaluated_points_num();

    /* Add one id for the restart after every curve. */
    total_line_ids_num += visible_strokes_for_lines.size();
    /* Add one id for every non-cyclic segment. */
    total_line_ids_num += offset_indices::sum_group_sizes(points_by_curve_eval,
                                                          visible_strokes_for_lines);
    /* Add one id for the last segment of every cyclic curve. */
    total_line_ids_num += array_utils::count_booleans(curves.cyclic(), visible_strokes_for_lines);

    /* Do not show points for locked layers. */
    if (layer.is_locked()) {
      continue;
    }

    drawing_start_offset += curves.points_num();
    const IndexMask selected_editable_strokes =
        ed::greasepencil::retrieve_editable_and_selected_strokes(
            object, info.drawing, info.layer_index, memory);

    const IndexMask selected_editable_fill_strokes = bke::greasepencil::selected_mask_to_fills(
        selected_editable_strokes, curves, bke::AttrDomain::Curve, memory);

    /* Add one id for every point in a selected curve. */
    visible_points_num += offset_indices::sum_group_sizes(points_by_curve,
                                                          selected_editable_fill_strokes);

    const VArray<float> selected_point = *curves.attributes().lookup_or_default<float>(
        ".selection", bke::AttrDomain::Point, true);

    const IndexMask nurbs_curves = grease_pencil_get_editable_selected_nurbs_curves(
        object, info.drawing, info.layer_index, memory);
    grease_pencil_cache_add_nurbs(info.drawing,
                                  nurbs_curves,
                                  selected_point,
                                  layer_space_to_object_space,
                                  edit_line_points,
                                  edit_line_selection,
                                  &drawing_line_start_offset,
                                  &total_line_ids_num);

    const IndexMask bezier_points = ed::greasepencil::retrieve_visible_bezier_handle_points(
        object, info.drawing, info.layer_index, CURVE_HANDLE_ALL, memory);
    if (bezier_points.is_empty()) {
      continue;
    }

    const IndexRange left_slice = IndexRange(drawing_start_offset, bezier_points.size());
    const IndexRange right_slice = IndexRange(drawing_start_offset + bezier_points.size(),
                                              bezier_points.size());

    MutableSpan<float3> positions_slice_left = edit_points.slice(left_slice);
    MutableSpan<float3> positions_slice_right = edit_points.slice(right_slice);

    MutableSpan<float> radius_slice_left = edit_rad.slice(left_slice);
    MutableSpan<float> radius_slice_right = edit_rad.slice(right_slice);

    if (const std::optional<Span<float3>> handles_left = curves.handle_positions_left()) {
      gather_transformed_positions(
          *handles_left, bezier_points, layer_space_to_object_space, positions_slice_left);
    }
    else {
      positions_slice_left.fill(float3(0.0f));
    }
    if (const std::optional<Span<float3>> handles_right = curves.handle_positions_right()) {
      gather_transformed_positions(
          *handles_right, bezier_points, layer_space_to_object_space, positions_slice_right);
    }
    else {
      positions_slice_right.fill(float3(0.0f));
    }

    const VArray<float> selected_left = *curves.attributes().lookup_or_default<float>(
        ".selection_handle_left", bke::AttrDomain::Point, true);
    const VArray<float> selected_right = *curves.attributes().lookup_or_default<float>(
        ".selection_handle_right", bke::AttrDomain::Point, true);

    MutableSpan<float> selection_slice_left = edit_points_selection.slice(left_slice);
    MutableSpan<float> selection_slice_right = edit_points_selection.slice(right_slice);
    array_utils::gather(selected_left, bezier_points, selection_slice_left);
    array_utils::gather(selected_right, bezier_points, selection_slice_right);

    const VArray<int8_t> types_left = curves.handle_types_left();
    const VArray<int8_t> types_right = curves.handle_types_right();

    bezier_points.foreach_index([&](const int point_i, const int pos) {
      const bool selected = selected_point[point_i] || selected_left[point_i] ||
                            selected_right[point_i];
      edit_points_info.slice(left_slice)[pos] = bezier_data_value(types_left[point_i], selected);
      edit_points_info.slice(right_slice)[pos] = bezier_data_value(types_right[point_i], selected);

      radius_slice_left[pos] = radii[point_i];
      radius_slice_right[pos] = radii[point_i];

      edit_points_info.slice(points)[point_i] = EDIT_CURVES_BEZIER_KNOT;
    });

    /* Add two for each bezier point, (one left, one right). */
    visible_points_num += bezier_points.size() * 2;
    drawing_start_offset += bezier_points.size() * 2;

    total_bezier_num += bezier_points.size();
  }

  GPUIndexBufBuilder lines_builder;
  GPU_indexbuf_init_ex(
      &lines_builder, GPU_PRIM_LINE_STRIP, total_line_ids_num, total_line_points_num);
  MutableSpan<uint> lines_data = GPU_indexbuf_get_data(&lines_builder);
  int lines_ibo_index = 0;

  GPUIndexBufBuilder points_builder;
  GPU_indexbuf_init(&points_builder, GPU_PRIM_POINTS, visible_points_num, total_points_num);
  MutableSpan<uint> points_data = GPU_indexbuf_get_data(&points_builder);
  int points_ibo_index = 0;

  GPUIndexBufBuilder handles_builder;
  GPU_indexbuf_init(&handles_builder, GPU_PRIM_LINES, total_bezier_num * 2, total_points_num);
  MutableSpan<uint2> handle_lines = GPU_indexbuf_get_data(&handles_builder).cast<uint2>();

  int handle_lines_id = 0;
  /* Fill line index and point index buffers with data. */
  drawing_start_offset = 0;
  drawing_line_start_offset = 0;
  for (const ed::greasepencil::DrawingInfo &info : drawings) {
    const Layer *layer = layers[info.layer_index];
    IndexMaskMemory memory;

    const IndexMask visible_strokes_for_lines = grease_pencil_get_editable_non_nurbs_curves(
        object, info.drawing, info.layer_index, memory);

    index_buf_add_line_points(info.drawing,
                              visible_strokes_for_lines,
                              lines_data,
                              &lines_ibo_index,
                              &drawing_line_start_offset);

    if (!layer->is_locked()) {
      const IndexMask bezier_points = ed::greasepencil::retrieve_visible_bezier_handle_points(
          object, info.drawing, info.layer_index, CURVE_HANDLE_ALL, memory);
      const IndexMask selected_editable_strokes =
          ed::greasepencil::retrieve_editable_and_selected_strokes(
              object, info.drawing, info.layer_index, memory);
      const IndexMask nurbs_curves = grease_pencil_get_editable_selected_nurbs_curves(
          object, info.drawing, info.layer_index, memory);
      const IndexMask selected_editable_fill_strokes = bke::greasepencil::selected_mask_to_fills(
          selected_editable_strokes, info.drawing.strokes(), bke::AttrDomain::Curve, memory);

      index_buf_add_nurbs_lines(
          info.drawing, nurbs_curves, lines_data, &lines_ibo_index, &drawing_line_start_offset);
      index_buf_add_bezier_handle_lines(bezier_points,
                                        info.drawing.strokes().points_num(),
                                        handle_lines,
                                        &handle_lines_id,
                                        &drawing_start_offset);
      index_buf_add_points(info.drawing,
                           selected_editable_fill_strokes,
                           points_data,
                           &points_ibo_index,
                           &drawing_start_offset);
      index_buf_add_bezier_line_points(
          bezier_points, points_data, &points_ibo_index, &drawing_start_offset);
    }
  }

  cache->edit_line_indices = GPU_indexbuf_build_ex(&lines_builder, 0, INT_MAX, true);
  cache->edit_points_indices = GPU_indexbuf_build_ex(&points_builder, 0, INT_MAX, false);
  cache->edit_handles_ibo = GPU_indexbuf_build_ex(&handles_builder, 0, INT_MAX, false);

  /* Create the batches */
  cache->edit_points = MEM_new<Batch>(
      __func__,
      GPU_batch_create(GPU_PRIM_POINTS, cache->edit_points_pos, cache->edit_points_indices));
  GPU_batch_vertbuf_add(cache->edit_points->gpu_batch(), cache->edit_points_selection, false);
  GPU_batch_vertbuf_add(cache->edit_points->gpu_batch(), cache->edit_points_vflag, false);
  GPU_batch_vertbuf_add(cache->edit_points->gpu_batch(), cache->edit_points_info, false);

  cache->edit_lines = MEM_new<Batch>(
      __func__,
      GPU_batch_create(GPU_PRIM_LINE_STRIP, cache->edit_line_pos, cache->edit_line_indices));
  GPU_batch_vertbuf_add(cache->edit_lines->gpu_batch(), cache->edit_line_selection, false);

  cache->edit_handles = MEM_new<Batch>(
      __func__, GPU_batch_create(GPU_PRIM_LINES, cache->edit_points_pos, cache->edit_handles_ibo));
  GPU_batch_vertbuf_add(cache->edit_handles->gpu_batch(), cache->edit_points_info, false);
  GPU_batch_vertbuf_add(cache->edit_handles->gpu_batch(), cache->edit_points_rad, false);
  GPU_batch_vertbuf_add(cache->edit_handles->gpu_batch(), cache->edit_points_selection, false);

  /* Allow creation of buffer texture. */
  GPU_vertbuf_use(cache->edit_points_pos);
  GPU_vertbuf_use(cache->edit_line_pos);
  GPU_vertbuf_use(cache->edit_points_selection);
  GPU_vertbuf_use(cache->edit_line_selection);
  GPU_vertbuf_use(cache->edit_points_vflag);
  GPU_vertbuf_use(cache->edit_points_info);

  cache->is_dirty = false;
}

template<typename T>
static VArray<T> attribute_interpolate(const VArray<T> &input, const bke::CurvesGeometry &curves)
{
  if (curves.is_single_type(CURVE_TYPE_POLY)) {
    return input;
  }

  Array<T> out(curves.evaluated_points_num());
  curves.interpolate_to_evaluated(VArraySpan(input), out.as_mutable_span());
  return VArray<T>::from_container(std::move(out));
};

static VArray<float> interpolate_corners(const bke::CurvesGeometry &curves)
{
  const VArray<float> miter_angles = *curves.attributes().lookup_or_default<float>(
      "miter_angle", bke::AttrDomain::Point, GP_STROKE_MITER_ANGLE_ROUND);

  if (curves.is_single_type(CURVE_TYPE_POLY)) {
    return miter_angles;
  }

  if (miter_angles.is_single() &&
      miter_angles.get_internal_single() == GP_STROKE_MITER_ANGLE_ROUND)
  {
    return VArray<float>::from_single(GP_STROKE_MITER_ANGLE_ROUND, curves.evaluated_points_num());
  }

  /* Default all the evaluated points to be round.
   * This is done so that the added points look as smooth as possible. */
  Array<float> eval_corners(curves.evaluated_points_num(), GP_STROKE_MITER_ANGLE_ROUND);

  const VArray<int8_t> types = curves.curve_types();
  const OffsetIndices<int> points_by_curve = curves.points_by_curve();
  const OffsetIndices<int> evaluated_points_by_curve = curves.evaluated_points_by_curve();
  const Span<int> bezier_offsets = curves.bezier_evaluated_offsets();

  threading::parallel_for(curves.curves_range(), 128, [&](IndexRange range) {
    for (const int curve_i : range) {
      const IndexRange eval_points = evaluated_points_by_curve[curve_i];
      const IndexRange points = points_by_curve[curve_i];
      MutableSpan<float> eval_corners_range = eval_corners.as_mutable_span().slice(eval_points);

      switch (types[curve_i]) {
        case CURVE_TYPE_POLY:
          for (const int i : points.index_range()) {
            eval_corners_range[i] = miter_angles[points[i]];
          }
          break;
        case CURVE_TYPE_BEZIER: {
          const Span<int> offsets = bke::curves::bezier::evaluated_offsets_for_curve(
              bezier_offsets, points_by_curve, curve_i);
          for (const int i : points.index_range()) {
            eval_corners_range[offsets[i]] = miter_angles[points[i]];
          }
          break;
        }
        case CURVE_TYPE_NURBS:
        case CURVE_TYPE_CATMULL_ROM: {
          /* NURBS and Catmull-Rom are continuous and don't have corners. */
          break;
        }
      }
    }
  });
  return VArray<float>::from_container(std::move(eval_corners));
}

/**
 * Calculate the number of radii that can fit within a segment. (including fractional part)
 *
 * For tapered segments the radii are calculated such that they tangentially touch the segment's
 * taper and each other.
 */
static float segment_radius_length(const float l, const float r1, const float r2)
{
  const float a = r2 - r1;

  /* Avoid division by zero. */
  if (r1 <= 0.0f || l <= 0.0f || l == a) {
    return 0.0f;
  }

  /* If the two radii are close to being the same, calculate as if they were. */
  if (abs(a) < 0.001f * l) {
    return l / r1;
  }

  const float E = (l + a) / (l - a);
  const float E_i = a / r1 + 1.0f;

  /* Return zero if one dot is inside the other. */
  if (E <= 0.0f || E_i <= 0.0f) {
    return 0.0f;
  }

  return 2.0f * log(E_i) / log(E);
}

static Array<float> get_radii_lengths(const Span<float> lengths,
                                      const VArray<float> &radii,
                                      const IndexRange &points)
{
  Array<float> radii_lengths(lengths.size());

  float radii_length = 0.0f;
  for (const int i : lengths.index_range()) {
    const float l = lengths[i] - (i > 0 ? lengths[i - 1] : 0.0f);
    const float r1 = radii[points[i]];
    const float r2 = radii[points[(i + 1) % points.size()]];
    radii_length += segment_radius_length(l, r1, r2);
    radii_lengths[i] = radii_length;
  }

  return radii_lengths;
}

static void grease_pencil_geom_batch_ensure(Object &object,
                                            const GreasePencil &grease_pencil,
                                            const Scene &scene)
{
  using namespace blender::bke::greasepencil;
  BLI_assert(grease_pencil.runtime != nullptr);
  GreasePencilBatchCache *cache = grease_pencil.runtime->batch_cache;

  if (cache->vbo != nullptr) {
    return;
  }

  /* Should be discarded together. */
  BLI_assert(cache->vbo == nullptr && cache->ibo == nullptr);
  BLI_assert(cache->geom_batch == nullptr);

  /* Get the visible drawings. */
  const Vector<ed::greasepencil::DrawingInfo> drawings =
      ed::greasepencil::retrieve_visible_drawings(scene, grease_pencil, true);

  /* First, count how many vertices and triangles are needed for the whole object. Also record the
   * offsets into the curves for the vertices. */
  int total_verts_num = 0;
  int total_triangles_num = 0;
  Vector<Array<int>> verts_start_offsets_per_visible_drawing;
  for (const ed::greasepencil::DrawingInfo &info : drawings) {
    const bke::CurvesGeometry &curves = info.drawing.strokes();
    const OffsetIndices<int> points_by_curve = curves.evaluated_points_by_curve();
    const VArray<bool> cyclic = curves.cyclic();
    IndexMaskMemory memory;
    const IndexMask visible_fills = ed::greasepencil::retrieve_visible_fills(
        object, info.drawing, memory);
    const IndexMask visible_strokes = ed::greasepencil::retrieve_visible_strokes(
        object, info.drawing, memory);
    const std::optional<GroupedSpan<int3>> triangles = info.drawing.triangles();
    const GroupedSpan<float3> intersection_points = info.drawing.intersection_points();

    Array<int> verts_start_offsets(curves.curves_num() + 1, 0);

    int num_cyclic = 0;
    int num_points = 0;

    total_triangles_num += triangles ?
                               offset_indices::sum_group_sizes(triangles->offsets, visible_fills) :
                               0;

    /* Calculate the vertex offsets for all the visible curves. */
    visible_strokes.foreach_index([&](const int curve_i) {
      IndexRange points = points_by_curve[curve_i];
      const bool is_cyclic = cyclic[curve_i] && (points.size() > 2);

      if (is_cyclic) {
        num_cyclic++;
      }

      verts_start_offsets[curve_i] = total_verts_num;
      /* One vertex is stored before and after as padding. */
      total_verts_num += 1 + points.size() + 1;
      /* Cyclic strokes have one extra vertex. */
      total_verts_num += (is_cyclic ? 1 : 0);
      num_points += points.size();
    });

    verts_start_offsets.last() = total_verts_num;

    for (const int fill_index : intersection_points.index_range()) {
      const Span<float3> inter_points = intersection_points[fill_index];

      total_verts_num += inter_points.size();
    }

    total_triangles_num += (num_points + num_cyclic) * 2;

    verts_start_offsets_per_visible_drawing.append(std::move(verts_start_offsets));
  }

  GPUUsageType vbo_flag = GPU_USAGE_STATIC | GPU_USAGE_FLAG_BUFFER_TEXTURE_ONLY;
  /* Create VBOs. */
  const GPUVertFormat *format = grease_pencil_stroke_format();
  const GPUVertFormat *format_col = grease_pencil_color_format();
  cache->vbo = GPU_vertbuf_create_with_format_ex(*format, vbo_flag);
  cache->vbo_col = GPU_vertbuf_create_with_format_ex(*format_col, vbo_flag);
  /* Add extra space at the end of the buffer because of quad load. */
  GPU_vertbuf_data_alloc(*cache->vbo, total_verts_num + 2);
  GPU_vertbuf_data_alloc(*cache->vbo_col, total_verts_num + 2);

  MutableSpan<GreasePencilStrokeVert> verts = cache->vbo->data<GreasePencilStrokeVert>();
  MutableSpan<GreasePencilColorVert> cols = cache->vbo_col->data<GreasePencilColorVert>();
  /* Create IBO. */
  GPUIndexBufBuilder ibo;
  GPU_indexbuf_init(&ibo, GPU_PRIM_TRIS, total_triangles_num, INT_MAX);
  MutableSpan<uint3> triangle_ibo_data = GPU_indexbuf_get_data(&ibo).cast<uint3>();
  int triangle_ibo_index = 0;

  /* Fill buffers with data. */
  for (const int drawing_i : drawings.index_range()) {
    const ed::greasepencil::DrawingInfo &info = drawings[drawing_i];
    const Layer &layer = grease_pencil.layer(info.layer_index);
    const float4x4 layer_space_to_object_space = layer.to_object_space(object);
    const float4x4 object_space_to_layer_space = math::invert(layer_space_to_object_space);
    const bke::CurvesGeometry &curves = info.drawing.strokes();
    if (curves.evaluated_points_num() == 0) {
      continue;
    }

    const bke::AttributeAccessor attributes = curves.attributes();
    const OffsetIndices<int> points_by_curve = curves.evaluated_points_by_curve();
    const Span<float3> positions = curves.evaluated_positions();
    const VArray<bool> cyclic = curves.cyclic();

    const VArray<float> radii = attribute_interpolate<float>(info.drawing.radii(), curves);
    const VArray<float> opacities = attribute_interpolate<float>(info.drawing.opacities(), curves);
    const VArray<float> rotations = attribute_interpolate<float>(
        *attributes.lookup_or_default<float>("rotation", bke::AttrDomain::Point, 0.0f), curves);
    const VArray<ColorGeometry4f> vertex_colors = attribute_interpolate<ColorGeometry4f>(
        *attributes.lookup_or_default<ColorGeometry4f>(
            "vertex_color", bke::AttrDomain::Point, ColorGeometry4f(0.0f, 0.0f, 0.0f, 0.0f)),
        curves);
    const VArray<float> miter_angles = interpolate_corners(curves);

    /* Assumes that if the ".selection" attribute does not exist, all points are selected. */
    const VArray<float> selection_float = *attributes.lookup_or_default<float>(
        ".selection", bke::AttrDomain::Point, true);
    const VArray<int8_t> start_caps = *attributes.lookup_or_default<int8_t>(
        "start_cap", bke::AttrDomain::Curve, GP_STROKE_CAP_TYPE_ROUND);
    const VArray<int8_t> end_caps = *attributes.lookup_or_default<int8_t>(
        "end_cap", bke::AttrDomain::Curve, 0);
    const VArray<float> stroke_softness = *attributes.lookup_or_default<float>(
        "softness", bke::AttrDomain::Curve, 0.0f);
    const VArray<float> stroke_point_aspect_ratios = *attributes.lookup_or_default<float>(
        "aspect_ratio", bke::AttrDomain::Curve, 1.0f);
    const VArray<ColorGeometry4f> stroke_fill_colors = info.drawing.fill_colors();
    const VArray<int> materials = *attributes.lookup_or_default<int>(
        "material_index", bke::AttrDomain::Curve, 0);
    const VArray<float> u_translations = *attributes.lookup_or_default<float>(
        "u_translation", bke::AttrDomain::Curve, 0.0f);
    const VArray<float> u_scales = *attributes.lookup_or_default<float>(
        "u_scale", bke::AttrDomain::Curve, 1.0f);
    const VArray<float> fill_opacities = *attributes.lookup_or_default<float>(
        "fill_opacity", bke::AttrDomain::Curve, 1.0f);
    const VArray<int> fill_ids = *attributes.lookup_or_default<int>(
        "fill_id", bke::AttrDomain::Curve, 0);

    const std::optional<GroupedSpan<int3>> triangles = info.drawing.triangles();
    const std::optional<GroupedSpan<int>> fills = info.drawing.fills();
    const GroupedSpan<float3> intersection_points = info.drawing.intersection_points();
    const OffsetIndices<int> intersection_offsets = intersection_points.offsets;
    const Span<float4x2> texture_matrices = info.drawing.texture_matrices();
    const Span<int> verts_start_offsets = verts_start_offsets_per_visible_drawing[drawing_i];
    IndexMaskMemory memory;
    const IndexMask visible_strokes = ed::greasepencil::retrieve_visible_strokes(
        object, info.drawing, memory);

    const Span<float> evaluated_lengths = curves.evaluated_lengths();

    auto populate_point = [&](IndexRange verts_range,
                              int curve_i,
                              int8_t start_cap,
                              int8_t end_cap,
                              int point_i,
                              int idx,
                              float u_stroke,
                              float first_curve,
                              float first_vert,
                              bool cyclic,
                              const float4x2 &texture_matrix,
                              GreasePencilStrokeVert &s_vert,
                              GreasePencilColorVert &c_vert) {
      const float3 pos = math::transform_point(layer_space_to_object_space, positions[point_i]);
      copy_v3_v3(s_vert.pos, pos);
      /* GP data itself does not constrain radii to be positive, but drawing code expects it, and
       * use negative values as a special 'flag' to get rounded caps. */
      s_vert.radius = math::max(radii[point_i], 0.0f) *
                      ((end_cap == GP_STROKE_CAP_TYPE_ROUND) ? 1.0f : -1.0f);
      s_vert.opacity = opacities[point_i] *
                       ((start_cap == GP_STROKE_CAP_TYPE_ROUND) ? 1.0f : -1.0f);

      /* Store if the curve is cyclic in the sign of the point index. */
      s_vert.point_id = cyclic ? -verts_range[idx] : verts_range[idx];
      s_vert.stroke_id = first_vert;

      /* The material index is allowed to be negative as it's stored as a generic attribute. To
       * ensure the material used by the shader is valid this needs to be clamped to zero. */
      s_vert.mat = std::max(materials[first_curve], 0) % GPENCIL_MATERIAL_BUFFER_LEN;

      s_vert.packed_asp_hard_rot = pack_rotation_aspect_hardness_miter(
          rotations[point_i],
          stroke_point_aspect_ratios[curve_i],
          stroke_softness[curve_i],
          miter_angles[point_i]);
      s_vert.u_stroke = u_stroke;
      copy_v2_v2(s_vert.uv_fill, texture_matrix * float4(pos, 1.0f));

      copy_v4_v4(c_vert.vcol, vertex_colors[point_i]);
      const ColorGeometry4f fill_color = stroke_fill_colors[first_curve];
      copy_v3_v3(c_vert.fcol, fill_color);
      c_vert.fcol[3] = (int(fill_color.a * 10000.0f) * 10.0f) + fill_opacities[first_curve];
    };

    auto populate_curve = [&](const int curve_i,
                              const int first_curve,
                              const int first_vert,
                              const float4x2 &texture_matrix) {
      const IndexRange points = points_by_curve[curve_i];
      const bool is_cyclic = cyclic[curve_i] && (points.size() > 2);
      const int verts_start_offset = verts_start_offsets[curve_i];
      const int num_verts = 1 + points.size() + (is_cyclic ? 1 : 0) + 1;
      const IndexRange verts_range = IndexRange(verts_start_offset, num_verts);
      MutableSpan<GreasePencilStrokeVert> verts_slice = verts.slice(verts_range);
      MutableSpan<GreasePencilColorVert> cols_slice = cols.slice(verts_range);

      const Span<float> lengths = bke::curves::evaluated_lengths_for_curve(
          evaluated_lengths, points_by_curve, curve_i, cyclic[curve_i]);
      const float u_translation = u_translations[curve_i];
      const float u_scale = u_scales[curve_i];
      const int mat_id = materials[curve_i];

      MaterialGPencilStyle *gp_style = BKE_gpencil_material_settings(&object, mat_id + 1);

      Array<float> radii_lengths;
      const bool is_line = gp_style->mode == GP_MATERIAL_MODE_LINE;

      if (gp_style->placement_mode == GP_MATERIAL_PLACEMENT_RADIUS && !is_line) {
        radii_lengths = get_radii_lengths(lengths, radii, points);
      }

      auto get_u_stroke = [&](const int i) {
        if (is_line) {
          const float u = i > 0 ? lengths[i - 1] : 0.0f;
          return u_scale * u + u_translation;
        }
        switch (gp_style->placement_mode) {
          case GP_MATERIAL_PLACEMENT_COUNT: {
            if (gp_style->placement_count == 1) {
              return float(i + int(u_translation));
            }
            return u_scale * float(i) + u_translation;
          }
          case GP_MATERIAL_PLACEMENT_RADIUS: {
            const float u = i > 0 ? radii_lengths[i - 1] : 0.0f;
            return u + u_translation;
          }
          case GP_MATERIAL_PLACEMENT_DENSITY: {
            const float u = i > 0 ? lengths[i - 1] : 0.0f;
            return u_scale * u + u_translation;
          }
        }
        /* Fallback to single dot per point. */
        return float(i + int(u_translation));
      };

      /* First vertex is not drawn. */
      verts_slice.first().mat = -1;
      /* The first vertex will have the index of the last vertex. */
      verts_slice.first().stroke_id = verts_range.last();

      /* Write all the point attributes to the vertex buffers. Create a quad for each point. */
      for (const int i : IndexRange(points.size())) {
        const int idx = i + 1;
        const float u_stroke = get_u_stroke(i);
        populate_point(verts_range,
                       curve_i,
                       start_caps[curve_i],
                       end_caps[curve_i],
                       points[i],
                       idx,
                       u_stroke,
                       first_curve,
                       first_vert,
                       is_cyclic,
                       texture_matrix,
                       verts_slice[idx],
                       cols_slice[idx]);
      }

      if (is_cyclic) {
        const int idx = points.size() + 1;
        const float u_stroke = get_u_stroke(points.size());
        populate_point(verts_range,
                       curve_i,
                       start_caps[curve_i],
                       end_caps[curve_i],
                       points[0],
                       idx,
                       u_stroke,
                       first_curve,
                       first_vert,
                       is_cyclic,
                       texture_matrix,
                       verts_slice[idx],
                       cols_slice[idx]);
      }

      /* Last vertex is not drawn. */
      verts_slice.last().mat = -1;
      /* The last vertex will have the index of the first vertex. */
      verts_slice.last().stroke_id = verts_range.first();
    };

    if (fills) {
      Array<int> first_curves(curves.curves_num());
      array_utils::fill_index_range<int>(first_curves);

      int fill_index = 0;
      Array<bool> added_fill_drawcalls(curves.curves_num(), false);
      for (const int curve_i : curves.curves_range()) {
        const bool is_filled = fill_ids[curve_i] != 0;
        const bool active_filled = is_filled && !added_fill_drawcalls[curve_i];

        /* Keep track of already rendered fills. */
        if (active_filled) {
          const Span<int> fill = (*fills)[fill_index];
          const int first_curve = fill.first();
          for (const int pos : fill.index_range()) {
            const int curve_i = fill[pos];
            added_fill_drawcalls[curve_i] = true;
            first_curves[curve_i] = first_curve;
          }

          fill_index++;
        }
      }

      threading::parallel_for(
          visible_strokes.index_range(),
          1024,
          [&](const IndexRange range) {
            visible_strokes.slice(range).foreach_index([&](const int64_t curve_i) {
              const int first_curve = first_curves[curve_i];
              const int first_vert = verts_start_offsets[first_curve];
              const float4x2 texture_matrix = texture_matrices[first_curve] *
                                              object_space_to_layer_space;

              populate_curve(curve_i, first_curve, first_vert, texture_matrix);
            });
          },
          threading::accumulated_task_sizes([&](const IndexRange range) {
            return offset_indices::sum_group_sizes(points_by_curve, visible_strokes.slice(range));
          }));

      /* Add all of the intersection points at the end. */
      for (const int fill_index : intersection_points.index_range()) {
        const Span<float3> inter_points = intersection_points[fill_index];

        if (inter_points.is_empty()) {
          continue;
        }

        const int first_curve = (*fills)[fill_index].first();

        const float4x2 texture_matrix = texture_matrices[first_curve] *
                                        object_space_to_layer_space;

        const int fill_intersect_offset = intersection_offsets[fill_index].first();

        for (const int inter_i : inter_points.index_range()) {
          const float3 &pos_3d = inter_points[inter_i];

          const int verts_start_offset = verts_start_offsets.last() + inter_i +
                                         fill_intersect_offset;

          GreasePencilStrokeVert &s_vert = verts[verts_start_offset];
          GreasePencilColorVert &c_vert = cols[verts_start_offset];

          const float3 pos = math::transform_point(layer_space_to_object_space, pos_3d);
          copy_v3_v3(s_vert.pos, pos);

          s_vert.point_id = verts_start_offset;
          s_vert.stroke_id = verts_start_offsets[first_curve];

          /* The material index is allowed to be negative as it's stored as a generic attribute. To
           * ensure the material used by the shader is valid this needs to be clamped to zero. */
          s_vert.mat = std::max(materials[first_curve], 0) % GPENCIL_MATERIAL_BUFFER_LEN;

          s_vert.u_stroke = 0.0f;
          copy_v2_v2(s_vert.uv_fill, texture_matrix * float4(pos, 1.0f));

          const ColorGeometry4f fill_color = stroke_fill_colors[first_curve];
          copy_v3_v3(c_vert.fcol, fill_color);
          c_vert.fcol[3] = (int(fill_color.a * 10000.0f) * 10.0f) + fill_opacities[first_curve];
        }
      }
    }
    else {
      threading::parallel_for(
          visible_strokes.index_range(),
          1024,
          [&](const IndexRange range) {
            visible_strokes.slice(range).foreach_index([&](const int64_t curve_i) {
              const int first_curve = curve_i;
              const int first_vert = verts_start_offsets[first_curve];
              const float4x2 texture_matrix = texture_matrices[first_curve] *
                                              object_space_to_layer_space;

              populate_curve(curve_i, first_curve, first_vert, texture_matrix);
            });
          },
          threading::accumulated_task_sizes([&](const IndexRange range) {
            return offset_indices::sum_group_sizes(points_by_curve, visible_strokes.slice(range));
          }));
    }

    /* Fill in IBO in series. */
    if (fills) {
      int fill_index = 0;

      Array<int> fill_index_by_curves(curves.curves_num(), -1);
      Array<int> first_curves(curves.curves_num());
      array_utils::fill_index_range<int>(first_curves);

      for (const int curve_i : curves.curves_range()) {
        const bool is_filled = fill_ids[curve_i] != 0;
        const bool active_filled = is_filled && (fill_index_by_curves[curve_i] == -1);

        /* Keep track of already rendered fills. */
        if (active_filled) {
          const Span<int> fill = (*fills)[fill_index];
          const int first_curve = fill.first();
          for (const int pos : fill.index_range()) {
            const int curve_i = fill[pos];
            fill_index_by_curves[curve_i] = fill_index;
            first_curves[curve_i] = first_curve;
          }

          fill_index++;
        }
      }

      visible_strokes.foreach_index([&](const int curve_i) {
        /* Will be `-1` if not a fill. */
        const int fill_index = fill_index_by_curves[curve_i];

        const bool is_filled = fill_index != -1;
        const bool active_filled = triangles && is_filled && (first_curves[curve_i] == curve_i);

        if (active_filled) {
          const int fill_index = fill_index_by_curves[curve_i];
          const Span<int3> tris_slice = (*triangles)[fill_index];
          const Span<int> fill = (*fills)[fill_index];

          IndexMaskMemory memory;
          Array<int> fill_point_offset_data(fill.size() + 1);
          OffsetIndices<int> fill_point_offset = offset_indices::gather_selected_offsets(
              points_by_curve,
              IndexMask::from_indices(fill, memory),
              fill_point_offset_data.as_mutable_span());

          Array<int> fill_point_to_pos_map(fill_point_offset_data.last());
          threading::parallel_for(fill.index_range(), 1024, [&](const IndexRange range) {
            for (const int i : range) {
              fill_point_to_pos_map.as_mutable_span().slice(fill_point_offset[i]).fill(i);
            }
          });

          const int fill_intersect_offset = intersection_points.is_empty() ?
                                                0 :
                                                intersection_offsets[fill_index].start();

          auto point_to_id = [&](int32_t p) {
            if (p < 0) {
              return (-(p + 1) + fill_intersect_offset + verts_start_offsets.last())
                     << GP_VERTEX_ID_SHIFT;
            }
            const int pos_ = fill_point_to_pos_map[p];
            const int curve_ = fill[pos_];
            const int fill_offset = fill_point_offset[pos_].first();
            return (1 + p - fill_offset + verts_start_offsets[curve_]) << GP_VERTEX_ID_SHIFT;
          };

          /* Add all triangle indices to the index buffer. */
          for (const int3 tri : tris_slice) {
            triangle_ibo_data[triangle_ibo_index] = uint3(
                point_to_id(tri.x), point_to_id(tri.y), point_to_id(tri.z));
            triangle_ibo_index++;
          }
        }

        const IndexRange points = points_by_curve[curve_i];
        const bool is_cyclic = cyclic[curve_i] && (points.size() > 2);
        const int verts_start_offset = verts_start_offsets[curve_i];
        const int num_verts = 1 + points.size() + (is_cyclic ? 1 : 0) + 1;
        const IndexRange verts_range = IndexRange(verts_start_offset, num_verts);

        for (const int i : points.index_range()) {
          const int idx = i + 1;
          int v_mat = (verts_range[idx] << GP_VERTEX_ID_SHIFT) | GP_IS_STROKE_VERTEX_BIT;
          triangle_ibo_data[triangle_ibo_index] = uint3(v_mat + 0, v_mat + 1, v_mat + 2);
          triangle_ibo_index++;
          triangle_ibo_data[triangle_ibo_index] = uint3(v_mat + 2, v_mat + 1, v_mat + 3);
          triangle_ibo_index++;
        }

        if (is_cyclic) {
          const int idx = points.size() + 1;

          int v_mat = (verts_range[idx] << GP_VERTEX_ID_SHIFT) | GP_IS_STROKE_VERTEX_BIT;
          triangle_ibo_data[triangle_ibo_index] = uint3(v_mat + 0, v_mat + 1, v_mat + 2);
          triangle_ibo_index++;
          triangle_ibo_data[triangle_ibo_index] = uint3(v_mat + 2, v_mat + 1, v_mat + 3);
          triangle_ibo_index++;
        }
      });
    }
    else {
      visible_strokes.foreach_index([&](const int curve_i) {
        const IndexRange points = points_by_curve[curve_i];
        const bool is_cyclic = cyclic[curve_i] && (points.size() > 2);
        const int verts_start_offset = verts_start_offsets[curve_i];
        const int num_verts = 1 + points.size() + (is_cyclic ? 1 : 0) + 1;
        const IndexRange verts_range = IndexRange(verts_start_offset, num_verts);

        for (const int i : points.index_range()) {
          const int idx = i + 1;
          int v_mat = (verts_range[idx] << GP_VERTEX_ID_SHIFT) | GP_IS_STROKE_VERTEX_BIT;
          triangle_ibo_data[triangle_ibo_index] = uint3(v_mat + 0, v_mat + 1, v_mat + 2);
          triangle_ibo_index++;
          triangle_ibo_data[triangle_ibo_index] = uint3(v_mat + 2, v_mat + 1, v_mat + 3);
          triangle_ibo_index++;
        }

        if (is_cyclic) {
          const int idx = points.size() + 1;

          int v_mat = (verts_range[idx] << GP_VERTEX_ID_SHIFT) | GP_IS_STROKE_VERTEX_BIT;
          triangle_ibo_data[triangle_ibo_index] = uint3(v_mat + 0, v_mat + 1, v_mat + 2);
          triangle_ibo_index++;
          triangle_ibo_data[triangle_ibo_index] = uint3(v_mat + 2, v_mat + 1, v_mat + 3);
          triangle_ibo_index++;
        }
      });
    }
  };

  /* Mark last 2 verts as invalid. */
  verts[total_verts_num + 0].mat = -1;
  verts[total_verts_num + 1].mat = -1;
  /* Also mark first vert as invalid. */
  verts[0].mat = -1;

  /* Finish the IBO. */
  cache->ibo = GPU_indexbuf_build_ex(&ibo, 0, INT_MAX, false);
  /* Create the batches */
  cache->geom_batch = MEM_new<Batch>(__func__,
                                     GPU_batch_create(GPU_PRIM_TRIS, cache->vbo, cache->ibo));
  /* Allow creation of buffer texture. */
  GPU_vertbuf_use(cache->vbo);
  GPU_vertbuf_use(cache->vbo_col);

  cache->is_dirty = false;
}

static void grease_pencil_wire_batch_ensure(Object &object,
                                            const GreasePencil &grease_pencil,
                                            const Scene &scene)
{
  using namespace blender::bke::greasepencil;

  BLI_assert(grease_pencil.runtime != nullptr);
  GreasePencilBatchCache *cache = grease_pencil.runtime->batch_cache;

  if (cache->lines_batch != nullptr) {
    return;
  }

  grease_pencil_geom_batch_ensure(object, grease_pencil, scene);
  uint32_t max_index = GPU_vertbuf_get_vertex_len(cache->vbo);

  /* Get the visible drawings. */
  const Vector<ed::greasepencil::DrawingInfo> drawings =
      ed::greasepencil::retrieve_visible_drawings(scene, grease_pencil, true);

  Vector<int> index_start_per_curve;
  Vector<bool> cyclic_per_curve;
  Vector<bool> is_onion_per_curve;
  Vector<int> curve_intersections_start_offsets;

  int index_len = 0;
  int curve_inter_offset = 0;
  for (const ed::greasepencil::DrawingInfo &info : drawings) {
    const bke::CurvesGeometry &curves = info.drawing.strokes();
    const OffsetIndices<int> points_by_curve = curves.evaluated_points_by_curve();
    const GroupedSpan<float3> intersection_points = info.drawing.intersection_points();
    const VArray<bool> cyclic = curves.cyclic();
    IndexMaskMemory memory;
    const IndexMask visible_strokes = ed::greasepencil::retrieve_visible_strokes(
        object, info.drawing, memory);

    visible_strokes.foreach_index([&](const int curve_i) {
      const IndexRange points = points_by_curve[curve_i];
      const int point_len = points.size();
      const int point_start = index_len;
      const bool is_cyclic = cyclic[curve_i] && (point_len > 2);
      /* Count the primitive restart. */
      index_len += point_len + (is_cyclic ? 1 : 0) + 1;
      /* Don't draw the onion frames in wireframe mode. */
      index_start_per_curve.append(point_start);
      cyclic_per_curve.append(is_cyclic);
      is_onion_per_curve.append(info.onion_id != 0);
    });

    curve_intersections_start_offsets.append_n_times(curve_inter_offset, visible_strokes.size());
    curve_inter_offset += intersection_points.offsets.total_size();
  }
  index_start_per_curve.append(index_len);
  const OffsetIndices<int> range_per_curve(index_start_per_curve, offset_indices::NoSortCheck{});

  GPUIndexBufBuilder elb;
  GPU_indexbuf_init_ex(&elb, GPU_PRIM_LINE_STRIP, index_len, max_index);

  MutableSpan<uint32_t> indices = GPU_indexbuf_get_data(&elb);

  threading::parallel_for(cyclic_per_curve.index_range(), 1024, [&](const IndexRange range) {
    for (const int curve : range) {
      /* Drop the trailing restart index. */
      const IndexRange offset_range = range_per_curve[curve].drop_back(1);
      /* Shift the range by `curve` to account for the second padding vertices.
       * The first one is already accounted for during counting (as primitive restart).
       * Shift by the number of intersection points that are at the end of the point indices in the
       * drawing. */
      const IndexRange index_range = offset_range.shift(curve + 1 +
                                                        curve_intersections_start_offsets[curve]);
      if (is_onion_per_curve[curve]) {
        for (const int i : offset_range.index_range()) {
          indices[offset_range[i]] = gpu::RESTART_INDEX;
        }
        if (cyclic_per_curve[curve]) {
          indices[offset_range.last()] = gpu::RESTART_INDEX;
        }
      }
      else {
        for (const int i : offset_range.index_range()) {
          indices[offset_range[i]] = index_range[i];
        }
        if (cyclic_per_curve[curve]) {
          indices[offset_range.last()] = index_range.first();
        }
      }
      indices[offset_range.one_after_last()] = gpu::RESTART_INDEX;
    }
  });

  gpu::IndexBuf *ibo = GPU_indexbuf_build_ex(&elb, 0, max_index, true);

  cache->lines_batch = MEM_new<Batch>(
      __func__, GPU_batch_create_ex(GPU_PRIM_LINE_STRIP, cache->vbo, ibo, GPU_BATCH_OWNS_INDEX));

  cache->is_dirty = false;
}

/** \} */

void DRW_grease_pencil_batch_cache_dirty_tag(GreasePencil *grease_pencil, int mode)
{
  BLI_assert(grease_pencil->runtime != nullptr);
  GreasePencilBatchCache *cache = grease_pencil->runtime->batch_cache;
  if (cache == nullptr) {
    return;
  }
  switch (mode) {
    case BKE_GREASEPENCIL_BATCH_DIRTY_ALL:
      cache->is_dirty = true;
      break;
    default:
      BLI_assert_unreachable();
  }
}

void DRW_grease_pencil_batch_cache_validate(GreasePencil *grease_pencil)
{
  BLI_assert(grease_pencil->runtime != nullptr);
  if (!grease_pencil_batch_cache_valid(*grease_pencil)) {
    grease_pencil_batch_cache_clear(*grease_pencil);
    grease_pencil_batch_cache_init(*grease_pencil);
  }
}

void DRW_grease_pencil_batch_cache_free(GreasePencil *grease_pencil)
{
  grease_pencil_batch_cache_clear(*grease_pencil);
  MEM_delete(grease_pencil->runtime->batch_cache);
  grease_pencil->runtime->batch_cache = nullptr;
}

Batch *DRW_cache_grease_pencil_get(const Scene *scene, Object *ob)
{
  GreasePencil &grease_pencil = DRW_object_get_data_for_drawing<GreasePencil>(*ob);
  GreasePencilBatchCache *cache = grease_pencil_batch_cache_get(grease_pencil);
  grease_pencil_geom_batch_ensure(*ob, grease_pencil, *scene);

  return cache->geom_batch;
}

Batch *DRW_cache_grease_pencil_edit_points_get(const Scene *scene, Object *ob)
{
  GreasePencil &grease_pencil = DRW_object_get_data_for_drawing<GreasePencil>(*ob);
  GreasePencilBatchCache *cache = grease_pencil_batch_cache_get(grease_pencil);
  grease_pencil_edit_batch_ensure(*ob, grease_pencil, *scene);

  /* Can be `nullptr` when there's no Grease Pencil drawing visible. */
  return cache->edit_points;
}

Batch *DRW_cache_grease_pencil_edit_lines_get(const Scene *scene, Object *ob)
{
  GreasePencil &grease_pencil = DRW_object_get_data_for_drawing<GreasePencil>(*ob);
  GreasePencilBatchCache *cache = grease_pencil_batch_cache_get(grease_pencil);
  grease_pencil_edit_batch_ensure(*ob, grease_pencil, *scene);

  /* Can be `nullptr` when there's no Grease Pencil drawing visible. */
  return cache->edit_lines;
}

Batch *DRW_cache_grease_pencil_edit_handles_get(const Scene *scene, Object *ob)
{
  GreasePencil &grease_pencil = DRW_object_get_data_for_drawing<GreasePencil>(*ob);
  GreasePencilBatchCache *cache = grease_pencil_batch_cache_get(grease_pencil);
  grease_pencil_edit_batch_ensure(*ob, grease_pencil, *scene);

  /* Can be `nullptr` when there's no Grease Pencil drawing visible. */
  return cache->edit_handles;
}

gpu::VertBuf *DRW_cache_grease_pencil_position_buffer_get(const Scene *scene, Object *ob)
{
  GreasePencil &grease_pencil = DRW_object_get_data_for_drawing<GreasePencil>(*ob);
  GreasePencilBatchCache *cache = grease_pencil_batch_cache_get(grease_pencil);
  grease_pencil_geom_batch_ensure(*ob, grease_pencil, *scene);

  return cache->vbo;
}

gpu::VertBuf *DRW_cache_grease_pencil_color_buffer_get(const Scene *scene, Object *ob)
{
  GreasePencil &grease_pencil = DRW_object_get_data_for_drawing<GreasePencil>(*ob);
  GreasePencilBatchCache *cache = grease_pencil_batch_cache_get(grease_pencil);
  grease_pencil_geom_batch_ensure(*ob, grease_pencil, *scene);

  return cache->vbo_col;
}

Batch *DRW_cache_grease_pencil_weight_points_get(const Scene *scene, Object *ob)
{
  GreasePencil &grease_pencil = DRW_object_get_data_for_drawing<GreasePencil>(*ob);
  GreasePencilBatchCache *cache = grease_pencil_batch_cache_get(grease_pencil);
  grease_pencil_weight_batch_ensure(*ob, grease_pencil, *scene);

  /* Can be `nullptr` when there's no Grease Pencil drawing visible. */
  return cache->edit_points;
}

Batch *DRW_cache_grease_pencil_weight_lines_get(const Scene *scene, Object *ob)
{
  GreasePencil &grease_pencil = DRW_object_get_data_for_drawing<GreasePencil>(*ob);
  GreasePencilBatchCache *cache = grease_pencil_batch_cache_get(grease_pencil);
  grease_pencil_weight_batch_ensure(*ob, grease_pencil, *scene);

  /* Can be `nullptr` when there's no Grease Pencil drawing visible. */
  return cache->edit_lines;
}

Batch *DRW_cache_grease_pencil_face_wireframe_get(const Scene *scene, Object *ob)
{
  GreasePencil &grease_pencil = DRW_object_get_data_for_drawing<GreasePencil>(*ob);
  GreasePencilBatchCache *cache = grease_pencil_batch_cache_get(grease_pencil);
  grease_pencil_wire_batch_ensure(*ob, grease_pencil, *scene);

  return cache->lines_batch;
}

}  // namespace blender::draw
