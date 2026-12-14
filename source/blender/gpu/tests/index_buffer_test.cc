/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: Apache-2.0 */

#include "testing/testing.h"

#include "GPU_index_buffer.hh"

#include "gpu_testing.hh"
#include "gpu_validation.hh"

namespace blender::gpu::tests {

static void test_index_buffer_copy_sub()
{
  const uint src_len = 8;
  const uint dst_len = 6;

  /* Create source index buffer with known data. */
  const uint32_t src_data[src_len] = {0, 1, 2, 3, 4, 5, 6, 7};
  IndexBufPtr src_ibo = IndexBufPtr(
      GPU_indexbuf_build_from_memory(GPU_PRIM_POINTS, src_data, src_len, 0, src_len - 1, false));
  GPU_indexbuf_use(src_ibo.get());

  /* Create destination index buffer. */
  const uint32_t dst_data[dst_len] = {100, 101, 102, 103, 104, 105};
  IndexBufPtr dst_ibo = IndexBufPtr(
      GPU_indexbuf_build_from_memory(GPU_PRIM_POINTS, dst_data, dst_len, 100, 105, false));
  GPU_indexbuf_use(dst_ibo.get());

  /* Copy indices [2, 6) from the source buffer to [1, 5) of the destination buffer. */
  dst_ibo->copy_sub(*src_ibo, 2, 1, 4);

  /* Read back and validate. */
  uint32_t read_data[dst_len];
  GPU_indexbuf_read(dst_ibo.get(), read_data);
  ASSERT_FALSE(dst_ibo->is_32bit());
  MutableSpan<uint16_t> read_16 = MutableSpan<uint32_t>(read_data, dst_len).cast<uint16_t>();
  EXPECT_EQ(read_16[0], dst_data[0]);
  for (int i : IndexRange(4)) {
    EXPECT_EQ(read_16[i + 1], src_data[i + 2]);
  }
  EXPECT_EQ(read_16[5], dst_data[5]);
}

GPU_TEST(index_buffer_copy_sub)

static void test_index_buffer_copy_sub_multi()
{
  const uint src_len = 8;
  const uint dst_len = 8;

  /* Create source index buffer with known data. */
  const uint32_t src_data[src_len] = {0, 1, 2, 3, 4, 5, 6, 7};
  IndexBufPtr src_ibo = IndexBufPtr(
      GPU_indexbuf_build_from_memory(GPU_PRIM_POINTS, src_data, src_len, 0, src_len - 1, false));
  GPU_indexbuf_use(src_ibo.get());

  /* Create destination index buffer, pre-filled with sentinel data. */
  const uint32_t dst_data[dst_len] = {100, 101, 102, 103, 104, 105, 106, 107};
  IndexBufPtr dst_ibo = IndexBufPtr(
      GPU_indexbuf_build_from_memory(GPU_PRIM_POINTS, dst_data, dst_len, 100, 107, false));
  GPU_indexbuf_use(dst_ibo.get());

  /* Copy source indices [2, 4) to [0, 2) and [6, 8) to [4, 6) of the destination buffer in one
   * call. Indices [2, 4) and [6, 8) of the destination must keep their sentinel data. */
  const gpu::IndexBufCopyRange ranges[2] = {{2, 0, 2}, {6, 4, 2}};
  dst_ibo->copy_sub(*src_ibo, Span<gpu::IndexBufCopyRange>(ranges, 2));

  /* Read back and validate. */
  uint32_t read_data[dst_len];
  GPU_indexbuf_read(dst_ibo.get(), read_data);
  ASSERT_FALSE(dst_ibo->is_32bit());
  MutableSpan<uint16_t> read_16 = MutableSpan<uint32_t>(read_data, dst_len).cast<uint16_t>();
  for (const int i : IndexRange(2)) {
    EXPECT_EQ(read_16[i], src_data[i + 2]);
  }
  for (const int i : IndexRange::from_begin_end(2, 4)) {
    EXPECT_EQ(read_16[i], dst_data[i]);
  }
  for (const int i : IndexRange::from_begin_end(4, 6)) {
    EXPECT_EQ(read_16[i], src_data[i + 2]);
  }
  for (const int i : IndexRange::from_begin_end(6, 8)) {
    EXPECT_EQ(read_16[i], dst_data[i]);
  }
}

GPU_TEST(index_buffer_copy_sub_multi);

static void test_index_buffer_copy_range_validation()
{
  const uint32_t data[2] = {0, 1};
  IndexBufPtr ibo_a = IndexBufPtr(
      GPU_indexbuf_build_from_memory(GPU_PRIM_POINTS, data, 2, 0, 1, false));
  IndexBufPtr ibo_b = IndexBufPtr(
      GPU_indexbuf_build_from_memory(GPU_PRIM_POINTS, data, 2, 0, 1, false));

  /* Disjoint destination ranges always define the copy. */
  gpu::IndexBufCopyRange disjoint[2] = {{0, 0, 2}, {2, 4, 2}};
  EXPECT_TRUE(
      gpu_indexbuf_validate_non_overlapping_copy_ranges(*ibo_a, *ibo_b, Span(disjoint, 2)));

  /* Overlapping source ranges are harmless between two buffers: reading the same indices twice
   * is well defined ... */
  gpu::IndexBufCopyRange source_overlap[2] = {{0, 0, 2}, {1, 2, 2}};
  EXPECT_TRUE(
      gpu_indexbuf_validate_non_overlapping_copy_ranges(*ibo_a, *ibo_b, Span(source_overlap, 2)));
  /* ... but within a single buffer the source regions are read while the destination is
   * written, so they matter there. */
  EXPECT_FALSE(
      gpu_indexbuf_validate_non_overlapping_copy_ranges(*ibo_a, *ibo_a, Span(source_overlap, 2)));

  /* Overlapping destination ranges race on every buffer pair. */
  gpu::IndexBufCopyRange dest_overlap[2] = {{0, 0, 2}, {4, 1, 2}};
  EXPECT_FALSE(
      gpu_indexbuf_validate_non_overlapping_copy_ranges(*ibo_a, *ibo_b, Span(dest_overlap, 2)));

  /* A single self-copy range writing indices it reads is undefined as well. */
  gpu::IndexBufCopyRange self_overlap[1] = {{0, 1, 4}};
  EXPECT_FALSE(
      gpu_indexbuf_validate_non_overlapping_copy_ranges(*ibo_a, *ibo_a, Span(self_overlap, 1)));

  /* A later range reading what an earlier range writes is undefined. */
  gpu::IndexBufCopyRange later_reads_earlier[2] = {{0, 4, 2}, {4, 8, 2}};
  EXPECT_FALSE(gpu_indexbuf_validate_non_overlapping_copy_ranges(
      *ibo_a, *ibo_a, Span(later_reads_earlier, 2)));

  /* A self-copy that shifts data while keeping the source and destination unions apart is
   * defined. */
  gpu::IndexBufCopyRange disjoint_inplace[2] = {{0, 4, 2}, {2, 8, 2}};
  EXPECT_TRUE(gpu_indexbuf_validate_non_overlapping_copy_ranges(
      *ibo_a, *ibo_a, Span(disjoint_inplace, 2)));
}

GPU_TEST(index_buffer_copy_range_validation);

static void test_index_buffer_update_sub_multi()
{
  const uint dst_len = 8;

  /* Create destination index buffer, pre-filled with sentinel data. */
  const uint32_t dst_data[dst_len] = {100, 101, 102, 103, 104, 105, 106, 107};
  IndexBufPtr dst_ibo = IndexBufPtr(
      GPU_indexbuf_build_from_memory(GPU_PRIM_POINTS, dst_data, dst_len, 100, 107, false));
  GPU_indexbuf_use(dst_ibo.get());
  const uint stride = to_bytesize(dst_ibo->index_type());

  /* Host data block read through the update ranges. The source ranges overlap (the second range
   * starts one index into the first range's source), the destination ranges do not. */
  const uint16_t host_data[4] = {200, 201, 202, 203};

  /* Write dst indices [2, 4) from host_data[0..2) and [6, 8) from host_data[1..3) in one call.
   * Indices [0, 2) and [4, 6) must keep their sentinel data. */
  const gpu::IndexBufUpdateRange ranges[2] = {
      {.source_start = 0, .dest_start = 2 * stride, .size = 2 * stride},
      {.source_start = stride, .dest_start = 6 * stride, .size = 2 * stride},
  };
  dst_ibo->update_sub(Span<gpu::IndexBufUpdateRange>(ranges, 2), host_data);

  /* Read back and validate. */
  uint32_t read_data[dst_len];
  GPU_indexbuf_read(dst_ibo.get(), read_data);
  ASSERT_FALSE(dst_ibo->is_32bit());
  MutableSpan<uint16_t> read_16 = MutableSpan<uint32_t>(read_data, dst_len).cast<uint16_t>();
  for (const int i : IndexRange(2)) {
    EXPECT_EQ(read_16[i + 2], host_data[i]);
  }
  for (const int i : IndexRange(2)) {
    EXPECT_EQ(read_16[i + 6], host_data[i + 1]);
  }
  for (const int i : IndexRange::from_begin_end(0, 2)) {
    EXPECT_EQ(read_16[i], dst_data[i]);
  }
  for (const int i : IndexRange::from_begin_end(4, 6)) {
    EXPECT_EQ(read_16[i], dst_data[i]);
  }
}

GPU_TEST(index_buffer_update_sub_multi);

static void test_index_buffer_update_range_validation()
{
  /* Disjoint destination ranges always define the update. */
  const gpu::IndexBufUpdateRange disjoint[2] = {
      {.source_start = 0, .dest_start = 0, .size = 4},
      {.source_start = 4, .dest_start = 8, .size = 4},
  };
  EXPECT_TRUE(gpu_indexbuf_validate_non_overlapping_update_ranges(Span(disjoint, 2)));

  /* Overlapping destination ranges race. */
  const gpu::IndexBufUpdateRange dest_overlap[2] = {
      {.source_start = 0, .dest_start = 0, .size = 4},
      {.source_start = 0, .dest_start = 2, .size = 4},
  };
  EXPECT_FALSE(gpu_indexbuf_validate_non_overlapping_update_ranges(Span(dest_overlap, 2)));

  /* Overlapping source ranges are well defined: host reads of the same bytes twice. */
  const gpu::IndexBufUpdateRange source_overlap[2] = {
      {.source_start = 0, .dest_start = 0, .size = 4},
      {.source_start = 2, .dest_start = 8, .size = 4},
  };
  EXPECT_TRUE(gpu_indexbuf_validate_non_overlapping_update_ranges(Span(source_overlap, 2)));
}

GPU_TEST(index_buffer_update_range_validation);

static void test_index_buffer_update_sub_after_copy_sub()
{
  /* Source with known indices; force it to stay 32-bit so both index types match. */
  const uint src_len = 8;
  const uint32_t src_data[src_len] = {0, 1, 2, 3, 4, 5, 6, 7};
  IndexBufPtr src_ibo = IndexBufPtr(
      GPU_indexbuf_build_from_memory(GPU_PRIM_POINTS, src_data, src_len, 0, 0x10000, false));
  GPU_indexbuf_use(src_ibo.get());

  /* Destination built on device: its host data is null, so update_sub cannot take the host-copy
   * path, and any GPU work recorded against it (here: copy_sub) must order later partial updates.
   * This is the path that raced with the render graph on mapped-memory hardware.
   * NOTE: bound last, so it is the active element array buffer for the GL backend. */
  const uint dst_len = 8;
  IndexBufPtr dst_ibo = IndexBufPtr(GPU_indexbuf_build_on_device(dst_len));
  GPU_indexbuf_use(dst_ibo.get());
  ASSERT_TRUE(dst_ibo->is_32bit());

  /* Copy source indices [2, 6) to destination indices [0, 4). */
  dst_ibo->copy_sub(*src_ibo, 2, 0, 4);

  /* Overwrite destination indices [1, 3) with new values; must be ordered after the copy. */
  const uint32_t new_values[2] = {42, 43};
  const size_t stride = to_bytesize(dst_ibo->index_type());
  dst_ibo->update_sub(1 * stride, 2 * stride, new_values);

  /* Read back and validate. */
  uint32_t read_data[dst_len];
  GPU_indexbuf_read(dst_ibo.get(), read_data);
  EXPECT_EQ(read_data[0], src_data[2]);
  EXPECT_EQ(read_data[1], new_values[0]);
  EXPECT_EQ(read_data[2], new_values[1]);
  EXPECT_EQ(read_data[3], src_data[5]);
}

GPU_TEST(index_buffer_update_sub_after_copy_sub);

}  // namespace blender::gpu::tests
