/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */
#include "render_graph/nodes/vk_synchronize_host_write_node.hh"
#include "vk_shader.hh"
#include "vk_shader_interface.hh"
#include "vk_staging_buffer.hh"
#include "vk_state_manager.hh"
#include "vk_vertex_buffer.hh"

#include "vk_storage_buffer.hh"

#include "CLG_log.h"

namespace blender {

static CLG_LogRef LOG = {"gpu.vulkan"};

namespace gpu {

VKStorageBuffer::VKStorageBuffer(size_t size, GPUUsageType usage, const char *name)
    : StorageBuf(size, name), usage_(usage)
{
  UNUSED_VARS(usage_);
}
VKStorageBuffer::~VKStorageBuffer()
{
  if (async_read_buffer_) {
    MEM_delete(async_read_buffer_);
    async_read_buffer_ = nullptr;
  }
}

void VKStorageBuffer::update(const void *data)
{
  VKContext &context = *VKContext::get();
  ensure_allocated();
  if (!buffer_.is_allocated()) {
    CLOG_WARN(&LOG,
              "Unable to upload data to storage buffer as the storage buffer could not be "
              "allocated on GPU.");
    return;
  }

  if (usage_ == GPU_USAGE_STREAM) {
    const VKDevice &device = VKBackend::get().device;
    VKStreamingBuffer &streaming_buffer = *context.get_or_create_streaming_buffer(
        buffer_, device.physical_device_properties_get().limits.minStorageBufferOffsetAlignment);
    offset_ = streaming_buffer.update(context, data, usage_size_in_bytes_);
    data_uploaded_ = true;
    return;
  }

  /* Unused buffers can be updated immediately. */
  if (buffer_.is_mapped() && !data_uploaded_) {
    CLOG_INFO(&LOG, "Storage buffer directly uploaded");
    buffer_.update_immediately(data);
    buffer_.flush();
    data_uploaded_ = true;
    return;
  }

  VKStagingBuffer staging_buffer(
      buffer_, VKStagingBuffer::Direction::HostToDevice, 0, usage_size_in_bytes_);
  VKBuffer &buffer = staging_buffer.host_buffer_get();
  if (buffer.is_allocated()) {
    CLOG_INFO(&LOG, "Storage buffer uploaded via staging buffer");
    buffer.update_immediately(data);
    staging_buffer.copy_to_device(context);
    data_uploaded_ = true;
  }
  else {
    CLOG_ERROR(
        &LOG,
        "Unable to upload data to storage buffer via a staging buffer as the staging buffer "
        "could not be allocated. Storage buffer will be filled with on zeros to reduce "
        "drawing artifacts due to read from uninitialized memory.");
    buffer_.clear(context, 0u);
  }
}

void VKStorageBuffer::ensure_allocated()
{
  if (!buffer_.is_allocated()) {
    allocate();
  }
}

void VKStorageBuffer::allocate()
{
  const VkBufferUsageFlags buffer_usage_flags = VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                                                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                                VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                                                VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  buffer_.create(size_in_bytes_,
                 buffer_usage_flags,
                 VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
                 VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                     VMA_ALLOCATION_CREATE_HOST_ACCESS_ALLOW_TRANSFER_INSTEAD_BIT,
                 0.8f,
                 false,
                 name_);
  data_uploaded_ = false;
}

void VKStorageBuffer::bind(int slot)
{
  VKContext &context = *VKContext::get();
  context.state_manager_get().storage_buffer_bind(
      BindSpaceStorageBuffers::Type::StorageBuffer, this, slot, offset_);
}

void VKStorageBuffer::unbind()
{
  VKContext *context = VKContext::get();
  if (context) {
    context->state_manager_get().storage_buffer_unbind(this);
  }
}

void VKStorageBuffer::clear(uint32_t clear_value)
{
  ensure_allocated();
  /* Allocating huge buffers can fail, in that case we skip clearing data. */
  if (!buffer_.is_allocated()) {
    return;
  }
  VKContext &context = *VKContext::get();
  buffer_.clear(context, clear_value);
  data_uploaded_ = true;
}

void VKStorageBuffer::copy_sub(VertBuf *src, uint dst_offset, uint src_offset, uint copy_size)
{
  ensure_allocated();

  VKVertexBuffer &src_vertex_buffer = *unwrap(src);
  src_vertex_buffer.upload();

  /* Allocating huge buffers can fail, in that case we skip copying data. */
  if (!buffer_.is_allocated() || src_vertex_buffer.vk_handle() == VK_NULL_HANDLE) {
    return;
  }

  VKContext &context = *VKContext::get();
  render_graph::VKRenderGraph &render_graph = context.render_graph();
  render_graph::VKNodeData<render_graph::VKCopyBufferNode> node =
      render_graph.alloc_node<render_graph::VKCopyBufferNode>();
  node.data.src_buffer = src_vertex_buffer.resource();
  node.data.dst_buffer = resource();
  node.data.regions.append(
      VkBufferCopy{.srcOffset = src_offset, .dstOffset = dst_offset, .size = copy_size});
  node.finalize(render_graph, node.data);
  data_uploaded_ = true;
}

void VKStorageBuffer::async_flush_to_host()
{
  ensure_allocated();

  /* Allocating huge buffers can fail, in that case we skip copying data. */
  if (!buffer_.is_allocated()) {
    return;
  }

  VKContext &context = *VKContext::get();

  if (async_read_buffer_ == nullptr) {
    async_read_buffer_ = MEM_new<VKStagingBuffer>(
        __func__, buffer_, VKStagingBuffer::Direction::DeviceToHost);
    if (!async_read_buffer_->host_buffer_get().is_mapped()) {
      CLOG_ERROR(
          &LOG,
          "Unable to read data from storage buffer via a staging buffer as the staging buffer "
          "could not be allocated.");
      MEM_delete(async_read_buffer_);
      async_read_buffer_ = nullptr;
      return;
    }
  }

  async_read_buffer_->copy_from_device(context);
  async_read_buffer_->host_buffer_get().async_flush_to_host(context);
}

void VKStorageBuffer::read(void *data)
{
  if (async_read_buffer_ == nullptr ||
      !async_read_buffer_->host_buffer_get().is_async_readback_pending())
  {
    async_flush_to_host();
  }

  /* Skip reading when the device or staging buffer could not be allocated. */
  if (async_read_buffer_ == nullptr) {
    return;
  }

  VKContext &context = *VKContext::get();
  async_read_buffer_->host_buffer_get().read_async(context, data);
}

}  // namespace gpu
}  // namespace blender
