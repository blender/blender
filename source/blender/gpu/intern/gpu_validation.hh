/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 *
 * Validation helpers used by the backends. Kept out of the public `GPU_*.hh` headers: the
 * checks catch caller mistakes and are only useful when recording batched copy commands.
 */

#pragma once

#include "BLI_span.hh"

#include "GPU_index_buffer.hh"
#include "GPU_vertex_buffer.hh"

namespace blender::gpu {
class Shader;

/**
 * Check that every UBO slot the #shader's interface reads from has a UBO bound.
 *
 * Backends must call this when `G.debug & G_DEBUG_GPU` is set; the check itself is not gated.
 * On a missing bind the error is logged for each slot (category `gpu.validation`) and an
 * assert is raised. The log is emitted before the assert so it is also visible in builds where
 * asserts are disabled.
 *
 * \param bound_mask: bitmask of UBO slots with a bound UBO, bit #slot set when the slot is bound.
 * \param info: short description of the caller ("Batch", "Compute", "Immediate").
 */
void gpu_shader_validate_ubo_bindings(const Shader *shader, uint16_t bound_mask, const char *info);

/**
 * Check that the ranges of one or more batched #gpu::VertBuf::copy_sub operations produce a
 * defined copy. The destination ranges must never overlap each other; the source ranges only
 * matter when both buffer arguments are the same object, where the union of all source regions
 * and the union of all destination regions must not overlap either (see vkCmdCopyBuffer and
 * glCopyBufferSubData). Backends must call this when `G.debug & G_DEBUG_GPU` is set; the check
 * itself is not gated. On an overlap the error is logged (category `gpu.validation`) and false
 * returned; the copy is performed regardless so that behavior does not depend on the debug flag,
 * the log points at the caller that produced the undefined batch.
 */
bool gpu_vertbuf_validate_non_overlapping_copy_ranges(VertBuf &dst_buf,
                                                      VertBuf &src_buf,
                                                      Span<VertBufCopyRange> ranges);

/**
 * Check that the ranges of one or more batched #gpu::IndexBuf::copy_sub operations produce a
 * defined copy. The destination ranges must never overlap each other; the source ranges only
 * matter when both buffer arguments are the same object, where the union of all source regions
 * and the union of all destination regions must not overlap either (see vkCmdCopyBuffer and
 * glCopyBufferSubData). Backends must call this when `G.debug & G_DEBUG_GPU` is set; the check
 * itself is not gated. On an overlap the error is logged (category `gpu.validation`) and false
 * returned; the copy is performed regardless so that behavior does not depend on the debug flag,
 * the log points at the caller that produced the undefined batch.
 */
bool gpu_indexbuf_validate_non_overlapping_copy_ranges(IndexBuf &dst_buf,
                                                       IndexBuf &src_buf,
                                                       Span<IndexBufCopyRange> ranges);

}  // namespace blender::gpu
