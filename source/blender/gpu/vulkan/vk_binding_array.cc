/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#include "vk_binding_array.hh"

#include "GPU_storage_buffer.hh"
#include "vk_context.hh"
#include "vk_index_buffer.hh"
#include "vk_state_manager.hh"
#include "vk_storage_buffer.hh"
#include "vk_vertex_buffer.hh"

namespace blender::gpu {

VKBufferBindingArray::VKBufferBindingArray(size_t size, const char *name)
    : BufferBindingArray(size, name)
{
  storage_buffer = GPU_storagebuf_create_ex(
      size * sizeof(uint64_t), nullptr, GPU_USAGE_DYNAMIC, name);
}

VKBufferBindingArray::~VKBufferBindingArray()
{
  GPU_storagebuf_free(storage_buffer);
}

void VKBufferBindingArray::bind(int slot)
{
  if (needs_update_) {
    if (bdas.size() != buffers_.size()) {
      bdas.resize(buffers_.size());
    }

    for (int64_t i : buffers_.index_range()) {
      bdas[i] = buffer_info_get(buffers_[i]).device_address;
    }

    if (GPU_storagebuf_usage_size_get(storage_buffer) != bdas.as_span().size_in_bytes()) {
      GPU_storagebuf_free(storage_buffer);
      storage_buffer = GPU_storagebuf_create_ex(
          bdas.size() * sizeof(uint64_t), bdas.data(), GPU_USAGE_DYNAMIC, debug_name_);
    }
    else {
      GPU_storagebuf_update(storage_buffer, bdas.data());
    }

    needs_update_ = false;
  }
#ifndef NDEBUG
  else {
    /* Reallocating buffers invalidates their device addresses.
     * Buffers shouldn't be resized after calling `BufferBindingArray::set`.
     * Note that, in practice, draw_cache buffers are never modified after creation. */
    for (int64_t i : buffers_.index_range()) {
      BLI_assert(bdas[i] == buffer_info_get(buffers_[i]).device_address);
    }
  }
#endif

  VKContext &context = *VKContext::get();
  context.state_manager_get().buffer_binding_array_bind(*this, slot);
}

VKBufferBindingArray::BufferInfo VKBufferBindingArray::buffer_info_get(const Buffer &buffer)
{
  if (StorageBuf *const *storage_buf = std::get_if<StorageBuf *>(&buffer);
      storage_buf && *storage_buf)
  {
    VKStorageBuffer &storage_buffer = *unwrap(*storage_buf);
    storage_buffer.ensure_allocated();
    return {storage_buffer.resource(), storage_buffer.device_address_get()};
  }
  if (VertBuf *const *vert_buf = std::get_if<VertBuf *>(&buffer); vert_buf && *vert_buf) {
    VKVertexBuffer &vertex_buffer = *unwrap(*vert_buf);
    vertex_buffer.ensure_updated();
    return {vertex_buffer.resource(), vertex_buffer.device_address_get()};
  }
  if (IndexBuf *const *index_buf = std::get_if<IndexBuf *>(&buffer); index_buf && *index_buf) {
    VKIndexBuffer &index_buffer = *unwrap(*index_buf);
    index_buffer.ensure_updated();
    const size_t index_size = index_buffer.is_32bit() ? sizeof(uint32_t) : sizeof(uint16_t);
    return {index_buffer.resource(),
            index_buffer.device_address_get() + index_buffer.index_start_get() * index_size};
  }
  return {};
}

void VKBufferBindingArray::unbind()
{
  VKContext *context = VKContext::get();
  if (context) {
    context->state_manager_get().buffer_binding_array_unbind(this);
  }
}

}  // namespace blender::gpu
