/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#pragma once

#include <string>

namespace blender::bke {

/**
 * A string which may contain any bytes, for values which may not be valid UTF8
 * (file-system paths for example).
 *
 * TOML strings must be valid UTF8, so when needed these are stored as an array of
 * strings & numbers, where each number is a byte which isn't part of a valid UTF8 sequence,
 * e.g. `["/tmp/Caf", 233]`.
 */
struct TomlByteString : public std::string {
  using std::string::string;
  TomlByteString() = default;
  TomlByteString(std::string str) : std::string(std::move(str)) {}
};

}  // namespace blender::bke

/**
 * Use in files that convert #TomlByteString, since including this header
 * before `toml.hpp` compiles without the conversion.
 */
#define BKE_TOML_BYTE_STRING_ASSERT_CONVERSION() \
  static_assert(toml::detail::has_specialized_into<blender::bke::TomlByteString>::value && \
                    toml::detail::has_specialized_from<blender::bke::TomlByteString>::value, \
                "Include \"toml.hpp\" before \"BKE_toml_byte_string.hh\"")

/* Without the conversion, TOML treats this type as an array of bytes.
 * TOML is private to `bf_blenkernel` so it can't be included here,
 * instead include the conversion when `toml.hpp` has already been included. */
#ifdef TOML11_VERSION_MAJOR

#  include <string_view>

#  include "BLI_sys_types.hh"

/* -------------------------------------------------------------------- */
/** \name TOML Conversion
 *
 * \note invalid paths could simply be skipped, however Blender supports non UTF8 paths
 * elsewhere and silently losing a path is worse than an unusual on-disk form.
 * This is opt-in rather than applied to all strings,
 * so the awkward convention is only needed for paths.
 *
 * \note converted with #toml::into & #toml::from rather than member functions,
 * so this header doesn't need to include TOML.
 * \{ */

template<> struct toml::into<blender::bke::TomlByteString> {
  template<typename TC>
  static toml::basic_value<TC> into_toml(const blender::bke::TomlByteString &str)
  {
    typename toml::basic_value<TC>::array_type items;
    const std::string_view str_view = str;
    size_t span_beg = 0;
    for (size_t i = 0; i < str.size();) {
      if (const int len = utf8_sequence_len(str_view.substr(i))) {
        i += len;
        continue;
      }
      if (i != span_beg) {
        items.emplace_back(str.substr(span_beg, i - span_beg));
      }
      items.emplace_back(int64_t(uchar(str[i])));
      span_beg = ++i;
    }

    /* Valid UTF8, the common case. */
    if (items.empty()) {
      /* Slice to `std::string`, passing `str` would recurse via #toml::into. */
      return toml::basic_value<TC>(std::string(str));
    }

    if (span_beg != str.size()) {
      items.emplace_back(str.substr(span_beg));
    }
    toml::basic_value<TC> value(std::move(items));
    /* Long paths would otherwise be split across lines. */
    value.as_array_fmt().fmt = toml::array_format::oneline;
    return value;
  }

 private:
  /**
   * Return the length of the UTF8 sequence starting at `str`, or zero when invalid.
   *
   * NOTE: #BLI_str_utf8_invalid_byte isn't used as it accepts some sequences which TOML
   * rejects (surrogates for example). Follow RFC 3629 as TOML does, otherwise the file
   * written won't load.
   */
  static int utf8_sequence_len(std::string_view str)
  {
    /* Lead & second byte ranges from RFC 3629, remaining bytes are `0x80-0xbf`. */
    struct Range {
      uchar lead_min, lead_max, next_min, next_max, len;
    };
    static constexpr Range ranges[] = {
        {0xc2, 0xdf, 0x80, 0xbf, 2},
        {0xe0, 0xe0, 0xa0, 0xbf, 3}, /* Overlong. */
        {0xe1, 0xec, 0x80, 0xbf, 3},
        {0xed, 0xed, 0x80, 0x9f, 3}, /* Surrogates. */
        {0xee, 0xef, 0x80, 0xbf, 3},
        {0xf0, 0xf0, 0x90, 0xbf, 4}, /* Overlong. */
        {0xf1, 0xf3, 0x80, 0xbf, 4},
        {0xf4, 0xf4, 0x80, 0x8f, 4}, /* Above `U+10FFFF`. */
    };

    const uchar c = str[0];
    if (c < 0x80) {
      return 1;
    }
    for (const Range &r : ranges) {
      if (c < r.lead_min || c > r.lead_max) {
        continue;
      }
      if (str.size() < r.len) {
        return 0;
      }
      if (uchar(str[1]) < r.next_min || uchar(str[1]) > r.next_max) {
        return 0;
      }
      for (int i = 2; i < r.len; i++) {
        if ((uchar(str[i]) & 0xc0) != 0x80) {
          return 0;
        }
      }
      return r.len;
    }
    return 0;
  }
};

template<> struct toml::from<blender::bke::TomlByteString> {
  /** Throw on failure, so #toml::get_or returns the default & #toml::find reports an error. */
  template<typename TC>
  static blender::bke::TomlByteString from_toml(const toml::basic_value<TC> &value)
  {
    if (value.is_string()) {
      return value.as_string();
    }
    std::string str;
    /* Throws when not an array. */
    for (const toml::basic_value<TC> &item : value.as_array()) {
      if (item.is_string()) {
        str += item.as_string();
        continue;
      }
      /* Zero is never written (NUL is valid UTF8) & would truncate a C-string. */
      if (!item.is_integer() || item.as_integer() < 1 || item.as_integer() > 255) {
        throw toml::type_error(
            toml::format_error("Invalid byte", item, "expected a string or an integer (1-255)"),
            item.location());
      }
      str += char(item.as_integer());
    }
    return str;
  }
};

/** \} */

#endif
