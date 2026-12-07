/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup DNA
 * \brief DNA handling
 *
 * Lowest-level functions for decoding the parts of a saved .blend
 * file, including interpretation of its SDNA block and conversion of
 * contents of other parts according to the differences between that
 * SDNA and the SDNA of the current (running) version of Blender.
 */

#define DNA_GENFILE_VERSIONING_MACROS_LEGACY

#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>

#include <fmt/format.h>

#include "MEM_guardedalloc.h"

#include "BLI_index_range.hh"
#include "BLI_map.hh"
#include "BLI_math_matrix_types.hh"
#include "BLI_set.hh"
#include "BLI_string_ref.hh"
#include "BLI_utildefines.hh"
#include "BLI_vector.hh"
#include "BLI_vector_set.hh"

#include "DNA_genfile.h"
#include "DNA_print.hh"
#include "DNA_sdna_pointers.hh"
#include "DNA_sdna_types.h" /* for SDNA ;-) */

namespace blender {

/**
 * \section dna_genfile Overview
 *
 * - please NOTE: no builtin security to detect input of double structs
 * - if you want a struct not to be in DNA file: add two hash marks above it `(#<enter>#<enter>)`.
 *
 * Structure DNA data is added to each blender file and to each executable, this to detect
 * in .blend files new variables in structs, changed array sizes, etc. It is also used for
 * converting pointer size (32-64 bits) (and it used to be to handle endianness).
 * As an extra, Python uses a call to detect run-time the contents of a blender struct.
 *
 * Create a structDNA: only needed when one of the input include (.h) files change.
 * File Syntax:
 * \code{.unparsed}
 *     SDNA (4 bytes) (magic number)
 *     NAME (4 bytes)
 *     <nr> (4 bytes) amount of names `int`.
 *     <string>
 *     <string>
 *     ...
 *     ...
 *     TYPE (4 bytes)
 *     <nr> amount of types `int`.
 *     <string>
 *     <string>
 *     ...
 *     ...
 *     TLEN (4 bytes)
 *     <len> (short) the lengths of types
 *     <len>
 *     ...
 *     ...
 *     STRC (4 bytes)
 *     <nr> amount of structs `int`.
 *     <typenr><nr_of_elems> <typenr><namenr> <typenr><namenr> ...
 * \endcode
 *
 * **Remember to read/write integer and short aligned!**
 *
 * While writing a file, the names of a struct is indicated with a type number,
 * to be found with: `type = DNA_struct_find_with_alias(SDNA *, StringRef)`
 * The value of `type` corresponds with the index within the structs array
 *
 * When writing .blend files, #DNA_sdna_encode_subset can emit only the structs that were
 * actually used, which makes .blend files smaller.
 *
 * ALLOWED AND TESTED CHANGES IN STRUCTS:
 *  - Type change (a char to float will be divided by 255).
 *  - Location within a struct (everything can be randomly mixed up).
 *  - Struct within struct (within struct etc), this is recursive.
 *  - Adding new elements, will be default initialized zero.
 *  - Removing elements.
 *  - Change of array sizes.
 *  - Change of a pointer type: when the name doesn't change the contents is copied.
 *
 * NOT YET:
 *  - array (`vec[3]`) to float struct (`vec3f`).
 *
 * DONE:
 *  - Pointer conversion (32-64 bits).
 *
 * IMPORTANT:
 *  - Do not use #defines in structs for array lengths, this cannot be read by the dna functions.
 *  - Do not use `uint`, but unsigned int instead, `ushort` and `ulong` are allowed.
 *  - Only use a long in Blender if you want this to be the size of a pointer. so it is
 *    32 bits or 64 bits, dependent at the cpu architecture.
 *  - Chars are always unsigned
 *  - Alignment of variables has to be done in such a way, that any system does
 *    not create 'padding' (gaps) in structures. So make sure that:
 *    - short: 2 aligned.
 *    - int: 4 aligned.
 *    - float: 4 aligned.
 *    - double: 8 aligned.
 *    - long: 8 aligned.
 *    - int64: 8 aligned.
 *    - struct: 8 aligned.
 *  - the sdna functions have several error prints builtin,
 *    always check blender running from a console.
 */

/* NOTE: this is endianness-sensitive. */
/* Little Endian */
#define MAKE_ID(a, b, c, d) (int(d) << 24 | int(c) << 16 | (b) << 8 | (a))

/* ************************* DIV ********************** */

SDNA::~SDNA()
{
  if (this->data_alloc) {
    MEM_delete(this->data);
  }
}

int DNA_struct_size(const SDNA *sdna, int struct_index)
{
  return sdna->types_size[sdna->structs[struct_index]->type_index];
}

/**
 * Return true if the name indicates a pointer of some kind.
 */
static bool ispointer(const StringRef name)
{
  /* check if pointer or function pointer */
  return (name[0] == '*' || (name[0] == '(' && name[1] == '*'));
}

int DNA_struct_member_size(const SDNA *sdna, short type, short member_index)
{
  const StringRef cp = sdna->members[member_index];
  int len = 0;

  /* is it a pointer or function pointer? */
  if (ispointer(cp)) {
    /* has the name an extra length? (array) */
    len = sdna->pointer_size * sdna->members_array_num[member_index];
  }
  else if (sdna->types_size[type]) {
    /* has the name an extra length? (array) */
    len = int(sdna->types_size[type]) * sdna->members_array_num[member_index];
  }

  return len;
}

#if 0
static void printstruct(SDNA *sdna, short struct_index)
{
  /* is for debug */

  SDNA_Struct *struct_info = sdna->structs[struct_index];
  printf("struct %s\n", sdna->types[struct_info->type]);

  for (int b = 0; b < struct_info->members_len; b++) {
    SDNA_StructMember *struct_member = &struct_info->members[b];
    printf("   %s %s\n", sdna->types[struct_member->type], sdna->names[struct_member->name]);
  }
}
#endif

/**
 * Returns the index of the struct info for the struct with the specified name.
 */
static int dna_struct_find_index_ex_impl(
    /* From SDNA struct. */
    const Span<StringRef> types,
    const int /*types_num*/,
    const Span<SDNA_Struct *> structs,
#ifdef WITH_DNA_GHASH
    const Map<StringRef, int> &structs_map,
#endif
    /* Regular args. */
    const StringRef str,
    uint *struct_index_last)
{
  if (*struct_index_last < structs.size()) {
    const SDNA_Struct *struct_info = structs[*struct_index_last];
    if (types[struct_info->type_index] == str) {
      return *struct_index_last;
    }
  }

#ifdef WITH_DNA_GHASH
  if (const std::optional<int> struct_index = structs_map.lookup_try(str)) {
    *struct_index_last = *struct_index;
    return *struct_index;
  }
#else
  {
    for (int struct_index = 0; struct_index < types_num; struct_index++) {
      const SDNA_Struct *struct_info = structs[struct_index];
      if (types[struct_info->type] == str) {
        *struct_index_last = struct_index;
        return struct_index;
      }
    }
  }
#endif
  return -1;
}

int DNA_struct_find_index_without_alias_ex(const SDNA *sdna,
                                           const StringRef str,
                                           uint *struct_index_last)
{
  return dna_struct_find_index_ex_impl(
      /* Expand SDNA. */
      sdna->types,
      sdna->types_num,
      sdna->structs,
#ifdef WITH_DNA_GHASH
      sdna->types_to_structs_map,
#endif
      /* Regular args. */
      str,
      struct_index_last);
}

int DNA_struct_find_index_with_alias_ex(const SDNA *sdna,
                                        const StringRef str,
                                        uint *struct_index_last)
{
  return dna_struct_find_index_ex_impl(
      /* Expand SDNA. */
      sdna->alias.types,
      sdna->types_num,
      sdna->structs,
#ifdef WITH_DNA_GHASH
      sdna->alias.types_to_structs_map,
#endif
      /* Regular args. */
      str,
      struct_index_last);
}

int DNA_struct_find_index_without_alias(const SDNA *sdna, const StringRef str)
{
  uint index_last_dummy = UINT_MAX;
  return DNA_struct_find_index_without_alias_ex(sdna, str, &index_last_dummy);
}

int DNA_struct_find_with_alias(const SDNA *sdna, const StringRef str)
{
  uint index_last_dummy = UINT_MAX;
  return DNA_struct_find_index_with_alias_ex(sdna, str, &index_last_dummy);
}

bool DNA_struct_exists_with_alias(const SDNA *sdna, const StringRef str)
{
  return DNA_struct_find_with_alias(sdna, str) != -1;
}

/* ************************* END DIV ********************** */

/* ************************* READ DNA ********************** */

BLI_INLINE const char *pad_up_4(const char *ptr)
{
  return reinterpret_cast<const char *>((uintptr_t(ptr) + 3) & ~3);
}

template<typename T>
static T sdna_data_pointer_read(T &data,
                                const int64_t num,
                                const void *const data_pointer_end,
                                const char **r_error_message)
{
  BLI_STATIC_ASSERT(std::is_pointer_v<T> && std::is_const_v<std::remove_pointer_t<T>>,
                    "Data type for this util must be a pointer to const data")
  BLI_assert_msg(num >= 0, "Caller should ensure read size is always >= 0");
  if ((data + num) > data_pointer_end) [[unlikely]] {
    *r_error_message = "Invalid data in SDNA file";
    return nullptr;
  }
  T ret = data;
  data += num;
  return ret;
}

template<typename T>
static bool sdna_data_validate_array_size(const int64_t size,
                                          T data_pointer_current,
                                          const void *const data_pointer_end,
                                          const char **r_error_message)
{
  BLI_STATIC_ASSERT(std::is_pointer_v<T> && std::is_const_v<std::remove_pointer_t<T>>,
                    "Data type for this util must be a pointer to const data")
  if (size < 0 || size > (static_cast<T>(data_pointer_end) - data_pointer_current)) [[unlikely]] {
    *r_error_message = "Invalid array size data in SDNA file";
    return false;
  }
  return true;
}

static const StringRef sdna_data_pointer_read_string(const char *&data,
                                                     const void *const data_pointer_end,
                                                     const char **r_error_message)
{
  BLI_assert(static_cast<const char *>(data_pointer_end) >= data);
  const char *str_end = std::char_traits<char>::find(
      data, size_t(static_cast<const char *>(data_pointer_end) - data), '\0');
  if (!str_end) [[unlikely]] {
    *r_error_message = "Invalid string data in SDNA file";
    return nullptr;
  }
  const int64_t string_size = str_end - data;
  BLI_assert(string_size >= 0);
  /* Non-empty string is a hard requirement by all use-cases currently. */
  if (!string_size) [[unlikely]] {
    *r_error_message = "Invalid string data in SDNA file";
    return nullptr;
  }
  StringRef ret = StringRef(data, string_size);
  data += (string_size + 1); /* String size + null terminator. */
  return ret;
}

/**
 * Check a struct's declared size matches the sum of its member sizes.
 *
 * Blender's own DNA always satisfies this (`makesdna` uses explicit `_pad` members, never implicit
 * padding), so a mismatch means corrupt sizes - which would let struct reconstruction stride
 * `old_block` past the end of the file data.
 *
 * NOTE: must run after `members_array_num`, `types_size` & `pointer_size` are set up.
 * #SDNA_StructMember::member_index must already be initialized & validated too.
 *
 * \param voided_members_size: Size of members changed to `void` on load, which are still
 * included in the declared struct size.
 */
static bool sdna_struct_size_check(const SDNA *sdna,
                                   const SDNA_Struct *struct_info,
                                   const int64_t voided_members_size,
                                   const char **r_error_message)
{
  int64_t members_size = voided_members_size;
  for (const SDNA_StructMember &member : Span(struct_info->members, struct_info->members_num)) {
    const StringRef member_name = sdna->members[member.member_index];
    const int64_t array_num = sdna->members_array_num[member.member_index];
    const int64_t member_size = ispointer(member_name) ? sdna->pointer_size :
                                                         sdna->types_size[member.type_index];
    if (member_size < 0) [[unlikely]] {
      *r_error_message = "Invalid struct member size in SDNA file";
      return false;
    }
    members_size += member_size * array_num;
  }
  if (members_size != sdna->types_size[struct_info->type_index]) [[unlikely]] {
    *r_error_message = "Invalid struct size in SDNA file";
    return false;
  }
  return true;
}

/**
 * In sdna->data the data, now we convert that to something understandable
 */
static bool init_structDNA(SDNA *sdna, const char **r_error_message)
{
  /* The various pointers iterating over the SDNA::data buffer in this function should never reach
   * this address. */
  const void *const data_pointer_end = sdna->data + sdna->data_size;

  int member_index_gravity_fix = -1;
  const SDNA_Struct *gravity_fix_struct = nullptr;

  const int *int_buf = reinterpret_cast<int *>(const_cast<char *>(sdna->data));
  const int *int_data;
  const short *short_buf;
  const short *short_data;
  const char *char_buf;

  /* Clear pointers in case of error. */
  sdna->types_size = nullptr;

  /* Lazy initialize. */
  sdna->alias = {};

  /* Struct DNA ('SDNA') */
  if (!(int_data = sdna_data_pointer_read(int_buf, 1, data_pointer_end, r_error_message))) {
    return false;
  }
  if (*int_data != MAKE_ID('S', 'D', 'N', 'A')) {
    *r_error_message = "SDNA error in SDNA file";
    return false;
  }

  /* Names array ('NAME') */
  if (!(int_data = sdna_data_pointer_read(int_buf, 1, data_pointer_end, r_error_message))) {
    return false;
  }
  if (*int_data == MAKE_ID('N', 'A', 'M', 'E')) {
    /* NOTE: this is endianness-sensitive. */
    if (!(int_data = sdna_data_pointer_read(int_buf, 1, data_pointer_end, r_error_message)) ||
        !sdna_data_validate_array_size(*int_data, int_buf, data_pointer_end, r_error_message))
    {
      return false;
    }
    if (*int_data > SHRT_MAX) {
      *r_error_message = "Invalid member name count in SDNA file";
      return false;
    }
    sdna->members_num = *int_data;
    sdna->members.resize(sdna->members_num, nullptr);
  }
  if (sdna->members.is_empty()) {
    *r_error_message = "NAME error in SDNA file";
    return false;
  }

  char_buf = reinterpret_cast<const char *>(int_buf);
  for (int member_index = 0; member_index < sdna->members_num; member_index++) {
    const StringRef orig_member_name = sdna_data_pointer_read_string(
        char_buf, data_pointer_end, r_error_message);
    if (orig_member_name.is_empty()) {
      return false;
    }
    sdna->members[member_index] = orig_member_name;

    /* "float gravity [3]" was parsed wrong giving both "gravity" and
     * "[3]"  members. we rename "[3]", and later set the type of
     * "gravity" to "void" so the offsets work out correct. See #20330. */
    if (orig_member_name == "[3]") {
      if (member_index && sdna->members[member_index - 1] == "Cvi") {
        sdna->members[member_index] = "gravity[3]";
        member_index_gravity_fix = member_index;
      }
    }
  }
  char_buf = pad_up_4(char_buf);

  /* Type names array ('TYPE') */
  int_buf = reinterpret_cast<const int *>(char_buf);
  if (!(int_data = sdna_data_pointer_read(int_buf, 1, data_pointer_end, r_error_message))) {
    return false;
  }
  if (*int_data == MAKE_ID('T', 'Y', 'P', 'E')) {
    /* NOTE: this is endianness-sensitive. */
    if (!(int_data = sdna_data_pointer_read(int_buf, 1, data_pointer_end, r_error_message)) ||
        !sdna_data_validate_array_size(*int_data, int_buf, data_pointer_end, r_error_message))
    {
      return false;
    }
    sdna->types_num = *int_data;
    sdna->types = Array<StringRef>(sdna->types_num, nullptr);
  }
  if (sdna->types.is_empty()) {
    *r_error_message = "TYPE error in SDNA file";
    return false;
  }

  char_buf = reinterpret_cast<const char *>(int_buf);
  for (int type_index = 0; type_index < sdna->types_num; type_index++) {
    const StringRef orig_type_name = sdna_data_pointer_read_string(
        char_buf, data_pointer_end, r_error_message);
    if (orig_type_name.is_empty()) {
      return false;
    }
    /* WARNING! See: DNA_struct_rename_legacy_hack_static_from_alias docs. */
    sdna->types[type_index] = DNA_struct_rename_legacy_hack_static_from_alias(orig_type_name);
  }
  char_buf = pad_up_4(char_buf);

  /* Type lengths array ('TLEN') */
  int_buf = reinterpret_cast<const int *>(char_buf);
  if (!(int_data = sdna_data_pointer_read(int_buf, 1, data_pointer_end, r_error_message))) {
    return false;
  }
  short_buf = reinterpret_cast<const short *>(int_buf);
  if (*int_data == MAKE_ID('T', 'L', 'E', 'N')) {
    /* NOTE: this is endianness-sensitive. */
    if (!(short_data = sdna_data_pointer_read(
              short_buf, sdna->types_num, data_pointer_end, r_error_message)))
    {
      return false;
    }
    sdna->types_size = const_cast<short *>(short_data);
  }
  if (!sdna->types_size) {
    *r_error_message = "TLEN error in SDNA file";
    return false;
  }
  /* prevent BUS error */
  if (sdna->types_num & 1) {
    if (!sdna_data_pointer_read(short_buf, 1, data_pointer_end, r_error_message)) {
      return false;
    }
  }

  /* Struct array ('STRC') */
  int_buf = reinterpret_cast<const int *>(short_buf);
  if (!(int_data = sdna_data_pointer_read(int_buf, 1, data_pointer_end, r_error_message))) {
    return false;
  }
  if (*int_data == MAKE_ID('S', 'T', 'R', 'C')) {
    /* NOTE: this is endianness-sensitive. */
    if (!(int_data = sdna_data_pointer_read(int_buf, 1, data_pointer_end, r_error_message)) ||
        !sdna_data_validate_array_size(*int_data, int_buf, data_pointer_end, r_error_message))
    {
      return false;
    }
    const int structs_num = *int_data;
    sdna->structs = Array<SDNA_Struct *, 0>(structs_num, nullptr);
  }
  if (sdna->structs.is_empty()) {
    *r_error_message = "STRC error in SDNA file";
    return false;
  }

  /* Safety check, to ensure that there is no multiple usages of a same struct index. */
  Set<const short> struct_type_indices;
  struct_type_indices.reserve(sdna->structs.size());
  /* Alias data gives every struct member its own name, indexed by a short. */
  int64_t struct_members_total = 0;
  short_buf = reinterpret_cast<const short *>(int_buf);
  for (const int64_t struct_index : sdna->structs.index_range()) {
    /* First read the always-valid part of SDNA_struct (its first two short members). */
    /* NOTE: this is endianness-sensitive. */
    if (!(short_data = sdna_data_pointer_read(short_buf, 2, data_pointer_end, r_error_message))) {
      return false;
    }
    SDNA_Struct *struct_info = reinterpret_cast<SDNA_Struct *>(const_cast<short *>(short_data));

    /* Now validate the size of the SDNA_StructMember array and consume it in the buffer too. */
    BLI_STATIC_ASSERT_ALIGN(SDNA_StructMember, sizeof(short))
    constexpr int64_t struct_member_short_size = (sizeof(SDNA_StructMember) / sizeof(short));
    const int64_t struct_members_size = struct_member_short_size * struct_info->members_num;
    if (!sdna_data_validate_array_size(
            struct_members_size, short_buf, data_pointer_end, r_error_message) ||
        !sdna_data_pointer_read(short_buf, struct_members_size, data_pointer_end, r_error_message))
    {
      return false;
    }
    sdna->structs[struct_index] = const_cast<SDNA_Struct *>(struct_info);

    struct_members_total += struct_info->members_num;
    if (struct_members_total > SHRT_MAX) {
      *r_error_message = "Invalid total struct member count in SDNA file";
      return false;
    }

    if (struct_info->type_index < 0 || struct_info->type_index >= sdna->types_num) {
      *r_error_message = "Invalid struct type index in SDNA file";
      return false;
    }
    if (!struct_type_indices.add(struct_info->type_index)) {
      *r_error_message = "Invalid duplicate struct type index in SDNA file";
      return false;
    }
    for (int64_t struct_member_index : IndexRange(struct_info->members_num)) {
      const SDNA_StructMember &struct_member = struct_info->members[struct_member_index];
      if (struct_member.type_index < 0 || struct_member.type_index >= sdna->types_num) {
        *r_error_message = "Invalid struct member's type index in SDNA file";
        return false;
      }
      if (struct_member.member_index < 0 || struct_member.member_index >= sdna->members_num) {
        *r_error_message = "Invalid struct member's member index in SDNA file";
        return false;
      }
    }

    /* Second part of gravity problem, setting "gravity" type from float (7) to void (9).
     * See #20330.
     *
     * NOTE: The gravity fix only applies to pre-2011 blend-files, which had `void` at
     * type index 9 in their SDNA (`int64_t` was inserted before `void` in the `types`
     * array later, shifting `void` to a later index in current Blender's SDNA, but the
     * file's SDNA loaded here still has `void` at 9). */
    if (member_index_gravity_fix > -1) {
      constexpr int float_type_index = 7;
      constexpr int void_type_index = 9;
      constexpr int gravity_member_index = 4;
      if (sdna->types[struct_info->type_index] == "ClothSimSettings") {
        if (struct_info->members_num < gravity_member_index + 2 ||
            struct_info->members[gravity_member_index].type_index != float_type_index ||
            sdna->members[struct_info->members[gravity_member_index].member_index] != "gravity" ||
            sdna->members[struct_info->members[gravity_member_index + 1].member_index] !=
                "gravity[3]" ||
            float_type_index >= sdna->types_num || sdna->types[float_type_index] != "float" ||
            void_type_index >= sdna->types_num || sdna->types[void_type_index] != "void")
        {
          *r_error_message = "Invalid data in SDNA file";
          return false;
        }
        struct_info->members[gravity_member_index].type_index = void_type_index;
        gravity_fix_struct = struct_info;
      }
    }
  }

  /* The whole SDNA data should have been processed and consumed, so the current pointer should be
   * at the expected 'end' value now. */
  char_buf = reinterpret_cast<const char *>(short_buf);
  if (char_buf != data_pointer_end) {
    *r_error_message = "Invalid data in SDNA file";
    return false;
  }

#ifdef WITH_DNA_GHASH
  {
    /* create a hash lookup to speed up */
    sdna->types_to_structs_map.clear();
    sdna->types_to_structs_map.reserve(sdna->structs.size());
    for (const int64_t struct_index : sdna->structs.index_range()) {
      SDNA_Struct *struct_info = sdna->structs[struct_index];
      sdna->types_to_structs_map.add_new(sdna->types[struct_info->type_index], int(struct_index));
    }
  }
#endif

  /* Calculate 'sdna->pointer_size'.
   *
   * NOTE: Cannot just do `sizeof(void *)` here, since the current DNA may come from a blend-file
   * saved on a different system, using a different pointer size. So instead, use half the size of
   * the #ListBase struct (only made of two pointers).
   */
  {
    const int struct_index = DNA_struct_find_index_without_alias(sdna, "ListBase");

    /* Should never happen, only with corrupt file for example. */
    if (struct_index == -1) [[unlikely]] {
      *r_error_message = "ListBase struct error! Not found.";
      return false;
    }

    const SDNA_Struct *struct_info = sdna->structs[struct_index];
    sdna->pointer_size = sdna->types_size[struct_info->type_index] / 2;

    /* Should never fail, double-check that #ListBase struct is still what is should be
     * (a couple of pointers and nothing else). */
    if (struct_info->members_num != 2 || !ELEM(sdna->pointer_size, 4, 8)) [[unlikely]] {
      *r_error_message = "ListBase struct error: invalid computed pointer-size.";
      return false;
    }
  }

  /* Cache name size. */
  sdna->members_array_num.resize(sdna->members_num);
  for (int member_index = 0; member_index < sdna->members_num; member_index++) {
    const int array_num = DNA_member_array_num(sdna->members[member_index]);
    if (array_num < 0 || array_num > SHRT_MAX) [[unlikely]] {
      *r_error_message = "Invalid struct member array size in SDNA file";
      return false;
    }
    sdna->members_array_num[member_index] = short(array_num);
  }

  /* Reject internally inconsistent DNA before it reaches struct reconstruction. */
  for (const SDNA_Struct *struct_info : sdna->structs) {
    /* The old makesdna counted the wrongly parsed "gravity" float in the struct size. */
    const int64_t voided_members_size = (struct_info == gravity_fix_struct) ? sizeof(float) : 0;
    if (!sdna_struct_size_check(sdna, struct_info, voided_members_size, r_error_message)) {
      return false;
    }
  }

  sdna->types_alignment = Array<int>(sdna->types_num, int(__STDCPP_DEFAULT_NEW_ALIGNMENT__));
  {
    /* TODO: This should be generalized at some point. We should be able to specify `overaligned`
     * types directly in the DNA struct definitions. */
    uint dummy_index = 0;
    const int mat4x4f_struct_index = DNA_struct_find_index_without_alias_ex(
        sdna, "mat4x4f", &dummy_index);
    if (mat4x4f_struct_index > 0) {
      const SDNA_Struct *struct_info = sdna->structs[mat4x4f_struct_index];
      const int mat4x4f_type_index = struct_info->type_index;
      sdna->types_alignment[mat4x4f_type_index] = alignof(float4x4);
    }
  }

  return true;
}

std::unique_ptr<SDNA> DNA_sdna_from_data(const void *data,
                                         const int data_len,
                                         bool data_alloc,
                                         const bool do_alias,
                                         const char **r_error_message)
{
  auto sdna = std::make_unique<SDNA>();
  const char *error_message = nullptr;

  sdna->data_size = data_len;
  if (data_alloc) {
    char *data_copy = MEM_new_array_uninitialized<char>(size_t(data_len), "sdna_data");
    memcpy(data_copy, data, data_len);
    sdna->data = data_copy;
  }
  else {
    sdna->data = static_cast<const char *>(data);
  }
  sdna->data_alloc = data_alloc;

  if (init_structDNA(sdna.get(), &error_message)) {
    if (do_alias) {
      DNA_sdna_alias_data_ensure_structs_map(sdna.get());
    }
    return sdna;
  }

  if (r_error_message == nullptr) {
    fprintf(stderr, "Error decoding blend file SDNA: %s\n", error_message);
  }
  else {
    *r_error_message = error_message;
  }
  return nullptr;
}

const SDNA *DNA_sdna_current_get()
{
  /* This data is read-only and only changes between Blender versions, so it is safe to create once
   * and reuse. */
  static std::unique_ptr<SDNA> g_sdna = DNA_sdna_from_data(DNAstr, DNAlen, false, true, nullptr);
  return g_sdna.get();
}

static void expand_sdna_structs_to_write(const SDNA &sdna,
                                         MutableSpan<bool> sdna_structs_to_write,
                                         MutableSpan<bool> sdna_type_names_to_write)
{
  BLI_assert(sdna_structs_to_write.size() == sdna.structs.size());

  sdna_structs_to_write[SDNA_RAW_DATA_STRUCT_INDEX] = true;

  /* These structs are always expected to exist. They are parsed to determine e.g. the pointer size
   * or offsets into ID. */
  for (const StringRefNull required_name : {"ListBase", "ID", "Library"}) {
    const int struct_index = DNA_struct_find_index_without_alias(&sdna, required_name);
    BLI_assert(struct_index > 0);
    sdna_structs_to_write[struct_index] = true;
  }

  /* Recursively handle all inlined structs. For example, #ARegion contains a #View2D, so the
   * members of that struct have to be written too. */
  Vector<int> structs_to_check;
  for (const int64_t i : sdna_structs_to_write.index_range()) {
    if (sdna_structs_to_write[i]) {
      structs_to_check.append(int(i));
    }
  }

  while (!structs_to_check.is_empty()) {
    const int struct_i = structs_to_check.pop_last();
    const SDNA_Struct &sdna_struct = *sdna.structs[struct_i];
    sdna_type_names_to_write[sdna_struct.type_index] = true;
    for (const int member_i : IndexRange(sdna_struct.members_num)) {
      const SDNA_StructMember &member = sdna_struct.members[member_i];
      if (ispointer(sdna.members[member.member_index])) {
        sdna_type_names_to_write[member.type_index] = true;
        continue;
      }
      const int substruct_i = DNA_struct_find_index_without_alias(&sdna,
                                                                  sdna.types[member.type_index]);
      /* The member may not be a struct but a primitive type such as int or float. */
      if (substruct_i == -1) {
        continue;
      }
      if (sdna_structs_to_write[substruct_i]) {
        continue;
      }
      sdna_structs_to_write[substruct_i] = true;
      structs_to_check.append(substruct_i);
    }
  }
}

Vector<uint8_t> DNA_sdna_encode_subset(const SDNA &sdna, MutableSpan<bool> structs_to_write)
{
  Array<bool> type_names_to_write(sdna.types_num, false);
  for (const SdnaBuiltinType &builtin : builtin_sdna_types) {
    type_names_to_write[builtin.type_index] = true;
  }
  expand_sdna_structs_to_write(sdna, structs_to_write, type_names_to_write);

  const int64_t structs_num = sdna.structs.size();
  BLI_assert(structs_num == structs_to_write.size());

  LinearAllocator<> allocator;
  Array<StringRef> type_names(sdna.types_num);
  Array<short> type_sizes(sdna.types_num, 0);
  for (const int type_i : IndexRange(sdna.types_num)) {
    type_names[type_i] = DNA_struct_rename_legacy_hack_alias_from_static(sdna.types[type_i]);
    if (type_names_to_write[type_i]) {
      type_sizes[type_i] = sdna.types_size[type_i];
    }
  }
  for (const int64_t struct_i : IndexRange(structs_num)) {
    const int type_i = sdna.structs[struct_i]->type_index;
    if (!structs_to_write[struct_i]) {
      /* Members of this struct are not written, so the size must be zero. */
      type_sizes[type_i] = 0;
      if (!type_names_to_write[type_i]) {
        /* Completely unused structs get dummy type names to make the file smaller. */
        type_names[type_i] = allocator.copy_string(fmt::format("#{}", struct_i));
      }
    }
  }

  VectorSet<StringRef> used_member_names;
  for (const int64_t struct_i : IndexRange(structs_num)) {
    if (!structs_to_write[struct_i]) {
      continue;
    }
    const SDNA_Struct &sdna_struct = *sdna.structs[struct_i];
    for (const int member_i : IndexRange(sdna_struct.members_num)) {
      used_member_names.add(sdna.members[sdna_struct.members[member_i].member_index]);
    }
  }

  Vector<uint8_t> dst;
  dst.reserve(32 * 1024);

  auto write = [&](const void *data, const int64_t size) {
    dst.extend(static_cast<const uint8_t *>(data), size);
  };
  auto write_str = [&](const StringRef str) {
    write(str.data(), str.size());
    write("", 1);
  };
  auto pad_to_4 = [&]() {
    const int64_t pad = (4 - (dst.size() & 3)) & 3;
    dst.append_n_times(0, pad);
  };

  /* Write magic 'SDNA' followed by the individual sections encoding the partial sdna. */
  write("SDNA", 4);
  {
    write("NAME", 4);
    const int names_num = int(used_member_names.size());
    write(&names_num, 4);
    for (const StringRef name : used_member_names) {
      write_str(name);
    }
    pad_to_4();
  }
  {
    write("TYPE", 4);
    const int types_num = int(type_names.size());
    write(&types_num, 4);
    for (const StringRef type_name : type_names) {
      write_str(type_name);
    }
    pad_to_4();
  }
  {
    write("TLEN", 4);
    write(type_sizes.data(), sizeof(short) * type_sizes.size());
    pad_to_4();
  }
  {
    write("STRC", 4);
    const int structs_num_i = int(structs_num);
    write(&structs_num_i, 4);

    for (const int64_t struct_i : IndexRange(structs_num)) {
      const SDNA_Struct &sdna_struct = *sdna.structs[struct_i];
      const short struct_type_i = sdna_struct.type_index;
      if (structs_to_write[struct_i]) {
        /* Write the struct with all its members. */
        const short members_num = sdna_struct.members_num;
        write(&struct_type_i, sizeof(struct_type_i));
        write(&members_num, sizeof(members_num));
        for (const int member_i : IndexRange(sdna_struct.members_num)) {
          const SDNA_StructMember &member = sdna_struct.members[member_i];
          const short member_type_i = member.type_index;
          const short member_name_i = used_member_names.index_of_as(
              sdna.members[member.member_index]);
          write(&member_type_i, sizeof(member_type_i));
          write(&member_name_i, sizeof(member_name_i));
        }
      }
      else {
        /* Write the struct without any members. */
        const short members_num = 0;
        write(&struct_type_i, sizeof(struct_type_i));
        write(&members_num, sizeof(members_num));
      }
    }
  }

  return dst;
}

void DNA_sdna_print(const SDNA &sdna, std::ostream &stream)
{
  fmt::memory_buffer buf;
  fmt::appender dst{buf};

  fmt::format_to(dst, "<DNA>\n");
  fmt::format_to(dst, "Types ({}):\n", sdna.types_num);
  for (const int type_i : IndexRange(sdna.types_num)) {
    fmt::format_to(dst, "  [{}] {} ({})\n", type_i, sdna.types[type_i], sdna.types_size[type_i]);
  }

  fmt::format_to(dst, "Structs ({}):\n", sdna.structs.size());
  for (const int64_t struct_i : sdna.structs.index_range()) {
    const SDNA_Struct &sdna_struct = *sdna.structs[struct_i];
    fmt::format_to(dst, "  struct {} {{\n", sdna.types[sdna_struct.type_index]);
    for (const int member_i : IndexRange(sdna_struct.members_num)) {
      const SDNA_StructMember &member = sdna_struct.members[member_i];
      fmt::format_to(
          dst, "    {} {}\n", sdna.types[member.type_index], sdna.members[member.member_index]);
    }
    fmt::format_to(dst, "  }}\n");
  }

  stream << fmt::to_string(buf);
}

/* ******************** END READ DNA ********************** */

/* ******************* HANDLE DNA ***************** */

/**
 * This function changes compare_flags[old_struct_index] from SDNA_CMP_UNKNOWN to something else.
 * It might call itself recursively.
 */
static void set_compare_flags_for_struct(const SDNA *oldsdna,
                                         const SDNA *newsdna,
                                         char *compare_flags,
                                         const int old_struct_index)
{
  if (compare_flags[old_struct_index] != SDNA_CMP_UNKNOWN) {
    /* This flag has been initialized already. */
    return;
  }

  SDNA_Struct *old_struct = oldsdna->structs[old_struct_index];
  const StringRef struct_name = oldsdna->types[old_struct->type_index];

  const int new_struct_index = DNA_struct_find_index_without_alias(newsdna, struct_name);
  if (new_struct_index == -1) {
    /* Didn't find a matching new struct, so it has been removed. */
    compare_flags[old_struct_index] = SDNA_CMP_REMOVED;
    return;
  }

  SDNA_Struct *new_struct = newsdna->structs[new_struct_index];
  if (old_struct->members_num != new_struct->members_num) {
    /* Structs with a different amount of members are not equal. */
    compare_flags[old_struct_index] = SDNA_CMP_NOT_EQUAL;
    return;
  }
  if (oldsdna->types_size[old_struct->type_index] != newsdna->types_size[new_struct->type_index]) {
    /* Structs that don't have the same size are not equal. */
    compare_flags[old_struct_index] = SDNA_CMP_NOT_EQUAL;
    return;
  }

  /* Compare each member individually. */
  for (int member_index = 0; member_index < old_struct->members_num; member_index++) {
    const SDNA_StructMember *old_member = &old_struct->members[member_index];
    const SDNA_StructMember *new_member = &new_struct->members[member_index];

    const StringRef old_type_name = oldsdna->types[old_member->type_index];
    const StringRef new_type_name = newsdna->types[new_member->type_index];
    if (old_type_name != new_type_name) {
      /* If two members have a different type in the same place, the structs are not equal. */
      compare_flags[old_struct_index] = SDNA_CMP_NOT_EQUAL;
      return;
    }

    const StringRef old_member_name = oldsdna->members[old_member->member_index];
    const StringRef new_member_name = newsdna->members[new_member->member_index];
    if (old_member_name != new_member_name) {
      /* If two members have a different name in the same place, the structs are not equal. */
      compare_flags[old_struct_index] = SDNA_CMP_NOT_EQUAL;
      return;
    }

    if (ispointer(old_member_name)) {
      if (oldsdna->pointer_size != newsdna->pointer_size) {
        /* When the struct contains a pointer, and the pointer sizes differ, the structs are not
         * equal. */
        compare_flags[old_struct_index] = SDNA_CMP_NOT_EQUAL;
        return;
      }
    }
    else {
      const int old_member_struct_index = DNA_struct_find_index_without_alias(oldsdna,
                                                                              old_type_name);
      if (old_member_struct_index >= 0) {
        set_compare_flags_for_struct(oldsdna, newsdna, compare_flags, old_member_struct_index);
        if (compare_flags[old_member_struct_index] != SDNA_CMP_EQUAL) {
          /* If an embedded struct is not equal, the parent struct cannot be equal either. */
          compare_flags[old_struct_index] = SDNA_CMP_NOT_EQUAL;
          return;
        }
      }
    }
  }

  compare_flags[old_struct_index] = SDNA_CMP_EQUAL;
}

const char *DNA_struct_get_compareflags(const SDNA *oldsdna, const SDNA *newsdna)
{
  if (oldsdna->structs.is_empty()) {
    printf("error: file without SDNA\n");
    return nullptr;
  }

  char *compare_flags = MEM_new_array_uninitialized<char>(oldsdna->structs.size(),
                                                          "compare flags");
  memset(compare_flags, SDNA_CMP_UNKNOWN, oldsdna->structs.size());

  /* Set correct flag for every struct. */
  for (const int old_struct_index : oldsdna->structs.index_range()) {
    set_compare_flags_for_struct(oldsdna, newsdna, compare_flags, old_struct_index);
    BLI_assert(compare_flags[old_struct_index] != SDNA_CMP_UNKNOWN);
  }

  /* First struct is the fake 'raw data' one (see the #SDNA_TYPE_RAW_DATA 'basic type' definition
   * and its usages). By definition, it is always 'equal'.
   *
   * NOTE: Bugs History (pre-4.3).
   *
   * It used to be `struct Link`, it was skipped in compare_flags (at index `0`). This was a bug,
   * and was dirty-patched by setting `compare_flags[0]` to `SDNA_CMP_EQUAL` unconditionally.
   *
   * Then the `0` struct became `struct DrawDataList`, which was never actually written in
   * blend-files.
   *
   * Write and read blend-file code also has had implicit assumptions that a `0` value in the
   * #BHead.SDNAnr (aka DNA struct index) meant 'raw data', and therefore was not representing any
   * real DNA struct. This assumption has been false for years. By luck, this bug seems to have
   * been fully harmless, for at least the following reasons:
   *   - Read code always ignored DNA struct info in BHead blocks with a `0` value.
   *   - `DrawDataList` data was never actually written in blend-files.
   *   - `struct Link` never needed DNA-versioning.
   *
   * NOTE: This may have been broken in BE/LE conversion cases, however this endianness handling
   * code have likely been dead/never used in practice for many years, and has been removed in
   * Blender 5.0.
   */
  BLI_STATIC_ASSERT(SDNA_RAW_DATA_STRUCT_INDEX == 0, "'raw data' SDNA struct index should be 0")
  compare_flags[SDNA_RAW_DATA_STRUCT_INDEX] = SDNA_CMP_EQUAL;

/* This code can be enabled to see which structs have changed. */
#if 0
  for (int a = 0; a < oldsdna->structs_len; a++) {
    if (compare_flags[a] == SDNA_CMP_NOT_EQUAL) {
      SDNA_Struct *struct_info = oldsdna->structs[a];
      printf("changed: %s\n", oldsdna->types[struct_info->type]);
    }
  }
#endif

  return compare_flags;
}

/**
 * Converts a value of one primitive type to another.
 *
 * \note there is no optimization for the case where \a otype and \a ctype are the same:
 * assumption is that caller will handle this case.
 *
 * \param old_type: Type to convert from.
 * \param new_type: Type to convert to.
 * \param array_len: Number of elements to convert.
 * \param old_data: Buffer containing the old values.
 * \param new_data: Buffer the converted values will be written to.
 */
static void cast_primitive_type(const eSDNA_Type old_type,
                                const eSDNA_Type new_type,
                                const int array_len,
                                const char *old_data,
                                char *new_data)
{
  /* define lengths */
  const int oldlen = DNA_elem_type_size(old_type);
  const int curlen = DNA_elem_type_size(new_type);

  double old_value_f = 0.0;
  /* Intentionally overflow signed values into an unsigned type.
   * Casting back to a signed value preserves the sign (when the new value is signed). */
  uint64_t old_value_i = 0;

  for (int a = 0; a < array_len; a++) {
    switch (old_type) {
      case SDNA_TYPE_CHAR: {
        const char value = *old_data;
        old_value_i = value;
        old_value_f = double(value);
        break;
      }
      case SDNA_TYPE_UCHAR: {
        const uchar value = *reinterpret_cast<const uchar *>(old_data);
        old_value_i = value;
        old_value_f = double(value);
        break;
      }
      case SDNA_TYPE_SHORT: {
        const short value = *reinterpret_cast<const short *>(old_data);
        old_value_i = value;
        old_value_f = double(value);
        break;
      }
      case SDNA_TYPE_USHORT: {
        const ushort value = *reinterpret_cast<const ushort *>(old_data);
        old_value_i = value;
        old_value_f = double(value);
        break;
      }
      case SDNA_TYPE_INT: {
        const int value = *reinterpret_cast<const int *>(old_data);
        old_value_i = value;
        old_value_f = double(value);
        break;
      }
      case SDNA_TYPE_FLOAT: {
        const float value = *reinterpret_cast<const float *>(old_data);
        /* `int64_t` range stored in a `uint64_t`. */
        old_value_i = uint64_t(int64_t(value));
        old_value_f = value;
        break;
      }
      case SDNA_TYPE_DOUBLE: {
        const double value = *reinterpret_cast<const double *>(old_data);
        /* `int64_t` range stored in a `uint64_t`. */
        old_value_i = uint64_t(int64_t(value));
        old_value_f = value;
        break;
      }
      case SDNA_TYPE_INT64: {
        const int64_t value = *reinterpret_cast<const int64_t *>(old_data);
        old_value_i = uint64_t(value);
        old_value_f = double(value);
        break;
      }
      case SDNA_TYPE_UINT64: {
        const uint64_t value = *reinterpret_cast<const uint64_t *>(old_data);
        old_value_i = value;
        old_value_f = double(value);
        break;
      }
      case SDNA_TYPE_INT8: {
        const int8_t value = *reinterpret_cast<const int8_t *>(old_data);
        old_value_i = uint64_t(value);
        old_value_f = double(value);
        break;
      }
      case SDNA_TYPE_VOID:
      case SDNA_TYPE_RAW_DATA:
        BLI_assert_msg(false,
                       "Conversion from SDNA_TYPE_VOID/SDNA_TYPE_RAW_DATA is not supported");
        break;
    }

    switch (new_type) {
      case SDNA_TYPE_CHAR:
        *new_data = char(old_value_i);
        break;
      case SDNA_TYPE_UCHAR:
        *reinterpret_cast<uchar *>(new_data) = uchar(old_value_i);
        break;
      case SDNA_TYPE_SHORT:
        *reinterpret_cast<short *>(new_data) = short(old_value_i);
        break;
      case SDNA_TYPE_USHORT:
        *reinterpret_cast<ushort *>(new_data) = ushort(old_value_i);
        break;
      case SDNA_TYPE_INT:
        *reinterpret_cast<int *>(new_data) = int(old_value_i);
        break;
      case SDNA_TYPE_FLOAT:
        if (old_type < 2) {
          old_value_f /= 255.0;
        }
        *reinterpret_cast<float *>(new_data) = old_value_f;
        break;
      case SDNA_TYPE_DOUBLE:
        if (old_type < 2) {
          old_value_f /= 255.0;
        }
        *reinterpret_cast<double *>(new_data) = old_value_f;
        break;
      case SDNA_TYPE_INT64:
        *reinterpret_cast<int64_t *>(new_data) = int64_t(old_value_i);
        break;
      case SDNA_TYPE_UINT64:
        *reinterpret_cast<uint64_t *>(new_data) = old_value_i;
        break;
      case SDNA_TYPE_INT8:
        *reinterpret_cast<int8_t *>(new_data) = int8_t(old_value_i);
        break;
      case SDNA_TYPE_VOID:
      case SDNA_TYPE_RAW_DATA:
        BLI_assert_msg(false, "Conversion to SDNA_TYPE_VOID/SDNA_TYPE_RAW_DATA is not supported");
        break;
    }

    old_data += oldlen;
    new_data += curlen;
  }
}

static void cast_pointer_32_to_64(const int array_len,
                                  const uint32_t *old_data,
                                  uint64_t *new_data)
{
  for (int a = 0; a < array_len; a++) {
    new_data[a] = old_data[a];
  }
}

static void cast_pointer_64_to_32(const int array_len,
                                  const uint64_t *old_data,
                                  uint32_t *new_data)
{
  /* WARNING: 32-bit Blender trying to load file saved by 64-bit Blender,
   * pointers may lose uniqueness on truncation! (Hopefully this won't
   * happen unless/until we ever get to multi-gigabyte .blend files...) */
  for (int a = 0; a < array_len; a++) {
    new_data[a] = old_data[a] >> 3;
  }
}

/**
 * Equality test on name and `oname` excluding any array-size suffix.
 */
static bool elem_streq(const StringRef name, const StringRef oname)
{
  for (const int64_t a : IndexRange(std::min(name.size(), oname.size()))) {
    if (name[a] != oname[a]) {
      return false;
    }
    if (name[a] == '[' || oname[a] == '[') {
      return true;
    }
  }
  return name.size() == oname.size();
}

/**
 * Returns whether the specified field exists according to the struct format
 * pointed to by old.
 *
 * \param type: Current field type name.
 * \param name: Current field name.
 * \param old: Pointer to struct information in `sdna`.
 * \return true when existing, false otherwise..
 */
static bool elem_exists_impl(
    /* Expand SDNA. */
    const Span<StringRef> types,
    const Span<StringRef> names,
    /* Regular args. */
    const StringRef type,
    const StringRef name,
    const SDNA_Struct *old)
{
  /* in old is the old struct */
  for (int a = 0; a < old->members_num; a++) {
    const SDNA_StructMember *member = &old->members[a];
    const StringRef otype = types[member->type_index];
    const StringRef oname = names[member->member_index];

    if (elem_streq(name, oname)) { /* name equal */
      return type == otype;        /* type equal */
    }
  }
  return false;
}

/**
 * \param sdna: Old SDNA.
 */
static bool elem_exists_without_alias(const SDNA *sdna,
                                      const StringRef type,
                                      const StringRef name,
                                      const SDNA_Struct *old)
{
  return elem_exists_impl(
      /* Expand SDNA. */
      sdna->types,
      sdna->members,
      /* Regular args. */
      type,
      name,
      old);
}

static bool elem_exists_with_alias(const SDNA *sdna,
                                   const StringRef type,
                                   const StringRef name,
                                   const SDNA_Struct *old)
{
  return elem_exists_impl(
      /* Expand SDNA. */
      sdna->alias.types,
      sdna->alias.members,
      /* Regular args. */
      type,
      name,
      old);
}

static int elem_offset_impl(const SDNA *sdna,
                            const Span<StringRef> types,
                            const Span<StringRef> names,
                            const StringRef type,
                            const StringRef name,
                            const SDNA_Struct *old)
{
  /* Without array-part, so names can differ: return old `namenr` and type. */

  /* in old is the old struct */
  int offset = 0;
  for (int a = 0; a < old->members_num; a++) {
    const SDNA_StructMember *member = &old->members[a];
    const StringRef otype = types[member->type_index];
    const StringRef oname = names[member->member_index];
    if (elem_streq(name, oname)) { /* name equal */
      if (type == otype) {         /* type equal */
        return offset;
      }
      break; /* Fail below. */
    }
    offset += DNA_struct_member_size(sdna, member->type_index, member->member_index);
  }
  return -1;
}

/**
 * Return the offset in bytes or -1 on failure to find the struct member with its expected type.
 *
 * \param sdna: Old #SDNA.
 * \param type: Current field type name.
 * \param name: Current field name.
 * \param old: Pointer to struct information in #SDNA.
 * \return The offset or -1 on failure.
 *
 * \note Use #elem_exists_without_alias if additional information provided by this function
 * is not needed.
 *
 * \note We could have a version of this function that
 * returns the #SDNA_StructMember currently it's not needed.
 */
static int elem_offset_without_alias(const SDNA *sdna,
                                     const StringRef type,
                                     const StringRef name,
                                     const SDNA_Struct *old)
{
  return elem_offset_impl(sdna, sdna->types, sdna->members, type, name, old);
}

/**
 * A version of #elem_exists_without_alias that uses aliases.
 */
static int elem_offset_with_alias(const SDNA *sdna,
                                  const StringRef type,
                                  const StringRef name,
                                  const SDNA_Struct *old)
{
  return elem_offset_impl(sdna, sdna->alias.types, sdna->alias.members, type, name, old);
}

/* Each struct member belongs to one of the categories below. */
enum eStructMemberCategory {
  STRUCT_MEMBER_CATEGORY_STRUCT,
  STRUCT_MEMBER_CATEGORY_PRIMITIVE,
  STRUCT_MEMBER_CATEGORY_POINTER,
};

static eStructMemberCategory get_struct_member_category(const SDNA *sdna,
                                                        const SDNA_StructMember *member)
{
  const StringRef member_name = sdna->members[member->member_index];
  if (ispointer(member_name)) {
    return STRUCT_MEMBER_CATEGORY_POINTER;
  }
  const StringRef member_type_name = sdna->types[member->type_index];
  if (DNA_struct_exists_without_alias(sdna, member_type_name)) {
    return STRUCT_MEMBER_CATEGORY_STRUCT;
  }
  return STRUCT_MEMBER_CATEGORY_PRIMITIVE;
}

static int get_member_size_in_bytes(const SDNA *sdna, const SDNA_StructMember *member)
{
  const StringRef name = sdna->members[member->member_index];
  const int array_length = sdna->members_array_num[member->member_index];
  if (ispointer(name)) {
    return sdna->pointer_size * array_length;
  }
  const int type_size = sdna->types_size[member->type_index];
  return type_size * array_length;
}

enum eReconstructStepType {
  RECONSTRUCT_STEP_MEMCPY,
  RECONSTRUCT_STEP_CAST_PRIMITIVE,
  RECONSTRUCT_STEP_CAST_POINTER_TO_32,
  RECONSTRUCT_STEP_CAST_POINTER_TO_64,
  RECONSTRUCT_STEP_SUBSTRUCT,
  RECONSTRUCT_STEP_INIT_ZERO,
};

struct ReconstructStep {
  eReconstructStepType type;
  union {
    struct {
      int old_offset;
      int new_offset;
      int size;
    } memcpy;
    struct {
      int old_offset;
      int new_offset;
      int array_len;
      eSDNA_Type old_type;
      eSDNA_Type new_type;
    } cast_primitive;
    struct {
      int old_offset;
      int new_offset;
      int array_len;
    } cast_pointer;
    struct {
      int old_offset;
      int new_offset;
      int array_len;
      short old_struct_index;
      short new_struct_index;
    } substruct;
  } data;
};

struct DNA_ReconstructInfo {
  const SDNA *oldsdna;
  const SDNA *newsdna;
  const char *compare_flags;

  int *step_counts;
  ReconstructStep **steps;
};

static void reconstruct_structs(const DNA_ReconstructInfo *reconstruct_info,
                                const int blocks,
                                const int old_struct_index,
                                const int new_struct_index,
                                const char *old_blocks,
                                char *new_blocks);

/**
 * Converts the contents of an entire struct from oldsdna to newsdna format.
 *
 * \param reconstruct_info: Preprocessed reconstruct information generated by
 * #DNA_reconstruct_info_create.
 * \param new_struct_index: Index in `newsdna->structs` of the struct that is being reconstructed.
 * \param old_block: Memory buffer containing the old struct.
 * \param new_block: Where to put converted struct contents.
 */
static void reconstruct_struct(const DNA_ReconstructInfo *reconstruct_info,
                               const int new_struct_index,
                               const char *old_block,
                               char *new_block)
{
  const ReconstructStep *steps = reconstruct_info->steps[new_struct_index];
  const int step_count = reconstruct_info->step_counts[new_struct_index];

  /* Execute all preprocessed steps. */
  for (int a = 0; a < step_count; a++) {
    const ReconstructStep *step = &steps[a];
    switch (step->type) {
      case RECONSTRUCT_STEP_MEMCPY:
        memcpy(new_block + step->data.memcpy.new_offset,
               old_block + step->data.memcpy.old_offset,
               step->data.memcpy.size);
        break;
      case RECONSTRUCT_STEP_CAST_PRIMITIVE:
        cast_primitive_type(step->data.cast_primitive.old_type,
                            step->data.cast_primitive.new_type,
                            step->data.cast_primitive.array_len,
                            old_block + step->data.cast_primitive.old_offset,
                            new_block + step->data.cast_primitive.new_offset);
        break;
      case RECONSTRUCT_STEP_CAST_POINTER_TO_32:
        cast_pointer_64_to_32(
            step->data.cast_pointer.array_len,
            reinterpret_cast<const uint64_t *>(old_block + step->data.cast_pointer.old_offset),
            reinterpret_cast<uint32_t *>(new_block + step->data.cast_pointer.new_offset));
        break;
      case RECONSTRUCT_STEP_CAST_POINTER_TO_64:
        cast_pointer_32_to_64(
            step->data.cast_pointer.array_len,
            reinterpret_cast<const uint32_t *>(old_block + step->data.cast_pointer.old_offset),
            reinterpret_cast<uint64_t *>(new_block + step->data.cast_pointer.new_offset));
        break;
      case RECONSTRUCT_STEP_SUBSTRUCT:
        reconstruct_structs(reconstruct_info,
                            step->data.substruct.array_len,
                            step->data.substruct.old_struct_index,
                            step->data.substruct.new_struct_index,
                            old_block + step->data.substruct.old_offset,
                            new_block + step->data.substruct.new_offset);
        break;
      case RECONSTRUCT_STEP_INIT_ZERO:
        /* Do nothing, because the memory block are zeroed (from #MEM_new_zeroed).
         *
         * Note that the struct could be initialized with the default struct,
         * however this complicates versioning, especially with flags, see: D4500. */
        break;
    }
  }
}

/** Reconstructs an array of structs. */
static void reconstruct_structs(const DNA_ReconstructInfo *reconstruct_info,
                                const int blocks,
                                const int old_struct_index,
                                const int new_struct_index,
                                const char *old_blocks,
                                char *new_blocks)
{
  const SDNA_Struct *old_struct = reconstruct_info->oldsdna->structs[old_struct_index];
  const SDNA_Struct *new_struct = reconstruct_info->newsdna->structs[new_struct_index];

  const int old_block_size = reconstruct_info->oldsdna->types_size[old_struct->type_index];
  const int new_block_size = reconstruct_info->newsdna->types_size[new_struct->type_index];

  for (int a = 0; a < blocks; a++) {
    const char *old_block = old_blocks + a * old_block_size;
    char *new_block = new_blocks + a * new_block_size;
    reconstruct_struct(reconstruct_info, new_struct_index, old_block, new_block);
  }
}

void *DNA_struct_reconstruct(const DNA_ReconstructInfo *reconstruct_info,
                             int old_struct_index,
                             int blocks,
                             const void *old_blocks,
                             const char *alloc_name,
                             int64_t *r_alloc_size)
{
  const SDNA *oldsdna = reconstruct_info->oldsdna;
  const SDNA *newsdna = reconstruct_info->newsdna;

  const SDNA_Struct *old_struct = oldsdna->structs[old_struct_index];
  const StringRef type_name = oldsdna->types[old_struct->type_index];
  const int new_struct_index = DNA_struct_find_index_without_alias(newsdna, type_name);

  if (new_struct_index == -1) {
    return nullptr;
  }

  const SDNA_Struct *new_struct = newsdna->structs[new_struct_index];
  const int new_block_size = newsdna->types_size[new_struct->type_index];

  const int alignment = DNA_struct_alignment(newsdna, new_struct_index);
  char *new_blocks = static_cast<char *>(
      MEM_new_array_zeroed_aligned(new_block_size, blocks, alignment, alloc_name));
  reconstruct_structs(reconstruct_info,
                      blocks,
                      old_struct_index,
                      new_struct_index,
                      static_cast<const char *>(old_blocks),
                      new_blocks);
  if (r_alloc_size) {
    *r_alloc_size = int64_t(new_block_size) * blocks;
  }
  return new_blocks;
}

/** Finds a member in the given struct with the given name. */
static const SDNA_StructMember *find_member_with_matching_name(const SDNA *sdna,
                                                               const SDNA_Struct *struct_info,
                                                               const StringRef name,
                                                               int *r_offset)
{
  int offset = 0;
  for (int a = 0; a < struct_info->members_num; a++) {
    const SDNA_StructMember *member = &struct_info->members[a];
    const StringRef member_name = sdna->members[member->member_index];
    if (elem_streq(name, member_name)) {
      *r_offset = offset;
      return member;
    }
    offset += get_member_size_in_bytes(sdna, member);
  }
  return nullptr;
}

/** Initializes a single reconstruct step for a member in the new struct. */
static void init_reconstruct_step_for_member(const SDNA *oldsdna,
                                             const SDNA *newsdna,
                                             const char *compare_flags,
                                             const SDNA_Struct *old_struct,
                                             const SDNA_StructMember *new_member,
                                             const int new_member_offset,
                                             ReconstructStep *r_step)
{

  /* Find the matching old member. */
  int old_member_offset;
  const StringRef new_name = newsdna->members[new_member->member_index];
  const SDNA_StructMember *old_member = find_member_with_matching_name(
      oldsdna, old_struct, new_name, &old_member_offset);

  if (old_member == nullptr) {
    /* No matching member has been found in the old struct. */
    r_step->type = RECONSTRUCT_STEP_INIT_ZERO;
    return;
  }

  /* Determine the member category of the old an new members. */
  const eStructMemberCategory new_category = get_struct_member_category(newsdna, new_member);
  const eStructMemberCategory old_category = get_struct_member_category(oldsdna, old_member);

  if (new_category != old_category) {
    /* Can only reconstruct the new member based on the old member, when the belong to the same
     * category. */
    r_step->type = RECONSTRUCT_STEP_INIT_ZERO;
    return;
  }

  const int new_array_length = newsdna->members_array_num[new_member->member_index];
  const int old_array_length = oldsdna->members_array_num[old_member->member_index];
  const int shared_array_length = std::min(new_array_length, old_array_length);

  const StringRef new_type_name = newsdna->types[new_member->type_index];
  const StringRef old_type_name = oldsdna->types[old_member->type_index];

  switch (new_category) {
    case STRUCT_MEMBER_CATEGORY_STRUCT: {
      if (new_type_name == old_type_name) {
        const int old_struct_index = DNA_struct_find_index_without_alias(oldsdna, old_type_name);
        BLI_assert(old_struct_index != -1);
        enum eSDNA_StructCompare compare_flag = eSDNA_StructCompare(
            compare_flags[old_struct_index]);
        BLI_assert(compare_flag != SDNA_CMP_REMOVED);
        if (compare_flag == SDNA_CMP_EQUAL) {
          /* The old and new members are identical, just do a #memcpy. */
          r_step->type = RECONSTRUCT_STEP_MEMCPY;
          r_step->data.memcpy.new_offset = new_member_offset;
          r_step->data.memcpy.old_offset = old_member_offset;
          r_step->data.memcpy.size = newsdna->types_size[new_member->type_index] *
                                     shared_array_length;
        }
        else {
          const int new_struct_index = DNA_struct_find_index_without_alias(newsdna, new_type_name);
          BLI_assert(new_struct_index != -1);

          /* The old and new members are different, use recursion to reconstruct the
           * nested struct. */
          BLI_assert(compare_flag == SDNA_CMP_NOT_EQUAL);
          r_step->type = RECONSTRUCT_STEP_SUBSTRUCT;
          r_step->data.substruct.new_offset = new_member_offset;
          r_step->data.substruct.old_offset = old_member_offset;
          r_step->data.substruct.array_len = shared_array_length;
          r_step->data.substruct.new_struct_index = new_struct_index;
          r_step->data.substruct.old_struct_index = old_struct_index;
        }
      }
      else {
        /* Cannot match structs that have different names. */
        r_step->type = RECONSTRUCT_STEP_INIT_ZERO;
      }
      break;
    }
    case STRUCT_MEMBER_CATEGORY_PRIMITIVE: {
      if (new_type_name == old_type_name) {
        /* Primitives with the same name cannot be different, so just do a #memcpy. */
        r_step->type = RECONSTRUCT_STEP_MEMCPY;
        r_step->data.memcpy.new_offset = new_member_offset;
        r_step->data.memcpy.old_offset = old_member_offset;
        r_step->data.memcpy.size = newsdna->types_size[new_member->type_index] *
                                   shared_array_length;
      }
      else {
        /* The old and new primitive types are different, cast from the old to new type. */
        r_step->type = RECONSTRUCT_STEP_CAST_PRIMITIVE;
        r_step->data.cast_primitive.array_len = shared_array_length;
        r_step->data.cast_primitive.new_offset = new_member_offset;
        r_step->data.cast_primitive.old_offset = old_member_offset;
        r_step->data.cast_primitive.new_type = eSDNA_Type(new_member->type_index);
        r_step->data.cast_primitive.old_type = eSDNA_Type(old_member->type_index);
      }
      break;
    }
    case STRUCT_MEMBER_CATEGORY_POINTER: {
      if (newsdna->pointer_size == oldsdna->pointer_size) {
        /* The pointer size is the same, so just do a #memcpy. */
        r_step->type = RECONSTRUCT_STEP_MEMCPY;
        r_step->data.memcpy.new_offset = new_member_offset;
        r_step->data.memcpy.old_offset = old_member_offset;
        r_step->data.memcpy.size = newsdna->pointer_size * shared_array_length;
      }
      else if (newsdna->pointer_size == 8 && oldsdna->pointer_size == 4) {
        /* Need to convert from 32 bit to 64 bit pointers. */
        r_step->type = RECONSTRUCT_STEP_CAST_POINTER_TO_64;
        r_step->data.cast_pointer.new_offset = new_member_offset;
        r_step->data.cast_pointer.old_offset = old_member_offset;
        r_step->data.cast_pointer.array_len = shared_array_length;
      }
      else if (newsdna->pointer_size == 4 && oldsdna->pointer_size == 8) {
        /* Need to convert from 64 bit to 32 bit pointers. */
        r_step->type = RECONSTRUCT_STEP_CAST_POINTER_TO_32;
        r_step->data.cast_pointer.new_offset = new_member_offset;
        r_step->data.cast_pointer.old_offset = old_member_offset;
        r_step->data.cast_pointer.array_len = shared_array_length;
      }
      else {
        BLI_assert_msg(0, "invalid pointer size");
        r_step->type = RECONSTRUCT_STEP_INIT_ZERO;
      }
      break;
    }
  }
}

/** Useful function when debugging the reconstruct steps. */
[[maybe_unused]] static void print_reconstruct_step(const ReconstructStep *step,
                                                    const SDNA *oldsdna,
                                                    const SDNA *newsdna)
{
  switch (step->type) {
    case RECONSTRUCT_STEP_INIT_ZERO: {
      printf("initialize zero");
      break;
    }
    case RECONSTRUCT_STEP_MEMCPY: {
      printf("memcpy, size: %d, old offset: %d, new offset: %d",
             step->data.memcpy.size,
             step->data.memcpy.old_offset,
             step->data.memcpy.new_offset);
      break;
    }
    case RECONSTRUCT_STEP_CAST_PRIMITIVE: {
      printf(
          "cast element, old type: %d ('%s'), new type: %d ('%s'), old offset: %d, new offset: "
          "%d, length: %d",
          int(step->data.cast_primitive.old_type),
          std::string(oldsdna->types[step->data.cast_primitive.old_type]).c_str(),
          int(step->data.cast_primitive.new_type),
          std::string(newsdna->types[step->data.cast_primitive.new_type]).c_str(),
          step->data.cast_primitive.old_offset,
          step->data.cast_primitive.new_offset,
          step->data.cast_primitive.array_len);
      break;
    }
    case RECONSTRUCT_STEP_CAST_POINTER_TO_32: {
      printf("pointer to 32, old offset: %d, new offset: %d, length: %d",
             step->data.cast_pointer.old_offset,
             step->data.cast_pointer.new_offset,
             step->data.cast_pointer.array_len);
      break;
    }
    case RECONSTRUCT_STEP_CAST_POINTER_TO_64: {
      printf("pointer to 64, old offset: %d, new offset: %d, length: %d",
             step->data.cast_pointer.old_offset,
             step->data.cast_pointer.new_offset,
             step->data.cast_pointer.array_len);
      break;
    }
    case RECONSTRUCT_STEP_SUBSTRUCT: {
      printf(
          "substruct, old offset: %d, new offset: %d, new struct: %d ('%s', size per struct: %d), "
          "length: %d",
          step->data.substruct.old_offset,
          step->data.substruct.new_offset,
          step->data.substruct.new_struct_index,
          std::string(
              newsdna->types[newsdna->structs[step->data.substruct.new_struct_index]->type_index])
              .c_str(),
          newsdna->types_size[newsdna->structs[step->data.substruct.new_struct_index]->type_index],
          step->data.substruct.array_len);
      break;
    }
  }
}

/**
 * Generate an array of reconstruct steps for the given #new_struct. There will be one
 * reconstruct step for every member.
 */
static ReconstructStep *create_reconstruct_steps_for_struct(const SDNA *oldsdna,
                                                            const SDNA *newsdna,
                                                            const char *compare_flags,
                                                            const SDNA_Struct *old_struct,
                                                            const SDNA_Struct *new_struct)
{
  ReconstructStep *steps = MEM_new_array_zeroed<ReconstructStep>(new_struct->members_num,
                                                                 __func__);

  int new_member_offset = 0;
  for (int new_member_index = 0; new_member_index < new_struct->members_num; new_member_index++) {
    const SDNA_StructMember *new_member = &new_struct->members[new_member_index];
    init_reconstruct_step_for_member(oldsdna,
                                     newsdna,
                                     compare_flags,
                                     old_struct,
                                     new_member,
                                     new_member_offset,
                                     &steps[new_member_index]);
    new_member_offset += get_member_size_in_bytes(newsdna, new_member);
  }

  return steps;
}

/** Compresses an array of reconstruct steps in-place and returns the new step count. */
static int compress_reconstruct_steps(ReconstructStep *steps, const int old_step_count)
{
  int new_step_count = 0;
  for (int a = 0; a < old_step_count; a++) {
    ReconstructStep *step = &steps[a];
    switch (step->type) {
      case RECONSTRUCT_STEP_INIT_ZERO:
        /* These steps are simply removed. */
        break;
      case RECONSTRUCT_STEP_MEMCPY:
        if (new_step_count > 0) {
          /* Try to merge this memcpy step with the previous one. */
          ReconstructStep *prev_step = &steps[new_step_count - 1];
          if (prev_step->type == RECONSTRUCT_STEP_MEMCPY) {
            /* Check if there are no bytes between the blocks to copy. */
            if (prev_step->data.memcpy.old_offset + prev_step->data.memcpy.size ==
                    step->data.memcpy.old_offset &&
                prev_step->data.memcpy.new_offset + prev_step->data.memcpy.size ==
                    step->data.memcpy.new_offset)
            {
              prev_step->data.memcpy.size += step->data.memcpy.size;
              break;
            }
          }
        }
        steps[new_step_count] = *step;
        new_step_count++;
        break;
      case RECONSTRUCT_STEP_CAST_PRIMITIVE:
      case RECONSTRUCT_STEP_CAST_POINTER_TO_32:
      case RECONSTRUCT_STEP_CAST_POINTER_TO_64:
      case RECONSTRUCT_STEP_SUBSTRUCT:
        /* These steps are not changed at all for now. It should be possible to merge consecutive
         * steps of the same type, but it is not really worth it. */
        steps[new_step_count] = *step;
        new_step_count++;
        break;
    }
  }
  return new_step_count;
}

DNA_ReconstructInfo *DNA_reconstruct_info_create(const SDNA *oldsdna,
                                                 const SDNA *newsdna,
                                                 const char *compare_flags)
{
  DNA_ReconstructInfo *reconstruct_info = MEM_new_zeroed<DNA_ReconstructInfo>(__func__);
  reconstruct_info->oldsdna = oldsdna;
  reconstruct_info->newsdna = newsdna;
  reconstruct_info->compare_flags = compare_flags;
  reconstruct_info->step_counts = MEM_new_array_uninitialized<int>(size_t(newsdna->structs.size()),
                                                                   __func__);
  reconstruct_info->steps = MEM_new_array_uninitialized<ReconstructStep *>(
      size_t(newsdna->structs.size()), __func__);

  /* Generate reconstruct steps for all structs. */
  for (const int new_struct_index : newsdna->structs.index_range()) {
    const SDNA_Struct *new_struct = newsdna->structs[new_struct_index];
    const StringRef new_struct_name = newsdna->types[new_struct->type_index];
    const int old_struct_index = DNA_struct_find_index_without_alias(oldsdna, new_struct_name);
    if (old_struct_index < 0) {
      reconstruct_info->steps[new_struct_index] = nullptr;
      reconstruct_info->step_counts[new_struct_index] = 0;
      continue;
    }
    const SDNA_Struct *old_struct = oldsdna->structs[old_struct_index];
    ReconstructStep *steps = create_reconstruct_steps_for_struct(
        oldsdna, newsdna, compare_flags, old_struct, new_struct);

    /* Comment the line below to skip the compression for debugging purposes. */
    const int steps_len = compress_reconstruct_steps(steps, new_struct->members_num);

    reconstruct_info->steps[new_struct_index] = steps;
    reconstruct_info->step_counts[new_struct_index] = steps_len;

/* This is useful when debugging the reconstruct steps. */
#if 0
    printf("%s: \n", new_struct_name);
    for (int a = 0; a < steps_len; a++) {
      printf("  ");
      print_reconstruct_step(&steps[a], oldsdna, newsdna);
      printf("\n");
    }
#endif
  }

  return reconstruct_info;
}

void DNA_reconstruct_info_free(DNA_ReconstructInfo *reconstruct_info)
{
  for (const int new_struct_index : reconstruct_info->newsdna->structs.index_range()) {
    if (reconstruct_info->steps[new_struct_index] != nullptr) {
      MEM_delete(reconstruct_info->steps[new_struct_index]);
    }
  }
  MEM_delete(reconstruct_info->steps);
  MEM_delete(reconstruct_info->step_counts);
  MEM_delete(reconstruct_info);
}

int DNA_struct_member_offset_by_name_without_alias(const SDNA *sdna,
                                                   const StringRef stype,
                                                   const StringRef vartype,
                                                   const StringRef name)
{
  const int struct_index = DNA_struct_find_index_without_alias(sdna, stype);
  BLI_assert(struct_index != -1);
  const SDNA_Struct *const struct_info = sdna->structs[struct_index];
  return elem_offset_without_alias(sdna, vartype, name, struct_info);
}

int DNA_struct_member_offset_by_name_with_alias(const SDNA *sdna,
                                                const StringRef stype,
                                                const StringRef vartype,
                                                const StringRef name)
{
  const int struct_index = DNA_struct_find_with_alias(sdna, stype);
  BLI_assert(struct_index != -1);
  const SDNA_Struct *const struct_info = sdna->structs[struct_index];
  return elem_offset_with_alias(sdna, vartype, name, struct_info);
}

bool DNA_struct_exists_without_alias(const SDNA *sdna, const StringRef stype)
{
  return DNA_struct_find_index_without_alias(sdna, stype) != -1;
}

bool DNA_struct_member_exists_without_alias(const SDNA *sdna,
                                            const StringRef stype,
                                            const StringRef vartype,
                                            const StringRef name)
{
  const int struct_index = DNA_struct_find_index_without_alias(sdna, stype);

  if (struct_index != -1) {
    const SDNA_Struct *const struct_info = sdna->structs[struct_index];
    const bool found = elem_exists_without_alias(sdna, vartype, name, struct_info);

    if (found) {
      return true;
    }
  }
  return false;
}

bool DNA_struct_member_exists_with_alias(const SDNA *sdna,
                                         const StringRef stype,
                                         const StringRef vartype,
                                         const StringRef name)
{
  const int SDNAnr = DNA_struct_find_with_alias(sdna, stype);

  if (SDNAnr != -1) {
    const SDNA_Struct *const spo = sdna->structs[SDNAnr];
    const bool found = elem_exists_with_alias(sdna, vartype, name, spo);

    if (found) {
      return true;
    }
  }
  return false;
}

int DNA_elem_type_size(const eSDNA_Type elem_nr)
{
  /* should contain all enum types */
  switch (elem_nr) {
    case SDNA_TYPE_CHAR:
    case SDNA_TYPE_UCHAR:
    case SDNA_TYPE_INT8:
      return 1;
    case SDNA_TYPE_SHORT:
    case SDNA_TYPE_USHORT:
      return 2;
    case SDNA_TYPE_INT:
    case SDNA_TYPE_FLOAT:
      return 4;
    case SDNA_TYPE_DOUBLE:
    case SDNA_TYPE_INT64:
    case SDNA_TYPE_UINT64:
      return 8;
    case SDNA_TYPE_VOID:
      return 0;
    case SDNA_TYPE_RAW_DATA:
      BLI_assert_msg(false, "Operations on the size of SDNA_TYPE_RAW_DATA is not supported");
      return 0;
  }

  /* weak */
  return 8;
}

int DNA_struct_alignment(const SDNA *sdna, const int struct_index)
{
  return sdna->types_alignment[struct_index];
}

StringRef DNA_struct_identifier(SDNA *sdna, const int struct_index)
{
  DNA_sdna_alias_data_ensure(sdna);
  const SDNA_Struct *struct_info = sdna->structs[struct_index];
  return sdna->alias.types[struct_info->type_index];
}

/* -------------------------------------------------------------------- */
/** \name Version Patch DNA
 * \{ */

static bool DNA_sdna_patch_struct(SDNA *sdna,
                                  const int struct_index,
                                  const StringRef new_type_name)
{
  BLI_assert(DNA_struct_find_index_without_alias(DNA_sdna_current_get(), new_type_name) != -1);
  const SDNA_Struct *struct_info = sdna->structs[struct_index];
#ifdef WITH_DNA_GHASH
  sdna->types_to_structs_map.remove(sdna->types[struct_info->type_index]);
  sdna->types_to_structs_map.add(new_type_name, struct_index);
#endif
  sdna->types[struct_info->type_index] = new_type_name;
  return true;
}
bool DNA_sdna_patch_struct_by_name(SDNA *sdna,
                                   const StringRef old_type_name,
                                   const StringRef new_type_name)
{
  const int struct_index = DNA_struct_find_index_without_alias(sdna, old_type_name);
  if (struct_index != -1) {
    return DNA_sdna_patch_struct(sdna, struct_index, new_type_name);
  }
  return false;
}

/* Make public if called often with same struct (avoid duplicate lookups). */
static bool DNA_sdna_patch_struct_member(SDNA *sdna,
                                         const int struct_index,
                                         const StringRef old_member_name,
                                         const StringRef new_member_name)
{
  /* These names aren't handled here (it's not used).
   * Ensure they are never used or we get out of sync arrays. */
  BLI_assert(sdna->alias.members.is_empty());
  BLI_assert(!new_member_name.is_empty());
  if (sdna->members_num > SHRT_MAX) {
    return false;
  }
  SDNA_Struct *struct_info = sdna->structs[struct_index];
  for (int struct_member_index = struct_info->members_num - 1; struct_member_index >= 0;
       struct_member_index--)
  {
    SDNA_StructMember *member_info = &struct_info->members[struct_member_index];
    const StringRef old_member_name_full = sdna->members[member_info->member_index];
    /* Start & end offsets in #old_member_full. */
    uint old_member_name_full_offset_start;
    if (DNA_member_id_match(
            old_member_name, old_member_name_full, &old_member_name_full_offset_start))
    {
      const StringRef new_member_name_full = DNA_member_id_rename(
          sdna->mem_arena,
          old_member_name,
          new_member_name,
          old_member_name_full,
          old_member_name_full_offset_start);

      const short old_member_index = member_info->member_index;
      const int old_member_array_num = sdna->members_array_num[old_member_index];
      member_info->member_index = sdna->members_num++;
      sdna->members.append(new_member_name_full);
      sdna->members_array_num.append(old_member_array_num);

      return true;
    }
  }
  return false;
}
bool DNA_sdna_patch_struct_member_by_name(SDNA *sdna,
                                          const StringRef type_name,
                                          const StringRef old_member_name,
                                          const StringRef new_member_name)
{
  const int struct_index = DNA_struct_find_index_without_alias(sdna, type_name);
  if (struct_index != -1) {
    return DNA_sdna_patch_struct_member(sdna, struct_index, old_member_name, new_member_name);
  }
  return false;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Versioning (Forward Compatible)
 *
 * Versioning that allows new names.
 * \{ */

/**
 * Names are shared between structs which causes problems renaming.
 * Make sure every struct member gets its own name so renaming only ever impacts a single struct.
 *
 * The resulting SDNA is never written to disk.
 */
static void sdna_expand_names(SDNA *sdna)
{
  int names_expand_len = 0;
  for (const int struct_index : sdna->structs.index_range()) {
    const SDNA_Struct *struct_old = sdna->structs[struct_index];
    names_expand_len += struct_old->members_num;
  }
  Vector<StringRef> names_expand(names_expand_len);
  Vector<short> names_array_len_expand(names_expand_len);

  int names_expand_index = 0;
  for (const int struct_index : sdna->structs.index_range()) {
    /* We can't edit this memory 'sdna->structs' points to (read-only `datatoc` file). */
    const SDNA_Struct *struct_old = sdna->structs[struct_index];

    const int array_size = sizeof(short) * 2 + sizeof(SDNA_StructMember) * struct_old->members_num;
    SDNA_Struct *struct_new = static_cast<SDNA_Struct *>(
        sdna->mem_arena.allocate(array_size, alignof(SDNA_Struct)));
    memcpy(struct_new, struct_old, array_size);
    sdna->structs[struct_index] = struct_new;

    for (int i = 0; i < struct_old->members_num; i++) {
      const SDNA_StructMember *member_old = &struct_old->members[i];
      SDNA_StructMember *member_new = &struct_new->members[i];

      names_expand[names_expand_index] = sdna->members[member_old->member_index];
      names_array_len_expand[names_expand_index] =
          sdna->members_array_num[member_old->member_index];

      BLI_assert(names_expand_index < SHRT_MAX);
      member_new->member_index = names_expand_index;
      names_expand_index++;
    }
  }
  sdna->members = std::move(names_expand);
  sdna->members_array_num = std::move(names_array_len_expand);

  sdna->members_num = names_expand_len;
}

static StringRef dna_sdna_alias_from_static_elem_full(SDNA *sdna,
                                                      const DnaRenameMaps &rename_maps,
                                                      const StringRef struct_name_static,
                                                      const StringRef elem_static_full)
{
  const StringRef elem_static = DNA_member_id_string_ref(elem_static_full);
  const StringRef *elem_alias = rename_maps.members.lookup_ptr({struct_name_static, elem_static});
  if (elem_alias) {
    return DNA_member_id_rename(sdna->mem_arena,
                                elem_static,
                                *elem_alias,
                                elem_static_full,
                                DNA_member_id_offset_start(elem_static_full));
  }
  return nullptr;
}

void DNA_sdna_alias_data_ensure(SDNA *sdna)
{
  if (!sdna->alias.members.is_empty() && !sdna->alias.types.is_empty()) {
    return;
  }

  /* We may want this to be optional later. */
  const bool use_legacy_hack = true;

  const DnaRenameMaps rename_maps = DNA_rename_maps_static_to_alias();

  if (sdna->alias.types.is_empty()) {
    sdna->alias.types = Array<StringRef>(sdna->types_num);
    for (int type_index = 0; type_index < sdna->types_num; type_index++) {
      StringRef type_name_static = sdna->types[type_index];

      if (use_legacy_hack) {
        type_name_static = DNA_struct_rename_legacy_hack_alias_from_static(type_name_static);
      }

      sdna->alias.types[type_index] = rename_maps.types.lookup_default_as(type_name_static,
                                                                          type_name_static);
    }
  }

  if (sdna->alias.members.is_empty()) {
    sdna_expand_names(sdna);
    sdna->alias.members.resize(sdna->members_num);
    for (const int struct_index : sdna->structs.index_range()) {
      const SDNA_Struct *struct_info = sdna->structs[struct_index];
      StringRef struct_name_static = sdna->types[struct_info->type_index];

      if (use_legacy_hack) {
        struct_name_static = DNA_struct_rename_legacy_hack_alias_from_static(struct_name_static);
      }

      for (int a = 0; a < struct_info->members_num; a++) {
        const SDNA_StructMember *member = &struct_info->members[a];
        const StringRef member_alias_full = dna_sdna_alias_from_static_elem_full(
            sdna, rename_maps, struct_name_static, sdna->members[member->member_index]);
        if (member_alias_full != nullptr) {
          sdna->alias.members[member->member_index] = member_alias_full;
        }
        else {
          sdna->alias.members[member->member_index] = sdna->members[member->member_index];
        }
      }
    }
  }
}

void DNA_sdna_alias_data_ensure_structs_map(SDNA *sdna)
{
  if (!sdna->alias.types_to_structs_map.is_empty()) {
    return;
  }

  DNA_sdna_alias_data_ensure(sdna);
#ifdef WITH_DNA_GHASH
  /* create a ghash lookup to speed up */
  sdna->alias.types_to_structs_map.clear();
  sdna->alias.types_to_structs_map.reserve(sdna->structs.size());
  for (const int struct_index : sdna->structs.index_range()) {
    const SDNA_Struct *struct_info = sdna->structs[struct_index];
    sdna->alias.types_to_structs_map.add(sdna->alias.types[struct_info->type_index], struct_index);
  }
#else
  UNUSED_VARS(sdna);
#endif
}

namespace dna::pointers {

PointersInDNA::PointersInDNA(const SDNA &sdna) : sdna_(sdna)
{
  structs_.resize(sdna.structs.size());
  for (const int struct_i : sdna.structs.index_range()) {
    const SDNA_Struct &sdna_struct = *sdna.structs[struct_i];
    StructInfo &struct_info = structs_[struct_i];

    struct_info.size_in_bytes = 0;
    for (const int member_i : IndexRange(sdna_struct.members_num)) {
      struct_info.size_in_bytes += get_member_size_in_bytes(&sdna_,
                                                            &sdna_struct.members[member_i]);
    }

    this->gather_pointer_members_recursive(sdna_struct, 0, structs_[struct_i]);
  }
}

void PointersInDNA::gather_pointer_members_recursive(const SDNA_Struct &sdna_struct,
                                                     int initial_offset,
                                                     StructInfo &r_struct_info) const
{
  int offset = initial_offset;
  for (const int member_i : IndexRange(sdna_struct.members_num)) {
    const SDNA_StructMember &member = sdna_struct.members[member_i];
    const StringRef member_type_name = sdna_.types[member.type_index];
    const eStructMemberCategory member_category = get_struct_member_category(&sdna_, &member);
    const int array_elem_num = sdna_.members_array_num[member.member_index];

    if (member_category == STRUCT_MEMBER_CATEGORY_POINTER) {
      for (int elem_i = 0; elem_i < array_elem_num; elem_i++) {
        const StringRef member_name = sdna_.members[member.member_index];
        r_struct_info.pointers.append(
            {offset + elem_i * sdna_.pointer_size, member_type_name, member_name});
      }
    }
    else if (member_category == STRUCT_MEMBER_CATEGORY_STRUCT) {
      const int substruct_i = DNA_struct_find_index_without_alias(&sdna_, member_type_name);
      const SDNA_Struct &sub_sdna_struct = *sdna_.structs[substruct_i];
      int substruct_size = sdna_.types_size[member.type_index];
      for (int elem_i = 0; elem_i < array_elem_num; elem_i++) {
        this->gather_pointer_members_recursive(
            sub_sdna_struct, offset + elem_i * substruct_size, r_struct_info);
      }
    }
    offset += get_member_size_in_bytes(&sdna_, &member);
  }
}

bool StructInfo::has_pointer_at_offset(const int64_t offset) const
{
  for (const PointerInfo &info : this->pointers) {
    if (info.offset == offset) {
      return true;
    }
  }
  return false;
}

}  // namespace dna::pointers

/** \} */

/* -------------------------------------------------------------------- */
/** \name Print DNA structs
 *
 * \{ */

namespace dna {

static void print_struct_array_recursive(const SDNA &sdna,
                                         const SDNA_Struct &sdna_struct,
                                         const void *initial_data,
                                         const int64_t element_num,
                                         const int indent,
                                         fmt::appender &dst);
static void print_single_struct_recursive(const SDNA &sdna,
                                          const SDNA_Struct &sdna_struct,
                                          const void *initial_data,
                                          const int indent,
                                          fmt::appender &dst);

/**
 * Uses a heuristic to detect if a char array should be printed as string.
 */
static bool char_array_startswith_simple_name(const char *data, const int array_len)
{
  const int string_length = strnlen(data, array_len);
  if (string_length == array_len) {
    return false;
  }
  for (const int i : IndexRange(string_length)) {
    const uchar c = data[i];
    /* This is only a very simple check and does not cover more complex cases with multi-byte UTF8
     * characters. It's only a heuristic anyway, making a wrong decision here just means that the
     * data will be printed differently. */
    if (!std::isprint(c)) {
      return false;
    }
  }
  return true;
}

static void print_struct_array_recursive(const SDNA &sdna,
                                         const SDNA_Struct &sdna_struct,
                                         const void *data,
                                         const int64_t element_num,
                                         const int indent,
                                         fmt::appender &dst)
{
  if (element_num == 1) {
    print_single_struct_recursive(sdna, sdna_struct, data, indent, dst);
    return;
  }

  const StringRef struct_name = sdna.types[sdna_struct.type_index];
  const int64_t struct_size = sdna.types_size[sdna_struct.type_index];
  for (const int64_t i : IndexRange(element_num)) {
    const void *element_data = POINTER_OFFSET(data, i * struct_size);
    fmt::format_to(dst, "{:{}}{}: <{}>\n", "", indent, i, struct_name);
    print_single_struct_recursive(sdna, sdna_struct, element_data, indent + 2, dst);
  }
}

static void print_single_struct_recursive(const SDNA &sdna,
                                          const SDNA_Struct &sdna_struct,
                                          const void *initial_data,
                                          const int indent,
                                          fmt::appender &dst)
{
  const void *data = initial_data;

  for (const int member_i : IndexRange(sdna_struct.members_num)) {
    const SDNA_StructMember &member = sdna_struct.members[member_i];
    const StringRef member_type_name = sdna.types[member.type_index];
    const StringRef member_name = sdna.members[member.member_index];
    const eStructMemberCategory member_category = get_struct_member_category(&sdna, &member);
    const int member_array_len = sdna.members_array_num[member.member_index];

    fmt::format_to(dst, "{:{}}{} {}:", "", indent, member_type_name, member_name);

    if (member_category == STRUCT_MEMBER_CATEGORY_PRIMITIVE &&
        member.type_index == SDNA_TYPE_CHAR && member_array_len > 1)
    {
      const char *str_data = static_cast<const char *>(data);
      fmt::format_to(dst, " ");
      if (char_array_startswith_simple_name(str_data, member_array_len)) {
        fmt::format_to(dst, "'{}'", str_data);
      }
      else {
        for (const int i : IndexRange(member_array_len)) {
          fmt::format_to(dst, "{} ", int(str_data[i]));
        }
      }
      fmt::format_to(dst, "\n");
    }
    else {
      switch (member_category) {
        case STRUCT_MEMBER_CATEGORY_STRUCT: {
          fmt::format_to(dst, "\n");
          const int substruct_i = DNA_struct_find_index_without_alias(&sdna, member_type_name);
          const SDNA_Struct &sub_sdna_struct = *sdna.structs[substruct_i];
          print_struct_array_recursive(
              sdna, sub_sdna_struct, data, member_array_len, indent + 2, dst);
          break;
        }
        case STRUCT_MEMBER_CATEGORY_PRIMITIVE: {
          fmt::format_to(dst, " ");
          const int type_size = sdna.types_size[member.type_index];
          const eSDNA_Type type = eSDNA_Type(member.type_index);
          for ([[maybe_unused]] const int elem_i : IndexRange(member_array_len)) {
            const void *current_data = POINTER_OFFSET(data, elem_i * type_size);
            switch (type) {
              case SDNA_TYPE_CHAR: {
                const char value = *reinterpret_cast<const char *>(current_data);
                fmt::format_to(dst, "{}", int(value));
                break;
              }
              case SDNA_TYPE_UCHAR: {
                const uchar value = *reinterpret_cast<const uchar *>(current_data);
                fmt::format_to(dst, "{}", int(value));
                break;
              }
              case SDNA_TYPE_INT8: {
                fmt::format_to(dst, "{}", *reinterpret_cast<const int8_t *>(current_data));
                break;
              }
              case SDNA_TYPE_SHORT: {
                fmt::format_to(dst, "{}", *reinterpret_cast<const short *>(current_data));
                break;
              }
              case SDNA_TYPE_USHORT: {
                fmt::format_to(dst, "{}", *reinterpret_cast<const ushort *>(current_data));
                break;
              }
              case SDNA_TYPE_INT: {
                fmt::format_to(dst, "{}", *reinterpret_cast<const int *>(current_data));
                break;
              }
              case SDNA_TYPE_FLOAT: {
                fmt::format_to(dst, "{}", *reinterpret_cast<const float *>(current_data));
                break;
              }
              case SDNA_TYPE_DOUBLE: {
                fmt::format_to(dst, "{}", *reinterpret_cast<const double *>(current_data));
                break;
              }
              case SDNA_TYPE_INT64: {
                fmt::format_to(dst, "{}", *reinterpret_cast<const int64_t *>(current_data));
                break;
              }
              case SDNA_TYPE_UINT64: {
                fmt::format_to(dst, "{}", *reinterpret_cast<const uint64_t *>(current_data));
                break;
              }
              case SDNA_TYPE_VOID:
              case SDNA_TYPE_RAW_DATA: {
                BLI_assert_unreachable();
                break;
              }
            }
            fmt::format_to(dst, " ");
          }
          fmt::format_to(dst, "\n");
          break;
        }
        case STRUCT_MEMBER_CATEGORY_POINTER: {
          for ([[maybe_unused]] const int elem_i : IndexRange(member_array_len)) {
            const void *current_data = POINTER_OFFSET(data, sdna.pointer_size * elem_i);
            fmt::format_to(dst, " {}", *reinterpret_cast<const void *const *>(current_data));
          }
          fmt::format_to(dst, "\n");
          break;
        }
      }
    }
    const int member_size = get_member_size_in_bytes(&sdna, &member);
    data = POINTER_OFFSET(data, member_size);
  }
}

void print_structs_at_address(const SDNA &sdna,
                              const int struct_id,
                              const void *initial_data,
                              const void *address,
                              const int64_t element_num,
                              std::ostream &stream)
{
  const SDNA_Struct &sdna_struct = *sdna.structs[struct_id];

  fmt::memory_buffer buf;
  fmt::appender dst{buf};

  const StringRef struct_name = sdna.types[sdna_struct.type_index];
  fmt::format_to(dst, "<{}> {}x at {}\n", struct_name, element_num, address);

  print_struct_array_recursive(sdna, sdna_struct, initial_data, element_num, 2, dst);
  stream << fmt::to_string(buf);
}

void print_struct_by_id(const int struct_id, const void *data)
{
  const SDNA &sdna = *DNA_sdna_current_get();
  print_structs_at_address(sdna, struct_id, data, data, 1, std::cout);
}

}  // namespace dna

/** \} */

}  // namespace blender
