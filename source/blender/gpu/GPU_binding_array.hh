/* SPDX-FileCopyrightText: 2026 Blender Authors.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 *
 * GPU Binding Arrays
 */

#pragma once

#include "BLI_sys_types.hh"
#include "BLI_vector.hh"

#include <variant>

namespace blender {

namespace gpu {
class StorageBuf;
class VertBuf;
class IndexBuf;
class BufferBindingArray;
}  // namespace gpu

gpu::BufferBindingArray *GPU_buffer_binding_array_create(const char *name, size_t size);

void GPU_buffer_binding_array_free(gpu::BufferBindingArray *&buffer_binding_array);

namespace gpu {

/**
 * Implementation of Buffer Binding Arrays.
 * Base class which is then specialized for each implementation (VK, Metal).
 */
class BufferBindingArray {
 public:
  using Buffer = std::variant<std::monostate, StorageBuf *, VertBuf *, IndexBuf *>;

 protected:
  Vector<Buffer> buffers_;
  const char *debug_name_;
  bool needs_update_ = false;

  BufferBindingArray(size_t size, const char *name);

  virtual ~BufferBindingArray();
  friend void blender::GPU_buffer_binding_array_free(gpu::BufferBindingArray *&);

 public:
  virtual void resize(size_t new_size);
  virtual void set(size_t index, Buffer buffer);
  virtual void clear();

  virtual void bind(int slot) = 0;
  virtual void unbind() = 0;
};

class BufferBindingArrayDeleter {
 public:
  void operator()(BufferBindingArray *buffer_binding_array)
  {
    GPU_buffer_binding_array_free(buffer_binding_array);
  }
};

using BufferBindingArrayPtr = std::unique_ptr<BufferBindingArray, BufferBindingArrayDeleter>;

}  // namespace gpu
}  // namespace blender
