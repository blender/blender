/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#include "MEM_guardedalloc.h"

#include "BKE_global.hh"

#include "gpu_capabilities_private.hh"
#include "gpu_validation.hh"

#include "render_graph/nodes/vk_copy_buffer_node.hh"
#include "vk_data_conversion.hh"
#include "vk_shader.hh"
#include "vk_shader_interface.hh"
#include "vk_staging_buffer.hh"
#include "vk_state_manager.hh"
#include "vk_vertex_buffer.hh"

#include "CLG_log.h"

namespace blender {

static CLG_LogRef LOG = {"gpu.vulkan"};

namespace gpu {

VKVertexBuffer::~VKVertexBuffer()
{
  release_data();
}

void VKVertexBuffer::bind_as_ssbo(uint binding)
{
  VKContext &context = *VKContext::get();
  VKStateManager &state_manager = context.state_manager_get();
  state_manager.storage_buffer_bind(BindSpaceStorageBuffers::Type::VertexBuffer, this, binding);
}

void VKVertexBuffer::bind_as_texture(uint binding)
{
  VKContext &context = *VKContext::get();
  VKStateManager &state_manager = context.state_manager_get();
  state_manager.texel_buffer_bind(*this, binding);
}

void VKVertexBuffer::ensure_updated()
{
  upload_data();
}

void VKVertexBuffer::ensure_buffer_view()
{
  if (vk_buffer_view_ != VK_NULL_HANDLE) {
    return;
  }

  VkBufferViewCreateInfo buffer_view_info = {};
  buffer_view_info.sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO;
  buffer_view_info.buffer = buffer_.vk_handle();
  buffer_view_info.format = to_vk_format();
  buffer_view_info.range = buffer_.size_in_bytes();

  VKDevice &device = VKBackend::get().device;
  device.functions.vkCreateBufferView(
      device.vk_handle(), &buffer_view_info, nullptr, &vk_buffer_view_);
  debug::object_label(vk_buffer_view_, "VertexBufferView");

  BLI_assert(buffer_.resource().resource_handle != 0);
  device.resources.register_view(buffer_.resource().resource_handle, vk_buffer_view_);
}

void VKVertexBuffer::wrap_handle(uint64_t /*handle*/)
{
  NOT_YET_IMPLEMENTED
}

bool VKVertexBuffer::update_sub(Span<VertBufUpdateRange> ranges, const void *data)
{
  if (G.debug & G_DEBUG_GPU) {
    gpu_vertbuf_validate_non_overlapping_update_ranges(ranges);
  }
  /* A device buffer of a different size is replaced by the next upload. */
  if (!buffer_.is_allocated() || buffer_.size_in_bytes() != this->size_alloc_get()) {
    return false;
  }
  size_t total_size = 0;
  for (const VertBufUpdateRange &range : ranges) {
    BLI_assert_msg(range.dest_start <= buffer_.size_in_bytes() &&
                       range.size <= buffer_.size_in_bytes() - range.dest_start,
                   "Out of bound write to vertex buffer");
    if (range.dest_start > buffer_.size_in_bytes() ||
        range.size > buffer_.size_in_bytes() - range.dest_start)
    {
      return false;
    }
    total_size += range.size;
  }
  if (total_size == 0) {
    return true;
  }
  BLI_assert(data != nullptr);
  if (data == nullptr) {
    return false;
  }

  /* Update immediately. */
  if (buffer_.is_mapped() && !data_uploaded_) {
    for (const VertBufUpdateRange &range : ranges) {
      buffer_.update_sub_immediately(
          range.dest_start, range.size, static_cast<const uint8_t *>(data) + range.source_start);
    }
    if (!buffer_.flush()) {
      return false;
    }
    buffer_.tag_host_written();
    data_uploaded_ = true;
    return true;
  }

  /* Staging buffer. */
  VKContext &context = *VKContext::get();
  VKStagingBuffer staging_buffer(buffer_, VKStagingBuffer::Direction::HostToDevice, 0, total_size);
  VKBuffer &host_buffer = staging_buffer.host_buffer_get();
  if (!host_buffer.is_allocated() || !host_buffer.is_mapped()) {
    CLOG_ERROR(&LOG,
               "Unable to update vertex buffer via a staging buffer as the staging buffer could "
               "not be allocated. The previous contents of the updated range are kept.");
    return false;
  }
  Vector<VkBufferCopy> regions;
  regions.reserve(ranges.size());
  size_t staging_offset = 0;
  for (const VertBufUpdateRange &range : ranges) {
    /* Zero-size copy regions are invalid in Vulkan. */
    if (range.size == 0) {
      continue;
    }
    host_buffer.update_sub_immediately(
        staging_offset, range.size, static_cast<const uint8_t *>(data) + range.source_start);
    regions.append(VkBufferCopy{
        .srcOffset = staging_offset, .dstOffset = range.dest_start, .size = range.size});
    staging_offset += range.size;
  }
  if (!host_buffer.flush()) {
    return false;
  }
  staging_buffer.copy_to_device(context, regions);
  data_uploaded_ = true;
  return true;
}

void VKVertexBuffer::copy_sub(VertBuf &source_buf, Span<VertBufCopyRange> ranges)
{
  VKVertexBuffer &source_vertex_buffer = unwrap(source_buf);
#ifndef NDEBUG
  for (const VertBufCopyRange &range : ranges) {
    BLI_assert(format.stride == source_buf.format.stride);
    BLI_assert_msg(size_t(range.source_first_vertex) + range.vertex_len <= source_buf.vertex_len,
                   "Copy source range exceeds the source vertex buffer bounds");
    BLI_assert_msg(size_t(range.dest_first_vertex) + range.vertex_len <= this->vertex_len,
                   "Copy destination range exceeds the vertex buffer bounds");
  }
  BLI_assert_msg(buffer_.is_allocated(), "GPU_vertbuf_use() not called on this buffer");
  BLI_assert_msg(source_vertex_buffer.buffer_.is_allocated(),
                 "GPU_vertbuf_use() not called on the source buffer");
#endif
  /* Allocating huge buffers can fail, in that case we skip copying data. */
  if (!buffer_.is_allocated() || !source_vertex_buffer.buffer_.is_allocated()) {
    return;
  }
  if (G.debug & G_DEBUG_GPU) {
    gpu_vertbuf_validate_non_overlapping_copy_ranges(*this, source_buf, ranges);
  }

  Vector<VkBufferCopy> regions;
  regions.reserve(ranges.size());
  for (const VertBufCopyRange &range : ranges) {
    const VkDeviceSize copy_size = VkDeviceSize(range.vertex_len) * format.stride;
    if (copy_size == 0) {
      continue;
    }
    regions.append(VkBufferCopy{.srcOffset = VkDeviceSize(range.source_first_vertex) *
                                             source_vertex_buffer.format.stride,
                                .dstOffset = VkDeviceSize(range.dest_first_vertex) * format.stride,
                                .size = copy_size});
  }
  if (regions.is_empty()) {
    return;
  }

  VKContext &context = *VKContext::get();
  render_graph::VKRenderGraph &render_graph = context.render_graph();
  render_graph::VKNodeData<render_graph::VKCopyBufferNode> node =
      render_graph.alloc_node<render_graph::VKCopyBufferNode>();
  node.data.src_buffer = source_vertex_buffer.buffer_.resource();
  node.data.dst_buffer = buffer_.resource();
  node.data.regions = std::move(regions);
  node.finalize(render_graph, node.data);
}

bool VKVertexBuffer::read(void *data) const
{
  BLI_assert(data != nullptr);
  if (data == nullptr || !buffer_.is_allocated() ||
      buffer_.size_in_bytes() != this->size_alloc_get())
  {
    return false;
  }
  VKContext &context = *VKContext::get();
  if (buffer_.is_mapped()) {
    return buffer_.read(context, data);
  }

  VKStagingBuffer staging_buffer(buffer_, VKStagingBuffer::Direction::DeviceToHost);
  VKBuffer &host_buffer = staging_buffer.host_buffer_get();
  if (!host_buffer.is_allocated() || !host_buffer.is_mapped()) {
    CLOG_ERROR(&LOG,
               "Unable to read data from vertex buffer as the staging buffer could not be "
               "allocated or mapped.");
    return false;
  }
  staging_buffer.copy_from_device(context);
  return host_buffer.read(context, data);
}

void VKVertexBuffer::acquire_data()
{
  if (usage_ == GPU_USAGE_DEVICE_ONLY) {
    return;
  }

  /* Discard previous data if any. */
  /* TODO: Use mapped memory. */
  MEM_SAFE_DELETE(data_);
  data_ = MEM_new_array_uninitialized<uchar>(this->size_alloc_get(), __func__);
}

void VKVertexBuffer::release_data()
{
  MEM_SAFE_DELETE(data_);
}

bool VKVertexBuffer::upload_data_direct(const VKBuffer &host_buffer)
{
  host_buffer.update_immediately(data_);
  return host_buffer.flush();
}

bool VKVertexBuffer::upload_data_via_staging_buffer(VKContext &context)
{
  VKStagingBuffer staging_buffer(
      buffer_, VKStagingBuffer::Direction::HostToDevice, 0, this->size_used_get());
  VKBuffer &buffer = staging_buffer.host_buffer_get();
  if (!buffer.is_allocated() || !buffer.is_mapped()) {
    CLOG_ERROR(&LOG,
               "Unable to upload data to vertex buffer via a staging buffer as the staging buffer "
               "could not be allocated or mapped. Vertex buffer will be filled with zeros to "
               "reduce drawing artifacts due to reads from uninitialized memory.");
    buffer_.clear(context, 0u);
    return false;
  }
  if (!upload_data_direct(buffer)) {
    return false;
  }
  staging_buffer.copy_to_device(context);
  return true;
}

bool VKVertexBuffer::upload_data()
{
  if (buffer_.is_allocated() && buffer_.size_in_bytes() != this->size_alloc_get()) {
    /* The vertex buffer was reallocated with a different size. Release the device buffer, it
     * (and its view) is destroyed once submitted work no longer uses it. */
    buffer_.free();
    vk_buffer_view_ = VK_NULL_HANDLE;
    data_uploaded_ = false;
  }
  if (!buffer_.is_allocated()) {
    allocate();
    /* If allocation fails, don't upload. */
    if (!buffer_.is_allocated()) {
      CLOG_ERROR(&LOG, "Unable to allocate vertex buffer. Most likely an out of memory issue.");
      return false;
    }
  }

  if (!ELEM(usage_, GPU_USAGE_STATIC, GPU_USAGE_STREAM, GPU_USAGE_DYNAMIC)) {
    return true;
  }

  if (flag & GPU_VERTBUF_DATA_DIRTY) {
    BLI_assert(data_ != nullptr || this->size_used_get() == 0);
    if (data_ == nullptr && this->size_used_get() != 0) {
      return false;
    }
    if (buffer_.is_mapped() && !data_uploaded_) {
      if (!upload_data_direct(buffer_)) {
        return false;
      }
      buffer_.tag_host_written();
    }
    else {
      VKContext &context = *VKContext::get();
      if (!upload_data_via_staging_buffer(context)) {
        return false;
      }
    }
    if (usage_ == GPU_USAGE_STATIC) {
      MEM_SAFE_DELETE(data_);
    }
    data_uploaded_ = true;

    flag &= ~GPU_VERTBUF_DATA_DIRTY;
    flag |= GPU_VERTBUF_DATA_UPLOADED;
  }
  return true;
}

void VKVertexBuffer::allocate()
{
  VkBufferUsageFlags vk_buffer_usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                                       VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                       VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                                       VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT |
                                       VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  if (GCaps.ray_query_support) {
    vk_buffer_usage |= VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                       VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
  }

  buffer_.create(size_alloc_get(),
                 vk_buffer_usage,
                 VMA_MEMORY_USAGE_AUTO,
                 VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                     VMA_ALLOCATION_CREATE_HOST_ACCESS_ALLOW_TRANSFER_INSTEAD_BIT,
                 0.8f,
                 false,
                 "VertexBuffer");
}

}  // namespace gpu
}  // namespace blender
