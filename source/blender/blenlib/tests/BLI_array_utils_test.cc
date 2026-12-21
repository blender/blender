/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: Apache-2.0 */

#include <limits>

#include "testing/testing.h"

#include "BLI_array_utils.hh"
#include "BLI_group_values.hh"
#include "BLI_map.hh"
#include "BLI_math_vector_types.hh"
#include "BLI_vector_set.hh"
#include "BLI_virtual_array.hh"

namespace blender {

static void find_all_ranges_test(const Span<bool> data, const Span<IndexRange> data_cmp)
{
  Vector<IndexRange> ranges = array_utils::find_all_ranges(data, true);
  EXPECT_EQ(ranges.size(), data_cmp.size());
  EXPECT_EQ_ARRAY(data_cmp.data(), ranges.as_span().data(), data_cmp.size());
}

TEST(array_utils, FindAllRanges1)
{
  const std::array data = {false};
  Vector<IndexRange> ranges = array_utils::find_all_ranges(Span(data.data(), data.size()), true);
  EXPECT_EQ(ranges.size(), 0);
}

TEST(array_utils, FindAllRanges2)
{
  const std::array data = {true, true, true};
  const std::array data_cmp = {IndexRange(0, 3)};
  find_all_ranges_test(data, data_cmp);
}

TEST(array_utils, FindAllRanges3)
{
  const std::array data = {true, false};
  const std::array data_cmp = {IndexRange(0, 1)};
  find_all_ranges_test(data, data_cmp);
}

TEST(array_utils, FindAllRanges4)
{
  const std::array data = {false, true};
  const std::array data_cmp = {IndexRange(1, 1)};
  find_all_ranges_test(data, data_cmp);
}

TEST(array_utils, FindAllRanges5)
{
  const std::array data = {true, false, false, true, true, false, true};
  const std::array data_cmp = {IndexRange(0, 1), IndexRange(3, 2), IndexRange(6, 1)};
  find_all_ranges_test(data, data_cmp);
}

static void find_max_element_test(const VArray<int> &values,
                                  const std::optional<int64_t> expect_index)
{
  const std::optional<int64_t> result_index = array_utils::max_element_index(values);
  EXPECT_TRUE(result_index.has_value() == expect_index.has_value());
  if (result_index.has_value() && expect_index.has_value()) {
    EXPECT_EQ(result_index.value(), expect_index.value());
  }
}

TEST(array_utils, FindMaxElement1)
{
  find_max_element_test(VArray<int>::from_span({}), std::nullopt);
}

TEST(array_utils, FindMaxElement2)
{
  const std::array data{1};
  find_max_element_test(VArray<int>::from_span(data), 0);
}

TEST(array_utils, FindMaxElement3)
{
  const std::array data{1, 2, 2, 1};
  find_max_element_test(VArray<int>::from_span(data), 1);
}

TEST(array_utils, FindMaxElement4)
{
  /* Inverted parabola with roots 0 and 9 and a peak at (x = 4.5, y = 20.25). */
  find_max_element_test(VArray<int>::from_func(10, [](const int x) { return -x * x + 9 * x; }), 4);
}

static void group_ids_to_indices_test(const Span<int> ids, const IndexMask &mask)
{
  /* Compare with the simpler #VectorSet implementation. */
  VectorSet<int> expected_ids;
  Vector<int> expected_first_indices;
  Vector<int> expected_group_indices;
  mask.foreach_index([&](const int i) {
    if (expected_ids.add(ids[i])) {
      expected_first_indices.append(i);
    }
    expected_group_indices.append(expected_ids.index_of(ids[i]));
  });

  Array<int> group_indices(mask.size());
  Vector<int> first_indices;
  const int groups_num = array_utils::group_ids_to_indices(
      ids, mask, group_indices, &first_indices);
  EXPECT_EQ(groups_num, expected_ids.size());
  EXPECT_EQ(first_indices.as_span(), expected_first_indices.as_span());
  Array<int> group_indices_only(mask.size());
  EXPECT_EQ(array_utils::group_ids_to_indices(ids, mask, group_indices_only), groups_num);
  EXPECT_EQ(group_indices_only.as_span(), expected_group_indices.as_span());
  EXPECT_EQ(group_indices.as_span(), expected_group_indices.as_span());
}

TEST(array_utils, GroupIdsToIndicesEmpty)
{
  group_ids_to_indices_test({}, IndexMask());
}

TEST(array_utils, GroupIdsToIndicesDense)
{
  const std::array ids{5, 3, 5, -2, 3, 3, 0, -2};
  group_ids_to_indices_test(ids, IndexMask(ids.size()));
}

TEST(array_utils, GroupIdsToIndicesSparse)
{
  const std::array ids{1000000, 3, 1000000, -2000000, 3, 7};
  group_ids_to_indices_test(ids, IndexMask(ids.size()));
}

TEST(array_utils, GroupIdsToIndicesMask)
{
  const std::array ids{4, 1, 4, 2, 1, 2, 4, 3};
  IndexMaskMemory memory;
  group_ids_to_indices_test(ids, IndexMask::from_indices<int>({1, 2, 5, 6, 7}, memory));
}

TEST(array_utils, GroupIdsToIndicesLarge)
{
  Array<int> dense_ids(100000);
  Array<int> sparse_ids(100000);
  for (const int i : dense_ids.index_range()) {
    dense_ids[i] = (i * 7919) % 20011;
    sparse_ids[i] = ((i * 7919) % 1009) * 1000003;
  }
  IndexMaskMemory memory;
  const IndexMask mask = IndexMask::from_predicate(
      dense_ids.index_range(), memory, [](const int i) { return i % 3 != 0; });
  group_ids_to_indices_test(dense_ids, IndexMask(dense_ids.size()));
  group_ids_to_indices_test(dense_ids, mask);
  group_ids_to_indices_test(sparse_ids, IndexMask(sparse_ids.size()));
  group_ids_to_indices_test(sparse_ids, mask);
}

template<typename T>
static void group_values_to_indices_test(const Span<T> values, const IndexMask &mask)
{
  /* Compare with the simpler #VectorSet implementation. */
  VectorSet<T> expected_values;
  Vector<int> expected_first_indices;
  Vector<int> expected_group_indices;
  mask.foreach_index([&](const int i) {
    if (expected_values.add(values[i])) {
      expected_first_indices.append(i);
    }
    expected_group_indices.append(expected_values.index_of(values[i]));
  });

  Array<int> group_indices(mask.size());
  Vector<int> first_indices;
  const int groups_num = array_utils::group_values_to_indices(
      values, mask, group_indices, &first_indices);
  EXPECT_EQ(groups_num, expected_values.size());
  EXPECT_EQ(first_indices.as_span(), expected_first_indices.as_span());
  EXPECT_EQ(group_indices.as_span(), expected_group_indices.as_span());
  Array<int> group_indices_only(mask.size());
  EXPECT_EQ(array_utils::group_values_to_indices(values, mask, group_indices_only), groups_num);
  EXPECT_EQ(group_indices_only.as_span(), expected_group_indices.as_span());
}

TEST(array_utils, GroupValuesToIndicesSmall)
{
  const std::array values{float2(1, 2), float2(0, 0), float2(1, 2), float2(-0.0f, 0), float2(3)};
  group_values_to_indices_test<float2>(values, IndexMask(values.size()));
}

TEST(array_utils, GroupValuesToIndicesLarge)
{
  /* Just large enough for the masked cases to also use the parallel code path. */
  const IndexRange range(100000);
  IndexMaskMemory memory;
  const IndexMask mask = IndexMask::from_predicate(
      range, memory, [](const int i) { return i % 3 != 0; });

  Array<float3> values(range.size());
  Array<int2> unique_values(range.size());
  for (const int i : range) {
    const int value = (i * 7919) % 30011;
    values[i] = float3(float(value % 7), float(value / 7), value % 2 ? 0.0f : -0.0f);
    unique_values[i] = int2(value, i);
  }
  group_values_to_indices_test<float3>(values, range);
  group_values_to_indices_test<float3>(values, mask);

  /* There is a special case for when there are no duplicates. */
  group_values_to_indices_test<int2>(unique_values, range);
  group_values_to_indices_test<int2>(unique_values, range.drop_front(1000));
  group_values_to_indices_test<int2>(unique_values, mask);
}

static void map_ids_to_indices_test(const Span<int> src_ids, const Span<int> dst_ids)
{
  /* Compare with a simple #Map implementation. */
  Map<int, int> expected_map;
  for (const int i : src_ids.index_range()) {
    expected_map.add(src_ids[i], i);
  }
  Array<int> expected(dst_ids.size());
  for (const int i : dst_ids.index_range()) {
    expected[i] = expected_map.lookup_default(dst_ids[i], -1);
  }

  Array<int> result(dst_ids.size(), -999);
  array_utils::map_ids_to_indices(src_ids, dst_ids, result);
  EXPECT_EQ(result.as_span(), expected.as_span());
}

TEST(array_utils, MapIdsToIndicesEmpty)
{
  map_ids_to_indices_test({}, {});
  const std::array ids{0, 1, 2};
  map_ids_to_indices_test({}, ids);
  map_ids_to_indices_test(ids, {});
}

TEST(array_utils, MapIdsToIndicesDense)
{
  const std::array src_dup{0, 0, 1};
  const std::array dst_dup{0, 1, 2, -1};
  map_ids_to_indices_test(src_dup, dst_dup);

  const std::array src{5, 3, 5, -2, -1, 3, 0, -2};
  const std::array dst{-10, -2, -1, 0, 1, 2, 3, 4, 5, 10};
  map_ids_to_indices_test(src, dst);
}

TEST(array_utils, MapIdsToIndicesSparse)
{
  const int min_i = std::numeric_limits<int>::min();
  const int max_i = std::numeric_limits<int>::max();
  const std::array src{1000000, -1, 1000000, -2, min_i, max_i, -2, 7};
  const std::array dst{min_i, -2, -1, 0, 7, 42, 1000000, max_i};
  map_ids_to_indices_test(src, dst);
}

TEST(array_utils, MapIdsToIndicesExtremeDense)
{
  const int min_i = std::numeric_limits<int>::min();
  const int max_i = std::numeric_limits<int>::max();
  const std::array src_min{min_i + 2, min_i, min_i + 2, min_i + 1};
  const std::array dst_min{min_i, min_i + 1, min_i + 2, min_i + 3, max_i};
  map_ids_to_indices_test(src_min, dst_min);

  const std::array src_max{max_i, max_i - 2, max_i, max_i - 1};
  const std::array dst_max{min_i, max_i - 3, max_i - 2, max_i - 1, max_i};
  map_ids_to_indices_test(src_max, dst_max);
}

TEST(array_utils, MapIdsToIndicesLarge)
{
  /* Large enough to exercise the 4096 parallel grain size while staying fast in debug builds. */
  Array<int> dense_src(12000);
  Array<int> dense_dst(12000);
  Array<int> sparse_src(12000);
  Array<int> sparse_dst(12000);
  for (const int i : dense_src.index_range()) {
    dense_src[i] = (i * 7919) % 4001;
    dense_dst[i] = (i * 10007) % 5000 - 500;
    sparse_src[i] = ((i * 7919) % 4001) * 30011;
    sparse_dst[i] = ((i * 10007) % 5000) * 30011;
  }
  map_ids_to_indices_test(dense_src, dense_dst);
  map_ids_to_indices_test(sparse_src, sparse_dst);
}

}  // namespace blender
