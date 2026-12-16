/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#include "vk_shader_interface.hh"
#include "vk_backend.hh"
#include "vk_context.hh"
#include "vk_state_manager.hh"

namespace blender::gpu {

static VKBindType to_bind_type(shader::ShaderCreateInfo::Resource::BindType bind_type)
{
  switch (bind_type) {
    case shader::ShaderCreateInfo::Resource::BindType::UNIFORM_BUFFER:
      return VKBindType::UNIFORM_BUFFER;
    case shader::ShaderCreateInfo::Resource::BindType::STORAGE_BUFFER:
      return VKBindType::STORAGE_BUFFER;
    case shader::ShaderCreateInfo::Resource::BindType::SAMPLER:
      return VKBindType::SAMPLER;
    case shader::ShaderCreateInfo::Resource::BindType::IMAGE:
      return VKBindType::IMAGE;
    case shader::ShaderCreateInfo::Resource::BindType::ACCELERATION_STRUCTURE:
      return VKBindType::ACCELERATION_STRUCTURE;
    case shader::ShaderCreateInfo::Resource::BindType::BUFFER_BINDING_ARRAY:
      return VKBindType::BUFFER_BINDING_ARRAY;
  }
  BLI_assert_unreachable();
  return VKBindType::UNIFORM_BUFFER;
}

/* Synthetic ShaderInput names, not declared by any BSL shader. */
static constexpr StringRefNull PUSH_CONSTANTS_BUFFER_NAME = "push_constants_buffer";
static constexpr StringRefNull SUBPASS_FALLBACK_NAME = "gpu_subpass_img_0";

void VKShaderInterface::compute_resource_counts(InitContext &ctx)
{
  const shader::ShaderCreateInfo &info = ctx.info;
  using namespace blender::gpu::shader;

  attr_len_ = info.vertex_inputs_.size();
  uniform_len_ = push_constants_layout_.push_constants_get().size();
  constant_len_ = info.specialization_constants_.size();
  ssbo_len_ = 0;
  ubo_len_ = 0;
  tlas_len_ = 0;
  buffer_binding_array_len_ = 0;

  for (ShaderCreateInfo::Resource &res : ctx.all_resources) {
    switch (res.bind_type) {
      case ShaderCreateInfo::Resource::BindType::IMAGE:
      case ShaderCreateInfo::Resource::BindType::SAMPLER:
        uniform_len_++;
        break;
      case ShaderCreateInfo::Resource::BindType::UNIFORM_BUFFER:
        ubo_len_++;
        break;
      case ShaderCreateInfo::Resource::BindType::STORAGE_BUFFER:
        ssbo_len_++;
        break;
      case ShaderCreateInfo::Resource::BindType::ACCELERATION_STRUCTURE:
        tlas_len_++;
        break;
      case ShaderCreateInfo::Resource::BindType::BUFFER_BINDING_ARRAY:
        buffer_binding_array_len_++;
        break;
    }
  }

  const VKDevice &device = VKBackend::get().device;
  ctx.supports_local_read = device.extensions_get().dynamic_rendering_local_read;
  uniform_len_ += info.subpass_inputs_.size();

  /* Reserve 1 uniform buffer for push constants stored in a buffer. */
  size_t names_size = info.interface_names_size_;

  if (push_constants_layout_.has_buffer()) {
    ubo_len_++;
    names_size += PUSH_CONSTANTS_BUFFER_NAME.size() + 1;
  }
  names_size += info.subpass_inputs_.size() * (SUBPASS_FALLBACK_NAME.size() + 1);

  int32_t input_tot_len = attr_len_ + ubo_len_ + uniform_len_ + ssbo_len_ + constant_len_ +
                          tlas_len_ + buffer_binding_array_len_;
  inputs_ = MEM_new_array_zeroed<ShaderInput>(input_tot_len, __func__);
  ctx.input_ptr = inputs_;

  name_buffer_ = MEM_new_array_uninitialized<char>(names_size, "name_buffer");
  ctx.name_buffer_offset = 0;
}

void VKShaderInterface::populate_shader_inputs(InitContext &ctx)
{
  const shader::ShaderCreateInfo &info = ctx.info;
  using namespace blender::gpu::shader;

  /* Attributes */
  for (const ShaderCreateInfo::VertIn &attr : info.vertex_inputs_) {
    copy_input_name(ctx.input_ptr, attr.name, name_buffer_, ctx.name_buffer_offset);
    ctx.input_ptr->location = ctx.input_ptr->binding = attr.index;
    if (ctx.input_ptr->location != -1) {
      enabled_attr_mask_ |= (1 << ctx.input_ptr->location);
      attr_types_[ctx.input_ptr->location] = uint8_t(attr.type);
    }
    ctx.input_ptr++;
  }

  /* Uniform blocks */
  for (const ShaderCreateInfo::Resource &res : ctx.all_resources) {
    if (res.bind_type == ShaderCreateInfo::Resource::BindType::UNIFORM_BUFFER) {
      copy_input_name(ctx.input_ptr, res.uniformbuf.name, name_buffer_, ctx.name_buffer_offset);
      ctx.input_ptr->location = ctx.input_ptr->binding = res.slot;
      /* Skip slots that do not fit the UBO binding mask. */
      if (res.slot >= 0 && res.slot < GPU_UBO_TRACKING_MAX) {
        enabled_ubo_mask_ |= (1u << res.slot);
      }
      ctx.input_ptr++;
    }
  }

  /* Add the uniform buffer holding the push constants that don't fit regular push constants. */
  if (push_constants_layout_.has_buffer()) {
    copy_input_name(
        ctx.input_ptr, PUSH_CONSTANTS_BUFFER_NAME, name_buffer_, ctx.name_buffer_offset);
    ctx.input_ptr->location = ctx.input_ptr->binding = -1;
    ctx.input_ptr++;
  }

  /* Images, Samplers and buffers. */
  for (const ShaderCreateInfo::SubpassIn &subpass_in : info.subpass_inputs_) {
    copy_input_name(ctx.input_ptr, SUBPASS_FALLBACK_NAME, name_buffer_, ctx.name_buffer_offset);
    ctx.input_ptr->location = ctx.input_ptr->binding = subpass_in.index;
    ctx.input_ptr++;
  }

  for (const ShaderCreateInfo::Resource &res : ctx.all_resources) {
    if (res.bind_type == ShaderCreateInfo::Resource::BindType::SAMPLER) {
      copy_input_name(ctx.input_ptr, res.sampler.name, name_buffer_, ctx.name_buffer_offset);
      ctx.input_ptr->location = ctx.input_ptr->binding = res.slot;
      /* Skip slots that do not fit the texture binding mask. */
      if (res.slot >= 0 && res.slot < GPU_TEXTURE_TRACKING_MAX) {
        enabled_tex_mask_ |= (1ull << res.slot);
      }
      ctx.input_ptr++;
    }
    else if (res.bind_type == ShaderCreateInfo::Resource::BindType::IMAGE) {
      copy_input_name(ctx.input_ptr, res.image.name, name_buffer_, ctx.name_buffer_offset);
      ctx.input_ptr->location = ctx.input_ptr->binding = res.slot + BIND_SPACE_IMAGE_OFFSET;
      /* Skip slots that do not fit the image binding mask. */
      if (res.slot >= 0 && res.slot < GPU_IMAGE_SLOT_MAX) {
        enabled_ima_mask_ |= (1u << res.slot);
      }
      ctx.input_ptr++;
    }
  }

  set_image_formats_from_info(info);

  /* Push constants. */
  for (const VKPushConstants::Layout::PushConstant &entry :
       push_constants_layout_.push_constants_get())
  {
    copy_input_name(ctx.input_ptr, entry.name, name_buffer_, ctx.name_buffer_offset);
    ctx.input_ptr->location = entry.location;
    ctx.input_ptr->binding = -1;
    ctx.input_ptr++;
  }

  /* Storage buffers */
  for (const ShaderCreateInfo::Resource &res : ctx.all_resources) {
    if (res.bind_type == ShaderCreateInfo::Resource::BindType::STORAGE_BUFFER) {
      copy_input_name(ctx.input_ptr, res.storagebuf.name, name_buffer_, ctx.name_buffer_offset);
      ctx.input_ptr->location = ctx.input_ptr->binding = res.slot;
      /* Skip slots that do not fit the SSBO binding mask. */
      if (res.slot >= 0 && res.slot < GPU_SSBO_TRACKING_MAX) {
        enabled_ssbo_mask_ |= (1u << res.slot);
      }
      ctx.input_ptr++;
    }
  }

  for (const ShaderCreateInfo::Resource &res : info.geometry_resources_) {
    if (res.bind_type == ShaderCreateInfo::Resource::BindType::STORAGE_BUFFER) {
      ssbo_attr_mask_ |= (1 << res.slot);
    }
    else {
      BLI_assert_msg(0, "Resource type is not supported for Geometry frequency");
    }
  }

  /* Acceleration structures */
  for (const ShaderCreateInfo::Resource &res : ctx.all_resources) {
    if (res.bind_type == ShaderCreateInfo::Resource::BindType::ACCELERATION_STRUCTURE) {
      copy_input_name(
          ctx.input_ptr, res.acceleration_structure.name, name_buffer_, ctx.name_buffer_offset);
      ctx.input_ptr->location = ctx.input_ptr->binding = res.slot;
      /* Skip slots that do not fit the TLAS binding mask. */
      if (res.slot >= 0 && res.slot < GPU_TLAS_TRACKING_MAX) {
        enabled_tlas_mask_ |= (1u << res.slot);
      }
      ctx.input_ptr++;
    }
  }

  /* Buffer binding arrays */
  for (const ShaderCreateInfo::Resource &res : ctx.all_resources) {
    if (res.bind_type == ShaderCreateInfo::Resource::BindType::BUFFER_BINDING_ARRAY) {
      copy_input_name(
          ctx.input_ptr, res.buffer_binding_array.name, name_buffer_, ctx.name_buffer_offset);
      ctx.input_ptr->location = ctx.input_ptr->binding = res.slot;
      ctx.input_ptr++;
    }
  }

  /* Constants */
  int constant_id = 0;
  for (const SpecializationConstant &constant : info.specialization_constants_) {
    copy_input_name(ctx.input_ptr, constant.name, name_buffer_, ctx.name_buffer_offset);
    ctx.input_ptr->location = constant_id++;
    ctx.input_ptr++;
  }

  sort_inputs();
}

void VKShaderInterface::populate_builtins()
{
  for (int32_t u_int = 0; u_int < GPU_NUM_UNIFORMS; u_int++) {
    GPUUniformBuiltin u = static_cast<GPUUniformBuiltin>(u_int);
    const ShaderInput *uni = this->uniform_get(builtin_uniform_name(u));
    builtins_[u] = (uni != nullptr) ? uni->location : -1;
  }

  for (int32_t u_int = 0; u_int < GPU_NUM_UNIFORM_BLOCKS; u_int++) {
    GPUUniformBlockBuiltin u = static_cast<GPUUniformBlockBuiltin>(u_int);
    const ShaderInput *block = this->ubo_get(builtin_uniform_block_name(u));
    builtin_blocks_[u] = (block != nullptr) ? block->binding : -1;
  }
}

void VKShaderInterface::populate_resource_bindings(InitContext &ctx)
{
  const shader::ShaderCreateInfo &info = ctx.info;
  using namespace blender::gpu::shader;

  int32_t input_tot_len = attr_len_ + ubo_len_ + uniform_len_ + ssbo_len_ + constant_len_ +
                          tlas_len_ + buffer_binding_array_len_;
  const uint32_t resources_len = input_tot_len;

  init_descriptor_set_layout_info(
      info, resources_len, ctx.all_resources, push_constants_layout_.has_buffer());

  resource_bindings_ = Array<VKResourceBinding>(resources_len);
  resource_bindings_.fill({});

  uint32_t descriptor_set_location = 0;
  for (const ShaderCreateInfo::SubpassIn &subpass_in : info.subpass_inputs_) {
    const ShaderInput *input = ctx.supports_local_read ?
                                   texture_get(subpass_in.index) :
                                   shader_input_get(ShaderCreateInfo::Resource::BindType::SAMPLER,
                                                    subpass_in.index);
    BLI_assert(input);
    BLI_assert(SUBPASS_FALLBACK_NAME == input_name_get(input));
    descriptor_set_location_update(input,
                                   descriptor_set_location++,
                                   VKBindType::INPUT_ATTACHMENT,
                                   std::nullopt,
                                   VKImageViewArrayed::DONT_CARE);
  }
  for (ShaderCreateInfo::Resource &res : ctx.all_resources) {
    const ShaderInput *input = shader_input_get(res);
    BLI_assert(input);
    VKImageViewArrayed arrayed = VKImageViewArrayed::DONT_CARE;
    if (res.bind_type == ShaderCreateInfo::Resource::BindType::IMAGE) {
      arrayed = ELEM(res.image.type,
                     shader::ImageType::Float1DArray,
                     shader::ImageType::Float2DArray,
                     shader::ImageType::FloatCubeArray,
                     shader::ImageType::Int1DArray,
                     shader::ImageType::Int2DArray,
                     shader::ImageType::IntCubeArray,
                     shader::ImageType::Uint1DArray,
                     shader::ImageType::Uint2DArray,
                     shader::ImageType::UintCubeArray,
                     shader::ImageType::AtomicUint2DArray,
                     shader::ImageType::AtomicInt2DArray) ?
                    VKImageViewArrayed::ARRAYED :
                    VKImageViewArrayed::NOT_ARRAYED;
    }
    else if (res.bind_type == ShaderCreateInfo::Resource::BindType::SAMPLER) {
      arrayed = ELEM(res.sampler.type,
                     shader::ImageType::Float1DArray,
                     shader::ImageType::Float2DArray,
                     shader::ImageType::FloatCubeArray,
                     shader::ImageType::Int1DArray,
                     shader::ImageType::Int2DArray,
                     shader::ImageType::IntCubeArray,
                     shader::ImageType::Uint1DArray,
                     shader::ImageType::Uint2DArray,
                     shader::ImageType::UintCubeArray,
                     shader::ImageType::Shadow2DArray,
                     shader::ImageType::ShadowCubeArray,
                     shader::ImageType::Depth2DArray,
                     shader::ImageType::DepthCubeArray,
                     shader::ImageType::AtomicUint2DArray,
                     shader::ImageType::AtomicInt2DArray) ?
                    VKImageViewArrayed::ARRAYED :
                    VKImageViewArrayed::NOT_ARRAYED;
    }

    const VKBindType bind_type = to_bind_type(res.bind_type);
    descriptor_set_location_update(input, descriptor_set_location++, bind_type, res, arrayed);
  }

  /* The uniform buffer holding the buffer-stored push constants is the last binding of the
   * descriptor set; its binding location is the one used in the GLSL declaration. */
  if (push_constants_layout_.has_buffer()) {
    push_constants_layout_.descriptor_set_location_set(descriptor_set_location++);
  }
}

void VKShaderInterface::init(const shader::ShaderCreateInfo &info)
{
  InitContext ctx{info};

  shader_builtins_ = info.builtins_combined();

  /* Decide the storage of each push constant before any count or binding is computed. */
  push_constants_layout_.init(
      info, VKBackend::get().device.physical_device_properties_get().limits.maxPushConstantsSize);

  ctx.all_resources.extend(info.pass_resources_);
  ctx.all_resources.extend(info.batch_resources_);
  ctx.all_resources.extend(info.geometry_resources_);

  compute_resource_counts(ctx);
  populate_shader_inputs(ctx);
  populate_builtins();
  populate_resource_bindings(ctx);
}

static int32_t shader_input_index(const ShaderInput *shader_inputs,
                                  const ShaderInput *shader_input)
{
  int32_t index = (shader_input - shader_inputs);
  return index;
}

void VKShaderInterface::descriptor_set_location_update(
    const ShaderInput *shader_input,
    const VKDescriptorSet::Location location,
    const VKBindType bind_type,
    std::optional<const shader::ShaderCreateInfo::Resource> resource,
    VKImageViewArrayed arrayed)
{
  BLI_assert_msg(resource.has_value() ||
                     ELEM(bind_type, VKBindType::UNIFORM_BUFFER, VKBindType::INPUT_ATTACHMENT),
                 "Incorrect parameters, when no resource is given, it must be the uniform buffer "
                 "for storing push constants or input attachment for subpass inputs.");
  BLI_assert_msg(!resource.has_value() || to_bind_type(resource->bind_type) == bind_type,
                 "Incorrect parameter, bind types do not match.");

  const VKDevice &device = VKBackend::get().device;
  const bool supports_local_read = device.extensions_get().dynamic_rendering_local_read;

  int32_t index = shader_input_index(inputs_, shader_input);
  BLI_assert(resource_bindings_[index].binding == -1);

  VkAccessFlags vk_access_flags = VK_ACCESS_NONE;
  if (resource.has_value()) {
    switch (resource->bind_type) {
      case shader::ShaderCreateInfo::Resource::BindType::UNIFORM_BUFFER:
        vk_access_flags |= VK_ACCESS_UNIFORM_READ_BIT;
        break;

      case shader::ShaderCreateInfo::Resource::BindType::STORAGE_BUFFER:
        if (flag_is_set(resource->storagebuf.qualifiers, shader::Qualifier::read)) {
          vk_access_flags |= VK_ACCESS_SHADER_READ_BIT;
        }
        if (flag_is_set(resource->storagebuf.qualifiers, shader::Qualifier::write)) {
          vk_access_flags |= VK_ACCESS_SHADER_WRITE_BIT;
        }
        break;

      case shader::ShaderCreateInfo::Resource::BindType::IMAGE:
        if (flag_is_set(resource->image.qualifiers, shader::Qualifier::read)) {
          vk_access_flags |= VK_ACCESS_SHADER_READ_BIT;
        }
        if (flag_is_set(resource->image.qualifiers, shader::Qualifier::write)) {
          vk_access_flags |= VK_ACCESS_SHADER_WRITE_BIT;
        }
        break;

      case shader::ShaderCreateInfo::Resource::BindType::SAMPLER:
        vk_access_flags |= VK_ACCESS_SHADER_READ_BIT;
        break;

      case shader::ShaderCreateInfo::Resource::BindType::ACCELERATION_STRUCTURE:
        vk_access_flags |= VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        break;

      case shader::ShaderCreateInfo::Resource::BindType::BUFFER_BINDING_ARRAY:
        if (flag_is_set(resource->buffer_binding_array.qualifiers, shader::Qualifier::read)) {
          vk_access_flags |= VK_ACCESS_SHADER_READ_BIT;
        }
        if (flag_is_set(resource->buffer_binding_array.qualifiers, shader::Qualifier::write)) {
          vk_access_flags |= VK_ACCESS_SHADER_WRITE_BIT;
        }
        break;
    };
  }
  else if (bind_type == VKBindType::UNIFORM_BUFFER) {
    vk_access_flags |= VK_ACCESS_UNIFORM_READ_BIT;
  }
  else if (bind_type == VKBindType::INPUT_ATTACHMENT) {
    /* With local read it is a real input attachment, otherwise it is emulated by sampling the
     * attachment after ending the rendering scope. */
    vk_access_flags |= supports_local_read ? VK_ACCESS_INPUT_ATTACHMENT_READ_BIT :
                                             VK_ACCESS_SHADER_READ_BIT;
  }

  VKResourceBinding &resource_binding = resource_bindings_[index];
  resource_binding.bind_type = bind_type;
  resource_binding.binding = shader_input->binding;
  resource_binding.location = location;
  resource_binding.arrayed = arrayed;
  resource_binding.access_mask = vk_access_flags;
}

const VKResourceBinding &VKShaderInterface::resource_binding_info(
    const ShaderInput *shader_input) const
{
  int32_t index = shader_input_index(inputs_, shader_input);
  return resource_bindings_[index];
}

VKDescriptorSet::Location VKShaderInterface::descriptor_set_location(
    const shader::ShaderCreateInfo::Resource &resource) const
{
  const ShaderInput *shader_input = shader_input_get(resource);
  BLI_assert(shader_input);
  return resource_binding_info(shader_input).location;
}

std::optional<VKDescriptorSet::Location> VKShaderInterface::descriptor_set_location(
    const shader::ShaderCreateInfo::Resource::BindType &bind_type, int binding) const
{
  const ShaderInput *shader_input = shader_input_get(bind_type, binding);
  if (shader_input == nullptr) {
    return std::nullopt;
  }
  const VKResourceBinding &resource_binding = resource_binding_info(shader_input);
  if (resource_binding.bind_type != to_bind_type(bind_type)) {
    return std::nullopt;
  }
  return resource_binding.location;
}

const ShaderInput *VKShaderInterface::shader_input_get(
    const shader::ShaderCreateInfo::Resource &resource) const
{
  return shader_input_get(resource.bind_type, resource.slot);
}

const ShaderInput *VKShaderInterface::shader_input_get(
    const shader::ShaderCreateInfo::Resource::BindType &bind_type, int binding) const
{
  switch (bind_type) {
    case shader::ShaderCreateInfo::Resource::BindType::IMAGE:
      /* Not really nice, but the binding namespace between OpenGL and Vulkan don't match. To fix
       * this we need to check if one of both cases return a binding.
       */
      return texture_get((binding >= BIND_SPACE_IMAGE_OFFSET) ? binding :
                                                                binding + BIND_SPACE_IMAGE_OFFSET);
    case shader::ShaderCreateInfo::Resource::BindType::SAMPLER:
      return texture_get(binding);
    case shader::ShaderCreateInfo::Resource::BindType::STORAGE_BUFFER:
      return ssbo_get(binding);
    case shader::ShaderCreateInfo::Resource::BindType::ACCELERATION_STRUCTURE:
      return tlas_get(binding);
    case shader::ShaderCreateInfo::Resource::BindType::BUFFER_BINDING_ARRAY:
      return buffer_binding_array_get(binding);
    case shader::ShaderCreateInfo::Resource::BindType::UNIFORM_BUFFER:
      return ubo_get(binding);
  }
  return nullptr;
}

void VKShaderInterface::init_descriptor_set_layout_info(
    const shader::ShaderCreateInfo &info,
    int64_t resources_len,
    Span<shader::ShaderCreateInfo::Resource> all_resources,
    bool has_push_constants_buffer)
{
  BLI_assert(descriptor_set_layout_info_.bindings.is_empty());
  const VKExtensions &extensions = VKBackend::get().device.extensions_get();
  const bool supports_local_read = extensions.dynamic_rendering_local_read;

  descriptor_set_layout_info_.bindings.reserve(resources_len);
  if (!(info.compute_source_.is_empty() && info.compute_source_generated.empty())) {
    descriptor_set_layout_info_.vk_shader_stage_flags = VK_SHADER_STAGE_COMPUTE_BIT;
  }
  else if (supports_local_read && !info.subpass_inputs_.is_empty()) {
    /* Input attachments can only be used in the fragment shader stage. */
    descriptor_set_layout_info_.vk_shader_stage_flags = VK_SHADER_STAGE_FRAGMENT_BIT;
  }
  else {
    descriptor_set_layout_info_.vk_shader_stage_flags = VK_SHADER_STAGE_ALL_GRAPHICS;
  }
  /* Subpass inputs are the first bindings of the descriptor set layout. The binding index is
   * therefore the position within #info.subpass_inputs_. */
  descriptor_set_layout_info_.bindings.append_n_times(
      supports_local_read ? VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT :
                            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
      info.subpass_inputs_.size());
  for (const shader::ShaderCreateInfo::Resource &res : all_resources) {
    descriptor_set_layout_info_.bindings.append(to_vk_descriptor_type(res));
  }
  if (has_push_constants_buffer) {
    descriptor_set_layout_info_.bindings.append(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
  }
}

}  // namespace blender::gpu
