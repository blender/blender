/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup spview3d
 */

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <optional>

#include "DNA_armature_types.h"
#include "DNA_curve_types.h"
#include "DNA_lattice_types.h"
#include "DNA_mesh_types.h"
#include "DNA_meshdata_types.h"
#include "DNA_meta_types.h"
#include "DNA_object_types.h"
#include "DNA_scene_types.h"

#include "MEM_guardedalloc.h"

#include "BLT_translation.hh"

#include "BLI_array.hh"
#include "BLI_bit_vector.hh"
#include "BLI_bounds.hh"
#include "BLI_listbase.hh"
#include "BLI_math_matrix.hh"
#include "BLI_math_matrix_c.hh"
#include "BLI_math_rotation_c.hh"
#include "BLI_math_vector.hh"
#include "BLI_math_vector_c.hh"
#include "BLI_string_utf8.hh"
#include "BLI_utildefines.hh"
#include "BLI_vector.hh"

#include "BKE_action.hh"
#include "BKE_armature.hh"
#include "BKE_context.hh"
#include "BKE_curve.hh"
#include "BKE_curves.hh"
#include "BKE_curves_utils.hh"
#include "BKE_customdata.hh"
#include "BKE_deform.hh"
#include "BKE_editmesh.hh"
#include "BKE_layer.hh"
#include "BKE_library.hh"
#include "BKE_mesh_types.hh"
#include "BKE_object.hh"
#include "BKE_object_deform.h"
#include "BKE_object_types.hh"
#include "BKE_report.hh"
#include "BKE_screen.hh"

#include "DEG_depsgraph.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#include "RNA_access.hh"
#include "RNA_prototypes.hh"

#include "ED_curves.hh"
#include "ED_grease_pencil.hh"
#include "ED_mesh.hh"
#include "ED_object.hh"
#include "ED_object_vgroup.hh"
#include "ED_screen.hh"
#include "ED_transform.hh"

#include "ANIM_bone_collections.hh"

#include "UI_interface.hh"
#include "UI_interface_layout.hh"
#include "UI_resources.hh"

#include "view3d_intern.hh" /* own include */

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Transform Panel Types
 * \{ */

enum {
  B_TRANSFORM_PANEL_MEDIAN = 1008,
  B_TRANSFORM_PANEL_OBJECT_DIMS = 1009,
  /**
   * Dimensions of selected elements.
   * Needed because scaling geometry requires normals to be re-calculated.
   */
  B_TRANSFORM_PANEL_ELEM_DIMS = 1010,
};

/* All must start w/ location */

struct TransformMedian_Generic {
  float location[3];
};

struct TransformMedian_Mesh {
  float location[3], bv_weight, v_crease, be_weight, skin[2], e_crease;
};

struct TransformMedian_Curve {
  float location[3], weight, b_weight, radius, tilt;
};

struct TransformMedian_Lattice {
  float location[3], weight;
};

struct TransformMedian_Curves {
  float location[3], nurbs_weight, radius, tilt;
};

union TransformMedian {
  TransformMedian_Generic generic;
  TransformMedian_Mesh mesh;
  TransformMedian_Curve curve;
  TransformMedian_Lattice lattice;
  TransformMedian_Curves curves;
};

struct CurvesDataPanelState {
  KnotsMode nurbs_knot_mode;
  int order;
  int resolution;
  char cyclic;

  float fill_opacity;
  int8_t start_cap;
  int8_t end_cap;
  float softness;
  float u_scale;
  float aspect_ratio;
  int8_t stroke_type;
};

/**
 * Coordinates of the selected elements when a dimensions drag began.
 *
 * Scaling in place would seem simpler, however a dimension set to zero loses the size with no
 * way to scale back up. Only allocated once a dimension is edited.
 */
struct TransformCoordsOrig {
  /* For the drag as a whole. */

  /** Selected coordinates, in apply-loop visit order. */
  Array<float3> coords;
  /** Size & pivot when the drag began, every scale is relative to these. */
  float3 dims;
  float3 pivot;

  /* For the update in progress. */

  /** Advanced by #apply, reset at the start of every update. */
  int coords_index = 0;
  /** False until the first update has filled `coords`. */
  bool is_stored = false;

  /**
   * Scale `co` from its original, storing it on the first update and reading it back on
   * later ones.
   *
   * Callers must visit coordinates in the same order every update.
   */
  void apply(const float4x4 &mat, float3 &co);
};

/* temporary struct for storing transform properties */

struct TransformProperties {
  float ob_obmat_orig[4][4];
  float ob_dims_orig[3];
  float ob_scale_orig[3];
  float ob_dims[3];
  Vector<float> vertex_weights;

  CurvesDataPanelState modified, current;

  /* Floats only (treated as an array). */
  TransformMedian ve_median, median;

  /* Selection size, in the same space as `ve_median`. */
  float3 ve_dims;
  /**
   * The size the panel last drew, editing a dimension button is the only way `ve_dims` differs.
   *
   * Comparing the button against a freshly measured size would seem simpler, however the
   * measurement isn't stable: the panel may not redraw between two updates of a median drag
   * and translating coordinates shifts the size by rounding, which would read as a dimension
   * edit and scale the selection about the pivot instead of moving it.
   */
  float3 ve_dims_prev;
  /* Only set while dragging a dimension. */
  std::optional<TransformCoordsOrig> coords_orig;

  bool tag_for_update;
};

#define TRANSFORM_MEDIAN_ARRAY_LEN (sizeof(TransformMedian) / sizeof(float))

/** \} */

static TransformProperties *v3d_transform_props_ensure(View3D *v3d);

static void do_view3d_region_buttons(bContext *C, int event);

/* -------------------------------------------------------------------- */
/** \name Panel Interaction
 *
 * Active while dragging for edit-mesh updates, freeing stored coordinates on exit.
 * \{ */

/** The view may be gone when the interaction ends, hence the null check. */
static void coords_orig_free(const bContext *C)
{
  if (View3D *v3d = CTX_wm_view3d(C)) {
    v3d_transform_props_ensure(v3d)->coords_orig.reset();
  }
}

static void *transform_panel_interaction_begin_fn(bContext *C,
                                                  const ui::BlockInteraction_Params *params,
                                                  void *arg1)
{
  const bool is_median = params->unique_interaction_ids.contains(B_TRANSFORM_PANEL_MEDIAN);
  const bool is_elem_dims = params->unique_interaction_ids.contains(B_TRANSFORM_PANEL_ELEM_DIMS);
  if (!(is_median || is_elem_dims)) {
    return nullptr;
  }

  /* Paranoid, an unfinished drag would scale from stale coordinates. */
  coords_orig_free(C);

  Object *ob = static_cast<Object *>(arg1);
  if (ob->type != OB_MESH) {
    return nullptr;
  }
  BMesh *bm = BKE_editmesh_bmesh_get_for_write(ob);
  if (bm == nullptr) {
    return nullptr;
  }

  int verts_mask_count = 0;
  BMIter iter;
  BMVert *eve;
  int i;

  BitVector<> verts_mask(bm->totvert);
  BM_ITER_MESH_INDEX (eve, &iter, bm, BM_VERTS_OF_MESH, i) {
    if (!BM_elem_flag_test(eve, BM_ELEM_SELECT)) {
      continue;
    }
    verts_mask[i].set();
    verts_mask_count += 1;
  }

  BMPartialUpdate_Params update_params{};
  update_params.do_tessellate = true;
  update_params.do_normals = true;
  /* Translation keeps the normals of faces inside the selection,
   * a non-uniform scale doesn't, so every face touching the selection is needed. */
  BMPartialUpdate *bmpinfo;
  if (is_elem_dims) {
    bmpinfo = BM_mesh_partial_create_from_verts(*bm, update_params, verts_mask, verts_mask_count);
  }
  else {
    /* The mask is looked up by vertex index. */
    BM_mesh_elem_index_ensure(bm, BM_VERT);
    bmpinfo = BM_mesh_partial_create_from_verts_group_single(
        *bm, update_params, verts_mask, verts_mask_count);
  }

  return bmpinfo;
}

static void transform_panel_interaction_end_fn(bContext *C,
                                               const ui::BlockInteraction_Params * /*params*/,
                                               void * /*arg1*/,
                                               void *user_data)
{
  coords_orig_free(C);

  BMPartialUpdate *bmpinfo = static_cast<BMPartialUpdate *>(user_data);
  if (bmpinfo == nullptr) {
    return;
  }
  BM_mesh_partial_destroy(bmpinfo);
}

static void transform_panel_interaction_update_fn(bContext *C,
                                                  const ui::BlockInteraction_Params * /*params*/,
                                                  void *arg1,
                                                  void *user_data)
{
  BMPartialUpdate *bmpinfo = static_cast<BMPartialUpdate *>(user_data);
  if (bmpinfo == nullptr) {
    return;
  }

  View3D *v3d = CTX_wm_view3d(C);
  TransformProperties *tfp = v3d_transform_props_ensure(v3d);
  if (tfp->tag_for_update == false) {
    return;
  }
  tfp->tag_for_update = false;

  Object *ob = static_cast<Object *>(arg1);
  EditMesh *em = BKE_editmesh_from_object(ob);

  BKE_editmesh_looptris_and_normals_calc_with_partial(em, BKE_editmesh_bmesh_ensure(ob), bmpinfo);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Median Utilities
 * \{ */

/** Bounds before any point has been added, see #median_bounds_add. */
static Bounds<float3> median_bounds_init()
{
  return {
      float3(FLT_MAX),
      float3(-FLT_MAX),
  };
}

/**
 * Return true once a point has been added, an inverted range never had one.
 *
 * Unlike #Bounds::is_empty which is also true for a flat selection (any axis with zero size).
 */
static bool median_bounds_is_set(const Bounds<float3> &bounds)
{
  return bounds.min.x <= bounds.max.x;
}

/**
 * Accumulate `co` into `location` and expand `bounds` to include it.
 *
 * A naive approach would be to accumulate the bounds in local space then transform them,
 * however transforming a bounding box grows it when the object is rotated,
 * so transform each point as it's added.
 *
 * \param matrix: Maps `co` into the space the bounds are measured in,
 * null to keep them in object space.
 * \param co: The point in object space (grease pencil layers must convert first).
 */
static void median_bounds_add(float location[3],
                              Bounds<float3> &bounds,
                              const float4x4 *matrix,
                              const float co[3])
{
  add_v3_v3(location, co);

  float3 co_test(co);
  if (matrix) {
    co_test = math::transform_point(*matrix, co_test);
  }
  math::min_max(co_test, bounds.min, bounds.max);
}

/** First update, `co` hasn't been scaled yet so store it. */
static void dims_apply_store(TransformCoordsOrig &coords_orig, const float4x4 &mat, float3 &co)
{
  const float3 co_orig = co;
  coords_orig.coords[coords_orig.coords_index++] = co_orig;
  co = math::transform_point(mat, co_orig);
}

/** Later updates, `co` is what the last update scaled it to, so replace it. */
static void dims_apply_restore(TransformCoordsOrig &coords_orig, const float4x4 &mat, float3 &co)
{
  co = math::transform_point(mat, coords_orig.coords[coords_orig.coords_index++]);
}

void TransformCoordsOrig::apply(const float4x4 &mat, float3 &co)
{
  this->is_stored ? dims_apply_restore(*this, mat, co) : dims_apply_store(*this, mat, co);
}

/**
 * Calculate the matrix which scales the selection from `dims_orig` to `dims_new`.
 *
 * The scale is about the transform pivot (see #calc_pivot_pos) to match an interactive scale.
 * A size only says how big the selection becomes, the pivot decides where it grows from.
 *
 * "Individual Origins" is the exception, #calc_pivot_pos resolves it to the median.
 * Scaling each island about its own center leaves the selection a size other than the one
 * entered, so a single pivot is required here.
 *
 * \param matrix: The matrix the dimensions were measured with, see #median_bounds_add.
 * The same matrix must be used, the scale is per-axis in that space.
 * \return the scale in local space, ready to apply to element coordinates.
 * None when the measured space can't be mapped back into object space.
 */
static std::optional<float4x4> median_dims_scale_matrix_calc(const Object &ob,
                                                             const float4x4 *matrix,
                                                             const float3 &pivot_world,
                                                             const float3 &dims_orig,
                                                             const float3 &dims_new)
{
  float3 scale(1.0f);
  for (const int axis : IndexRange(3)) {
    const float scale_axis = dims_new[axis] / dims_orig[axis];
    if (!std::isfinite(scale_axis)) {
      /* Flat on this axis, no scale can give it a size.
       * #BKE_object_dimensions_set_ex discards a non-finite scale for the same reason. */
      continue;
    }
    scale[axis] = scale_axis;
  }

  const float4x4 object_to_measure = matrix ? *matrix : float4x4::identity();
  bool is_invertible;
  const float4x4 measure_to_object = math::invert(object_to_measure, is_invertible);
  if (!is_invertible) {
    /* The object has a zero scale on some axis (global space only), the zero matrix
     * #math::invert returns would collapse the selection onto the object origin. */
    return std::nullopt;
  }

  /* The pivot is always in global space, the dimensions may not be.
   * A pseudo inverse maps the pivot even when the object has a zero scaled axis,
   * it only positions the scale so a true inverse isn't needed. */
  const float3 pivot = math::transform_point(
      object_to_measure * math::pseudo_invert(ob.object_to_world()), pivot_world);

  /* Scale about the pivot in the measured space, wrapped to apply to object coordinates. */
  const float4x4 mat = math::from_loc_scale<float4x4>(pivot - (scale * pivot), scale);
  return measure_to_object * mat * object_to_measure;
}

/* Helper function to compute a median changed value,
 * when the value should be clamped in [0.0, 1.0].
 * Returns either 0.0, 1.0 (both can be applied directly), a positive scale factor
 * for scale down, or a negative one for scale up.
 */
static float compute_scale_factor(const float ve_median, const float median)
{
  if (ve_median <= 0.0f) {
    return 0.0f;
  }
  if (ve_median >= 1.0f) {
    return 1.0f;
  }

  /* Scale value to target median. */
  float median_new = ve_median;
  float median_orig = ve_median - median; /* Previous median value. */

  /* In case of floating point error. */
  CLAMP(median_orig, 0.0f, 1.0f);
  CLAMP(median_new, 0.0f, 1.0f);

  if (median_new <= median_orig) {
    /* Scale down. */
    return median_new / median_orig;
  }

  /* Scale up, negative to indicate it... */
  return -(1.0f - median_new) / (1.0f - median_orig);
}

/**
 * Apply helpers.
 * \note In case we only have one element,
 * copy directly the value instead of applying the diff or scale factor.
 * Avoids some glitches when going e.g. from 3 to 0.0001 (see #37327).
 */
static void apply_raw_diff(float *val, const int tot, const float ve_median, const float median)
{
  *val = (tot == 1) ? ve_median : (*val + median);
}

static void apply_raw_diff_v3(float val[3],
                              const int tot,
                              const float ve_median[3],
                              const float median[3])
{
  if (tot == 1) {
    copy_v3_v3(val, ve_median);
  }
  else {
    add_v3_v3(val, median);
  }
}

static void apply_scale_factor(
    float *val, const int tot, const float ve_median, const float median, const float sca)
{
  if (tot == 1 || ve_median == median) {
    *val = ve_median;
  }
  else {
    *val *= sca;
  }
}

static void apply_scale_factor_clamp(float *val,
                                     const int tot,
                                     const float ve_median,
                                     const float sca)
{
  if (tot == 1) {
    *val = ve_median;
    CLAMP(*val, 0.0f, 1.0f);
  }
  else if (ELEM(sca, 0.0f, 1.0f)) {
    *val = sca;
  }
  else {
    *val = (sca > 0.0f) ? (*val * sca) : (1.0f + ((1.0f - *val) * sca));
    CLAMP(*val, 0.0f, 1.0f);
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Transform Properties
 * \{ */

static TransformProperties *v3d_transform_props_ensure(View3D *v3d)
{
  if (v3d->runtime.properties_storage == nullptr) {
    TransformProperties *tfp = MEM_new<TransformProperties>("TransformProperties");
    /* Construct C++ structures in otherwise zero initialized struct. */
    new (tfp) TransformProperties();

    v3d->runtime.properties_storage = tfp;
    v3d->runtime.properties_storage_free = [](void *properties_storage) {
      MEM_delete(static_cast<TransformProperties *>(properties_storage));
    };
  }
  return static_cast<TransformProperties *>(v3d->runtime.properties_storage);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Curves Selection Status
 * \{ */

struct CurvesPointSelectionStatus {
  TransformMedian_Curves median = {};
  Bounds<float3> select_bounds = median_bounds_init();
  int total = 0;
  int total_curve_points = 0;
  int total_nurbs_weights = 0;

  static CurvesPointSelectionStatus sum(const CurvesPointSelectionStatus &a,
                                        const CurvesPointSelectionStatus &b)
  {
    CurvesPointSelectionStatus result;
    add_v3_v3v3(result.median.location, a.median.location, b.median.location);
    result.select_bounds = bounds::merge(a.select_bounds, b.select_bounds);
    result.median.nurbs_weight = a.median.nurbs_weight + b.median.nurbs_weight;
    result.median.radius = a.median.radius + b.median.radius;
    result.median.tilt = a.median.tilt + b.median.tilt;
    result.total = a.total + b.total;
    result.total_curve_points = a.total_curve_points + b.total_curve_points;
    result.total_nurbs_weights = a.total_nurbs_weights + b.total_nurbs_weights;
    return result;
  }
};

/**
 * Points in a layer scaled to zero are left out of the median & size. The panel can't move them,
 * and scaling them would overwrite the layer-space coordinate on the zero axis.
 */
static bool grease_pencil_layer_is_skipped(const float4x4 &grease_pencil_layer_to_object)
{
  return math::determinant(float3x3(grease_pencil_layer_to_object)) == 0.0f;
}

/**
 * \param grease_pencil_layer_to_object: Grease pencil strokes are in layer space, the median &
 * bounds in object space. Null when the points are already in object space.
 */
static CurvesPointSelectionStatus init_curves_point_selection_status(
    const bke::CurvesGeometry &curves,
    const float4x4 *grease_pencil_layer_to_object,
    const float4x4 *bounds_matrix)
{
  using namespace ed::curves;

  if (curves.is_empty()) {
    return CurvesPointSelectionStatus();
  }
  auto to_object_space = [&](const float3 &co) {
    return grease_pencil_layer_to_object ?
               math::transform_point(*grease_pencil_layer_to_object, co) :
               co;
  };
  const OffsetIndices points_by_curve = curves.points_by_curve();
  const VArray<int8_t> curve_types = curves.curve_types();
  const std::optional<Span<float>> nurbs_weights = curves.nurbs_weights();
  const VArray<float> radius = curves.radius();
  const VArray<float> tilt = curves.tilt();
  const Span<float3> positions = curves.positions();

  IndexMaskMemory memory;
  const IndexMask selection = retrieve_selected_points(curves, memory);

  CurvesPointSelectionStatus status = threading::parallel_reduce(
      curves.curves_range(),
      512,
      CurvesPointSelectionStatus(),
      [&](const IndexRange range, const CurvesPointSelectionStatus &acc) {
        CurvesPointSelectionStatus value = acc;

        for (const int curve : range) {
          const IndexRange points = points_by_curve[curve];
          const CurveType curve_type = CurveType(curve_types[curve]);
          const bool is_nurbs = curve_type == CURVE_TYPE_NURBS;
          const IndexMask curve_selection = selection.slice_content(points);

          value.total += curve_selection.size();
          value.total_curve_points += curve_selection.size();

          curve_selection.foreach_index([&](const int point) {
            median_bounds_add(value.median.location,
                              value.select_bounds,
                              bounds_matrix,
                              to_object_space(positions[point]));
            value.total_nurbs_weights += is_nurbs;
            value.median.nurbs_weight += is_nurbs ?
                                             (nurbs_weights ? (*nurbs_weights)[point] : 1.0f) :
                                             0;
            value.median.radius += radius[point];
            value.median.tilt += tilt[point];
          });
        }
        return value;
      },
      CurvesPointSelectionStatus::sum);

  if (!curves.has_curve_with_type(CURVE_TYPE_BEZIER)) {
    return status;
  }

  const IndexMask bezier_points = bke::curves::curve_type_point_selection(
      curves, CURVE_TYPE_BEZIER, memory);

  auto add_handles = [&](StringRef selection_attribute, std::optional<Span<float3>> positions) {
    if (!positions) {
      return;
    }
    const IndexMask selection = retrieve_selected_points(
        curves, selection_attribute, bezier_points, memory);
    if (selection.is_empty()) {
      return;
    }

    status.total += selection.size();

    selection.foreach_index_optimized<int>([&](const int point) {
      median_bounds_add(status.median.location,
                        status.select_bounds,
                        bounds_matrix,
                        to_object_space((*positions)[point]));
    });
  };

  add_handles(".selection_handle_left", curves.handle_positions_left());
  add_handles(".selection_handle_right", curves.handle_positions_right());
  return status;
}

/**
 * Return the object to layer matrix.
 *
 * Layers scaled to zero are skipped by callers, see #grease_pencil_layer_is_skipped.
 * #invert_m4_m4_safe_ortho only guards against a near singular matrix that check misses.
 */
static float4x4 object_to_grease_pencil_layer_calc(const float4x4 &grease_pencil_layer_to_object)
{
  float4x4 object_to_grease_pencil_layer;
  invert_m4_m4_safe_ortho(object_to_grease_pencil_layer.ptr(),
                          grease_pencil_layer_to_object.ptr());
  return object_to_grease_pencil_layer;
}

/**
 * \param grease_pencil_layer_to_object: See #init_curves_point_selection_status. The median &
 * scale matrix are converted into layer space, cheaper than converting every point.
 */
static bool apply_to_curves_point_selection(const int tot,
                                            const TransformMedian_Curves &median,
                                            const TransformMedian_Curves &ve_median,
                                            const std::optional<float4x4> &dims_mat_object,
                                            const float4x4 *grease_pencil_layer_to_object,
                                            TransformCoordsOrig *coords_orig,
                                            bke::CurvesGeometry &curves)
{
  using namespace ed::curves;
  if (curves.is_empty()) {
    return false;
  }

  /* The median is a delta, with a single point selected it's absolute, see #apply_raw_diff_v3. */
  float3 median_location = median.location;
  float3 ve_median_location = ve_median.location;
  std::optional<float4x4> dims_mat = dims_mat_object;
  if (grease_pencil_layer_to_object) {
    const float4x4 object_to_grease_pencil_layer = object_to_grease_pencil_layer_calc(
        *grease_pencil_layer_to_object);
    median_location = math::transform_direction(object_to_grease_pencil_layer, median_location);
    ve_median_location = math::transform_point(object_to_grease_pencil_layer, ve_median_location);
    if (dims_mat) {
      dims_mat = object_to_grease_pencil_layer * (*dims_mat) * (*grease_pencil_layer_to_object);
    }
  }

  bool changed = false;

  const OffsetIndices points_by_curve = curves.points_by_curve();
  const VArray<int8_t> curve_types = curves.curve_types();
  const MutableSpan<float> nurbs_weights = median.nurbs_weight ? curves.nurbs_weights_for_write() :
                                                                 MutableSpan<float>{};
  const MutableSpan<float> radius = median.radius ? curves.radius_for_write() :
                                                    MutableSpan<float>{};
  const MutableSpan<float> tilt = median.tilt ? curves.tilt_for_write() : MutableSpan<float>{};

  IndexMaskMemory memory;
  const IndexMask selection = retrieve_selected_points(curves, memory);
  const bool update_dims = dims_mat.has_value();
  const bool update_location = !update_dims && (math::length_manhattan(median_location) > 0);
  MutableSpan<float3> positions = (update_location || update_dims) && !selection.is_empty() ?
                                      curves.positions_for_write() :
                                      MutableSpan<float3>();

  threading::parallel_for(curves.curves_range(), 512, [&](const IndexRange range) {
    for (const int curve : range) {
      const IndexRange points = points_by_curve[curve];
      const CurveType curve_type = CurveType(curve_types[curve]);
      const bool is_nurbs = curve_type == CURVE_TYPE_NURBS;
      const IndexMask curve_selection = selection.slice_content(points);

      if (!curve_selection.is_empty()) {
        changed = true;
      }

      curve_selection.foreach_index([&](const int point) {
        if (is_nurbs && median.nurbs_weight) {
          apply_raw_diff(&nurbs_weights[point], tot, ve_median.nurbs_weight, median.nurbs_weight);
          nurbs_weights[point] = math::clamp(nurbs_weights[point], 0.01f, 100.0f);
        }
        if (median.radius) {
          apply_raw_diff(&radius[point], tot, ve_median.radius, median.radius);
        }
        if (median.tilt) {
          apply_raw_diff(&tilt[point], tot, ve_median.tilt, median.tilt);
        }
        if (update_location) {
          apply_raw_diff_v3(positions[point], tot, ve_median_location, median_location);
        }
      });
    }
  });

  /* Serial, coordinates are stored & restored in visit order. */
  if (update_dims) {
    selection.foreach_index(
        [&](const int point) { coords_orig->apply(*dims_mat, positions[point]); });
  }

  /* Only location can be changed for Bezier handles. */
  if ((!update_location && !update_dims) || !curves.has_curve_with_type(CURVE_TYPE_BEZIER)) {
    return changed;
  }

  const IndexMask bezier_points = bke::curves::curve_type_point_selection(
      curves, CURVE_TYPE_BEZIER, memory);

  auto apply_to_handles = [&](StringRef selection_attribute, StringRef handles_attribute) {
    const IndexMask selection = retrieve_selected_points(
        curves, selection_attribute, bezier_points, memory);
    if (selection.is_empty()) {
      return;
    }

    bke::SpanAttributeWriter<float3> handles =
        curves.attributes_for_write().lookup_for_write_span<float3>(handles_attribute);
    if (update_location) {
      selection.foreach_index(
          [&](const int point) {
            apply_raw_diff_v3(handles.span[point], tot, ve_median_location, median_location);
          },
          exec_mode::grain_size(2048));
    }
    if (update_dims) {
      selection.foreach_index(
          [&](const int point) { coords_orig->apply(*dims_mat, handles.span[point]); });
    }
    handles.finish();

    changed = true;
  };

  apply_to_handles(".selection_handle_left", "handle_left");
  apply_to_handles(".selection_handle_right", "handle_right");

  if (changed) {
    curves.calculate_bezier_auto_handles();
  }

  return changed;
}

template<typename T> struct StatusValue {
  T value_sum;
  T value_max;

  static StatusValue sum(const StatusValue &a, const StatusValue &b)
  {
    return {
        a.value_sum + b.value_sum,
        math::max(a.value_max, b.value_max),
    };
  }
};

struct CurvesSelectionStatus {
  int curve_count = 0;
  int nurbs_count = 0;
  int bezier_count = 0;
  int poly_count = 0;

  int cyclic_count = 0;
  int nurbs_knot_mode_sum = 0;
  int nurbs_knot_mode_max = 0;
  int order_sum = 0;
  int order_max = 0;
  int resolution_sum = 0;
  int resolution_max = 0;

  StatusValue<float> fill_opacity;
  /* Use int for start_cap, end_cap and stroke_type, even though the underlying
   * attribute is int8_t. The statusvalue is used to hold the
   * summation of the value over all curves, so it needs the headroom.
   */
  StatusValue<int> start_cap;
  StatusValue<int> end_cap;
  StatusValue<float> softness;
  StatusValue<float> u_scale;
  StatusValue<float> aspect_ratio;
  StatusValue<int> stroke_type;

  static CurvesSelectionStatus sum(const CurvesSelectionStatus &a, const CurvesSelectionStatus &b)
  {
    return {
        a.curve_count + b.curve_count,
        a.nurbs_count + b.nurbs_count,
        a.bezier_count + b.bezier_count,
        a.poly_count + b.poly_count,
        a.cyclic_count + b.cyclic_count,
        a.nurbs_knot_mode_sum + b.nurbs_knot_mode_sum,
        std::max(a.nurbs_knot_mode_max, b.nurbs_knot_mode_max),
        a.order_sum + b.order_sum,
        std::max(a.order_max, b.order_max),
        a.resolution_sum + b.resolution_sum,
        std::max(a.resolution_max, b.resolution_max),
        StatusValue<float>::sum(a.fill_opacity, b.fill_opacity),
        StatusValue<int>::sum(a.start_cap, b.start_cap),
        StatusValue<int>::sum(a.end_cap, b.end_cap),
        StatusValue<float>::sum(a.softness, b.softness),
        StatusValue<float>::sum(a.u_scale, b.u_scale),
        StatusValue<float>::sum(a.aspect_ratio, b.aspect_ratio),
        StatusValue<int>::sum(a.stroke_type, b.stroke_type),
    };
  }
};

static CurvesSelectionStatus init_curves_selection_status(const bke::CurvesGeometry &curves)
{
  using namespace ed::curves;

  if (curves.is_empty()) {
    return CurvesSelectionStatus();
  }
  const VArray<int8_t> curve_types = curves.curve_types();
  const VArray<bool> cyclic = curves.cyclic();
  const VArray<int8_t> nurbs_knot_modes = curves.nurbs_knots_modes();
  const VArray<int8_t> orders = curves.nurbs_orders();
  const VArray<int> resolution = curves.resolution();

  IndexMaskMemory memory;
  const IndexMask selection = retrieve_selected_curves(curves, memory);

  return threading::parallel_reduce(
      curves.curves_range(),
      512,
      CurvesSelectionStatus(),
      [&](const IndexRange range, const CurvesSelectionStatus &acc) {
        CurvesSelectionStatus value = acc;

        selection.slice_content(range).foreach_index([&](const int curve) {
          const CurveType curve_type = CurveType(curve_types[curve]);
          const bool is_nurbs = curve_type == CURVE_TYPE_NURBS;
          const bool is_bezier = curve_type == CURVE_TYPE_BEZIER;
          const bool is_poly = curve_type == CURVE_TYPE_POLY;

          value.curve_count++;
          value.nurbs_count += is_nurbs;
          value.bezier_count += is_bezier;
          value.poly_count += is_poly;

          value.cyclic_count += cyclic[curve];

          const int order = is_nurbs ? orders[curve] : 0;
          value.order_sum += order;
          value.order_max = std::max(value.order_max, order);

          const int nurbs_knot_mode = is_nurbs ? nurbs_knot_modes[curve] : 0;
          value.nurbs_knot_mode_sum += nurbs_knot_mode;
          value.nurbs_knot_mode_max = std::max(value.nurbs_knot_mode_max, nurbs_knot_mode);

          const int res = resolution[curve];
          value.resolution_sum += res;
          value.resolution_max = std::max(value.resolution_max, res);
        });
        return value;
      },
      CurvesSelectionStatus::sum);
}

template<typename T>
static StatusValue<T> init_status_from_attribute(const blender::VArray<T> &attribute,
                                                 const blender::IndexMask &selection,
                                                 const T &default_value)
{
  using namespace blender;
  if (!attribute) {
    if (selection.is_empty()) {
      return {T(0), T(0)};
    }
    return {T(default_value * selection.size()), default_value};
  }

  return threading::parallel_reduce(
      selection.index_range(),
      512,
      StatusValue<T>(),
      [&](const IndexRange range, const StatusValue<T> &acc) {
        StatusValue<T> value = acc;

        selection.slice(range).foreach_index([&](const int curve) {
          const T attribute_value = attribute[curve];
          value.value_sum += attribute_value;
          value.value_max = math::max(value.value_max, attribute_value);
        });
        return value;
      },
      StatusValue<T>::sum);
}

static CurvesSelectionStatus init_grease_pencil_selection_status(
    const blender::bke::CurvesGeometry &curves)
{
  using namespace blender;
  using namespace ed::curves;

  if (curves.is_empty()) {
    return CurvesSelectionStatus();
  }

  IndexMaskMemory memory;
  const IndexMask selection = retrieve_selected_curves(curves, memory);
  const bke::AttributeAccessor attributes = curves.attributes();

  CurvesSelectionStatus status;

  status.fill_opacity = init_status_from_attribute(
      *attributes.lookup<float>("fill_opacity", bke::AttrDomain::Curve), selection, 1.0f);
  status.start_cap = init_status_from_attribute(
      *attributes.lookup<int>("start_cap", bke::AttrDomain::Curve),
      selection,
      int(GP_STROKE_CAP_TYPE_ROUND));
  status.end_cap = init_status_from_attribute(
      *attributes.lookup<int>("end_cap", bke::AttrDomain::Curve),
      selection,
      int(GP_STROKE_CAP_TYPE_ROUND));
  status.softness = init_status_from_attribute(
      *attributes.lookup<float>("softness", bke::AttrDomain::Curve), selection, 0.0f);
  status.u_scale = init_status_from_attribute(
      *attributes.lookup<float>("u_scale", bke::AttrDomain::Curve), selection, 1.0f);
  status.aspect_ratio = init_status_from_attribute(
      *attributes.lookup<float>("aspect_ratio", bke::AttrDomain::Curve), selection, 1.0f);

  const VArray<bool> hide_strokes = *attributes.lookup_or_default<bool>(
      "hide_stroke", bke::AttrDomain::Curve, false);
  const VArray<int> fill_ids = *attributes.lookup_or_default<int>(
      "fill_id", bke::AttrDomain::Curve, 0);

  status.stroke_type = init_status_from_attribute(
      VArray<int>::from_func(curves.curves_num(),
                             [&](const int64_t curve_i) {
                               const int fill_id = fill_ids[curve_i];
                               const bool hide_stroke = hide_strokes[curve_i];

                               if (fill_id != 0) {
                                 if (hide_stroke) {
                                   return int(bke::greasepencil::StrokeType::Fill);
                                 }
                                 return int(bke::greasepencil::StrokeType::Both);
                               }
                               return int(bke::greasepencil::StrokeType::Stroke);
                             }),
      selection,
      int(bke::greasepencil::StrokeType::Stroke));

  return status;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Edit Vertex Buttons
 * \{ */

static void calc_median_bmesh(BMesh &bm,
                              const float4x4 *bounds_matrix,
                              TransformMedian_Mesh &median,
                              Bounds<float3> &r_select_bounds,
                              int &tot,
                              int &totedgedata)
{
  BMVert *eve;
  BMEdge *eed;
  BMIter iter;

  const int cd_vert_bweight_offset = CustomData_get_offset_named(
      &bm.vdata, CD_PROP_FLOAT, "bevel_weight_vert");
  const int cd_vert_crease_offset = CustomData_get_offset_named(
      &bm.vdata, CD_PROP_FLOAT, "crease_vert");
  const int cd_vert_skin_offset = CustomData_get_offset_named(
      &bm.vdata, CD_PROP_FLOAT2, "skin_modifier_radius");
  const int cd_edge_bweight_offset = CustomData_get_offset_named(
      &bm.edata, CD_PROP_FLOAT, "bevel_weight_edge");
  const int cd_edge_crease_offset = CustomData_get_offset_named(
      &bm.edata, CD_PROP_FLOAT, "crease_edge");

  if (bm.totvertsel) {
    BM_ITER_MESH (eve, &iter, &bm, BM_VERTS_OF_MESH) {
      if (BM_elem_flag_test(eve, BM_ELEM_SELECT)) {
        tot++;
        median_bounds_add(median.location, r_select_bounds, bounds_matrix, eve->co);

        if (cd_vert_bweight_offset != -1) {
          median.bv_weight += BM_ELEM_CD_GET_FLOAT(eve, cd_vert_bweight_offset);
        }

        if (cd_vert_crease_offset != -1) {
          median.v_crease += BM_ELEM_CD_GET_FLOAT(eve, cd_vert_crease_offset);
        }

        if (cd_vert_skin_offset != -1) {
          const float2 *radius = static_cast<const float2 *>(
              BM_ELEM_CD_GET_VOID_P(eve, cd_vert_skin_offset));
          add_v2_v2(median.skin, *radius);
        }
      }
    }
  }

  if ((cd_edge_bweight_offset != -1) || (cd_edge_crease_offset != -1)) {
    if (bm.totedgesel) {
      BM_ITER_MESH (eed, &iter, &bm, BM_EDGES_OF_MESH) {
        if (BM_elem_flag_test(eed, BM_ELEM_SELECT)) {
          if (cd_edge_bweight_offset != -1) {
            median.be_weight += BM_ELEM_CD_GET_FLOAT(eed, cd_edge_bweight_offset);
          }

          if (cd_edge_crease_offset != -1) {
            median.e_crease += BM_ELEM_CD_GET_FLOAT(eed, cd_edge_crease_offset);
          }

          totedgedata++;
        }
      }
    }
  }
  else {
    totedgedata = bm.totedgesel;
  }
}

static void apply_median_to_bmesh(BMesh &bm,
                                  const TransformMedian_Mesh &median,
                                  const TransformMedian_Mesh &ve_median,
                                  const int tot,
                                  const bool apply_vcos,
                                  const FunctionRef<void(float co[3])> apply_coord_fn)
{
  BMIter iter;
  BMVert *eve;
  BMEdge *eed;

  int cd_vert_bweight_offset = -1;
  int cd_vert_crease_offset = -1;
  int cd_vert_skin_offset = -1;
  int cd_edge_bweight_offset = -1;
  int cd_edge_crease_offset = -1;

  float scale_bv_weight = 1.0f;
  float scale_v_crease = 1.0f;
  float scale_skin[2] = {1.0f, 1.0f};
  float scale_be_weight = 1.0f;
  float scale_e_crease = 1.0f;

  /* Vertices */

  if (apply_vcos || median.bv_weight || median.v_crease || median.skin[0] || median.skin[1]) {
    if (median.bv_weight) {
      if (!CustomData_has_layer_named(&bm.vdata, CD_PROP_FLOAT, "bevel_weight_vert")) {
        BM_data_layer_add_named(&bm, &bm.vdata, CD_PROP_FLOAT, "bevel_weight_vert");
      }
      cd_vert_bweight_offset = CustomData_get_offset_named(
          &bm.vdata, CD_PROP_FLOAT, "bevel_weight_vert");
      BLI_assert(cd_vert_bweight_offset != -1);

      scale_bv_weight = compute_scale_factor(ve_median.bv_weight, median.bv_weight);
    }

    if (median.v_crease) {
      if (!CustomData_has_layer_named(&bm.vdata, CD_PROP_FLOAT, "crease_vert")) {
        BM_data_layer_add_named(&bm, &bm.vdata, CD_PROP_FLOAT, "crease_vert");
      }
      cd_vert_crease_offset = CustomData_get_offset_named(&bm.vdata, CD_PROP_FLOAT, "crease_vert");
      BLI_assert(cd_vert_crease_offset != -1);

      scale_v_crease = compute_scale_factor(ve_median.v_crease, median.v_crease);
    }

    for (int i = 0; i < 2; i++) {
      if (median.skin[i]) {
        cd_vert_skin_offset = CustomData_get_offset_named(
            &bm.vdata, CD_PROP_FLOAT2, "skin_modifier_radius");
        BLI_assert(cd_vert_skin_offset != -1);

        if (ve_median.skin[i] != median.skin[i]) {
          scale_skin[i] = ve_median.skin[i] / (ve_median.skin[i] - median.skin[i]);
        }
      }
    }

    BM_ITER_MESH (eve, &iter, &bm, BM_VERTS_OF_MESH) {
      if (BM_elem_flag_test(eve, BM_ELEM_SELECT)) {
        apply_coord_fn(eve->co);

        if (cd_vert_bweight_offset != -1) {
          float *b_weight = static_cast<float *>(
              BM_ELEM_CD_GET_VOID_P(eve, cd_vert_bweight_offset));
          apply_scale_factor_clamp(b_weight, tot, ve_median.bv_weight, scale_bv_weight);
        }

        if (cd_vert_crease_offset != -1) {
          float *crease = static_cast<float *>(BM_ELEM_CD_GET_VOID_P(eve, cd_vert_crease_offset));
          apply_scale_factor_clamp(crease, tot, ve_median.v_crease, scale_v_crease);
        }

        if (cd_vert_skin_offset != -1) {
          float2 *radius = static_cast<float2 *>(BM_ELEM_CD_GET_VOID_P(eve, cd_vert_skin_offset));

          /* That one is not clamped to [0.0, 1.0]. */
          for (int i = 0; i < 2; i++) {
            if (median.skin[i] != 0.0f) {
              apply_scale_factor(
                  &(*radius)[i], tot, ve_median.skin[i], median.skin[i], scale_skin[i]);
            }
          }
        }
      }
    }
  }

  /* Edges */

  if (median.be_weight || median.e_crease) {
    if (median.be_weight) {
      if (!CustomData_has_layer_named(&bm.edata, CD_PROP_FLOAT, "bevel_weight_edge")) {
        BM_data_layer_add_named(&bm, &bm.edata, CD_PROP_FLOAT, "bevel_weight_edge");
      }
      cd_edge_bweight_offset = CustomData_get_offset_named(
          &bm.edata, CD_PROP_FLOAT, "bevel_weight_edge");
      BLI_assert(cd_edge_bweight_offset != -1);

      scale_be_weight = compute_scale_factor(ve_median.be_weight, median.be_weight);
    }

    if (median.e_crease) {
      if (!CustomData_has_layer_named(&bm.edata, CD_PROP_FLOAT, "crease_edge")) {
        BM_data_layer_add_named(&bm, &bm.edata, CD_PROP_FLOAT, "crease_edge");
      }
      cd_edge_crease_offset = CustomData_get_offset_named(&bm.edata, CD_PROP_FLOAT, "crease_edge");
      BLI_assert(cd_edge_crease_offset != -1);

      scale_e_crease = compute_scale_factor(ve_median.e_crease, median.e_crease);
    }

    BM_ITER_MESH (eed, &iter, &bm, BM_EDGES_OF_MESH) {
      if (BM_elem_flag_test(eed, BM_ELEM_SELECT)) {
        if (median.be_weight != 0.0f) {
          float *b_weight = static_cast<float *>(
              BM_ELEM_CD_GET_VOID_P(eed, cd_edge_bweight_offset));
          apply_scale_factor_clamp(b_weight, tot, ve_median.be_weight, scale_be_weight);
        }

        if (median.e_crease != 0.0f) {
          float *crease = static_cast<float *>(BM_ELEM_CD_GET_VOID_P(eed, cd_edge_crease_offset));
          apply_scale_factor_clamp(crease, tot, ve_median.e_crease, scale_e_crease);
        }
      }
    }
  }
}

static void v3d_editvertex_buts(
    const bContext *C, ui::Layout *layout, View3D *v3d, Object *ob, float lim)
{
  ui::Block *block = (layout) ? layout->absolute().block() : nullptr;
  TransformProperties *tfp = v3d_transform_props_ensure(v3d);
  TransformMedian median_basis, ve_median_basis;
  int tot, totedgedata, totcurvedata, totlattdata, totcurvebweight;
  /* Knots whose handles move with them, storing three coordinates not one. */
  int totcurvebezt = 0;
  int total_curve_points_data = 0;
  bool has_meshdata = false;
  bool has_skinradius = false;
  PointerRNA data_ptr;

  std::fill_n(reinterpret_cast<float *>(&median_basis), TRANSFORM_MEDIAN_ARRAY_LEN, 0.0f);
  tot = totedgedata = totcurvedata = totlattdata = totcurvebweight = 0;

  /* Measure the bounds in the space the dimensions are shown in, null for local. */
  const float4x4 *bounds_matrix = (v3d->flag & V3D_GLOBAL_STATS) ? &ob->object_to_world() :
                                                                   nullptr;
  Bounds<float3> select_bounds = median_bounds_init();

  if (ob->type == OB_MESH) {
    TransformMedian_Mesh &median = median_basis.mesh;
    Mesh *mesh = id_cast<Mesh *>(ob->data);
    BMesh *bm = BKE_editmesh_bmesh_ensure(mesh);
    calc_median_bmesh(*bm, bounds_matrix, median, select_bounds, tot, totedgedata);

    has_meshdata = (tot || totedgedata);
    has_skinradius = CustomData_has_layer_named(
        &bm->vdata, CD_PROP_FLOAT2, "skin_modifier_radius");
  }
  else if (ELEM(ob->type, OB_CURVES_LEGACY, OB_SURF)) {
    TransformMedian_Curve *median = &median_basis.curve;
    Curve *cu = id_cast<Curve *>(ob->data);
    BPoint *bp;
    BezTriple *bezt;
    int a;
    ListBaseT<Nurb> *nurbs = BKE_curve_editNurbs_get(cu);
    StructRNA *seltype = nullptr;
    void *selp = nullptr;

    for (Nurb &nu : *nurbs) {
      if (nu.type == CU_BEZIER) {
        bezt = nu.bezt;
        a = nu.pntsu;
        while (a--) {
          if (bezt->f2 & SELECT) {
            median_bounds_add(median->location, select_bounds, bounds_matrix, bezt->vec[1]);
            tot++;
            totcurvebezt++;
            median->weight += bezt->weight;
            median->radius += bezt->radius;
            median->tilt += bezt->tilt;
            if (!totcurvedata) { /* I.e. first time... */
              selp = bezt;
              seltype = RNA_BezierSplinePoint;
            }
            totcurvedata++;
          }
          else {
            if (bezt->f1 & SELECT) {
              median_bounds_add(median->location, select_bounds, bounds_matrix, bezt->vec[0]);
              tot++;
            }
            if (bezt->f3 & SELECT) {
              median_bounds_add(median->location, select_bounds, bounds_matrix, bezt->vec[2]);
              tot++;
            }
          }
          bezt++;
        }
      }
      else {
        bp = nu.bp;
        a = nu.pntsu * nu.pntsv;
        while (a--) {
          if (bp->f1 & SELECT) {
            median_bounds_add(median->location, select_bounds, bounds_matrix, bp->vec);
            median->b_weight += bp->vec[3];
            totcurvebweight++;
            tot++;
            median->weight += bp->weight;
            median->radius += bp->radius;
            median->tilt += bp->tilt;
            if (!totcurvedata) { /* I.e. first time... */
              selp = bp;
              seltype = RNA_SplinePoint;
            }
            totcurvedata++;
          }
          bp++;
        }
      }
    }

    if (totcurvedata == 1) {
      data_ptr = RNA_pointer_create_discrete(&cu->id, seltype, selp);
    }
  }
  else if (ob->type == OB_LATTICE) {
    Lattice *lt = id_cast<Lattice *>(ob->data);
    TransformMedian_Lattice *median = &median_basis.lattice;
    BPoint *bp;
    int a;
    StructRNA *seltype = nullptr;
    void *selp = nullptr;

    a = lt->editlatt->latt->pntsu * lt->editlatt->latt->pntsv * lt->editlatt->latt->pntsw;
    bp = lt->editlatt->latt->def;
    while (a--) {
      if (bp->f1 & SELECT) {
        median_bounds_add(median->location, select_bounds, bounds_matrix, bp->vec);
        tot++;
        median->weight += bp->weight;
        if (!totlattdata) { /* I.e. first time... */
          selp = bp;
          seltype = RNA_LatticePoint;
        }
        totlattdata++;
      }
      bp++;
    }

    if (totlattdata == 1) {
      data_ptr = RNA_pointer_create_discrete(&lt->id, seltype, selp);
    }
  }
  else if (ELEM(ob->type, OB_GREASE_PENCIL, OB_CURVES)) {
    CurvesPointSelectionStatus status;

    if (ob->type == OB_GREASE_PENCIL) {
      using namespace ed::greasepencil;
      using namespace ed::curves;
      Scene &scene = *CTX_data_scene(C);
      GreasePencil &grease_pencil = *id_cast<GreasePencil *>(ob->data);
      Vector<MutableDrawingInfo> drawings = retrieve_editable_drawings(scene, grease_pencil);

      status = threading::parallel_reduce(
          drawings.index_range(),
          1L,
          CurvesPointSelectionStatus(),
          [&](const IndexRange range, const CurvesPointSelectionStatus &acc) {
            CurvesPointSelectionStatus value = acc;
            for (const int drawing : range) {
              const MutableDrawingInfo &info = drawings[drawing];
              const float4x4 grease_pencil_layer_to_object =
                  grease_pencil.layer(info.layer_index).to_object_space(*ob);
              if (grease_pencil_layer_is_skipped(grease_pencil_layer_to_object)) {
                continue;
              }
              value = CurvesPointSelectionStatus::sum(
                  value,
                  init_curves_point_selection_status(
                      info.drawing.strokes(), &grease_pencil_layer_to_object, bounds_matrix));
            }
            return value;
          },
          CurvesPointSelectionStatus::sum);
    }
    else {
      using namespace ed::curves;
      const Curves &curves_id = *id_cast<Curves *>(ob->data);
      status = init_curves_point_selection_status(
          curves_id.geometry.wrap(), nullptr, bounds_matrix);
    }

    TransformMedian_Curves &median = median_basis.curves;
    median = status.median;
    select_bounds = status.select_bounds;
    tot = status.total;
    total_curve_points_data = status.total_curve_points;
    totcurvebweight = status.total_nurbs_weights;
  }

  if (tot == 0) {
    uiDefBut(block,
             ui::ButtonType::Label,
             IFACE_("Nothing selected"),
             0,
             130,
             200,
             20,
             nullptr,
             0,
             0,
             "");
    return;
  }

  /* Location, X/Y/Z */
  mul_v3_fl(median_basis.generic.location, 1.0f / float(tot));
  if (v3d->flag & V3D_GLOBAL_STATS) {
    mul_m4_v3(ob->object_to_world().ptr(), median_basis.generic.location);
  }

  if (has_meshdata) {
    TransformMedian_Mesh *median = &median_basis.mesh;
    if (totedgedata) {
      median->e_crease /= float(totedgedata);
      median->be_weight /= float(totedgedata);
    }
    if (tot) {
      median->bv_weight /= float(tot);
      median->v_crease /= float(tot);
      if (has_skinradius) {
        median->skin[0] /= float(tot);
        median->skin[1] /= float(tot);
      }
    }
  }
  else if (total_curve_points_data) {
    TransformMedian_Curves &median = median_basis.curves;
    if (totcurvebweight) {
      median.nurbs_weight /= totcurvebweight;
    }
    median.radius /= total_curve_points_data;
    median.tilt /= total_curve_points_data;
  }
  else if (totcurvedata) {
    TransformMedian_Curve *median = &median_basis.curve;
    if (totcurvebweight) {
      median->b_weight /= float(totcurvebweight);
    }
    median->weight /= float(totcurvedata);
    median->radius /= float(totcurvedata);
    median->tilt /= float(totcurvedata);
  }
  else if (totlattdata) {
    TransformMedian_Lattice *median = &median_basis.lattice;
    median->weight /= float(totlattdata);
  }

  if (block) { /* buttons */
    ui::Button *but;
    int yi = 200;
    const float tilt_limit = DEG2RADF(21600.0f);
    const int butw = 200;
    const int buth = 20 * UI_SCALE_FAC;
    const int but_margin = 2;
    const char *c;

    memcpy(&tfp->ve_median, &median_basis, sizeof(tfp->ve_median));
    /* Refresh both even when the buttons below are hidden,
     * any difference between them reads as an edit, see `ve_dims_prev`. */
    tfp->ve_dims = select_bounds.size();
    tfp->ve_dims_prev = tfp->ve_dims;

    block_align_begin(block);
    if (tot == 1) {
      if (totcurvedata) {
        /* Curve */
        c = IFACE_("Control Point:");
      }
      else if (ELEM(ob->type, OB_CURVES, OB_GREASE_PENCIL)) {
        c = IFACE_("Point:");
      }
      else {
        /* Mesh or lattice */
        c = IFACE_("Vertex:");
      }
    }
    else {
      c = IFACE_("Median:");
    }
    uiDefBut(block, ui::ButtonType::Label, c, 0, yi -= buth, butw, buth, nullptr, 0, 0, "");

    block_align_begin(block);

    /* Should be no need to translate these. */
    but = uiDefButV(block,
                    ui::ButtonType::Num,
                    IFACE_("X:"),
                    0,
                    yi -= buth,
                    butw,
                    buth,
                    &tfp->ve_median.generic.location[0],
                    -lim,
                    lim,
                    "");
    button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
    ui::button_func_set(
        but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
    button_number_step_size_set(but, 10);
    button_number_precision_set(but, RNA_TRANSLATION_PREC_DEFAULT);
    button_unit_type_set(but, PROP_UNIT_LENGTH);
    but = uiDefButV(block,
                    ui::ButtonType::Num,
                    IFACE_("Y:"),
                    0,
                    yi -= buth,
                    butw,
                    buth,
                    &tfp->ve_median.generic.location[1],
                    -lim,
                    lim,
                    "");
    button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
    ui::button_func_set(
        but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
    button_number_step_size_set(but, 10);
    button_number_precision_set(but, RNA_TRANSLATION_PREC_DEFAULT);
    button_unit_type_set(but, PROP_UNIT_LENGTH);
    but = uiDefButV(block,
                    ui::ButtonType::Num,
                    IFACE_("Z:"),
                    0,
                    yi -= buth,
                    butw,
                    buth,
                    &tfp->ve_median.generic.location[2],
                    -lim,
                    lim,
                    "");
    button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
    ui::button_func_set(
        but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
    button_number_step_size_set(but, 10);
    button_number_precision_set(but, RNA_TRANSLATION_PREC_DEFAULT);
    button_unit_type_set(but, PROP_UNIT_LENGTH);

    if (totcurvebweight == tot) {
      float &weight = ELEM(ob->type, OB_CURVES, OB_GREASE_PENCIL) ?
                          tfp->ve_median.curves.nurbs_weight :
                          tfp->ve_median.curve.b_weight;
      but = uiDefButV(block,
                      ui::ButtonType::Num,
                      IFACE_("W:"),
                      0,
                      yi -= buth,
                      butw,
                      buth,
                      &weight,
                      0.01,
                      100.0,
                      "");
      button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
      ui::button_func_set(
          but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
      button_number_step_size_set(but, 1);
      button_number_precision_set(but, 3);
    }
    block_align_end(block);

    /* A single point always has a zero size, the buttons would only show zeros. */
    if (tot > 1) {
      const StringRef dims_tip = TIP_(
          "Size of the selection, editing scales it about the transform pivot point");
      uiDefBut(block,
               ui::ButtonType::Label,
               IFACE_("Dimensions:"),
               0,
               yi -= buth + but_margin,
               butw,
               buth,
               nullptr,
               0,
               0,
               "");

      block_align_begin(block);
      for (int i = 0; i < 3; i++) {
        const char text[3] = {char('X' + i), ':', '\0'};
        but = uiDefButV(block,
                        ui::ButtonType::Num,
                        text,
                        0,
                        yi -= buth,
                        butw,
                        buth,
                        &tfp->ve_dims[i],
                        0.0f,
                        lim,
                        dims_tip);
        button_interaction_id_set(but, B_TRANSFORM_PANEL_ELEM_DIMS);
        ui::button_func_set(
            but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_ELEM_DIMS); });
        button_number_step_size_set(but, 10);
        button_number_precision_set(but, 3);
        button_unit_type_set(but, PROP_UNIT_LENGTH);
      }
      block_align_end(block);
    }

    block_align_begin(block);
    but = uiDefButBit(block,
                      ui::ButtonType::Toggle,
                      V3D_GLOBAL_STATS,
                      IFACE_("Global"),
                      0,
                      yi -= buth + but_margin,
                      100,
                      buth,
                      &v3d->flag,
                      0,
                      0,
                      TIP_("Displays global values"));
    ui::button_func_set(but, [](bContext &C) { ED_area_tag_redraw(CTX_wm_area(&C)); });
    but = uiDefButBit(block,
                      ui::ButtonType::ToggleN,
                      V3D_GLOBAL_STATS,
                      IFACE_("Local"),
                      100,
                      yi,
                      100,
                      buth,
                      &v3d->flag,
                      0,
                      0,
                      TIP_("Displays local values"));
    ui::button_func_set(but, [](bContext &C) { ED_area_tag_redraw(CTX_wm_area(&C)); });
    block_align_end(block);

    /* Meshes... */
    if (has_meshdata) {
      TransformMedian_Mesh *ve_median = &tfp->ve_median.mesh;
      if (tot) {
        uiDefBut(block,
                 ui::ButtonType::Label,
                 tot == 1 ? IFACE_("Vertex Data:") : IFACE_("Vertices Data:"),
                 0,
                 yi -= buth + but_margin,
                 butw,
                 buth,
                 nullptr,
                 0.0,
                 0.0,
                 "");
        /* customdata layer added on demand */
        but = uiDefButV(block,
                        ui::ButtonType::Num,
                        tot == 1 ? IFACE_("Bevel Weight:") : IFACE_("Mean Bevel Weight:"),
                        0,
                        yi -= buth + but_margin,
                        butw,
                        buth,
                        &ve_median->bv_weight,
                        0.0,
                        1.0,
                        TIP_("Vertex weight used by Bevel modifier"));
        button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
        ui::button_func_set(
            but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
        button_number_step_size_set(but, 1);
        button_number_precision_set(but, 2);
        /* customdata layer added on demand */
        but = uiDefButV(block,
                        ui::ButtonType::Num,
                        tot == 1 ? IFACE_("Vertex Crease:") : IFACE_("Mean Vertex Crease:"),
                        0,
                        yi -= buth + but_margin,
                        butw,
                        buth,
                        &ve_median->v_crease,
                        0.0,
                        1.0,
                        TIP_("Weight used by the Subdivision Surface modifier"));
        button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
        ui::button_func_set(
            but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
        button_number_step_size_set(but, 1);
        button_number_precision_set(but, 2);
      }
      if (has_skinradius) {
        block_align_begin(block);
        but = uiDefButV(block,
                        ui::ButtonType::Num,
                        tot == 1 ? IFACE_("Radius X:") : IFACE_("Mean Radius X:"),
                        0,
                        yi -= buth + but_margin,
                        butw,
                        buth,
                        &ve_median->skin[0],
                        0.0,
                        100.0,
                        TIP_("X radius used by Skin modifier"));
        button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
        ui::button_func_set(
            but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
        button_number_step_size_set(but, 1);
        button_number_precision_set(but, 3);
        but = uiDefButV(block,
                        ui::ButtonType::Num,
                        tot == 1 ? IFACE_("Radius Y:") : IFACE_("Mean Radius Y:"),
                        0,
                        yi -= buth + but_margin,
                        butw,
                        buth,
                        &ve_median->skin[1],
                        0.0,
                        100.0,
                        TIP_("Y radius used by Skin modifier"));
        button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
        ui::button_func_set(
            but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
        button_number_step_size_set(but, 1);
        button_number_precision_set(but, 3);
        block_align_end(block);
      }
      if (totedgedata) {
        uiDefBut(block,
                 ui::ButtonType::Label,
                 totedgedata == 1 ? IFACE_("Edge Data:") : IFACE_("Edges Data:"),
                 0,
                 yi -= buth + but_margin,
                 butw,
                 buth,
                 nullptr,
                 0.0,
                 0.0,
                 "");
        /* customdata layer added on demand */
        but = uiDefButV(block,
                        ui::ButtonType::Num,
                        totedgedata == 1 ? IFACE_("Bevel Weight:") : IFACE_("Mean Bevel Weight:"),
                        0,
                        yi -= buth + but_margin,
                        butw,
                        buth,
                        &ve_median->be_weight,
                        0.0,
                        1.0,
                        TIP_("Edge weight used by Bevel modifier"));
        button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
        ui::button_func_set(
            but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
        button_number_step_size_set(but, 1);
        button_number_precision_set(but, 2);
        /* customdata layer added on demand */
        but = uiDefButV(block,
                        ui::ButtonType::Num,
                        totedgedata == 1 ? IFACE_("Crease:") : IFACE_("Mean Crease:"),
                        0,
                        yi -= buth + but_margin,
                        butw,
                        buth,
                        &ve_median->e_crease,
                        0.0,
                        1.0,
                        TIP_("Weight used by the Subdivision Surface modifier"));
        button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
        ui::button_func_set(
            but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
        button_number_step_size_set(but, 1);
        button_number_precision_set(but, 2);
      }
    }
    /* Curve or GP... */
    else if (total_curve_points_data) {
      const bool is_single = total_curve_points_data == 1;
      TransformMedian_Curves *ve_median = &tfp->ve_median.curves;

      but = uiDefButV(block,
                      ui::ButtonType::Num,
                      is_single ? IFACE_("Radius:") : IFACE_("Mean Radius:"),
                      0,
                      yi -= buth + but_margin,
                      butw,
                      buth,
                      &ve_median->radius,
                      0.0,
                      100.0,
                      is_single ?
                          std::nullopt :
                          std::optional<StringRef>{TIP_("Radius of curve control points")});
      button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
      ui::button_func_set(
          but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
      button_number_step_size_set(but, 1);
      button_number_precision_set(but, 3);
      but = uiDefButV(block,
                      ui::ButtonType::Num,
                      is_single ? IFACE_("Tilt:") : IFACE_("Mean Tilt:"),
                      0,
                      yi -= buth + but_margin,
                      butw,
                      buth,
                      &ve_median->tilt,
                      -tilt_limit,
                      tilt_limit,
                      is_single ? std::nullopt :
                                  std::optional<StringRef>{TIP_("Tilt of curve control points")});
      button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
      ui::button_func_set(
          but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
      button_number_step_size_set(but, 1);
      button_number_precision_set(but, 3);
      button_unit_type_set(but, PROP_UNIT_ROTATION);
    }
    /* Curve... */
    else if (totcurvedata) {
      TransformMedian_Curve *ve_median = &tfp->ve_median.curve;
      if (totcurvedata == 1) {
        but = uiDefButR(block,
                        ui::ButtonType::Num,
                        IFACE_("Weight:"),
                        0,
                        yi -= buth + but_margin,
                        butw,
                        buth,
                        &data_ptr,
                        "weight_softbody",
                        0,
                        0.0,
                        1.0,
                        std::nullopt);
        button_number_step_size_set(but, 1);
        button_number_precision_set(but, 3);
        but = uiDefButR(block,
                        ui::ButtonType::Num,
                        IFACE_("Radius:"),
                        0,
                        yi -= buth + but_margin,
                        butw,
                        buth,
                        &data_ptr,
                        "radius",
                        0,
                        0.0,
                        100.0,
                        std::nullopt);
        button_number_step_size_set(but, 1);
        button_number_precision_set(but, 3);
        but = uiDefButR(block,
                        ui::ButtonType::Num,
                        IFACE_("Tilt:"),
                        0,
                        yi -= buth + but_margin,
                        butw,
                        buth,
                        &data_ptr,
                        "tilt",
                        0,
                        -tilt_limit,
                        tilt_limit,
                        std::nullopt);
        button_number_step_size_set(but, 1);
        button_number_precision_set(but, 3);
      }
      else if (totcurvedata > 1) {
        but = uiDefButV(block,
                        ui::ButtonType::Num,
                        IFACE_("Mean Weight:"),
                        0,
                        yi -= buth + but_margin,
                        butw,
                        buth,
                        &ve_median->weight,
                        0.0,
                        1.0,
                        TIP_("Weight used for Soft Body Goal"));
        button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
        ui::button_func_set(
            but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
        button_number_step_size_set(but, 1);
        button_number_precision_set(but, 3);
        but = uiDefButV(block,
                        ui::ButtonType::Num,
                        IFACE_("Mean Radius:"),
                        0,
                        yi -= buth + but_margin,
                        butw,
                        buth,
                        &ve_median->radius,
                        0.0,
                        100.0,
                        TIP_("Radius of curve control points"));
        button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
        ui::button_func_set(
            but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
        button_number_step_size_set(but, 1);
        button_number_precision_set(but, 3);
        but = uiDefButV(block,
                        ui::ButtonType::Num,
                        IFACE_("Mean Tilt:"),
                        0,
                        yi -= buth + but_margin,
                        butw,
                        buth,
                        &ve_median->tilt,
                        -tilt_limit,
                        tilt_limit,
                        TIP_("Tilt of curve control points"));
        button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
        ui::button_func_set(
            but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
        button_number_step_size_set(but, 1);
        button_number_precision_set(but, 3);
        button_unit_type_set(but, PROP_UNIT_ROTATION);
      }
    }
    /* Lattice... */
    else if (totlattdata) {
      TransformMedian_Lattice *ve_median = &tfp->ve_median.lattice;
      if (totlattdata == 1) {
        but = uiDefButR(block,
                        ui::ButtonType::Num,
                        IFACE_("Weight:"),
                        0,
                        yi -= buth + but_margin,
                        butw,
                        buth,
                        &data_ptr,
                        "weight_softbody",
                        0,
                        0.0,
                        1.0,
                        std::nullopt);
        button_number_step_size_set(but, 1);
        button_number_precision_set(but, 3);
      }
      else if (totlattdata > 1) {
        but = uiDefButV(block,
                        ui::ButtonType::Num,
                        IFACE_("Mean Weight:"),
                        0,
                        yi -= buth + but_margin,
                        butw,
                        buth,
                        &ve_median->weight,
                        0.0,
                        1.0,
                        TIP_("Weight used for Soft Body Goal"));
        button_interaction_id_set(but, B_TRANSFORM_PANEL_MEDIAN);
        ui::button_func_set(
            but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_MEDIAN); });
        button_number_step_size_set(but, 1);
        button_number_precision_set(but, 3);
      }
    }

    block_align_end(block);

    /* Not only for meshes, the callbacks also free the original coordinates. */
    ui::BlockInteraction_CallbackData callback_data{};
    callback_data.begin_fn = transform_panel_interaction_begin_fn;
    callback_data.end_fn = transform_panel_interaction_end_fn;
    callback_data.update_fn = transform_panel_interaction_update_fn;
    callback_data.arg1 = ob;
    block_interaction_set(block, &callback_data);
  }
  else {
    /* Getting here (via #do_view3d_region_buttons()) if the above buttons return
     * B_TRANSFORM_PANEL_MEDIAN, so either when multiple elements are selected or no RNA buttons
     * are used. Either way, we are now setting values directly (not via RNA buttons) and thus lack
     * automatic RNA updates. We could run the actual RNA updates (creating a PointerRNA, finding
     * the specific PropertyRNA and calling #RNA_property_update()), but for one, this creates a
     * lot of noisy code and secondly, it also would not work for bmesh (since that has no RNA
     * updates). Instead, just run the corresponding notifiers and dependency graph tagging (see
     * for each object type below). */
    memcpy(&ve_median_basis, &tfp->ve_median, sizeof(tfp->ve_median));

    if (v3d->flag & V3D_GLOBAL_STATS) {
      invert_m4_m4(ob->runtime->world_to_object.ptr(), ob->object_to_world().ptr());
      mul_m4_v3(ob->world_to_object().ptr(), median_basis.generic.location);
      mul_m4_v3(ob->world_to_object().ptr(), ve_median_basis.generic.location);
    }
    sub_vn_vnvn(reinterpret_cast<float *>(&median_basis),
                reinterpret_cast<float *>(&ve_median_basis),
                reinterpret_cast<float *>(&median_basis),
                TRANSFORM_MEDIAN_ARRAY_LEN);

    /* None unless a dimension button was edited. The bounds check is paranoid, a non-zero `tot`
     * implies they're set, however an unset range reads as a negative (infinite) size. */
    std::optional<float4x4> dims_mat;
    TransformCoordsOrig *coords_orig = tfp->coords_orig ? &*tfp->coords_orig : nullptr;
    if (median_bounds_is_set(select_bounds)) {
      const float3 dims_new = tfp->ve_dims;
      if ((coords_orig == nullptr) && (dims_new != tfp->ve_dims_prev)) {
        /* The first update runs before anything is scaled, so this size is the original. */
        const Scene *scene = CTX_data_scene(C);
        float3 pivot;
        if (ed::transform::calc_pivot_pos(C, scene->toolsettings->transform_pivot_point, pivot)) {
          coords_orig = &tfp->coords_orig.emplace();
          coords_orig->dims = select_bounds.size();
          coords_orig->pivot = pivot;
          coords_orig->coords.reinitialize(tot + (totcurvebezt * 2));
        }
      }
      if (coords_orig) {
        dims_mat = median_dims_scale_matrix_calc(
            *ob, bounds_matrix, coords_orig->pivot, coords_orig->dims, dims_new);
        if (dims_mat) {
          coords_orig->coords_index = 0;
        }
      }
    }

    /* Note with a single element selected, we always do. */
    const bool apply_vcos = (tot == 1) || dims_mat.has_value() ||
                            (len_squared_v3(median_basis.generic.location) != 0.0f);

    /* Scaling takes the coordinate from the drag start.
     *
     * NOTE(@ideasman42): dragging location & dimensions together isn't supported,
     * dimensions take priority and location edits are ignored.
     * Preventing both being dragged at once is possible, however the buttons are far apart
     * so this is unlikely in practice and not worth the hassle. */
    auto apply_coord_fn = [&](float co[3]) {
      if (dims_mat) {
        coords_orig->apply(*dims_mat, *reinterpret_cast<float3 *>(co));
      }
      else if (apply_vcos) {
        apply_raw_diff_v3(
            co, tot, ve_median_basis.generic.location, median_basis.generic.location);
      }
    };

    if ((ob->type == OB_MESH) &&
        (apply_vcos || median_basis.mesh.bv_weight || median_basis.mesh.v_crease ||
         median_basis.mesh.skin[0] || median_basis.mesh.skin[1] || median_basis.mesh.be_weight ||
         median_basis.mesh.e_crease))
    {
      const TransformMedian_Mesh &median = median_basis.mesh;
      const TransformMedian_Mesh &ve_median = ve_median_basis.mesh;
      Mesh *mesh = id_cast<Mesh *>(ob->data);
      BMesh *bm = BKE_editmesh_bmesh_ensure(mesh);
      apply_median_to_bmesh(*bm, median, ve_median, tot, apply_vcos, apply_coord_fn);

      if (apply_vcos) {
        /* Tell the update callback to run. */
        tfp->tag_for_update = true;
      }

      /* We basically want the same update as in #EDBM_update(), so keep in sync. */
      WM_main_add_notifier(NC_GEOM | ND_DATA, &mesh->id);
    }
    else if (ELEM(ob->type, OB_CURVES_LEGACY, OB_SURF) &&
             (apply_vcos || median_basis.curve.b_weight || median_basis.curve.weight ||
              median_basis.curve.radius || median_basis.curve.tilt))
    {
      const TransformMedian_Curve *median = &median_basis.curve,
                                  *ve_median = &ve_median_basis.curve;
      Curve *cu = id_cast<Curve *>(ob->data);
      BPoint *bp;
      BezTriple *bezt;
      int a;
      ListBaseT<Nurb> *nurbs = BKE_curve_editNurbs_get(cu);
      const float scale_w = compute_scale_factor(ve_median->weight, median->weight);

      for (Nurb &nu : *nurbs) {
        if (nu.type == CU_BEZIER) {
          for (a = nu.pntsu, bezt = nu.bezt; a--; bezt++) {
            if (bezt->f2 & SELECT) {
              if (dims_mat) {
                for (const int i : IndexRange(3)) {
                  coords_orig->apply(*dims_mat, *reinterpret_cast<float3 *>(bezt->vec[i]));
                }
              }
              else if (apply_vcos) {
                /* Here we always have to use the diff... :/
                 * Cannot avoid some glitches when going e.g. from 3 to 0.0001 (see #37327),
                 * unless we use doubles.
                 */
                add_v3_v3(bezt->vec[0], median->location);
                add_v3_v3(bezt->vec[1], median->location);
                add_v3_v3(bezt->vec[2], median->location);
              }
              if (median->weight) {
                apply_scale_factor_clamp(&bezt->weight, tot, ve_median->weight, scale_w);
              }
              if (median->radius) {
                apply_raw_diff(&bezt->radius, tot, ve_median->radius, median->radius);
              }
              if (median->tilt) {
                apply_raw_diff(&bezt->tilt, tot, ve_median->tilt, median->tilt);
              }
            }
            else if (apply_vcos) {
              /* Handles can only have their coordinates changed here. */
              if (bezt->f1 & SELECT) {
                apply_coord_fn(bezt->vec[0]);
              }
              if (bezt->f3 & SELECT) {
                apply_coord_fn(bezt->vec[2]);
              }
            }
          }
        }
        else {
          for (a = nu.pntsu * nu.pntsv, bp = nu.bp; a--; bp++) {
            if (bp->f1 & SELECT) {
              apply_coord_fn(bp->vec);
              if (median->b_weight) {
                apply_raw_diff(&bp->vec[3], tot, ve_median->b_weight, median->b_weight);
              }
              if (median->weight) {
                apply_scale_factor_clamp(&bp->weight, tot, ve_median->weight, scale_w);
              }
              if (median->radius) {
                apply_raw_diff(&bp->radius, tot, ve_median->radius, median->radius);
              }
              if (median->tilt) {
                apply_raw_diff(&bp->tilt, tot, ve_median->tilt, median->tilt);
              }
            }
          }
        }
        if (CU_IS_2D(cu)) {
          BKE_nurb_project_2d(&nu);
        }
        /* In the case of weight, tilt or radius (these don't change positions),
         * don't change handle types. */
        if ((nu.type == CU_BEZIER) && apply_vcos) {
          BKE_nurb_handles_test(&nu, NURB_HANDLE_TEST_EACH, false); /* test for bezier too */
        }
        /* We basically want the same update as in #rna_Curve_update_data_id(), so keep in sync. */
        WM_main_add_notifier(NC_GEOM | ND_DATA, &cu->id);
      }
    }
    else if ((ob->type == OB_LATTICE) && (apply_vcos || median_basis.lattice.weight)) {
      const TransformMedian_Lattice *median = &median_basis.lattice,
                                    *ve_median = &ve_median_basis.lattice;
      Lattice *lt = id_cast<Lattice *>(ob->data);
      BPoint *bp;
      int a;
      const float scale_w = compute_scale_factor(ve_median->weight, median->weight);

      a = lt->editlatt->latt->pntsu * lt->editlatt->latt->pntsv * lt->editlatt->latt->pntsw;
      bp = lt->editlatt->latt->def;
      while (a--) {
        if (bp->f1 & SELECT) {
          apply_coord_fn(bp->vec);
          if (median->weight) {
            apply_scale_factor_clamp(&bp->weight, tot, ve_median->weight, scale_w);
          }
        }
        bp++;
      }
      /* We basically want the same update as in #rna_Lattice_update_data(), so keep in sync. */
      WM_main_add_notifier(NC_GEOM | ND_DATA, &lt->id);
    }
    else if (ob->type == OB_GREASE_PENCIL &&
             (apply_vcos || median_basis.curves.nurbs_weight || median_basis.curves.radius ||
              median_basis.curves.tilt))
    {
      using namespace ed::greasepencil;
      using namespace ed::curves;
      Scene &scene = *CTX_data_scene(C);
      GreasePencil &grease_pencil = *id_cast<GreasePencil *>(ob->data);
      Vector<MutableDrawingInfo> drawings = retrieve_editable_drawings(scene, grease_pencil);

      auto apply_drawing = [&](const MutableDrawingInfo &info) {
        bke::CurvesGeometry &curves = info.drawing.strokes_for_write();
        const float4x4 grease_pencil_layer_to_object =
            grease_pencil.layer(info.layer_index).to_object_space(*ob);
        /* Must match the measurement, #tot and #coords_orig only count these points. */
        if (grease_pencil_layer_is_skipped(grease_pencil_layer_to_object)) {
          return;
        }
        if (apply_to_curves_point_selection(tot,
                                            median_basis.curves,
                                            ve_median_basis.curves,
                                            dims_mat,
                                            &grease_pencil_layer_to_object,
                                            coords_orig,
                                            curves))
        {
          info.drawing.tag_positions_changed();
        }
      };
      if (dims_mat) {
        /* `coords_orig` stores one coordinate per point in visit order, so `drawings`
         * must be visited serially and in the same order on every update. */
        for (const MutableDrawingInfo &info : drawings) {
          apply_drawing(info);
        }
      }
      else {
        threading::parallel_for_each(drawings, apply_drawing);
      }
      /* We basically want the same update as in #rna_grease_pencil_update(), so keep in sync. */
      WM_main_add_notifier(NC_GPENCIL | NA_EDITED, &grease_pencil.id);
    }
    else if (ob->type == OB_CURVES && (apply_vcos || median_basis.curves.nurbs_weight ||
                                       median_basis.curves.radius || median_basis.curves.tilt))
    {
      using namespace ed::curves;
      Curves &curves_id = *id_cast<Curves *>(ob->data);
      bke::CurvesGeometry &curves = curves_id.geometry.wrap();
      if (apply_to_curves_point_selection(tot,
                                          median_basis.curves,
                                          ve_median_basis.curves,
                                          dims_mat,
                                          nullptr,
                                          coords_orig,
                                          curves))
      {
        curves.tag_positions_changed();
      }
      /* We basically want the same update as in #rna_Curves_update_data(), so keep in sync. */
      WM_main_add_notifier(NC_GEOM | ND_DATA, &curves_id.id);
    }

    if (dims_mat) {
      /* A shortfall means an element type is measured but never scaled. */
      BLI_assert(coords_orig->coords_index == coords_orig->coords.size());
      coords_orig->is_stored = true;
    }

    DEG_id_tag_update(ob->data, ID_RECALC_GEOMETRY);
  }

  // ED_undo_push(C, "Transform properties");
}

#undef TRANSFORM_MEDIAN_ARRAY_LEN

/** \} */

/* -------------------------------------------------------------------- */
/** \name Object Dimension Buttons
 * \{ */

static void v3d_object_dimension_buts(bContext *C, ui::Layout *layout, View3D *v3d, Object *ob)
{
  ui::Block *block = (layout) ? layout->block() : nullptr;
  ui::Layout *sub_layout = layout ? &layout->absolute(false) : nullptr;
  TransformProperties *tfp = v3d_transform_props_ensure(v3d);
  const bool is_editable = ID_IS_EDITABLE(&ob->id);

  if (block) {
    BLI_assert(C == nullptr);
    int yi = 200;
    const int butw = 200;
    const int buth = 20 * UI_SCALE_FAC;

    BKE_object_dimensions_eval_cached_get(ob, tfp->ob_dims);
    copy_v3_v3(tfp->ob_dims_orig, tfp->ob_dims);
    copy_v3_v3(tfp->ob_scale_orig, ob->scale);
    copy_m4_m4(tfp->ob_obmat_orig, ob->object_to_world().ptr());

    if (!is_editable && sub_layout) {
      sub_layout->enabled_set(false);
    }

    uiDefBut(block,
             ui::ButtonType::Label,
             IFACE_("Dimensions:"),
             0,
             yi -= buth,
             butw,
             buth,
             nullptr,
             0,
             0,
             "");
    block_align_begin(block);
    const float lim = FLT_MAX;
    for (int i = 0; i < 3; i++) {
      ui::Button *but;
      const char text[3] = {char('X' + i), ':', '\0'};
      but = uiDefButV(block,
                      ui::ButtonType::Num,
                      text,
                      0,
                      yi -= buth,
                      butw,
                      buth,
                      &(tfp->ob_dims[i]),
                      0.0f,
                      lim,
                      "");
      button_interaction_id_set(but, B_TRANSFORM_PANEL_OBJECT_DIMS);
      ui::button_func_set(
          but, [](bContext &C) { do_view3d_region_buttons(&C, B_TRANSFORM_PANEL_OBJECT_DIMS); });
      button_number_step_size_set(but, 10);
      button_number_precision_set(but, 3);
      button_unit_type_set(but, PROP_UNIT_LENGTH);
      if (!is_editable) {
        button_disable(but, "Cannot edit this property from a linked data-block");
      }
    }
    block_align_end(block);
  }
  else { /* apply */
    int axis_mask = 0;
    for (int i = 0; i < 3; i++) {
      if (tfp->ob_dims[i] == tfp->ob_dims_orig[i]) {
        axis_mask |= (1 << i);
      }
    }
    BKE_object_dimensions_set_ex(
        ob, tfp->ob_dims, axis_mask, tfp->ob_scale_orig, tfp->ob_obmat_orig);

    PointerRNA obptr = RNA_id_pointer_create(&ob->id);
    PropertyRNA *prop = RNA_struct_find_property(&obptr, "scale");
    RNA_property_update(C, &obptr, prop);
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Vertex Group Panel
 * \{ */

#define B_VGRP_PNL_EDIT_SINGLE 8 /* or greater */

static void do_view3d_vgroup_buttons(bContext *C, int nr)
{

  const Main *bmain = CTX_data_main(C);
  const Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);
  ed::object::vgroup_vert_active_mirror(ob, nr);
  DEG_id_tag_update(ob->data, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(C, NC_GEOM | ND_DATA, ob->data);
}

static bool view3d_panel_vgroup_poll(const bContext *C, PanelType * /*pt*/)
{
  const Main *bmain = CTX_data_main(C);
  const Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);
  if (ob && (BKE_object_is_in_editmode_vgroup(ob) || BKE_object_is_in_wpaint_select_vert(ob))) {
    MDeformVert *dvert_act = ED_mesh_active_dvert_get_only(ob);
    if (dvert_act) {
      return (dvert_act->totweight != 0);
    }
  }

  return false;
}

static void update_active_vertex_weight(bContext *C, void *arg1, void * /*arg2*/)
{
  View3D *v3d = CTX_wm_view3d(C);
  TransformProperties *tfp = v3d_transform_props_ensure(v3d);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  Object *ob = BKE_view_layer_active_object_get(view_layer);
  MDeformVert *dv = ED_mesh_active_dvert_get_only(ob);
  const int vertex_group_index = POINTER_AS_INT(arg1);
  MDeformWeight *dw = BKE_defvert_find_index(dv, vertex_group_index);
  dw->weight = tfp->vertex_weights[vertex_group_index];
}

static void view3d_panel_vgroup(const bContext *C, Panel *panel)
{
  ui::Block *block = panel->layout->absolute().block();
  const Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);
  View3D *v3d = CTX_wm_view3d(C);
  TransformProperties *tfp = v3d_transform_props_ensure(v3d);

  MDeformVert *dv;

  dv = ED_mesh_active_dvert_get_only(ob);

  if (dv && dv->totweight) {
    ToolSettings *ts = scene->toolsettings;

    wmOperatorType *ot;
    PointerRNA op_ptr;
    PointerRNA *but_ptr;

    ui::Layout *col, *bcol;
    ui::Layout *row;
    ui::Button *but;
    bDeformGroup *dg;
    uint i;
    int subset_count, vgroup_tot;
    const bool *vgroup_validmap;
    eVGroupSelect subset_type = eVGroupSelect(ts->vgroupsubset);
    int yco = 0;
    int lock_count = 0;

    bcol = &panel->layout->column(true);
    row = &bcol->row(true); /* The filter button row */

    PointerRNA tools_ptr = RNA_pointer_create_discrete(nullptr, RNA_ToolSettings, ts);
    row->prop(&tools_ptr, "vertex_group_subset", ui::ITEM_R_EXPAND, std::nullopt, ICON_NONE);

    col = &bcol->column(true);

    vgroup_validmap = BKE_object_defgroup_subset_from_select_type(
        ob, subset_type, &vgroup_tot, &subset_count);
    const ListBaseT<bDeformGroup> *defbase = BKE_object_defgroup_list(ob);
    const int vgroup_num = defbase->count();
    tfp->vertex_weights.resize(vgroup_num);

    for (i = 0, dg = defbase->first(); dg; i++, dg = dg->next) {
      bool locked = (dg->flag & DG_LOCK_WEIGHT) != 0;
      if (vgroup_validmap[i]) {
        MDeformWeight *dw = BKE_defvert_find_index(dv, i);
        if (dw) {
          int x, xco = 0;
          int icon;
          ui::Layout &split = col->split(0.45, true);
          row = &split.row(true);

          /* The Weight Group Name */

          ot = WM_operatortype_find("OBJECT_OT_vertex_weight_set_active", true);
          but = uiDefButO_ptr(block,
                              ui::ButtonType::But,
                              ot,
                              wm::OpCallContext::ExecDefault,
                              dg->name,
                              xco,
                              yco,
                              (x = UI_UNIT_X * 5),
                              UI_UNIT_Y,
                              "");
          but_ptr = button_operator_ptr_ensure(but);
          RNA_int_set(but_ptr, "weight_group", i);
          button_drawflag_enable(but, ui::BUT_TEXT_RIGHT);
          if (BKE_object_defgroup_active_index_get(ob) != i + 1) {
            button_flag_enable(but, ui::BUT_INACTIVE);
          }
          xco += x;

          row = &split.row(true);
          row->enabled_set(!locked);

          /* The weight group value */
          /* To be reworked still */
          float &vertex_weight = tfp->vertex_weights[i];
          vertex_weight = dw->weight;
          but = uiDefButV(block,
                          ui::ButtonType::Num,
                          "",
                          xco,
                          yco,
                          (x = UI_UNIT_X * 4),
                          UI_UNIT_Y,
                          &vertex_weight,
                          0.0,
                          1.0,
                          "");
          ui::button_func_set(but, [i = i](bContext &C) { do_view3d_vgroup_buttons(&C, i); });
          button_number_step_size_set(but, 1);
          button_number_precision_set(but, 3);
          button_drawflag_enable(but, ui::BUT_TEXT_LEFT);
          button_func_set(but, update_active_vertex_weight, POINTER_FROM_INT(i), nullptr);
          if (locked) {
            lock_count++;
          }
          xco += x;

          /* The weight group paste function */
          icon = (locked) ? ICON_BLANK1 : ICON_PASTEDOWN;
          op_ptr = row->op("OBJECT_OT_vertex_weight_paste",
                           "",
                           icon,
                           wm::OpCallContext::InvokeDefault,
                           UI_ITEM_NONE);
          RNA_int_set(&op_ptr, "weight_group", i);

          /* The weight entry delete function */
          icon = (locked) ? ICON_LOCKED : ICON_X;
          op_ptr = row->op("OBJECT_OT_vertex_weight_delete",
                           "",
                           icon,
                           wm::OpCallContext::InvokeDefault,
                           UI_ITEM_NONE);
          RNA_int_set(&op_ptr, "weight_group", i);

          yco -= UI_UNIT_Y;
        }
      }
    }
    MEM_delete(vgroup_validmap);

    yco -= 2;

    col = &panel->layout->column(true);
    row = &col->row(true);

    ot = WM_operatortype_find("OBJECT_OT_vertex_weight_normalize_active_vertex", true);
    but = uiDefButO_ptr(
        block,
        ui::ButtonType::But,
        ot,
        wm::OpCallContext::ExecDefault,
        IFACE_("Normalize"),
        0,
        yco,
        UI_UNIT_X * 5,
        UI_UNIT_Y,
        TIP_("Normalize weights of active vertex (if affected groups are unlocked)"));

    ot = WM_operatortype_find("OBJECT_OT_vertex_weight_copy", true);
    but = uiDefButO_ptr(
        block,
        ui::ButtonType::But,
        ot,
        wm::OpCallContext::ExecDefault,
        IFACE_("Copy"),
        UI_UNIT_X * 5,
        yco,
        UI_UNIT_X * 5,
        UI_UNIT_Y,
        TIP_("Copy active vertex to other selected vertices (if affected groups are unlocked)"));
    if (lock_count) {
      button_flag_enable(but, ui::BUT_DISABLED);
    }
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Transform Buttons
 * \{ */

static void v3d_transform_butsR(ui::Layout &layout, PointerRNA *ptr)
{
  ui::Layout *split = &layout.split(0.8f, false);

  if (ptr->type == RNA_PoseBone) {
    PointerRNA boneptr;
    Bone *bone;

    boneptr = RNA_pointer_get(ptr, "bone");
    bone = static_cast<Bone *>(boneptr.data);
    split->active_set(!(bone->parent && bone->flag & BONE_CONNECTED));
  }
  ui::Layout *colsub = &split->column(true);
  colsub->prop(ptr, "location", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  colsub = &split->column(true);
  colsub->emboss_set(ui::EmbossType::NoneOrStatus);
  colsub->label("", ICON_NONE);
  colsub->prop(
      ptr, "lock_location", ui::ITEM_R_TOGGLE | ui::ITEM_R_ICON_ONLY, "", ICON_DECORATE_UNLOCKED);

  split = &layout.split(0.8f, false);

  switch (RNA_enum_get(ptr, "rotation_mode")) {
    case ROT_MODE_QUAT: /* quaternion */
      colsub = &split->column(true);
      colsub->prop(ptr, "rotation_quaternion", UI_ITEM_NONE, IFACE_("Rotation"), ICON_NONE);
      colsub = &split->column(true);
      colsub->emboss_set(ui::EmbossType::NoneOrStatus);
      colsub->prop(ptr, "lock_rotations_4d", ui::ITEM_R_TOGGLE, IFACE_("4L"), ICON_NONE);
      if (RNA_boolean_get(ptr, "lock_rotations_4d")) {
        colsub->prop(ptr,
                     "lock_rotation_w",
                     ui::ITEM_R_TOGGLE | ui::ITEM_R_ICON_ONLY,
                     "",
                     ICON_DECORATE_UNLOCKED);
      }
      else {
        colsub->label("", ICON_NONE);
      }
      colsub->prop(ptr,
                   "lock_rotation",
                   ui::ITEM_R_TOGGLE | ui::ITEM_R_ICON_ONLY,
                   "",
                   ICON_DECORATE_UNLOCKED);
      break;
    case ROT_MODE_AXISANGLE: /* axis angle */
      colsub = &split->column(true);
      colsub->prop(ptr, "rotation_axis_angle", UI_ITEM_NONE, IFACE_("Rotation"), ICON_NONE);
      colsub = &split->column(true);
      colsub->emboss_set(ui::EmbossType::NoneOrStatus);
      colsub->prop(ptr, "lock_rotations_4d", ui::ITEM_R_TOGGLE, IFACE_("4L"), ICON_NONE);
      if (RNA_boolean_get(ptr, "lock_rotations_4d")) {
        colsub->prop(ptr,
                     "lock_rotation_w",
                     ui::ITEM_R_TOGGLE | ui::ITEM_R_ICON_ONLY,
                     "",
                     ICON_DECORATE_UNLOCKED);
      }
      else {
        colsub->label("", ICON_NONE);
      }
      colsub->prop(ptr,
                   "lock_rotation",
                   ui::ITEM_R_TOGGLE | ui::ITEM_R_ICON_ONLY,
                   "",
                   ICON_DECORATE_UNLOCKED);
      break;
    default: /* euler rotations */
      colsub = &split->column(true);
      colsub->prop(ptr, "rotation_euler", UI_ITEM_NONE, IFACE_("Rotation"), ICON_NONE);
      colsub = &split->column(true);
      colsub->emboss_set(ui::EmbossType::NoneOrStatus);
      colsub->label("", ICON_NONE);
      colsub->prop(ptr,
                   "lock_rotation",
                   ui::ITEM_R_TOGGLE | ui::ITEM_R_ICON_ONLY,
                   "",
                   ICON_DECORATE_UNLOCKED);
      break;
  }

  ui::Layout &row = layout.row(/*align=*/true);
  row.prop(ptr, "rotation_mode", UI_ITEM_NONE, "", ICON_NONE);
  row.menu("ANIM_MT_rotation_mode_convert", "", ICON_DOWNARROW_HLT);

  split = &layout.split(0.8f, false);
  colsub = &split->column(true);
  colsub->prop(ptr, "scale", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  colsub = &split->column(true);
  colsub->emboss_set(ui::EmbossType::NoneOrStatus);
  colsub->label("", ICON_NONE);
  colsub->prop(
      ptr, "lock_scale", ui::ITEM_R_TOGGLE | ui::ITEM_R_ICON_ONLY, "", ICON_DECORATE_UNLOCKED);
}

static void v3d_posearmature_buts(ui::Layout &layout, Object *ob)
{
  bPoseChannel *pchan = BKE_pose_channel_active_if_bonecoll_visible(ob);

  if (!pchan) {
    layout.label(IFACE_("No Bone Active"), ICON_NONE);
    return;
  }

  PointerRNA pchanptr = RNA_pointer_create_discrete(&ob->id, RNA_PoseBone, pchan);

  ui::Layout &col = layout.column(false);

  /* XXX: RNA buts show data in native types (i.e. quaternion, 4-component axis/angle, etc.)
   * but old-school UI shows in eulers always. Do we want to be able to still display in Eulers?
   * Maybe needs RNA/UI options to display rotations as different types. */
  v3d_transform_butsR(col, &pchanptr);
}

static void v3d_editarmature_buts(ui::Layout &layout, Object *ob)
{
  bArmature *arm = id_cast<bArmature *>(ob->data);
  EditBone *ebone = arm->act_edbone;

  if (!ebone || !ANIM_bonecoll_is_visible_editbone(arm, ebone)) {
    layout.label(IFACE_("Nothing selected"), ICON_NONE);
    return;
  }

  PointerRNA eboneptr = RNA_pointer_create_discrete(&arm->id, RNA_EditBone, ebone);

  ui::Layout &col = layout.column(false);
  col.prop(&eboneptr, "head", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  if (ebone->parent && ebone->flag & BONE_CONNECTED) {
    PointerRNA parptr = RNA_pointer_get(&eboneptr, "parent");
    col.prop(&parptr, "tail_radius", UI_ITEM_NONE, IFACE_("Radius (Parent)"), ICON_NONE);
  }
  else {
    col.prop(&eboneptr, "head_radius", UI_ITEM_NONE, IFACE_("Radius"), ICON_NONE);
  }

  col.prop(&eboneptr, "tail", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  col.prop(&eboneptr, "tail_radius", UI_ITEM_NONE, IFACE_("Radius"), ICON_NONE);

  col.prop(&eboneptr, "roll", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  col.prop(&eboneptr, "length", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  col.prop(&eboneptr, "envelope_distance", UI_ITEM_NONE, IFACE_("Envelope"), ICON_NONE);
}

static void v3d_editmetaball_buts(ui::Layout &layout, Object *ob)
{
  MetaBall *mball = id_cast<MetaBall *>(ob->data);

  if (!mball || !(mball->lastelem)) {
    layout.label(IFACE_("Nothing selected"), ICON_NONE);
    return;
  }

  PointerRNA ptr = RNA_pointer_create_discrete(&mball->id, RNA_MetaElement, mball->lastelem);

  ui::Layout *col = &layout.column(false);
  col->prop(&ptr, "co", UI_ITEM_NONE, std::nullopt, ICON_NONE);

  col->prop(&ptr, "radius", UI_ITEM_NONE, std::nullopt, ICON_NONE);
  col->prop(&ptr, "stiffness", UI_ITEM_NONE, std::nullopt, ICON_NONE);

  col->prop(&ptr, "type", UI_ITEM_NONE, std::nullopt, ICON_NONE);

  col = &layout.column(true);
  switch (RNA_enum_get(&ptr, "type")) {
    case MB_BALL:
      break;
    case MB_CUBE:
      col->label(IFACE_("Size:"), ICON_NONE);
      col->prop(&ptr, "size_x", UI_ITEM_NONE, IFACE_("X"), ICON_NONE);
      col->prop(&ptr, "size_y", UI_ITEM_NONE, IFACE_("Y"), ICON_NONE);
      col->prop(&ptr, "size_z", UI_ITEM_NONE, IFACE_("Z"), ICON_NONE);
      break;
    case MB_TUBE:
      col->label(IFACE_("Size:"), ICON_NONE);
      col->prop(&ptr, "size_x", UI_ITEM_NONE, IFACE_("X"), ICON_NONE);
      break;
    case MB_PLANE:
      col->label(IFACE_("Size:"), ICON_NONE);
      col->prop(&ptr, "size_x", UI_ITEM_NONE, IFACE_("X"), ICON_NONE);
      col->prop(&ptr, "size_y", UI_ITEM_NONE, IFACE_("Y"), ICON_NONE);
      break;
    case MB_ELLIPSOID:
      col->label(IFACE_("Size:"), ICON_NONE);
      col->prop(&ptr, "size_x", UI_ITEM_NONE, IFACE_("X"), ICON_NONE);
      col->prop(&ptr, "size_y", UI_ITEM_NONE, IFACE_("Y"), ICON_NONE);
      col->prop(&ptr, "size_z", UI_ITEM_NONE, IFACE_("Z"), ICON_NONE);
      break;
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Transform Panel
 * \{ */

static void do_view3d_region_buttons(bContext *C, int event)
{
  const Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  View3D *v3d = CTX_wm_view3d(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);

  switch (event) {
    case B_TRANSFORM_PANEL_MEDIAN:
    case B_TRANSFORM_PANEL_ELEM_DIMS:
      if (ob) {
        v3d_editvertex_buts(C, nullptr, v3d, ob, 1.0);
      }
      break;
    case B_TRANSFORM_PANEL_OBJECT_DIMS:
      if (ob) {
        v3d_object_dimension_buts(C, nullptr, v3d, ob);
      }
      break;
  }

  /* default for now */
  WM_event_add_notifier(C, NC_SPACE | ND_SPACE_VIEW3D, nullptr);
}

static bool view3d_panel_transform_poll(const bContext *C, PanelType * /*pt*/)
{
  const Main *bmain = CTX_data_main(C);
  const Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  return (BKE_view_layer_active_base_get(view_layer) != nullptr);
}

static void view3d_panel_transform(const bContext *C, Panel *panel)
{
  const Main *bmain = CTX_data_main(C);
  const Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);
  Object *obedit = OBEDIT_FROM_OBACT(ob);

  ui::Layout &col = panel->layout->column(false);

  if (ob == obedit) {
    if (ob->type == OB_ARMATURE) {
      v3d_editarmature_buts(col, ob);
    }
    else if (ob->type == OB_MBALL) {
      v3d_editmetaball_buts(col, ob);
    }
    else {
      View3D *v3d = CTX_wm_view3d(C);
      v3d_editvertex_buts(C, &col, v3d, ob, FLT_MAX);
    }
  }
  else if (ob->mode & OB_MODE_POSE) {
    v3d_posearmature_buts(col, ob);
  }
  else {
    PointerRNA obptr = RNA_id_pointer_create(&ob->id);
    v3d_transform_butsR(col, &obptr);

    /* Dimensions and editmode are mostly the same check. */
    if (OB_TYPE_SUPPORT_EDITMODE(ob->type) || ELEM(ob->type, OB_VOLUME, OB_LIGHTPROBE)) {
      View3D *v3d = CTX_wm_view3d(C);
      v3d_object_dimension_buts(nullptr, &col, v3d, ob);
    }
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Curve Data Panel
 * \{ */

static bool view3d_panel_curve_data_poll(const bContext *C, PanelType * /*pt*/)
{
  const Main *bmain = CTX_data_main(C);
  const Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);
  return (ob && ELEM(ob->type, OB_GREASE_PENCIL, OB_CURVES) && BKE_object_is_in_editmode(ob));
}

static void apply_to_active_object(
    bContext *C,
    FunctionRef<void(const CurvesDataPanelState &modified_state,
                     const IndexMask &selection,
                     bke::CurvesGeometry &curves)> curves_geometry_handler)
{
  const Main *bmain = CTX_data_main(C);
  const Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);

  View3D *v3d = CTX_wm_view3d(C);
  const TransformProperties &tfp = *v3d_transform_props_ensure(v3d);
  const CurvesDataPanelState &modified = tfp.modified;

  if (ob->type == OB_GREASE_PENCIL) {
    using namespace ed::greasepencil;
    Scene &scene = *CTX_data_scene(C);
    GreasePencil &grease_pencil = *id_cast<GreasePencil *>(ob->data);
    Vector<MutableDrawingInfo> drawings = retrieve_editable_drawings(scene, grease_pencil);

    threading::parallel_for_each(drawings, [&](const MutableDrawingInfo &info) {
      bke::CurvesGeometry &curves = info.drawing.strokes_for_write();
      IndexMaskMemory memory;
      const IndexMask selection = ed::curves::retrieve_selected_curves(curves, memory);
      if (selection.is_empty()) {
        return;
      }

      curves_geometry_handler(modified, selection, curves);
      info.drawing.tag_topology_changed();
    });
  }
  else {
    Curves &curves_id = *id_cast<Curves *>(ob->data);
    bke::CurvesGeometry &curves = curves_id.geometry.wrap();
    IndexMaskMemory memory;
    const IndexMask selection = ed::curves::retrieve_selected_curves(curves, memory);

    if (!selection.is_empty()) {
      curves_geometry_handler(modified, selection, curves);
      curves.tag_topology_changed();
    }
  }

  DEG_id_tag_update(ob->data, ID_RECALC_GEOMETRY);
  WM_event_add_notifier(C, NC_GEOM | ND_DATA, ob->data);
}

static void handle_curves_cyclic(bContext *C, void * /*arg1*/, void * /*arg2*/)
{
  apply_to_active_object(C,
                         [](const CurvesDataPanelState &modified_state,
                            const IndexMask &selection,
                            bke::CurvesGeometry &curves) {
                           index_mask::masked_fill(
                               curves.cyclic_for_write(), bool(modified_state.cyclic), selection);
                         });
}

static void update_custom_knots(const OffsetIndices<int> &src_custom_knots_by_curve,
                                const Span<int8_t> src_knot_modes,
                                const Span<float> src_custom_knots,
                                bke::CurvesGeometry &curves)
{
  curves.nurbs_custom_knots_update_size();
  IndexMaskMemory memory;
  const IndexMask custom_knot_curves = curves.nurbs_custom_knot_curves(memory);
  if (!custom_knot_curves.is_empty()) {
    const OffsetIndices points_by_curve = curves.points_by_curve();
    const OffsetIndices<int> custom_knots_by_curve = curves.nurbs_custom_knots_by_curve();
    const VArray<int8_t> orders = curves.nurbs_orders();
    const VArray<bool> cyclic = curves.cyclic();
    MutableSpan<float> custom_knots = curves.nurbs_custom_knots_for_write();

    custom_knot_curves.foreach_index(
        [&](const int curve) {
          const IndexRange dst_knots = custom_knots_by_curve[curve];
          const IndexRange src_knots = src_custom_knots_by_curve[curve];
          if (src_knots.is_empty()) {
            const int points_num = points_by_curve[curve].size();
            const int order = orders[curve];
            const bool is_cyclic = cyclic[curve];
            Array<float> knots_buffer(bke::curves::nurbs::knots_num(points_num, order, is_cyclic));
            bke::curves::nurbs::calculate_knots(
                points_num, KnotsMode(src_knot_modes[curve]), order, is_cyclic, knots_buffer);
            custom_knots.slice(dst_knots).copy_from(
                knots_buffer.as_span().take_front(dst_knots.size()));
          }
          else {
            custom_knots.slice(dst_knots).copy_from(src_custom_knots.slice(src_knots));
          }
        },
        exec_mode::grain_size(512));
  }
}

static void handle_curves_knot_mode(bContext *C, void * /*arg1*/, void * /*arg2*/)
{
  apply_to_active_object(
      C,
      [](const CurvesDataPanelState &modified_state,
         const IndexMask &selection,
         bke::CurvesGeometry &curves) {
        const OffsetIndices<int> src_custom_knots_by_curve = curves.nurbs_custom_knots_by_curve();
        /* Ensure `src_custom_knots_by_curve` will not get deleted. */
        const SharedCache<Vector<int>> custom_knot_offsets_cache =
            curves.runtime->custom_knot_offsets_cache;
        const Span<float> src_custom_knots = curves.nurbs_custom_knots();
        const ImplicitSharingInfo *knots_sharing_info = curves.runtime->custom_knots_sharing_info;
        if (knots_sharing_info != nullptr) {
          knots_sharing_info->add_user();
        }

        Array<int8_t> src_knot_modes;
        if (!src_custom_knots.is_empty() ||
            modified_state.nurbs_knot_mode == NURBS_KNOT_MODE_CUSTOM) {
          src_knot_modes.reinitialize(curves.curves_num());
          curves.nurbs_knots_modes().materialize(src_knot_modes);
        }

        const MutableSpan<int8_t> nurbs_knot_modes = curves.nurbs_knots_modes_for_write();

        index_mask::masked_fill(
            nurbs_knot_modes, int8_t(modified_state.nurbs_knot_mode), selection);
        /**
         * Copies custom knots from the original array for curves which retain
         * NURBS_KNOT_MODE_CUSTOM. Calculates custom knots for curves which gain
         * NURBS_KNOT_MODE_CUSTOM.
         */
        update_custom_knots(src_custom_knots_by_curve, src_knot_modes, src_custom_knots, curves);

        if (knots_sharing_info != nullptr) {
          knots_sharing_info->remove_user_and_delete_if_last();
        }
      });
}

static void handle_curves_order(bContext *C, void * /*arg1*/, void * /*arg2*/)
{
  apply_to_active_object(
      C,
      [](const CurvesDataPanelState &modified_state,
         const IndexMask &selection,
         bke::CurvesGeometry &curves) {
        const MutableSpan<int8_t> nurbs_knot_modes = curves.nurbs_knots_modes_for_write();
        const MutableSpan<int8_t> orders = curves.nurbs_orders_for_write();

        const OffsetIndices<int> src_custom_knots_by_curve = curves.nurbs_custom_knots_by_curve();
        /* Ensure `src_custom_knots_by_curve` will not get deleted. */
        const SharedCache<Vector<int>> custom_knot_offsets_cache =
            curves.runtime->custom_knot_offsets_cache;
        const Span<float> src_custom_knots = curves.nurbs_custom_knots();
        const ImplicitSharingInfo *knots_sharing_info = curves.runtime->custom_knots_sharing_info;
        if (knots_sharing_info != nullptr) {
          knots_sharing_info->add_user();
        }

        bool knot_modes_changed = false;

        selection.foreach_index(
            [&](const int curve) {
              if (orders[curve] != modified_state.order &&
                  nurbs_knot_modes[curve] == NURBS_KNOT_MODE_CUSTOM)
              {
                nurbs_knot_modes[curve] = NURBS_KNOT_MODE_NORMAL;
                knot_modes_changed = true;
              }
              orders[curve] = modified_state.order;
            },
            exec_mode::grain_size(512));

        /**
         * Custom knots need to be recopied, if some curves loose NURBS_KNOT_MODE_CUSTOM.
         */
        if (knot_modes_changed) {
          update_custom_knots(src_custom_knots_by_curve, {}, src_custom_knots, curves);
        }

        if (knots_sharing_info != nullptr) {
          knots_sharing_info->remove_user_and_delete_if_last();
        }
      });
}

static void handle_curves_resolution(bContext *C, void * /*arg1*/, void * /*arg2*/)
{
  apply_to_active_object(C,
                         [](const CurvesDataPanelState &modified_state,
                            const IndexMask &selection,
                            bke::CurvesGeometry &curves) {
                           index_mask::masked_fill(curves.resolution_for_write(),
                                                   modified_state.resolution,
                                                   selection);
                         });
}

static void handle_curves_aspect_ratio(bContext *C, void * /*arg1*/, void * /*arg2*/)
{
  using namespace blender;

  apply_to_active_object(
      C,
      [](const CurvesDataPanelState &modified_state,
         const IndexMask &selection,
         bke::CurvesGeometry &curves) {
        bke::MutableAttributeAccessor attributes = curves.attributes_for_write();
        bke::SpanAttributeWriter<float> aspect_ratio = attributes.ensure_for_write_span<float>(
            "aspect_ratio",
            bke::AttrDomain::Curve,
            bke::AttributeInitVArray(VArray<float>::from_single(1.0f, curves.curves_num())));
        index_mask::masked_fill(aspect_ratio.span, modified_state.aspect_ratio, selection);
        aspect_ratio.finish();
      });
}

static void handle_curves_softness(bContext *C, void * /*arg1*/, void * /*arg2*/)
{
  using namespace blender;

  apply_to_active_object(
      C,
      [](const CurvesDataPanelState &modified_state,
         const IndexMask &selection,
         bke::CurvesGeometry &curves) {
        bke::MutableAttributeAccessor attributes = curves.attributes_for_write();
        bke::SpanAttributeWriter<float> softness = attributes.ensure_for_write_span<float>(
            "softness", bke::AttrDomain::Curve);
        index_mask::masked_fill(softness.span, modified_state.softness, selection);
        softness.finish();
      });
}

static void handle_curves_u_scale(bContext *C, void * /*arg1*/, void * /*arg2*/)
{
  using namespace blender;

  apply_to_active_object(
      C,
      [](const CurvesDataPanelState &modified_state,
         const IndexMask &selection,
         bke::CurvesGeometry &curves) {
        bke::MutableAttributeAccessor attributes = curves.attributes_for_write();
        bke::SpanAttributeWriter<float> u_scale = attributes.ensure_for_write_span<float>(
            "u_scale",
            bke::AttrDomain::Curve,
            bke::AttributeInitVArray(VArray<float>::from_single(1.0f, curves.curves_num())));
        index_mask::masked_fill(u_scale.span, modified_state.u_scale, selection);
        u_scale.finish();
      });
}

static void handle_curves_fill_opacity(bContext *C, void * /*arg1*/, void * /*arg2*/)
{
  using namespace blender;

  apply_to_active_object(
      C,
      [](const CurvesDataPanelState &modified_state,
         const IndexMask &selection,
         bke::CurvesGeometry &curves) {
        bke::MutableAttributeAccessor attributes = curves.attributes_for_write();
        if (bke::SpanAttributeWriter<float> fill_opacity = attributes.ensure_for_write_span<float>(
                "fill_opacity", bke::AttrDomain::Curve, bke::AttributeInitValue(1.0f)))
        {
          index_mask::masked_fill(fill_opacity.span, modified_state.fill_opacity, selection);
          fill_opacity.finish();
        }
      });
}

static void handle_curves_end_cap(bContext *C, void * /*arg1*/, void * /*arg2*/)
{
  using namespace blender;

  apply_to_active_object(
      C,
      [](const CurvesDataPanelState &modified_state,
         const IndexMask &selection,
         bke::CurvesGeometry &curves) {
        bke::MutableAttributeAccessor attributes = curves.attributes_for_write();
        bke::SpanAttributeWriter<int8_t> end_cap = attributes.ensure_for_write_span<int8_t>(
            "end_cap",
            bke::AttrDomain::Curve,
            bke::AttributeInitVArray(
                VArray<int8_t>::from_single(GP_STROKE_CAP_TYPE_ROUND, curves.curves_num())));
        if (end_cap) {
          index_mask::masked_fill(end_cap.span, modified_state.end_cap, selection);
          end_cap.finish();
        }
      });
}

static void handle_curves_start_cap(bContext *C, void * /*arg1*/, void * /*arg2*/)
{
  using namespace blender;

  apply_to_active_object(
      C,
      [](const CurvesDataPanelState &modified_state,
         const IndexMask &selection,
         bke::CurvesGeometry &curves) {
        bke::MutableAttributeAccessor attributes = curves.attributes_for_write();
        bke::SpanAttributeWriter<int8_t> start_cap = attributes.ensure_for_write_span<int8_t>(
            "start_cap",
            bke::AttrDomain::Curve,
            bke::AttributeInitVArray(
                VArray<int8_t>::from_single(GP_STROKE_CAP_TYPE_ROUND, curves.curves_num())));
        if (start_cap) {
          index_mask::masked_fill(start_cap.span, modified_state.start_cap, selection);
          start_cap.finish();
        }
      });
}

static void handle_curves_stroke_type(bContext *C, void * /*arg1*/, void * /*arg2*/)
{
  using namespace blender;

  apply_to_active_object(
      C,
      [](const CurvesDataPanelState &modified_state,
         const IndexMask &selection,
         bke::CurvesGeometry &curves) {
        bke::MutableAttributeAccessor attributes = curves.attributes_for_write();

        bke::greasepencil::set_stroke_type(
            attributes, selection, bke::greasepencil::StrokeType(modified_state.stroke_type));
      });
}

constexpr std::array<EnumPropertyItem, 5> enum_curve_knot_mode_items{{
    {NURBS_KNOT_MODE_NORMAL,
     "NORMAL",
     ICON_NONE,
     CTX_N_(BLT_I18NCONTEXT_ID_GPENCIL, "Normal"),
     ""},
    {NURBS_KNOT_MODE_ENDPOINT,
     "ENDPOINT",
     ICON_NONE,
     CTX_N_(BLT_I18NCONTEXT_ID_GPENCIL, "Endpoint"),
     ""},
    {NURBS_KNOT_MODE_BEZIER,
     "BEZIER",
     ICON_NONE,
     CTX_N_(BLT_I18NCONTEXT_ID_GPENCIL, "Bézier"),
     ""},
    {NURBS_KNOT_MODE_ENDPOINT_BEZIER,
     "ENDPOINT_BEZIER",
     ICON_NONE,
     CTX_N_(BLT_I18NCONTEXT_ID_GPENCIL, "Endpoint Bézier"),
     ""},
    {NURBS_KNOT_MODE_CUSTOM,
     "CUSTOM",
     ICON_NONE,
     CTX_N_(BLT_I18NCONTEXT_ID_GPENCIL, "Custom"),
     ""},
}};

static void knot_modes_menu(bContext * /*C*/, ui::Layout *layout, void *knot_mode_p)
{
  ui::Block *block = layout->block();
  ui::block_layout_set_current(block, layout);
  layout->column(false);

  for (const EnumPropertyItem &item : enum_curve_knot_mode_items) {
    ui::Button *but = uiDefButV(block,
                                ui::ButtonType::ButMenu,
                                CTX_IFACE_(BLT_I18NCONTEXT_ID_GPENCIL, item.name),
                                0,
                                0,
                                UI_UNIT_X * 5,
                                UI_UNIT_Y,
                                reinterpret_cast<int *>(knot_mode_p),
                                0.0,
                                0.0,
                                "");
    button_enum_prop_value_set(but, item.value);
  }
}

constexpr std::array<EnumPropertyItem, 2> enum_grease_pencil_cap_items{{
    {GP_STROKE_CAP_TYPE_ROUND, "ROUND", ICON_GP_CAPS_ROUND, "Round", ""},
    {GP_STROKE_CAP_TYPE_FLAT, "FLAT", ICON_GP_CAPS_FLAT, "Flat", ""},
}};

static void grease_pencil_cap_menu(bContext * /*C*/, ui::Layout *layout, void *cap_type_p)
{
  ui::Block *block = layout->block();
  blender::ui::block_layout_set_current(block, layout);
  layout->column(false);

  for (const EnumPropertyItem &item : enum_grease_pencil_cap_items) {
    ui::Button *but = uiDefIconTextBut(block,
                                       ui::ButtonType::ButMenu,
                                       item.icon,
                                       CTX_IFACE_(BLT_I18NCONTEXT_ID_GPENCIL, item.name),
                                       0,
                                       0,
                                       UI_UNIT_X * 5,
                                       UI_UNIT_Y,
                                       reinterpret_cast<int *>(cap_type_p),
                                       "");
    button_enum_prop_value_set(but, item.value);
  }
}

constexpr std::array<EnumPropertyItem, 3> enum_grease_pencil_stroke_type_items{{
    {int(bke::greasepencil::StrokeType::Stroke), "STROKE", ICON_GP_DRAW_STROKE, "Stroke", ""},
    {int(bke::greasepencil::StrokeType::Fill), "FILL", ICON_GP_DRAW_FILL, "Fill", ""},
    {int(bke::greasepencil::StrokeType::Both), "BOTH", ICON_GP_DRAW_BOTH, "Both", ""},
}};

static void grease_pencil_stroke_type_menu(bContext * /*C*/,
                                           ui::Layout *layout,
                                           void *stroke_type_p)
{
  ui::Block *block = layout->block();
  blender::ui::block_layout_set_current(block, layout);
  layout->column(false);

  for (const EnumPropertyItem &item : enum_grease_pencil_stroke_type_items) {
    ui::Button *but = uiDefIconTextBut(block,
                                       ui::ButtonType::ButMenu,
                                       item.icon,
                                       IFACE_(item.name),
                                       0,
                                       0,
                                       UI_UNIT_X * 5,
                                       UI_UNIT_Y,
                                       reinterpret_cast<int *>(stroke_type_p),
                                       "");
    button_enum_prop_value_set(but, item.value);
  }
}

static void view3d_panel_curve_data(const bContext *C, Panel *panel)
{
  using namespace ed::curves;

  const Main *bmain = CTX_data_main(C);
  const Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);
  ui::Block *block = panel->layout->block();

  CurvesSelectionStatus status;

  if (ob->type == OB_GREASE_PENCIL) {
    using namespace ed::greasepencil;
    Scene &scene = *CTX_data_scene(C);
    GreasePencil &grease_pencil = *id_cast<GreasePencil *>(ob->data);
    Vector<MutableDrawingInfo> drawings = retrieve_editable_drawings(scene, grease_pencil);

    status = threading::parallel_reduce(
        drawings.index_range(),
        1L,
        CurvesSelectionStatus(),
        [&](const IndexRange range, const CurvesSelectionStatus &acc) {
          CurvesSelectionStatus value = acc;
          for (const int drawing : range) {
            const bke::CurvesGeometry &curves = drawings[drawing].drawing.strokes();
            value = CurvesSelectionStatus::sum(value, init_curves_selection_status(curves));
            value = CurvesSelectionStatus::sum(value, init_grease_pencil_selection_status(curves));
          }
          return value;
        },
        CurvesSelectionStatus::sum);
  }
  else {
    const Curves &curves_id = *id_cast<Curves *>(ob->data);
    status = init_curves_selection_status(curves_id.geometry.wrap());
  }

  if (status.curve_count == 0) {
    uiDefBut(block,
             ui::ButtonType::Label,
             IFACE_("Nothing selected"),
             0,
             130,
             200,
             20,
             nullptr,
             0,
             0,
             "");
    return;
  }

  View3D *v3d = CTX_wm_view3d(C);
  TransformProperties &tfp = *v3d_transform_props_ensure(v3d);
  CurvesDataPanelState &modified = tfp.modified;
  CurvesDataPanelState &current = tfp.current;

  current.cyclic = status.cyclic_count > 0;
  current.nurbs_knot_mode = KnotsMode(
      math::safe_divide(status.nurbs_knot_mode_sum, status.nurbs_count));
  current.order = math::safe_divide(status.order_sum, status.nurbs_count);
  current.resolution = math::safe_divide(status.resolution_sum, status.curve_count);

  current.fill_opacity = math::safe_divide(status.fill_opacity.value_sum,
                                           float(status.curve_count));
  current.start_cap = math::safe_divide(status.start_cap.value_sum, status.curve_count);
  current.end_cap = math::safe_divide(status.end_cap.value_sum, status.curve_count);
  current.u_scale = math::safe_divide(status.u_scale.value_sum, float(status.curve_count));
  current.softness = math::safe_divide(status.softness.value_sum, float(status.curve_count));
  current.aspect_ratio = math::safe_divide(status.aspect_ratio.value_sum,
                                           float(status.curve_count));
  current.stroke_type = math::safe_divide(status.stroke_type.value_sum, status.curve_count);

  modified = current;

  panel->layout->use_property_split_set(true);
  ui::Layout &bcol = panel->layout->column(false);

  auto add_labeled_field =
      [&](const StringRef label, const bool active, FunctionRef<ui::Button *()> add_button) {
        ui::Layout &row = bcol.row(true);
        ui::Layout &split = row.split(ui::Layout::PROPERTY_SPLIT_FACTOR, true);
        ui::Layout &col = split.column(true);
        col.alignment_set(ui::LayoutAlign::Right);
        col.label(label, ICON_NONE);
        split.column(false);
        ui::Button *but = add_button();
        if (active) {
          button_drawflag_disable(but, ui::BUT_INDETERMINATE);
        }
        else {
          button_drawflag_enable(but, ui::BUT_INDETERMINATE);
        }
      };

  auto is_equal = [&](const float a, const float b, const float epsilon = 1e-4f) {
    return math::abs(a - b) <= epsilon;
  };

  const int butw = 10 * UI_UNIT_X;
  const int buth = 20 * UI_SCALE_FAC;

  if (ob->type == OB_GREASE_PENCIL) {
    add_labeled_field(
        IFACE_("Stroke Type"),
        status.stroke_type.value_max * status.curve_count == status.stroke_type.value_sum,
        [&]() {
          ui::Button *but = uiDefIconTextMenuBut(
              block,
              grease_pencil_stroke_type_menu,
              &modified.stroke_type,
              enum_grease_pencil_stroke_type_items[modified.stroke_type].icon,
              CTX_IFACE_(BLT_I18NCONTEXT_ID_GPENCIL,
                         enum_grease_pencil_stroke_type_items[modified.stroke_type].name),
              0,
              0,
              butw,
              buth,
              "");
          button_type_set_menu_from_pulldown(but);
          button_func_set(but, handle_curves_stroke_type, nullptr, nullptr);
          return but;
        });
  }

  add_labeled_field(
      IFACE_("Cyclic"),
      status.cyclic_count == 0 || status.cyclic_count == status.curve_count,
      [&]() {
        ui::Button *but = uiDefButV(
            block, ui::ButtonType::Checkbox, "", 0, 0, butw, buth, &modified.cyclic, 0, 1, "");
        button_func_set(but, handle_curves_cyclic, nullptr, nullptr);
        return but;
      });

  if (status.nurbs_count == status.curve_count) {
    add_labeled_field(IFACE_("Knot Mode"),
                      status.nurbs_knot_mode_max * status.nurbs_count ==
                          status.nurbs_knot_mode_sum,
                      [&]() {
                        ui::Button *but = uiDefMenuBut(
                            block,
                            knot_modes_menu,
                            &modified.nurbs_knot_mode,
                            CTX_IFACE_(BLT_I18NCONTEXT_ID_GPENCIL,
                                       enum_curve_knot_mode_items[modified.nurbs_knot_mode].name),
                            0,
                            0,
                            butw,
                            buth,
                            "");
                        button_type_set_menu_from_pulldown(but);
                        button_func_set(but, handle_curves_knot_mode, nullptr, nullptr);
                        return but;
                      });

    add_labeled_field(
        IFACE_("Order"), status.order_max * status.nurbs_count == status.order_sum, [&]() {
          ui::Button *but = uiDefButV(
              block, ui::ButtonType::Num, "", 0, 0, butw, buth, &modified.order, 2, 6, "");
          button_number_step_size_set(but, 1);
          button_number_precision_set(but, -1);
          button_func_set(but, handle_curves_order, nullptr, nullptr);
          return but;
        });
  }

  if (status.poly_count == 0) {
    add_labeled_field(
        IFACE_("Resolution"),
        status.resolution_max * status.curve_count == status.resolution_sum,
        [&]() {
          ui::Button *but = uiDefButV(
              block, ui::ButtonType::Num, "", 0, 0, butw, buth, &modified.resolution, 1, 64, "");
          button_number_step_size_set(but, 1);
          button_number_precision_set(but, -1);
          button_func_set(but, handle_curves_resolution, nullptr, nullptr);
          return but;
        });
  }

  if (ob->type == OB_GREASE_PENCIL) {
    add_labeled_field(IFACE_("Fill Opacity"),
                      is_equal(status.fill_opacity.value_max * status.curve_count,
                               status.fill_opacity.value_sum),
                      [&]() {
                        ui::Button *but = uiDefButV(block,
                                                    ui::ButtonType::Num,
                                                    "",
                                                    0,
                                                    0,
                                                    butw,
                                                    buth,
                                                    &modified.fill_opacity,
                                                    0.0f,
                                                    1.0f,
                                                    "");
                        button_number_step_size_set(but, 1);
                        button_number_precision_set(but, 3);
                        button_func_set(but, handle_curves_fill_opacity, nullptr, nullptr);
                        return but;
                      });

    add_labeled_field(IFACE_("Start Cap"),
                      status.start_cap.value_max * status.curve_count ==
                          status.start_cap.value_sum,
                      [&]() {
                        ui::Button *but = uiDefIconTextMenuBut(
                            block,
                            grease_pencil_cap_menu,
                            &modified.start_cap,
                            enum_grease_pencil_cap_items[modified.start_cap].icon,
                            CTX_IFACE_(BLT_I18NCONTEXT_ID_GPENCIL,
                                       enum_grease_pencil_cap_items[modified.start_cap].name),
                            0,
                            0,
                            butw,
                            buth,
                            "");
                        button_type_set_menu_from_pulldown(but);
                        button_func_set(but, handle_curves_start_cap, nullptr, nullptr);
                        return but;
                      });

    add_labeled_field(IFACE_("End Cap"),
                      status.end_cap.value_max * status.curve_count == status.end_cap.value_sum,
                      [&]() {
                        ui::Button *but = uiDefIconTextMenuBut(
                            block,
                            grease_pencil_cap_menu,
                            &modified.end_cap,
                            enum_grease_pencil_cap_items[modified.end_cap].icon,
                            CTX_IFACE_(BLT_I18NCONTEXT_ID_GPENCIL,
                                       enum_grease_pencil_cap_items[modified.end_cap].name),
                            0,
                            0,
                            butw,
                            buth,
                            "");
                        button_type_set_menu_from_pulldown(but);
                        button_func_set(but, handle_curves_end_cap, nullptr, nullptr);
                        return but;
                      });

    add_labeled_field(
        IFACE_("Softness"),
        is_equal(status.softness.value_max * status.curve_count, status.softness.value_sum),
        [&]() {
          ui::Button *but = uiDefButV(block,
                                      ui::ButtonType::Num,
                                      "",
                                      0,
                                      0,
                                      butw,
                                      buth,
                                      &modified.softness,
                                      0.0f,
                                      1.0f,
                                      "");
          button_number_step_size_set(but, 1);
          button_number_precision_set(but, 3);
          button_func_set(but, handle_curves_softness, nullptr, nullptr);
          return but;
        });

    add_labeled_field(
        IFACE_("U Scale"),
        is_equal(status.u_scale.value_max * status.curve_count, status.u_scale.value_sum),
        [&]() {
          ui::Button *but = uiDefButV(block,
                                      ui::ButtonType::Num,
                                      "",
                                      0,
                                      0,
                                      butw,
                                      buth,
                                      &modified.u_scale,
                                      0.0f,
                                      1000.0f,
                                      "");
          button_number_step_size_set(but, 1);
          button_number_precision_set(but, 3);
          button_func_set(but, handle_curves_u_scale, nullptr, nullptr);
          return but;
        });

    add_labeled_field(IFACE_("Aspect Ratio"),
                      is_equal(status.aspect_ratio.value_max * status.curve_count,
                               status.aspect_ratio.value_sum),
                      [&]() {
                        ui::Button *but = uiDefButV(block,
                                                    ui::ButtonType::Num,
                                                    "",
                                                    0,
                                                    0,
                                                    butw,
                                                    buth,
                                                    &modified.aspect_ratio,
                                                    0.0f,
                                                    1000.0f,
                                                    "");
                        button_number_step_size_set(but, 1);
                        button_number_precision_set(but, 3);
                        button_func_set(but, handle_curves_aspect_ratio, nullptr, nullptr);
                        return but;
                      });
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Registration
 * \{ */

void view3d_buttons_register(ARegionType *art)
{
  PanelType *pt;

  pt = MEM_new_zeroed<PanelType>("spacetype view3d panel object");
  STRNCPY_UTF8(pt->idname, "VIEW3D_PT_transform");
  STRNCPY_UTF8(pt->label, N_("Transform")); /* XXX C panels unavailable through RNA bpy.types! */
  STRNCPY_UTF8(pt->category, "Item");
  STRNCPY_UTF8(pt->translation_context, BLT_I18NCONTEXT_DEFAULT_BPYRNA);
  pt->draw = view3d_panel_transform;
  pt->poll = view3d_panel_transform_poll;
  BLI_addtail(&art->paneltypes, pt);

  pt = MEM_new_zeroed<PanelType>("spacetype view3d panel vgroup");
  STRNCPY_UTF8(pt->idname, "VIEW3D_PT_vgroup");
  STRNCPY_UTF8(pt->label,
               N_("Vertex Weights")); /* XXX C panels unavailable through RNA bpy.types! */
  STRNCPY_UTF8(pt->category, "Item");
  STRNCPY_UTF8(pt->translation_context, BLT_I18NCONTEXT_DEFAULT_BPYRNA);
  pt->draw = view3d_panel_vgroup;
  pt->poll = view3d_panel_vgroup_poll;
  BLI_addtail(&art->paneltypes, pt);

  pt = MEM_new_zeroed<PanelType>("spacetype view3d panel curves");
  STRNCPY_UTF8(pt->idname, "VIEW3D_PT_curves");
  STRNCPY_UTF8(pt->label, N_("Curve Data")); /* XXX C panels unavailable through RNA bpy.types! */
  STRNCPY_UTF8(pt->category, "Item");
  STRNCPY_UTF8(pt->translation_context, BLT_I18NCONTEXT_DEFAULT_BPYRNA);
  pt->draw = view3d_panel_curve_data;
  pt->poll = view3d_panel_curve_data_poll;
  BLI_addtail(&art->paneltypes, pt);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Object Mode Pie or Toggle Operator
 * \{ */

static wmOperatorStatus view3d_object_mode_menu_exec(bContext *C, wmOperator *op)
{
  Object *ob = CTX_data_active_object(C);
  if (ob == nullptr) {
    BKE_report(op->reports, RPT_WARNING, "No active object found");
    return OPERATOR_CANCELLED;
  }
  if (((ob->mode & OB_MODE_EDIT) == 0) && ELEM(ob->type, OB_ARMATURE)) {
    ed::object::mode_set(C, (ob->mode == OB_MODE_OBJECT) ? OB_MODE_POSE : OB_MODE_OBJECT);
    return OPERATOR_CANCELLED;
  }

  ui::pie_menu_invoke(C, "VIEW3D_MT_object_mode_pie", CTX_wm_window(C)->runtime->eventstate);
  return OPERATOR_CANCELLED;
}

void VIEW3D_OT_object_mode_pie_or_toggle(wmOperatorType *ot)
{
  ot->name = "Object Mode Menu";
  ot->idname = "VIEW3D_OT_object_mode_pie_or_toggle";

  ot->exec = view3d_object_mode_menu_exec;
  ot->poll = ED_operator_view3d_active;

  /* flags */
  ot->flag = 0;
}

/** \} */

}  // namespace blender
