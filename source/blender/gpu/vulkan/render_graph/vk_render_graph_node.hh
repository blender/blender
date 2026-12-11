/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#pragma once

#include "nodes/vk_begin_query_node.hh"
#include "nodes/vk_begin_rendering_node.hh"
#include "nodes/vk_blit_image_node.hh"
#include "nodes/vk_build_acceleration_structure_node.hh"
#include "nodes/vk_clear_attachments_node.hh"
#include "nodes/vk_clear_color_image_node.hh"
#include "nodes/vk_clear_depth_stencil_image_node.hh"
#include "nodes/vk_copy_buffer_node.hh"
#include "nodes/vk_copy_buffer_to_image_node.hh"
#include "nodes/vk_copy_image_node.hh"
#include "nodes/vk_copy_image_to_buffer_node.hh"
#include "nodes/vk_dispatch_indirect_node.hh"
#include "nodes/vk_dispatch_node.hh"
#include "nodes/vk_draw_indexed_indirect_node.hh"
#include "nodes/vk_draw_indexed_node.hh"
#include "nodes/vk_draw_indirect_node.hh"
#include "nodes/vk_draw_node.hh"
#include "nodes/vk_end_query_node.hh"
#include "nodes/vk_end_rendering_node.hh"
#include "nodes/vk_fill_buffer_node.hh"
#include "nodes/vk_reset_query_pool_node.hh"
#include "nodes/vk_synchronization_node.hh"
#include "nodes/vk_synchronize_host_write_node.hh"
#include "nodes/vk_synchronize_readback_node.hh"
#include "nodes/vk_update_buffer_node.hh"
#include "nodes/vk_update_mipmaps_node.hh"

namespace blender::gpu::render_graph {

/**
 * Index of a node inside the render graph.
 */
using NodeHandle = uint64_t;

/**
 * Block-allocated storage for node data.
 *
 * Uses an index counter (`next`) instead of clear + append.
 * On reset, only the counter resets to 0 (memory is preserved and reused).
 * When storage is full, grows by 1024-element blocks.
 */
template<typename T, int BlockSize = 1024> struct VKNodeStorage {
  Vector<T> data;
  int64_t next = 0;

  T &alloc(int64_t &r_index)
  {
    if (next >= data.size()) {
      data.resize(data.size() + BlockSize);
    }
    int64_t index = next++;
    r_index = index;
    return data[index];
  }

  void reset()
  {
    next = 0;
  }

  T &operator[](int64_t index)
  {
    return data[index];
  }

  const T &operator[](int64_t index) const
  {
    return data[index];
  }

  int64_t size() const
  {
    return next;
  }

  int64_t capacity() const
  {
    return data.capacity();
  }
};

/**
 * Node storage for nodes that uses large data structs.
 *
 * Some node structs are to large to store them as part of the node. The data are stored as a
 * vector of structs. Typically structs that occupy more than one cache line (64 bytes) should be
 * considered to be moved here.
 *
 */
struct VKRenderGraphStorage {
  Vector<VKBeginRenderingNode::Data, 1024> begin_rendering;
  Vector<VKClearAttachmentsNode::Data, 1024> clear_attachments;
  Vector<VKBlitImageNode::Data, 1024> blit_image;
  Vector<VKCopyBufferToImageNode::Data, 1024> copy_buffer_to_image;
  Vector<VKCopyImageNode::Data, 1024> copy_image;
  Vector<VKCopyImageToBufferNode::Data, 1024> copy_image_to_buffer;
  VKNodeStorage<VKDrawNode::Data> draw;
  VKNodeStorage<VKDrawIndexedNode::Data> draw_indexed;
  VKNodeStorage<VKDrawIndexedIndirectNode::Data> draw_indexed_indirect;
  VKNodeStorage<VKDrawIndirectNode::Data> draw_indirect;
  VKNodeStorage<VKCopyBufferNode::Data> copy_buffer;
  Vector<uint8_t> push_constants;
  Vector<VKBuildAccelerationStructureNode::Data, 1024> build_acceleration_structure;

  void reset()
  {
    begin_rendering.clear();
    clear_attachments.clear();
    blit_image.clear();
    copy_buffer_to_image.clear();
    copy_image.clear();
    copy_image_to_buffer.clear();
    draw.reset();
    draw_indexed.reset();
    draw_indexed_indirect.reset();
    draw_indirect.reset();
    copy_buffer.reset();
    push_constants.clear();
    build_acceleration_structure.clear_and_shrink();
  }
};

/**
 * Node stored inside a render graph.
 *
 * Node specific data in the render graph are stored in a vector to ensure that the data can be
 * prefetched and removing a level of indirection. A consequence is that we cannot use class based
 * nodes.
 */
struct VKRenderGraphNode {
  VKNodeType type;
  union {
    VKBeginQueryNode::Data begin_query;
    VKClearColorImageNode::Data clear_color_image;
    VKClearDepthStencilImageNode::Data clear_depth_stencil_image;
    VKDispatchNode::Data dispatch;
    VKDispatchIndirectNode::Data dispatch_indirect;
    VKEndQueryNode::Data end_query;
    VKEndRenderingNode::Data end_rendering;
    VKFillBufferNode::Data fill_buffer;
    VKResetQueryPoolNode::Data reset_query_pool;
    VKSynchronizationNode::Data synchronization;
    VKSynchronizeReadbackNode::Data synchronize_readback;
    VKSynchronizeHostWriteNode::Data synchronize_host_write;
    VKUpdateBufferNode::Data update_buffer;
    VKUpdateMipmapsNode::Data update_mipmaps;
    int64_t storage_index = -1;
  };

  struct {
    /** Range where the input/output buffers are stored inside #VKRenderGraph.buffer_links_. */
    IndexRange buffers;
    /** Range where the input/output images are stored inside #VKRenderGraph.image_links_. */
    IndexRange images;
  } links;

  /**
   * Set the data of the node.
   *
   * Pre-conditions:
   * - type of the node should be `VKNodeType::UNUSED`. Memory allocated for nodes are reused
   *   between consecutive use. Checking for unused node types will ensure that previous usage has
   *   been reset. Resetting is done as part of `free_data`
   */
  template<typename NodeInfo>
  void set_node_data(VKRenderGraphStorage &storage,
                     const typename NodeInfo::CreateInfo &create_info)
  {
    BLI_assert(type == VKNodeType::UNUSED);
    /* Instance of NodeInfo is needed to call virtual methods. CPP doesn't support overloading of
     * static methods. */
    NodeInfo node_info;
    type = NodeInfo::node_type;
    node_info.set_node_data(*this, storage, create_info);
  }

  /**
   * Build the input/output links for this.
   *
   * Newly created links are added to the `links` parameter.
   */
  template<typename NodeInfo>
  void build_links(VKResourceStateTracker &resources,
                   VKRenderGraphLinks &links,
                   const typename NodeInfo::CreateInfo &create_info)
  {
    /* Instance of NodeInfo is needed to call virtual methods. CPP doesn't support overloading of
     * static methods. */
    NodeInfo node_info;
    int64_t buffer_index_start = links.buffers.size();
    int64_t image_index_start = links.images.size();
    node_info.build_links(resources, links, create_info);
    this->links.buffers = IndexRange::from_begin_end(buffer_index_start, links.buffers.size());
    this->links.images = IndexRange::from_begin_end(image_index_start, links.images.size());
  }

  /**
   * Allocate node data in storage for the new draw node model.
   *
   * Sets the node type and returns a reference to the in-place data inside the render graph.
   * Caller can then update the data directly, what will remove a copy later on.
   * After the data is set, the caller needs to call finalize_node.
   *
   * Currently only implemented for Draw nodes as other nodes don't benefit from this pattern.
   */
  template<typename NodeInfo>
  typename NodeInfo::Data &alloc_node_data(VKRenderGraphStorage &storage)
  {
    BLI_assert(type == VKNodeType::UNUSED);
    type = NodeInfo::node_type;
    return NodeInfo::alloc_node_data(storage, storage_index);
  }

  /**
   * Finalize a node by building its resource links.
   *
   * To be called after the caller has written data into the storage slot
   * obtained via alloc_node_data.
   */
  template<typename NodeInfo>
  void finalize_node(VKRenderGraphStorage &storage,
                     VKResourceStateTracker &resources,
                     VKRenderGraphLinks &links,
                     const typename NodeInfo::CreateInfo &create_info)
  {
    NodeInfo node_info;
    int64_t buffer_index_start = links.buffers.size();
    int64_t image_index_start = links.images.size();
    node_info.build_links(
        resources, links, create_info, NodeInfo::storage_data(storage, storage_index));
    this->links.buffers = IndexRange::from_begin_end(buffer_index_start, links.buffers.size());
    this->links.images = IndexRange::from_begin_end(image_index_start, links.images.size());
  }

  /**
   * Get the pipeline stage of the node.
   *
   * Pipeline stage is used to update `src/dst_stage_masks` of the VKCommandBuilder.
   */
  VkPipelineStageFlags pipeline_stage_get() const
  {
    switch (type) {
      case VKNodeType::UNUSED:
        return VK_PIPELINE_STAGE_NONE;
      case VKNodeType::BEGIN_QUERY:
        return VKBeginQueryNode::pipeline_stage;
      case VKNodeType::BEGIN_RENDERING:
        return VKBeginRenderingNode::pipeline_stage;
      case VKNodeType::BUILD_ACCELERATION_STRUCTURE:
        return VKBuildAccelerationStructureNode::pipeline_stage;
      case VKNodeType::CLEAR_ATTACHMENTS:
        return VKClearAttachmentsNode::pipeline_stage;
      case VKNodeType::CLEAR_COLOR_IMAGE:
        return VKClearColorImageNode::pipeline_stage;
      case VKNodeType::CLEAR_DEPTH_STENCIL_IMAGE:
        return VKClearDepthStencilImageNode::pipeline_stage;
      case VKNodeType::END_QUERY:
        return VKEndQueryNode::pipeline_stage;
      case VKNodeType::END_RENDERING:
        return VKEndRenderingNode::pipeline_stage;
      case VKNodeType::FILL_BUFFER:
        return VKFillBufferNode::pipeline_stage;
      case VKNodeType::COPY_BUFFER:
        return VKCopyBufferNode::pipeline_stage;
      case VKNodeType::COPY_IMAGE:
        return VKCopyImageNode::pipeline_stage;
      case VKNodeType::COPY_IMAGE_TO_BUFFER:
        return VKCopyImageToBufferNode::pipeline_stage;
      case VKNodeType::COPY_BUFFER_TO_IMAGE:
        return VKCopyBufferToImageNode::pipeline_stage;
      case VKNodeType::BLIT_IMAGE:
        return VKBlitImageNode::pipeline_stage;
      case VKNodeType::DISPATCH:
        return VKDispatchNode::pipeline_stage;
      case VKNodeType::DISPATCH_INDIRECT:
        return VKDispatchIndirectNode::pipeline_stage;
      case VKNodeType::DRAW:
        return VKDrawNode::pipeline_stage;
      case VKNodeType::DRAW_INDEXED:
        return VKDrawIndexedNode::pipeline_stage;
      case VKNodeType::DRAW_INDEXED_INDIRECT:
        return VKDrawIndexedIndirectNode::pipeline_stage;
      case VKNodeType::DRAW_INDIRECT:
        return VKDrawIndirectNode::pipeline_stage;
      case VKNodeType::RESET_QUERY_POOL:
        return VKResetQueryPoolNode::pipeline_stage;
      case VKNodeType::SYNCHRONIZATION:
        return VKSynchronizationNode::pipeline_stage;
      case VKNodeType::SYNCHRONIZE_READBACK:
        return VKSynchronizeReadbackNode::pipeline_stage;
      case VKNodeType::SYNCHRONIZE_HOST_WRITE:
        return VKSynchronizeHostWriteNode::pipeline_stage;
      case VKNodeType::UPDATE_BUFFER:
        return VKUpdateBufferNode::pipeline_stage;
      case VKNodeType::UPDATE_MIPMAPS:
        return VKUpdateMipmapsNode::pipeline_stage;
    }
    BLI_assert_unreachable();
    return VK_PIPELINE_STAGE_NONE;
  }

  /**
   * Build commands for this node and record them in the given command_buffer.
   *
   * NOTE: Pipeline barriers should already be added. See
   * `VKCommandBuilder::build_node` and `VKCommandBuilder::build_pipeline_barriers`.
   */
  void build_commands(VKCommandBufferInterface &command_buffer,
                      VKRenderGraphStorage &storage,
                      VKBoundPipelines &r_bound_pipelines)
  {
    switch (type) {
      case VKNodeType::UNUSED: {
        break;
      }
#define BUILD_COMMANDS_STORAGE(NODE_TYPE, NODE_CLASS, ATTRIBUTE_NAME) \
  case NODE_TYPE: { \
    NODE_CLASS node_info; \
    node_info.build_commands(command_buffer, \
                             storage.ATTRIBUTE_NAME[storage_index], \
                             storage.push_constants, \
                             r_bound_pipelines); \
    break; \
  }

#define BUILD_COMMANDS(NODE_TYPE, NODE_CLASS, ATTRIBUTE_NAME) \
  case NODE_TYPE: { \
    NODE_CLASS node_info; \
    node_info.build_commands( \
        command_buffer, ATTRIBUTE_NAME, storage.push_constants, r_bound_pipelines); \
    break; \
  }

        BUILD_COMMANDS(VKNodeType::BEGIN_QUERY, VKBeginQueryNode, begin_query)
        BUILD_COMMANDS_STORAGE(VKNodeType::BEGIN_RENDERING, VKBeginRenderingNode, begin_rendering)
        BUILD_COMMANDS_STORAGE(VKNodeType::BUILD_ACCELERATION_STRUCTURE,
                               VKBuildAccelerationStructureNode,
                               build_acceleration_structure)
        BUILD_COMMANDS_STORAGE(
            VKNodeType::CLEAR_ATTACHMENTS, VKClearAttachmentsNode, clear_attachments)
        BUILD_COMMANDS(VKNodeType::CLEAR_COLOR_IMAGE, VKClearColorImageNode, clear_color_image)
        BUILD_COMMANDS(VKNodeType::CLEAR_DEPTH_STENCIL_IMAGE,
                       VKClearDepthStencilImageNode,
                       clear_depth_stencil_image)
        BUILD_COMMANDS(VKNodeType::END_QUERY, VKEndQueryNode, end_query)
        BUILD_COMMANDS(VKNodeType::END_RENDERING, VKEndRenderingNode, end_rendering)
        BUILD_COMMANDS(VKNodeType::FILL_BUFFER, VKFillBufferNode, fill_buffer)
        BUILD_COMMANDS(VKNodeType::UPDATE_BUFFER, VKUpdateBufferNode, update_buffer)
        BUILD_COMMANDS_STORAGE(VKNodeType::COPY_BUFFER, VKCopyBufferNode, copy_buffer)
        BUILD_COMMANDS_STORAGE(
            VKNodeType::COPY_BUFFER_TO_IMAGE, VKCopyBufferToImageNode, copy_buffer_to_image)
        BUILD_COMMANDS_STORAGE(VKNodeType::COPY_IMAGE, VKCopyImageNode, copy_image)
        BUILD_COMMANDS_STORAGE(
            VKNodeType::COPY_IMAGE_TO_BUFFER, VKCopyImageToBufferNode, copy_image_to_buffer)
        BUILD_COMMANDS_STORAGE(VKNodeType::BLIT_IMAGE, VKBlitImageNode, blit_image)
        BUILD_COMMANDS(VKNodeType::RESET_QUERY_POOL, VKResetQueryPoolNode, reset_query_pool)
        BUILD_COMMANDS(VKNodeType::SYNCHRONIZATION, VKSynchronizationNode, synchronization)
        BUILD_COMMANDS(
            VKNodeType::SYNCHRONIZE_READBACK, VKSynchronizeReadbackNode, synchronize_readback)
        BUILD_COMMANDS(
            VKNodeType::SYNCHRONIZE_HOST_WRITE, VKSynchronizeHostWriteNode, synchronize_host_write)
        BUILD_COMMANDS(VKNodeType::UPDATE_MIPMAPS, VKUpdateMipmapsNode, update_mipmaps)
        BUILD_COMMANDS(VKNodeType::DISPATCH, VKDispatchNode, dispatch)
        BUILD_COMMANDS(VKNodeType::DISPATCH_INDIRECT, VKDispatchIndirectNode, dispatch_indirect)
        BUILD_COMMANDS_STORAGE(VKNodeType::DRAW, VKDrawNode, draw)
        BUILD_COMMANDS_STORAGE(VKNodeType::DRAW_INDEXED, VKDrawIndexedNode, draw_indexed)
        BUILD_COMMANDS_STORAGE(
            VKNodeType::DRAW_INDEXED_INDIRECT, VKDrawIndexedIndirectNode, draw_indexed_indirect)
        BUILD_COMMANDS_STORAGE(VKNodeType::DRAW_INDIRECT, VKDrawIndirectNode, draw_indirect)
#undef BUILD_COMMANDS
#undef BUILD_COMMANDS_STORAGE
    }
  }

  /**
   * Free data kept by the node
   */
  void free_data()
  {
    switch (type) {

#define FREE_DATA(NODE_TYPE, NODE_CLASS, ATTRIBUTE_NAME) \
  case NODE_TYPE: { \
    NODE_CLASS node_info; \
    node_info.free_data(ATTRIBUTE_NAME); \
    break; \
  }

      FREE_DATA(VKNodeType::UPDATE_BUFFER, VKUpdateBufferNode, update_buffer)

#undef FREE_DATA

      case VKNodeType::UNUSED:
      case VKNodeType::BEGIN_QUERY:
      case VKNodeType::BEGIN_RENDERING:
      case VKNodeType::BUILD_ACCELERATION_STRUCTURE:
      case VKNodeType::CLEAR_ATTACHMENTS:
      case VKNodeType::CLEAR_COLOR_IMAGE:
      case VKNodeType::CLEAR_DEPTH_STENCIL_IMAGE:
      case VKNodeType::END_QUERY:
      case VKNodeType::END_RENDERING:
      case VKNodeType::FILL_BUFFER:
      case VKNodeType::COPY_BUFFER:
      case VKNodeType::COPY_IMAGE:
      case VKNodeType::COPY_IMAGE_TO_BUFFER:
      case VKNodeType::COPY_BUFFER_TO_IMAGE:
      case VKNodeType::BLIT_IMAGE:
      case VKNodeType::RESET_QUERY_POOL:
      case VKNodeType::SYNCHRONIZATION:
      case VKNodeType::SYNCHRONIZE_READBACK:
      case VKNodeType::SYNCHRONIZE_HOST_WRITE:
      case VKNodeType::UPDATE_MIPMAPS:
      case VKNodeType::DISPATCH:
      case VKNodeType::DISPATCH_INDIRECT:
      case VKNodeType::DRAW:
      case VKNodeType::DRAW_INDEXED:
      case VKNodeType::DRAW_INDEXED_INDIRECT:
      case VKNodeType::DRAW_INDIRECT:
        break;
    }
  }

  /**
   * Reset nodes.
   *
   * Nodes are reset so they can be reused in consecutive calls. Data allocated by the node are
   * freed. This function dispatches the free_data to the actual node implementation.
   */
  void reset()
  {
    free_data();
    type = VKNodeType::UNUSED;
    storage_index = -1;
  }
};

BLI_STATIC_ASSERT(sizeof(VKRenderGraphNode) <= 104,
                  "VKRenderGraphNode should be kept small. Consider moving data to the "
                  "VKRenderGraphStorage class.");

}  // namespace blender::gpu::render_graph
