/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#include "GPU_binding_array.hh"
#include "gpu_backend.hh"

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Creation & Deletion
 * \{ */

namespace gpu {

BufferBindingArray::BufferBindingArray(size_t size, const char *name)
    : buffers_(size), debug_name_(name)
{
}

BufferBindingArray::~BufferBindingArray() = default;

void BufferBindingArray::resize(size_t new_size)
{
  buffers_.resize(new_size);

  needs_update_ = true;
}

void BufferBindingArray::set(size_t index, Buffer buffer)
{
  if (index >= size_t(buffers_.size())) {
    buffers_.resize(std::max(index + 1, size_t(buffers_.size()) * 2));
  }
  buffers_[index] = buffer;

  needs_update_ = true;
}

void BufferBindingArray::clear()
{
  buffers_.fill({});

  needs_update_ = true;
}

}  // namespace gpu

/** \} */

/* -------------------------------------------------------------------- */
/** \name Public API
 * \{ */

using namespace blender::gpu;

gpu::BufferBindingArray *GPU_buffer_binding_array_create(const char *name, size_t size)
{
  return GPUBackend::get()->buffer_binding_array_alloc(size, name);
}

void GPU_buffer_binding_array_free(gpu::BufferBindingArray *&buffer_binding_array)
{
  if (buffer_binding_array) {
    delete buffer_binding_array;
    buffer_binding_array = nullptr;
  }
}

/** \} */

}  // namespace blender
