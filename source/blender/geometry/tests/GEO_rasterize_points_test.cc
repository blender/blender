/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_math_matrix.hh"

#include "BKE_gtest_base.hh"
#include "BKE_volume_grid.hh"
#include "BKE_volume_openvdb.hh"

#include "GEO_points_to_volume.hh"
#include "GEO_test_utils.hh"

#include "testing/testing.h"

namespace blender::tests {

#ifdef WITH_OPENVDB

class RasterizePointsTest : public bke::BlenderGTestBase {
 public:
};

/**
 * Grid spec utility to reduce test verbosity.
 * Rasterizing adds a layer of empty active voxels around filled voxels, which requires a lot of
 * additional spec entries. This class has utilities to activate upwind/downwind voxels
 * automatically to simplify specs.
 */
struct RasterizeGridSpec {
 private:
  float4x4 transform_;
  VectorSet<int3> coordinates_;
  Vector<float> values_f_;
  Vector<float3> values_v_;

 public:
  RasterizeGridSpec(const float4x4 &transform) : transform_(transform) {}

  const float4x4 &transform() const
  {
    return transform_;
  }

  GridSpec values_f_spec() const
  {
    GridSpec spec = {VOLUME_GRID_FLOAT, transform_};
    static const float background = 0.0f;
    spec.background = &background;
    spec.coordinates = coordinates_;
    spec.values = values_f_.as_span();
    return spec;
  }

  GridSpec values_v_spec() const
  {
    GridSpec spec = {VOLUME_GRID_VECTOR_FLOAT, transform_};
    static const float3 background = float3(0.0f);
    spec.background = &background;
    spec.coordinates = coordinates_;
    spec.values = values_v_.as_span();
    return spec;
  }

  void add_expected(
      const int x, const int y, const int z, const float value_f, const float3 &value_v)
  {
    const int index = coordinates_.index_of_or_add({x, y, z});
    if (index >= values_f_.size()) {
      values_f_.append(value_f);
      values_v_.append(value_v);
    }
    else {
      values_f_[index] += value_f;
      values_v_[index] += value_v;
    }
  }

  void add_expected(const int x, const int y, const int z, const float value_f)
  {
    add_expected(x, y, z, value_f, float3(value_f));
  }

  /* Insert zero values for any new values inside the coordinate box.
   * Already active values remain unchanged. */
  void activate_box(const int x_min,
                    const int y_min,
                    const int z_min,
                    const int x_max,
                    const int y_max,
                    const int z_max)
  {
    for (int i = x_min; i <= x_max; ++i) {
      for (int j = y_min; j <= y_max; ++j) {
        for (int k = z_min; k <= z_max; ++k) {
          add_expected(i, j, k, 0.0f, float3(0.0f));
        }
      }
    }
  }

  template<typename KernelT> void add_kernel_weights(const float3 &index_pos, const float weight)
  {
    const float support_range = KernelT::support_range;
    const int3 index_min = int3(math::floor(index_pos - support_range + 1.0f));
    const int3 index_max = int3(math::floor(index_pos + support_range));

    for (int x = index_min.x; x <= index_max.x; ++x) {
      for (int y = index_min.y; y <= index_max.y; ++y) {
        for (int z = index_min.z; z <= index_max.z; ++z) {
          /* Note: Important to use same definition of "kernel distance" here as the rasterization
           * function: Distance of the grid node from the point. Otherwise this can yield a
           * different weight for the discontinuous nearest-point kernel depending on the sign! */
          const float factor_x = KernelT::weight(float(x) - index_pos.x);
          const float factor_y = KernelT::weight(float(y) - index_pos.y);
          const float factor_z = KernelT::weight(float(z) - index_pos.z);
          const float factor = factor_x * factor_y * factor_z;
          this->add_expected(x, y, z, weight * factor, float3(weight) * factor);
        }
      }
    }
  };
};

static void test_case(const geometry::KernelType kernel_type, const RasterizeGridSpec &spec)
{
  /* Small rounding errors in rasterization can add up, use a more relaxed threshold. */
  const float tolerance = 1e-3f;

  const Vector<float3> positions = {
      float3(0.1f, 0.1f, 0.1f),
      float3(3.0f, 0.0f, 0.0f),
      float3(3.1f, 0.0f, 0.0f),
  };
  const Vector<float> values_f = {1.0f, 1.0f, 1.0f};
  const Vector<float3> values_v = {float3(1.0f), float3(1.0f), float3(1.0f)};

  Vector<geometry::PointDataGridAttributeInfo> point_data_grid_attributes;
  point_data_grid_attributes.append({"values_f", values_f.as_span()});
  point_data_grid_attributes.append({"values_v", values_v.as_span()});
  const geometry::MappedPointDataGrid point_data_grid = geometry::points_to_point_data_grid(
      positions, point_data_grid_attributes, spec.transform());

  Vector<geometry::PointRasterizeAttributeInfo> point_rasterize_attributes;
  point_rasterize_attributes.append({"values_f", geometry::PointRasterizeType::Scalar});
  point_rasterize_attributes.append({"values_v", geometry::PointRasterizeType::Vector});
  Array<bke::GVolumeGrid> attribute_grids(2);
  geometry::points_rasterize(
      point_data_grid, kernel_type, point_rasterize_attributes, spec.transform(), attribute_grids);
  EXPECT_GRID_SPEC(spec.values_f_spec(), attribute_grids[0], tolerance);
  EXPECT_GRID_SPEC(spec.values_v_spec(), attribute_grids[1], tolerance);
}

TEST_F(RasterizePointsTest, nearest_point)
{
  using KernelT = geometry::grid_sampling::NearestPointKernel;

  const float4x4 grid_transform = math::from_scale<float4x4>(float3(0.2f));
  RasterizeGridSpec spec(grid_transform);

  spec.add_kernel_weights<KernelT>({0.5f, 0.5f, 0.5f}, 1.0f);

  spec.add_kernel_weights<KernelT>({15.0f, 0.0f, 0.0f}, 1.0f);
  spec.add_kernel_weights<KernelT>({15.4999f, 0.0f, 0.0f}, 1.0f);

  test_case(geometry::KernelType::NearestPoint, spec);
}

TEST_F(RasterizePointsTest, linear)
{
  using KernelT = geometry::grid_sampling::LinearKernel;

  const float4x4 grid_transform = math::from_scale<float4x4>(float3(0.2f));
  RasterizeGridSpec spec(grid_transform);

  spec.add_kernel_weights<KernelT>({0.5f, 0.5f, 0.5f}, 1.0f);
  spec.activate_box(0, 0, 0, 2, 2, 2);

  spec.add_kernel_weights<KernelT>({15.0f, 0.0f, 0.0f}, 1.0f);
  spec.add_kernel_weights<KernelT>({15.4999f, 0.0f, 0.0f}, 1.0f);
  spec.activate_box(14, -1, -1, 16, 1, 1);

  test_case(geometry::KernelType::Linear, spec);
}

TEST_F(RasterizePointsTest, quadratic)
{
  using KernelT = geometry::grid_sampling::QuadraticBSplineKernel;

  const float4x4 grid_transform = math::from_scale<float4x4>(float3(0.2f));
  RasterizeGridSpec spec(grid_transform);

  spec.add_kernel_weights<KernelT>({0.5f, 0.5f, 0.5f}, 1.0f);
  spec.activate_box(0, 0, 0, 2, 2, 2);

  spec.add_kernel_weights<KernelT>({15.0f, 0.0f, 0.0f}, 1.0f);
  spec.add_kernel_weights<KernelT>({15.4999f, 0.0f, 0.0f}, 1.0f);
  spec.activate_box(14, -1, -1, 16, 1, 1);

  test_case(geometry::KernelType::Quadratic, spec);
}

TEST_F(RasterizePointsTest, cubic)
{
  using KernelT = geometry::grid_sampling::CubicBSplineKernel;

  const float4x4 grid_transform = math::from_scale<float4x4>(float3(0.2f));
  RasterizeGridSpec spec(grid_transform);

  spec.add_kernel_weights<KernelT>({0.5f, 0.5f, 0.5f}, 1.0f);
  spec.activate_box(-1, -1, -1, 3, 3, 3);

  spec.add_kernel_weights<KernelT>({15.0f, 0.0f, 0.0f}, 1.0f);
  spec.add_kernel_weights<KernelT>({15.4999f, 0.0f, 0.0f}, 1.0f);
  spec.activate_box(13, -2, -2, 17, 2, 2);

  test_case(geometry::KernelType::Cubic, spec);
}

#endif

}  // namespace blender::tests
