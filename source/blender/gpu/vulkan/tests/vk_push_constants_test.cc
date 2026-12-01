/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "testing/testing.h"

#include "vk_push_constants.hh"

namespace blender::gpu {

static void add_push_constant(shader::ShaderCreateInfo &info,
                              const char *name,
                              shader::Type type,
                              int array_size)
{
  shader::ShaderCreateInfo::PushConst pc;
  pc.type_is_ptr = false;
  pc.type = type;
  pc.name = name;
  pc.array_size = array_size;
  info.push_constants_.append(pc);
}

using StorageType = VKPushConstants::StorageType;
using Layout = VKPushConstants::Layout;

TEST(gpu_push_constants_layout, all_push_constants)
{
  shader::ShaderCreateInfo info("vk_push_constants_test");
  add_push_constant(info, "float_in", shader::Type::float_t, 0);
  add_push_constant(info, "vec2_in", shader::Type::float2_t, 0);
  add_push_constant(info, "vec3_in", shader::Type::float3_t, 0);
  add_push_constant(info, "vec4_in", shader::Type::float4_t, 0);
  add_push_constant(info, "filler", shader::Type::float_t, 20);

  Layout layout;
  layout.init(info, 4096);

  const auto entries = layout.push_constants_get();
  ASSERT_EQ(entries.size(), 5);
  const uint32_t expected_offsets[5] = {0, 8, 16, 32, 48};
  for (const int i : IndexRange(5)) {
    EXPECT_EQ(entries[i].storage_type, StorageType::PUSH_CONSTANTS);
    EXPECT_EQ(entries[i].location, 1024 + i);
    EXPECT_EQ(entries[i].offset, expected_offsets[i]);
    EXPECT_EQ(entries[i].inner_row_padding, 0u);
  }
  EXPECT_EQ(entries[0].name, StringRefNull("float_in"));
  EXPECT_EQ(entries[4].name, StringRefNull("filler"));
  EXPECT_TRUE(layout.has_regular_push_constants());
  EXPECT_FALSE(layout.has_buffer());
  EXPECT_EQ(layout.size_in_bytes_push_constants(), 128);
  EXPECT_EQ(layout.size_in_bytes_buffer(), 0u);
}

TEST(gpu_push_constants_layout, split_at_128)
{
  /* Same shape as the static info `gpu_push_constants_256bytes_test`. */
  shader::ShaderCreateInfo info("vk_push_constants_test");
  add_push_constant(info, "float_in", shader::Type::float_t, 0);
  add_push_constant(info, "vec2_in", shader::Type::float2_t, 0);
  add_push_constant(info, "vec3_in", shader::Type::float3_t, 0);
  add_push_constant(info, "vec4_in", shader::Type::float4_t, 0);
  add_push_constant(info, "filler", shader::Type::float_t, 20);
  add_push_constant(info, "filler2", shader::Type::float_t, 32);

  Layout layout;
  layout.init(info, 128);

  const auto entries = layout.push_constants_get();
  ASSERT_EQ(entries.size(), 6);
  const uint32_t expected_offsets[5] = {0, 8, 16, 32, 48};
  for (const int i : IndexRange(5)) {
    EXPECT_EQ(entries[i].storage_type, StorageType::PUSH_CONSTANTS);
    EXPECT_EQ(entries[i].location, 1024 + i);
    EXPECT_EQ(entries[i].offset, expected_offsets[i]);
  }
  EXPECT_EQ(entries[5].storage_type, StorageType::BUFFER);
  EXPECT_EQ(entries[5].location, 1029);
  EXPECT_EQ(entries[5].offset, 0u);
  EXPECT_EQ(entries[5].name, StringRefNull("filler2"));
  EXPECT_TRUE(layout.has_regular_push_constants());
  EXPECT_TRUE(layout.has_buffer());
  EXPECT_EQ(layout.size_in_bytes_push_constants(), 128);
  /* std140 float[] has a 16 byte element stride: 32 * 16. */
  EXPECT_EQ(layout.size_in_bytes_buffer(), 512);
}

TEST(gpu_push_constants_layout, buffer_only)
{
  shader::ShaderCreateInfo info("vk_push_constants_test");
  add_push_constant(info, "filler", shader::Type::float_t, 32);

  Layout layout;
  layout.init(info, 64);

  const auto entries = layout.push_constants_get();
  ASSERT_EQ(entries.size(), 1);
  EXPECT_EQ(entries[0].storage_type, StorageType::BUFFER);
  EXPECT_EQ(entries[0].offset, 0u);
  EXPECT_FALSE(layout.has_regular_push_constants());
  EXPECT_TRUE(layout.has_buffer());
  EXPECT_EQ(layout.size_in_bytes_push_constants(), 0u);
  EXPECT_EQ(layout.size_in_bytes_buffer(), 512);
}

TEST(gpu_push_constants_layout, mat3_per_entry_padding)
{
  shader::ShaderCreateInfo info("vk_push_constants_test");
  add_push_constant(info, "mat_a", shader::Type::float3x3_t, 0);
  add_push_constant(info, "mat_b", shader::Type::float3x3_t, 0);

  Layout layout;
  layout.init(info, 64);

  const auto entries = layout.push_constants_get();
  ASSERT_EQ(entries.size(), 2);
  /* std430 packs mat3 rows as vec3 padded to 4 floats. */
  EXPECT_EQ(entries[0].storage_type, StorageType::PUSH_CONSTANTS);
  EXPECT_EQ(entries[0].offset, 0u);
  EXPECT_EQ(entries[0].inner_row_padding, 3u);
  /* std140 also pads mat3 rows to 4 floats. */
  EXPECT_EQ(entries[1].storage_type, StorageType::BUFFER);
  EXPECT_EQ(entries[1].offset, 0u);
  EXPECT_EQ(entries[1].inner_row_padding, 3u);
  EXPECT_EQ(layout.size_in_bytes_push_constants(), 48);
  EXPECT_EQ(layout.size_in_bytes_buffer(), 48);
}

TEST(gpu_push_constants_layout, glsl_declare_split)
{
  /* Shape of `split_at_128`. */
  shader::ShaderCreateInfo info("vk_push_constants_test");
  add_push_constant(info, "float_in", shader::Type::float_t, 0);
  add_push_constant(info, "vec2_in", shader::Type::float2_t, 0);
  add_push_constant(info, "vec3_in", shader::Type::float3_t, 0);
  add_push_constant(info, "vec4_in", shader::Type::float4_t, 0);
  add_push_constant(info, "filler", shader::Type::float_t, 20);
  add_push_constant(info, "filler2", shader::Type::float_t, 32);

  Layout layout;
  layout.init(info, 128);
  layout.descriptor_set_location_set(7);

  const std::string expected =
      "layout(push_constant, std430) uniform constants\n"
      "{\n"
      "  float float_in;\n"
      "  vec2 vec2_in;\n"
      "  vec3 vec3_in;\n"
      "  vec4 vec4_in;\n"
      "  float filler[20];\n"
      "};\n"
      "layout(binding = 7, std140) uniform constants_buffer\n"
      "{\n"
      "  float filler2[32];\n"
      "};\n";
  EXPECT_EQ(layout.glsl_declare(), expected);
}

TEST(gpu_push_constants, data_split)
{
  shader::ShaderCreateInfo info("vk_push_constants_test");
  add_push_constant(info, "small", shader::Type::float_t, 0);
  add_push_constant(info, "big", shader::Type::float3_t, 20);

  Layout layout;
  layout.init(info, 128);

  const auto entries = layout.push_constants_get();
  ASSERT_EQ(entries.size(), 2);
  EXPECT_EQ(entries[0].storage_type, StorageType::PUSH_CONSTANTS);
  EXPECT_EQ(entries[0].offset, 0u);
  EXPECT_EQ(entries[1].storage_type, StorageType::BUFFER);
  EXPECT_EQ(entries[1].offset, 0u);
  EXPECT_EQ(layout.size_in_bytes_push_constants(), 16);
  /* std140 float3[] has a 16 byte element stride: 20 * 16. */
  EXPECT_EQ(layout.size_in_bytes_buffer(), 320);

  VKPushConstants push_constants(&layout);

  float v = 3.5f;
  push_constants.push_constant_set<float>(1024, 1, 1, &v);
  EXPECT_NE(push_constants.data_push_constants(), nullptr);
  EXPECT_EQ(*static_cast<const float *>(push_constants.data_push_constants()), 3.5f);

  float3 big[20];
  for (const int e : IndexRange(20)) {
    big[e] = float3(e, e + 1, e + 2);
  }
  push_constants.push_constant_set<float>(1025, 3, 20, reinterpret_cast<const float *>(big));
  EXPECT_NE(push_constants.data_buffer(), nullptr);
  const float *buffer_data = static_cast<const float *>(push_constants.data_buffer());
  for (const int e : IndexRange(20)) {
    /* std140 stride of 16 bytes (4 words) with the 4th word being padding. */
    EXPECT_EQ(buffer_data[e * 4 + 0], float(e));
    EXPECT_EQ(buffer_data[e * 4 + 1], float(e + 1));
    EXPECT_EQ(buffer_data[e * 4 + 2], float(e + 2));
  }
}

TEST(gpu_push_constants, data_mat3_buffer)
{
  shader::ShaderCreateInfo info("vk_push_constants_test");
  add_push_constant(info, "mat_a", shader::Type::float3x3_t, 0);
  add_push_constant(info, "mat_b", shader::Type::float3x3_t, 0);

  Layout layout;
  layout.init(info, 64);

  VKPushConstants push_constants(&layout);

  /* Tightly packed input, columns must be padded to 4 floats in both layouts. */
  float mat[9];
  for (const int i : IndexRange(9)) {
    mat[i] = float(i + 1);
  }
  push_constants.push_constant_set<float>(1024, 9, 1, mat);
  push_constants.push_constant_set<float>(1025, 9, 1, mat);

  const float *push_constant_data = static_cast<const float *>(
      push_constants.data_push_constants());
  const float *buffer_data = static_cast<const float *>(push_constants.data_buffer());
  for (const int column : IndexRange(3)) {
    for (const int row : IndexRange(3)) {
      EXPECT_EQ(push_constant_data[column * 4 + row], mat[column * 3 + row]);
      EXPECT_EQ(buffer_data[column * 4 + row], mat[column * 3 + row]);
    }
  }
}

}  // namespace blender::gpu
