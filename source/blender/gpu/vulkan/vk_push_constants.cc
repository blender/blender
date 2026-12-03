/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#include "vk_push_constants.hh"
#include "vk_backend.hh"
#include "vk_buffer.hh"
#include "vk_context.hh"
#include "vk_memory_layout.hh"
#include "vk_shader.hh"
#include "vk_shader_interface.hh"
#include "vk_storage_buffer.hh"
#include "vk_to_string.hh"
#include "vk_uniform_buffer.hh"

#include "CLG_log.h"

#include <sstream>

namespace blender::gpu {

static CLG_LogRef LOG = {"gpu.vulkan"};

void VKPushConstants::Layout::init(const shader::ShaderCreateInfo &info,
                                   const uint32_t max_push_constants_size)
{
  BLI_assert(push_constants.is_empty());
  uint32_t offset_pc = 0;
  uint32_t offset_buffer = 0;
  int32_t location = PUSH_CONSTANT_LOCATION_START;
  for (const shader::ShaderCreateInfo::PushConst &push_constant : info.push_constants_) {
    PushConstant entry;
    entry.location = location++;
    entry.name = push_constant.name;
    entry.type = push_constant.type;
    entry.array_size = push_constant.array_size;
    /* Try regular push constants (std430) first. */
    uint32_t trial = offset_pc;
    align<Std430>(push_constant.type, push_constant.array_size, &trial);
    reserve<Std430>(push_constant.type, push_constant.array_size, &trial);
    uint32_t trial_end = trial;
    align_end_of_struct<Std430>(&trial_end);
    if (trial_end <= max_push_constants_size) {
      entry.storage_type = StorageType::PUSH_CONSTANTS;
      align<Std430>(push_constant.type, push_constant.array_size, &offset_pc);
      entry.offset = offset_pc;
      entry.inner_row_padding = Std430::inner_row_padding(push_constant.type);
      reserve<Std430>(push_constant.type, push_constant.array_size, &offset_pc);
    }
    else {
      entry.storage_type = StorageType::BUFFER;
      align<Std140>(push_constant.type, push_constant.array_size, &offset_buffer);
      entry.offset = offset_buffer;
      entry.inner_row_padding = Std140::inner_row_padding(push_constant.type);
      reserve<Std140>(push_constant.type, push_constant.array_size, &offset_buffer);
    }
    push_constants.append(entry);
  }
  size_in_bytes_push_constants_ = offset_pc;
  align_end_of_struct<Std430>(&size_in_bytes_push_constants_);
  size_in_bytes_buffer_ = offset_buffer;
  align_end_of_struct<Std140>(&size_in_bytes_buffer_);

  if ((G.debug & G_DEBUG_GPU) && !info.push_constants_.is_empty()) {
    CLOG_DEBUG(&LOG,
               "Push constants of '%s': %u bytes in push constants (device limit: %u "
               "bytes), %u bytes in uniform buffer.",
               info.name_.c_str(),
               uint(size_in_bytes_push_constants_),
               uint(max_push_constants_size),
               uint(size_in_bytes_buffer_));
  }
}

std::string VKPushConstants::Layout::glsl_declare() const
{
  std::stringstream ss;
  if (has_regular_push_constants()) {
    ss << "layout(push_constant, std430) uniform constants\n";
    ss << "{\n";
    for (const PushConstant &e : push_constants) {
      if (e.storage_type != StorageType::PUSH_CONSTANTS) {
        continue;
      }
      ss << "  " << to_string(e.type) << " " << e.name;
      if (e.array_size > 0) {
        ss << "[" << e.array_size << "]";
      }
      ss << ";\n";
    }
    ss << "};\n";
  }
  if (has_buffer()) {
    ss << "layout(binding = " << descriptor_set_location_get()
       << ", std140) uniform constants_buffer\n";
    ss << "{\n";
    for (const PushConstant &e : push_constants) {
      if (e.storage_type != StorageType::BUFFER) {
        continue;
      }
      ss << "  " << to_string(e.type) << " " << e.name;
      if (e.array_size > 0) {
        ss << "[" << e.array_size << "]";
      }
      ss << ";\n";
    }
    ss << "};\n";
  }
  return ss.str();
}

const VKPushConstants::Layout::PushConstant *VKPushConstants::Layout::find(int32_t location) const
{
  for (const PushConstant &push_constant : push_constants) {
    if (push_constant.location == location) {
      return &push_constant;
    }
  }
  return nullptr;
}

VKPushConstants::VKPushConstants() = default;
VKPushConstants::VKPushConstants(const Layout *layout) : layout_(layout)
{
  if (layout->has_regular_push_constants()) {
    data_push_constants_ = MEM_new_uninitialized(layout->size_in_bytes_push_constants(), __func__);
    if (G.debug & G_DEBUG_GPU) {
      memset(data_push_constants_, 0xFD, layout->size_in_bytes_push_constants());
    }
  }
  if (layout->has_buffer()) {
    data_buffer_ = MEM_new_uninitialized(layout->size_in_bytes_buffer(), __func__);
    if (G.debug & G_DEBUG_GPU) {
      memset(data_buffer_, 0xFD, layout->size_in_bytes_buffer());
    }
  }
}

VKPushConstants::VKPushConstants(VKPushConstants &&other) : layout_(other.layout_)
{
  data_push_constants_ = other.data_push_constants_;
  other.data_push_constants_ = nullptr;
  data_buffer_ = other.data_buffer_;
  other.data_buffer_ = nullptr;
}

VKPushConstants::~VKPushConstants()
{
  if (data_push_constants_ != nullptr) {
    MEM_delete_void(data_push_constants_);
    data_push_constants_ = nullptr;
  }
  if (data_buffer_ != nullptr) {
    MEM_delete_void(data_buffer_);
    data_buffer_ = nullptr;
  }
}

VKPushConstants &VKPushConstants::operator=(VKPushConstants &&other)
{
  layout_ = other.layout_;

  data_push_constants_ = other.data_push_constants_;
  other.data_push_constants_ = nullptr;
  data_buffer_ = other.data_buffer_;
  other.data_buffer_ = nullptr;

  return *this;
}

VKBufferWithOffset VKPushConstants::update_uniform_buffer(VKContext &context)
{
  BLI_assert(layout_->has_buffer());
  BLI_assert(data_buffer_ != nullptr);

  VKBufferWithOffset result =

      context.push_constants_pool.append(Span<uint8_t>(static_cast<const uint8_t *>(data_buffer_),
                                                       layout_->size_in_bytes_buffer()));
  return result;
}

}  // namespace blender::gpu
