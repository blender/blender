/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bli
 */

#include "BLI_bit_span.hh"
#include "BLI_bit_span_ops.hh"
#include "BLI_index_mask.hh"
#include "BLI_offset_indices.hh"
#include "BLI_ranked_bit_span.hh"
#include "BLI_task.hh"

#include <limits>
#include <ostream>

namespace blender {
namespace bits {

void MutableBitSpan::set_all()
{
  if (bit_range_.is_empty()) {
    return;
  }
  const AlignedIndexRanges ranges = split_index_range_by_alignment(bit_range_, BitsPerInt);
  {
    BitInt &first_int = *int_containing_bit(data_, bit_range_.start());
    const BitInt first_int_mask = mask_range_bits(ranges.prefix.start() & BitIndexMask,
                                                  ranges.prefix.size());
    first_int |= first_int_mask;
  }
  {
    BitInt *start = int_containing_bit(data_, ranges.aligned.start());
    const int64_t ints_to_fill = ranges.aligned.size() / BitsPerInt;
    constexpr BitInt fill_value = BitInt(-1);
    initialized_fill_n(start, ints_to_fill, fill_value);
  }
  {
    BitInt &last_int = *int_containing_bit(data_, bit_range_.one_after_last() - 1);
    const BitInt last_int_mask = mask_first_n_bits(ranges.suffix.size());
    last_int |= last_int_mask;
  }
}

void MutableBitSpan::reset_all()
{
  if (bit_range_.is_empty()) {
    return;
  }
  const AlignedIndexRanges ranges = split_index_range_by_alignment(bit_range_, BitsPerInt);
  {
    BitInt &first_int = *int_containing_bit(data_, bit_range_.start());
    const BitInt first_int_mask = mask_range_bits(ranges.prefix.start() & BitIndexMask,
                                                  ranges.prefix.size());
    first_int &= ~first_int_mask;
  }
  {
    BitInt *start = int_containing_bit(data_, ranges.aligned.start());
    const int64_t ints_to_fill = ranges.aligned.size() / BitsPerInt;
    constexpr BitInt fill_value = 0;
    initialized_fill_n(start, ints_to_fill, fill_value);
  }
  {
    BitInt &last_int = *int_containing_bit(data_, bit_range_.one_after_last() - 1);
    const BitInt last_int_mask = mask_first_n_bits(ranges.suffix.size());
    last_int &= ~last_int_mask;
  }
}

void MutableBitSpan::copy_from(const BitSpan other)
{
  BLI_assert(this->size() == other.size());
  copy_from_or(*this, other);
}

void MutableBitSpan::copy_from(const BoundedBitSpan other)
{
  BLI_assert(this->size() == other.size());
  copy_from_or(*this, other);
}

void MutableBoundedBitSpan::copy_from(const BitSpan other)
{
  BLI_assert(this->size() == other.size());
  copy_from_or(*this, other);
}

void MutableBoundedBitSpan::copy_from(const BoundedBitSpan other)
{
  BLI_assert(this->size() == other.size());
  copy_from_or(*this, other);
}

std::ostream &operator<<(std::ostream &stream, const BitSpan &span)
{
  stream << "(Size: " << span.size() << ", ";
  for (const BitRef bit : span) {
    stream << bit;
  }
  stream << ")";
  return stream;
}

std::ostream &operator<<(std::ostream &stream, const MutableBitSpan &span)
{
  return stream << BitSpan(span);
}

}  // namespace bits

/**
 * Count the set bits in each integer. Passing restrict pointers by value to a separate function
 * avoids reloading them from the calling lambda's captures after every store.
 */
static void count_bits_per_int(const bits::BitInt *__restrict ints,
                               const int64_t ints_num,
                               int *__restrict r_counts)
{
  for (int64_t i = 0; i < ints_num; i++) {
    r_counts[i] = count_bits_uint64(ints[i]);
  }
}

RankedBitSpan RankedBitSpan::build(const bits::BitInt *bits,
                                   const int64_t universe_size,
                                   LinearAllocator<> &allocator,
                                   const FunctionRef<void(IndexRange ints_range)> prepare_bits)
{
  BLI_assert(universe_size <= std::numeric_limits<int>::max());
  const int64_t ints_num = (universe_size + bits::BitsPerInt - 1) >> bits::BitToIntIndexShift;
  const MutableSpan<int> int_offsets = allocator.allocate_array<int>(ints_num + 1);
  threading::parallel_for(IndexRange(ints_num), 1024, [&](const IndexRange range) {
    if (prepare_bits) {
      prepare_bits(range);
    }
    count_bits_per_int(bits + range.start(), range.size(), int_offsets.data() + range.start());
  });
  /* Bits after the end of the universe in the last integer aren't necessarily zero. */
  const int64_t final_bits_num = universe_size & int64_t(bits::BitIndexMask);
  if (final_bits_num != 0) {
    int_offsets[ints_num - 1] = count_bits_uint64(bits[ints_num - 1] &
                                                  bits::mask_first_n_bits(final_bits_num));
  }
  offset_indices::accumulate_counts_to_offsets(int_offsets);

  RankedBitSpan lookup;
  lookup.bits_ = BoundedBitSpan(bits, universe_size);
  lookup.int_offsets_ = int_offsets;
  return lookup;
}

RankedBitSpan RankedBitSpan::from_bits(const BoundedBitSpan bits, LinearAllocator<> &allocator)
{
  BLI_assert(bits.offset() == 0);
  return RankedBitSpan::build(bits.data(), bits.size(), allocator, nullptr);
}

RankedBitSpan RankedBitSpan::from_mask(const IndexMask &mask,
                                       const int64_t universe_size,
                                       LinearAllocator<> &allocator)
{
  BLI_assert(mask.min_array_size() <= universe_size);
  const MutableSpan<bits::BitInt> ints = allocator.allocate_array<bits::BitInt>(
      (universe_size + bits::BitsPerInt - 1) >> bits::BitToIntIndexShift);
  return RankedBitSpan::build(
      ints.data(), universe_size, allocator, [&](const IndexRange ints_range) {
        ints.slice(ints_range).fill(0);
        const IndexRange bit_range = IndexRange::from_begin_end(
            ints_range.start() * bits::BitsPerInt,
            std::min(ints_range.one_after_last() * bits::BitsPerInt, universe_size));
        mask.slice_content(bit_range).set_bits(MutableBitSpan(ints.data(), bit_range),
                                               -bit_range.start());
      });
}

}  // namespace blender
