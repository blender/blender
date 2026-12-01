/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#ifdef WITH_OPENVDB
#  include <openvdb/openvdb.h>
#  include <openvdb/tools/Composite.h>
#endif

#include "BKE_list.hh"
#include "BKE_volume_grid.hh"

#include "GEO_volume_grid_resample.hh"

#include "NOD_rna_define.hh"

#include "UI_interface_layout.hh"
#include "UI_resources.hh"

#include "node_geometry_util.hh"

namespace blender::nodes::node_geo_sdf_grid_boolean_cc {

enum class Operation {
  Intersect = 0,
  Union = 1,
  Difference = 2,
};

static void node_declare(NodeDeclarationBuilder &b)
{
  const bNode *node = b.node_or_null();

  auto &first_grid =
      b.add_input<decl::Float>("Grid 1"_ustr).hide_value().structure_type(StructureType::Grid);

  if (node) {
    static const auto make_available = [](bNode &node) {
      node.custom1 = int16_t(Operation::Difference);
    };
    switch (Operation(node->custom1)) {
      case Operation::Intersect:
      case Operation::Union:
        b.add_input<decl::Float>("Grid"_ustr, "Grid 2"_ustr)
            .hide_value()
            .multi_input()
            .make_available(make_available)
            .structure_type(StructureType::Grid);
        break;
      case Operation::Difference:
        b.add_input<decl::Float>("Grid 2"_ustr)
            .hide_value()
            .multi_input()
            .make_available(make_available)
            .structure_type(StructureType::Grid);
        break;
    }
  }

  b.add_output<decl::Float>("Grid"_ustr).hide_value().structure_type(StructureType::Grid);

  if (node) {
    switch (Operation(node->custom1)) {
      case Operation::Intersect:
      case Operation::Union:
        first_grid.available(false);
        break;
      case Operation::Difference:
        first_grid.available(true);
        break;
    }
  }
}

static void node_layout(ui::Layout &layout, bContext * /*C*/, PointerRNA *ptr)
{
  layout.prop(ptr, "operation", UI_ITEM_NONE, "", ICON_NONE);
}

static void node_init(bNodeTree * /*tree*/, bNode *node)
{
  node->custom1 = int16_t(Operation::Difference);
}

#ifdef WITH_OPENVDB

static std::optional<std::string> validate_sdf_grid(const openvdb::FloatGrid &grid)
{
  if (grid.background() <= 0.0f) {
    return "SDF background value must be greater than zero";
  }
  return std::nullopt;
}

/* The first valid operand is used to define the output grid. */
struct ResultData {
  bke::VolumeGrid<float> operand;
  bke::VolumeTreeAccessToken tree_token;
  openvdb::FloatGrid &grid;
};

#endif

static void node_geo_exec(GeoNodeExecParams params)
{
#ifdef WITH_OPENVDB
  const Operation operation = Operation(params.node().custom1);

  List<bke::VolumeGrid<float>> operands_list = params.extract_input<List<bke::VolumeGrid<float>>>(
      "Grid 2"_ustr);
  if (operands_list.is_empty()) {
    params.set_default_remaining_outputs();
    return;
  }
  MutableSpan<bke::VolumeGrid<float>> operands = operands_list.ensure_span_for_write();

  std::optional<ResultData> result;
  if (operation == Operation::Difference) {
    bke::VolumeGrid<float> primary = params.extract_input<bke::VolumeGrid<float>>("Grid 1"_ustr);
    if (!primary) {
      params.set_default_remaining_outputs();
      return;
    }

    bke::VolumeTreeAccessToken tree_token;
    openvdb::FloatGrid &grid = primary.grid_for_write(tree_token);
    if (std::optional error = validate_sdf_grid(grid)) {
      params.error_message_add(NodeWarningType::Warning, TIP_("Grid: " + (*error)));
      params.set_default_remaining_outputs();
      return;
    }

    result.emplace(ResultData{std::move(primary), std::move(tree_token), grid});
  }

  for (bke::VolumeGrid<float> &operand : operands) {
    if (!operand) {
      continue;
    }

    bke::VolumeTreeAccessToken tree_token;
    std::shared_ptr<openvdb::FloatGrid> resampled_storage;
    openvdb::FloatGrid &grid =
        result ? geometry::resample_sdf_grid_if_necessary(
                     operand, tree_token, result->grid.transform(), resampled_storage) :
                 operand.grid_for_write(tree_token);
    if (std::optional error = validate_sdf_grid(grid)) {
      params.error_message_add(NodeWarningType::Warning, TIP_("Grid 2: " + (*error)));
      continue;
    }

    if (result) {
      try {
        switch (operation) {
          case Operation::Intersect:
            openvdb::tools::csgIntersection(result->grid, grid);
            break;
          case Operation::Union:
            openvdb::tools::csgUnion(result->grid, grid);
            break;
          case Operation::Difference:
            openvdb::tools::csgDifference(result->grid, grid);
            break;
        }
      }
      catch (const openvdb::Exception & /*ex*/) {
        params.error_message_add(NodeWarningType::Error, TIP_("OpenVDB error"));
        params.set_default_remaining_outputs();
        return;
      }
      result->operand->tag_tree_modified();
    }
    else {
      /* Resampling only starts with the 2nd valid operand. */
      BLI_assert(!resampled_storage);
      result.emplace(ResultData{std::move(operand), std::move(tree_token), grid});
    }
  }

  if (result) {
    params.set_output("Grid"_ustr, std::move(result->operand));
  }
  else {
    params.set_default_remaining_outputs();
  }
#else
  node_geo_exec_with_missing_openvdb(params);
#endif
}

static void node_rna(StructRNA *srna)
{
  static const EnumPropertyItem operation_items[] = {
      {int(Operation::Intersect),
       "INTERSECT",
       0,
       "Intersect",
       "Keep the part of the grids that is common between all operands"},
      {int(Operation::Union), "UNION", 0, "Union", "Combine grids in an additive way"},
      {int(Operation::Difference),
       "DIFFERENCE",
       0,
       "Difference",
       "Combine grids in a subtractive way"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  RNA_def_node_enum(srna,
                    "operation",
                    "Operation",
                    "",
                    operation_items,
                    NOD_inline_enum_accessors(custom1),
                    int(Operation::Difference));
}

static void node_register()
{
  static bke::bNodeType ntype;
  geo_node_type_base(&ntype, "GeometryNodeSDFGridBoolean"_ustr, GEO_NODE_SDF_GRID_BOOLEAN);
  ntype.ui_name = "SDF Grid Boolean";
  ntype.ui_description = "Cut, subtract, or join multiple SDF volume grid inputs";
  ntype.enum_name_legacy = "SDF_GRID_BOOLEAN";
  ntype.nclass = NODE_CLASS_GEOMETRY;
  ntype.declare = node_declare;
  ntype.initfunc = node_init;
  ntype.draw_buttons = node_layout;
  ntype.geometry_node_execute = node_geo_exec;
  bke::node_register_type(ntype);
  node_rna(ntype.rna_ext.srna);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_geo_sdf_grid_boolean_cc
