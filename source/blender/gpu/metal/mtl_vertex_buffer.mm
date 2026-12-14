/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#include "BKE_global.hh"

#include "GPU_vertex_format.hh"

#include "gpu_validation.hh"

#include "mtl_debug.hh"
#include "mtl_storage_buffer.hh"
#include "mtl_vertex_buffer.hh"

namespace blender::gpu {

MTLVertBuf::MTLVertBuf() : VertBuf() {}

MTLVertBuf::~MTLVertBuf()
{
  this->release_data();
}

void MTLVertBuf::acquire_data()
{
  /* Discard previous data, if any. */
  MEM_SAFE_DELETE(data_);
  if (usage_ == GPU_USAGE_DEVICE_ONLY) {
    data_ = nullptr;
  }
  else {
    data_ = MEM_new_array_uninitialized<uchar>(this->size_alloc_get(), __func__);
  }
}

void MTLVertBuf::release_data()
{
  if (vbo_ != nullptr) {
    vbo_->free();
    vbo_ = nullptr;
    is_wrapper_ = false;
  }

  GPU_TEXTURE_FREE_SAFE(buffer_texture_);

  MEM_SAFE_DELETE(data_);

  if (ssbo_wrapper_) {
    delete ssbo_wrapper_;
    ssbo_wrapper_ = nullptr;
  }
}

bool MTLVertBuf::upload_data()
{
  this->bind();
  return vbo_ != nullptr && vbo_->get_metal_buffer() != nil &&
         vbo_->get_size() >= this->size_used_get();
}

void MTLVertBuf::bind()
{
  /* Determine allocation size. Set minimum allocation size to be
   * the maximal of a single attribute to avoid validation and
   * correctness errors. */
  uint64_t required_size_raw = sizeof(uchar) * this->size_used_get();
  uint64_t required_size = max_ulul(required_size_raw, 128);

  if (required_size_raw == 0) {
    MTL_LOG_DEBUG("Vertex buffer required_size = 0");
  }

  /* If the vertex buffer has already been allocated, but new data is ready,
   * or the usage size has changed, we release the existing buffer and
   * allocate a new buffer to ensure we do not overwrite in-use GPU resources.
   *
   * NOTE: We only need to free the existing allocation if contents have been
   * submitted to the GPU. Otherwise we can simply upload new data to the
   * existing buffer, if it will fit.
   *
   * NOTE: If a buffer is re-sized, but no new data is provided, the previous
   * contents are copied into the newly allocated buffer. */
  bool requires_reallocation = (vbo_ != nullptr) && (alloc_size_ != required_size);
  bool new_data_ready = (this->flag & GPU_VERTBUF_DATA_DIRTY) && this->data_;

  gpu::MTLBuffer *prev_vbo = nullptr;
  GPUVertBufStatus prev_flag = this->flag;

  if (vbo_ != nullptr) {
    if (requires_reallocation || (new_data_ready && contents_in_flight_)) {
      /* Track previous VBO to copy data from. */
      prev_vbo = vbo_;

      /* Reset current allocation status. */
      vbo_ = nullptr;
      is_wrapper_ = false;
      alloc_size_ = 0;

      /* Flag as requiring data upload. */
      if (requires_reallocation) {
        this->flag &= ~GPU_VERTBUF_DATA_UPLOADED;
      }
    }
  }

  /* Create MTLBuffer of requested size. */
  if (vbo_ == nullptr) {
    vbo_ = MTLContext::get_global_memory_manager()->allocate(
        required_size, (this->get_usage_type() != GPU_USAGE_DEVICE_ONLY));
#ifndef NDEBUG
    static std::atomic<int> global_counter = 0;
    int index = global_counter.fetch_add(1);
    vbo_->set_label([NSString stringWithFormat:@"VBO %i", index]);
#endif

    BLI_assert(vbo_ != nullptr);
    BLI_assert(vbo_->get_metal_buffer() != nil);

    is_wrapper_ = false;
    alloc_size_ = required_size;
    contents_in_flight_ = false;
  }

  /* Upload new data, if provided. */
  if (new_data_ready) {

    /* Only upload data if usage size is greater than zero.
     * Do not upload data for device-only buffers. */
    if (required_size_raw > 0 && usage_ != GPU_USAGE_DEVICE_ONLY) {

      /* Debug: Verify allocation is large enough. */
      BLI_assert(vbo_->get_size() >= required_size_raw);

      /* Fetch mapped buffer host ptr and upload data. */
      void *dst_data = vbo_->get_host_ptr();
      memcpy((uint8_t *)dst_data, this->data_, required_size_raw);
      vbo_->flush_range(0, required_size_raw);
    }

    /* If static usage, free host-side data. */
    if (usage_ == GPU_USAGE_STATIC) {
      MEM_SAFE_DELETE(data_);
    }

    /* Flag data as having been uploaded. */
    this->flag &= ~GPU_VERTBUF_DATA_DIRTY;
    this->flag |= GPU_VERTBUF_DATA_UPLOADED;
  }
  else if (requires_reallocation) {

    /* If buffer has been re-sized, copy existing data if host
     * data had been previously uploaded. */
    BLI_assert(prev_vbo != nullptr);

    if (prev_flag & GPU_VERTBUF_DATA_UPLOADED) {

      /* Fetch active context. */
      MTLContext *ctx = MTLContext::get();
      BLI_assert(ctx);

      id<MTLBuffer> copy_prev_buffer = prev_vbo->get_metal_buffer();
      id<MTLBuffer> copy_new_buffer = vbo_->get_metal_buffer();
      BLI_assert(copy_prev_buffer != nil);
      BLI_assert(copy_new_buffer != nil);

      /* Ensure a blit command encoder is active for buffer copy operation. */
      id<MTLBlitCommandEncoder> enc = ctx->main_command_buffer.ensure_begin_blit_encoder();
      [enc copyFromBuffer:copy_prev_buffer
               sourceOffset:0
                   toBuffer:copy_new_buffer
          destinationOffset:0
                       size:min_ulul([copy_new_buffer length], [copy_prev_buffer length])];

      /* Flush newly copied data back to host-side buffer, if one exists.
       * Ensures data and cache coherency for managed MTLBuffers. */
      if (copy_new_buffer.storageMode == MTLStorageModeManaged) {
        [enc synchronizeResource:copy_new_buffer];
      }

      /* For VBOs flagged as static, release host data as it will no longer be needed. */
      if (usage_ == GPU_USAGE_STATIC) {
        MEM_SAFE_DELETE(data_);
      }

      /* Flag data as uploaded. */
      this->flag |= GPU_VERTBUF_DATA_UPLOADED;

      /* Flag as in-use, as contents have been updated via GPU commands. */
      this->flag_used();
    }
  }

  /* Release previous buffer if re-allocated. */
  if (prev_vbo != nullptr) {
    prev_vbo->free();
  }

  /* Ensure buffer has been created. */
  BLI_assert(vbo_ != nullptr);
}

/* Update Sub currently only used by hair */
bool MTLVertBuf::update_sub(Span<VertBufUpdateRange> ranges, const void *data)
{
  if (G.debug & G_DEBUG_GPU) {
    gpu_vertbuf_validate_non_overlapping_update_ranges(ranges);
  }

  /* Fetch and verify active context. */
  MTLContext *ctx = MTLContext::get();
  BLI_assert(ctx != nullptr);
  if (ctx == nullptr) {
    return false;
  }
  BLI_assert(ctx->device);

  /* Check against the vertex data, not the allocation, which has a minimum size. */
  const size_t size = this->size_used_get();
  for (const VertBufUpdateRange &range : ranges) {
    BLI_assert_msg(range.dest_start <= size && range.size <= size - range.dest_start,
                   "Out of bound write to vertex buffer");
    BLI_assert(data != nullptr || range.size == 0);
    if (range.dest_start > size || range.size > size - range.dest_start ||
        (data == nullptr && range.size != 0))
    {
      return false;
    }
  }

  /* Ensure vertbuf has been created. */
  this->bind();
  if (vbo_ == nullptr || vbo_->get_metal_buffer() == nil || vbo_->get_size() < size) {
    return false;
  }

  for (const VertBufUpdateRange &range : ranges) {
    if (range.size == 0) {
      continue;
    }
    const uint32_t start = range.dest_start;
    const uint32_t len = range.size;
    const void *range_data = static_cast<const uint8_t *>(data) + range.source_start;

    /* Create temporary scratch buffer allocation for sub-range of data. */
    MTLTemporaryBuffer scratch_allocation =
        ctx->get_scratch_buffer_manager().scratch_buffer_allocate_range_aligned(len, 256);
    if (scratch_allocation.data == nullptr || scratch_allocation.metal_buffer == nil) {
      return false;
    }
    memcpy(scratch_allocation.data, range_data, len);
    if ([scratch_allocation.metal_buffer storageMode] == MTLStorageModeManaged) {
      [scratch_allocation.metal_buffer
          didModifyRange:NSMakeRange(scratch_allocation.buffer_offset, len)];
    }
    id<MTLBuffer> data_buffer = scratch_allocation.metal_buffer;
    uint64_t data_buffer_offset = scratch_allocation.buffer_offset;

    /* Fetch destination buffer. */
    id<MTLBuffer> dst_buffer = vbo_->get_metal_buffer();

    /* Ensure blit command encoder for copying data. */
    id<MTLBlitCommandEncoder> enc = ctx->main_command_buffer.ensure_begin_blit_encoder();
    if (enc == nil) {
      return false;
    }
    [enc copyFromBuffer:data_buffer
             sourceOffset:data_buffer_offset
                 toBuffer:dst_buffer
        destinationOffset:start
                     size:len];

    /* Flush modified buffer back to host buffer, if one exists. */
    if (dst_buffer.storageMode == MTLStorageModeManaged) {
      [enc synchronizeResource:dst_buffer];
    }
  }
  return true;
}

void MTLVertBuf::copy_sub(VertBuf &source_buf, Span<VertBufCopyRange> ranges)
{
  MTLVertBuf &src = static_cast<MTLVertBuf &>(source_buf);
#ifndef NDEBUG
  for (const VertBufCopyRange &range : ranges) {
    BLI_assert(format.stride == source_buf.format.stride);
    BLI_assert_msg(size_t(range.source_first_vertex) + range.vertex_len <= source_buf.vertex_len,
                   "Copy source range exceeds the source vertex buffer bounds");
    BLI_assert_msg(size_t(range.dest_first_vertex) + range.vertex_len <= this->vertex_len,
                   "Copy destination range exceeds the vertex buffer bounds");
  }
  BLI_assert_msg(vbo_, "GPU_vertbuf_use() not called on this buffer");
  BLI_assert_msg(src.vbo_, "GPU_vertbuf_use() not called on the source buffer");
#endif

  if (G.debug & G_DEBUG_GPU) {
    gpu_vertbuf_validate_non_overlapping_copy_ranges(*this, source_buf, ranges);
  }

  /* Fetch active context. */
  MTLContext *ctx = MTLContext::get();
  BLI_assert(ctx);

  /* Fetch destination and source buffers. */
  id<MTLBuffer> src_buf = src.vbo_->get_metal_buffer();
  id<MTLBuffer> dst_buf = vbo_->get_metal_buffer();
  BLI_assert(src_buf != nil);
  BLI_assert(dst_buf != nil);

  /* Ensure a blit command encoder is active for the buffer copy operation. */
  id<MTLBlitCommandEncoder> enc = nullptr;
  for (const VertBufCopyRange &range : ranges) {
    const size_t src_offset = size_t(range.source_first_vertex) * src.format.stride;
    const size_t dst_offset = size_t(range.dest_first_vertex) * format.stride;
    const size_t copy_size = size_t(range.vertex_len) * format.stride;

    if (copy_size == 0) {
      continue;
    }

    BLI_assert(src_offset + copy_size <= src.vbo_->get_size());
    BLI_assert(dst_offset + copy_size <= vbo_->get_size());

    if (enc == nil) {
      enc = ctx->main_command_buffer.ensure_begin_blit_encoder();
    }
    [enc copyFromBuffer:src_buf
             sourceOffset:src_offset
                 toBuffer:dst_buf
        destinationOffset:dst_offset
                     size:copy_size];
  }

  if (enc == nil) {
    /* No non-empty range to copy. */
    return;
  }

  /* Flush copied data back to the host-side buffer, if one exists.
   * Ensures data and cache coherency for managed MTLBuffers. */
  if (dst_buf.storageMode == MTLStorageModeManaged) {
    [enc synchronizeResource:dst_buf];
  }

  /* Flag as in-use, as contents are in use by the GPU. */
  this->flag_used();
  src.flag_used();
}

void MTLVertBuf::bind_as_ssbo(uint binding)
{
  this->flag_used();

  /* Ensure resource is initialized. */
  this->bind();

  /* Create MTLStorageBuffer to wrap this resource and use conventional binding. */
  if (ssbo_wrapper_ == nullptr) {
    ssbo_wrapper_ = new MTLStorageBuf(this, ceil_to_multiple_u(alloc_size_, 16));
  }
  ssbo_wrapper_->bind(binding);
}

void MTLVertBuf::bind_as_texture(uint binding)
{
  /* Ensure allocations are ready, and data uploaded. */
  this->bind();
  BLI_assert(vbo_ != nullptr);

  /* If vertex buffer updated, release existing texture and re-create. */
  id<MTLBuffer> buf = this->get_metal_buffer();
  if (buffer_texture_ != nullptr) {
    gpu::MTLTexture *mtl_buffer_tex = static_cast<gpu::MTLTexture *>(this->buffer_texture_);
    id<MTLBuffer> tex_buf = mtl_buffer_tex->get_vertex_buffer();
    if (tex_buf != buf) {
      GPU_TEXTURE_FREE_SAFE(buffer_texture_);
      buffer_texture_ = nullptr;
    }
  }

  /* Create texture from vertex buffer. */
  if (buffer_texture_ == nullptr) {
    buffer_texture_ = GPU_texture_create_from_vertbuf("vertbuf_as_texture", this);
  }

  /* Verify successful creation and bind. */
  BLI_assert(buffer_texture_ != nullptr);
  GPU_texture_bind(buffer_texture_, binding);
}

/**
 * Wait like #GPU_finish() and return false when the command buffer it submitted failed. Command
 * buffers committed earlier, e.g. by #GPU_flush(), are not checked: their status isn't tracked.
 */
static bool finish_and_check_status(MTLContext &ctx)
{
  if (!ctx.main_command_buffer.submit(true)) {
    /* Nothing was pending, only earlier submissions were waited for. */
    return true;
  }
  return !ctx.main_command_buffer.last_submission_failed();
}

bool MTLVertBuf::read(void *data) const
{
  /* Fetch active context. */
  MTLContext *ctx = MTLContext::get();
  BLI_assert(ctx != nullptr);
  BLI_assert(data != nullptr);
  if (ctx == nullptr || data == nullptr || vbo_ == nullptr || vbo_->get_metal_buffer() == nil ||
      vbo_->get_size() < this->size_used_get())
  {
    return false;
  }

  if (usage_ != GPU_USAGE_DEVICE_ONLY) {

    /* Ensure data is flushed for host caches. */
    id<MTLBuffer> source_buffer = vbo_->get_metal_buffer();
    if (source_buffer.storageMode == MTLStorageModeManaged) {
      id<MTLBlitCommandEncoder> enc = ctx->main_command_buffer.ensure_begin_blit_encoder();
      if (enc == nil) {
        return false;
      }
      [enc synchronizeResource:source_buffer];
    }

    /* Ensure GPU has finished operating on commands which may modify data. */
    if (!finish_and_check_status(*ctx)) {
      return false;
    }

    /* Simple direct read. */
    void *host_ptr = vbo_->get_host_ptr();
    memcpy(data, host_ptr, this->size_used_get());
  }
  else {
    /* Copy private data into temporary staging buffer. */
    gpu::MTLBuffer *dst_tmp_vbo_ = MTLContext::get_global_memory_manager()->allocate(alloc_size_,
                                                                                     true);
    if (dst_tmp_vbo_ == nullptr) {
      return false;
    }

    id<MTLBuffer> source_buffer = vbo_->get_metal_buffer();
    id<MTLBuffer> dest_buffer = dst_tmp_vbo_->get_metal_buffer();
    BLI_assert(source_buffer != nil);
    BLI_assert(dest_buffer != nil);
    if (dest_buffer == nil || dst_tmp_vbo_->get_size() < this->size_used_get()) {
      dst_tmp_vbo_->free();
      return false;
    }

    /* Ensure a blit command encoder is active for buffer copy operation. */
    id<MTLBlitCommandEncoder> enc = ctx->main_command_buffer.ensure_begin_blit_encoder();
    if (enc == nil) {
      dst_tmp_vbo_->free();
      return false;
    }
    [enc copyFromBuffer:source_buffer
             sourceOffset:0
                 toBuffer:dest_buffer
        destinationOffset:0
                     size:min_ulul([source_buffer length], [dest_buffer length])];

    /* Flush newly copied data back to host-side buffer, if one exists.
     * Ensures data and cache coherency for managed MTLBuffers. */
    if (dest_buffer.storageMode == MTLStorageModeManaged) {
      [enc synchronizeResource:dest_buffer];
    }

    /* Wait for the copy. */
    if (!finish_and_check_status(*ctx)) {
      dst_tmp_vbo_->free();
      return false;
    }

    /* Simple direct read. */
    void *host_ptr = dst_tmp_vbo_->get_host_ptr();
    memcpy(data, host_ptr, this->size_used_get());
    dst_tmp_vbo_->free();
  }
  return true;
}

void MTLVertBuf::wrap_handle(uint64_t handle)
{
  BLI_assert(vbo_ == nullptr);

  /* Attempt to cast to Metal buffer handle. */
  BLI_assert(handle != 0);
  id<MTLBuffer> buffer = reinterpret_cast<id<MTLBuffer>>((void *)handle);

  is_wrapper_ = true;
  vbo_ = new gpu::MTLBuffer(buffer);

  /* We assume the data is already on the device, so no need to allocate or send it. */
  flag = GPU_VERTBUF_DATA_UPLOADED;
}

void MTLVertBuf::flag_used()
{
  contents_in_flight_ = true;
}

MTLVertexFormat gpu_vertex_format_to_metal(VertAttrType vert_format)
{
#define CASE(a, b, c, blender_enum, d, e, mtl_vertex_enum, g, h) \
  case VertAttrType::blender_enum: \
    return MTLVertexFormat##mtl_vertex_enum;

#define CASE_DEPRECATED(a, b, c, blender_enum, d, e, mtl_vertex_enum, g, h) \
  case VertAttrType::blender_enum##_DEPRECATED: \
    break;

  switch (vert_format) {
    GPU_VERTEX_FORMAT_EXPAND(CASE)
    GPU_VERTEX_DEPRECATED_FORMAT_EXPAND(CASE_DEPRECATED)
    case VertAttrType::Invalid:
      break;
  }
#undef CASE
#undef CASE_DEPRECATED
  BLI_assert_msg(false, "Unrecognised GPU vertex format!\n");
  return MTLVertexFormatInvalid;
}

MTLVertexFormat gpu_type_to_metal_vertex_format(const shader::Type type)
{
  using namespace shader;
  switch (type) {
    case Type::float_t:
      return MTLVertexFormatFloat;
    case Type::float2_t:
      return MTLVertexFormatFloat2;
    case Type::float3_t:
      return MTLVertexFormatFloat3;
    case Type::float4_t:
      return MTLVertexFormatFloat4;
    case Type::float3x3_t:
      return MTLVertexFormatInvalid;
    case Type::float4x4_t:
      return MTLVertexFormatInvalid;
    case Type::float3_10_10_10_2_t:
      return MTLVertexFormatInvalid;
    case Type::uchar_t:
      return MTLVertexFormatUChar;
    case Type::uchar2_t:
      return MTLVertexFormatUChar2;
    case Type::uchar3_t:
      return MTLVertexFormatUChar3;
    case Type::uchar4_t:
      return MTLVertexFormatUChar4;
    case Type::char_t:
      return MTLVertexFormatChar;
    case Type::char2_t:
      return MTLVertexFormatChar2;
    case Type::char3_t:
      return MTLVertexFormatChar3;
    case Type::char4_t:
      return MTLVertexFormatChar4;
    case Type::int_t:
      return MTLVertexFormatInt;
    case Type::int2_t:
      return MTLVertexFormatInt2;
    case Type::int3_t:
      return MTLVertexFormatInt3;
    case Type::int4_t:
      return MTLVertexFormatInt4;
    case Type::uint_t:
      return MTLVertexFormatUInt;
    case Type::uint2_t:
      return MTLVertexFormatUInt2;
    case Type::uint3_t:
      return MTLVertexFormatUInt3;
    case Type::uint4_t:
      return MTLVertexFormatUInt4;
    case Type::ushort_t:
      return MTLVertexFormatUShort;
    case Type::ushort2_t:
      return MTLVertexFormatUShort2;
    case Type::ushort3_t:
      return MTLVertexFormatUShort3;
    case Type::ushort4_t:
      return MTLVertexFormatUShort4;
    case Type::short_t:
      return MTLVertexFormatShort;
    case Type::short2_t:
      return MTLVertexFormatShort2;
    case Type::short3_t:
      return MTLVertexFormatShort3;
    case Type::short4_t:
      return MTLVertexFormatShort4;
    case Type::bool_t:
      return MTLVertexFormatInvalid;
    default:
      BLI_assert(0);
      return MTLVertexFormatInvalid;
  }
}

}  // namespace blender::gpu
