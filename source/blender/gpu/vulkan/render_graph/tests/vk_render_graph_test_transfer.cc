/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: Apache-2.0 */

#include "testing/testing.h"

#include "vk_render_graph_test_types.hh"

namespace blender::gpu::render_graph {

class VKRenderGraphTestTransfer : public VKRenderGraphTest {};

static std::string host_read_barrier(const char *buffer)
{
  return "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT, "
         "dst_stage_mask=VK_PIPELINE_STAGE_HOST_BIT" +
         endl() +
         " - buffer_barrier(src_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
         "dst_access_mask=VK_ACCESS_HOST_READ_BIT, buffer=" +
         buffer + ", offset=0, size=18446744073709551615)" + endl() + ")";
}

/**
 * Fill a single buffer and read it back.
 */
TEST_F(VKRenderGraphTestTransfer, fill_and_read_back)
{
  VKTrackedHandle<VkBuffer> buffer(1u);

  buffer.set_resource_handle(resources.add_buffer(buffer));
  VKFillBufferNode::CreateInfo fill_buffer = {buffer, 1024, 42};
  render_graph->add_node(fill_buffer);
  render_graph->add_node(VKSynchronizeReadbackNode::CreateInfo{buffer});
  /* Repeating the same visibility request must not add another barrier. */
  render_graph->add_node(VKSynchronizeReadbackNode::CreateInfo{buffer});
  submit(render_graph, command_buffer);

  ASSERT_EQ(2, log.size());
  EXPECT_EQ("fill_buffer(dst_buffer=0x1, dst_offset=0, size=1024, data=42)", log[0]);
  EXPECT_EQ(host_read_barrier("0x1"), log[1]);
}

/**
 * Fill a single buffer, copy it to a staging buffer and read the staging buffer back.
 */
TEST_F(VKRenderGraphTestTransfer, fill_transfer_and_read_back)
{
  VKTrackedHandle<VkBuffer> buffer(1u);
  VKTrackedHandle<VkBuffer> staging_buffer(2u);

  buffer.set_resource_handle(resources.add_buffer(buffer));
  VKFillBufferNode::CreateInfo fill_buffer = {buffer, 1024, 42};
  render_graph->add_node(fill_buffer);
  staging_buffer.set_resource_handle(resources.add_buffer(staging_buffer));

  VKNodeData<VKCopyBufferNode> node = render_graph->alloc_node<VKCopyBufferNode>();
  node.data.src_buffer = buffer;
  node.data.dst_buffer = staging_buffer;
  node.data.regions.append(VkBufferCopy{.srcOffset = 0, .dstOffset = 0, .size = 1024});
  node.finalize(*render_graph, node.data);

  render_graph->add_node(VKSynchronizeReadbackNode::CreateInfo{staging_buffer});
  submit(render_graph, command_buffer);

  ASSERT_EQ(4, log.size());
  EXPECT_EQ("fill_buffer(dst_buffer=0x1, dst_offset=0, size=1024, data=42)", log[0]);
  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT" +
          endl() +
          " - buffer_barrier(src_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "dst_access_mask=VK_ACCESS_TRANSFER_READ_BIT, buffer=0x1, offset=0, "
          "size=18446744073709551615)" +
          endl() + ")",
      log[1]);
  EXPECT_EQ("copy_buffer(src_buffer=0x1, dst_buffer=0x2" + endl() +
                " - region(src_offset=0, dst_offset=0, size=1024)" + endl() + ")",
            log[2]);
  EXPECT_EQ(host_read_barrier("0x2"), log[3]);
}

/**
 * Fill a single buffer and copy two non-overlapping regions to a staging buffer with a single
 * copy command.
 */
TEST_F(VKRenderGraphTestTransfer, copy_buffer_multiple_regions)
{
  VKTrackedHandle<VkBuffer> buffer(1u);
  VKTrackedHandle<VkBuffer> staging_buffer(2u);

  buffer.set_resource_handle(resources.add_buffer(buffer));
  VKFillBufferNode::CreateInfo fill_buffer_1 = {buffer, 1024, 42};
  render_graph->add_node(fill_buffer_1);
  VKFillBufferNode::CreateInfo fill_buffer_2 = {buffer, 1024, 43};
  render_graph->add_node(fill_buffer_2);
  staging_buffer.set_resource_handle(resources.add_buffer(staging_buffer));

  VKNodeData<VKCopyBufferNode> node = render_graph->alloc_node<VKCopyBufferNode>();
  node.data.src_buffer = buffer;
  node.data.dst_buffer = staging_buffer;
  node.data.regions.append(VkBufferCopy{.srcOffset = 0, .dstOffset = 128, .size = 64});
  node.data.regions.append(VkBufferCopy{.srcOffset = 64, .dstOffset = 192, .size = 64});
  node.finalize(*render_graph, node.data);

  render_graph->add_node(VKSynchronizeReadbackNode::CreateInfo{staging_buffer});
  submit(render_graph, command_buffer);

  ASSERT_EQ(6, log.size());
  EXPECT_EQ("fill_buffer(dst_buffer=0x1, dst_offset=0, size=1024, data=42)", log[0]);
  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT" +
          endl() +
          " - buffer_barrier(src_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "dst_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, buffer=0x1, offset=0, "
          "size=18446744073709551615)" +
          endl() + ")",
      log[1]);
  EXPECT_EQ("fill_buffer(dst_buffer=0x1, dst_offset=0, size=1024, data=43)", log[2]);
  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT" +
          endl() +
          " - buffer_barrier(src_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "dst_access_mask=VK_ACCESS_TRANSFER_READ_BIT, buffer=0x1, offset=0, "
          "size=18446744073709551615)" +
          endl() + ")",
      log[3]);
  /* One copy command carries both regions, with a single barrier set around it. */
  EXPECT_EQ("copy_buffer(src_buffer=0x1, dst_buffer=0x2" + endl() +
                " - region(src_offset=0, dst_offset=128, size=64)" + endl() +
                " - region(src_offset=64, dst_offset=192, size=64)" + endl() + ")",
            log[4]);
  EXPECT_EQ(host_read_barrier("0x2"), log[5]);
}

/**
 * Fill a buffer twice, before reading back.
 *
 * Between the two fills a write->write barrier should be created.
 */
TEST_F(VKRenderGraphTestTransfer, fill_fill_read_back)
{
  VKTrackedHandle<VkBuffer> buffer(1u);

  buffer.set_resource_handle(resources.add_buffer(buffer));
  VKFillBufferNode::CreateInfo fill_buffer_1 = {buffer, 1024, 0};
  render_graph->add_node(fill_buffer_1);
  VKFillBufferNode::CreateInfo fill_buffer_2 = {buffer, 1024, 42};
  render_graph->add_node(fill_buffer_2);
  render_graph->add_node(VKSynchronizeReadbackNode::CreateInfo{buffer});
  submit(render_graph, command_buffer);

  ASSERT_EQ(4, log.size());
  EXPECT_EQ("fill_buffer(dst_buffer=0x1, dst_offset=0, size=1024, data=0)", log[0]);
  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT" +
          endl() +
          " - buffer_barrier(src_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "dst_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, buffer=0x1, offset=0, "
          "size=18446744073709551615)" +
          endl() + ")",
      log[1]);
  EXPECT_EQ("fill_buffer(dst_buffer=0x1, dst_offset=0, size=1024, data=42)", log[2]);
  EXPECT_EQ(host_read_barrier("0x1"), log[3]);
}

/**
 * Fill a single buffer, copy it to a staging buffer and read the staging buffer back.
 */
TEST_F(VKRenderGraphTestTransfer, clear_clear_copy_and_read_back)
{
  VkHandle<VkImage> src_image(1u);
  VkHandle<VkImage> dst_image(2u);
  VKTrackedHandle<VkBuffer> staging_buffer(3u);

  resources.add_image(src_image, false);
  resources.add_image(dst_image, false);
  staging_buffer.set_resource_handle(resources.add_buffer(staging_buffer));
  VkClearColorValue color_white = {};
  color_white.float32[0] = 1.0f;
  color_white.float32[1] = 1.0f;
  color_white.float32[2] = 1.0f;
  color_white.float32[3] = 1.0f;
  VkClearColorValue color_black = {};
  color_black.float32[0] = 0.0f;
  color_black.float32[1] = 0.0f;
  color_black.float32[2] = 0.0f;
  color_black.float32[3] = 1.0f;

  VKClearColorImageNode::CreateInfo clear_color_image_src = {};
  clear_color_image_src.vk_image = src_image;
  clear_color_image_src.vk_clear_color_value = color_white;
  VKClearColorImageNode::CreateInfo clear_color_image_dst = {};
  clear_color_image_dst.vk_image = dst_image;
  clear_color_image_dst.vk_clear_color_value = color_black;

  VKCopyImageNode::CreateInfo copy_image = {};
  copy_image.node_data.src_image = src_image;
  copy_image.node_data.dst_image = dst_image;
  copy_image.node_data.mip_levels = 1u;
  copy_image.node_data.region.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  copy_image.node_data.region.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  copy_image.vk_image_aspect = VK_IMAGE_ASPECT_COLOR_BIT;
  VKCopyImageToBufferNode::CreateInfo copy_dst_image_to_buffer = {};
  copy_dst_image_to_buffer.node_data.src_image = dst_image;
  copy_dst_image_to_buffer.node_data.dst_buffer = staging_buffer;
  copy_dst_image_to_buffer.node_data.region.imageSubresource.aspectMask =
      VK_IMAGE_ASPECT_COLOR_BIT;
  copy_dst_image_to_buffer.vk_image_aspects = VK_IMAGE_ASPECT_COLOR_BIT;

  render_graph->add_node(clear_color_image_src);
  render_graph->add_node(clear_color_image_dst);
  render_graph->add_node(copy_image);
  render_graph->add_node(copy_dst_image_to_buffer);
  submit(render_graph, command_buffer);

  EXPECT_EQ(8, log.size());
  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT" +
          endl() +
          " - image_barrier(src_access_mask=, dst_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "old_layout=VK_IMAGE_LAYOUT_UNDEFINED, new_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, "
          "image=0x1, subresource_range=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, base_mip_level=0, level_count=4294967295, "
          "base_array_layer=0, layer_count=4294967295  )" +
          endl() + ")",
      log[0]);
  EXPECT_EQ("clear_color_image(image=0x1, image_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)",
            log[1]);

  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT" +
          endl() +
          " - image_barrier(src_access_mask=, dst_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "old_layout=VK_IMAGE_LAYOUT_UNDEFINED, new_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, "
          "image=0x2, subresource_range=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, base_mip_level=0, level_count=4294967295, "
          "base_array_layer=0, layer_count=4294967295  )" +
          endl() + ")",
      log[2]);
  EXPECT_EQ("clear_color_image(image=0x2, image_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)",
            log[3]);

  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT" +
          endl() +
          " - image_barrier(src_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "dst_access_mask=VK_ACCESS_TRANSFER_READ_BIT, "
          "old_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, "
          "new_layout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image=0x1, subresource_range=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, base_mip_level=0, level_count=4294967295, "
          "base_array_layer=0, layer_count=4294967295  )" +
          endl() +
          " - image_barrier(src_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "dst_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "old_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, "
          "new_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, image=0x2, subresource_range=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, base_mip_level=0, level_count=4294967295, "
          "base_array_layer=0, layer_count=4294967295  )" +
          endl() + ")",
      log[4]);
  EXPECT_EQ(
      "copy_image(src_image=0x1, src_image_layout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, "
      "dst_image=0x2, dst_image_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL" +
          endl() + " - region(src_subresource=" + endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, mip_level=0, base_array_layer=0, "
          "layer_count=0  , src_offset=" +
          endl() + "    x=0, y=0, z=0  , dst_subresource=" + endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, mip_level=0, base_array_layer=0, "
          "layer_count=0  , dst_offset=" +
          endl() + "    x=0, y=0, z=0  , extent=" + endl() + "    width=0, height=0, depth=0  )" +
          endl() + ")",
      log[5]);

  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT" +
          endl() +
          " - image_barrier(src_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "dst_access_mask=VK_ACCESS_TRANSFER_READ_BIT, "
          "old_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, "
          "new_layout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image=0x2, subresource_range=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, base_mip_level=0, level_count=4294967295, "
          "base_array_layer=0, layer_count=4294967295  )" +
          endl() + ")",
      log[6]);
  EXPECT_EQ(
      "copy_image_to_buffer(src_image=0x2, src_image_layout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, "
      "dst_buffer=0x3" +
          endl() +
          " - region(buffer_offset=0, buffer_row_length=0, buffer_image_height=0, "
          "image_subresource=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, mip_level=0, base_array_layer=0, "
          "layer_count=0  , image_offset=" +
          endl() + "    x=0, y=0, z=0  , image_extent=\n    width=0, height=0, depth=0  )" +
          endl() + ")",
      log[7]);
}

/**
 * Clear an image, blit it to another image, copy to a staging buffer and read back.
 */
TEST_F(VKRenderGraphTestTransfer, clear_blit_copy_and_read_back)
{
  VkHandle<VkImage> src_image(1u);
  VkHandle<VkImage> dst_image(2u);
  VKTrackedHandle<VkBuffer> staging_buffer(3u);

  resources.add_image(src_image, false);
  resources.add_image(dst_image, false);
  staging_buffer.set_resource_handle(resources.add_buffer(staging_buffer));
  VkClearColorValue color_black = {};
  color_black.float32[0] = 0.0f;
  color_black.float32[1] = 0.0f;
  color_black.float32[2] = 0.0f;
  color_black.float32[3] = 1.0f;
  VkImageBlit vk_image_blit = {};
  VKClearColorImageNode::CreateInfo clear_color_image_src = {};
  clear_color_image_src.vk_image = src_image;
  clear_color_image_src.vk_clear_color_value = color_black;
  VKCopyImageToBufferNode::CreateInfo copy_dst_image_to_buffer = {};
  copy_dst_image_to_buffer.node_data.src_image = dst_image;
  copy_dst_image_to_buffer.node_data.dst_buffer = staging_buffer;
  copy_dst_image_to_buffer.node_data.region.imageSubresource.aspectMask =
      VK_IMAGE_ASPECT_COLOR_BIT;
  copy_dst_image_to_buffer.vk_image_aspects = VK_IMAGE_ASPECT_COLOR_BIT;

  render_graph->add_node(clear_color_image_src);
  VKBlitImageNode::CreateInfo blit_image = {src_image, dst_image, vk_image_blit, VK_FILTER_LINEAR};
  render_graph->add_node(blit_image);
  render_graph->add_node(copy_dst_image_to_buffer);
  submit(render_graph, command_buffer);

  EXPECT_EQ(6, log.size());
  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT" +
          endl() +
          " - image_barrier(src_access_mask=, dst_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "old_layout=VK_IMAGE_LAYOUT_UNDEFINED, "
          "new_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, image=0x1, subresource_range=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, base_mip_level=0, level_count=4294967295, "
          "base_array_layer=0, layer_count=4294967295  )" +
          endl() + ")",
      log[0]);
  EXPECT_EQ("clear_color_image(image=0x1, image_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)",
            log[1]);
  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT" +
          endl() +
          " - image_barrier(src_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "dst_access_mask=VK_ACCESS_TRANSFER_READ_BIT, "
          "old_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, "
          "new_layout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image=0x1, subresource_range=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, base_mip_level=0, level_count=4294967295, "
          "base_array_layer=0, layer_count=4294967295  )" +
          endl() +
          " - image_barrier(src_access_mask=, dst_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "old_layout=VK_IMAGE_LAYOUT_UNDEFINED, new_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, "
          "image=0x2, subresource_range=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, base_mip_level=0, level_count=4294967295, "
          "base_array_layer=0, layer_count=4294967295  )" +
          endl() + ")",
      log[2]);
  EXPECT_EQ(
      "blit_image(src_image=0x1, src_image_layout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, "
      "dst_image=0x2, dst_image_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, "
      "filter=VK_FILTER_LINEAR" +
          endl() + " - region(src_subresource=" + endl() +
          "    aspect_mask=, mip_level=0, base_array_layer=0, layer_count=0  , dst_subresource=" +
          endl() + "    aspect_mask=, mip_level=0, base_array_layer=0, layer_count=0  )" + endl() +
          ")",
      log[3]);
  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT" +
          endl() +
          " - image_barrier(src_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "dst_access_mask=VK_ACCESS_TRANSFER_READ_BIT, "
          "old_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, "
          "new_layout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image=0x2, subresource_range=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, base_mip_level=0, level_count=4294967295, "
          "base_array_layer=0, layer_count=4294967295  )" +
          endl() + ")",
      log[4]);
  EXPECT_EQ(
      "copy_image_to_buffer(src_image=0x2, src_image_layout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, "
      "dst_buffer=0x3" +
          endl() +
          " - region(buffer_offset=0, buffer_row_length=0, buffer_image_height=0, "
          "image_subresource=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, mip_level=0, base_array_layer=0, "
          "layer_count=0  , image_offset=" +
          endl() + "    x=0, y=0, z=0  , image_extent=" + endl() +
          "    width=0, height=0, depth=0  )" + endl() + ")",
      log[5]);
}

/**
 * Modify a previous added copy buffer command.
 */
TEST_F(VKRenderGraphTestTransfer, copy_buffer_modify_data)
{
  VKTrackedHandle<VkBuffer> buffer_src(1u);
  VKTrackedHandle<VkBuffer> buffer_dst(2u);

  buffer_src.set_resource_handle(resources.add_buffer(buffer_src));
  buffer_dst.set_resource_handle(resources.add_buffer(buffer_dst));
  VKNodeData<VKCopyBufferNode> node = render_graph->alloc_node<VKCopyBufferNode>();
  node.data.src_buffer = buffer_src;
  node.data.dst_buffer = buffer_dst;
  node.data.regions.append(VkBufferCopy{.srcOffset = 0, .dstOffset = 0, .size = 32});
  NodeHandle copy_buffer_handle = node.node_handle;
  node.finalize(*render_graph, node.data);
  VKCopyBufferNode::Data &copy_buffer_data = render_graph->get_node_data(copy_buffer_handle);
  copy_buffer_data.regions[0].size = 64;
  submit(render_graph, command_buffer);

  EXPECT_EQ(1, log.size());
  EXPECT_EQ("copy_buffer(src_buffer=0x1, dst_buffer=0x2" + endl() +
                " - region(src_offset=0, dst_offset=0, size=64)" + endl() + ")",
            log[0]);
}

/**
 * Test that a pipeline barrier between a buffer-to-image copy and a compute dispatch
 * has the correct srcAccessMask.
 *
 * This validates that srcAccessMask is properly updated when adjusting an existing
 * barrier in add_image_barrier(), preventing WRITE_AFTER_WRITE hazards.
 *
 * Reproduces the issue seen with VKTexturePool where a pool texture written by
 * a staging buffer upload is subsequently read by a compute shader.
 */
TEST_F(VKRenderGraphTestTransfer, copy_buffer_to_image_dispatch_read_aliased_image)
{
  VKTrackedHandle<VkBuffer> buffer(1u);
  VkHandle<VkImage> image(2u);
  VkHandle<VkPipeline> pipeline(3u);
  VkHandle<VkPipelineLayout> pipeline_layout(4u);
  VkHandle<VkDescriptorSet> descriptor_set(5u);

  buffer.set_resource_handle(resources.add_buffer(buffer));
  resources.add_aliased_image(image, false);

  VKCopyBufferToImageNode::CreateInfo copy_buffer_to_image = {};
  copy_buffer_to_image.node_data.src_buffer = buffer;
  copy_buffer_to_image.node_data.dst_image = image;
  copy_buffer_to_image.node_data.region.imageExtent.width = 64;
  copy_buffer_to_image.node_data.region.imageExtent.height = 64;
  copy_buffer_to_image.node_data.region.imageExtent.depth = 1;
  copy_buffer_to_image.node_data.region.imageOffset.x = 0;
  copy_buffer_to_image.node_data.region.imageOffset.y = 0;
  copy_buffer_to_image.node_data.region.imageOffset.z = 0;
  copy_buffer_to_image.node_data.region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  copy_buffer_to_image.node_data.region.imageSubresource.mipLevel = 0;
  copy_buffer_to_image.node_data.region.imageSubresource.baseArrayLayer = 0;
  copy_buffer_to_image.node_data.region.imageSubresource.layerCount = 1;
  copy_buffer_to_image.vk_image_aspects = VK_IMAGE_ASPECT_COLOR_BIT;
  render_graph->add_node(copy_buffer_to_image);

  VKResourceAccessInfo access_info = {};
  access_info.images.append({image, VK_ACCESS_SHADER_READ_BIT, VK_IMAGE_ASPECT_COLOR_BIT, {}});
  VKDispatchNode::CreateInfo dispatch_info(access_info);
  dispatch_info.dispatch_node.pipeline_data.vk_pipeline = pipeline;
  dispatch_info.dispatch_node.pipeline_data.vk_pipeline_layout = pipeline_layout;
  dispatch_info.dispatch_node.pipeline_data.vk_descriptor_set = descriptor_set;
  dispatch_info.dispatch_node.group_count_x = 1;
  dispatch_info.dispatch_node.group_count_y = 1;
  dispatch_info.dispatch_node.group_count_z = 1;
  render_graph->add_node(dispatch_info);

  submit(render_graph, command_buffer);

  EXPECT_EQ(6, log.size());
  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT" +
          endl() +
          " - image_barrier(src_access_mask=VK_ACCESS_MEMORY_READ_BIT, "
          "VK_ACCESS_MEMORY_WRITE_BIT, "
          "dst_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "old_layout=VK_IMAGE_LAYOUT_UNDEFINED, new_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, "
          "image=0x2, subresource_range=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, base_mip_level=0, level_count=4294967295, "
          "base_array_layer=0, layer_count=4294967295  )" +
          endl() + ")",
      log[0]);
  EXPECT_EQ(
      "copy_buffer_to_image(src_buffer=0x1, dst_image=0x2, "
      "src_image_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL" +
          endl() +
          " - region(buffer_offset=0, buffer_row_length=0, buffer_image_height=0, "
          "image_subresource=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, mip_level=0, base_array_layer=0, "
          "layer_count=1  , image_offset=" +
          endl() + "    x=0, y=0, z=0  , image_extent=" + endl() +
          "    width=64, height=64, depth=1  )" + endl() + ")",
      log[1]);
  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT" +
          endl() +
          " - image_barrier(src_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "dst_access_mask=VK_ACCESS_SHADER_READ_BIT, "
          "old_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, "
          "new_layout=VK_IMAGE_LAYOUT_GENERAL, image=0x2, subresource_range=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, base_mip_level=0, level_count=4294967295, "
          "base_array_layer=0, layer_count=4294967295  )" +
          endl() + ")",
      log[2]);
  EXPECT_EQ("bind_pipeline(pipeline_bind_point=VK_PIPELINE_BIND_POINT_COMPUTE, pipeline=0x3)",
            log[3]);
  EXPECT_EQ(
      "bind_descriptor_sets(pipeline_bind_point=VK_PIPELINE_BIND_POINT_COMPUTE, layout=0x4, "
      "p_descriptor_sets=0x5)",
      log[4]);
  EXPECT_EQ("dispatch(group_count_x=1, group_count_y=1, group_count_z=1)", log[5]);
}

/**
 * Model the VKTexturePool release/re-acquire cycle with a synchronization node.
 *
 * When a pooled texture is released, `VKTexturePool::release_texture()` adds a synchronization
 * node that re-arms the aliased initial state ({MEMORY_READ|MEMORY_WRITE, ALL_COMMANDS}) for its
 * VkImage. The backing memory may be reused by another image before the texture is re-acquired.
 * The re-armed state ensures the next write to the reused memory synchronizes against every prior
 * access to the aliased memory, avoiding WRITE_AFTER_READ/WRITE_AFTER_WRITE hazards (#161990).
 */
TEST_F(VKRenderGraphTestTransfer, copy_buffer_to_image_synchronization_aliased_image_reuse)
{
  VKTrackedHandle<VkBuffer> buffer(1u);
  VkHandle<VkImage> image(2u);

  buffer.set_resource_handle(resources.add_buffer(buffer));
  resources.add_aliased_image(image, false);

  VKCopyBufferToImageNode::CreateInfo copy_buffer_to_image = {};
  copy_buffer_to_image.node_data.src_buffer = buffer;
  copy_buffer_to_image.node_data.dst_image = image;
  copy_buffer_to_image.node_data.region.imageExtent.width = 64;
  copy_buffer_to_image.node_data.region.imageExtent.height = 64;
  copy_buffer_to_image.node_data.region.imageExtent.depth = 1;
  copy_buffer_to_image.node_data.region.imageOffset.x = 0;
  copy_buffer_to_image.node_data.region.imageOffset.y = 0;
  copy_buffer_to_image.node_data.region.imageOffset.z = 0;
  copy_buffer_to_image.node_data.region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  copy_buffer_to_image.node_data.region.imageSubresource.mipLevel = 0;
  copy_buffer_to_image.node_data.region.imageSubresource.baseArrayLayer = 0;
  copy_buffer_to_image.node_data.region.imageSubresource.layerCount = 1;
  copy_buffer_to_image.vk_image_aspects = VK_IMAGE_ASPECT_COLOR_BIT;
  render_graph->add_node(copy_buffer_to_image);

  /* Synchronization node added by VKTexturePool::release_texture(). */
  VKSynchronizationNode::CreateInfo synchronization = {};
  synchronization.vk_image = image;
  synchronization.vk_image_layout = VK_IMAGE_LAYOUT_GENERAL;
  synchronization.vk_image_aspect = VK_IMAGE_ASPECT_COLOR_BIT;
  synchronization.vk_access_flags = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
  render_graph->add_node(synchronization);

  /* Second write after the texture has been released and re-acquired. */
  render_graph->add_node(copy_buffer_to_image);

  submit(render_graph, command_buffer);

  EXPECT_EQ(5, log.size());
  /* First write: synchronizes against the aliased initial state. */
  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT" +
          endl() +
          " - image_barrier(src_access_mask=VK_ACCESS_MEMORY_READ_BIT, "
          "VK_ACCESS_MEMORY_WRITE_BIT, "
          "dst_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "old_layout=VK_IMAGE_LAYOUT_UNDEFINED, new_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, "
          "image=0x2, subresource_range=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, base_mip_level=0, level_count=4294967295, "
          "base_array_layer=0, layer_count=4294967295  )" +
          endl() + ")",
      log[0]);
  EXPECT_EQ(
      "copy_buffer_to_image(src_buffer=0x1, dst_image=0x2, "
      "src_image_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL" +
          endl() +
          " - region(buffer_offset=0, buffer_row_length=0, buffer_image_height=0, "
          "image_subresource=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, mip_level=0, base_array_layer=0, "
          "layer_count=1  , image_offset=" +
          endl() + "    x=0, y=0, z=0  , image_extent=" + endl() +
          "    width=64, height=64, depth=1  )" + endl() + ")",
      log[1]);
  /* Synchronization node at release: waits for the first write and re-arms the aliased state. */
  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT" +
          endl() +
          " - image_barrier(src_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "dst_access_mask=VK_ACCESS_MEMORY_READ_BIT, "
          "VK_ACCESS_MEMORY_WRITE_BIT, "
          "old_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, "
          "new_layout=VK_IMAGE_LAYOUT_GENERAL, image=0x2, subresource_range=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, base_mip_level=0, level_count=4294967295, "
          "base_array_layer=0, layer_count=4294967295  )" +
          endl() + ")",
      log[2]);
  /* Second write: must synchronize against all prior accesses to the aliased memory. */
  EXPECT_EQ(
      "pipeline_barrier(src_stage_mask=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, "
      "dst_stage_mask=VK_PIPELINE_STAGE_TRANSFER_BIT" +
          endl() +
          " - image_barrier(src_access_mask=VK_ACCESS_MEMORY_READ_BIT, "
          "VK_ACCESS_MEMORY_WRITE_BIT, "
          "dst_access_mask=VK_ACCESS_TRANSFER_WRITE_BIT, "
          "old_layout=VK_IMAGE_LAYOUT_GENERAL, new_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, "
          "image=0x2, subresource_range=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, base_mip_level=0, level_count=4294967295, "
          "base_array_layer=0, layer_count=4294967295  )" +
          endl() + ")",
      log[3]);
  EXPECT_EQ(
      "copy_buffer_to_image(src_buffer=0x1, dst_image=0x2, "
      "src_image_layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL" +
          endl() +
          " - region(buffer_offset=0, buffer_row_length=0, buffer_image_height=0, "
          "image_subresource=" +
          endl() +
          "    aspect_mask=VK_IMAGE_ASPECT_COLOR_BIT, mip_level=0, base_array_layer=0, "
          "layer_count=1  , image_offset=" +
          endl() + "    x=0, y=0, z=0  , image_extent=" + endl() +
          "    width=64, height=64, depth=1  )" + endl() + ")",
      log[4]);
}

/** Resource links must keep a later initial transfer after the synchronization point. */
TEST_F(VKRenderGraphTestTransfer, synchronize_readback_before_initial_transfer)
{
  VKTrackedHandle<VkBuffer> buffer(1u);
  buffer.set_resource_handle(resources.add_buffer(buffer));
  NodeHandle readback = render_graph->add_node(VKSynchronizeReadbackNode::CreateInfo{buffer});
  Span<VKRenderGraphBuffer> links = render_graph->linked_buffers(readback);
  ASSERT_EQ(1, links.size());
  EXPECT_EQ(buffer.get_resource_handle(), links[0].resource.handle);
  EXPECT_EQ(0, links[0].resource.stamp);
  EXPECT_EQ(VK_ACCESS_HOST_READ_BIT, links[0].vk_access_flags);
  EXPECT_EQ(1, resources.get_buffer(buffer.get_resource_handle()).stamp);
  NodeHandle fill = render_graph->add_node(VKFillBufferNode::CreateInfo{buffer, 1024, 42});
  NodeHandle final_readback = render_graph->add_node(
      VKSynchronizeReadbackNode::CreateInfo{buffer});
  VKScheduler scheduler;
  Span<NodeHandle> nodes = scheduler.select_nodes(*render_graph);
  ASSERT_EQ(3, nodes.size());
  EXPECT_EQ(readback, nodes[0]);
  EXPECT_EQ(fill, nodes[1]);
  EXPECT_EQ(final_readback, nodes[2]);
  submit(render_graph, command_buffer);
  ASSERT_EQ(3, log.size());
  EXPECT_EQ(host_read_barrier("0x1"), log[2]);
}

}  // namespace blender::gpu::render_graph
