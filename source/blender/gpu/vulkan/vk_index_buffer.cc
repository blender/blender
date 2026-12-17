/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#include "BKE_global.hh"

#include "gpu_capabilities_private.hh"
#include "gpu_validation.hh"

#include "vk_index_buffer.hh"
#include "vk_shader.hh"
#include "vk_shader_interface.hh"
#include "vk_staging_buffer.hh"
#include "vk_state_manager.hh"

#include "CLG_log.h"

namespace blender {

static CLG_LogRef LOG = {"gpu.vulkan"};

namespace gpu {

void VKIndexBuffer::ensure_updated()
{
  if (is_subrange_) {
    src_->upload_data();
    return;
  }

  if (!buffer_.is_allocated()) {
    allocate();
    if (!buffer_.is_allocated()) {
      CLOG_ERROR(&LOG, "Unable to allocate index buffer. Most likely an out of memory issue.");
      return;
    }
  }

  if (data_ == nullptr) {
    return;
  }

  /* Unused buffers can be updated immediately. */
  if (!data_uploaded_ && buffer_.is_mapped()) {
    buffer_.update_immediately(data_);
    buffer_.flush();
    buffer_.tag_host_written();
    MEM_SAFE_DELETE_VOID(data_);
    data_uploaded_ = true;
    return;
  }

  /* Upload via staging buffer. */
  VKContext &context = *VKContext::get();
  VKStagingBuffer staging_buffer(buffer_, VKStagingBuffer::Direction::HostToDevice);
  VKBuffer &buffer = staging_buffer.host_buffer_get();
  if (buffer.is_allocated()) {
    staging_buffer.host_buffer_get().update_immediately(data_);
    staging_buffer.copy_to_device(context);
  }
  else {
    buffer_.clear(context, 0u);
    CLOG_ERROR(&LOG,
               "Unable to upload data to index buffer via a staging buffer as the staging buffer "
               "could not be allocated. Index buffer will be filled with on zeros to reduce "
               "drawing artifacts due to read from uninitialized memory.");
    buffer_.clear(context, 0u);
  }
  MEM_SAFE_DELETE_VOID(data_);
  data_uploaded_ = true;
}

void VKIndexBuffer::upload_data()
{
  ensure_updated();
}

void VKIndexBuffer::bind_as_ssbo(uint binding)
{
  if (is_subrange_) {
    src_->bind_as_ssbo(binding);
    return;
  }

  VKContext::get()->state_manager_get().storage_buffer_bind(
      BindSpaceStorageBuffers::Type::IndexBuffer, this, binding);
}

void VKIndexBuffer::read(uint32_t *data) const
{
  VKContext &context = *VKContext::get();
  VKStagingBuffer staging_buffer(buffer_, VKStagingBuffer::Direction::DeviceToHost);
  VKBuffer &buffer = staging_buffer.host_buffer_get();
  if (buffer.is_mapped()) {
    staging_buffer.copy_from_device(context);
    staging_buffer.host_buffer_get().read(context, data);
  }
  else {
    CLOG_ERROR(&LOG,
               "Unable to read data from index buffer via a staging buffer as the staging buffer "
               "could not be allocated. ");
  }
}

void VKIndexBuffer::update_sub(Span<IndexBufUpdateRange> ranges, const void *data)
{
  if (G.debug & G_DEBUG_GPU) {
    gpu_indexbuf_validate_non_overlapping_update_ranges(ranges);
  }
  if (!buffer_.is_allocated()) {
    /* Allocating huge buffers can fail, in that case we skip copying data. */
    return;
  }
  size_t total_size = 0;
  for (const IndexBufUpdateRange &range : ranges) {
    BLI_assert_msg(size_t(range.dest_start) + range.size <= buffer_.size_in_bytes(),
                   "Out of bound write to index buffer");
    total_size += range.size;
  }
  if (total_size == 0) {
    return;
  }

  /* Direct upload */
  if (buffer_.is_mapped() && !data_uploaded_) {
    for (const IndexBufUpdateRange &range : ranges) {
      buffer_.update_sub_immediately(
          range.dest_start, range.size, static_cast<const uint8_t *>(data) + range.source_start);
    }
    buffer_.flush();
    buffer_.tag_host_written();
    data_uploaded_ = true;
    return;
  }

  /* Staging buffer. */
  VKContext &context = *VKContext::get();
  VKStagingBuffer staging_buffer(buffer_, VKStagingBuffer::Direction::HostToDevice, 0, total_size);
  VKBuffer &host_buffer = staging_buffer.host_buffer_get();
  if (!host_buffer.is_mapped()) {
    CLOG_ERROR(&LOG,
               "Unable to update index buffer via a staging buffer as the staging buffer could "
               "not be allocated. The previous contents of the updated range are kept.");
    return;
  }
  Vector<VkBufferCopy> regions;
  regions.reserve(ranges.size());
  size_t staging_offset = 0;
  for (const IndexBufUpdateRange &range : ranges) {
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
  staging_buffer.copy_to_device(context, regions);
  data_uploaded_ = true;
}

void VKIndexBuffer::copy_sub(IndexBuf &source_buf, Span<IndexBufCopyRange> ranges)
{
  VKIndexBuffer &src = static_cast<VKIndexBuffer &>(source_buf);
#ifndef NDEBUG
  for (const IndexBufCopyRange &range : ranges) {
    BLI_assert(!is_subrange_);
    BLI_assert(!src.is_subrange_);
    BLI_assert_msg(src.index_type_ == index_type_,
                   "Index type mismatch between source and destination");
    BLI_assert_msg(size_t(range.source_first_index) + range.index_len <= src.index_len_,
                   "Copy source range exceeds the source index buffer bounds");
    BLI_assert_msg(size_t(range.dest_first_index) + range.index_len <= index_len_,
                   "Copy destination range exceeds the destination index buffer bounds");
  }
  BLI_assert_msg(buffer_.is_allocated(), "GPU_indexbuf_use() not called on this buffer");
  BLI_assert_msg(src.buffer_.is_allocated(), "GPU_indexbuf_use() not called on the source buffer");
#endif
  /* Allocating huge buffers can fail, in that case we skip copying data. */
  if (!buffer_.is_allocated() || !src.buffer_.is_allocated()) {
    return;
  }

  if (G.debug & G_DEBUG_GPU) {
    gpu_indexbuf_validate_non_overlapping_copy_ranges(*this, source_buf, ranges);
  }

  Vector<VkBufferCopy> regions;
  regions.reserve(ranges.size());
  for (const IndexBufCopyRange &range : ranges) {
    const VkDeviceSize copy_size = VkDeviceSize(range.index_len) * to_bytesize(index_type_);
    if (copy_size == 0) {
      continue;
    }
    regions.append(VkBufferCopy{
        .srcOffset = VkDeviceSize(range.source_first_index) * to_bytesize(src.index_type_),
        .dstOffset = VkDeviceSize(range.dest_first_index) * to_bytesize(index_type_),
        .size = copy_size});
  }
  if (regions.is_empty()) {
    return;
  }

  VKContext &context = *VKContext::get();
  render_graph::VKRenderGraph &render_graph = context.render_graph();
  render_graph::VKNodeData<render_graph::VKCopyBufferNode> node =
      render_graph.alloc_node<render_graph::VKCopyBufferNode>();
  node.data.src_buffer = src.buffer_.resource();
  node.data.dst_buffer = buffer_.resource();
  node.data.regions = std::move(regions);
  node.finalize(render_graph, node.data);
  /* GPU work has been recorded against this buffer, so the host-write fast path in
   * update_sub is no longer safe. */
  data_uploaded_ = true;
}

void VKIndexBuffer::strip_restart_indices()
{
  NOT_YET_IMPLEMENTED
}

void VKIndexBuffer::allocate()
{
  VkBufferUsageFlags vk_buffer_usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                       VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                       VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                       VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
  if (GCaps.ray_query_support) {
    vk_buffer_usage |= VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                       VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
  }

  buffer_.create(size_get(),
                 vk_buffer_usage,
                 VMA_MEMORY_USAGE_AUTO,
                 VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                     VMA_ALLOCATION_CREATE_HOST_ACCESS_ALLOW_TRANSFER_INSTEAD_BIT,
                 0.8f,
                 false,
                 "IndexBuffer");
}

const VKBuffer &VKIndexBuffer::buffer_get() const
{
  return is_subrange_ ? unwrap(src_)->buffer_ : buffer_;
}
VKBuffer &VKIndexBuffer::buffer_get()
{
  return is_subrange_ ? unwrap(src_)->buffer_ : buffer_;
}

}  // namespace gpu
}  // namespace blender
