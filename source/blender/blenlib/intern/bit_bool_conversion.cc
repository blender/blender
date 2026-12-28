/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bli
 */

#include <cstring>

#include "BLI_bit_bool_conversion.hh"
#include "BLI_simd.hh"
#include "BLI_system.hh"

#if BLI_HAVE_SSE2 && (defined(__GNUC__) || defined(__clang__)) && defined(__x86_64__)
#  define BLI_BOOLS_TO_BITS_AVX2_TRY 1
#else
#  define BLI_BOOLS_TO_BITS_AVX2_TRY 0
#endif

namespace blender::bits {

/** Convert #BitsPerInt bools to bits. */
static BitInt bools_to_int(const bool *bools)
{
  BitInt result = 0;
#if BLI_HAVE_SSE2
  const __m128i zero = _mm_setzero_si128();
  for (int i = 0; i < BitsPerInt; i += 16) {
    const __m128i group = _mm_loadu_si128(reinterpret_cast<const __m128i *>(bools + i));
    /* Compress the byte-mask from the comparison by taking one bit from each byte. */
    const uint32_t is_false = uint32_t(_mm_movemask_epi8(_mm_cmpeq_epi8(group, zero)));
    result |= BitInt(is_false) << i;
  }
  return ~result;
#else
  for (int i = 0; i < BitsPerInt; i++) {
    result |= BitInt(bools[i]) << i;
  }
  return result;
#endif
}

/** Same as above, but for fewer than #BitsPerInt bools. The remaining bits are zeroed. */
static BitInt bools_to_partial_int(const bool *bools, const int64_t size)
{
  BLI_assert(size < BitsPerInt);
  bool buffer[BitsPerInt] = {};
  std::copy_n(bools, size, buffer);
  return bools_to_int(buffer);
}

static void or_bools_into_ints(const bool *bools, const int64_t ints_num, BitInt *r_ints)
{
  for (int64_t i = 0; i < ints_num; i++) {
    r_ints[i] |= bools_to_int(bools + i * BitsPerInt);
  }
}

#if BLI_BOOLS_TO_BITS_AVX2_TRY
[[gnu::target("avx2")]] static void or_bools_into_ints_avx2(const bool *bools,
                                                            const int64_t ints_num,
                                                            BitInt *r_ints)
{
  static_assert(BitsPerInt % 32 == 0);
  const __m256i zero = _mm256_setzero_si256();
  for (int64_t int_i = 0; int_i < ints_num; int_i++) {
    const bool *int_bools = bools + int_i * BitsPerInt;
    BitInt is_false = 0;
    for (int i = 0; i < BitsPerInt; i += 32) {
      const __m256i group = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(int_bools + i));
      const uint32_t mask = uint32_t(_mm256_movemask_epi8(_mm256_cmpeq_epi8(group, zero)));
      is_false |= BitInt(mask) << i;
    }
    r_ints[int_i] |= ~is_false;
  }
}
#endif

void or_bools_into_bits(const Span<bool> bools, MutableBitSpan r_bits)
{
  BLI_assert(r_bits.size() >= bools.size());
  if (bools.is_empty()) {
    return;
  }

  const AlignedIndexRanges ranges = split_index_range_by_alignment(
      r_bits.bit_range().take_front(bools.size()), BitsPerInt);
  const bool *src = bools.data();
  if (!ranges.prefix.is_empty()) {
    BitInt *dst = int_containing_bit(r_bits.data(), ranges.prefix.start());
    *dst |= bools_to_partial_int(src, ranges.prefix.size())
            << (ranges.prefix.start() & int64_t(BitIndexMask));
    src += ranges.prefix.size();
  }
  if (!ranges.aligned.is_empty()) {
    const int64_t ints_num = ranges.aligned.size() / BitsPerInt;
    BitInt *dst = int_containing_bit(r_bits.data(), ranges.aligned.start());
#if BLI_BOOLS_TO_BITS_AVX2_TRY
    static const bool use_avx2 = BLI_cpu_support_avx2();
    if (use_avx2) {
      or_bools_into_ints_avx2(src, ints_num, dst);
    }
    else
#endif
    {
      or_bools_into_ints(src, ints_num, dst);
    }
    src += ranges.aligned.size();
  }
  if (!ranges.suffix.is_empty()) {
    BitInt *dst = int_containing_bit(r_bits.data(), ranges.suffix.start());
    *dst |= bools_to_partial_int(src, ranges.suffix.size());
  }
}

}  // namespace blender::bits
