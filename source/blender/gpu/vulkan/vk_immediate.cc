/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 *
 * Mimics old style OpenGL immediate mode drawing.
 */

#include "BKE_global.hh"

#include "GPU_capabilities.hh"
#include "GPU_matrix.hh"
#include "gpu_validation.hh"

#include "vk_backend.hh"
#include "vk_context.hh"
#include "vk_framebuffer.hh"
#include "vk_immediate.hh"
#include "vk_memory_layout.hh"
#include "vk_state_manager.hh"

#include "CLG_log.h"

namespace blender::gpu {

static CLG_LogRef LOG = {"gpu.vulkan"};

uchar *VKImmediate::begin()
{
  uint add_vertex = prim_type == GPU_PRIM_LINE_LOOP ? 1 : 0;
  const size_t bytes_needed = vertex_buffer_size(&vertex_format, vertex_len + add_vertex);
  size_t offset_alignment = GPU_storage_buffer_alignment();
  VKBuffer &buffer = ensure_space(bytes_needed, offset_alignment);
  buffer_offset_ = ceil_to_multiple_ul(buffer_offset_, offset_alignment);

  current_subbuffer_len_ = bytes_needed;
  uchar *data = static_cast<uchar *>(buffer.mapped_memory_get());
  return data + buffer_offset_;
}

void VKImmediate::end()
{
  BLI_assert_msg(prim_type != GPU_PRIM_NONE, "Illegal state: not between an immBegin/End pair.");
  if (vertex_idx == 0) {
    return;
  }

  if (prim_type == GPU_PRIM_LINE_LOOP) {
    uchar *first_vertex_ptr = static_cast<uchar *>(active_buffer_->mapped_memory_get()) +
                              buffer_offset_;
    size_t vertex_stride = current_subbuffer_len_ / (vertex_len + 1);
    uchar *last_vertex_ptr = first_vertex_ptr + vertex_stride * vertex_len;
    memcpy(last_vertex_ptr, first_vertex_ptr, vertex_stride);

    prim_type = GPU_PRIM_LINE_STRIP;
    vertex_idx += 1;
  }

  VKContext &context = *VKContext::get();
  BLI_assert(context.shader == shader);
  Shader &shader = *this->shader;
  if (shader.is_polyline) {
    VKBuffer &buffer = active_buffer_.value();
    VKStateManager &state_manager = context.state_manager_get();
    state_manager.storage_buffer_bind(BindSpaceStorageBuffers::Type::Buffer,
                                      &buffer,
                                      GPU_SSBO_POLYLINE_POS_BUF_SLOT,
                                      buffer_offset_);
    state_manager.storage_buffer_bind(BindSpaceStorageBuffers::Type::Buffer,
                                      &buffer,
                                      GPU_SSBO_POLYLINE_COL_BUF_SLOT,
                                      buffer_offset_);
    /* Not used. Satisfy the binding. */
    state_manager.storage_buffer_bind(
        BindSpaceStorageBuffers::Type::Buffer, &buffer, GPU_SSBO_INDEX_BUF_SLOT, buffer_offset_);
  }
  if (G.debug & G_DEBUG_GPU) {
    VKStateManager &state_manager = context.state_manager_get();
    gpu_validate_resources(context.shader,
                           state_manager.bound_ssbo_mask_get(),
                           state_manager.bound_texture_mask_get(),
                           state_manager.bound_image_mask_get(),
                           state_manager.bound_ubo_mask_get(),
                           state_manager.bound_tlas_mask_get(),
                           "Immediate");
  }
  if (shader.is_polyline) {
    this->polyline_draw_workaround(0);
  }
  else {
    GPU_matrix_bind(context.shader);
    render_graph::VKRenderGraph &graph = context.render_graph();
    render_graph::VKResourceAccessInfo &resource_access_info = context.reset_and_get_access_info();
    VKDevice &device = VKBackend::get().device;
    vertex_attributes_.update_bindings(*this);
    vertex_attributes_.update_vertex_input_key(device.vertex_input_descriptions);
    VKFrameBuffer &framebuffer = *context.active_framebuffer_get();
    framebuffer.rendering_ensure(context);

    render_graph::VKNodeData<render_graph::VKDrawNode> node =
        graph.alloc_node<render_graph::VKDrawNode>();
    node.data.vertex_count = vertex_idx;
    node.data.instance_count = 1;
    node.data.first_vertex = 0;
    node.data.first_instance = 0;

    vertex_attributes_.bind(node.data.vertex_buffers);
    context.update_pipeline_data(
        framebuffer, prim_type, vertex_attributes_.vertex_input_key, node.data.graphics);

    render_graph::VKDrawNode::CreateInfo draw(resource_access_info);
    node.finalize(graph, draw);
  }

  buffer_offset_ += current_subbuffer_len_;
  current_subbuffer_len_ = 0;
}

VKBufferWithOffset VKImmediate::active_buffer() const
{
  VKBufferWithOffset result = {active_buffer_->resource(), buffer_offset_};
  return result;
}

VkDeviceSize VKImmediate::buffer_bytes_free()
{
  return active_buffer_->size_in_bytes() - buffer_offset_;
}

static VkDeviceSize new_buffer_size(VkDeviceSize sub_buffer_size)
{
  return max_ulul(sub_buffer_size, DEFAULT_INTERNAL_BUFFER_SIZE);
}

VKBuffer &VKImmediate::ensure_space(VkDeviceSize bytes_needed, VkDeviceSize offset_alignment)
{
  VkDeviceSize bytes_required = ceil_to_multiple_ul(bytes_needed, offset_alignment);

  /* Last used buffer still has space. */
  if (active_buffer_.has_value() && buffer_bytes_free() >= bytes_required) {
    return active_buffer_.value();
  }

  /* Offset alignment isn't needed when creating buffers as it is managed by VMA. */
  VkDeviceSize alloc_size = new_buffer_size(bytes_needed);
  CLOG_TRACE(&LOG,
             "Immediate buffer cannot hold another %d bytes, it contains %d bytes. A new "
             "buffer will be allocated (size=%d)",
             int(bytes_required),
             int(buffer_offset_),
             int(alloc_size));
  buffer_offset_ = 0;
  VKBuffer &result = active_buffer_.emplace();
  result.create(alloc_size,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                    VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
                VMA_ALLOCATION_CREATE_MAPPED_BIT |
                    VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT,
                0.8,
                false,
                "Immediate");

  return result;
}

}  // namespace blender::gpu
