/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "common.h"

#include <stddef.h>

/**
 * Functions return 0 on success, or an error code. Unlike meshoptimizer, invalid sizes and
 * strides are an error rather than an assert, as input comes from untrusted files.
 */

/** Error code for invalid sizes and strides, distinct from meshoptimizer error codes. */
#define DECODE_INVALID_ARGUMENT -100

API(int)
decodeVertexBuffer(void *destination,
                   size_t vertex_count,
                   size_t vertex_size,
                   const unsigned char *buffer,
                   size_t buffer_size);

API(int)
decodeIndexBuffer(void *destination,
                  size_t index_count,
                  size_t index_size,
                  const unsigned char *buffer,
                  size_t buffer_size);

API(int)
decodeIndexSequence(void *destination,
                    size_t index_count,
                    size_t index_size,
                    const unsigned char *buffer,
                    size_t buffer_size);

API(int)
decodeFilterOct(void *buffer, size_t count, size_t stride);

API(int)
decodeFilterQuat(void *buffer, size_t count, size_t stride);

API(int)
decodeFilterExp(void *buffer, size_t count, size_t stride);

API(int)
decodeFilterColor(void *buffer, size_t count, size_t stride);
