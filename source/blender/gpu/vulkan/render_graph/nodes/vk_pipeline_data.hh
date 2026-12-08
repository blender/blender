/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#pragma once

#include "GPU_framebuffer.hh"
#include "vk_vertex_input_description.hh"

namespace blender::gpu::render_graph {
class VKCommandBufferInterface;
struct VKRenderGraphLinks;
class VKResourceStateTracker;

/**
 * Stencil dynamic data: op + compare/write masks + reference.
 * Moved here so it can be shared between pipeline code and command-buffer wrappers.
 */
struct StencilState {
  uint8_t compare_mask;
  uint8_t reference;
  uint8_t write_mask;

  bool operator==(const StencilState &other) const noexcept
  {
    return compare_mask == other.compare_mask && reference == other.reference &&
           write_mask == other.write_mask;
  }
  bool operator!=(const StencilState &other) const noexcept
  {
    return !(*this == other);
  }
};

/**
 * Container for storing shader descriptor set and push constants.
 *
 * Compute and graphic shaders use the same structure to setup the pipeline for execution.
 */
struct VKPipelineData {
  VkPipeline vk_pipeline;
  VkPipelineLayout vk_pipeline_layout;
  VkDescriptorSet vk_descriptor_set;

  /** Range where the push constants are stored in the render graph storage */
  IndexRange push_constants_range;
};

/**
 * Container for storing viewport and scissor data used for
 * draw nodes.
 */
struct VKViewportData {
  Vector<VkViewport, GPU_MAX_VIEWPORTS> viewports;
  Vector<VkRect2D, GPU_MAX_VIEWPORTS> scissors;

  bool operator==(const VKViewportData &other) const
  {
    if (viewports.size() != other.viewports.size() || scissors.size() != other.scissors.size()) {
      return false;
    }

    if (memcmp(viewports.data(), other.viewports.data(), viewports.size() * sizeof(VkViewport)) !=
        0)
    {
      return false;
    }

    if (memcmp(scissors.data(), other.scissors.data(), scissors.size() * sizeof(VkRect2D)) != 0) {
      return false;
    }

    return true;
  }

  bool operator!=(const VKViewportData &other) const
  {
    return !(*this == other);
  }

  void reset()
  {
    viewports.clear();
    scissors.clear();
  }

  VKViewportData() = default;
  VKViewportData(const VKViewportData &other) = default;
  VKViewportData(VKViewportData &&other) = default;
  VKViewportData &operator=(VKViewportData &&other) = default;

  /**
   * Assign operator to reuse memory.
   *
   * Has been added to improve the performance of larger scenes where the viewport is often
   * switched. Without a custom assign operator calling `assign_if_different` inside
   * `vk_pipeline_dynamic_graphics_build_commands` would construct a temp VKViewportData with
   * unneeded frees/allocs and reallocs.
   */
  VKViewportData &operator=(const VKViewportData &other)
  {
    viewports.clear();
    scissors.clear();
    viewports.extend(other.viewports);
    scissors.extend(other.scissors);

    return *this;
  }
};

struct VKPipelineDataGraphics {
  VKPipelineData pipeline_data;
  VKViewportData viewport;
  std::optional<VKVertexInputDescriptionPool::Key> vertex_input_description;
  std::optional<float> line_width;
  std::optional<StencilState> stencil_state;
  std::optional<VkFrontFace> front_face;

  void reset()
  {
    pipeline_data = {};
    viewport.reset();
    vertex_input_description.reset();
    line_width.reset();
    stencil_state.reset();
    front_face.reset();
  }
};

/** Resources bound for a compute/graphics pipeline. */
struct VKBoundPipeline {
  VkPipeline vk_pipeline;
  VkDescriptorSet vk_descriptor_set;
  VkPipelineLayout vk_pipeline_layout;
};

struct VKIndexBufferBinding {
  VKResourceWithHandle<VkBuffer> buffer;
  VkIndexType index_type;

  bool operator==(const VKIndexBufferBinding &other) const
  {
    return buffer.resource_handle == other.buffer.resource_handle &&
           buffer.vk_handle == other.buffer.vk_handle && index_type == other.index_type;
  }
  bool operator!=(const VKIndexBufferBinding &other) const
  {
    return !(*this == other);
  }
};

struct VKVertexBufferBindings {
  uint32_t buffer_count;
  ResourceHandle resource_handles[16];
  VkBuffer buffer[16];
  VkDeviceSize offset[16];

  bool operator==(const VKVertexBufferBindings &other) const
  {
    return buffer_count == other.buffer_count &&
           Span<VkBuffer>(buffer, buffer_count) ==
               Span<VkBuffer>(other.buffer, other.buffer_count) &&
           Span<VkDeviceSize>(offset, buffer_count) ==
               Span<VkDeviceSize>(other.offset, buffer_count);
  }
  bool operator!=(const VKVertexBufferBindings &other) const
  {
    return !(*this == other);
  }
};

/**
 * Vulkan keeps track of bound resources for graphics separate from compute.
 * This struct store last bound resources for both bind points.
 */
struct VKBoundPipelines {
  /** Last bound resources for compute pipeline. */
  VKBoundPipeline compute;
  /** Last bound resources for graphics pipeline. */
  struct {
    VKBoundPipeline pipeline;
    VKIndexBufferBinding index_buffer;
    VKVertexBufferBindings vertex_buffers;
    VKViewportData viewport_state;
    std::optional<float> line_width;
    std::optional<StencilState> stencil_state;
    std::optional<VkFrontFace> front_face;
    std::optional<VKVertexInputDescriptionPool::Key> vertex_input_description;
  } graphics;
};

/**
 * Record commands that update the dynamic state.
 *
 * - viewports
 * - scissors
 * - line width
 * - stencil op + compare/write masks + reference
 * - front face (when VK_EXT_extended_dynamic_state is available)
 * - vertex input (when VK_EXT_vertex_input_dynamic_state is available)
 */
void vk_pipeline_dynamic_graphics_build_commands(VKCommandBufferInterface &command_buffer,
                                                 const VKPipelineDataGraphics &graphics,
                                                 VKBoundPipelines &r_bound_pipelines);

/**
 * Record the commands to the given command buffer to bind the descriptor set, pipeline and push
 * constants.
 *
 * Descriptor set and pipeline are only bound, when they are different than the last bound. The
 * r_bound_pipelines are checked to identify if they are the last bound. Descriptor set and
 * pipeline are bound at the given pipeline bind point.
 *
 * storage_push_constants contains all the push constants of the render graph. The
 * pipeline_data.push_constants_range contains the valid range that needs to be bound. Any
 * available push constants in the pipeline data always update the shader stages provided by
 * `vk_shader_stage_flags`.
 */
void vk_pipeline_data_build_commands(VKCommandBufferInterface &command_buffer,
                                     const VKPipelineData &pipeline_data,
                                     Span<uint8_t> storage_push_constants,
                                     VKBoundPipeline &r_bound_pipeline,
                                     VkPipelineBindPoint vk_pipeline_bind_point,
                                     VkShaderStageFlags vk_shader_stage_flags);

void vk_index_buffer_binding_build_links(VKResourceStateTracker &resources,
                                         VKRenderGraphLinks &links,
                                         const VKIndexBufferBinding &index_buffer_binding);
void vk_index_buffer_binding_build_commands(VKCommandBufferInterface &command_buffer,
                                            const VKIndexBufferBinding &index_buffer_binding,
                                            VKIndexBufferBinding &r_bound_index_buffer);
void vk_vertex_buffer_bindings_build_links(VKResourceStateTracker &resources,
                                           VKRenderGraphLinks &links,
                                           const VKVertexBufferBindings &vertex_buffers);
void vk_vertex_buffer_bindings_build_commands(VKCommandBufferInterface &command_buffer,
                                              const VKVertexBufferBindings &vertex_buffer_bindings,
                                              VKVertexBufferBindings &r_bound_vertex_buffers);

}  // namespace blender::gpu::render_graph
