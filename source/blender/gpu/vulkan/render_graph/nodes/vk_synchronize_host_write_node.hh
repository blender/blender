/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#pragma once

#include "vk_node_info.hh"

namespace blender::gpu::render_graph {

struct VKSynchronizeHostWriteData {};

struct VKSynchronizeHostWriteCreateInfo {
  VKResourceWithHandle<VkBuffer> buffer;
};

/** Make host writes to a buffer visible to the device before it is read. */
class VKSynchronizeHostWriteNode : public VKNodeInfo<VKNodeType::SYNCHRONIZE_HOST_WRITE,
                                                     VKSynchronizeHostWriteCreateInfo,
                                                     VKSynchronizeHostWriteData,
                                                     VK_PIPELINE_STAGE_HOST_BIT,
                                                     VKResourceType::BUFFER> {
 public:
  template<typename Node, typename Storage>
  static void set_node_data(Node &node, Storage & /*storage*/, const CreateInfo & /*create_info*/)
  {
    node.synchronize_host_write = {};
  }

  void build_links(VKResourceStateTracker &resources,
                   VKRenderGraphLinks &links,
                   const CreateInfo &create_info) override
  {
    /* Advance the stamp to keep later initial transfers after this synchronization point. */
    ResourceWithStamp resource = resources.get_buffer_and_increase_stamp(create_info.buffer);
    links.buffers.append({resource, VK_ACCESS_HOST_WRITE_BIT});
  }

  void build_commands(VKCommandBufferInterface & /*command_buffer*/,
                      Data & /*data*/,
                      Span<uint8_t> /*storage_push_constants*/,
                      VKBoundPipelines & /*r_bound_pipelines*/) override
  {
    /* The command builder generates the barrier from the buffer link and the host stage. */
  }
};

}  // namespace blender::gpu::render_graph
