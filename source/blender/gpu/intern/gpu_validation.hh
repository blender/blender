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
 * Check that every SSBO slot the #shader's interface reads from has an SSBO bound.
 *
 * Backends must call this when `G.debug & G_DEBUG_GPU` is set; the check itself is not gated.
 * On a missing bind the error is logged for each slot (category `gpu.validation`) and an
 * assert is raised. The log is emitted before the assert so it is also visible in builds where
 * asserts are disabled.
 *
 * NOTE: This only checks binding. To be valid, the bound SSBO needs to be big enough to feed
 * the data range the shader awaits.
 *
 * \param bound_mask: bitmask of SSBO slots with a bound SSBO, bit #slot set when the slot is
 * bound.
 * \param info: short description of the caller ("Batch", "Compute", "Immediate").
 */
void gpu_shader_validate_ssbo_bindings(const Shader *shader,
                                       uint16_t bound_mask,
                                       const char *info);

/**
 * Check that every TLAS slot the #shader's interface reads from has an acceleration structure
 * bound.
 *
 * Backends must call this when `G.debug & G_DEBUG_GPU` is set; the check itself is not gated.
 * On a missing bind the error is logged for each slot (category `gpu.validation`) and an
 * assert is raised. The log is emitted before the assert so it is also visible in builds where
 * asserts are disabled.
 *
 * NOTE: This only checks binding. To be valid, the bound acceleration structure needs to contain
 * the geometry the shader expects.
 *
 * \param bound_mask: bitmask of TLAS slots with a bound acceleration structure, bit #slot set
 * when the slot is bound.
 * \param info: short description of the caller ("Batch", "Compute", "Immediate").
 */
void gpu_shader_validate_tlas_bindings(const Shader *shader,
                                       uint16_t bound_mask,
                                       const char *info);

/**
 * Check that every texture slot the #shader's interface reads from has a texture bound.
 *
 * Backends must call this when `G.debug & G_DEBUG_GPU` is set; the check itself is not gated.
 * On a missing bind the error is logged for each slot (category `gpu.validation`) and an
 * assert is raised. The log is emitted before the assert so it is also visible in builds where
 * asserts are disabled.
 *
 * NOTE: This only checks binding. To be valid, the bound texture needs to be the same
 * format/target the shader expects.
 *
 * \param bound_mask: bitmask of texture slots with a bound texture, bit #slot set when the
 * slot is bound.
 * \param info: short description of the caller ("Batch", "Compute", "Immediate").
 */
void gpu_shader_validate_texture_bindings(const Shader *shader,
                                          uint64_t bound_mask,
                                          const char *info);

/**
 * Check that every image slot the #shader's interface uses has an image bound.
 *
 * Backends must call this when `G.debug & G_DEBUG_GPU` is set; the check itself is not gated.
 * On a missing bind the error is logged for each slot (category `gpu.validation`) and an
 * assert is raised. The log is emitted before the assert so it is also visible in builds where
 * asserts are disabled.
 *
 * NOTE: This only checks binding. To be valid, the bound image needs to be the same
 * format/target the shader expects.
 *
 * \param bound_mask: bitmask of image slots with a bound image, bit #slot set when the slot is
 * bound.
 * \param info: short description of the caller ("Batch", "Compute", "Immediate").
 */
void gpu_shader_validate_image_bindings(const Shader *shader,
                                        uint8_t bound_mask,
                                        const char *info);

/**
 * Run every resource-binding validation for #shader: SSBO, texture, image, UBO and TLAS binds. See
 * the individual `gpu_shader_validate_*_bindings` functions for the per-resource checks and
 * the meaning of each bound mask. Checks run in that order so all missing bindings of a
 * category are logged before that category's assert.
 *
 * Backends must call this when `G.debug & G_DEBUG_GPU` is set; the checks themselves are not
 * gated.
 *
 * \param info: short description of the caller ("Batch", "Compute", "Immediate").
 */
void gpu_validate_resources(const Shader *shader,
                            uint16_t bound_ssbo_mask,
                            uint64_t bound_texture_mask,
                            uint8_t bound_image_mask,
                            uint16_t bound_ubo_mask,
                            uint16_t bound_tlas_mask,
                            const char *info);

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
 * Check that the destination ranges of one or more batched #gpu::VertBuf::update_sub operations
 * are mutually non-overlapping. The source ranges read from the host data block, where overlapping
 * reads are always well defined, so only the destinations are checked. Backends must call this
 * when `G.debug & G_DEBUG_GPU` is set; the check itself is not gated. On an overlap the error is
 * logged (category `gpu.validation`) and false returned; the update is performed regardless so
 * that behavior does not depend on the debug flag.
 */
bool gpu_vertbuf_validate_non_overlapping_update_ranges(Span<VertBufUpdateRange> ranges);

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

/**
 * Check that the destination ranges of one or more batched #gpu::IndexBuf::update_sub operations
 * are mutually non-overlapping. The source ranges read from the host data block, where overlapping
 * reads are always well defined, so only the destinations are checked. Backends must call this
 * when `G.debug & G_DEBUG_GPU` is set; the check itself is not gated. On an overlap the error is
 * logged (category `gpu.validation`) and false returned; the update is performed regardless so
 * that behavior does not depend on the debug flag.
 */
bool gpu_indexbuf_validate_non_overlapping_update_ranges(Span<IndexBufUpdateRange> ranges);

}  // namespace blender::gpu
