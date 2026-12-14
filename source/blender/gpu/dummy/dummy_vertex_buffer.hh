/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#pragma once

#include "BLI_sys_types.hh"

#include "GPU_vertex_buffer.hh"

namespace blender::gpu {

class DummyVertexBuffer : public VertBuf {

 public:
  void bind_as_ssbo(uint /*binding*/) override {}
  void bind_as_texture(uint /*binding*/) override {}
  void wrap_handle(uint64_t /*handle*/) override {}

  bool update_sub(Span<VertBufUpdateRange> /*ranges*/, const void * /*data*/) override
  {
    return false;
  }
  void copy_sub(VertBuf & /*source_buf*/, Span<VertBufCopyRange> /*ranges*/) override {}
  bool read(void * /*data*/) const override
  {
    return false;
  }

 protected:
  void acquire_data() override
  {
    MEM_SAFE_DELETE(data_);
    data_ = MEM_new_array_uninitialized<uchar>(this->size_alloc_get(), __func__);
  }
  void release_data() override
  {
    MEM_SAFE_DELETE(data_);
  }
  bool upload_data() override
  {
    return false;
  }
};

}  // namespace blender::gpu
