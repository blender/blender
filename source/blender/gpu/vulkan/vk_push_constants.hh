/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 *
 * Push constants is a way to quickly provide a small amount of uniform data to shaders. It should
 * be much quicker than UBOs but a huge limitation is the size of data - spec requires 128 bytes to
 * be available for a push constant range. Hardware vendors may support more, but compared to other
 * means it is still very little (for example 256 bytes).
 *
 * Due to this size requirements we try to use push constants when it fits on the device. If it
 * doesn't fit we fall back to use an uniform buffer.
 *
 * Shader developers are responsible to fine-tune the performance of the shader. One way to do this
 * is to tailor what will be sent as a push constant to keep the push constants within the limits.
 */

#pragma once

#include "BLI_vector.hh"

#include "gpu_shader_create_info.hh"

#include "vk_buffer.hh"
#include "vk_descriptor_set.hh"

namespace blender::gpu {
class VKShaderInterface;
class VKUniformBuffer;
class VKContext;
class VKDevice;

/**
 * Container holding the per-shader push constant data.
 *
 * Members that fit the device limits are stored as regular vulkan push constants (std430),
 * the remaining members are stored in a uniform buffer (std140). Which storage a member
 * uses is decided once, by #VKPushConstants::Layout::init.
 *
 * VKPushConstants::Layout only describes the storage, an instance of this
 * class can handle setting/modifying/duplicating push constants.
 *
 * It should also keep track of the submissions in order to reuse the allocated
 * data.
 */
class VKPushConstants {
 public:
  /** Where a single push constant is stored. */
  enum class StorageType {
    /** Store push constant as regular vulkan push constants (std430). */
    PUSH_CONSTANTS,

    /**
     * Store push constant in a uniform buffer (std140), as it doesn't fit the device
     * push constant budget.
     */
    BUFFER,
  };

  /**
   * Describes where each push constant of a shader is stored: regular vulkan push
   * constants (std430) and/or a uniform buffer (std140). A shader can use both at the
   * same time; each member is placed by #Layout::init.
   */
  struct Layout {
    struct PushConstant {
      /** Index used as lookup based on ShaderInput (Layout::PUSH_CONSTANT_LOCATION_START + i). */
      int32_t location;
      /** Offset in the push constant data of its storage section (bytes). */
      uint32_t offset;
      shader::ResourceString name;
      shader::Type type;
      int array_size;
      uint inner_row_padding;
      StorageType storage_type;
    };

   private:
    Vector<PushConstant> push_constants;
    /** Size of the std430 section (uploaded through vkCmdPushConstants). */
    uint32_t size_in_bytes_push_constants_ = 0;
    /** Size of the std140 section (stored in a uniform buffer). */
    uint32_t size_in_bytes_buffer_ = 0;
    /**
     * Binding index in the descriptor set when the push constants use an uniform buffer.
     */
    VKDescriptorSet::Location descriptor_set_location_;

    /** First uniform location used for push constants. */
    static constexpr int32_t PUSH_CONSTANT_LOCATION_START = 1024;

   public:
    /**
     * Decide where each push constant of the given shader create info is stored. Members
     * that fit (in std430) within the device's push constant budget stay regular push
     * constants, the remaining members are stored in a uniform buffer (std140).
     */
    void init(const shader::ShaderCreateInfo &info, uint32_t max_push_constants_size);

    /**
     * The authoritative per-member decisions, in ShaderCreateInfo::push_constants_ order.
     */
    const Span<PushConstant> push_constants_get() const
    {
      return push_constants;
    }

    /**
     * Whether any member is stored as regular vulkan push constants.
     */
    bool has_regular_push_constants() const
    {
      return size_in_bytes_push_constants_ > 0;
    }

    /**
     * Whether any member is stored in the uniform buffer.
     */
    bool has_buffer() const
    {
      return size_in_bytes_buffer_ > 0;
    }

    /**
     * Get the size needed to store the regular push constants section.
     */
    uint32_t size_in_bytes_push_constants() const
    {
      return size_in_bytes_push_constants_;
    }

    /**
     * Get the size needed to store the uniform buffer section.
     */
    uint32_t size_in_bytes_buffer() const
    {
      return size_in_bytes_buffer_;
    }

    /**
     * Set the binding location in the descriptor set for the uniform buffer holding the
     * buffer-stored members.
     */
    void descriptor_set_location_set(uint32_t binding)
    {
      descriptor_set_location_ = VKDescriptorSet::Location(binding);
    }

    /**
     * Get the binding location for the buffer.
     *
     * Only valid when has_buffer().
     */
    VKDescriptorSet::Location descriptor_set_location_get() const
    {
      return descriptor_set_location_;
    }

    /**
     * GLSL declaration of both storage sections. Empty string when nothing is stored.
     */
    std::string glsl_declare() const;

    /**
     * Find the push constant layout for the given location.
     * Location = ShaderInput.location.
     */
    const PushConstant *find(int32_t location) const;
  };

 private:
  const Layout *layout_ = nullptr;
  /** Data of the std430 section (regular push constants), null when unused. */
  void *data_push_constants_ = nullptr;
  /** Data of the std140 section (uniform buffer), null when unused. */
  void *data_buffer_ = nullptr;

 public:
  VKPushConstants();
  VKPushConstants(const Layout *layout);
  VKPushConstants(VKPushConstants &&other);
  virtual ~VKPushConstants();

  VKPushConstants &operator=(VKPushConstants &&other);

  const Layout &layout_get() const
  {
    return *layout_;
  }

  /**
   * Get the reference to the active data of the regular push constants section.
   *
   * Data can get inactive when push constants are modified, after being added to the command
   * queue. We still keep track of the old data for reuse and make sure we don't overwrite data
   * that is still not on the GPU.
   */
  const void *data_push_constants() const
  {
    return data_push_constants_;
  }

  /**
   * Get the reference to the active data of the uniform buffer section.
   */
  const void *data_buffer() const
  {
    return data_buffer_;
  }

  /**
   * Modify a push constant.
   *
   * location: ShaderInput.location of the push constant to update.
   * comp_len: number of components has the data type that is being updated.
   * array_size: number of elements when an array to update. (0=no array)
   * input_data: packed source data to use.
   */
  template<typename T>
  void push_constant_set(int32_t location,
                         int32_t comp_len,
                         int32_t array_size,
                         const T *input_data)
  {
    const Layout::PushConstant *push_constant_layout = layout_->find(location);
    if (push_constant_layout == nullptr) {
      /* Legacy code can still try to update push constants when they don't exist. For example
       * `immDrawPixelsTexSetup` will bind an image slot manually. This works in OpenGL, but in
       * vulkan images aren't stored as push constants. */
      return;
    }

    const bool in_push_constants = push_constant_layout->storage_type ==
                                   StorageType::PUSH_CONSTANTS;
    void *section_data = in_push_constants ? data_push_constants_ : data_buffer_;
    const uint32_t section_size = in_push_constants ? layout_->size_in_bytes_push_constants() :
                                                      layout_->size_in_bytes_buffer();
    uint8_t *bytes = static_cast<uint8_t *>(section_data);
    T *dst = static_cast<T *>(static_cast<void *>(&bytes[push_constant_layout->offset]));
    const int inner_row_padding = push_constant_layout->inner_row_padding;
    const bool is_tightly_std140_packed = (comp_len % 4) == 0;
    /* Vec3[] are not tightly packed in std430. */
    const bool is_tightly_std430_packed = comp_len != 3 || array_size == 0;
    if (inner_row_padding == 0 &&
        ((in_push_constants && is_tightly_std430_packed) || array_size == 0 ||
         push_constant_layout->array_size == 0 || is_tightly_std140_packed))
    {
      const size_t copy_size_in_bytes = comp_len * max_ii(array_size, 1) * sizeof(T);
      BLI_assert_msg(push_constant_layout->offset + copy_size_in_bytes <= section_size,
                     "Tried to write outside the push constant allocated memory.");
      memcpy(dst, input_data, copy_size_in_bytes);
      return;
    }

    /* Store elements in buffer as array. In Std140 arrays have an element stride of 16
     * bytes. */
    BLI_assert(sizeof(T) == 4);
    const T *src = input_data;
    if (inner_row_padding == 0) {
      for (const int i : IndexRange(array_size)) {
        UNUSED_VARS(i);
        memcpy(dst, src, comp_len * sizeof(T));
        src += comp_len;
        dst += 4;
      }
    }
    else {
      BLI_assert_msg(array_size == 1, "No support for MAT3 arrays, but can be added when needed");
      for (const int component_index : IndexRange(comp_len)) {
        *dst = *src;
        dst += 1;
        src += 1;
        if ((component_index % inner_row_padding) == (inner_row_padding - 1)) {
          dst += 1;
        }
      }
    }
  }

  /**
   * Copy the uniform buffer section (std140) into the context's push constants pool.
   *
   * It must be called just before adding a draw/compute command to the command queue.
   */
  VKBufferWithOffset update_uniform_buffer(VKContext &context);
};

}  // namespace blender::gpu
