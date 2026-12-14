/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#include "gpu_validation.hh"

#include "BLI_utildefines.hh"
#include "BLI_vector.hh"

#include "CLG_log.h"

#include "gpu_shader_private.hh"

#include <algorithm>

namespace blender::gpu {

static CLG_LogRef LOG = {"gpu.validation"};

void gpu_shader_validate_ubo_bindings(const Shader *shader, uint16_t bound_mask, const char *info)
{
  const ShaderInterface *interface = shader->interface;
  uint16_t missing = interface->enabled_ubo_mask_ & ~bound_mask;
  if (missing == 0) {
    return;
  }
  for (int slot = 0; missing != 0; slot++, missing >>= 1) {
    if ((missing & 1) == 0) {
      continue;
    }
    const ShaderInput *ubo_input = interface->ubo_get(slot);
    CLOG_ERROR(&LOG,
               "Missing UBO bind at slot %d : %s > %s : %s",
               slot,
               shader->name_get().c_str(),
               interface->input_name_get(ubo_input),
               info);
  }
  BLI_assert_msg(false, "Missing UBO bind, the slot is logged above");
}

void gpu_shader_validate_ssbo_bindings(const Shader *shader, uint16_t bound_mask, const char *info)
{
  const ShaderInterface *interface = shader->interface;
  uint16_t missing = interface->enabled_ssbo_mask_ & ~bound_mask;
  if (missing == 0) {
    return;
  }
  for (int slot = 0; missing != 0; slot++, missing >>= 1) {
    if ((missing & 1) == 0) {
      continue;
    }
    const ShaderInput *ssbo_input = interface->ssbo_get(slot);
    CLOG_ERROR(&LOG,
               "Missing SSBO bind at slot %d : %s > %s : %s",
               slot,
               shader->name_get().c_str(),
               interface->input_name_get(ssbo_input),
               info);
  }
  BLI_assert_msg(false, "Missing SSBO bind, the slot is logged above");
}

void gpu_shader_validate_tlas_bindings(const Shader *shader, uint16_t bound_mask, const char *info)
{
  const ShaderInterface *interface = shader->interface;
  uint16_t missing = interface->enabled_tlas_mask_ & ~bound_mask;
  if (missing == 0) {
    return;
  }
  for (int slot = 0; missing != 0; slot++, missing >>= 1) {
    if ((missing & 1) == 0) {
      continue;
    }
    const ShaderInput *tlas_input = interface->tlas_get(slot);
    CLOG_ERROR(&LOG,
               "Missing TLAS bind at slot %d : %s > %s : %s",
               slot,
               shader->name_get().c_str(),
               interface->input_name_get(tlas_input),
               info);
  }
  BLI_assert_msg(false, "Missing TLAS bind, the slot is logged above");
}

void gpu_shader_validate_texture_bindings(const Shader *shader,
                                          uint64_t bound_mask,
                                          const char *info)
{
  const ShaderInterface *interface = shader->interface;
  uint64_t missing = interface->enabled_tex_mask_ & ~bound_mask;
  if (missing == 0) {
    return;
  }
  for (int slot = 0; missing != 0; slot++, missing >>= 1) {
    if ((missing & 1) == 0) {
      continue;
    }
    /* FIXME: texture_get might return an image input instead. */
    const ShaderInput *tex_input = interface->texture_get(slot);
    CLOG_ERROR(&LOG,
               "Missing Texture bind at slot %d : %s > %s : %s",
               slot,
               shader->name_get().c_str(),
               interface->input_name_get(tex_input),
               info);
  }
  BLI_assert_msg(false, "Missing Texture bind, the slot is logged above");
}

void gpu_shader_validate_image_bindings(const Shader *shader, uint8_t bound_mask, const char *info)
{
  const ShaderInterface *interface = shader->interface;
  uint8_t missing = interface->enabled_ima_mask_ & ~bound_mask;
  if (missing == 0) {
    return;
  }
  for (int slot = 0; missing != 0; slot++, missing >>= 1) {
    if ((missing & 1) == 0) {
      continue;
    }
    /* NOTE: Images share the uniform input list with samplers, and Vulkan stores them with an
     * offset binding, so texture_get may return a sampler or nothing at all. */
    const ShaderInput *ima_input = interface->texture_get(slot);
    const char *ima_name = (ima_input != nullptr) ? interface->input_name_get(ima_input) : "";
    CLOG_ERROR(&LOG,
               "Missing Image bind at slot %d : %s > %s : %s",
               slot,
               shader->name_get().c_str(),
               ima_name,
               info);
  }
  BLI_assert_msg(false, "Missing Image bind, the slot is logged above");
}

void gpu_validate_resources(const Shader *shader,
                            uint16_t bound_ssbo_mask,
                            uint64_t bound_texture_mask,
                            uint8_t bound_image_mask,
                            uint16_t bound_ubo_mask,
                            uint16_t bound_tlas_mask,
                            const char *info)
{
  gpu_shader_validate_ssbo_bindings(shader, bound_ssbo_mask, info);
  gpu_shader_validate_texture_bindings(shader, bound_texture_mask, info);
  gpu_shader_validate_image_bindings(shader, bound_image_mask, info);
  gpu_shader_validate_ubo_bindings(shader, bound_ubo_mask, info);
  gpu_shader_validate_tlas_bindings(shader, bound_tlas_mask, info);
}

namespace {

/** Byte interval of a copy, half-open: `[lo, hi)`. Zero-length copies are empty intervals and
 * never overlap anything. */
struct Interval {
  uint64_t lo;
  uint64_t hi;
};

/**
 * Shared pairwise overlap check for the vertbuf and indexbuf validators. The intervals are
 * computed in bytes by the callers.
 *
 * Only the destination ranges decide whether the copy has a defined result between two
 * different buffers: two copies writing the same bytes race, while reading the same source
 * bytes twice is well defined.
 *
 * \param same_buffer: when source and destination are the same buffer, the source ranges matter
 * as well: the copy is only well defined when the union of all source regions and the union of
 * all destination regions do not overlap (see vkCmdCopyBuffer and glCopyBufferSubData).
 */
bool validate_intervals(Span<Interval> src_intervals,
                        Span<Interval> dst_intervals,
                        bool same_buffer,
                        const char *function_name)
{
  const auto intervals_overlap = [](const Interval &a, const Interval &b) {
    return std::max(a.lo, b.lo) < std::min(a.hi, b.hi);
  };
  const int range_len = src_intervals.size();
  const int dst_range_len = dst_intervals.size();
  for (const int i : IndexRange(dst_range_len)) {
    for (const int j : IndexRange::from_begin_end(i + 1, dst_range_len)) {
      if (intervals_overlap(dst_intervals[i], dst_intervals[j])) {
        CLOG_ERROR(&LOG,
                   "%s: ranges %d and %d overlap in the %s buffer (caller must split the "
                   "copy_sub batches)",
                   function_name,
                   i,
                   j,
                   "destination");
        return false;
      }
    }
  }
  if (same_buffer) {
    for (const int i : IndexRange(range_len)) {
      for (const int j : IndexRange::from_begin_end(i + 1, range_len)) {
        if (intervals_overlap(src_intervals[i], src_intervals[j])) {
          CLOG_ERROR(&LOG,
                     "%s: ranges %d and %d overlap in the %s buffer (caller must split the "
                     "copy_sub batches)",
                     function_name,
                     i,
                     j,
                     "source");
          return false;
        }
      }
    }
    /* Not symmetric: compare every source against every destination. */
    for (const int i : IndexRange(range_len)) {
      for (const int j : IndexRange(range_len)) {
        if (intervals_overlap(src_intervals[i], dst_intervals[j])) {
          CLOG_ERROR(&LOG,
                     "%s: ranges %d and %d overlap in the %s buffer (caller must split the "
                     "copy_sub batches)",
                     function_name,
                     i,
                     j,
                     "source/destination");
          return false;
        }
      }
    }
  }
  return true;
}

}  // namespace

bool gpu_vertbuf_validate_non_overlapping_copy_ranges(VertBuf &dst_buf,
                                                      VertBuf &src_buf,
                                                      Span<VertBufCopyRange> ranges)
{
  const size_t stride_src = src_buf.format.stride;
  const size_t stride_dst = dst_buf.format.stride;
  Vector<Interval> src_intervals;
  Vector<Interval> dst_intervals;
  src_intervals.reserve(ranges.size());
  dst_intervals.reserve(ranges.size());
  for (const VertBufCopyRange &range : ranges) {
    const uint64_t src_lo = uint64_t(range.source_first_vertex) * stride_src;
    const uint64_t dst_lo = uint64_t(range.dest_first_vertex) * stride_dst;
    const uint64_t size = uint64_t(range.vertex_len) * stride_src;
    src_intervals.append({src_lo, src_lo + size});
    dst_intervals.append({dst_lo, dst_lo + size});
  }
  return validate_intervals(src_intervals,
                            dst_intervals,
                            &src_buf == &dst_buf,
                            "gpu_vertbuf_validate_non_overlapping_copy_ranges");
}

bool gpu_indexbuf_validate_non_overlapping_copy_ranges(IndexBuf &dst_buf,
                                                       IndexBuf &src_buf,
                                                       Span<IndexBufCopyRange> ranges)
{
  const size_t stride_src = to_bytesize(src_buf.index_type());
  const size_t stride_dst = to_bytesize(dst_buf.index_type());
  Vector<Interval> src_intervals;
  Vector<Interval> dst_intervals;
  src_intervals.reserve(ranges.size());
  dst_intervals.reserve(ranges.size());
  for (const IndexBufCopyRange &range : ranges) {
    const uint64_t src_lo = uint64_t(range.source_first_index) * stride_src;
    const uint64_t dst_lo = uint64_t(range.dest_first_index) * stride_dst;
    const uint64_t size = uint64_t(range.index_len) * stride_src;
    src_intervals.append({src_lo, src_lo + size});
    dst_intervals.append({dst_lo, dst_lo + size});
  }
  return validate_intervals(src_intervals,
                            dst_intervals,
                            &src_buf == &dst_buf,
                            "gpu_indexbuf_validate_non_overlapping_copy_ranges");
}

bool gpu_vertbuf_validate_non_overlapping_update_ranges(Span<VertBufUpdateRange> ranges)
{
  Vector<Interval> dst_intervals;
  dst_intervals.reserve(ranges.size());
  for (const VertBufUpdateRange &range : ranges) {
    const uint64_t lo = uint64_t(range.dest_start);
    dst_intervals.append({lo, lo + range.size});
  }
  const Vector<Interval> empty_src_intervals;
  return validate_intervals(empty_src_intervals,
                            dst_intervals,
                            false,
                            "gpu_vertbuf_validate_non_overlapping_update_ranges");
}

bool gpu_indexbuf_validate_non_overlapping_update_ranges(Span<IndexBufUpdateRange> ranges)
{
  Vector<Interval> dst_intervals;
  dst_intervals.reserve(ranges.size());
  for (const IndexBufUpdateRange &range : ranges) {
    const uint64_t lo = uint64_t(range.dest_start);
    dst_intervals.append({lo, lo + range.size});
  }
  const Vector<Interval> empty_src_intervals;
  return validate_intervals(empty_src_intervals,
                            dst_intervals,
                            false,
                            "gpu_indexbuf_validate_non_overlapping_update_ranges");
}

}  // namespace blender::gpu
