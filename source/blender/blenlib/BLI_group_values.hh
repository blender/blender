/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bli
 */

#pragma once

#include <algorithm>
#include <atomic>
#include <type_traits>

#include "BLI_array.hh"
#include "BLI_compiler_compat.hh"
#include "BLI_hash.hh"
#include "BLI_index_mask.hh"
#include "BLI_linear_allocator.hh"
#include "BLI_map.hh"
#include "BLI_math_base_c.hh"
#include "BLI_offset_indices.hh"
#include "BLI_ranked_bit_span.hh"
#include "BLI_span.hh"
#include "BLI_task.hh"
#include "BLI_vector.hh"
#include "BLI_vector_set.hh"

#include "PRF_profile.hh"

namespace blender::array_utils {

namespace detail {

template<typename T>
BLI_NOINLINE_NOCLONE int group_values_to_indices_serial(const Span<T> values,
                                                        const IndexMask &mask,
                                                        MutableSpan<int> r_group_indices,
                                                        Vector<int> *r_first_indices)
{
  using ValueSet = VectorSet<T,
                             64,
                             DefaultProbingStrategy,
                             DefaultHash<T>,
                             DefaultEquality<T>,
                             SimpleVectorSetSlot<T, int>>;
  ValueSet unique_values;
  /* Avoid rehashing, the number of values is limited by the serial size threshold. */
  unique_values.reserve(mask.size());
  mask.foreach_index_optimized<int>([&](const int i, const int pos) {
    const int group = unique_values.index_of_or_add(values[i]);
    if (r_first_indices && group == r_first_indices->size()) {
      r_first_indices->append(i);
    }
    r_group_indices[pos] = group;
  });
  return unique_values.size();
}

/**
 * Bucket index for parallel grouping. Equal values must map to the same bucket. The high bits of
 * the mixed hash are used to be independent from low bits used by the hash table in each bucket.
 */
template<typename T> inline int value_bucket(const T &value, const int bucket_bits)
{
  /* Multiplying by 2^64 divided by the golden ratio ("Fibonacci hashing") mixes all bits of the
   * hash into the high bits. Many default hashes only have good entropy in their low bits. */
  const uint64_t hash = get_default_hash(value) * 0x9E3779B97F4A7C15ull;
  return int((hash >> 32) >> (32 - bucket_bits));
}

/**
 * Partition elements into buckets by hash, keeping the order within each bucket. Then find the
 * first occurence of every value in each bucket independently with a small hash table. The group
 * indices are the ranks of the first elements.
 */
template<typename T, bool MaskIsRange>
BLI_NOINLINE_NOCLONE int group_values_to_indices_parallel(const Span<T> values,
                                                          const IndexMask &mask,
                                                          const int bucket_bits,
                                                          MutableSpan<int> r_group_indices,
                                                          Vector<int> *r_first_indices)
{
  const int64_t buckets_num = int64_t(1) << bucket_bits;

  /* Count the values in every bucket, separately for every chunk of the mask. Use at most 64
   * chunks with at least 4096 elements, which is enough for parallelism but keeps the size of the
   * per-chunk bucket counts and the work to accumulate them small. */
  const int64_t chunk_size = std::max<int64_t>(4096, divide_ceil_ul(mask.size(), 64));
  const int64_t chunks_num = divide_ceil_ul(mask.size(), chunk_size);
  const auto chunk_range = [&](const int64_t chunk) {
    return IndexRange::from_begin_end(chunk * chunk_size,
                                      std::min((chunk + 1) * chunk_size, mask.size()));
  };
  Array<int> chunk_bucket_offsets(chunks_num * buckets_num, 0);
  threading::parallel_for(IndexRange(chunks_num), 1, [&](const IndexRange chunks) {
    for (const int64_t chunk : chunks) {
      MutableSpan<int> counts = chunk_bucket_offsets.as_mutable_span().slice(chunk * buckets_num,
                                                                             buckets_num);
      const IndexMask chunk_mask = mask.slice(chunk_range(chunk));
      chunk_mask.foreach_index_optimized<int>(
          [&](const int i) { counts[value_bucket(values[i], bucket_bits)]++; });
    }
  });

  /* Accumulate the counts so every bucket stores its elements in order, chunk by chunk. */
  Array<int> bucket_offset_data(buckets_num + 1);
  threading::parallel_for(IndexRange(buckets_num), 256, [&](const IndexRange buckets) {
    for (const int64_t bucket : buckets) {
      int count = 0;
      for (const int64_t chunk : IndexRange(chunks_num)) {
        count += chunk_bucket_offsets[chunk * buckets_num + bucket];
      }
      bucket_offset_data[bucket] = count;
    }
  });
  const OffsetIndices<int> bucket_offsets = offset_indices::accumulate_counts_to_offsets(
      bucket_offset_data);
  threading::parallel_for(IndexRange(buckets_num), 256, [&](const IndexRange buckets) {
    for (const int64_t bucket : buckets) {
      int offset = bucket_offsets[bucket].start();
      for (const int64_t chunk : IndexRange(chunks_num)) {
        int &chunk_offset = chunk_bucket_offsets[chunk * buckets_num + bucket];
        const int count = chunk_offset;
        chunk_offset = offset;
        offset += count;
      }
    }
  });

  /* Buckets store the positions of their elements, and values are read from the input. When the
   * mask is a range, the element index is computed from the position, otherwise it is stored. */
  struct BucketItemWithIndex {
    int index;
    int pos;
  };
  struct BucketItemInRange {
    int pos;
  };
  using BucketItem = std::conditional_t<MaskIsRange, BucketItemInRange, BucketItemWithIndex>;
  const int mask_start = MaskIsRange ? int(mask.first()) : 0;
  const auto item_value = [&](const BucketItem &item) -> const T & {
    if constexpr (MaskIsRange) {
      return values[mask_start + item.pos];
    }
    else {
      return values[item.index];
    }
  };
  Array<BucketItem> bucket_items(mask.size(), NoInitialization());
  threading::parallel_for(IndexRange(chunks_num), 1, [&](const IndexRange chunks) {
    for (const int64_t chunk : chunks) {
      MutableSpan<int> offsets = chunk_bucket_offsets.as_mutable_span().slice(chunk * buckets_num,
                                                                              buckets_num);
      const IndexRange range = chunk_range(chunk);
      const IndexMask chunk_mask = mask.slice(range);
      chunk_mask.foreach_index_optimized<int>([&](const int i, const int pos) {
        int &bucket_offset = offsets[value_bucket(values[i], bucket_bits)];
        const int global_pos = int(range.start()) + pos;
        if constexpr (MaskIsRange) {
          bucket_items[bucket_offset] = BucketItem{global_pos};
        }
        else {
          bucket_items[bucket_offset] = BucketItem{i, global_pos};
        }
        bucket_offset++;
      });
    }
  });
  chunk_bucket_offsets = {};

  /* For every element, find the position of the first element with the same value. Every
   * position is in exactly one bucket, so the array is fully written. */
  std::atomic<int> groups_num = 0;
  threading::parallel_for(bucket_offsets.index_range(), 1, [&](const IndexRange buckets) {
    Map<T, int> first_by_value;
    int local_groups_num = 0;
    for (const int64_t bucket : buckets) {
      const Span<BucketItem> items = bucket_items.as_span().slice(bucket_offsets[bucket]);
      first_by_value.clear_and_keep_capacity();
      first_by_value.reserve(items.size() / 2);
      for (const BucketItem &item : items) {
        const int first = first_by_value.lookup_or_add(item_value(item), item.pos);
        r_group_indices[item.pos] = first;
      }
      local_groups_num += first_by_value.size();
    }
    groups_num.fetch_add(local_groups_num, std::memory_order_relaxed);
  });
  bucket_items = {};

  if (groups_num == mask.size()) {
    /* Without duplicates, every element is the first in its group, so the positions written above
     * are already the group indices. */
    if (r_first_indices) {
      r_first_indices->resize(mask.size());
      mask.to_indices(r_first_indices->as_mutable_span());
    }
    return groups_num;
  }

  /* The first elements of the groups are the elements that are their own first element. The group
   * index is the rank of the first element among all first elements. */
  LinearAllocator<> allocator;
  const RankedBitSpan first_positions = RankedBitSpan::from_predicate(
      mask.size(), allocator, [&](const int pos) { return r_group_indices[pos] == pos; });
  if (r_first_indices) {
    r_first_indices->reinitialize(first_positions.size());
  }
  mask.foreach_index_optimized<int>(
      [&](const int i, const int pos) {
        const int first = r_group_indices[pos];
        const int group = first_positions.index_of(first);
        r_group_indices[pos] = group;
        if (r_first_indices && first == pos) {
          (*r_first_indices)[group] = i;
        }
      },
      exec_mode::grain_size(4096));

  return first_positions.size();
}

}  // namespace detail

/**
 * Find a compact index for every unique value, in the order that the values first appear. Like
 * #group_ids_to_indices, but for any type with a hash and equality, which is slower than the
 * lookup table used for dense integer IDs. Large inputs are processed in parallel, the result
 * does not depend on the number of threads.
 *
 * \param mask: A selection for processed values of #src.
 * \param r_group_indices: Per element, the index of the (compressed/not sparse) unique element.
 * \param r_first_indices: Optional. Per group (unique element), the first input with the value.
 * \return The number of groups (unique elements).
 */
template<typename T>
inline int group_values_to_indices(const Span<T> values,
                                   const IndexMask &mask,
                                   MutableSpan<int> r_group_indices,
                                   Vector<int> *r_first_indices = nullptr)
{
  PRF_scope(ProfileCategory::Default);
  BLI_assert(r_group_indices.size() == mask.size());
  /* Below this size, the work in each parallel step is too small to make up for the cost of
   * distributing it to other threads. */
  constexpr int64_t serial_size_threshold = 1 << 16;
  if (mask.size() < serial_size_threshold) {
    return detail::group_values_to_indices_serial(values, mask, r_group_indices, r_first_indices);
  }
  /* Keep buckets small enough that their hash tables stay in cache. */
  constexpr int64_t bucket_size_target = 4096;
  int bucket_bits = 0;
  while (bucket_bits < 16 && (mask.size() >> bucket_bits) > bucket_size_target) {
    bucket_bits++;
  }
  if (mask.to_range()) {
    return detail::group_values_to_indices_parallel<T, true>(
        values, mask, bucket_bits, r_group_indices, r_first_indices);
  }
  return detail::group_values_to_indices_parallel<T, false>(
      values, mask, bucket_bits, r_group_indices, r_first_indices);
}

}  // namespace blender::array_utils
