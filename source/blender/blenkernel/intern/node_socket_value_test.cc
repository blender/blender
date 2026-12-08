/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BKE_geometry_set.hh"
#include "BKE_gtest_base.hh"
#include "BKE_node_socket_value.hh"
#include "BKE_volume_grid.hh"

#include "FN_field.hh"
#include "FN_field_evaluation.hh"

#include "NOD_geometry_nodes_bundle.hh"
#include "NOD_geometry_nodes_list.hh"

#ifdef WITH_OPENVDB
#  include <openvdb/Grid.h>
#endif

#include "testing/testing.h"

namespace blender::bke::tests {

using nodes::Bundle;
using nodes::BundleKey;
using nodes::BundlePtr;
using nodes::GList;
using nodes::GListPtr;
using nodes::List;
using nodes::ListPtr;

class SocketValueVariantTest : public BlenderGTestBase {};

TEST_F(SocketValueVariantTest, SimpleInt)
{
  SocketValueVariant s;
  {
    int &x = s.ensure_type<int>();
    x = 5;
  }
  {
    const int *x = s.get_if<int>();
    EXPECT_NE(x, nullptr);
    EXPECT_EQ(*x, 5);
  }
}

TEST_F(SocketValueVariantTest, IntToFloat)
{
  SocketValueVariant s;
  {
    float &x = s.ensure_type<float>();
    x = 5.3f;
  }
  {
    const int *x = s.get_if<int>();
    EXPECT_EQ(x, nullptr);
  }
  {
    int &x = s.ensure_type<int>();
    EXPECT_EQ(x, 5);
  }
}

TEST_F(SocketValueVariantTest, IntToIntField)
{
  SocketValueVariant s;
  s.ensure_type<int>() = 23;
  const fn::Field<int> &f = s.ensure_type<fn::Field<int>>();
  EXPECT_FALSE(f.depends_on_input());
  EXPECT_EQ(fn::evaluate_constant_field(f), 23);
}

TEST_F(SocketValueVariantTest, IntToFloatField)
{
  SocketValueVariant s;
  s.ensure_type<int>() = 23;
  const fn::Field<float> &f = s.ensure_type<fn::Field<float>>();
  EXPECT_FALSE(f.depends_on_input());
  EXPECT_EQ(fn::evaluate_constant_field(f), 23.0f);
}

TEST_F(SocketValueVariantTest, IntToGField)
{
  SocketValueVariant s;
  s.ensure_type<int>() = 23;
  const fn::GField &f = s.ensure_type<fn::GField>();
  EXPECT_FALSE(f.depends_on_input());
  EXPECT_TRUE(f.cpp_type().is<int>());
  EXPECT_EQ(fn::evaluate_constant_field(f.typed<int>()), 23);
}

TEST_F(SocketValueVariantTest, ConstantIntFieldToInt)
{
  SocketValueVariant s;
  s.ensure_type<fn::Field<int>>() = fn::Field<int>(42);
  const int &v = s.ensure_type<int>();
  EXPECT_EQ(v, 42);
}

TEST_F(SocketValueVariantTest, ConstantIntFieldToFloat)
{
  SocketValueVariant s;
  s.ensure_type<fn::Field<int>>() = fn::Field<int>(42);
  const float &v = s.ensure_type<float>();
  EXPECT_EQ(v, 42.0f);
}

TEST_F(SocketValueVariantTest, ConstIntFieldToFloatField)
{
  SocketValueVariant s;
  s.ensure_type<fn::Field<int>>() = fn::Field<int>(42);
  const fn::Field<float> &f = s.ensure_type<fn::Field<float>>();
  EXPECT_FALSE(f.depends_on_input());
  EXPECT_EQ(fn::evaluate_constant_field(f), 42.0f);
}

TEST_F(SocketValueVariantTest, IndexFieldToFloatField)
{
  SocketValueVariant s;
  s.ensure_type<fn::Field<int>>() = fn::IndexFieldInput::get_field();
  const fn::Field<float> &f = s.ensure_type<fn::Field<float>>();
  EXPECT_TRUE(f.depends_on_input());

  fn::FieldContext context;
  fn::FieldEvaluator evaluator{context, 5};
  evaluator.add(f);
  evaluator.evaluate();
  const VArray<float> values = evaluator.get_evaluated<float>(0);
  EXPECT_EQ(values.size(), 5);
  EXPECT_EQ(values[0], 0.0f);
  EXPECT_EQ(values[1], 1.0f);
  EXPECT_EQ(values[2], 2.0f);
  EXPECT_EQ(values[3], 3.0f);
  EXPECT_EQ(values[4], 4.0f);
}

TEST_F(SocketValueVariantTest, SimpleList)
{
  SocketValueVariant s;
  s.ensure_type<ListPtr<int>>() = List<int>::from_container(Vector<int>{1, 2, 3, 4, 5});
  VArray<int> values = s.ensure_type<ListPtr<int>>()->varray();
  EXPECT_EQ(values.size(), 5);
  EXPECT_EQ(values[0], 1);
  EXPECT_EQ(values[1], 2);
  EXPECT_EQ(values[2], 3);
  EXPECT_EQ(values[3], 4);
  EXPECT_EQ(values[4], 5);
}

TEST_F(SocketValueVariantTest, IntListToFloatList)
{
  SocketValueVariant s;
  s.ensure_type<ListPtr<int>>() = List<int>::from_container(Vector<int>{1, 2, 3, 4, 5});
  VArray<float> values = s.ensure_type<ListPtr<float>>()->varray();
  EXPECT_EQ(values.size(), 5);
  EXPECT_EQ(values[0], 1.0f);
  EXPECT_EQ(values[1], 2.0f);
  EXPECT_EQ(values[2], 3.0f);
  EXPECT_EQ(values[3], 4.0f);
  EXPECT_EQ(values[4], 5.0f);
}

TEST_F(SocketValueVariantTest, IntToIntList)
{
  SocketValueVariant s;
  s.ensure_type<int>() = 42;
  const ListPtr<int> &list = s.ensure_type<ListPtr<int>>();
  /* Implicit conversion from single value to list is not allowed. */
  EXPECT_FALSE(list);
}

TEST_F(SocketValueVariantTest, SimpleString)
{
  SocketValueVariant s;
  s.ensure_type<std::string>() = "Hello World!";
  EXPECT_EQ(s.ensure_type<std::string>(), "Hello World!");
}

TEST_F(SocketValueVariantTest, SimpleBundle)
{
  SocketValueVariant s;
  s.ensure_type<BundlePtr>() = BundlePtr(Bundle::create());
  {
    Bundle &b = s.ensure_type<BundlePtr>().ensure_mutable_inplace();
    b.add(*BundleKey::from_str("A"), 42);
    b.add(*BundleKey::from_str("B"), 42.0f);
  }
  {
    const BundlePtr &b = s.ensure_type<BundlePtr>();
    EXPECT_EQ(b->lookup(*BundleKey::from_str("A"))->as<int>(), 42);
    EXPECT_EQ(b->lookup(*BundleKey::from_str("B"))->as<float>(), 42.0f);
  }
}

#ifdef WITH_OPENVDB

TEST_F(SocketValueVariantTest, SimpleVolumeGrid)
{
  SocketValueVariant s;
  s.ensure_type<GVolumeGrid>() = GVolumeGrid(openvdb::FloatGrid::create());
  const GVolumeGrid &grid = s.ensure_type<GVolumeGrid>();
  EXPECT_EQ(grid->active_tiles(), 0);
}

TEST_F(SocketValueVariantTest, SimpleFloatVolumeGrid)
{
  SocketValueVariant s;
  s.ensure_type<VolumeGrid<float>>() = VolumeGrid<float>(openvdb::FloatGrid::create());
  const VolumeGrid<float> &grid = s.ensure_type<VolumeGrid<float>>();
  EXPECT_EQ(grid->active_tiles(), 0);
}

TEST_F(SocketValueVariantTest, VolumeGridToSingle)
{
  SocketValueVariant s;
  s.ensure_type<GVolumeGrid>() = GVolumeGrid(openvdb::FloatGrid::create());
  const int &v = s.ensure_type<int>();
  /* There is no valid conversion, so this is 0 independent of the grid. */
  EXPECT_EQ(v, 0);
}

TEST_F(SocketValueVariantTest, SingleToVolumeGrid)
{
  SocketValueVariant s;
  s.ensure_type<int>() = 42;
  const GVolumeGrid &grid = s.ensure_type<GVolumeGrid>();
  /* These is no valid conversion from single to volume grid. */
  EXPECT_FALSE(grid);
}

TEST_F(SocketValueVariantTest, IntVolumeGridToFloatVolumeGrid)
{
  SocketValueVariant s;
  {
    std::shared_ptr<openvdb::Int32Grid> int_grid = std::make_shared<openvdb::Int32Grid>();
    int_grid->tree().root().setBackground(42, true);
    s.ensure_type<VolumeGrid<int>>() = VolumeGrid<int>(std::move(int_grid));
  }
  const VolumeGrid<float> &grid = s.ensure_type<VolumeGrid<float>>();
  VolumeTreeAccessToken tree_token;
  const openvdb::FloatGrid &float_grid = grid.grid(tree_token);
  EXPECT_EQ(float_grid.background(), 42.0f);
}

TEST_F(SocketValueVariantTest, VariantListToVolumeGridList)
{
  std::shared_ptr<openvdb::FloatGrid> float_grid = std::make_shared<openvdb::FloatGrid>();
  float_grid->tree().root().setBackground(3.5f, true);
  std::shared_ptr<openvdb::Int32Grid> int_grid = std::make_shared<openvdb::Int32Grid>();
  int_grid->tree().root().setBackground(42, true);

  Vector<SocketValueVariant> items;
  items.append(SocketValueVariant::from(VolumeGrid<float>(std::move(float_grid))));
  items.append(SocketValueVariant::from(VolumeGrid<int>(std::move(int_grid))));
  SocketValueVariant s = SocketValueVariant::from(GList::from_container(std::move(items)));

  {
    SocketValueVariant copy_s = s;
    const ListPtr<GVolumeGrid> grids = copy_s.extract<ListPtr<GVolumeGrid>>();
    ASSERT_TRUE(bool(grids));
    ASSERT_EQ(grids->size(), 2);
    const VArray<GVolumeGrid> varray = grids->varray();
    EXPECT_EQ(varray[0]->grid_type(), VOLUME_GRID_FLOAT);
    EXPECT_EQ(varray[1]->grid_type(), VOLUME_GRID_INT);
  }

  {
    ListPtr<VolumeGrid<float>> grids = s.extract<ListPtr<VolumeGrid<float>>>();
    ASSERT_TRUE(bool(grids));
    ASSERT_EQ(grids->size(), 2);
    const VArray<VolumeGrid<float>> varray = grids->varray();
    VolumeTreeAccessToken token0;
    VolumeTreeAccessToken token1;
    EXPECT_EQ(varray[0].grid(token0).background(), 3.5f);
    EXPECT_EQ(varray[1].grid(token1).background(), 42.0f);
  }
}

#endif

TEST_F(SocketValueVariantTest, VariantListToIntList)
{
  Vector<SocketValueVariant> items;
  items.append(SocketValueVariant(2));
  items.append(SocketValueVariant(3.8f));
  items.append(SocketValueVariant::from(fn::Field<int>(5)));

  SocketValueVariant shared_s = SocketValueVariant::from(GList::from_container(std::move(items)));

  {
    SocketValueVariant copy_s = shared_s;
    const ListPtr<int> int_list = copy_s.extract<ListPtr<int>>();
    ASSERT_TRUE(bool(int_list));
    ASSERT_EQ(int_list->size(), 3);
    const VArray<int> values = int_list->varray();
    EXPECT_EQ(values[0], 2);
    EXPECT_EQ(values[1], 3);
    EXPECT_EQ(values[2], 5);
  }

  /* Verify the shared source list was left untouched. */
  {
    const GListPtr *orig_list = shared_s.get_if<GListPtr>();
    ASSERT_NE(orig_list, nullptr);
    ASSERT_TRUE(bool(*orig_list));
    EXPECT_TRUE((*orig_list)->cpp_type().is<SocketValueVariant>());
    ASSERT_EQ((*orig_list)->size(), 3);
    const Span<SocketValueVariant> orig_span =
        std::get<GSpan>((*orig_list)->values()).typed<SocketValueVariant>();
    EXPECT_EQ(*orig_span[0].get_if<int>(), 2);
    EXPECT_EQ(*orig_span[1].get_if<float>(), 3.8f);
    EXPECT_TRUE(orig_span[2].is_field());
  }

  /* Unpack the uniquely owned source list directly via move. */
  const ListPtr<int> int_list = shared_s.extract<ListPtr<int>>();
  ASSERT_TRUE(bool(int_list));
  ASSERT_EQ(int_list->size(), 3);
  const VArray<int> values = int_list->varray();
  EXPECT_EQ(values[0], 2);
  EXPECT_EQ(values[1], 3);
  EXPECT_EQ(values[2], 5);
}

TEST_F(SocketValueVariantTest, VariantListSingleDataToStringList)
{
  SocketValueVariant elem(std::string("hi"));
  GListPtr list = GList::from_single(GPointer(CPPType::get<SocketValueVariant>(), &elem), 3);
  SocketValueVariant s = SocketValueVariant::from(std::move(list));

  const ListPtr<std::string> str_list = s.extract<ListPtr<std::string>>();
  ASSERT_TRUE(bool(str_list));
  ASSERT_EQ(str_list->size(), 3);
  const VArray<std::string> values = str_list->varray();
  EXPECT_EQ(values[0], "hi");
  EXPECT_EQ(values[1], "hi");
  EXPECT_EQ(values[2], "hi");
}

TEST_F(SocketValueVariantTest, VariantListEmptyToGeometryList)
{
  GListPtr list(CPPType::get<SocketValueVariant>());
  SocketValueVariant s = SocketValueVariant::from(std::move(list));

  const ListPtr<GeometrySet> geo_list = s.extract<ListPtr<GeometrySet>>();
  ASSERT_TRUE(bool(geo_list));
  EXPECT_TRUE(geo_list->is_empty());
  EXPECT_EQ(geo_list->size(), 0);
}

TEST_F(SocketValueVariantTest, VariantListToBundleListPreservesOwnership)
{
  BundlePtr bundle = Bundle::create();
  bundle.ensure_mutable_inplace().add(*BundleKey::from_str("A"), 42);
  Vector<SocketValueVariant> items;
  items.append(SocketValueVariant::from(std::move(bundle)));

  SocketValueVariant s = SocketValueVariant::from(GList::from_container(std::move(items)));
  ListPtr<BundlePtr> bundle_list = s.extract<ListPtr<BundlePtr>>();
  ASSERT_TRUE(bool(bundle_list));
  ASSERT_EQ(bundle_list->size(), 1);
  EXPECT_TRUE(bundle_list.is_mutable());

  MutableSpan<BundlePtr> span = bundle_list.get_for_write().ensure_span_for_write();
  ASSERT_TRUE(bool(span[0]));
  EXPECT_TRUE(span[0]->is_mutable());
  EXPECT_EQ(span[0]->lookup(*BundleKey::from_str("A"))->as<int>(), 42);
}

}  // namespace blender::bke::tests
