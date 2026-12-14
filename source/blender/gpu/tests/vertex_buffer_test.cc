/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: Apache-2.0 */

#include "testing/testing.h"

#include "GPU_attribute_convert.hh"
#include "GPU_batch.hh"
#include "GPU_framebuffer.hh"
#include "GPU_shader.hh"
#include "GPU_state.hh"
#include "GPU_vertex_buffer.hh"
#include "GPU_vertex_format.hh"

#include "BLI_index_range.hh"
#include "BLI_math_vector_types.hh"

#include "gpu_testing.hh"
#include "gpu_validation.hh"

namespace blender::gpu::tests {

static constexpr int Size = 2;

template<VertAttrType attr_type, typename ColorType>
static void vertex_buffer_fetch_mode(ColorType color)
{
  eGPUTextureUsage usage = GPU_TEXTURE_USAGE_ATTACHMENT | GPU_TEXTURE_USAGE_HOST_READ;
  GPUOffScreen *offscreen = GPU_offscreen_create(
      Size, Size, false, TextureFormat::SFLOAT_32_32_32_32, usage, false, nullptr);
  BLI_assert(offscreen != nullptr);
  GPU_offscreen_bind(offscreen, false);
  gpu::Texture *color_texture = GPU_offscreen_color_texture(offscreen);
  GPU_texture_clear(color_texture, GPU_DATA_FLOAT, float4(1.0f, 2.0f, 3.0f, 0.0f));

  GPUVertFormat format = {0};
  GPU_vertformat_attr_add(&format, "pos", gpu::VertAttrType::SFLOAT_32_32);
  GPU_vertformat_attr_add(&format, "color", attr_type);

  struct Vert {
    float2 pos;
    ColorType color;
  };
  std::array<Vert, 3> data = {
      Vert{float2(-1.0, -1.0), color},
      Vert{float2(3.0, -1.0), color},
      Vert{float2(-1.0, 3.0), color},
  };

  VertBuf *vbo = GPU_vertbuf_create_with_format(format);
  GPU_vertbuf_data_alloc(*vbo, data.size());

  for (int i : IndexRange(data.size())) {
    GPU_vertbuf_vert_set(vbo, i, &data[i]);
  }

  Batch *batch = GPU_batch_create_ex(GPU_PRIM_TRIS, vbo, nullptr, GPU_BATCH_OWNS_VBO);
  GPU_batch_program_set_builtin(batch, GPU_SHADER_3D_FLAT_COLOR);
  GPU_batch_draw(batch);

  GPU_offscreen_unbind(offscreen, false);
  GPU_flush();

  /* Read back data and perform some basic tests. */
  Vector<float4> read_data(Size * Size);

  GPU_offscreen_read_color(offscreen, GPU_DATA_FLOAT, read_data.data());

  /* Do integer comparison to avoid floating point inaccuracies from each conversion steps. */
  if constexpr (std::is_same_v<ColorType, char4_norm> || std::is_same_v<ColorType, short2_norm> ||
                std::is_same_v<ColorType, short4_norm> ||
                std::is_same_v<ColorType, int1010102_norm>)
  {

    EXPECT_EQ(int4(ColorType(read_data[0])), int4(color));
  }
  else if constexpr (std::is_same_v<ColorType, uchar4_norm> ||
                     std::is_same_v<ColorType, ushort2_norm> ||
                     std::is_same_v<ColorType, ushort4_norm> ||
                     std::is_same_v<ColorType, uint1010102_norm>)
  {
    EXPECT_EQ(uint4(ColorType(read_data[0])), uint4(color));
  }
  else if constexpr (std::is_same_v<ColorType, float4>) {
    EXPECT_EQ(read_data[0], float4(color));
  }
  else {
    static_assert(false, "Missing implementation");
  }

  GPU_batch_discard(batch);
  GPU_offscreen_free(offscreen);
}

static void test_vertex_buffer_fetch_mode__GPU_COMP_I8__GPU_FETCH_INT_TO_FLOAT_UNIT()
{
  vertex_buffer_fetch_mode<VertAttrType::SNORM_8_8_8_8, char4_norm>(int4(100, -127, 127, 0));
}
GPU_TEST(vertex_buffer_fetch_mode__GPU_COMP_I8__GPU_FETCH_INT_TO_FLOAT_UNIT);

static void test_vertex_buffer_fetch_mode__GPU_COMP_U8__GPU_FETCH_INT_TO_FLOAT_UNIT()
{
  vertex_buffer_fetch_mode<VertAttrType::UNORM_8_8_8_8, uchar4_norm>(uint4(100, 0, 255, 127));
}
GPU_TEST(vertex_buffer_fetch_mode__GPU_COMP_U8__GPU_FETCH_INT_TO_FLOAT_UNIT);

static void test_vertex_buffer_fetch_mode__GPU_COMP_I16__GPU_FETCH_INT_TO_FLOAT_UNIT()
{
  vertex_buffer_fetch_mode<VertAttrType::SNORM_16_16_16_16, short4_norm>(
      int4(12034, -32767, 32767, 0));
}
GPU_TEST(vertex_buffer_fetch_mode__GPU_COMP_I16__GPU_FETCH_INT_TO_FLOAT_UNIT);

static void test_vertex_buffer_fetch_mode__GPU_COMP_U16__GPU_FETCH_INT_TO_FLOAT_UNIT()
{
  vertex_buffer_fetch_mode<VertAttrType::UNORM_16_16_16_16, ushort4_norm>(
      uint4(12034, 0, 65535, 32767));
}
GPU_TEST(vertex_buffer_fetch_mode__GPU_COMP_U16__GPU_FETCH_INT_TO_FLOAT_UNIT);

static void test_vertex_buffer_fetch_mode__GPU_COMP_I10__GPU_FETCH_INT_TO_FLOAT_UNIT()
{
  vertex_buffer_fetch_mode<VertAttrType::SNORM_10_10_10_2, int1010102_norm>(
      int4(321, -511, 511, 0));
}
GPU_TEST(vertex_buffer_fetch_mode__GPU_COMP_I10__GPU_FETCH_INT_TO_FLOAT_UNIT);

static void test_vertex_buffer_fetch_mode__GPU_COMP_F32__GPU_FETCH_FLOAT()
{
  vertex_buffer_fetch_mode<VertAttrType::SFLOAT_32_32_32_32, float4>(float4(4, 5, 6, 1));
}
GPU_TEST(vertex_buffer_fetch_mode__GPU_COMP_F32__GPU_FETCH_FLOAT);

static void test_vertex_buffer_copy_sub()
{
  GPUVertFormat format = {0};
  GPU_vertformat_attr_add(&format, "pos", gpu::VertAttrType::SFLOAT_32_32);
  GPU_vertformat_attr_add(&format, "color", gpu::VertAttrType::SFLOAT_32_32_32_32);

  struct Vert {
    float2 pos;
    float4 color;
  };

  /* Create source vertex buffer with known data. */
  VertBuf *src_vbo = GPU_vertbuf_create_with_format(format);
  GPU_vertbuf_data_alloc(*src_vbo, 4);

  Vert src_data[4] = {
      {float2(-1.0, -1.0), float4(0.0, 0.0, 0.0, 1.0)},
      {float2(1.0, -1.0), float4(1.0, 0.0, 0.0, 1.0)},
      {float2(1.0, 1.0), float4(1.0, 1.0, 0.0, 1.0)},
      {float2(-1.0, 1.0), float4(0.0, 1.0, 0.0, 1.0)},
  };
  for (int i : IndexRange(4)) {
    GPU_vertbuf_vert_set(src_vbo, i, &src_data[i]);
  }
  GPU_vertbuf_use(src_vbo);

  /* Create destination vertex buffer, pre-filled with sentinel data. */
  VertBuf *dst_vbo = GPU_vertbuf_create_with_format(format);
  GPU_vertbuf_data_alloc(*dst_vbo, 4);

  Vert dest_data[4] = {
      {float2(-2.0, -2.0), float4(0.0, 0.0, 0.0, 0.0)},
      {float2(-1.0, -2.0), float4(0.0, 0.0, 0.0, 0.0)},
      {float2(0.0, -2.0), float4(0.0, 0.0, 0.0, 0.0)},
      {float2(1.0, -2.0), float4(0.0, 0.0, 0.0, 0.0)},
  };
  for (int i : IndexRange(4)) {
    GPU_vertbuf_vert_set(dst_vbo, i, &dest_data[i]);
  }
  GPU_vertbuf_use(dst_vbo);

  /* Copy vertices [1, 3) from the source buffer to [0, 2) of the destination buffer. */
  dst_vbo->copy_sub(*src_vbo, 1, 0, 2);

  /* Read back and validate content. */
  Vert read_data[4];
  GPU_vertbuf_read(dst_vbo, read_data);
  for (int i : IndexRange(2)) {
    EXPECT_EQ(read_data[i].pos, src_data[i + 1].pos);
    EXPECT_EQ(read_data[i].color, src_data[i + 1].color);
  }
  for (int i : IndexRange(2, 2)) {
    EXPECT_EQ(read_data[i].pos, dest_data[i].pos);
    EXPECT_EQ(read_data[i].color, dest_data[i].color);
  }

  GPU_vertbuf_discard(dst_vbo);
  GPU_vertbuf_discard(src_vbo);
}

GPU_TEST(vertex_buffer_copy_sub);

static void test_vertex_buffer_copy_sub_multi()
{
  GPUVertFormat format = {0};
  GPU_vertformat_attr_add(&format, "pos", gpu::VertAttrType::SFLOAT_32_32);
  GPU_vertformat_attr_add(&format, "color", gpu::VertAttrType::SFLOAT_32_32_32_32);

  struct Vert {
    float2 pos;
    float4 color;
  };

  /* Create source vertex buffer with known data. */
  const int src_len = 5;
  VertBuf *src_vbo = GPU_vertbuf_create_with_format(format);
  GPU_vertbuf_data_alloc(*src_vbo, src_len);

  Vert src_data[src_len] = {
      {float2(-1.0, -1.0), float4(0.0, 0.0, 0.0, 1.0)},
      {float2(1.0, -1.0), float4(1.0, 0.0, 0.0, 1.0)},
      {float2(1.0, 1.0), float4(1.0, 1.0, 0.0, 1.0)},
      {float2(-1.0, 1.0), float4(0.0, 1.0, 0.0, 1.0)},
      {float2(-1.0, 0.0), float4(0.0, 0.0, 1.0, 1.0)},
  };
  for (const int i : IndexRange(src_len)) {
    GPU_vertbuf_vert_set(src_vbo, i, &src_data[i]);
  }
  GPU_vertbuf_use(src_vbo);

  /* Create destination vertex buffer, pre-filled with sentinel data. */
  const int dst_len = 6;
  VertBuf *dst_vbo = GPU_vertbuf_create_with_format(format);
  GPU_vertbuf_data_alloc(*dst_vbo, dst_len);

  Vert dest_data[dst_len];
  for (const int i : IndexRange(dst_len)) {
    dest_data[i] = Vert{float2(float(i) - 3.0, -2.0), float4(0.0, 0.0, 0.0, 0.0)};
    GPU_vertbuf_vert_set(dst_vbo, i, &dest_data[i]);
  }
  GPU_vertbuf_use(dst_vbo);

  /* Copy source vertices [1, 3) to [0, 2) and [3, 5) to [4, 6) of the destination buffer in one
   * call. Vertices [2, 4) of the destination must keep their sentinel data. */
  const gpu::VertBufCopyRange ranges[2] = {{1, 0, 2}, {3, 4, 2}};
  dst_vbo->copy_sub(*src_vbo, Span(ranges, 2));

  /* Read back and validate content. */
  Vert read_data[dst_len];
  GPU_vertbuf_read(dst_vbo, read_data);
  for (const int i : IndexRange(2)) {
    EXPECT_EQ(read_data[i].pos, src_data[i + 1].pos);
    EXPECT_EQ(read_data[i].color, src_data[i + 1].color);
  }
  for (const int i : IndexRange::from_begin_end(2, 4)) {
    EXPECT_EQ(read_data[i].pos, dest_data[i].pos);
    EXPECT_EQ(read_data[i].color, dest_data[i].color);
  }
  for (const int i : IndexRange::from_begin_end(4, 6)) {
    EXPECT_EQ(read_data[i].pos, src_data[i - 1].pos);
    EXPECT_EQ(read_data[i].color, src_data[i - 1].color);
  }

  GPU_vertbuf_discard(dst_vbo);
  GPU_vertbuf_discard(src_vbo);
}

GPU_TEST(vertex_buffer_copy_sub_multi);

static void test_vertex_buffer_copy_range_validation()
{
  GPUVertFormat format = {0};
  GPU_vertformat_attr_add(&format, "pos", gpu::VertAttrType::SFLOAT_32_32);

  VertBuf *vbo_a = GPU_vertbuf_create_with_format(format);
  VertBuf *vbo_b = GPU_vertbuf_create_with_format(format);

  /* Disjoint destination ranges always define the copy. */
  gpu::VertBufCopyRange disjoint[2] = {{0, 0, 2}, {2, 4, 2}};
  EXPECT_TRUE(gpu_vertbuf_validate_non_overlapping_copy_ranges(*vbo_a, *vbo_b, Span(disjoint, 2)));

  /* Overlapping source ranges are harmless between two buffers: reading the same bytes twice
   * is well defined ... */
  gpu::VertBufCopyRange source_overlap[2] = {{0, 0, 2}, {1, 2, 2}};
  EXPECT_TRUE(
      gpu_vertbuf_validate_non_overlapping_copy_ranges(*vbo_a, *vbo_b, Span(source_overlap, 2)));
  /* ... but within a single buffer the source regions are read while the destination is
   * written, so they matter there. */
  EXPECT_FALSE(
      gpu_vertbuf_validate_non_overlapping_copy_ranges(*vbo_a, *vbo_a, Span(source_overlap, 2)));

  /* Overlapping destination ranges race on every buffer pair. */
  gpu::VertBufCopyRange dest_overlap[2] = {{0, 0, 2}, {4, 1, 2}};
  EXPECT_FALSE(
      gpu_vertbuf_validate_non_overlapping_copy_ranges(*vbo_a, *vbo_b, Span(dest_overlap, 2)));

  /* A single self-copy range writing bytes it reads is undefined as well. */
  gpu::VertBufCopyRange self_overlap[1] = {{0, 1, 4}};
  EXPECT_FALSE(
      gpu_vertbuf_validate_non_overlapping_copy_ranges(*vbo_a, *vbo_a, Span(self_overlap, 1)));

  /* A later range reading what an earlier range writes is undefined. */
  gpu::VertBufCopyRange later_reads_earlier[2] = {{0, 4, 2}, {4, 8, 2}};
  EXPECT_FALSE(gpu_vertbuf_validate_non_overlapping_copy_ranges(
      *vbo_a, *vbo_a, Span(later_reads_earlier, 2)));

  /* A self-copy that shifts data while keeping the source and destination unions apart is
   * defined. */
  gpu::VertBufCopyRange disjoint_inplace[2] = {{0, 4, 2}, {2, 8, 2}};
  EXPECT_TRUE(
      gpu_vertbuf_validate_non_overlapping_copy_ranges(*vbo_a, *vbo_a, Span(disjoint_inplace, 2)));

  GPU_vertbuf_discard(vbo_b);
  GPU_vertbuf_discard(vbo_a);
}

GPU_TEST(vertex_buffer_copy_range_validation);

static void test_vertex_buffer_update_sub_multi()
{
  GPUVertFormat format = {0};
  GPU_vertformat_attr_add(&format, "pos", gpu::VertAttrType::SFLOAT_32_32_32_32);

  /* Create destination vertex buffer, pre-filled with sentinel vertices. */
  const int dst_len = 6;
  VertBuf *dst_vbo = GPU_vertbuf_create_with_format(format);
  GPU_vertbuf_data_alloc(*dst_vbo, dst_len);
  const uint stride = dst_vbo->format.stride;

  float4 sentinel[dst_len];
  for (const int i : IndexRange(dst_len)) {
    sentinel[i] = float4(float(i) - 3.0, -2.0, 0.0, 0.0);
    GPU_vertbuf_vert_set(dst_vbo, i, &sentinel[i]);
  }
  GPU_vertbuf_use(dst_vbo);

  /* Host data block read through the update ranges. The source ranges overlap (the second range
   * starts one vertex into the first range's source), the destination ranges do not. */
  const float4 host_data[3] = {
      float4(10.0, 11.0, 12.0, 13.0),
      float4(20.0, 21.0, 22.0, 23.0),
      float4(30.0, 31.0, 32.0, 33.0),
  };

  /* Write dst vertices [1, 3) from host_data[0..2) and [3, 5) from host_data[1..3) in one call.
   * Vertices [0, 1) and [5, 6) must keep their sentinel data. */
  const gpu::VertBufUpdateRange ranges[2] = {
      {.source_start = 0, .dest_start = 1 * stride, .size = 2 * stride},
      {.source_start = stride, .dest_start = 3 * stride, .size = 2 * stride},
  };
  dst_vbo->update_sub(Span<gpu::VertBufUpdateRange>(ranges, 2), host_data);

  /* Read back and validate content. */
  float4 read_data[dst_len];
  GPU_vertbuf_read(dst_vbo, read_data);
  EXPECT_EQ(read_data[1], host_data[0]);
  EXPECT_EQ(read_data[2], host_data[1]);
  EXPECT_EQ(read_data[3], host_data[1]);
  EXPECT_EQ(read_data[4], host_data[2]);
  EXPECT_EQ(read_data[0], sentinel[0]);
  EXPECT_EQ(read_data[5], sentinel[5]);

  GPU_vertbuf_discard(dst_vbo);
}

GPU_TEST(vertex_buffer_update_sub_multi);

static void test_vertex_buffer_update_range_validation()
{
  /* Disjoint destination ranges always define the update. */
  const gpu::VertBufUpdateRange disjoint[2] = {
      {.source_start = 0, .dest_start = 0, .size = 4},
      {.source_start = 4, .dest_start = 8, .size = 4},
  };
  EXPECT_TRUE(gpu_vertbuf_validate_non_overlapping_update_ranges(Span(disjoint, 2)));

  /* Overlapping destination ranges race. */
  const gpu::VertBufUpdateRange dest_overlap[2] = {
      {.source_start = 0, .dest_start = 0, .size = 4},
      {.source_start = 0, .dest_start = 2, .size = 4},
  };
  EXPECT_FALSE(gpu_vertbuf_validate_non_overlapping_update_ranges(Span(dest_overlap, 2)));

  /* Overlapping source ranges are well defined: host reads of the same bytes twice. */
  const gpu::VertBufUpdateRange source_overlap[2] = {
      {.source_start = 0, .dest_start = 0, .size = 4},
      {.source_start = 2, .dest_start = 8, .size = 4},
  };
  EXPECT_TRUE(gpu_vertbuf_validate_non_overlapping_update_ranges(Span(source_overlap, 2)));
}

GPU_TEST(vertex_buffer_update_range_validation);

}  // namespace blender::gpu::tests
