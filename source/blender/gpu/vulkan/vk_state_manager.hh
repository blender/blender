/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#pragma once

#include "gpu_shader_interface.hh"
#include "gpu_state_private.hh"

#include "BLI_array.hh"

#include "render_graph/vk_resource_access_info.hh"

namespace blender::gpu {
class VKTexture;
class VKUniformBuffer;
class VKVertexBuffer;
class VKStorageBuffer;
class VKIndexBuffer;
class VKContext;
class VKDescriptorSetTracker;
class VKTopLevelAS;
class VKBufferBindingArray;

/**
 * Offset when searching for bindings.
 *
 * When shaders combine images and samplers, the images have to be offset to find the correct
 * shader input. Both textures and images are stored in the uniform list and their ID can be
 * overlapping.
 */
static constexpr int BIND_SPACE_IMAGE_OFFSET = 512;

/** Bind space for a uniform buffers. */
class BindSpaceUniformBuffers {
 public:
  Vector<VKUniformBuffer *> bound_resources;

  void bind(VKUniformBuffer *resource, int binding)
  {
    if (bound_resources.size() <= binding) {
      bound_resources.resize(binding + 1, nullptr);
    }
    bound_resources[binding] = resource;
  }

  VKUniformBuffer *get(int binding) const
  {
    return bound_resources[binding];
  }

  uint16_t bound_mask_get() const
  {
    uint16_t mask = 0;
    for (int slot : IndexRange(bound_resources.size())) {
      /* Skip slots that do not fit the UBO binding mask. */
      if ((slot < GPU_UBO_TRACKING_MAX) && bound_resources[slot] != nullptr) {
        mask |= 1u << slot;
      }
    }
    return mask;
  }

  void unbind(void *resource)
  {
    for (int index : IndexRange(bound_resources.size())) {
      if (bound_resources[index] == resource) {
        bound_resources[index] = nullptr;
      }
    }
  }

  void unbind_all()
  {
    bound_resources.clear();
  }
};

/**
 * Bind space for image resources.
 */
template<int Offset> class BindSpaceImages {
 public:
  Vector<VKTexture *> bound_resources;

  void bind(VKTexture *resource,
            int binding,
            TextureWriteFormat format,
            StateManager *state_manager)
  {
    if (binding >= Offset) {
      binding -= Offset;
    }
    if (bound_resources.size() <= binding) {
      bound_resources.resize(binding + 1, nullptr);
    }
    bound_resources[binding] = resource;
    state_manager->image_formats[binding] = format;
  }

  VKTexture *get(int binding) const
  {
    if (binding >= Offset) {
      binding -= Offset;
    }
    return bound_resources[binding];
  }

  uint8_t bound_mask_get() const
  {
    uint8_t mask = 0;
    for (int slot : IndexRange(bound_resources.size())) {
      /* Skip slots that do not fit the image binding mask. */
      if ((slot < GPU_IMAGE_SLOT_MAX) && bound_resources[slot] != nullptr) {
        mask |= 1u << slot;
      }
    }
    return mask;
  }

  void unbind(void *resource, StateManager *state_manager)
  {
    for (int index : IndexRange(bound_resources.size())) {
      if (bound_resources[index] == resource) {
        bound_resources[index] = nullptr;
        state_manager->image_formats[index] = TextureWriteFormat::Invalid;
      }
    }
  }

  void unbind_all()
  {
    bound_resources.clear();
  }
};

/** Bind space for storage buffers. */
class BindSpaceStorageBuffers {
 public:
  enum class Type {
    Unused,
    UniformBuffer,
    VertexBuffer,
    IndexBuffer,
    StorageBuffer,
    Buffer,
  };
  struct Elem {
    Type resource_type;
    void *resource;
    VkDeviceSize offset;
  };
  Vector<Elem> bound_resources;

  void bind(Type resource_type, void *resource, int binding, VkDeviceSize offset)
  {
    if (bound_resources.size() <= binding) {
      bound_resources.resize(binding + 1, Elem{Type::Unused, nullptr, 0});
    }
    bound_resources[binding].resource_type = resource_type;
    bound_resources[binding].resource = resource;
    bound_resources[binding].offset = offset;
  }

  const Elem &get(int binding) const
  {
    return bound_resources[binding];
  }

  uint16_t bound_mask_get() const
  {
    uint16_t mask = 0;
    for (int slot : IndexRange(bound_resources.size())) {
      /* Skip slots that do not fit the SSBO binding mask. */
      if ((slot < GPU_SSBO_TRACKING_MAX) && bound_resources[slot].resource != nullptr) {
        mask |= 1u << slot;
      }
    }
    return mask;
  }

  void unbind(void *resource)
  {
    for (int index : IndexRange(bound_resources.size())) {
      if (bound_resources[index].resource == resource) {
        bound_resources[index].resource = nullptr;
        bound_resources[index].resource_type = Type::Unused;
        bound_resources[index].offset = 0u;
      }
    }
  }

  void unbind_all()
  {
    bound_resources.clear();
  }
};

/** Bind space for textures. */
class BindSpaceTextures {
 public:
  enum class Type {
    Unused,
    Texture,
    VertexBuffer,
  };
  struct Elem {
    Type resource_type;
    void *resource;
    GPUSamplerState sampler;
  };
  Vector<Elem> bound_resources;

  void bind(Type resource_type, void *resource, GPUSamplerState sampler, int binding)
  {
    if (bound_resources.size() <= binding) {
      bound_resources.resize(binding + 1, {});
    }
    bound_resources[binding].resource_type = resource_type;
    bound_resources[binding].resource = resource;
    bound_resources[binding].sampler = sampler;
  }

  const Elem *get(int binding) const
  {
    if (binding >= bound_resources.size()) {
      /* TODO: Check with @Jeroen-Bakker.
       * Could we ensure state_manager adds default initialized bindings for each ShaderInterface
       * resource? (See #142097). */
      return nullptr;
    }
    return &bound_resources[binding];
  }

  uint64_t bound_mask_get() const
  {
    uint64_t mask = 0;
    for (int slot : IndexRange(bound_resources.size())) {
      /* Skip slots that do not fit the texture binding mask. */
      if ((slot < GPU_TEXTURE_TRACKING_MAX) && bound_resources[slot].resource != nullptr) {
        mask |= 1ull << slot;
      }
    }
    return mask;
  }

  void unbind(void *resource)
  {
    for (int index : IndexRange(bound_resources.size())) {
      if (bound_resources[index].resource == resource) {
        bound_resources[index].resource = nullptr;
        bound_resources[index].resource_type = Type::Unused;
        bound_resources[index].sampler = GPUSamplerState::default_sampler();
      }
    }
  }

  void unbind_all()
  {
    bound_resources.clear();
  }
};

class BindSpaceTopLevelAS {
 public:
  Vector<VKTopLevelAS *> bound_resources;

  void bind(VKTopLevelAS *resource, int binding)
  {
    if (bound_resources.size() <= binding) {
      bound_resources.resize(binding + 1, nullptr);
    }
    bound_resources[binding] = resource;
  }

  VKTopLevelAS *get(int binding) const
  {
    if (binding >= bound_resources.size()) {
      return nullptr;
    }
    return bound_resources[binding];
  }

  uint16_t bound_mask_get() const
  {
    uint16_t mask = 0;
    for (int slot : IndexRange(bound_resources.size())) {
      /* Skip slots that do not fit the TLAS binding mask. */
      if ((slot < GPU_TLAS_TRACKING_MAX) && bound_resources[slot] != nullptr) {
        mask |= 1u << slot;
      }
    }
    return mask;
  }

  void unbind(void *resource)
  {
    for (int index : IndexRange(bound_resources.size())) {
      if (bound_resources[index] == resource) {
        bound_resources[index] = nullptr;
      }
    }
  }

  void unbind_all()
  {
    bound_resources.clear();
  }
};

/* Bind space for buffer binding arrays contents. */
class BindSpaceBufferBindingArrays {
 public:
  Vector<VKBufferBindingArray *> bound_resources;

  void bind(VKBufferBindingArray *resource, int binding)
  {
    if (bound_resources.size() <= binding) {
      bound_resources.resize(binding + 1, nullptr);
    }
    bound_resources[binding] = resource;
  }

  VKBufferBindingArray *get(int binding) const
  {
    if (binding >= bound_resources.size()) {
      return nullptr;
    }
    return bound_resources[binding];
  }

  void unbind(void *resource)
  {
    for (int index : IndexRange(bound_resources.size())) {
      if (bound_resources[index] == resource) {
        bound_resources[index] = nullptr;
      }
    }
  }

  void unbind_all()
  {
    bound_resources.clear();
  }
};

class VKStateManager : public StateManager {
  friend class VKDescriptorSetUpdator;
  friend class VKDescriptorSetTracker;

  BindSpaceTextures textures_;
  BindSpaceImages<BIND_SPACE_IMAGE_OFFSET> images_;
  BindSpaceUniformBuffers uniform_buffers_;
  BindSpaceStorageBuffers storage_buffers_;
  BindSpaceTopLevelAS acceleration_structures_;
  BindSpaceBufferBindingArrays buffer_binding_arrays_;

 public:
  bool is_dirty = false;

  /** Bitmask of UBO slots with a bound UBO, bit #slot set when the slot is bound. */
  uint16_t bound_ubo_mask_get() const
  {
    return uniform_buffers_.bound_mask_get();
  }

  /** Bitmask of SSBO slots with a bound SSBO, bit #slot set when the slot is bound. */
  uint16_t bound_ssbo_mask_get() const
  {
    return storage_buffers_.bound_mask_get();
  }

  /** Bitmask of texture slots with a bound texture, bit #slot set when the slot is bound. */
  uint64_t bound_texture_mask_get() const
  {
    return textures_.bound_mask_get();
  }

  /** Bitmask of image slots with a bound image, bit #slot set when the slot is bound. */
  uint8_t bound_image_mask_get() const
  {
    return images_.bound_mask_get();
  }

  /** Bitmask of TLAS slots with a bound TLAS, bit #slot set when the slot is bound. */
  uint16_t bound_tlas_mask_get() const
  {
    return acceleration_structures_.bound_mask_get();
  }

  void apply_state() override;
  void force_state() override;

  void issue_barrier(GPUBarrier barrier_bits) override;

  void texture_bind(Texture *texture, GPUSamplerState sampler, int binding) override;
  void texture_unbind(Texture *texture) override;
  void texture_unbind_all() override;

  void image_bind(Texture *texture, int binding) override;
  void image_unbind(Texture *texture) override;
  void image_unbind_all() override;

  void uniform_buffer_bind(VKUniformBuffer *uniform_buffer, int binding);
  void uniform_buffer_unbind(VKUniformBuffer *uniform_buffer);
  void uniform_buffer_unbind_all();

  void texel_buffer_bind(VKVertexBuffer &vertex_buffer, int binding);
  void texel_buffer_unbind(VKVertexBuffer &vertex_buffer);

  void storage_buffer_bind(BindSpaceStorageBuffers::Type resource_type,
                           void *resource,
                           int binding)
  {
    storage_buffer_bind(resource_type, resource, binding, 0);
  }
  void storage_buffer_bind(BindSpaceStorageBuffers::Type resource_type,
                           void *resource,
                           int binding,
                           VkDeviceSize offset);
  void storage_buffer_unbind(void *resource);
  void storage_buffer_unbind_all();

  void toplevelas_bind(VKTopLevelAS &tlas, int slot);
  void toplevelas_unbind(void *resource);

  void buffer_binding_array_bind(VKBufferBindingArray &buffer_binding_array, int slot);
  void buffer_binding_array_unbind(void *resource);
};
}  // namespace blender::gpu
