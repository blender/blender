/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "BLI_generic_pointer.hh"
#include "BLI_generic_span.hh"
#include "BLI_math_vector_types.hh"
#include "BLI_vector_set.hh"

#include "BKE_volume_grid.hh"
#include "BKE_volume_openvdb.hh"

#include "testing/testing.h"

#ifdef WITH_OPENVDB
#endif

namespace blender::tests {

template<typename U>
inline void EXPECT_NEAR_SPAN_V3(const blender::Span<blender::float3> expected,
                                const blender::Span<blender::float3> actual,
                                const U tolerance)
{
  EXPECT_EQ(expected.size(), actual.size());
  if (expected.size() == actual.size()) {
    for (const int64_t i : expected.index_range()) {
      EXPECT_V3_NEAR(expected[i], actual[i], tolerance);
    }
  }
}

#ifdef WITH_OPENVDB

/** Defines expected properties of a grid to be tested. */
struct GridSpec {
  VolumeGridType type;
  float4x4 transform;
  VectorSet<int3> coordinates;
  GPointer background;
  GSpan values;
  /* Optional, all unspecified values are expected to match the background by default. */
  Span<bool> active = {};
  /* Only for point index grids: lists of indices in each voxel. */
  Vector<Vector<int>> point_indices = {};
};

/**
 * Verify the given grid against the spec.
 * \a GridT is an OpenVDB grid, not a \a bke::VolumeGrid.
 * \a ValueT is a Blender type, not necessarily the same as \a GridT::ValueType.
 */
template<typename GridT, typename ValueT>
inline void EXPECT_GRID_SPEC(const GridSpec &spec,
                             const openvdb::GridBase &actual_base,
                             const float tolerance = 1e-5f)
{
  using TraitsT = bke::VolumeGridTraits<ValueT>;
  using BlenderType = typename TraitsT::BlenderType;
  constexpr bool has_values = !std::is_void_v<BlenderType>;

  const VolumeGridType actual_type = bke::volume_grid::get_type(actual_base.constBaseTree());
  EXPECT_EQ(spec.type, actual_type);
  if (spec.type != actual_type) {
    return;
  }
  const GridT &actual = static_cast<const GridT &>(actual_base);

  EXPECT_EQ(BKE_volume_transform_to_openvdb(spec.transform), actual.transform());

  EXPECT_NE(has_values, spec.values.is_empty());
  if constexpr (has_values) {
    const BlenderType *expect_value = spec.background.get<BlenderType>();
    EXPECT_NE(expect_value, nullptr);
    if (expect_value) {
      EXPECT_EQ(TraitsT::to_openvdb(*expect_value), actual.background());
    }
  }

  for (auto iter = actual.cbeginValueAll(); iter; ++iter) {
    const int3 key = {iter.getCoord().x(), iter.getCoord().y(), iter.getCoord().z()};
    const int spec_index = spec.coordinates.index_of_try(key);

    const bool expect_active = (spec_index >= 0 ?
                                    (spec.active.is_empty() ? true : spec.active[spec_index]) :
                                    false);
    EXPECT_EQ(expect_active, iter.isValueOn());

    if constexpr (has_values) {
      if (spec_index >= 0) {
        const auto expect_value = spec.values.typed<BlenderType>()[spec_index];
        if constexpr (std::is_same_v<BlenderType, float> || std::is_same_v<BlenderType, double>) {
          EXPECT_NEAR(TraitsT::to_openvdb(expect_value), *iter, tolerance);
        }
        else if constexpr (std::is_same_v<BlenderType, float3>) {
          EXPECT_NEAR(TraitsT::to_openvdb(expect_value)[0], (*iter)[0], tolerance);
          EXPECT_NEAR(TraitsT::to_openvdb(expect_value)[1], (*iter)[1], tolerance);
          EXPECT_NEAR(TraitsT::to_openvdb(expect_value)[2], (*iter)[2], tolerance);
        }
        else {
          EXPECT_EQ(TraitsT::to_openvdb(expect_value), *iter);
        }
      }
    }
  }

  /* Special case: point index grids store an index array per leaf node, and the leaf buffer itself
   * contains offsets into this index array. */
  if constexpr (std::is_same_v<GridT, openvdb::tools::PointIndexGrid>) {
    using LeafManager = openvdb::tree::LeafManager<const openvdb::tools::PointIndexTree>;
    using LeafNode = openvdb::tools::PointIndexTree::LeafNodeType;
    using PointIndex = LeafNode::ValueType;

    BLI_assert(spec.point_indices.size() == spec.coordinates.size());

    LeafManager leaf_manager(actual.tree());
    leaf_manager.foreach(
        [&](const LeafNode &leaf, const size_t /*leaf_index*/) {
          for (auto iter = leaf.cbeginValueOn(); iter; ++iter) {
            const int3 key = {iter.getCoord().x(), iter.getCoord().y(), iter.getCoord().z()};
            const int spec_index = spec.coordinates.index_of_try(key);
            const Span<int> expect_indices = spec.point_indices[spec_index];

            const PointIndex *begin, *end;
            leaf.getIndices(iter.offset(), begin, end);
            EXPECT_EQ_SPAN(expect_indices.cast<PointIndex>(),
                           Span<PointIndex>{begin, end - begin});
          }
        },
        /*threaded=*/false);
  }
}

/** Verify a generic grid against the spec. */
inline void EXPECT_GRID_SPEC(GridSpec spec,
                             const openvdb::GridBase &actual,
                             const float tolerance = 1e-5f)
{
  BLI_assert(spec.values.is_empty() || spec.values.size() == spec.coordinates.size());
  BLI_assert(spec.active.is_empty() || spec.active.size() == spec.coordinates.size());

  switch (spec.type) {
    case VOLUME_GRID_FLOAT:
      EXPECT_GRID_SPEC<openvdb::FloatGrid, float>(spec, actual, tolerance);
      break;
    case VOLUME_GRID_VECTOR_FLOAT:
      EXPECT_GRID_SPEC<openvdb::Vec3fGrid, float3>(spec, actual, tolerance);
      break;
    case VOLUME_GRID_BOOLEAN:
      EXPECT_GRID_SPEC<openvdb::BoolGrid, bool>(spec, actual, tolerance);
      break;
    case VOLUME_GRID_DOUBLE:
      EXPECT_GRID_SPEC<openvdb::DoubleGrid, double>(spec, actual, tolerance);
      break;
    case VOLUME_GRID_INT:
      EXPECT_GRID_SPEC<openvdb::Int32Grid, int32_t>(spec, actual, tolerance);
      break;
    case VOLUME_GRID_INT64:
      EXPECT_GRID_SPEC<openvdb::Int64Grid, int64_t>(spec, actual, tolerance);
      break;
    case VOLUME_GRID_VECTOR_INT:
      EXPECT_GRID_SPEC<openvdb::Vec3IGrid, int3>(spec, actual, tolerance);
      break;
    case VOLUME_GRID_VECTOR_DOUBLE:
      EXPECT_GRID_SPEC<openvdb::Vec3dGrid, double3>(spec, actual, tolerance);
      break;
    case VOLUME_GRID_MASK:
      EXPECT_GRID_SPEC<openvdb::MaskGrid, void>(spec, actual, tolerance);
      break;
    case VOLUME_GRID_POINTS:
      EXPECT_GRID_SPEC<openvdb::points::PointDataGrid, void>(spec, actual, tolerance);
      break;
    case VOLUME_GRID_UNKNOWN:
      break;
  }
}

inline void EXPECT_GRID_SPEC(GridSpec spec,
                             const bke::GVolumeGrid &actual,
                             const float tolerance = 1e-5f)
{
  EXPECT_TRUE(bool(actual));
  if (!actual) {
    return;
  }
  bke::VolumeTreeAccessToken tree_token;
  EXPECT_GRID_SPEC(spec, actual->grid(tree_token), tolerance);
}

#endif

}  // namespace blender::tests
