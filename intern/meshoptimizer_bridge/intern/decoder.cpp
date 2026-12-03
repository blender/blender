/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "decoder.h"

#include <meshoptimizer.h>

/* All input must be validated to handle potentially corrupt files. */
static bool valid_vertex_size(const size_t size)
{
  return size > 0 && size <= 256 && size % 4 == 0;
}

static bool valid_index_size(const size_t size)
{
  return size == 2 || size == 4;
}

int decodeVertexBuffer(void *destination,
                       size_t vertex_count,
                       size_t vertex_size,
                       const unsigned char *buffer,
                       size_t buffer_size)
{
  if (!valid_vertex_size(vertex_size)) {
    return DECODE_INVALID_ARGUMENT;
  }
  return meshopt_decodeVertexBuffer(destination, vertex_count, vertex_size, buffer, buffer_size);
}

int decodeIndexBuffer(void *destination,
                      size_t index_count,
                      size_t index_size,
                      const unsigned char *buffer,
                      size_t buffer_size)
{
  if (!valid_index_size(index_size) || index_count % 3 != 0) {
    return DECODE_INVALID_ARGUMENT;
  }
  return meshopt_decodeIndexBuffer(destination, index_count, index_size, buffer, buffer_size);
}

int decodeIndexSequence(void *destination,
                        size_t index_count,
                        size_t index_size,
                        const unsigned char *buffer,
                        size_t buffer_size)
{
  if (!valid_index_size(index_size)) {
    return DECODE_INVALID_ARGUMENT;
  }
  return meshopt_decodeIndexSequence(destination, index_count, index_size, buffer, buffer_size);
}

int decodeFilterOct(void *buffer, size_t count, size_t stride)
{
  if (stride != 4 && stride != 8) {
    return DECODE_INVALID_ARGUMENT;
  }
  meshopt_decodeFilterOct(buffer, count, stride);
  return 0;
}

int decodeFilterQuat(void *buffer, size_t count, size_t stride)
{
  if (stride != 8) {
    return DECODE_INVALID_ARGUMENT;
  }
  meshopt_decodeFilterQuat(buffer, count, stride);
  return 0;
}

int decodeFilterExp(void *buffer, size_t count, size_t stride)
{
  if (stride == 0 || stride % 4 != 0) {
    return DECODE_INVALID_ARGUMENT;
  }
  meshopt_decodeFilterExp(buffer, count, stride);
  return 0;
}

int decodeFilterColor(void *buffer, size_t count, size_t stride)
{
  if (stride != 4 && stride != 8) {
    return DECODE_INVALID_ARGUMENT;
  }
  meshopt_decodeFilterColor(buffer, count, stride);
  return 0;
}
