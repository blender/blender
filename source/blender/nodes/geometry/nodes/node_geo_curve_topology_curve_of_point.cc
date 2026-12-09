/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BKE_curves.hh"

#include "node_geometry_util.hh"

namespace blender::nodes::node_geo_curve_topology_curve_of_point_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Int>("Point Index"_ustr)
      .default_input_type(NODE_DEFAULT_INPUT_INDEX_FIELD)
      .description("The control point to retrieve data from")
      .structure_type(StructureType::Field);
  b.add_output<decl::Int>("Curve Index"_ustr)
      .structure_type(StructureType::Field)
      .propagate_references()
      .description("The curve the control point is part of");
  b.add_output<decl::Int>("Index in Curve"_ustr)
      .structure_type(StructureType::Field)
      .propagate_references()
      .description("How far along the control point is along its curve");
}

class CurveOfPointInput final : public bke::CurvesFieldInput {
 public:
  CurveOfPointInput() : bke::CurvesFieldInput(CPPType::get<int>(), "Point Curve Index") {}

  fn::FieldInputValues get_values_for_context(const bke::CurvesGeometry &curves,
                                              const AttrDomain domain,
                                              const IndexMask &mask) const final
  {
    if (domain != AttrDomain::Point) {
      return {};
    }
    Array<int> point_curves(mask.min_array_size());
    index_mask::foreach_segment_with_group(
        mask,
        curves.points_by_curve(),
        [&](const IndexMaskSegment points, const int curve) {
          for (const int64_t point : points) {
            point_curves[point] = curve;
          }
        },
        exec_mode::parallel);
    return VArray<int>::from_container(std::move(point_curves));
  }

  void hash_unique(UniqueHashBytes &hash, fn::FieldHashDeep & /*deep_hash_cache*/) const override
  {
    static constexpr int8_t id = 0;
    hash.add(&id);
  }

  std::optional<AttrDomain> preferred_domain(const bke::CurvesGeometry & /*curves*/) const final
  {
    return AttrDomain::Point;
  }
};

class PointIndexInCurveInput final : public bke::CurvesFieldInput {
 public:
  PointIndexInCurveInput() : bke::CurvesFieldInput(CPPType::get<int>(), "Point Index in Curve") {}

  fn::FieldInputValues get_values_for_context(const bke::CurvesGeometry &curves,
                                              const AttrDomain domain,
                                              const IndexMask &mask) const final
  {
    if (domain != AttrDomain::Point) {
      return {};
    }
    const OffsetIndices points_by_curve = curves.points_by_curve();
    Array<int> indices_in_curve(mask.min_array_size());
    index_mask::foreach_segment_with_group(
        mask,
        points_by_curve,
        [&](const IndexMaskSegment points, const int curve) {
          const int curve_start = int(points_by_curve[curve].start());
          for (const int64_t point : points) {
            indices_in_curve[point] = int(point) - curve_start;
          }
        },
        exec_mode::parallel);
    return VArray<int>::from_container(std::move(indices_in_curve));
  }

  void hash_unique(UniqueHashBytes &hash, fn::FieldHashDeep & /*deep_hash_cache*/) const override
  {
    static constexpr int8_t id = 0;
    hash.add(&id);
  }

  std::optional<AttrDomain> preferred_domain(const bke::CurvesGeometry & /*curves*/) const override
  {
    return AttrDomain::Point;
  }
};

static void node_geo_exec(GeoNodeExecParams params)
{
  const Field<int> point_index = params.extract_input<Field<int>>("Point Index"_ustr);
  if (params.output_is_required("Curve Index"_ustr)) {
    params.set_output(
        "Curve Index"_ustr,
        Field<int>::from_input<bke::EvaluateAtIndexInput>(
            point_index, Field<int>::from_input<CurveOfPointInput>(), AttrDomain::Point));
  }
  if (params.output_is_required("Index in Curve"_ustr)) {
    params.set_output(
        "Index in Curve"_ustr,
        Field<int>::from_input<bke::EvaluateAtIndexInput>(
            point_index, Field<int>::from_input<PointIndexInCurveInput>(), AttrDomain::Point));
  }
}

static void node_register()
{
  static bke::bNodeType ntype;
  geo_node_type_base(
      &ntype, "GeometryNodeCurveOfPoint"_ustr, GEO_NODE_CURVE_TOPOLOGY_CURVE_OF_POINT);
  ntype.ui_name = "Curve of Point";
  ntype.ui_description = "Retrieve the curve a control point is part of";
  ntype.enum_name_legacy = "CURVE_OF_POINT";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.geometry_node_execute = node_geo_exec;
  ntype.declare = node_declare;
  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_curve_topology_curve_of_point_cc
