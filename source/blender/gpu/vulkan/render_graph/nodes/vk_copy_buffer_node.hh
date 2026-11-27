/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#pragma once

#include "vk_node_info.hh"

namespace blender::gpu::render_graph {
/**
 * Information stored inside the render graph node. See `VKRenderGraphNode`.
 */
struct VKCopyBufferData {
  VKResourceWithHandle<VkBuffer> src_buffer;
  VKResourceWithHandle<VkBuffer> dst_buffer;
  /** The regions to copy. All regions must be mutually non-overlapping, in both buffers. */
  Vector<VkBufferCopy> regions;
};

class VKCopyBufferNode : public VKDrawNodeInfo<VKNodeType::COPY_BUFFER,
                                               VKCopyBufferData,
                                               VKCopyBufferData,
                                               VK_PIPELINE_STAGE_TRANSFER_BIT,
                                               VKResourceType::BUFFER> {
 public:
  static void reset_data(Data &data)
  {
    data.src_buffer = {};
    data.dst_buffer = {};
    data.regions.clear();
  }

  template<typename Storage>
  static Data &alloc_node_data(Storage &storage, int64_t &r_storage_index)
  {
    Data &data = storage.copy_buffer.alloc(r_storage_index);
    reset_data(data);
    return data;
  }

  template<typename Storage> static Data &storage_data(Storage &storage, int64_t storage_index)
  {
    return storage.copy_buffer[storage_index];
  }

  /**
   * Extract read/write resource dependencies from the node data and add them to `node_links`.
   */
  void build_links(VKResourceStateTracker &resources,
                   VKRenderGraphLinks &links,
                   const CreateInfo & /*create_info*/,
                   Data &data) override
  {
    /* No separate create-info type: CreateInfo is Data and finalize is always called with the
     * same storage slot the caller filled, so links are read from `data`. */
    BLI_assert(!data.regions.is_empty());
    ResourceWithStamp src_resource = resources.get_buffer(data.src_buffer);
    ResourceWithStamp dst_resource = resources.get_buffer_and_increase_stamp(data.dst_buffer);
    links.buffers.append({src_resource, VK_ACCESS_TRANSFER_READ_BIT});
    links.buffers.append({dst_resource, VK_ACCESS_TRANSFER_WRITE_BIT});
  }

  /**
   * Build the commands and add them to the command_buffer.
   */
  void build_commands(VKCommandBufferInterface &command_buffer,
                      Data &data,
                      Span<uint8_t> /*storage_push_constants*/,
                      VKBoundPipelines & /*r_bound_pipelines*/) override
  {
    /* No empty-regions guard here: finalize_node (build_links above) asserts the region list is
     * non-empty, so a node can never reach command building without regions. */
    command_buffer.copy_buffer(data.src_buffer.vk_handle,
                               data.dst_buffer.vk_handle,
                               uint32_t(data.regions.size()),
                               data.regions.data());
  }
};
}  // namespace blender::gpu::render_graph
