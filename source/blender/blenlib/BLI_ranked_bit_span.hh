/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bli
 */

#pragma once

#include <algorithm>

#include "BLI_bit_span.hh"
#include "BLI_function_ref.hh"
#include "BLI_index_mask_fwd.hh"
#include "BLI_linear_allocator.hh"
#include "BLI_span.hh"

namespace blender {

namespace offset_indices {
template<typename T> class OffsetIndices;
}

/**
 * A ranked bit span is a bit span combined with the offsets at which each integer's bits start in
 * the ranked order of the set bits. This can be used to find the position of each index of a
 * subset. For example, it is equivalent to the reverse map array created by
 * #index_mask::build_reverse_map but about 20 times smaller.
 *
 * This is a view type, with data owned elsewhere (often by an allocator passed into constructors).
 */
class RankedBitSpan {
  /** The subset, starting at the first bit of the first integer. */
  BoundedBitSpan bits_;
  /** The number of indices in the subset before each #bits::BitInt, followed by the total. */
  Span<int> int_offsets_;

 public:
  /** Create an empty lookup with an empty universe. */
  RankedBitSpan() = default;

  RankedBitSpan(BoundedBitSpan bits, Span<int> int_offsets);

  /** The number of offsets necessary for a universe size. */
  static int64_t int_offsets_num(int64_t universe_size);

  /**
   * Create a subset lookup that references existing bits. Only the offsets are allocated, and the
   * bits must stay alive as long as the lookup is used.
   */
  static RankedBitSpan from_bits(BoundedBitSpan bits, LinearAllocator<> &allocator);

  /** Create a subset lookup from an #IndexMask. */
  static RankedBitSpan from_mask(const IndexMask &mask,
                                 int64_t universe_size,
                                 LinearAllocator<> &allocator);

  /**
   * Create a lookup from the grouped indices to the group each index is part of. Bit at the last
   * index of every group is set, so groups must not be empty, and the first offset must be zero.
   */
  static RankedBitSpan from_group_ends(offset_indices::OffsetIndices<int> groups,
                                       LinearAllocator<> &allocator);
  static RankedBitSpan from_group_ends(offset_indices::OffsetIndices<int> groups,
                                       MutableBoundedBitSpan r_bits,
                                       MutableSpan<int> r_int_offsets);

  /**
   * Create a subset lookup directly from a predicate. When a mask isn't necessary for some other
   * purpose, this is faster than creating a mask and using the #from_mask constructor.
   */
  template<typename Fn>
  static RankedBitSpan from_predicate(int64_t universe_size,
                                      LinearAllocator<> &allocator,
                                      const Fn &predicate);

  /** The subset as bits, with one bit for every index in the universe. */
  BoundedBitSpan bits() const
  {
    return bits_;
  }

  /** The number of indices in the subset. */
  int size() const
  {
    return int_offsets_.is_empty() ? 0 : int_offsets_.last();
  }

  /**
   * The number of set bits before the index: for set bits, the position in the subset, and for
   * unset bits, the position of the next index in the subset, or #size() if there is none. The
   * index must be in the universe, `[0, universe_size)`.
   */
  int rank(int index) const;

  /** The position of an index that is known to be in the subset. Same as #rank otherwise. */
  int index_of(int index) const;

  /** The position of the index in the subset, or -1 if the subset doesn't contain it. */
  int index_of_try(int index) const;

 private:
  /**
   * The number of set bits before a bit in the integer at `int_i`, with the integer's value and
   * the mask of the bit passed in so that callers can share them.
   */
  int rank_in_int(int int_i, bits::BitInt value, bits::BitInt bit_mask) const;

  /**
   * Allocate and compute the offsets for the bits in `ints`. If #prepare_bits is provided, it
   * is called first to set chunks of the bits in parallel, in the same task that counts them.
   * Chunks contain whole integers, so tasks never write to the same integer.
   */
  static RankedBitSpan build(const bits::BitInt *bits,
                             int64_t universe_size,
                             MutableSpan<int> int_offsets,
                             FunctionRef<void(IndexRange ints_range)> prepare_bits);
};

inline RankedBitSpan::RankedBitSpan(const BoundedBitSpan bits, const Span<int> int_offsets)
    : bits_(bits), int_offsets_(int_offsets)
{
  BLI_assert(bits.offset() == 0);
  BLI_assert(int_offsets.size() == int_offsets_num(bits.size()));
}

inline int64_t RankedBitSpan::int_offsets_num(const int64_t universe_size)
{
  return bits::required_ints_for_bits(universe_size) + 1;
}

template<typename Fn>
inline RankedBitSpan RankedBitSpan::from_predicate(const int64_t universe_size,
                                                   LinearAllocator<> &allocator,
                                                   const Fn &predicate)
{
  const MutableSpan<bits::BitInt> ints = allocator.allocate_array<bits::BitInt>(
      bits::required_ints_for_bits(universe_size));
  const MutableSpan<int> offsets = allocator.allocate_array<int>(int_offsets_num(universe_size));
  return RankedBitSpan::build(
      ints.data(), universe_size, offsets, [&](const IndexRange ints_range) {
        for (const int64_t int_i : ints_range) {
          const IndexRange range = IndexRange::from_begin_end(
              int_i * bits::BitsPerInt, std::min((int_i + 1) * bits::BitsPerInt, universe_size));
          /* Accumulate in a register to avoid read-modify-write for every bit. */
          bits::BitInt value = 0;
          for (const int64_t i : range.index_range()) {
            value |= bits::BitInt(predicate(range[i])) << i;
          }
          ints[int_i] = value;
        }
      });
}

inline int RankedBitSpan::rank_in_int(const int int_i,
                                      const bits::BitInt value,
                                      const bits::BitInt bit_mask) const
{
  return int_offsets_[int_i] + count_bits_uint64(value & (bit_mask - 1));
}

inline int RankedBitSpan::rank(const int index) const
{
  BLI_assert(bits_.index_range().contains(index));
  const int int_i = index >> bits::BitToIntIndexShift;
  return this->rank_in_int(
      int_i, bits_.data()[int_i], bits::mask_single_bit(index & bits::BitIndexMask));
}

inline int RankedBitSpan::index_of(const int index) const
{
  BLI_assert(bits_[index]);
  return this->rank(index);
}

inline int RankedBitSpan::index_of_try(const int index) const
{
  BLI_assert(bits_.index_range().contains(index));
  const int int_i = index >> bits::BitToIntIndexShift;
  const bits::BitInt value = bits_.data()[int_i];
  const bits::BitInt bit_mask = bits::mask_single_bit(index & bits::BitIndexMask);
  if (!(value & bit_mask)) {
    return -1;
  }
  return this->rank_in_int(int_i, value, bit_mask);
}

}  // namespace blender
