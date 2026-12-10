/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_math_matrix.hh"

#include "BKE_gtest_base.hh"
#include "BKE_volume_grid.hh"
#include "BKE_volume_openvdb.hh"

#include "GEO_grid_samplers.hh"

#include "testing/testing.h"

namespace blender::tests {

#ifdef WITH_OPENVDB

class GridSamplersTest : public bke::BlenderGTestBase {
 public:
};

template<typename T>
bke::VolumeGrid<T> create_grid(const float4x4 &transform, const int3 &filled_voxel, const T &value)
{
  using TraitsT = bke::VolumeGridTraits<T>;
  using GridT = bke::OpenvdbGridType<T>;

  typename GridT::Ptr grid = GridT::create();
  grid->transform() = BKE_volume_transform_to_openvdb(transform);
  const openvdb::Coord filled_coord{filled_voxel.x, filled_voxel.y, filled_voxel.z};
  grid->fill(openvdb::CoordBBox(filled_coord, filled_coord), TraitsT::to_openvdb(value));
  return bke::VolumeGrid<T>(std::move(grid));
}

template<typename ValueT, typename SamplerT>
static void test_case(const Span<float3> coords,
                      const Span<ValueT> expected_values,
                      const Span<bool> expected_active = {})
{
  using TraitsT = bke::VolumeGridTraits<ValueT>;
  using GridT = bke::OpenvdbGridType<ValueT>;
  using AccessorT = typename GridT::ConstAccessor;
  using OpenVDBValueT = typename GridT::ValueType;

  BLI_assert(expected_values.size() == coords.size());
  BLI_assert(expected_active.is_empty() || expected_active.size() == coords.size());

  const float4x4 grid_transform = math::from_scale<float4x4>(float3(0.2f));
  const int3 filled_voxel = {2, -3, 0};
  constexpr float tolerance = 1e-5f;
  const ValueT grid_value = ValueT{1};

  const bke::VolumeGrid<ValueT> grid = create_grid<ValueT>(
      grid_transform, filled_voxel, grid_value);
  bke::VolumeTreeAccessToken tree_token;
  const GridT &vdb_grid = grid.grid(tree_token);
  AccessorT accessor = vdb_grid.getConstAccessor();

  for (const int i : coords.index_range()) {
    OpenVDBValueT result_vdb;
    const openvdb::Vec3f coord = {coords[i].x, coords[i].y, coords[i].z};

    bool active = SamplerT::template sample<AccessorT>(accessor, coord, result_vdb);

    if (!expected_active.is_empty()) {
      EXPECT_EQ(expected_active[i], active) << "Active state mismatch at coordinate " << coords[i];
    }

    {
      const ValueT result = TraitsT::to_blender(result_vdb);
      if constexpr (std::is_same_v<ValueT, float>) {
        EXPECT_NEAR(expected_values[i], result, tolerance)
            << "Value mismatch at coordinate " << coords[i];
      }
      else if constexpr (std::is_same_v<ValueT, int> || std::is_same_v<ValueT, bool>) {
        EXPECT_EQ(expected_values[i], result) << "Value mismatch at coordinate " << coords[i];
      }
      else if constexpr (std::is_same_v<ValueT, float3>) {
        // TODO can message stream be supported here?
        SCOPED_TRACE((std::stringstream() << "Value at " << coords[i]).str());
        EXPECT_V3_NEAR(expected_values[i], result, tolerance)
        /*<< "Value mismatch at coordinate " << coords[i]*/;
      }
      else {
        BLI_assert_unreachable_static();
      }
    }
  }
}

TEST_F(GridSamplersTest, nearest_point)
{
  using SamplerT = geometry::NearestPointSampler;

  const Vector<float3> coords = {
      {1.0f, -3.0f, 0.0f},
      {1.5f, -3.0f, 0.0f},
      {2.0f, -3.0f, 0.0f},
      {2.5f, -3.0f, 0.0f},
      {3.0f, -3.0f, 0.0f},
  };

  test_case<float, SamplerT>(coords,
                             {
                                 0.0f,
                                 1.0f,
                                 1.0f,
                                 0.0f,
                                 0.0f,
                             });
  test_case<float3, SamplerT>(coords,
                              {
                                  float3{0.0f},
                                  float3{1.0f},
                                  float3{1.0f},
                                  float3{0.0f},
                                  float3{0.0f},
                              });
}

TEST_F(GridSamplersTest, linear)
{
  using SamplerT = geometry::LinearSampler;

  const Vector<float3> coords = {
      {1.0f, -3.0f, 0.0f},
      {1.5f, -3.0f, 0.0f},
      {2.0f, -3.0f, 0.0f},
      {2.5f, -3.0f, 0.0f},
      {3.0f, -3.0f, 0.0f},
  };

  constexpr float v0 = 1.0f;
  constexpr float v1 = 0.5f;

  test_case<float, SamplerT>(coords,
                             {
                                 0.00f,
                                 v1,
                                 v0,
                                 v1,
                                 0.00f,
                             });
  test_case<float3, SamplerT>(coords,
                              {
                                  float3{0.00f},
                                  float3{v1},
                                  float3{v0},
                                  float3{v1},
                                  float3{0.00f},
                              });
}

TEST_F(GridSamplersTest, quadratic)
{
  using SamplerT = geometry::QuadraticBSplineSampler;

  const Vector<float3> coords = {
      {0.0f, -3.0f, 0.0f},
      {0.5f, -3.0f, 0.0f},
      {1.0f, -3.0f, 0.0f},
      {1.5f, -3.0f, 0.0f},
      {2.0f, -3.0f, 0.0f},
      {2.5f, -3.0f, 0.0f},
      {3.0f, -3.0f, 0.0f},
      {3.5f, -3.0f, 0.0f},
      {4.0f, -3.0f, 0.0f},
  };

  constexpr float v0 = 6.0f / 8.0f;
  constexpr float v1 = 4.0f / 8.0f;
  constexpr float v2 = 1.0f / 8.0f;

  test_case<float, SamplerT>(coords,
                             {
                                 0.0f,
                                 0.0f,
                                 v2 * v0 * v0,
                                 v1 * v0 * v0,
                                 v0 * v0 * v0,
                                 v1 * v0 * v0,
                                 v2 * v0 * v0,
                                 0.0f,
                                 0.0f,
                             });
  test_case<float3, SamplerT>(coords,
                              {
                                  float3{0.0f},
                                  float3{0.0f},
                                  float3{v2 * v0 * v0},
                                  float3{v1 * v0 * v0},
                                  float3{v0 * v0 * v0},
                                  float3{v1 * v0 * v0},
                                  float3{v2 * v0 * v0},
                                  float3{0.0f},
                                  float3{0.0f},
                              });
}

TEST_F(GridSamplersTest, cubic)
{
  using SamplerT = geometry::CubicBSplineSampler;

  const Vector<float3> coords = {
      {0.0f, -3.0f, 0.0f},
      {0.5f, -3.0f, 0.0f},
      {1.0f, -3.0f, 0.0f},
      {1.5f, -3.0f, 0.0f},
      {2.0f, -3.0f, 0.0f},
      {2.5f, -3.0f, 0.0f},
      {3.0f, -3.0f, 0.0f},
      {3.5f, -3.0f, 0.0f},
      {4.0f, -3.0f, 0.0f},
  };

  constexpr float v0 = 32.0f / 48.0f;
  constexpr float v1 = 23.0f / 48.0f;
  constexpr float v2 = 8.0f / 48.0f;
  constexpr float v3 = 1.0f / 48.0f;

  test_case<float, SamplerT>(coords,
                             {
                                 0.0f,
                                 v3 * v0 * v0,
                                 v2 * v0 * v0,
                                 v1 * v0 * v0,
                                 v0 * v0 * v0,
                                 v1 * v0 * v0,
                                 v2 * v0 * v0,
                                 v3 * v0 * v0,
                                 0.0f,
                             });
  test_case<float3, SamplerT>(coords,
                              {
                                  float3{0.0f},
                                  float3{v3 * v0 * v0},
                                  float3{v2 * v0 * v0},
                                  float3{v1 * v0 * v0},
                                  float3{v0 * v0 * v0},
                                  float3{v1 * v0 * v0},
                                  float3{v2 * v0 * v0},
                                  float3{v3 * v0 * v0},
                                  float3{0.0f},
                              });
}

#endif

}  // namespace blender::tests
