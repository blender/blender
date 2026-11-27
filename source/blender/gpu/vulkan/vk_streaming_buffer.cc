/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#include "vk_streaming_buffer.hh"
#include "vk_buffer.hh"
#include "vk_context.hh"

#include "CLG_log.h"

namespace blender::gpu {

static CLG_LogRef LOG = {"gpu.vulkan"};

VKStreamingBuffer::VKStreamingBuffer(VKBuffer &buffer, VkDeviceSize min_offset_alignment)
    : min_offset_alignment_(min_offset_alignment),
      vk_buffer_dst_(buffer.resource()),
      vk_buffer_size_(buffer.size_in_bytes())
{
}

VKStreamingBuffer::~VKStreamingBuffer()
{
  vk_buffer_dst_ = {0};
}

VkDeviceSize VKStreamingBuffer::update(VKContext &context, const void *data, size_t data_size)
{
  render_graph::VKRenderGraph &render_graph = context.render_graph();
  /* `offset_` is aligned for the next write, so it can be past the end of the buffer. */
  const bool allocate_new_buffer = !(host_buffer_.has_value() &&
                                     offset_ + data_size <= vk_buffer_size_);
  if (allocate_new_buffer) {
    host_buffer_.emplace(std::make_unique<VKBuffer>());
    VKBuffer &host_buffer = *host_buffer_.value();
    if (!host_buffer.create(vk_buffer_size_,
                            VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                            VMA_MEMORY_USAGE_AUTO,
                            VMA_ALLOCATION_CREATE_MAPPED_BIT |
                                VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT,
                            0.4f,
                            false,
                            "StreamingBuffer"))
    {
      CLOG_ERROR(&LOG,
                 "Unable to update buffer as the streaming buffer could not be allocated. The "
                 "previous contents are kept.");
      host_buffer_.reset();
      return 0;
    }
    offset_ = 0;

    render_graph::VKNodeData<render_graph::VKCopyBufferNode> node =
        render_graph.alloc_node<render_graph::VKCopyBufferNode>();
    node.data.src_buffer = host_buffer.resource();
    node.data.dst_buffer = vk_buffer_dst();
    node.data.regions.append(VkBufferCopy{.srcOffset = 0, .dstOffset = 0, .size = 0});
    node.finalize(render_graph, node.data);
    copy_buffer_handle_ = node.node_handle;
  }
  VKBuffer &host_buffer = *host_buffer_.value();

  VkDeviceSize start_offset = offset_;
  /* Advance the offset to the next possible offset considering the minimum allowed offset
   * alignment. */
  offset_ += data_size;
  if (min_offset_alignment_ > 1) {
    offset_ = ceil_to_multiple_ul(offset_, min_offset_alignment_);
  }

  memcpy(
      static_cast<void *>(static_cast<uint8_t *>(host_buffer.mapped_memory_get()) + start_offset),
      data,
      data_size);

  /* Copy only the written bytes; the alignment padding is uninitialized and may not fit in the
   * buffer. */
  render_graph::VKCopyBufferNode::Data &copy_buffer_data = render_graph.get_node_data(
      copy_buffer_handle_);
  copy_buffer_data.regions[0].size = start_offset + data_size;
  return start_offset;
}

}  // namespace blender::gpu
