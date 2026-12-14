/* SPDX-FileCopyrightText: 2016 by Mike Erwin. All rights reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 *
 * GPU vertex buffer
 */

#pragma once

#include "BLI_array_utils.hh"
#include "BLI_assert.hh"
#include "BLI_enum_flags.hh"
#include "BLI_math_base_c.hh"
#include "BLI_span.hh"
#include "BLI_virtual_array.hh"

#include "GPU_common.hh"
#include "GPU_vertex_format.hh"

namespace blender {

enum GPUVertBufStatus {
  /** Initial state. */
  GPU_VERTBUF_INVALID = 0,
  /** Was init with a vertex format. */
  GPU_VERTBUF_INIT = (1 << 0),
  /** Data has been touched and need to be re-uploaded. */
  GPU_VERTBUF_DATA_DIRTY = (1 << 1),
  /** The buffer has been created inside GPU memory. */
  GPU_VERTBUF_DATA_UPLOADED = (1 << 2),
};

ENUM_OPERATORS(GPUVertBufStatus)

/**
 * How to create a #VertBuf:
 * 1) verts = GPU_vertbuf_calloc()
 * 2) GPU_vertformat_attr_add(verts->format, ...)
 * 3) GPU_vertbuf_data_alloc(verts, vertex_len) <-- finalizes/packs vertex format
 * 4) GPU_vertbuf_attr_fill(verts, pos, application_pos_buffer)
 */

enum GPUUsageType {
  /* can be extended to support more types */
  GPU_USAGE_STREAM = 0,
  GPU_USAGE_STATIC = 1, /* do not keep data in memory */
  GPU_USAGE_DYNAMIC = 2,
  GPU_USAGE_DEVICE_ONLY = 3, /* Do not do host->device data transfers. */

  /** Extended usage flags. */
  /* Flag for vertex buffers used for textures. Skips additional padding/compaction to ensure
   * format matches the texture exactly. Can be masked with other properties, and is stripped
   * during VertBuf::init. */
  GPU_USAGE_FLAG_BUFFER_TEXTURE_ONLY = 1 << 3,
};

ENUM_OPERATORS(GPUUsageType);

namespace gpu {
class VertBuf;
}  // namespace gpu

void GPU_vertbuf_discard(gpu::VertBuf *);

gpu::VertBuf *GPU_vertbuf_calloc();
gpu::VertBuf *GPU_vertbuf_create_with_format_ex(const GPUVertFormat &format, GPUUsageType usage);

static inline gpu::VertBuf *GPU_vertbuf_create_with_format(const GPUVertFormat &format)
{
  return GPU_vertbuf_create_with_format_ex(format, GPU_USAGE_STATIC);
}

namespace gpu {

/** A source/destination vertex range for #gpu::VertBuf::copy_sub. */
struct VertBufCopyRange {
  /** Index of the first vertex to read from the source buffer. */
  uint source_first_vertex;
  /** Index of the first vertex to overwrite in the destination buffer. */
  uint dest_first_vertex;
  /** Number of vertices to copy. */
  uint vertex_len;
};

/** A source/destination byte range for #gpu::VertBuf::update_sub. */
struct VertBufUpdateRange {
  /** Byte offset within the host data block to read from. */
  uint source_start;
  /** Byte offset within the destination buffer to write to. */
  uint dest_start;
  /** Size in bytes to write. */
  uint size;
};

class VertBufDeleter {
 public:
  void operator()(VertBuf *vbo)
  {
    GPU_vertbuf_discard(vbo);
  }
};

using VertBufPtr = std::unique_ptr<gpu::VertBuf, gpu::VertBufDeleter>;

/**
 * Implementation of Vertex Buffers.
 * Base class which is then specialized for each implementation (GL, VK, ...).
 */
class VertBuf {
 public:
  static size_t memory_usage;

  GPUVertFormat format = {};
  /** Number of verts we want to draw. */
  uint vertex_len = 0;
  /** Number of verts data. */
  uint vertex_alloc = 0;
  /** Status flag. */
  GPUVertBufStatus flag = GPU_VERTBUF_INVALID;

#ifndef NDEBUG
  /** Usage including extended usage flags. */
  GPUUsageType extended_usage_ = GPU_USAGE_STATIC;
#endif

 protected:
  /** NULL indicates data in VRAM (unmapped) */
  uchar *data_ = nullptr;

  /** Usage hint for GL optimization. */
  GPUUsageType usage_ = GPU_USAGE_STATIC;

 private:
  /** This counter will only avoid freeing the #VertBuf, not the data. */
  int handle_refcount_ = 1;

 public:
  VertBuf();
  virtual ~VertBuf();

  template<typename FormatT>
  static VertBufPtr from_size_with_format(const int size, GPUUsageType usage = GPU_USAGE_STATIC)
  {
    BLI_assert(size > 0);
    VertBufPtr buf = VertBufPtr(GPU_vertbuf_create_with_format_ex(FormatT::format(), usage));
    /* GPU formats needs to be aligned to 4 bytes. */
    buf->allocate(ceil_to_multiple_u(size * sizeof(FormatT), 4) / sizeof(FormatT));
    return buf;
  }

  template<typename T>
  static VertBufPtr from_size(const int size, GPUUsageType usage = GPU_USAGE_STATIC)
  {
    return from_size_with_format<GenericVertexFormat<T>>(size, usage);
  }

  template<typename T> static VertBufPtr from_span(const Span<T> data)
  {
    BLI_assert(!data.is_empty());
    VertBufPtr buf = VertBufPtr(GPU_vertbuf_create_with_format_ex(
        GenericVertexFormat<T>::format(), GPU_USAGE_STATIC | GPU_USAGE_FLAG_BUFFER_TEXTURE_ONLY));
    /* GPU formats needs to be aligned to 4 bytes. */
    buf->allocate(ceil_to_multiple_u(data.size_in_bytes(), 4) / sizeof(GenericVertexFormat<T>));
    array_utils::copy(data, buf->data<T>().slice(0, data.size()));
    return buf;
  }

  template<typename T> static VertBufPtr from_varray(const VArray<T> &array)
  {
    BLI_assert(!array.is_empty());
    VertBufPtr buf = VertBufPtr(GPU_vertbuf_create_with_format_ex(
        GenericVertexFormat<T>::format(), GPU_USAGE_STATIC | GPU_USAGE_FLAG_BUFFER_TEXTURE_ONLY));
    /* GPU formats needs to be aligned to 4 bytes. */
    buf->allocate(ceil_to_multiple_u(array.size() * sizeof(T), 4) /
                  sizeof(GenericVertexFormat<T>));
    array_utils::copy(array, buf->data<T>().slice(0, array.size()));
    return buf;
  }

  template<typename T> static VertBufPtr device_only(uint size)
  {
    BLI_assert(size > 0);
    VertBufPtr buf = VertBufPtr(GPU_vertbuf_create_with_format_ex(
        GenericVertexFormat<T>::format(),
        GPU_USAGE_DEVICE_ONLY | GPU_USAGE_FLAG_BUFFER_TEXTURE_ONLY));
    buf->allocate(size);
    return buf;
  }

  void init(const GPUVertFormat &format, GPUUsageType usage);
  void clear();

  /* Data management. */
  void allocate(uint vert_len);
  void resize(uint vert_len);
  /** Allocate device storage and upload dirty host data, returning false on failure. */
  bool upload();
  virtual void bind_as_ssbo(uint binding) = 0;
  virtual void bind_as_texture(uint binding) = 0;

  virtual void wrap_handle(uint64_t handle) = 0;

  /* Size of the data allocated. */
  size_t size_alloc_get() const
  {
    BLI_assert(this->format.packed);
    return size_t(this->vertex_alloc) * this->format.stride;
  }
  /* Size of the data uploaded to the GPU. */
  size_t size_used_get() const
  {
    BLI_assert(format.packed);
    return size_t(this->vertex_len) * this->format.stride;
  }

  void reference_add()
  {
    handle_refcount_++;
  }
  void reference_remove()
  {
    BLI_assert(handle_refcount_ > 0);
    handle_refcount_--;
    if (handle_refcount_ == 0) {
      delete this;
    }
  }

  GPUUsageType get_usage_type() const
  {
    return usage_;
  }

  /**
   * Returns access to the data allocated for the vertex buffer. The size of the data type must
   * match the data type used on the GPU.
   */
  template<typename T> MutableSpan<T> data()
  {
    return MutableSpan<uchar>(data_, this->size_alloc_get()).cast<T>();
  }

  /**
   * \brief Update portions of this vertex buffer from a host data block.
   *
   * Each range reads `size` bytes from `data + source_start` and writes them at `dest_start` of
   * this buffer. Source ranges may overlap, but destination ranges must be non-overlapping and
   * within the buffer bounds.
   *
   * \return True if the update was recorded; false if it was rejected (buffer not allocated,
   * device buffer size mismatch, out-of-bounds range, or transfer failure).
   */
  virtual bool update_sub(Span<VertBufUpdateRange> ranges, const void *data) = 0;
  /**
   * Convenience overload writing a single byte range; forwards to the ranged overload.
   *
   * \note The ranged #update_sub overload above is preferred: passing all updates of a group as
   * one range array lets the backends record them as a single command with a single set of
   * barriers.
   */
  bool update_sub(uint start, uint size, const void *data)
  {
    const VertBufUpdateRange range = {.source_start = 0, .dest_start = start, .size = size};
    return update_sub(Span<VertBufUpdateRange>(&range, 1), data);
  }
  /**
   * \brief Copy from part of source vertex buffer into the vertex buffer.
   *
   * \note: format of the vertex buffers should be identical.
   * \note: asserts when the copy range exceeds the used vertex range of either vertex buffer.
   *        Only that range is guaranteed to exist in the device buffer, the remainder of the
   *        allocated space is not uploaded by all backends.
   * \note: both vertex buffers must be uploaded to the GPU with GPU_vertbuf_use before calling.
   *
   * \param source_buf: source vertex buffer to copy data from.
   * \param ranges: the non-empty list of ranges to copy; all ranges must be mutually
   *        non-overlapping in both source and destination.
   */
  virtual void copy_sub(VertBuf &source_buf, Span<VertBufCopyRange> ranges) = 0;
  /**
   * Convenience overload copying a single source/destination range.
   *
   * \note The ranged #copy_sub overload above is preferred: passing all copies of a group as one
   * range array lets the backends record them as a single command with a single set of barriers.
   * This forwards to it with a one-element range list.
   */
  void copy_sub(VertBuf &source_buf,
                uint source_first_vertex,
                uint dest_first_vertex,
                uint vertex_len)
  {
    const VertBufCopyRange range = {source_first_vertex, dest_first_vertex, vertex_len};
    copy_sub(source_buf, Span<VertBufCopyRange>(&range, 1));
  }
  /** Synchronously read the buffer. On failure the destination must not be used. */
  virtual bool read(void *data) const = 0;

 protected:
  virtual void acquire_data() = 0;
  virtual void release_data() = 0;
  virtual bool upload_data() = 0;
};

}  // namespace gpu

/**
 * (Download and) fill data with the data from the vertex buffer.
 * The destination must have room for the complete allocation. Returns false on failure, in which
 * case its contents must not be used. The amount read is unchanged: OpenGL and Metal read the used
 * range, Vulkan reads the complete allocation.
 *
 * Failures of GPU work are only reported for the submission the read waits for: Metal checks the
 * command buffer that contains the copy (with all work still pending in the context), not command
 * buffers that were submitted earlier. OpenGL reports mapping failures only.
 */
bool GPU_vertbuf_read(const gpu::VertBuf *verts, void *data);
/** Same as discard but does not free. */
void GPU_vertbuf_clear(gpu::VertBuf *verts);

/**
 * Avoid gpu::VertBuf data-block being free but not its data.
 */
void GPU_vertbuf_handle_ref_add(gpu::VertBuf *verts);
void GPU_vertbuf_handle_ref_remove(gpu::VertBuf *verts);

void GPU_vertbuf_init_with_format_ex(gpu::VertBuf &verts,
                                     const GPUVertFormat &format,
                                     GPUUsageType);

void GPU_vertbuf_init_build_on_device(gpu::VertBuf &verts,
                                      const GPUVertFormat &format,
                                      uint v_len);

gpu::VertBuf *GPU_vertbuf_create_on_device(const GPUVertFormat &format, uint v_len);

#define GPU_vertbuf_init_with_format(verts, format) \
  GPU_vertbuf_init_with_format_ex(verts, format, GPU_USAGE_STATIC)

/**
 * Create a new allocation, discarding any existing data.
 */
void GPU_vertbuf_data_alloc(gpu::VertBuf &verts, uint v_len);
/**
 * Resize buffer keeping existing data.
 */
void GPU_vertbuf_data_resize(gpu::VertBuf &verts, uint v_len);
/**
 * Set vertex count but does not change allocation.
 * Only this many verts will be uploaded to the GPU and rendered.
 * This is useful for streaming data.
 */
void GPU_vertbuf_data_len_set(gpu::VertBuf &verts, uint v_len);

/**
 * The most important #set_attr variant is the untyped one. Get it right first.
 * It takes a void* so the app developer is responsible for matching their app data types
 * to the vertex attribute's type and component count. They're in control of both, so this
 * should not be a problem.
 */
void GPU_vertbuf_attr_set(gpu::VertBuf *, uint a_idx, uint v_idx, const void *data);

/** Fills a whole vertex (all attributes). Data must match packed layout. */
void GPU_vertbuf_vert_set(gpu::VertBuf *verts, uint v_idx, const void *data);

/**
 * Tightly packed, non interleaved input data.
 */
void GPU_vertbuf_attr_fill(gpu::VertBuf *, uint a_idx, const void *data);

void GPU_vertbuf_attr_fill_stride(gpu::VertBuf *, uint a_idx, uint stride, const void *data);

/**
 * For low level access only.
 *
 * \note This is obsolete, use #VertBuf::data<T>() instead.
 */
struct GPUVertBufRaw {
  uint size;
  uint stride;
  unsigned char *data;
  unsigned char *data_init;
#ifndef NDEBUG
  /* Only for overflow check */
  unsigned char *_data_end;
#endif
};

GPU_INLINE void *GPU_vertbuf_raw_step(GPUVertBufRaw *a)
{
  unsigned char *data = a->data;
  a->data += a->stride;
#ifndef NDEBUG
  BLI_assert(data < a->_data_end);
#endif
  return static_cast<void *>(data);
}

GPU_INLINE uint GPU_vertbuf_raw_used(const GPUVertBufRaw *a)
{
  return ((a->data - a->data_init) / a->stride);
}

void GPU_vertbuf_attr_get_raw_data(gpu::VertBuf *, uint a_idx, GPUVertBufRaw *access);

const GPUVertFormat *GPU_vertbuf_get_format(const gpu::VertBuf *verts);
uint GPU_vertbuf_get_vertex_alloc(const gpu::VertBuf *verts);
uint GPU_vertbuf_get_vertex_len(const gpu::VertBuf *verts);
GPUVertBufStatus GPU_vertbuf_get_status(const gpu::VertBuf *verts);
void GPU_vertbuf_tag_dirty(gpu::VertBuf *verts);

/**
 * Allocate device storage and upload dirty host data. Returns false on failure.
 * Device-only buffers allocate storage without uploading host data.
 * Should be renamed to #GPU_vertbuf_data_upload.
 */
bool GPU_vertbuf_use(gpu::VertBuf *);
void GPU_vertbuf_bind_as_ssbo(gpu::VertBuf *verts, int binding);
void GPU_vertbuf_bind_as_texture(gpu::VertBuf *verts, int binding);

void GPU_vertbuf_wrap_handle(gpu::VertBuf *verts, uint64_t handle);

/**
 * Update a byte range of an uploaded vertex buffer. Returns false on failure, including ranges
 * outside of the uploaded vertices (Vulkan accepts the complete allocation).
 * Use #GPU_vertbuf_use() first to allocate device storage and upload any dirty host data.
 * Success records the transfer; it does not wait for completion.
 */
bool GPU_vertbuf_update_sub(gpu::VertBuf *verts, uint start, uint len, const void *data);

/* Metrics */
uint GPU_vertbuf_get_memory_usage();

/* Macros */
#define GPU_VERTBUF_DISCARD_SAFE(verts) \
  do { \
    if (verts != nullptr) { \
      GPU_vertbuf_discard(verts); \
      verts = nullptr; \
    } \
  } while (0)

}  // namespace blender
