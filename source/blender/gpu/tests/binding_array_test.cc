/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: Apache-2.0 */

#include "testing/testing.h"

#include "GPU_binding_array.hh"
#include "GPU_capabilities.hh"
#include "GPU_compute.hh"
#include "GPU_context.hh"
#include "GPU_shader.hh"
#include "GPU_state.hh"
#include "GPU_storage_buffer.hh"
#include "GPU_vertex_buffer.hh"
#include "GPU_vertex_format.hh"

#include "BLI_array.hh"
#include "BLI_math_vector_types.hh"

#include "gpu_shader_create_info.hh"
#include "gpu_testing.hh"

namespace blender::gpu::tests {

static void test_buffer_binding_array_vertex_buffers()
{
  /* TODO: Vulkan only requests BDAs when ray queries are enabled/supported. */
  if (!GPU_ray_query_support()) {
    GTEST_SKIP() << "BDAs are disabled.";
  }

  if (GPU_backend_get_type() != GPU_BACKEND_VULKAN) {
    GTEST_SKIP() << "Metal is not yet supported.";
  }

  static constexpr int buffer_len = 3;
  static constexpr int vertex_len = 16;

  static const GPUVertFormat format = GPU_vertformat_from_attribute(
      "data", VertAttrType::SFLOAT_32_32_32_32);

  /* Unique value for each buffer/index. */
  auto vbo_value = [](int buffer, int index) {
    return float4(buffer, index, buffer * vertex_len + index, 1.0f);
  };

  Array<VertBufPtr> vbos(buffer_len);
  Array<StorageBuf *> ssbos(buffer_len);
  BufferBindingArrayPtr in_array(GPU_buffer_binding_array_create("in_buffers", buffer_len));
  BufferBindingArrayPtr out_array(GPU_buffer_binding_array_create("out_buffers", buffer_len));

  for (int buffer : IndexRange(buffer_len)) {
    vbos[buffer] = VertBufPtr(GPU_vertbuf_create_with_format(format));
    GPU_vertbuf_data_alloc(*vbos[buffer], vertex_len);
    MutableSpan<float4> data = vbos[buffer]->data<float4>();
    for (int i : IndexRange(vertex_len)) {
      data[i] = vbo_value(buffer, i);
    }
    in_array->set(buffer, vbos[buffer].get());

    ssbos[buffer] = GPU_storagebuf_create(vertex_len * sizeof(float4));
    out_array->set(buffer, ssbos[buffer]);
  }

  using namespace gpu::shader;
  ShaderCreateInfo create_info("gpu_buffer_binding_array_test");
  create_info.compute_source("gpu_buffer_binding_array_test.glsl");
  create_info.local_group_size(1, 1);
  create_info.buffer_binding_array(0, Qualifier::read, "float4", "in_buffers");
  create_info.buffer_binding_array(1, Qualifier::write, "float4", "out_buffers");

  gpu::Shader *shader = GPU_shader_create_from_info(
      reinterpret_cast<GPUShaderCreateInfo *>(&create_info));
  ASSERT_NE(shader, nullptr);

  auto run_test = [&](Span<int> vbo_order) {
    for (StorageBuf *ssbo : ssbos) {
      GPU_storagebuf_clear_to_zero(ssbo);
    }

    GPU_shader_bind(shader);
    in_array->bind(GPU_shader_get_buffer_binding_array_binding(shader, "in_buffers"));
    out_array->bind(GPU_shader_get_buffer_binding_array_binding(shader, "out_buffers"));
    GPU_compute_dispatch(shader, vertex_len, buffer_len, 1);
    GPU_shader_unbind();
    in_array->unbind();
    out_array->unbind();

    GPU_memory_barrier(GPU_BARRIER_BUFFER_UPDATE);
    for (int slot : IndexRange(buffer_len)) {
      Array<float4> result(vertex_len);
      GPU_storagebuf_read(ssbos[slot], result.data());

      Array<float4> expected(vertex_len);
      for (int i : IndexRange(vertex_len)) {
        expected[i] = vbo_value(vbo_order[slot], i);
      }
      EXPECT_EQ_SPAN(expected.as_span(), result.as_span());
    }
  };

  run_test({0, 1, 2});
  in_array->set(0, vbos[2].get());
  in_array->set(2, vbos[0].get());
  run_test({2, 1, 0});

  for (StorageBuf *ssbo : ssbos) {
    GPU_storagebuf_free(ssbo);
  }
  GPU_shader_free(shader);
}
GPU_TEST(buffer_binding_array_vertex_buffers)

}  // namespace blender::gpu::tests
