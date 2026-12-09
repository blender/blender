/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BKE_curves.hh"

#include "BLI_array_utils.hh"

#include "node_geometry_util.hh"

namespace blender::nodes::node_geo_curve_topology_points_of_curve_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Int>("Curve Index"_ustr)
      .default_input_type(NODE_DEFAULT_INPUT_INDEX_FIELD)
      .description("The curve to retrieve data from. Defaults to the curve from the context")
      .structure_type(StructureType::Field);
  b.add_input<decl::Float>("Weights"_ustr)
      .structure_type(StructureType::Field)
      .hide_value()
      .description("Values used to sort the curve's points. Uses indices by default");
  b.add_input<decl::Int>("Sort Index"_ustr)
      .structure_type(StructureType::Field)
      .description("Which of the sorted points to output. Negative indexing is supported");
  b.add_output<decl::Int>("Point Index"_ustr)
      .structure_type(StructureType::Field)
      .propagate_references()
      .description("A point of the curve, chosen by the sort index");
  b.add_output<decl::Int>("Total"_ustr)
      .structure_type(StructureType::Field)
      .propagate_references({0})
      .description("The number of points in the curve");
}

/**
 * The node is often used to retrieve the root point of the curve. If the curve indices are in
 * order, the sort weights have no effect, and the sort index is the first point, then we can just
 * return the curve offsets as a span directly.
 */
static bool use_start_point_special_case(const Field<int> &curve_index,
                                         const Field<int> &sort_index,
                                         const Field<float> &sort_weights)
{
  if (!curve_index.get_input_if<fn::IndexFieldInput>()) {
    return false;
  }
  if (sort_index.depends_on_input() || sort_weights.depends_on_input()) {
    return false;
  }
  return fn::evaluate_constant_field(sort_index) == 0;
}

class PointsOfCurveInput final : public bke::GeometryFieldInput {
  const Field<int> curve_index_;
  const Field<int> sort_index_;
  const Field<float> sort_weight_;

 public:
  PointsOfCurveInput(Field<int> curve_index, Field<int> sort_index, Field<float> sort_weight)
      : bke::GeometryFieldInput(CPPType::get<int>(), "Point of Curve"),
        curve_index_(std::move(curve_index)),
        sort_index_(std::move(sort_index)),
        sort_weight_(std::move(sort_weight))
  {
  }

  fn::FieldInputValues get_values_for_context(const bke::GeometryFieldContext &context,
                                              const IndexMask &mask) const final
  {
    const bke::CurvesGeometry *curves_ptr = context.curves_or_strokes();
    if (!curves_ptr) {
      return {};
    }
    const bke::CurvesGeometry &curves = *curves_ptr;
    const OffsetIndices points_by_curve = curves.points_by_curve();

    if (context.domain() == AttrDomain::Curve) {
      if (use_start_point_special_case(curve_index_, sort_index_, sort_weight_)) {
        return VArray<int>::from_span(points_by_curve.data());
      }
    }

    fn::FieldEvaluator evaluator{context, &mask};
    evaluator.add(curve_index_);
    evaluator.add(sort_index_);
    evaluator.evaluate();
    const VArray<int> curve_indices = evaluator.get_evaluated<int>(0);
    const VArray<int> indices_in_sort = evaluator.get_evaluated<int>(1);

    const bke::GeometryFieldContext point_context{context, AttrDomain::Point};
    fn::FieldEvaluator point_evaluator{point_context, curves.points_num()};
    point_evaluator.add(sort_weight_);
    point_evaluator.evaluate();
    const VArray<float> all_sort_weights = point_evaluator.get_evaluated<float>(0);
    const bool use_sorting = !all_sort_weights.is_single();

    Array<int> point_of_curve(mask.min_array_size());
    mask.foreach_segment(
        [&](const IndexMaskSegment segment) {
          /* Reuse arrays to avoid allocation. */
          Array<float> sort_weights;
          Array<int> sort_indices;

          for (const int selection_i : segment) {
            const int curve_i = curve_indices[selection_i];
            const int index_in_sort = indices_in_sort[selection_i];
            if (!curves.curves_range().contains(curve_i)) {
              point_of_curve[selection_i] = 0;
              continue;
            }
            const IndexRange points = points_by_curve[curve_i];

            const int index_in_sort_wrapped = mod_i(index_in_sort, points.size());
            if (use_sorting) {
              /* Retrieve the weights for each point. */
              sort_weights.reinitialize(points.size());
              all_sort_weights.materialize_compressed(IndexMask(points),
                                                      sort_weights.as_mutable_span());

              /* Sort a separate array of compressed indices corresponding to the compressed
               * weights. This allows using `materialize_compressed` to avoid virtual function call
               * overhead when accessing values in the sort weights. However, it means a separate
               * array of indices within the compressed array is necessary for sorting. */
              sort_indices.reinitialize(points.size());
              array_utils::fill_index_range<int>(sort_indices);
              std::stable_sort(sort_indices.begin(), sort_indices.end(), [&](int a, int b) {
                return sort_weights[a] < sort_weights[b];
              });
              point_of_curve[selection_i] = points[sort_indices[index_in_sort_wrapped]];
            }
            else {
              point_of_curve[selection_i] = points[index_in_sort_wrapped];
            }
          }
        },
        exec_mode::grain_size(256));

    return VArray<int>::from_container(std::move(point_of_curve));
  }

  void foreach_recursive_field(FunctionRef<void(const GField &)> fn) const override
  {
    fn(curve_index_);
    fn(sort_index_);
    fn(sort_weight_);
  }

  void hash_unique(UniqueHashBytes &hash, fn::FieldHashDeep &deep_hash_cache) const override
  {
    static constexpr int8_t id = 0;
    hash.add(&id);
    hash.add(deep_hash_cache.ensure(curve_index_));
    hash.add(deep_hash_cache.ensure(sort_index_));
    hash.add(deep_hash_cache.ensure(sort_weight_));
  }

  std::optional<AttrDomain> preferred_domain(const GeometryComponent & /*component*/) const final
  {
    return AttrDomain::Curve;
  }
};

class CurvePointCountInput final : public bke::CurvesFieldInput {
 public:
  CurvePointCountInput() : bke::CurvesFieldInput(CPPType::get<int>(), "Curve Point Count") {}

  fn::FieldInputValues get_values_for_context(const bke::CurvesGeometry &curves,
                                              const AttrDomain domain,
                                              const IndexMask & /*mask*/) const final
  {
    if (domain != AttrDomain::Curve) {
      return {};
    }
    const OffsetIndices points_by_curve = curves.points_by_curve();
    return VArray<int>::from_func(curves.curves_num(), [points_by_curve](const int64_t curve_i) {
      return points_by_curve[curve_i].size();
    });
  }

  void hash_unique(UniqueHashBytes &hash, fn::FieldHashDeep & /*deep_hash_cache*/) const override
  {
    static constexpr int8_t id = 0;
    hash.add(&id);
  }

  std::optional<AttrDomain> preferred_domain(const bke::CurvesGeometry & /*curves*/) const final
  {
    return AttrDomain::Curve;
  }
};

static void node_geo_exec(GeoNodeExecParams params)
{
  const Field<int> curve_index = params.extract_input<Field<int>>("Curve Index"_ustr);
  if (params.output_is_required("Total"_ustr)) {
    params.set_output(
        "Total"_ustr,
        Field<int>::from_input<bke::EvaluateAtIndexInput>(
            curve_index, Field<int>::from_input<CurvePointCountInput>(), AttrDomain::Curve));
  }
  if (params.output_is_required("Point Index"_ustr)) {
    params.set_output("Point Index"_ustr,
                      Field<int>::from_input<PointsOfCurveInput>(
                          curve_index,
                          params.extract_input<Field<int>>("Sort Index"_ustr),
                          params.extract_input<Field<float>>("Weights"_ustr)));
  }
}

static void node_register()
{
  static bke::bNodeType ntype;
  geo_node_type_base(
      &ntype, "GeometryNodePointsOfCurve"_ustr, GEO_NODE_CURVE_TOPOLOGY_POINTS_OF_CURVE);
  ntype.ui_name = "Points of Curve";
  ntype.ui_description = "Retrieve a point index within a curve";
  ntype.enum_name_legacy = "POINTS_OF_CURVE";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.geometry_node_execute = node_geo_exec;
  ntype.declare = node_declare;
  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_curve_topology_points_of_curve_cc
