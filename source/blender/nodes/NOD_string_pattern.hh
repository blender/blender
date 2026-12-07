/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup nodes
 */

#pragma once

#include <variant>

#include "BLI_string_ref.hh"

#include "RNA_types.hh"

namespace blender::nodes {

enum class StringPatternMode {
  /** Only exact matches are allowed. */
  Exact = 0,
  /** A single wildcard (*) is allowed. */
  Wildcard = 1,
};

/**
 * A predicate for strings. A pattern can be created and then other strings can be tested against
 * it.
 */
class StringPattern {
 private:
  struct Exact {
    StringRef pattern;

    bool match(const StringRef query) const
    {
      return pattern == query;
    }
  };

  struct Wildcard {
    StringRef prefix;
    StringRef suffix;

    bool match(const StringRef query) const
    {
      return query.startswith(prefix) && query.endswith(suffix);
    }
  };

  using PatternVariant = std::variant<Exact, Wildcard>;
  StringRef full_pattern_;
  PatternVariant variant_;

  StringPattern(StringRef full_pattern, PatternVariant variant)
      : full_pattern_(full_pattern), variant_(std::move(variant))
  {
  }

 public:
  /**
   * Create a new pattern. If the pattern is invalid, nullopt is returned and the error message is
   * set.
   */
  static std::optional<StringPattern> from_str(StringPatternMode mode,
                                               StringRef pattern,
                                               std::string &r_error);

  /** Returns true if the string matches the pattern. */
  bool match(StringRef query) const;

  /** Sometimes things can be implemented more efficiently when there is an exact pattern. */
  std::optional<StringRef> exact_pattern() const
  {
    if (const Exact *exact = std::get_if<Exact>(&variant_)) {
      return exact->pattern;
    }
    return std::nullopt;
  }

  StringRef full_pattern() const
  {
    return full_pattern_;
  }
};

extern const Span<EnumPropertyItem> string_pattern_mode_items;

}  // namespace blender::nodes
