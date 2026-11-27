/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup gpu
 */

#include "gpu_validation.hh"

#include "BLI_vector.hh"

#include "CLG_log.h"

#include <algorithm>

namespace blender::gpu {

static CLG_LogRef LOG = {"gpu.buffer"};

bool gpu_vertbuf_validate_non_overlapping_copy_ranges(VertBuf &dst_buf,
                                                       VertBuf &src_buf,
                                                       Span<VertBufCopyRange> ranges)
{
  /* Byte intervals of every copy, in the source and in the destination buffer. Zero-length
   * ranges are empty intervals and never overlap anything. */
  struct Interval {
    uint64_t lo;
    uint64_t hi;
  };
  const size_t stride_src = src_buf.format.stride;
  const size_t stride_dst = dst_buf.format.stride;
  const int range_len = ranges.size();
  Vector<Interval> src_intervals;
  Vector<Interval> dst_intervals;
  src_intervals.reserve(range_len);
  dst_intervals.reserve(range_len);
  for (const VertBufCopyRange &range : ranges) {
    const uint64_t src_lo = uint64_t(range.source_first_vertex) * stride_src;
    const uint64_t dst_lo = uint64_t(range.dest_first_vertex) * stride_dst;
    const uint64_t size = uint64_t(range.vertex_len) * stride_src;
    src_intervals.append({src_lo, src_lo + size});
    dst_intervals.append({dst_lo, dst_lo + size});
  }
  const auto intervals_overlap = [](const Interval &a, const Interval &b) {
    return std::max(a.lo, b.lo) < std::min(a.hi, b.hi);
  };
  /* Only the destination ranges decide whether the copy has a defined result: two copies
   * writing the same bytes race, while reading the same source bytes twice is well defined. */
  for (const int i : IndexRange(range_len)) {
    for (const int j : IndexRange::from_begin_end(i + 1, range_len)) {
      if (intervals_overlap(dst_intervals[i], dst_intervals[j])) {
        CLOG_ERROR(&LOG,
                   "gpu_vertbuf_validate_non_overlapping_copy_ranges: ranges %d and %d overlap in "
                   "the %s buffer (caller must split the copy_sub batches)",
                   i,
                   j,
                   "destination");
        return false;
      }
    }
  }
  if (&src_buf == &dst_buf) {
    /* A copy within a single buffer is only well defined when the union of all source regions
     * and the union of all destination regions do not overlap (see vkCmdCopyBuffer and
     * glCopyBufferSubData), so the source ranges matter there as well. */
    for (const int i : IndexRange(range_len)) {
      for (const int j : IndexRange::from_begin_end(i + 1, range_len)) {
        if (intervals_overlap(src_intervals[i], src_intervals[j])) {
          CLOG_ERROR(&LOG,
                     "gpu_vertbuf_validate_non_overlapping_copy_ranges: ranges %d and %d overlap in "
                     "the %s buffer (caller must split the copy_sub batches)",
                     i,
                     j,
                     "source");
          return false;
        }
      }
    }
    for (const int i : IndexRange(range_len)) {
      for (const int j : IndexRange::from_begin_end(i, range_len)) {
        if (intervals_overlap(src_intervals[i], dst_intervals[j])) {
          CLOG_ERROR(&LOG,
                     "gpu_vertbuf_validate_non_overlapping_copy_ranges: ranges %d and %d overlap "
                     "in the %s buffer (caller must split the copy_sub batches)",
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

}  // namespace blender::gpu
