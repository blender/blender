/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bli
 */

#include <bit>
#include <fmt/format.h>
#include <fmt/ranges.h>
#include <iostream>

#include "BLI_array.hh"
#include "BLI_array_utils.hh"
#include "BLI_bit_bool_conversion.hh"
#include "BLI_bit_span_ops.hh"
#include "BLI_enumerable_thread_specific.hh"
#include "BLI_index_mask.hh"
#include "BLI_index_mask_expression.hh"
#include "BLI_index_ranges_builder.hh"
#include "BLI_math_base.hh"
#include "BLI_rand.hh"
#include "BLI_set.hh"
#include "BLI_simd.hh"
#include "BLI_sort.hh"
#include "BLI_task.hh"
#include "BLI_threads.hh"
#include "BLI_vector_set.hh"
#include "BLI_virtual_array.hh"

#include "BLI_strict_flags.hh" /* IWYU pragma: keep. Keep last. */

namespace blender::index_mask {

template<typename T> void build_reverse_map(const IndexMask &mask, MutableSpan<T> r_map)
{
#ifndef NDEBUG
  /* Catch errors with asserts in debug builds. */
  r_map.fill(-1);
#endif
  BLI_assert(r_map.size() >= mask.min_array_size());
  mask.foreach_index_optimized<T>([&](const T src, const T dst) { r_map[src] = dst; },
                                  exec_mode::grain_size(4096));
}

template void build_reverse_map<int>(const IndexMask &mask, MutableSpan<int> r_map);

std::array<int16_t, max_segment_size> build_static_indices_array()
{
  std::array<int16_t, max_segment_size> data;
  for (int16_t i = 0; i < max_segment_size; i++) {
    data[size_t(i)] = i;
  }
  return data;
}

const IndexMask &get_static_index_mask_for_min_size(const int64_t min_size)
{
  static constexpr int64_t size_shift = 31;
  static constexpr int64_t max_size = (int64_t(1) << size_shift);      /* 2'147'483'648 */
  static constexpr int64_t segments_num = max_size / max_segment_size; /*       131'072 */

  /* Make sure we are never requesting a size that's larger than what was statically allocated.
   * If that's ever needed, we can either increase #size_shift or dynamically allocate an even
   * larger mask. */
  BLI_assert(min_size <= max_size);
  UNUSED_VARS_NDEBUG(min_size);

  static IndexMask static_mask = []() {
    static Array<const int16_t *> indices_by_segment(segments_num);
    /* The offsets and cumulative segment sizes array contain the same values here, so just use a
     * single array for both. */
    static Array<int64_t> segment_offsets(segments_num + 1);

    static const int16_t *static_offsets = get_static_indices_array().data();

    /* Isolate because the mutex protecting the initialization of #static_mask is locked. */
    threading::isolate_task([&]() {
      threading::parallel_for(IndexRange(segments_num), 1024, [&](const IndexRange range) {
        for (const int64_t segment_i : range) {
          indices_by_segment[segment_i] = static_offsets;
          segment_offsets[segment_i] = segment_i * max_segment_size;
        }
      });
    });
    segment_offsets.last() = max_size;

    IndexMask mask;
    IndexMaskData &data = mask.data_for_inplace_construction();
    data.indices_num_ = max_size;
    data.segments_num_ = segments_num;
    data.indices_by_segment_ = indices_by_segment.data();
    data.segment_offsets_ = segment_offsets.data();
    data.cumulative_segment_sizes_ = segment_offsets.data();
    data.begin_index_in_segment_ = 0;
    data.end_index_in_segment_ = max_segment_size;

    return mask;
  }();
  return static_mask;
}

std::ostream &operator<<(std::ostream &stream, const IndexMask &mask)
{
  Array<int64_t> indices(mask.size());
  mask.to_indices<int64_t>(indices);
  Vector<std::variant<IndexRange, Span<int64_t>>> segments;
  unique_sorted_indices::split_to_ranges_and_spans<int64_t>(indices, 8, segments);
  Vector<std::string> parts;
  for (const std::variant<IndexRange, Span<int64_t>> &segment : segments) {
    if (std::holds_alternative<IndexRange>(segment)) {
      const IndexRange range = std::get<IndexRange>(segment);
      parts.append(fmt::format("{}-{}", range.first(), range.last()));
    }
    else {
      const Span<int64_t> segment_indices = std::get<Span<int64_t>>(segment);
      parts.append(fmt::format("{}", fmt::join(segment_indices, ", ")));
    }
  }
  stream << fmt::format("(Size: {} | {})", mask.size(), fmt::join(parts, ", "));
  return stream;
}

IndexMask IndexMask::slice(const int64_t start, const int64_t size) const
{
  if (size == 0) {
    return {};
  }
  const RawMaskIterator first_it = this->index_to_iterator(start);
  const RawMaskIterator last_it = this->index_to_iterator(start + size - 1);

  IndexMask sliced = *this;
  sliced.indices_num_ = size;
  sliced.segments_num_ = last_it.segment_i - first_it.segment_i + 1;
  sliced.indices_by_segment_ += first_it.segment_i;
  sliced.segment_offsets_ += first_it.segment_i;
  sliced.cumulative_segment_sizes_ += first_it.segment_i;
  sliced.begin_index_in_segment_ = first_it.index_in_segment;
  sliced.end_index_in_segment_ = last_it.index_in_segment + 1;
  return sliced;
}

IndexMask IndexMask::slice(const RawMaskIterator first_it,
                           const RawMaskIterator last_it,
                           const int64_t size) const
{
  BLI_assert(this->iterator_to_index(last_it) - this->iterator_to_index(first_it) + 1 == size);
  IndexMask sliced = *this;
  sliced.indices_num_ = size;
  sliced.segments_num_ = last_it.segment_i - first_it.segment_i + 1;
  sliced.indices_by_segment_ += first_it.segment_i;
  sliced.segment_offsets_ += first_it.segment_i;
  sliced.cumulative_segment_sizes_ += first_it.segment_i;
  sliced.begin_index_in_segment_ = first_it.index_in_segment;
  sliced.end_index_in_segment_ = last_it.index_in_segment + 1;
  return sliced;
}

IndexMask IndexMask::slice_content(const IndexRange range) const
{
  return this->slice_content(range.start(), range.size());
}

IndexMask IndexMask::slice_content(const int64_t start, const int64_t size) const
{
  if (size <= 0) {
    return {};
  }
  const std::optional<RawMaskIterator> first_it = this->find_larger_equal(start);
  const std::optional<RawMaskIterator> last_it = this->find_smaller_equal(start + size - 1);
  if (!first_it || !last_it) {
    return {};
  }
  const int64_t first_index = this->iterator_to_index(*first_it);
  const int64_t last_index = this->iterator_to_index(*last_it);
  if (last_index < first_index) {
    return {};
  }
  const int64_t sliced_mask_size = last_index - first_index + 1;
  return this->slice(*first_it, *last_it, sliced_mask_size);
}

IndexMask IndexMask::slice_and_shift(const IndexRange range,
                                     const int64_t offset,
                                     LinearAllocator<> &memory) const
{
  return this->slice_and_shift(range.start(), range.size(), offset, memory);
}

IndexMask IndexMask::slice_and_shift(const int64_t start,
                                     const int64_t size,
                                     const int64_t offset,
                                     LinearAllocator<> &memory) const
{
  if (size == 0) {
    return {};
  }
  if (std::optional<IndexRange> range = this->to_range()) {
    return range->slice(start, size).shift(offset);
  }
  return this->slice(start, size).shift(offset, memory);
}

IndexMask IndexMask::shift(const int64_t offset, LinearAllocator<> &memory) const
{
  if (indices_num_ == 0) {
    return {};
  }
  BLI_assert(this->first() + offset >= 0);
  if (offset == 0) {
    return *this;
  }
  if (std::optional<IndexRange> range = this->to_range()) {
    return range->shift(offset);
  }
  IndexMask shifted_mask = *this;
  MutableSpan<int64_t> new_segment_offsets = memory.allocate_array<int64_t>(segments_num_);
  for (const int64_t i : IndexRange(segments_num_)) {
    new_segment_offsets[i] = segment_offsets_[i] + offset;
  }
  shifted_mask.segment_offsets_ = new_segment_offsets.data();
  return shifted_mask;
}

int64_t consolidate_index_mask_segments(MutableSpan<IndexMaskSegment> segments,
                                        LinearAllocator<> & /*memory*/)
{
  if (segments.is_empty()) {
    return 0;
  }

  const Span<int16_t> static_indices = get_static_indices_array();

  /* TODO: Support merging non-range segments in some cases as well. */
  int64_t group_start_segment_i = 0;
  int64_t group_first = segments[0][0];
  int64_t group_last = segments[0].last();
  bool group_as_range = unique_sorted_indices::non_empty_is_range(segments[0].base_span());

  auto finish_group = [&](const int64_t last_segment_i) {
    if (group_start_segment_i == last_segment_i) {
      return;
    }
    /* Join multiple ranges together into a bigger range. */
    const IndexRange range = IndexRange::from_begin_end_inclusive(group_first, group_last);
    segments[group_start_segment_i] = IndexMaskSegment(range[0],
                                                       static_indices.take_front(range.size()));
    for (int64_t i = group_start_segment_i + 1; i <= last_segment_i; i++) {
      segments[i] = {};
    }
  };

  for (const int64_t segment_i : segments.index_range().drop_front(1)) {
    const IndexMaskSegment segment = segments[segment_i];
    const std::optional<IndexRange> segment_base_range =
        unique_sorted_indices::non_empty_as_range_try(segment.base_span());
    const bool segment_is_range = segment_base_range.has_value();

    if (group_as_range && segment_is_range) {
      if (group_last + 1 == segment[0]) {
        if (segment.last() - group_first + 1 < max_segment_size) {
          /* Can combine previous and current range. */
          group_last = segment.last();
          continue;
        }
      }
    }
    finish_group(segment_i - 1);

    group_start_segment_i = segment_i;
    group_first = segment[0];
    group_last = segment.last();
    group_as_range = segment_is_range;
  }
  finish_group(segments.size() - 1);

  /* Remove all segments that have been merged into previous segments. */
  const int64_t new_segments_num = std::remove_if(segments.begin(),
                                                  segments.end(),
                                                  [](const IndexMaskSegment segment) {
                                                    return segment.is_empty();
                                                  }) -
                                   segments.begin();
  return new_segments_num;
}

IndexMask IndexMask::from_segments(const Span<IndexMaskSegment> segments,
                                   LinearAllocator<> &memory)
{
  if (segments.is_empty()) {
    return {};
  }
#ifndef NDEBUG
  {
    int64_t last_index = segments[0].last();
    for (const IndexMaskSegment &segment : segments.drop_front(1)) {
      BLI_assert(std::is_sorted(segment.base_span().begin(), segment.base_span().end()));
      BLI_assert(last_index < segment[0]);
      last_index = segment.last();
    }
  }
#endif
  const int64_t segments_num = segments.size();

  /* Allocate buffers for the mask. */
  MutableSpan<const int16_t *> indices_by_segment = memory.allocate_array<const int16_t *>(
      segments_num);
  MutableSpan<int64_t> segment_offsets = memory.allocate_array<int64_t>(segments_num);
  MutableSpan<int64_t> cumulative_segment_sizes = memory.allocate_array<int64_t>(segments_num + 1);

  /* Fill buffers. */
  cumulative_segment_sizes[0] = 0;
  for (const int64_t segment_i : segments.index_range()) {
    const IndexMaskSegment segment = segments[segment_i];
    indices_by_segment[segment_i] = segment.base_span().data();
    segment_offsets[segment_i] = segment.offset();
    cumulative_segment_sizes[segment_i + 1] = cumulative_segment_sizes[segment_i] + segment.size();
  }

  /* Initialize mask. */
  IndexMask mask;
  IndexMaskData &data = mask.data_for_inplace_construction();
  data.indices_num_ = cumulative_segment_sizes.last();
  data.segments_num_ = segments_num;
  data.indices_by_segment_ = indices_by_segment.data();
  data.segment_offsets_ = segment_offsets.data();
  data.cumulative_segment_sizes_ = cumulative_segment_sizes.data();
  data.begin_index_in_segment_ = 0;
  data.end_index_in_segment_ = segments.last().size();
  return mask;
}

/**
 * Split the indices into segments. Afterwards, the indices referenced by #r_segments are either
 * owned by #allocator or statically allocated.
 */
template<typename T, int64_t InlineBufferSize>
static void segments_from_indices(const Span<T> indices,
                                  LinearAllocator<> &allocator,
                                  Vector<IndexMaskSegment, InlineBufferSize> &r_segments)
{
  Vector<std::variant<IndexRange, Span<T>>, 16> segments;

  for (int64_t start = 0; start < indices.size(); start += max_segment_size) {
    /* Slice to make sure that each segment is no longer than #max_segment_size. */
    const Span<T> indices_slice = indices.slice_safe(start, max_segment_size);
    unique_sorted_indices::split_to_ranges_and_spans<T>(indices_slice, 64, segments);
  }

  const Span<int16_t> static_indices = get_static_indices_array();
  for (const auto &segment : segments) {
    if (std::holds_alternative<IndexRange>(segment)) {
      const IndexRange segment_range = std::get<IndexRange>(segment);
      r_segments.append_as(segment_range.start(), static_indices.take_front(segment_range.size()));
    }
    else {
      Span<T> segment_indices = std::get<Span<T>>(segment);
      MutableSpan<int16_t> offset_indices = allocator.allocate_array<int16_t>(
          segment_indices.size());
      while (!segment_indices.is_empty()) {
        const int64_t offset = segment_indices[0];
        const int64_t next_segment_size = binary_search::first_if(
            segment_indices.take_front(max_segment_size),
            [&](const T value) { return value - offset >= max_segment_size; });
        for (const int64_t i : IndexRange(next_segment_size)) {
          const int64_t offset_index = segment_indices[i] - offset;
          BLI_assert(offset_index < max_segment_size);
          offset_indices[i] = int16_t(offset_index);
        }
        r_segments.append_as(offset, offset_indices.take_front(next_segment_size));
        segment_indices = segment_indices.drop_front(next_segment_size);
        offset_indices = offset_indices.drop_front(next_segment_size);
      }
    }
  }
}

/**
 * Utility to generate segments on multiple threads and to reduce the result in the end.
 */
struct ParallelSegmentsCollector {
  struct LocalData {
    LinearAllocator<> allocator;
    Vector<IndexMaskSegment, 16> segments;
  };

  threading::EnumerableThreadSpecific<LocalData> data_by_thread;

  /**
   * Move ownership of memory allocated from all threads to #main_allocator. Also, extend
   * #main_segments with the segments created on each thread. The segments are also sorted to make
   * sure that they are in the correct order.
   */
  void reduce(LinearAllocator<> &main_allocator, Vector<IndexMaskSegment, 16> &main_segments)
  {
    for (LocalData &data : this->data_by_thread) {
      main_allocator.transfer_ownership_from(data.allocator);
      main_segments.extend(data.segments);
    }
    parallel_sort(main_segments.begin(),
                  main_segments.end(),
                  [](const IndexMaskSegment a, const IndexMaskSegment b) { return a[0] < b[0]; });
  }
};

IndexMask IndexMask::complement(const IndexMask &universe, LinearAllocator<> &memory) const
{
  if (this->is_empty()) {
    return universe;
  }
  ExprBuilder builder;
  const Expr &expr = builder.subtract(&universe, {this});
  return evaluate_expression(expr, memory);
}

template<typename T>
IndexMask IndexMask::from_indices(const Span<T> indices, LinearAllocator<> &memory)
{
  if (indices.is_empty()) {
    return {};
  }
  if (const std::optional<IndexRange> range = unique_sorted_indices::non_empty_as_range_try(
          indices))
  {
    /* Fast case when the indices encode a single range. */
    return *range;
  }

  Vector<IndexMaskSegment, 16> segments;

  constexpr int64_t min_grain_size = 4096;
  constexpr int64_t max_grain_size = max_segment_size;
  if (indices.size() <= min_grain_size) {
    segments_from_indices(indices, memory, segments);
  }
  else {
    const int64_t threads_num = BLI_system_thread_count();
    /* Can be faster with a larger grain size, but only when there are enough indices. */
    const int64_t grain_size = std::clamp(
        indices.size() / (threads_num * 4), min_grain_size, max_grain_size);

    ParallelSegmentsCollector segments_collector;
    threading::parallel_for(indices.index_range(), grain_size, [&](const IndexRange range) {
      ParallelSegmentsCollector::LocalData &local_data = segments_collector.data_by_thread.local();
      segments_from_indices(indices.slice(range), local_data.allocator, local_data.segments);
    });
    segments_collector.reduce(memory, segments);
  }
  const int64_t consolidated_segments_num = consolidate_index_mask_segments(segments, memory);
  segments.resize(consolidated_segments_num);
  return IndexMask::from_segments(segments, memory);
}

IndexMask IndexMask::from_bits(const BitSpan bits, LinearAllocator<> &memory)
{
  return IndexMask::from_bits(bits.index_range(), bits, memory);
}

/** For every byte, the indices of its set bits, ordered to the front. */
static constexpr std::array<std::array<uint8_t, 8>, 256> SET_BITS_IN_BYTE_TABLE = []() {
  std::array<std::array<uint8_t, 8>, 256> table{};
  for (size_t byte = 0; byte < 256; byte++) {
    size_t count = 0;
    for (uint8_t bit = 0; bit < 8; bit++) {
      if (byte & (size_t(1) << bit)) {
        table[byte][count++] = bit;
      }
    }
  }
  return table;
}();

/**
 * Write the index of every set bit, with an added offset.
 * \param r_indices: Up to #SET_BITS_OVERSHOOT values after the actual indices may be overwritten.
 * \return The number of set bits.
 */
static constexpr int64_t SET_BITS_OVERSHOOT = 8;
static int64_t set_bits_to_indices(bits::BitInt value, const int16_t offset, int16_t *r_indices)
{
  const int64_t count = count_bits_uint64(value);
#if BLI_HAVE_SSE2
  /* With more set bits it's cheaper to handle a fixed number of bytes than individual bits. */
  if (count > 4) {
    const __m128i zero = _mm_setzero_si128();
    __m128i byte_offset = _mm_set1_epi16(offset);
    for ([[maybe_unused]] const int64_t byte_i : IndexRange(sizeof(bits::BitInt))) {
      const uint8_t byte = uint8_t(value);
      const __m128i indices = _mm_loadl_epi64(
          reinterpret_cast<const __m128i *>(SET_BITS_IN_BYTE_TABLE[byte].data()));
      _mm_storeu_si128(reinterpret_cast<__m128i *>(r_indices),
                       _mm_add_epi16(_mm_unpacklo_epi8(indices, zero), byte_offset));
      r_indices += count_bits_i(byte);
      byte_offset = _mm_add_epi16(byte_offset, _mm_set1_epi16(8));
      value >>= 8;
    }
    return count;
  }
#endif
  while (value != 0) {
    *r_indices++ = int16_t(offset + int16_t(bitscan_forward_uint64(value)));
    value &= value - 1;
  }
  return count;
}

void bits_to_mask_segments(const BoundedBitSpan bits,
                           const int64_t offset,
                           LinearAllocator<> &allocator,
                           Vector<IndexMaskSegment, 16> &r_segments)
{
  using bits::BitInt;
  using bits::BitsPerInt;
  BLI_assert(bits.offset() == 0);
  BLI_assert(bits.size() <= max_segment_size);
  constexpr BitInt all_set = ~BitInt(0);
  const Span<BitInt> ints(bits.data(), ceil_division<int64_t>(bits.size(), BitsPerInt));

  /* Gather indices in a local buffer first because the final size is not known yet. */
  std::array<int16_t, max_segment_size + SET_BITS_OVERSHOOT> indices;
  const Span<int16_t> static_indices = get_static_indices_array();
  int64_t indices_num = 0;
  auto finish_indices_segment = [&]() {
    if (indices_num == 0) {
      return;
    }
    const Span<int16_t> segment(indices.data(), indices_num);
    if (const std::optional<IndexRange> range = unique_sorted_indices::non_empty_as_range_try(
            segment))
    {
      r_segments.append_as(offset, static_indices.slice(*range));
    }
    else {
      r_segments.append_as(offset, allocator.construct_array_copy(segment));
    }
    indices_num = 0;
  };

  /* Bits at the start of the next integer that are already part of the previous range. */
  BitInt handled_bits = 0;
  for (int64_t int_i = 0; int_i < ints.size();) {
    if (ints[int_i] != all_set) {
      const BitInt value = ints[int_i] & ~handled_bits;
      handled_bits = 0;
      if (value != 0) {
        indices_num += set_bits_to_indices(
            value, int16_t(int_i * BitsPerInt), indices.data() + indices_num);
      }
      int_i++;
      continue;
    }

    /* Find the entire range, including the parts in the integers before and after. */
    int64_t range_start = int_i * BitsPerInt;
    if (int_i > 0) {
      /* These have been written as separate indices already, remove them again. */
      const int64_t prefix_size = std::countl_one(ints[int_i - 1]);
      range_start -= prefix_size;
      indices_num -= prefix_size;
    }
    while (int_i < ints.size() && ints[int_i] == all_set) {
      int_i++;
    }
    int64_t range_end = int_i * BitsPerInt;
    if (int_i < ints.size()) {
      const int64_t suffix_size = std::countr_one(ints[int_i]);
      range_end += suffix_size;
      handled_bits = bits::mask_first_n_bits(suffix_size);
    }
    finish_indices_segment();
    r_segments.append_as(offset,
                         static_indices.slice(IndexRange::from_begin_end(range_start, range_end)));
  }
  finish_indices_segment();
}

/**
 * Build a mask by creating segments for each segment in the universe, possibly in parallel.
 */
static IndexMask from_universe_segments(
    const IndexMask &universe,
    LinearAllocator<> &memory,
    const exec_mode::Mode mode,
    const bool consolidate,
    const FunctionRef<void(IndexMaskSegment universe_segment,
                           LinearAllocator<> &allocator,
                           Vector<IndexMaskSegment, 16> &r_segments)> build_segments)
{
  if (universe.is_empty()) {
    return {};
  }

  Vector<IndexMaskSegment, 16> segments;
  const int64_t grain_size = mode.grain_size(4096);
  auto build_serial = [&](const IndexMask &mask,
                          LinearAllocator<> &allocator,
                          Vector<IndexMaskSegment, 16> &r_segments) {
    mask.foreach_segment(
        [&](const IndexMaskSegment segment) { build_segments(segment, allocator, r_segments); });
  };
  /* Avoid ParallelSegmentsCollector overhead when universe is small relative to task size. */
  if (!mode.is_parallel || universe.size() <= grain_size) {
    build_serial(universe, memory, segments);
  }
  else {
    ParallelSegmentsCollector segments_collector;
    /* If possible, avoid splitting the segments of large ranges. This results in fewer segments
     * and the work for each segment starts at an aligned index. */
    const int64_t alignment = grain_size >= max_segment_size ? max_segment_size : 1;
    threading::parallel_for_aligned(
        universe.index_range(), grain_size, alignment, [&](const IndexRange range) {
          ParallelSegmentsCollector::LocalData &data = segments_collector.data_by_thread.local();
          build_serial(universe.slice(range), data.allocator, data.segments);
        });
    segments_collector.reduce(memory, segments);
  }

  if (consolidate) {
    segments.resize(consolidate_index_mask_segments(segments, memory));
  }
  return IndexMask::from_segments(segments, memory);
}

/** Compute values for a range as bits, potentially written to the given buffer. */
template<typename Fn>
concept GetBitsFn = std::is_invocable_r_v<BoundedBitSpan, Fn, IndexRange, MutableBoundedBitSpan>;
/** Get the value for a single index. Must be an actual `bool` so converting to a bit is valid. */
template<typename Fn>
concept GetValueFn = std::is_same_v<std::invoke_result_t<Fn, int64_t>, bool>;

/** Build a mask from an array of bits or bools. */
template<GetBitsFn BitsFn, GetValueFn ValueFn>
static IndexMask from_bit_values(const IndexMask &universe,
                                 LinearAllocator<> &memory,
                                 const BitsFn &get_bits,
                                 const ValueFn &get_value)
{
  return from_universe_segments(
      universe,
      memory,
      exec_mode::grain_size(max_segment_size),
      false,
      [&](const IndexMaskSegment universe_segment,
          LinearAllocator<> &allocator,
          Vector<IndexMaskSegment, 16> &r_segments) {
        const IndexRange bounds = IndexRange::from_begin_end_inclusive(universe_segment[0],
                                                                       universe_segment.last());
        std::array<bits::BitInt, max_segment_size / bits::BitsPerInt> ints;
        /* Make sure that the unused bits at the end are zero. */
        ints[size_t((bounds.size() - 1) >> bits::BitToIntIndexShift)] = 0;
        MutableBoundedBitSpan buffer(ints.data(), bounds.size());
        if (bounds.size() == universe_segment.size()) {
          bits_to_mask_segments(get_bits(bounds, buffer), bounds.start(), allocator, r_segments);
          return;
        }
        if (universe_segment.size() >= bounds.size() / 16) {
          /* It's common that no value is set at all, which can be checked much faster. */
          if (!bits::any_bit_set(get_bits(bounds, buffer))) {
            return;
          }
        }
        buffer.reset_all();

        /* Look up values individually, so that the cost depends on the size of the universe
         * segment rather than its bounds, and values outside of the universe are ignored. */
        const IndexMaskSegment local_segment = universe_segment.shift(-bounds.start());
        int64_t int_i = 0;
        /* Accumulate values in an integer before writing to avoid read-modify-write operations. */
        bits::BitInt int_value = 0;
        for (const int64_t i : local_segment) {
          const int64_t new_int_i = i >> bits::BitToIntIndexShift;
          if (new_int_i != int_i) {
            ints[size_t(int_i)] = int_value;
            int_i = new_int_i;
            int_value = 0;
          }
          /* Avoid branching on values since they are generally unpredictable. */
          int_value |= bits::BitInt(get_value(bounds.start() + i))
                       << (i & int64_t(bits::BitIndexMask));
        }
        ints[size_t(int_i)] = int_value;
        bits_to_mask_segments(buffer, bounds.start(), allocator, r_segments);
      });
}

IndexMask IndexMask::from_bits(const IndexMask &universe,
                               const BitSpan bits,
                               LinearAllocator<> &memory)
{
  BLI_assert(bits.size() >= universe.min_array_size());
  return from_bit_values(
      universe,
      memory,
      [&](const IndexRange range, MutableBoundedBitSpan buffer) -> BoundedBitSpan {
        const BitSpan slice = bits.slice(range);
        if (range.size() % bits::BitsPerInt == 0) {
          if (const std::optional<BoundedBitSpan> bounded = bits::try_get_bounded_span(slice)) {
            return *bounded;
          }
        }
        buffer.copy_from(slice);
        return buffer;
      },
      [&](const int64_t i) { return bits[i].test(); });
}

void index_ranges_to_mask_segments(const IndexRangesBuilder<int16_t> &builder,
                                   const int64_t offset,
                                   LinearAllocator<> &allocator,
                                   Vector<IndexMaskSegment, 16> &r_segments)
{
  if (builder.is_empty()) {
    return;
  }
  const Span<int16_t> static_indices = get_static_indices_array();

  /* This threshold trades off the number of segments and the number of ranges. In some cases,
   * masks with fewer segments can be build more efficiently, but when iterating over a mask it may
   * be beneficial to have more ranges if that means that there are more ranges which can be
   * processed more efficiently. This could be exposed to the caller in the future. */
  constexpr int64_t threshold = 64;
  auto use_static_indices = [&](const IndexRange range) {
    return range.size() > threshold || builder.size() == 1;
  };

  /* Indices of shorter ranges are copied into a single new array. */
  int64_t copied_indices_num = 0;
  for (const int64_t i : builder.index_range()) {
    const IndexRange range = builder[i];
    if (!use_static_indices(range)) {
      copied_indices_num += range.size();
    }
  }
  MutableSpan<int16_t> copied_indices = allocator.allocate_array<int16_t>(copied_indices_num);

  int64_t next_range_to_process = 0;
  int64_t skipped_indices_num = 0;

  /* Builds an index mask segment from a bunch of smaller ranges (which could be individual
   * indices). */
  auto consolidate_skipped_ranges = [&](int64_t end_range_i) {
    if (skipped_indices_num == 0) {
      return;
    }
    MutableSpan<int16_t> indices = copied_indices.take_front(skipped_indices_num);
    copied_indices = copied_indices.drop_front(skipped_indices_num);
    int64_t counter = 0;
    for (const int64_t i : IndexRange::from_begin_end(next_range_to_process, end_range_i)) {
      const IndexRange range = builder[i];
      array_utils::fill_index_range(indices.slice(counter, range.size()), int16_t(range.first()));
      counter += range.size();
    }
    r_segments.append(IndexMaskSegment{offset, indices});
  };

  for (const int64_t i : builder.index_range()) {
    const IndexRange range = builder[i];
    if (use_static_indices(range)) {
      consolidate_skipped_ranges(i);
      r_segments.append(IndexMaskSegment{offset, static_indices.slice(range)});
      next_range_to_process = i + 1;
      skipped_indices_num = 0;
    }
    else {
      skipped_indices_num += range.size();
    }
  }
  consolidate_skipped_ranges(builder.size());
}

IndexMask IndexMask::from_batch_predicate(
    const IndexMask &universe,
    LinearAllocator<> &memory,
    const FunctionRef<int64_t(const IndexMaskSegment &universe_segment,
                              IndexRangesBuilder<int16_t> &builder)> batch_predicate,
    const exec_mode::Mode mode)
{
  return from_universe_segments(
      universe,
      memory,
      mode,
      false,
      [&](const IndexMaskSegment universe_segment,
          LinearAllocator<> &allocator,
          Vector<IndexMaskSegment, 16> &r_segments) {
        IndexRangesBuilderBuffer<int16_t, max_segment_size> builder_buffer;
        IndexRangesBuilder<int16_t> builder{builder_buffer};
        const int64_t segment_shift = batch_predicate(universe_segment, builder);
        index_ranges_to_mask_segments(builder, segment_shift, allocator, r_segments);
      });
}

static bool get_valid_bool(const Span<bool> bools, const int64_t i)
{
  BLI_assert(reinterpret_cast<const uint8_t *>(bools.data())[i] <= 1);
  return bools[i];
}

IndexMask IndexMask::from_bools(Span<bool> bools, LinearAllocator<> &memory)
{
  return IndexMask::from_bools(bools.index_range(), bools, memory);
}

IndexMask IndexMask::from_bools(const VArray<bool> &bools, LinearAllocator<> &memory)
{
  return IndexMask::from_bools(bools.index_range(), bools, memory);
}

IndexMask IndexMask::from_bools_inverse(const Span<bool> bools, LinearAllocator<> &memory)
{
  return IndexMask::from_bools_inverse(bools.index_range(), bools, memory);
}

IndexMask IndexMask::from_bools_inverse(const VArray<bool> &bools, LinearAllocator<> &memory)
{
  return IndexMask::from_bools_inverse(bools.index_range(), bools, memory);
}

IndexMask IndexMask::from_bools(const IndexMask &universe,
                                Span<bool> bools,
                                LinearAllocator<> &memory)
{
  BLI_assert(bools.size() >= universe.min_array_size());
  return from_bit_values(
      universe,
      memory,
      [&](const IndexRange range, MutableBoundedBitSpan buffer) -> BoundedBitSpan {
        buffer.reset_all();
        bits::or_bools_into_bits(bools.slice(range), buffer);
        return buffer;
      },
      [&](const int64_t i) { return get_valid_bool(bools, i); });
}

IndexMask IndexMask::from_bools_inverse(const IndexMask &universe,
                                        Span<bool> bools,
                                        LinearAllocator<> &memory)
{
  BLI_assert(bools.size() >= universe.min_array_size());
  return from_bit_values(
      universe,
      memory,
      [&](const IndexRange range, MutableBoundedBitSpan buffer) -> BoundedBitSpan {
        buffer.reset_all();
        bits::or_bools_into_bits(bools.slice(range), buffer);
        bits::invert(buffer);
        return buffer;
      },
      [&](const int64_t i) { return !get_valid_bool(bools, i); });
}

IndexMask IndexMask::from_bools(const IndexMask &universe,
                                const VArray<bool> &bools,
                                LinearAllocator<> &memory)
{
  const CommonVArrayInfo info = bools.common_info();
  if (info.type == CommonVArrayInfo::Type::Single) {
    return *static_cast<const bool *>(info.data) ? universe : IndexMask();
  }
  if (info.type == CommonVArrayInfo::Type::Span) {
    const Span<bool> span(static_cast<const bool *>(info.data), bools.size());
    return IndexMask::from_bools(universe, span, memory);
  }
  return IndexMask::from_predicate(
      universe,
      memory,
      [&](const int64_t index) { return bools[index]; },
      exec_mode::grain_size(4096));
}

IndexMask IndexMask::from_bools_inverse(const IndexMask &universe,
                                        const VArray<bool> &bools,
                                        LinearAllocator<> &memory)
{
  const CommonVArrayInfo info = bools.common_info();
  if (info.type == CommonVArrayInfo::Type::Single) {
    return *static_cast<const bool *>(info.data) ? IndexMask() : universe;
  }
  if (info.type == CommonVArrayInfo::Type::Span) {
    const Span<bool> span(static_cast<const bool *>(info.data), bools.size());
    return IndexMask::from_bools_inverse(universe, span, memory);
  }
  return IndexMask::from_predicate(
      universe,
      memory,
      [&](const int64_t index) { return !bools[index]; },
      exec_mode::grain_size(4096));
}

template<typename T>
IndexMask IndexMask::from_ranges(OffsetIndices<T> offsets,
                                 const IndexMask &mask,
                                 LinearAllocator<> &memory)
{
  if (mask.is_empty()) {
    return {};
  }
  if (const std::optional<IndexRange> range = mask.to_range()) {
    return offsets[*range];
  }
  Vector<IndexMaskSegment, 16> segments;
  mask.foreach_range([&](const IndexRange mask_range) {
    const IndexRange range = offsets[mask_range];
    index_range_to_mask_segments(range, segments);
  });
  return IndexMask::from_segments(segments, memory);
}

template<typename T>
IndexMask IndexMask::from_grouped_indices(const GroupedSpan<T> indices,
                                          const IndexMask &mask,
                                          LinearAllocator<> &memory)
{
  Vector<IndexMaskSegment, 16> segments;
  constexpr int64_t min_grain_size = 4096;
  constexpr int64_t max_grain_size = max_segment_size;
  if (mask.size() <= min_grain_size) {
    mask.foreach_index(
        [&](const int64_t i) { segments_from_indices(indices[i], memory, segments); });
  }
  else {
    const int64_t threads_num = BLI_system_thread_count();
    /* Can be faster with a larger grain size, but only when there are enough indices. */
    const int grain_size = int(
        std::clamp(mask.size() / (threads_num * 4), min_grain_size, max_grain_size));

    ParallelSegmentsCollector segments_collector;
    mask.foreach_index(
        [&](const int64_t i) {
          ParallelSegmentsCollector::LocalData &local_data =
              segments_collector.data_by_thread.local();
          segments_from_indices(indices[i], local_data.allocator, local_data.segments);
        },
        exec_mode::grain_size(grain_size));
    segments_collector.reduce(memory, segments);
  }
  const int64_t consolidated_segments_num = consolidate_index_mask_segments(segments, memory);
  segments.resize(consolidated_segments_num);
  return IndexMask::from_segments(segments, memory);
}

IndexMask IndexMask::from_union(const IndexMask &mask_a,
                                const IndexMask &mask_b,
                                LinearAllocator<> &memory)
{
  return IndexMask::from_union({mask_a, mask_b}, memory);
}

IndexMask IndexMask::from_union(const Span<IndexMask> masks, LinearAllocator<> &memory)
{
  ExprBuilder builder;
  Vector<ExprBuilder::Term> terms;
  for (const IndexMask &mask : masks) {
    terms.append(&mask);
  }
  const Expr &expr = builder.merge(terms);
  return evaluate_expression(expr, memory);
}

IndexMask IndexMask::from_difference(const IndexMask &mask_a,
                                     const IndexMask &mask_b,
                                     LinearAllocator<> &memory)
{
  ExprBuilder builder;
  const Expr &expr = builder.subtract({&mask_a}, {&mask_b});
  return evaluate_expression(expr, memory);
}

IndexMask IndexMask::from_intersection(const IndexMask &mask_a,
                                       const IndexMask &mask_b,
                                       LinearAllocator<> &memory)
{
  ExprBuilder builder;
  const Expr &expr = builder.intersect({&mask_a, &mask_b});
  return evaluate_expression(expr, memory);
}

IndexMask IndexMask::from_initializers(const Span<Initializer> initializers,
                                       LinearAllocator<> &memory)
{
  Set<int64_t> values;
  for (const Initializer &item : initializers) {
    if (const auto *range = std::get_if<IndexRange>(&item)) {
      for (const int64_t i : *range) {
        values.add(i);
      }
    }
    else if (const auto *span_i64 = std::get_if<Span<int64_t>>(&item)) {
      for (const int64_t i : *span_i64) {
        values.add(i);
      }
    }
    else if (const auto *span_i32 = std::get_if<Span<int>>(&item)) {
      for (const int i : *span_i32) {
        values.add(i);
      }
    }
    else if (const auto *index = std::get_if<int64_t>(&item)) {
      values.add(*index);
    }
  }
  Vector<int64_t> values_vec;
  values_vec.extend(values.begin(), values.end());
  std::ranges::sort(values_vec);
  return IndexMask::from_indices(values_vec.as_span(), memory);
}

template<typename T> void IndexMask::to_indices(MutableSpan<T> r_indices) const
{
  BLI_assert(this->size() == r_indices.size());
  this->foreach_index_optimized<int64_t>(
      [r_indices = r_indices.data()](const int64_t i, const int64_t pos) {
        r_indices[pos] = T(i);
      },
      exec_mode::grain_size(4096));
}

static void set_bits_serial(const IndexMask &mask, MutableBitSpan r_bits, const int64_t offset)
{
  mask.foreach_segment_optimized([&](const auto segment) {
    if constexpr (std::is_same_v<std::decay_t<decltype(segment)>, IndexRange>) {
      const IndexRange range = segment;
      const IndexRange shifted_range = range.shift(offset);
      r_bits.slice(shifted_range).set_all();
    }
    else {
      /* Accumulate bits of each integer in a register to avoid read-modify-write operations. */
      const IndexMaskSegment indices = segment;
      const IndexMaskSegment shifted_indices = indices.shift(offset + r_bits.bit_range().start());
      bits::BitInt *data = r_bits.data();
      int64_t int_i = shifted_indices[0] >> bits::BitToIntIndexShift;
      bits::BitInt value = 0;
      for (const int64_t i : shifted_indices) {
        const int64_t new_int_i = i >> bits::BitToIntIndexShift;
        if (new_int_i != int_i) {
          data[int_i] |= value;
          int_i = new_int_i;
          value = 0;
        }
        value |= bits::mask_single_bit(i & int64_t(bits::BitIndexMask));
      }
      data[int_i] |= value;
    }
  });
}

static void set_bits_aligned(const IndexMask &mask,
                             MutableBitSpan r_bits,
                             const int64_t offset,
                             const bool reset_first)
{
  BLI_assert(r_bits.size() >= mask.min_array_size() + offset);
  constexpr int64_t grain_size = 16384;
  if (r_bits.size() < grain_size) {
    if (reset_first) {
      r_bits.reset_all();
    }
    set_bits_serial(mask, r_bits, offset);
    return;
  }
  const int64_t total_offset = r_bits.bit_range().start() + offset;
  threading::parallel_for_aligned(
      r_bits.bit_range(), grain_size, bits::BitsPerInt, [&](const IndexRange bit_range) {
        MutableBitSpan dst_bits(r_bits.data(), bit_range);
        if (reset_first) {
          dst_bits.reset_all();
        }
        const int64_t src_start = std::max<int64_t>(0, bit_range.start() - total_offset);
        const int64_t src_end = bit_range.one_after_last() - total_offset;
        if (src_end <= src_start) {
          return;
        }
        const IndexMask sub_mask = mask.slice_content(
            IndexRange::from_begin_end(src_start, src_end));
        set_bits_serial(sub_mask, dst_bits, total_offset - bit_range.start());
      });
}

void IndexMask::set_bits(MutableBitSpan r_bits, const int64_t offset) const
{
  if (!this->is_empty()) {
    set_bits_aligned(*this, r_bits, offset, false);
  }
}

void IndexMask::to_bits(MutableBitSpan r_bits, const int64_t offset) const
{
  set_bits_aligned(*this, r_bits, offset, true);
}

void IndexMask::to_bools(MutableSpan<bool> r_bools) const
{
  BLI_assert(r_bools.size() >= this->min_array_size());
  r_bools.fill(false);
  index_mask::masked_fill(r_bools, true, *this);
}

Vector<IndexRange> IndexMask::to_ranges() const
{
  Vector<IndexRange> ranges;
  this->foreach_range([&](const IndexRange range) { ranges.append(range); });
  return ranges;
}

Vector<IndexRange> IndexMask::to_ranges_invert(const IndexRange universe) const
{
  IndexMaskMemory memory;
  return this->complement(universe, memory).to_ranges();
}

namespace detail {

/**
 * Filter the indices from #universe_segment using #filter_indices. Store the resulting indices as
 * segments.
 */
static void segments_from_predicate_filter(
    const IndexMaskSegment universe_segment,
    LinearAllocator<> &allocator,
    const FunctionRef<int64_t(IndexMaskSegment indices, int16_t *r_true_indices)> filter_indices,
    Vector<IndexMaskSegment, 16> &r_segments)
{
  std::array<int16_t, max_segment_size> indices_array;
  const int64_t true_indices_num = filter_indices(universe_segment, indices_array.data());
  if (true_indices_num == 0) {
    return;
  }
  const Span<int16_t> true_indices{indices_array.data(), true_indices_num};
  Vector<std::variant<IndexRange, Span<int16_t>>> true_segments;
  unique_sorted_indices::split_to_ranges_and_spans<int16_t>(true_indices, 64, true_segments);

  const Span<int16_t> static_indices = get_static_indices_array();

  for (const auto &true_segment : true_segments) {
    if (std::holds_alternative<IndexRange>(true_segment)) {
      const IndexRange segment_range = std::get<IndexRange>(true_segment);
      r_segments.append_as(universe_segment.offset(), static_indices.slice(segment_range));
    }
    else {
      const Span<int16_t> segment_indices = std::get<Span<int16_t>>(true_segment);
      r_segments.append_as(universe_segment.offset(),
                           allocator.construct_array_copy(segment_indices));
    }
  }
}

IndexMask from_predicate_impl(
    const IndexMask &universe,
    LinearAllocator<> &memory,
    const FunctionRef<int64_t(IndexMaskSegment indices, int16_t *r_true_indices)> filter_indices,
    const exec_mode::Mode mode)
{
  return from_universe_segments(universe,
                                memory,
                                mode,
                                true,
                                [&](const IndexMaskSegment universe_segment,
                                    LinearAllocator<> &allocator,
                                    Vector<IndexMaskSegment, 16> &r_segments) {
                                  segments_from_predicate_filter(
                                      universe_segment, allocator, filter_indices, r_segments);
                                });
}
}  // namespace detail

std::optional<RawMaskIterator> IndexMask::find(const int64_t query_index) const
{
  if (const std::optional<RawMaskIterator> it = this->find_larger_equal(query_index)) {
    if ((*this)[*it] == query_index) {
      return it;
    }
  }
  return std::nullopt;
}

std::optional<RawMaskIterator> IndexMask::find_larger_equal(const int64_t query_index) const
{
  const int64_t segment_i = binary_search::first_if(
      IndexRange(segments_num_),
      [&](const int64_t seg_i) { return this->segment(seg_i).last() >= query_index; });
  if (segment_i == segments_num_) {
    /* The query index is larger than the largest index in this mask. */
    return std::nullopt;
  }
  const IndexMaskSegment segment = this->segment(segment_i);
  const int64_t segment_begin_index = segment.base_span().data() - indices_by_segment_[segment_i];
  if (query_index < segment[0]) {
    /* The query index is the first element in this segment. */
    const int64_t index_in_segment = segment_begin_index;
    BLI_assert(index_in_segment < max_segment_size);
    return RawMaskIterator{segment_i, int16_t(index_in_segment)};
  }
  /* The query index is somewhere within this segment. */
  const int64_t local_index = query_index - segment.offset();
  const int64_t index_in_segment = binary_search::first_if(
      segment.base_span(), [&](const int16_t i) { return i >= local_index; });
  const int64_t actual_index_in_segment = index_in_segment + segment_begin_index;
  BLI_assert(actual_index_in_segment < max_segment_size);
  return RawMaskIterator{segment_i, int16_t(actual_index_in_segment)};
}

std::optional<RawMaskIterator> IndexMask::find_smaller_equal(const int64_t query_index) const
{
  if (indices_num_ == 0) {
    return std::nullopt;
  }
  const std::optional<RawMaskIterator> larger_equal_it = this->find_larger_equal(query_index);
  if (!larger_equal_it) {
    /* Return the last element. */
    return RawMaskIterator{segments_num_ - 1, int16_t(end_index_in_segment_ - 1)};
  }
  if ((*this)[*larger_equal_it] == query_index) {
    /* This is an exact hit. */
    return larger_equal_it;
  }
  if (larger_equal_it->segment_i > 0) {
    if (larger_equal_it->index_in_segment > 0) {
      /* Previous element in same segment. */
      return RawMaskIterator{larger_equal_it->segment_i,
                             int16_t(larger_equal_it->index_in_segment - 1)};
    }
    /* Last element in previous segment. */
    return RawMaskIterator{larger_equal_it->segment_i - 1,
                           int16_t(cumulative_segment_sizes_[larger_equal_it->segment_i] -
                                   cumulative_segment_sizes_[larger_equal_it->segment_i - 1] - 1)};
  }
  if (larger_equal_it->index_in_segment > begin_index_in_segment_) {
    /* Previous element in same segment. */
    return RawMaskIterator{0, int16_t(larger_equal_it->index_in_segment - 1)};
  }
  return std::nullopt;
}

bool IndexMask::contains(const int64_t query_index) const
{
  return this->find(query_index).has_value();
}

static Array<int16_t> build_every_nth_index_array(const int64_t n)
{
  Array<int16_t> data(max_segment_size / n);
  for (const int64_t i : data.index_range()) {
    const int64_t index = i * n;
    BLI_assert(index < max_segment_size);
    data[i] = int16_t(index);
  }
  return data;
}

/**
 * Returns a span containing every nth index. This is optimized for a few special values of n
 * which are cached. The returned indices have either static life-time, or they are freed when the
 * given memory is feed.
 */
static Span<int16_t> get_every_nth_index(const int64_t n,
                                         const int64_t repetitions,
                                         LinearAllocator<> &memory)
{
  BLI_assert(n >= 2);
  BLI_assert(n * repetitions <= max_segment_size);

  switch (n) {
    case 2: {
      static auto data = build_every_nth_index_array(2);
      return data.as_span().take_front(repetitions);
    }
    case 3: {
      static auto data = build_every_nth_index_array(3);
      return data.as_span().take_front(repetitions);
    }
    case 4: {
      static auto data = build_every_nth_index_array(4);
      return data.as_span().take_front(repetitions);
    }
    default: {
      MutableSpan<int16_t> data = memory.allocate_array<int16_t>(repetitions);
      for (const int64_t i : IndexRange(repetitions)) {
        const int64_t index = i * n;
        BLI_assert(index < max_segment_size);
        data[i] = int16_t(index);
      }
      return data;
    }
  }
}

IndexMask IndexMask::from_repeating(const IndexMask &mask_to_repeat,
                                    const int64_t repetitions,
                                    const int64_t stride,
                                    const int64_t initial_offset,
                                    LinearAllocator<> &memory)
{
  if (mask_to_repeat.is_empty()) {
    return {};
  }
  BLI_assert(mask_to_repeat.last() < stride);
  if (repetitions == 0) {
    return {};
  }
  if (repetitions == 1 && initial_offset == 0) {
    /* The output is the same as the input mask. */
    return mask_to_repeat;
  }
  const std::optional<IndexRange> range_to_repeat = mask_to_repeat.to_range();
  if (range_to_repeat && range_to_repeat->first() == 0 && range_to_repeat->size() == stride) {
    /* The output is a range. */
    return IndexRange(initial_offset, repetitions * stride);
  }
  const int64_t segments_num = mask_to_repeat.segments_num();
  const IndexRange bounds = mask_to_repeat.bounds();

  /* Avoid having many very small segments by creating a single segment that contains the input
   * multiple times already. This way, a lower total number of segments is necessary. */
  if (segments_num == 1 && stride <= max_segment_size / 2 && mask_to_repeat.size() <= 256) {
    const IndexMaskSegment src_segment = mask_to_repeat.segment(0);
    /* Number of repetitions that fit into a single segment. */
    const int64_t inline_repetitions_num = std::min(repetitions, max_segment_size / stride);
    Span<int16_t> repeated_indices;
    if (src_segment.size() == 1) {
      /* Optimize the case when a single index is repeated. */
      repeated_indices = get_every_nth_index(stride, inline_repetitions_num, memory);
    }
    else {
      /* More general case that repeats multiple indices. */
      MutableSpan<int16_t> repeated_indices_mut = memory.allocate_array<int16_t>(
          inline_repetitions_num * src_segment.size());
      for (const int64_t repetition : IndexRange(inline_repetitions_num)) {
        for (const int64_t i : src_segment.index_range()) {
          const int64_t index = src_segment[i] - src_segment[0] + repetition * stride;
          BLI_assert(index < max_segment_size);
          repeated_indices_mut[repetition * src_segment.size() + i] = int16_t(index);
        }
      }
      repeated_indices = repeated_indices_mut;
    }
    BLI_assert(repeated_indices[0] == 0);

    Vector<IndexMaskSegment, 16> repeated_segments;
    const int64_t result_segments_num = ceil_division(repetitions, inline_repetitions_num);
    for (const int64_t i : IndexRange(result_segments_num)) {
      const int64_t used_repetitions = std::min(inline_repetitions_num,
                                                repetitions - i * inline_repetitions_num);
      repeated_segments.append(
          IndexMaskSegment(initial_offset + bounds.first() + i * stride * inline_repetitions_num,
                           repeated_indices.take_front(used_repetitions * src_segment.size())));
    }
    return IndexMask::from_segments(repeated_segments, memory);
  }

  /* Simply repeat and offset the existing segments in the input mask. */
  Vector<IndexMaskSegment, 16> repeated_segments;
  for (const int64_t repetition : IndexRange(repetitions)) {
    for (const int64_t segment_i : IndexRange(segments_num)) {
      const IndexMaskSegment segment = mask_to_repeat.segment(segment_i);
      repeated_segments.append(IndexMaskSegment(
          segment.offset() + repetition * stride + initial_offset, segment.base_span()));
    }
  }
  return IndexMask::from_segments(repeated_segments, memory);
}

IndexMask IndexMask::from_every_nth(const int64_t n,
                                    const int64_t indices_num,
                                    const int64_t initial_offset,
                                    LinearAllocator<> &memory)
{
  BLI_assert(n >= 1);
  return IndexMask::from_repeating(IndexRange(1), indices_num, n, initial_offset, memory);
}

void IndexMask::foreach_segment_zipped(const Span<IndexMask> masks,
                                       const FunctionRef<bool(Span<IndexMaskSegment> segments)> fn)
{
  BLI_assert(!masks.is_empty());
  BLI_assert(std::all_of(masks.begin() + 1, masks.end(), [&](const IndexMask &maks) {
    return masks[0].size() == maks.size();
  }));

  Array<int64_t, 8> segment_iter(masks.size(), 0);
  Array<int16_t, 8> start_iter(masks.size(), 0);

  Array<IndexMaskSegment, 8> segments(masks.size());
  Array<IndexMaskSegment, 8> sequences(masks.size());

  /* This function only take positions of indices in to account.
   * Masks with the same size is fragmented in positions space.
   * So, all last segments (index in mask does not matter) of all masks will be ended in the same
   * position. All segment iterators will be out of range at the same time. */
  while (segment_iter[0] != masks[0].segments_num()) {
    for (const int64_t mask_i : masks.index_range()) {
      if (start_iter[mask_i] == 0) {
        segments[mask_i] = masks[mask_i].segment(segment_iter[mask_i]);
      }
    }

    int16_t next_common_sequence_size = std::numeric_limits<int16_t>::max();
    for (const int64_t mask_i : masks.index_range()) {
      next_common_sequence_size = math::min(next_common_sequence_size,
                                            int16_t(segments[mask_i].size() - start_iter[mask_i]));
    }

    for (const int64_t mask_i : masks.index_range()) {
      sequences[mask_i] = segments[mask_i].slice(start_iter[mask_i], next_common_sequence_size);
    }

    if (!fn(sequences)) {
      break;
    }

    for (const int64_t mask_i : masks.index_range()) {
      if (segments[mask_i].size() - start_iter[mask_i] == next_common_sequence_size) {
        segment_iter[mask_i]++;
        start_iter[mask_i] = 0;
      }
      else {
        start_iter[mask_i] += next_common_sequence_size;
      }
    }
  }
}

static bool segments_is_equal(const IndexMaskSegment &a, const IndexMaskSegment &b)
{
  if (a.size() != b.size()) {
    return false;
  }
  if (a.is_empty()) {
    /* Both segments are empty. */
    return true;
  }
  if (a[0] != b[0]) {
    return false;
  }

  const bool a_is_range = unique_sorted_indices::non_empty_is_range(a.base_span());
  const bool b_is_range = unique_sorted_indices::non_empty_is_range(b.base_span());
  if (a_is_range || b_is_range) {
    return a_is_range && b_is_range;
  }

  const Span<int16_t> a_indices = a.base_span();
  [[maybe_unused]] const Span<int16_t> b_indices = b.base_span();

  const int64_t offset_difference = int16_t(b.offset() - a.offset());

  BLI_assert(a_indices[0] >= 0 && b_indices[0] >= 0);
  BLI_assert(b_indices[0] == a_indices[0] - offset_difference);

  return std::equal(a_indices.begin(),
                    a_indices.end(),
                    b.base_span().begin(),
                    [offset_difference](const int16_t a_index, const int16_t b_index) -> bool {
                      return a_index - offset_difference == b_index;
                    });
}

bool operator==(const IndexMask &a, const IndexMask &b)
{
  if (a.size() != b.size()) {
    return false;
  }

  const std::optional<IndexRange> a_as_range = a.to_range();
  const std::optional<IndexRange> b_as_range = b.to_range();
  if (a_as_range.has_value() || b_as_range.has_value()) {
    return a_as_range == b_as_range;
  }

  bool equals = true;
  IndexMask::foreach_segment_zipped({a, b}, [&](const Span<IndexMaskSegment> segments) {
    equals &= segments_is_equal(segments[0], segments[1]);
    return equals;
  });

  return equals;
}

Vector<IndexMask, 4> IndexMask::from_group_ids(const IndexMask &universe,
                                               const VArray<int> &group_ids,
                                               LinearAllocator<> &memory)
{
  BLI_assert(group_ids.size() >= universe.min_array_size());
  if (universe.is_empty()) {
    return {};
  }
  if (group_ids.is_single()) {
    /* Optimize for the case when all group ids are the same. */
    return {universe};
  }

  const VArraySpan<int> group_ids_span{group_ids};
  Array<int> group_indices(universe.size());
  const int groups_num = array_utils::group_ids_to_indices(
      group_ids_span, universe, group_indices);

  Array<int> offset_data;
  Array<int> index_data;
  const GroupedSpan<int> indices_by_group = offset_indices::build_groups_from_indices(
      group_indices, groups_num, offset_data, index_data, universe);

  /* Create the masks in parallel, with a separate allocator for each thread. */
  Vector<IndexMask, 4> result_masks(groups_num);
  threading::EnumerableThreadSpecific<LinearAllocator<>> allocators;
  threading::parallel_for(
      result_masks.index_range(),
      256,
      [&](const IndexRange range) {
        LinearAllocator<> &allocator = allocators.local();
        for (const int64_t group : range) {
          result_masks[group] = IndexMask::from_indices(indices_by_group[group], allocator);
        }
      },
      threading::accumulated_task_sizes(
          [&](const IndexRange range) { return indices_by_group.offsets[range].size(); }));
  for (LinearAllocator<> &allocator : allocators) {
    memory.transfer_ownership_from(allocator);
  }
  return result_masks;
}

Vector<IndexMask, 4> IndexMask::from_group_ids(const VArray<int> &group_ids,
                                               LinearAllocator<> &memory)
{
  return IndexMask::from_group_ids(IndexMask(group_ids.size()), group_ids, memory);
}

template IndexMask IndexMask::from_indices(Span<int32_t>, LinearAllocator<> &);
template IndexMask IndexMask::from_indices(Span<int64_t>, LinearAllocator<> &);
template void IndexMask::to_indices(MutableSpan<int32_t>) const;
template void IndexMask::to_indices(MutableSpan<int64_t>) const;
template IndexMask IndexMask::from_ranges(OffsetIndices<int32_t>,
                                          const IndexMask &,
                                          LinearAllocator<> &);
template IndexMask IndexMask::from_ranges(OffsetIndices<int64_t>,
                                          const IndexMask &,
                                          LinearAllocator<> &);
template IndexMask IndexMask::from_grouped_indices(GroupedSpan<int32_t>,
                                                   const IndexMask &,
                                                   LinearAllocator<> &);
template IndexMask IndexMask::from_grouped_indices(GroupedSpan<int64_t>,
                                                   const IndexMask &,
                                                   LinearAllocator<> &);

void foreach_group_with_indices(const IndexMask &mask,
                                const OffsetIndices<int> groups,
                                const FunctionRef<void(int group, const IndexMask &indices)> fn,
                                const exec_mode::Mode mode)
{
  if (mask.is_empty()) {
    return;
  }
  BLI_assert(mask.first() >= groups.data().first() && mask.last() < groups.data().last());
  auto process_groups = [&](const IndexRange group_range) {
    const IndexMask mask_in_groups = mask.slice_content(groups[group_range]);
    if (mask_in_groups.is_empty()) {
      return;
    }
    /* A group can span multiple segments, so the function is only called for a group once a part
     * in another group starts. Most groups are contained in a single part, which can be passed
     * to the function without the cost of slicing the mask using #IndexMaskFromSegment. */
    IndexMaskFromSegment mask_from_segment;
    int current_group = -1;
    IndexMaskSegment current_part(0, {});
    int64_t current_start_pos = 0;
    auto flush = [&](const int64_t end_pos) {
      if (current_start_pos + current_part.size() == end_pos) {
        fn(current_group, mask_from_segment.update(current_part));
      }
      else {
        fn(current_group, mask_in_groups.slice(current_start_pos, end_pos - current_start_pos));
      }
    };
    foreach_segment_with_group(
        mask_in_groups,
        groups,
        [&](const IndexMaskSegment part, const int64_t part_pos, const int group) {
          if (group == current_group) {
            return;
          }
          if (current_group != -1) {
            flush(part_pos);
          }
          current_group = group;
          current_part = part;
          current_start_pos = part_pos;
        });
    flush(mask_in_groups.size());
  };
  if (mode.is_parallel) {
    threading::parallel_for(groups.index_range(),
                            mode.grain_size(4096),
                            process_groups,
                            threading::accumulated_task_sizes(
                                [&](const IndexRange range) { return groups[range].size(); }));
  }
  else {
    process_groups(groups.index_range());
  }
}

IndexMask random_mask(const IndexMask &mask,
                      const int64_t universe_size,
                      const uint32_t random_seed,
                      const float probability,
                      LinearAllocator<> &memory)
{
  RandomNumberGenerator rng{random_seed};
  const auto next_bool_random_value = [&]() { return rng.get_float() <= probability; };

  Array<bool> random(universe_size, false);
  mask.foreach_index_optimized<int64_t>(
      [&](const int64_t i) { random[i] = next_bool_random_value(); });

  return IndexMask::from_bools(IndexRange(universe_size), random, memory);
}

IndexMask random_mask(const int64_t universe_size,
                      const uint32_t random_seed,
                      const float probability,
                      LinearAllocator<> &memory)
{
  const IndexRange selection(universe_size);
  return random_mask(selection, universe_size, random_seed, probability, memory);
}

}  // namespace blender::index_mask
