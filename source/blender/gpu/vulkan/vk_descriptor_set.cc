/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#include "vk_descriptor_set.hh"
#include "vk_binding_array.hh"
#include "vk_buffer.hh"
#include "vk_index_buffer.hh"
#include "vk_ray_tracing.hh"
#include "vk_shader.hh"
#include "vk_shader_interface.hh"
#include "vk_state_manager.hh"
#include "vk_storage_buffer.hh"
#include "vk_texture.hh"
#include "vk_vertex_buffer.hh"

#include "CLG_log.h"

namespace blender::gpu {

static CLG_LogRef LOG = {"gpu.vulkan"};

void VKDescriptorSetTracker::update_descriptor_set(VKContext &context,
                                                   render_graph::VKResourceAccessInfo &access_info,
                                                   render_graph::VKPipelineData &r_pipeline_data)
{
  VKShader &shader = *unwrap(context.shader);
  VKStateManager &state_manager = context.state_manager_get();

  /* Need to know the exact buffer and offset when shader uses an uniform buffer to store push
   * constants. */
  VKBufferWithOffset push_constants_buffer = {};
  /* Bind uniform push constants to descriptor set. */
  if (shader.push_constants.layout_get().has_buffer()) {
    push_constants_buffer = shader.push_constants.update_uniform_buffer(context);
  }

  update_resource_access_info(context, access_info, push_constants_buffer);

  /* Can we reuse previous descriptor set. */
  const VkDescriptorSetLayout shader_descriptor_set_layout = shader.vk_descriptor_set_layout_get();
  if (!state_manager.is_dirty && vk_descriptor_set_layout_ == shader_descriptor_set_layout &&
      !shader.push_constants.layout_get().has_buffer())
  {
    r_pipeline_data.vk_descriptor_set = descriptor_sets.vk_descriptor_set;
    return;
  }
  vk_descriptor_set_layout_ = shader_descriptor_set_layout;
  state_manager.is_dirty = false;

  VKDevice &device = VKBackend::get().device;
  VkDescriptorSetLayout vk_descriptor_set_layout = shader.vk_descriptor_set_layout_get();
  descriptor_sets.allocate_new_descriptor_set(
      device, context, shader, vk_descriptor_set_layout, r_pipeline_data);
  descriptor_sets.bind_shader_resources(device, state_manager, shader, push_constants_buffer);
}

/* -------------------------------------------------------------------- */
/** \name Update resource access info
 * \{ */

void VKDescriptorSetTracker::update_resource_access_info_binding_uniform_buffer(
    const VKStateManager &state_manager,
    const VKResourceBinding &resource_binding,
    render_graph::VKResourceAccessInfo &access_info)
{
  VKUniformBuffer &uniform_buffer = *state_manager.uniform_buffers_.get(resource_binding.binding);
  uniform_buffer.ensure_updated();
  access_info.buffers.append({uniform_buffer.resource(), resource_binding.access_mask});
}

void VKDescriptorSetTracker::update_resource_access_info_binding_storage_buffer(
    const VKStateManager &state_manager,
    const VKResourceBinding &resource_binding,
    render_graph::VKResourceAccessInfo &access_info)
{
  const BindSpaceStorageBuffers::Elem &elem = state_manager.storage_buffers_.get(
      resource_binding.binding);
  VKResourceWithHandle<VkBuffer> resource = {0};
  switch (elem.resource_type) {
    case BindSpaceStorageBuffers::Type::IndexBuffer: {
      VKIndexBuffer *index_buffer = static_cast<VKIndexBuffer *>(elem.resource);
      index_buffer->ensure_updated();
      resource = index_buffer->resource();
      break;
    }
    case BindSpaceStorageBuffers::Type::VertexBuffer: {
      VKVertexBuffer *vertex_buffer = static_cast<VKVertexBuffer *>(elem.resource);
      vertex_buffer->ensure_updated();
      resource = vertex_buffer->resource();
      break;
    }
    case BindSpaceStorageBuffers::Type::UniformBuffer: {
      VKUniformBuffer *uniform_buffer = static_cast<VKUniformBuffer *>(elem.resource);
      uniform_buffer->ensure_updated();
      resource = uniform_buffer->resource();
      break;
    }
    case BindSpaceStorageBuffers::Type::StorageBuffer: {
      VKStorageBuffer *storage_buffer = static_cast<VKStorageBuffer *>(elem.resource);
      storage_buffer->ensure_allocated();
      resource = storage_buffer->resource();
      break;
    }
    case BindSpaceStorageBuffers::Type::Buffer: {
      VKBuffer *buffer = static_cast<VKBuffer *>(elem.resource);
      resource = buffer->resource();
      break;
    }
    case BindSpaceStorageBuffers::Type::Unused: {
      BLI_assert_unreachable();
    }
  }
  if (resource.vk_handle != VK_NULL_HANDLE) {
    access_info.buffers.append({resource.resource_handle, resource_binding.access_mask});
  }
}

void VKDescriptorSetTracker::update_resource_access_info_binding_buffer_binding_array(
    const VKStateManager &state_manager,
    const VKResourceBinding &resource_binding,
    render_graph::VKResourceAccessInfo &access_info)
{
  const VKBufferBindingArray *buffer_binding_array = state_manager.buffer_binding_arrays_.get(
      resource_binding.binding);
  if (!buffer_binding_array) {
    return;
  }

  auto track_buffer = [&](const BufferBindingArray::Buffer &buffer, VkAccessFlags access_mask) {
    VKResourceWithHandle<VkBuffer> resource =
        VKBufferBindingArray::buffer_info_get(buffer).resource;
    if (resource.vk_handle != VK_NULL_HANDLE) {
      access_info.buffers.append({resource.resource_handle, access_mask});
    }
  };

  /* The resource_binding.access_mask refers to the array contents.
   * The array itself is always read-only. */
  track_buffer(buffer_binding_array->storage_buffer, VK_ACCESS_SHADER_READ_BIT);
  for (const BufferBindingArray::Buffer &buffer : buffer_binding_array->buffers()) {
    track_buffer(buffer, resource_binding.access_mask);
  }
}

void VKDescriptorSetTracker::update_resource_access_info_binding_sampler(
    const VKStateManager &state_manager,
    const VKResourceBinding &resource_binding,
    render_graph::VKResourceAccessInfo &access_info)
{
  const BindSpaceTextures::Elem *elem_ptr = state_manager.textures_.get(resource_binding.binding);
  if (!elem_ptr || elem_ptr->resource == nullptr) {
    /* Unbound resource. */
    if (bool(G.debug & G_DEBUG_GPU)) {
      VKContext &context = *VKContext::get();
      const VKShader &shader = *static_cast<const VKShader *>(context.shader);
      const VKShaderInterface &interface = shader.interface_get();
      const ShaderInput &shader_input = *interface.texture_get(resource_binding.binding);
      CLOG_ERROR(&LOG,
                 "Missing Texture bind at slot %d : %s > %s",
                 shader_input.binding,
                 shader.name_get().c_str(),
                 interface.input_name_get(&shader_input));
    }
    return;
  }
  const BindSpaceTextures::Elem &elem = *elem_ptr;
  switch (elem.resource_type) {
    case BindSpaceTextures::Type::VertexBuffer: {
      VKVertexBuffer &vertex_buffer = *static_cast<VKVertexBuffer *>(elem.resource);
      vertex_buffer.ensure_updated();
      access_info.buffers.append({vertex_buffer.resource(), resource_binding.access_mask});
      break;
    }
    case BindSpaceTextures::Type::Texture: {
      VKTexture *texture = static_cast<VKTexture *>(elem.resource);
      if (texture->type_ == GPU_TEXTURE_BUFFER) {
        VKVertexBuffer &vertex_buffer = *texture->source_buffer_;
        vertex_buffer.ensure_updated();
        access_info.buffers.append({vertex_buffer.resource(), resource_binding.access_mask});
      }
      else {
        VKSubImageRange subimage = {};
        if (texture->is_texture_view()) {
          IndexRange layer_range = texture->layer_range();
          IndexRange mipmap_range = texture->mip_map_range();
          subimage = {uint32_t(mipmap_range.start()),
                      uint32_t(mipmap_range.size()),
                      uint32_t(layer_range.start()),
                      uint32_t(layer_range.size())};
        }
        access_info.images.append({texture->vk_image_handle(),
                                   resource_binding.access_mask,
                                   to_vk_image_aspect_flag_bits(texture->device_format_get()),
                                   subimage});
      }
      break;
    }
    case BindSpaceTextures::Type::Unused: {
      BLI_assert_unreachable();
    }
  }
}

void VKDescriptorSetTracker::update_resource_access_info_binding_image(
    const VKStateManager &state_manager,
    const VKResourceBinding &resource_binding,
    render_graph::VKResourceAccessInfo &access_info)
{
  VKTexture &texture = *state_manager.images_.get(resource_binding.binding);
  VKSubImageRange subimage = {};
  if (texture.is_texture_view()) {
    IndexRange layer_range = texture.layer_range();
    IndexRange mipmap_range = texture.mip_map_range();
    subimage = {uint32_t(mipmap_range.start()),
                uint32_t(mipmap_range.size()),
                uint32_t(layer_range.start()),
                uint32_t(layer_range.size())};
  }
  access_info.images.append({texture.vk_image_handle(),
                             resource_binding.access_mask,
                             to_vk_image_aspect_flag_bits(texture.device_format_get()),
                             subimage});
}

void VKDescriptorSetTracker::update_resource_access_info_binding_acceleration_structure(
    const VKStateManager &state_manager,
    const VKResourceBinding &resource_binding,
    render_graph::VKResourceAccessInfo &access_info)
{
  const VKTopLevelAS *tlas = state_manager.acceleration_structures_.get(resource_binding.binding);
  if (tlas != nullptr) {
    access_info.buffers.append({tlas->vk_buffer(), resource_binding.access_mask});
  }
}

void VKDescriptorSetTracker::update_resource_access_info_binding_input_attachment(
    const VKStateManager &state_manager,
    const VKResourceBinding &resource_binding,
    render_graph::VKResourceAccessInfo &access_info)
{
  const VKDevice &device = VKBackend::get().device;
  VKTexture *texture = nullptr;
  if (device.extensions_get().dynamic_rendering_local_read) {
    /* Bound by #VKFrameBuffer::subpass_transition_impl, so it is in #images_. */
    texture = state_manager.images_.get(resource_binding.binding);
  }
  else {
    texture = static_cast<VKTexture *>(
        state_manager.textures_.get(resource_binding.binding)->resource);
  }

  BLI_assert(texture);
  VkImage vk_image = texture->vk_image_handle();
  if (vk_image != VK_NULL_HANDLE) {
    VKSubImageRange subimage = {};
    if (texture->is_texture_view()) {
      IndexRange layer_range = texture->layer_range();
      IndexRange mipmap_range = texture->mip_map_range();
      subimage = {uint32_t(mipmap_range.start()),
                  uint32_t(mipmap_range.size()),
                  uint32_t(layer_range.start()),
                  uint32_t(layer_range.size())};
    }

    access_info.images.append({texture->vk_image_handle(),
                               resource_binding.access_mask,
                               to_vk_image_aspect_flag_bits(texture->device_format_get()),
                               subimage});
  }
}

void VKDescriptorSetTracker::update_resource_access_info_binding(
    const VKStateManager &state_manager,
    const VKResourceBinding &resource_binding,
    render_graph::VKResourceAccessInfo &access_info)
{
  switch (resource_binding.bind_type) {
    case VKBindType::UNIFORM_BUFFER: {
      update_resource_access_info_binding_uniform_buffer(
          state_manager, resource_binding, access_info);
      break;
    }

    case VKBindType::STORAGE_BUFFER: {
      update_resource_access_info_binding_storage_buffer(
          state_manager, resource_binding, access_info);
      break;
    }

    case VKBindType::BUFFER_BINDING_ARRAY: {
      update_resource_access_info_binding_buffer_binding_array(
          state_manager, resource_binding, access_info);
      break;
    }

    case VKBindType::SAMPLER: {
      update_resource_access_info_binding_sampler(state_manager, resource_binding, access_info);
      break;
    }

    case VKBindType::IMAGE: {
      update_resource_access_info_binding_image(state_manager, resource_binding, access_info);
      break;
    }

    case VKBindType::ACCELERATION_STRUCTURE: {
      update_resource_access_info_binding_acceleration_structure(
          state_manager, resource_binding, access_info);
      break;
    }

    case VKBindType::INPUT_ATTACHMENT: {
      update_resource_access_info_binding_input_attachment(
          state_manager, resource_binding, access_info);
      break;
    }
  }
}

void VKDescriptorSetTracker::update_resource_access_info(
    VKContext &context,
    render_graph::VKResourceAccessInfo &access_info,
    const VKBufferWithOffset &push_constants_buffer)
{
  VKShader &shader = *unwrap(context.shader);
  VKStateManager &state_manager = context.state_manager_get();
  const VKShaderInterface &shader_interface = shader.interface_get();

  for (const VKResourceBinding &resource_binding : shader_interface.resource_bindings_get()) {
    if (resource_binding.binding == -1) {
      continue;
    }
    update_resource_access_info_binding(state_manager, resource_binding, access_info);
  }

  /* Bind uniform push constants to descriptor set. */
  if (shader.push_constants.layout_get().has_buffer() &&
      push_constants_buffer.buffer != VK_NULL_HANDLE)
  {
    access_info.buffers.append({push_constants_buffer.buffer, VK_ACCESS_UNIFORM_READ_BIT});
  }
}

/** \} */

void VKDescriptorSetTracker::upload_descriptor_sets()
{
  descriptor_sets.upload_descriptor_sets();
  vk_descriptor_set_layout_ = VK_NULL_HANDLE;
}

/* -------------------------------------------------------------------- */
/** \name VKDescriptorSetUpdator
 * \{ */

void VKDescriptorSetUpdator::bind_image_resource(const VKStateManager &state_manager,
                                                 const VKResourceBinding &resource_binding)
{
  VKTexture &texture = *state_manager.images_.get(resource_binding.binding);
  const VKImageView &view = texture.image_view_get(resource_binding.arrayed,
                                                   VKImageViewFlags::NO_SWIZZLING |
                                                       VKImageViewFlags::FOR_STORAGE_IMAGE);
  bind_image(VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
             VK_NULL_HANDLE,
             view.vk_handle(),
             VK_IMAGE_LAYOUT_GENERAL,
             resource_binding.location);
}

void VKDescriptorSetUpdator::bind_texture_resource(const VKDevice &device,
                                                   const VKStateManager &state_manager,
                                                   const VKResourceBinding &resource_binding)
{
  const BindSpaceTextures::Elem *elem_ptr = state_manager.textures_.get(resource_binding.binding);
  if (!elem_ptr || elem_ptr->resource == nullptr) {
    /* Unbound resource. */
    return;
  }
  const BindSpaceTextures::Elem &elem = *elem_ptr;
  switch (elem.resource_type) {
    case BindSpaceTextures::Type::VertexBuffer: {
      VKVertexBuffer &vertex_buffer = *static_cast<VKVertexBuffer *>(elem.resource);
      bind_texel_buffer(vertex_buffer, resource_binding.location);
      break;
    }
    case BindSpaceTextures::Type::Texture: {
      VKTexture *texture = static_cast<VKTexture *>(elem.resource);
      if (texture->type_ == GPU_TEXTURE_BUFFER) {
        /* Texture buffers are no textures, but wrap around vertex buffers and need to be
         * bound as texel buffers. */
        /* TODO: Investigate if this can be improved in the API. */
        VKVertexBuffer &vertex_buffer = *texture->source_buffer_;
        bind_texel_buffer(vertex_buffer, resource_binding.location);
      }
      else {
        const VKSampler &sampler = device.samplers().get(elem.sampler);
        bind_image(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                   sampler.vk_handle(),
                   texture->image_view_get(resource_binding.arrayed, VKImageViewFlags::DEFAULT)
                       .vk_handle(),
                   VK_IMAGE_LAYOUT_GENERAL,
                   resource_binding.location);
      }
      break;
    }
    case BindSpaceTextures::Type::Unused: {
      BLI_assert_unreachable();
    }
  }
}

void VKDescriptorSetUpdator::bind_input_attachment_resource(
    const VKDevice &device,
    const VKStateManager &state_manager,
    const VKResourceBinding &resource_binding)
{
  const bool supports_local_read = device.extensions_get().dynamic_rendering_local_read;
  if (supports_local_read) {
    /* Bound by #VKFrameBuffer::subpass_transition_impl. */
    VKTexture *texture = state_manager.images_.get(resource_binding.binding);
    BLI_assert(texture);
    bind_image(VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT,
               VK_NULL_HANDLE,
               texture->image_view_get(resource_binding.arrayed, VKImageViewFlags::NO_SWIZZLING)
                   .vk_handle(),
               VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR,
               resource_binding.location);
  }
  else {
    const BindSpaceTextures::Elem *elem_ptr = state_manager.textures_.get(
        resource_binding.binding);
    if (!elem_ptr) {
      /* Unbound resource. */
      BLI_assert_unreachable();
      return;
    }
    const BindSpaceTextures::Elem &elem = *elem_ptr;
    VKTexture *texture = static_cast<VKTexture *>(elem.resource);
    BLI_assert(texture);
    BLI_assert(elem.resource_type == BindSpaceTextures::Type::Texture);
    const VKSampler &sampler = device.samplers().get(elem.sampler);
    bind_image(
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        sampler.vk_handle(),
        texture->image_view_get(resource_binding.arrayed, VKImageViewFlags::DEFAULT).vk_handle(),
        VK_IMAGE_LAYOUT_GENERAL,
        resource_binding.location);
  }
}

void VKDescriptorSetUpdator::bind_storage_buffer_resource(
    const VKStateManager &state_manager, const VKResourceBinding &resource_binding)
{
  const BindSpaceStorageBuffers::Elem &elem = state_manager.storage_buffers_.get(
      resource_binding.binding);
  VkBuffer vk_buffer = VK_NULL_HANDLE;
  VkDeviceSize vk_device_size = 0;
  switch (elem.resource_type) {
    case BindSpaceStorageBuffers::Type::IndexBuffer: {
      VKIndexBuffer *index_buffer = static_cast<VKIndexBuffer *>(elem.resource);
      vk_buffer = index_buffer->vk_handle();
      /* Using the allocated size of the buffer as conservative depth shader can read additional
       * bytes when there are an uneven number of indices. */
      vk_device_size = index_buffer->allocated_size_get() - elem.offset;
      break;
    }
    case BindSpaceStorageBuffers::Type::VertexBuffer: {
      VKVertexBuffer *vertex_buffer = static_cast<VKVertexBuffer *>(elem.resource);
      vk_buffer = vertex_buffer->vk_handle();
      vk_device_size = vertex_buffer->size_used_get() - elem.offset;
      break;
    }
    case BindSpaceStorageBuffers::Type::UniformBuffer: {
      VKUniformBuffer *uniform_buffer = static_cast<VKUniformBuffer *>(elem.resource);
      vk_buffer = uniform_buffer->vk_handle();
      vk_device_size = uniform_buffer->size_in_bytes() - elem.offset;
      break;
    }
    case BindSpaceStorageBuffers::Type::StorageBuffer: {
      VKStorageBuffer *storage_buffer = static_cast<VKStorageBuffer *>(elem.resource);
      vk_buffer = storage_buffer->vk_handle();
      vk_device_size = storage_buffer->usage_size_get();
      break;
    }
    case BindSpaceStorageBuffers::Type::Buffer: {
      VKBuffer *buffer = static_cast<VKBuffer *>(elem.resource);
      vk_buffer = buffer->vk_handle();
      vk_device_size = buffer->size_in_bytes() - elem.offset;
      break;
    }
    case BindSpaceStorageBuffers::Type::Unused: {
      BLI_assert_unreachable();
    }
  }

  bind_buffer(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
              vk_buffer,
              elem.offset,
              vk_device_size,
              resource_binding.location);
}

void VKDescriptorSetUpdator::bind_buffer_binding_array_resource(
    const VKStateManager &state_manager, const VKResourceBinding &resource_binding)
{
  const VKBufferBindingArray &buffer_binding_array = *state_manager.buffer_binding_arrays_.get(
      resource_binding.binding);
  VKStorageBuffer &storage_buffer = *unwrap(buffer_binding_array.storage_buffer);
  bind_buffer(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
              storage_buffer.vk_handle(),
              0,
              storage_buffer.usage_size_get(),
              resource_binding.location);
}

void VKDescriptorSetUpdator::bind_acceleration_structure_resource(
    const VKStateManager &state_manager, const VKResourceBinding &resource_binding)
{
  const VKTopLevelAS *tlas = state_manager.acceleration_structures_.get(resource_binding.binding);
  bind_acceleration_structure(VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,
                              tlas != nullptr ? tlas->vk_acceleration_structure() : VK_NULL_HANDLE,
                              resource_binding.location);
}

void VKDescriptorSetUpdator::bind_uniform_buffer_resource(
    const VKStateManager &state_manager, const VKResourceBinding &resource_binding)
{
  VKUniformBuffer &uniform_buffer = *state_manager.uniform_buffers_.get(resource_binding.binding);
  bind_buffer(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
              uniform_buffer.vk_handle(),
              0,
              uniform_buffer.size_in_bytes(),
              resource_binding.location);
}

void VKDescriptorSetUpdator::bind_push_constants(VKPushConstants &push_constants,
                                                 const VKBufferWithOffset &push_constants_buffer)
{
  const VKPushConstants::Layout &push_constants_layout = push_constants.layout_get();
  if (!push_constants_layout.has_buffer()) {
    return;
  }
  bind_buffer(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
              push_constants_buffer.buffer,
              push_constants_buffer.offset,
              push_constants_layout.size_in_bytes_buffer(),
              push_constants_layout.descriptor_set_location_get());
}

void VKDescriptorSetUpdator::bind_shader_resources(const VKDevice &device,
                                                   const VKStateManager &state_manager,
                                                   VKShader &shader,
                                                   const VKBufferWithOffset &push_constants_buffer)
{
  const VKShaderInterface &shader_interface = shader.interface_get();
  for (const VKResourceBinding &resource_binding : shader_interface.resource_bindings_get()) {
    if (resource_binding.binding == -1) {
      continue;
    }

    switch (resource_binding.bind_type) {
      case VKBindType::UNIFORM_BUFFER:
        bind_uniform_buffer_resource(state_manager, resource_binding);
        break;

      case VKBindType::STORAGE_BUFFER:
        bind_storage_buffer_resource(state_manager, resource_binding);
        break;

      case VKBindType::BUFFER_BINDING_ARRAY:
        bind_buffer_binding_array_resource(state_manager, resource_binding);
        break;

      case VKBindType::SAMPLER:
        bind_texture_resource(device, state_manager, resource_binding);
        break;

      case VKBindType::IMAGE:
        bind_image_resource(state_manager, resource_binding);
        break;

      case VKBindType::ACCELERATION_STRUCTURE:
        bind_acceleration_structure_resource(state_manager, resource_binding);
        break;

      case VKBindType::INPUT_ATTACHMENT:
        bind_input_attachment_resource(device, state_manager, resource_binding);
        break;
    }
  }

  /* Bind uniform push constants to descriptor set. */
  bind_push_constants(shader.push_constants, push_constants_buffer);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name VKDescriptorSetPoolUpdator
 * \{ */

void VKDescriptorSetPoolUpdator::allocate_new_descriptor_set(
    VKDevice &device,
    VKContext &context,
    VKShader &shader,
    VkDescriptorSetLayout vk_descriptor_set_layout,
    render_graph::VKPipelineData &r_pipeline_data)
{
  /* Use descriptor pools/sets. */
  vk_descriptor_set = device.descriptor_pools.allocate(context, vk_descriptor_set_layout);
  BLI_assert(vk_descriptor_set != VK_NULL_HANDLE);
  debug::object_label(vk_descriptor_set, shader.name_get());
  r_pipeline_data.vk_descriptor_set = vk_descriptor_set;
}

void VKDescriptorSetPoolUpdator::bind_buffer(VkDescriptorType vk_descriptor_type,
                                             VkBuffer vk_buffer,
                                             VkDeviceSize buffer_offset,
                                             VkDeviceSize size_in_bytes,
                                             VKDescriptorSet::Location location)
{
  if (vk_buffer == VK_NULL_HANDLE) {
    vk_descriptor_buffer_infos_.append({VK_NULL_HANDLE, 0, VK_WHOLE_SIZE});
  }
  else {
    vk_descriptor_buffer_infos_.append({vk_buffer, buffer_offset, size_in_bytes});
  }
  vk_write_descriptor_sets_.append({VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                    nullptr,
                                    vk_descriptor_set,
                                    location,
                                    0,
                                    1,
                                    vk_descriptor_type,
                                    nullptr,
                                    nullptr,
                                    nullptr});
}

void VKDescriptorSetPoolUpdator::bind_texel_buffer(VKVertexBuffer &vertex_buffer,
                                                   const VKDescriptorSet::Location location)
{
  vertex_buffer.ensure_buffer_view();
  vk_buffer_views_.append(vertex_buffer.vk_buffer_view_get());
  vk_write_descriptor_sets_.append({VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                    nullptr,
                                    vk_descriptor_set,
                                    location,
                                    0,
                                    1,
                                    VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,
                                    nullptr,
                                    nullptr,
                                    nullptr});
}

void VKDescriptorSetPoolUpdator::bind_image(VkDescriptorType vk_descriptor_type,
                                            VkSampler vk_sampler,
                                            VkImageView vk_image_view,
                                            VkImageLayout vk_image_layout,
                                            VKDescriptorSet::Location location)
{
  vk_descriptor_image_infos_.append({vk_sampler, vk_image_view, vk_image_layout});
  vk_write_descriptor_sets_.append({VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                    nullptr,
                                    vk_descriptor_set,
                                    location,
                                    0,
                                    1,
                                    vk_descriptor_type,
                                    nullptr,
                                    nullptr,
                                    nullptr});
}
void VKDescriptorSetPoolUpdator::bind_acceleration_structure(
    VkDescriptorType vk_descriptor_type,
    VkAccelerationStructureKHR vk_acceleration_structure,
    VKDescriptorSet::Location location)
{
  /* NOTE: These structures will be bound during upload_descriptor_sets, to ensure they have
   * correct device addresses. */
  vk_write_descriptor_sets_.append({VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                    nullptr,
                                    vk_descriptor_set,
                                    location,
                                    0,
                                    1,
                                    vk_descriptor_type,
                                    nullptr,
                                    nullptr,
                                    nullptr});
  vk_write_descriptor_sets_acceleration_structures_.append(
      {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR, nullptr, 1, nullptr});
  vk_acceleration_structures_.append(vk_acceleration_structure);
}

void VKDescriptorSetPoolUpdator::upload_descriptor_sets()
{
  if (vk_write_descriptor_sets_.is_empty()) {
    return;
  }

  /* Finalize pointers that could have changed due to reallocations. */
  int buffer_index = 0;
  int buffer_view_index = 0;
  int image_index = 0;
  int acceleration_structure_index = 0;
  for (VkWriteDescriptorSet &vk_write_descriptor_set : vk_write_descriptor_sets_) {
    switch (vk_write_descriptor_set.descriptorType) {
      case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
      case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
      case VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT:
        vk_write_descriptor_set.pImageInfo = &vk_descriptor_image_infos_[image_index++];
        break;

      case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
        vk_write_descriptor_set.pTexelBufferView = &vk_buffer_views_[buffer_view_index++];
        break;

      case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
      case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
        vk_write_descriptor_set.pBufferInfo = &vk_descriptor_buffer_infos_[buffer_index++];
        break;

      case VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR:
        vk_write_descriptor_sets_acceleration_structures_[acceleration_structure_index]
            .pAccelerationStructures = &vk_acceleration_structures_[acceleration_structure_index];
        vk_write_descriptor_set.pNext =
            &vk_write_descriptor_sets_acceleration_structures_[acceleration_structure_index++];
        break;

      default:
        BLI_assert_unreachable();
        break;
    }
  }

#if 0
  /* Uncomment this for rebalancing VKDescriptorPools::POOL_SIZE_* */
  {
    int storage_buffer_count = 0;
    int storage_image_count = 0;
    int combined_image_sampler_count = 0;
    int uniform_buffer_count = 0;
    int uniform_texel_buffer_count = 0;
    int input_attachment_count = 0;
    Set<VkDescriptorSet> descriptor_set_count;

    for (VkWriteDescriptorSet &vk_write_descriptor_set : vk_write_descriptor_sets_) {
      descriptor_set_count.add(vk_write_descriptor_set.dstSet);
      switch (vk_write_descriptor_set.descriptorType) {
        case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
          combined_image_sampler_count += 1;
          break;
        case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
          storage_image_count += 1;
          break;
        case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
          uniform_texel_buffer_count += 1;
          break;
        case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
          uniform_buffer_count += 1;
          break;
        case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
          storage_buffer_count += 1;
          break;
        case VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT:
          input_attachment_count += 1;
          break;
        default:
          BLI_assert_unreachable();
      }
    }
    std::cout << __func__ << ": "
              << "descriptor_set=" << descriptor_set_count.size()
              << ", combined_image_sampler=" << combined_image_sampler_count
              << ", storage_image=" << storage_image_count
              << ", uniform_texel_buffer=" << uniform_texel_buffer_count
              << ", uniform_buffer=" << uniform_buffer_count
              << ", storage_buffer=" << storage_buffer_count
              << ", input_attachment=" << input_attachment_count << "\n";
  }
#endif

  /* Update the descriptor set on the device. */
  const VKDevice &device = VKBackend::get().device;
  device.functions.vkUpdateDescriptorSets(device.vk_handle(),
                                          vk_write_descriptor_sets_.size(),
                                          vk_write_descriptor_sets_.data(),
                                          0,
                                          nullptr);

  vk_descriptor_image_infos_.clear();
  vk_descriptor_buffer_infos_.clear();
  vk_buffer_views_.clear();
  vk_acceleration_structures_.clear();
  vk_write_descriptor_sets_acceleration_structures_.clear();
  vk_write_descriptor_sets_.clear();
}

/** \} */

}  // namespace blender::gpu
