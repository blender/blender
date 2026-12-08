/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "BLI_utility_mixins.hh"

#include "GPU_texture.hh"

namespace blender::compositor {

/* A simple RAII wrapper around a GPU texture. */
class GPUTextureReference : public NonCopyable, NonMovable {
  gpu::Texture *texture_;

 public:
  GPUTextureReference(gpu::Texture *texture) : texture_(texture)
  {
    GPU_texture_ref(texture);
  }

  ~GPUTextureReference()
  {
    GPU_texture_free(this->texture_);
  }
};

}  // namespace blender::compositor
