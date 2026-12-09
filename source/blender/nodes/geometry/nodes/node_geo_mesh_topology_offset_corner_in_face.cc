/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_ranked_bit_span.hh"

#include "DNA_mesh_types.h"

#include "node_geometry_util.hh"

namespace blender::nodes::node_geo_mesh_topology_offset_corner_in_face_cc {

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Int>("Corner Index"_ustr)
      .default_input_type(NODE_DEFAULT_INPUT_INDEX_FIELD)
      .description("The corner to retrieve data from. Defaults to the corner from the context")
      .structure_type(StructureType::Field);
  b.add_input<decl::Int>("Offset"_ustr)
      .structure_type(StructureType::Field)
      .description(
          "The number of corners to move around the face before finding the result, "
          "circling around the start of the face if necessary");
  b.add_output<decl::Int>("Corner Index"_ustr)
      .structure_type(StructureType::Field)
      .propagate_references()
      .description("The index of the offset corner");
}

class OffsetCornerInFaceFieldInput final : public bke::MeshFieldInput {
  const Field<int> corner_index_;
  const Field<int> offset_;

 public:
  OffsetCornerInFaceFieldInput(Field<int> corner_index, Field<int> offset)
      : bke::MeshFieldInput(CPPType::get<int>(), "Offset Corner in Face"),
        corner_index_(std::move(corner_index)),
        offset_(std::move(offset))
  {
  }

  fn::FieldInputValues get_values_for_context(const Mesh &mesh,
                                              const AttrDomain domain,
                                              const IndexMask &mask) const final
  {
    const IndexRange corner_range(mesh.corners_num);
    const OffsetIndices faces = mesh.faces();

    const bke::MeshFieldContext context{mesh, domain};
    fn::FieldEvaluator evaluator{context, &mask};
    evaluator.add(corner_index_);
    evaluator.add(offset_);
    evaluator.evaluate();
    const VArray<int> corner_indices = evaluator.get_evaluated<int>(0);
    const VArray<int> offsets = evaluator.get_evaluated<int>(1);

    const RankedBitSpan corner_to_face = mesh.corner_to_face_map();

    Array<int> offset_corners(mask.min_array_size());
    mask.foreach_index_optimized<int>(
        [&](const int selection_i) {
          const int corner = corner_indices[selection_i];
          const int offset = offsets[selection_i];
          if (!IndexRange(mesh.corners_num).contains(corner)) {
            offset_corners[selection_i] = 0;
            return;
          }
          const IndexRange face = faces[corner_to_face.rank(corner)];
          const int corner_index_in_face = corner - face.start();
          offset_corners[selection_i] = face.start() +
                                        math::mod_periodic<int>(corner_index_in_face + offset,
                                                                face.size());
        },
        exec_mode::grain_size(4096));

    return VArray<int>::from_container(std::move(offset_corners));
  }

  void foreach_recursive_field(FunctionRef<void(const GField &)> fn) const override
  {
    fn(corner_index_);
    fn(offset_);
  }

  void hash_unique(UniqueHashBytes &hash, fn::FieldHashDeep &deep_hash_cache) const final
  {
    static constexpr int8_t id = 0;
    hash.add(&id);
    hash.add(deep_hash_cache.ensure(corner_index_));
    hash.add(deep_hash_cache.ensure(offset_));
  }

  std::optional<AttrDomain> preferred_domain(const Mesh & /*mesh*/) const final
  {
    return AttrDomain::Corner;
  }
};

static void node_geo_exec(GeoNodeExecParams params)
{
  params.set_output("Corner Index"_ustr,
                    Field<int>::from_input<OffsetCornerInFaceFieldInput>(
                        params.extract_input<Field<int>>("Corner Index"_ustr),
                        params.extract_input<Field<int>>("Offset"_ustr)));
}

static void node_register()
{
  static bke::bNodeType ntype;
  geo_node_type_base(
      &ntype, "GeometryNodeOffsetCornerInFace"_ustr, GEO_NODE_MESH_TOPOLOGY_OFFSET_CORNER_IN_FACE);
  ntype.ui_name = "Offset Corner in Face";
  ntype.ui_description = "Retrieve corners in the same face as another";
  ntype.enum_name_legacy = "OFFSET_CORNER_IN_FACE";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.geometry_node_execute = node_geo_exec;
  ntype.declare = node_declare;
  ntype.default_width = bke::NodeWidth::_160;
  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_mesh_topology_offset_corner_in_face_cc
