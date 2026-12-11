/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>
#include <cstring>

#include <fmt/format.h>

#include "BLI_alloca.hh"
#include "BLI_dynstr.hh"
#include "BLI_hash.hh"
#include "BLI_string.hh"
#include "BLI_string_ref.hh"
#include "BLI_utildefines.hh"

#include "BKE_idprop.hh"
#include "BKE_idtype.hh"
#include "BKE_lib_id.hh"

#include "DNA_ID.h" /* For ID properties. */

#include "MEM_guardedalloc.h"

#include "RNA_access.hh"
#include "RNA_define.hh"
#include "RNA_path.hh"
#include "RNA_prototypes.hh"

#include "rna_access_internal.hh"
#include "rna_internal.hh"

#include <ranges>

namespace blender {

int64_t RNAPath::hash() const
{
  if (key.has_value()) {
    return get_default_hash(path, key.value());
  }
  return get_default_hash(path, index.value_or(0));
};

bool operator==(const RNAPath &left, const RNAPath &right)
{
  if (left.path != right.path) {
    return false;
  }

  if (left.key.has_value() || right.key.has_value()) {
    return left.key == right.key;
  }

  return left.index == right.index;
}

/**
 * Extract the first token from `path`.
 *
 * \param path: Extract the token from path, step the pointer to the beginning of the next token
 * \return The nil terminated token.
 */
static char *rna_path_token(const char **path, MutableCStr fixedbuf)
{
  int len = 0;

  /* Get data until `.` or `[`. */
  const char *p = *path;
  while (*p && !ELEM(*p, '.', '[')) {
    len++;
    p++;
  }

  /* Empty, return. */
  if (len == 0) [[unlikely]] {
    return nullptr;
  }

  /* Try to use fixed buffer if possible. */
  char *buf = (len + 1 < fixedbuf.size()) ?
                  fixedbuf.data() :
                  MEM_new_array_uninitialized<char>(size_t(len) + 1, __func__);
  memcpy(buf, *path, sizeof(char) * len);
  buf[len] = '\0';

  if (*p == '.') {
    p++;
  }
  *path = p;

  return buf;
}

/**
 * Extract the first token in brackets from `path` (with quoted text support).
 *
 * - `[0]` -> `0`
 * - `["Some\"Quote"]` -> `Some"Quote`
 *
 * \param path: Extract the token from path, step the pointer to the beginning of the next token
 * (past quoted text and brackets).
 * \return The nil terminated token.
 */
static char *rna_path_token_in_brackets(const char **path, MutableCStr fixedbuf, bool *r_quoted)
{
  int len = 0;
  bool quoted = false;

  BLI_assert(r_quoted != nullptr);

  /* Get data between `[]`, check escaping quotes and back-slashes with #BLI_str_unescape. */
  if (**path != '[') [[unlikely]] {
    return nullptr;
  }

  (*path)++;
  const char *p = *path;

  /* 2 kinds of look-ups now, quoted or unquoted. */
  if (*p == '"') {
    /* Find the matching quote. */
    (*path)++;
    p = *path;
    const char *p_end = BLI_str_escape_find_quote(p);
    if (p_end == nullptr) {
      /* No Matching quote. */
      return nullptr;
    }
    /* Exclude the last quote from the length. */
    len += (p_end - p);

    /* Skip the last quoted char to get the `]`. */
    p_end += 1;
    p = p_end;
    quoted = true;
  }
  else {
    /* Find the matching bracket. */
    while (*p && (*p != ']')) {
      len++;
      p++;
    }
  }

  if (*p != ']') [[unlikely]] {
    return nullptr;
  }

  /* Support empty strings in quotes, as this is a valid key for an ID-property. */
  if (!quoted) {
    /* Empty, return. */
    if (len == 0) [[unlikely]] {
      return nullptr;
    }
  }

  /* Try to use fixed buffer if possible. */
  char *buf = (len + 1 < fixedbuf.size()) ?
                  fixedbuf.data() :
                  MEM_new_array_uninitialized<char>(size_t(len) + 1, __func__);

  /* Copy string, taking into account escaped `]`. */
  if (quoted) {
    BLI_str_unescape(buf, *path, len);
    /* +1 to step over the last quote. */
    BLI_assert((*path)[len] == '"');
    p = (*path) + len + 1;
  }
  else {
    memcpy(buf, *path, sizeof(char) * len);
    buf[len] = '\0';
  }
  /* Set path to start of next token. */
  if (*p == ']') {
    p++;
  }
  if (*p == '.') {
    p++;
  }
  *path = p;

  *r_quoted = quoted;

  return buf;
}

template<int64_t N>
std::optional<ParsedRNAPath<N>> ParsedRNAPath<N>::from_string(const StringRefNull path)
{
  if (path.is_empty()) {
    return std::nullopt;
  }
  /* Work directly in optional to avoid having to move it later when it is returned. */
  std::optional<ParsedRNAPath<N>> parsed;
  parsed.emplace();
  const char *current = path.c_str();
  while (*current) {
    const char c = *current;
    if (c == '[') {
      char buffer[256];
      bool quoted;
      char *token = rna_path_token_in_brackets(&current, buffer, &quoted);
      if (!token) {
        return std::nullopt;
      }
      if (quoted) {
        parsed->items.append(rna_path::LookupKey(UString(token)));
      }
      else {
        const int64_t index = atoi(token);
        if (index == 0 && (token[0] != '0' || token[1] != '\0')) {
          if (buffer != token) {
            MEM_delete(token);
          }
          return std::nullopt;
        }
        parsed->items.append(rna_path::LookupIndex(index));
      }
      if (buffer != token) {
        MEM_delete(token);
      }
    }
    else {
      char buffer[256];
      char *token = rna_path_token(&current, buffer);
      if (!token) {
        return std::nullopt;
      }
      parsed->items.append(rna_path::Member(UString(token)));
      if (buffer != token) {
        MEM_delete(token);
      }
    }
  }
  return parsed;
}

template<int64_t N> bool ParsedRNAPath<N>::is_subpath(const ParsedRNAPathRef root_path) const
{
  if (root_path.size() > this->items.size()) {
    return false;
  }
  for (int i = 0; i < root_path.size(); i++) {
    if (root_path[i] != this->items[i]) {
      return false;
    }
  }
  return true;
}

namespace rna_path {

std::string to_string(const Item &item)
{
  if (const Member *member = std::get_if<Member>(&item)) {
    return member->identifier.string();
  }
  else if (const LookupIndex *lookup_index = std::get_if<LookupIndex>(&item)) {
    return "[" + std::to_string(lookup_index->index) + "]";
  }
  else if (const LookupKey *lookup_key = std::get_if<LookupKey>(&item)) {
    std::string result = "[\"";
    for (const char c : lookup_key->key.ref()) {
      if (c == '\\') {
        result.append("\\\\");
      }
      else if (c == '"') {
        result.append("\\\"");
      }
      else {
        result.append(1, c);
      }
    }
    result.append("\"]");
    return result;
  }
  else {
    BLI_assert_unreachable();
  }
  return "";
}

std::string to_string(const Span<Item> items)
{
  std::string result;
  for (const auto &item : items) {
    if (std::holds_alternative<Member>(item)) {
      if (!result.empty()) {
        result.append(".");
      }
      result.append(to_string(item));
    }
    else if (std::holds_alternative<LookupIndex>(item)) {
      result.append(to_string(item));
    }
    else if (std::holds_alternative<LookupKey>(item)) {
      result.append(to_string(item));
    }
    else {
      BLI_assert_unreachable();
    }
  }
  return result;
}

};  // namespace rna_path

template<int64_t N> std::string ParsedRNAPath<N>::to_string() const
{
  return rna_path::to_string(this->items);
}

template<int64_t N, int64_t M>
bool operator<(const ParsedRNAPath<N> &left, const ParsedRNAPath<M> &right)
{

  /* Compare lexicographically. */
  const int right_size = right.items.size();
  for (const int index : left.items.index_range()) {
    if (index >= right_size) {
      /* Left is longer than right, sort the shortest path first. */
      return false;
    }
    const rna_path::Item &left_item = left.items[index];
    const rna_path::Item &right_item = right.items[index];
    if (left_item == right_item) {
      continue;
    }

    /* Compare the variant types. */
    if (left_item.index() != right_item.index()) {
      return left_item.index() < right_item.index();
    }

    /* Compare the value of the variants.
     * The index() guard above guarantees both hold the same variant type. */
    if (std::holds_alternative<rna_path::Member>(left_item)) {
      return std::get<rna_path::Member>(left_item).identifier.ref() <
             std::get<rna_path::Member>(right_item).identifier.ref();
    }
    if (std::holds_alternative<rna_path::LookupIndex>(left_item)) {
      return std::get<rna_path::LookupIndex>(left_item).index <
             std::get<rna_path::LookupIndex>(right_item).index;
    }
    BLI_assert(std::holds_alternative<rna_path::LookupKey>(left_item));
    return std::get<rna_path::LookupKey>(left_item).key.ref() <
           std::get<rna_path::LookupKey>(right_item).key.ref();
  }

  /* The left path is a prefix of the right path, but the right path may still be longer. In that
   * case, the left path should be sorted first. */
  if (right_size > left.items.size()) {
    return true;
  }

  return false;
}

/* Instantiate templates. */
template class ParsedRNAPath<4>;
template class ParsedRNAPath<6>;
/* It's unlikely that mixed path types are going to be compared, so just instantiate the known
 * ones. */
template bool operator<(const ParsedRNAPath<4> &left, const ParsedRNAPath<4> &right);
template bool operator<(const ParsedRNAPath<6> &left, const ParsedRNAPath<6> &right);

/**
 * Generic rna path parser.
 *
 * \note All parameters besides \a ptr and \a path are optional.
 *
 * \param ptr: The root of given RNA path.
 * \param path: The RNA path.
 * \param r_ptr: The final RNA data holding the last property in \a path.
 * \param r_prop: The final property of \a r_ptr, from \a path.
 * \param r_index: The final index in the \a r_prop, if defined by \a path.
 * \param r_item_ptr: Only valid for Pointer and Collection, return the actual value of the
 *                    pointer, or of the collection item.
 *                    Mutually exclusive with \a eval_pointer option.
 * \param r_elements: A list of \a PropertyElemRNA items(pairs of \a PointerRNA, \a PropertyRNA
 *                    that represent the whole given \a path).
 * \param eval_pointer: If \a true, and \a path leads to a Pointer property, or an item in a
 *                      Collection property, \a r_ptr will be set to the value of that property,
 *                      and \a r_prop will be null.
 *                      Mutually exclusive with \a r_item_ptr.
 *
 * \return \a true on success, \a false if the path is somehow invalid.
 */
static bool rna_path_parse(const PointerRNA *ptr,
                           const ParsedRNAPathRef path,
                           PointerRNA *r_ptr,
                           PropertyRNA **r_prop,
                           int *r_index,
                           PointerRNA *r_item_ptr,
                           Vector<PropertyElemRNA> *r_elements,
                           const bool eval_pointer)
{
  BLI_assert(r_item_ptr == nullptr || !eval_pointer);
  PropertyRNA *prop;
  PointerRNA curptr, nextptr;
  int index = -1;
  const bool do_item_ptr = r_item_ptr != nullptr && !eval_pointer;

  if (do_item_ptr) {
    nextptr.invalidate();
  }

  prop = nullptr;
  curptr = *ptr;

  if (path.is_empty()) {
    return false;
  }

  const rna_path::Item *item_iter = path.begin();
  while (item_iter != path.end()) {
    if (do_item_ptr) {
      nextptr.invalidate();
    }

    if (!curptr) {
      return false;
    }

    /* look up property name in current struct */
    prop = nullptr;
    if (const auto *member = std::get_if<rna_path::Member>(item_iter)) {
      prop = RNA_struct_find_property(&curptr, member->identifier);
    }
    else if (const auto *lookup_key = std::get_if<rna_path::LookupKey>(item_iter)) {
      IDProperty *group = RNA_struct_idprops(&curptr, false);
      if (group) {
        prop = reinterpret_cast<PropertyRNA *>(
            IDP_GetPropertyFromGroup(group, lookup_key->key.c_str()));
      }
    }
    else {
      /* LookupIndex is never a valid property identifier. */
      return false;
    }

    if (!prop) {
      return false;
    }

    if (r_elements) {
      /* index will be added later, if needed. */
      r_elements->append(PropertyElemRNA{
          .ptr = curptr,
          .prop = prop,
          .index = -1,
      });
    }

    item_iter++;

    /* now look up the value of this property if it is a pointer or
     * collection, otherwise return the property rna so that the
     * caller can read the value of the property itself */
    switch (RNA_property_type(prop)) {
      case PROP_POINTER: {
        /* resolve pointer if further path elements follow
         * or explicitly requested
         */
        if (do_item_ptr || eval_pointer || item_iter != path.end()) {
          nextptr = RNA_property_pointer_get(&curptr, prop);
        }

        if (eval_pointer || item_iter != path.end()) {
          curptr = nextptr;
          prop = nullptr; /* now we have a PointerRNA, the prop is our parent so forget it */
          index = -1;
        }
        break;
      }
      case PROP_COLLECTION: {
        /* Resolve pointer if further path elements follow. */
        if (item_iter != path.end()) {
          if (const auto *lookup_key = std::get_if<rna_path::LookupKey>(item_iter)) {
            if (!RNA_property_collection_lookup_string(
                    &curptr, prop, lookup_key->key.c_str(), &nextptr))
            {
              return false;
            }
            item_iter++;
          }
          else if (const auto *lookup_index = std::get_if<rna_path::LookupIndex>(item_iter)) {
            if (!RNA_property_collection_lookup_int(
                    &curptr, prop, int(lookup_index->index), &nextptr))
            {
              return false;
            }
            item_iter++;
          }
          else {
            /* Member follows collection: resolve to collection's type pointer.
             * Don't consume the Member; leave it for the next outer iteration. */
            std::optional<PointerRNA> ptr = RNA_property_collection_type_get(&curptr, prop);
            if (!ptr) {
              return false;
            }
            nextptr = *ptr;
          }

          if (eval_pointer || item_iter != path.end()) {
            curptr = nextptr;
            prop = nullptr; /* now we have a PointerRNA, the prop is our parent so forget it */
            index = -1;
          }
        }
        break;
      }
      default:
        if (r_index || r_elements) {
          if (item_iter == path.end()) {
            /* A potential array index is not specified. */
            break;
          }

          int array_indices[RNA_MAX_ARRAY_DIMENSION] = {0};
          int dimension_size[RNA_MAX_ARRAY_DIMENSION];
          const int dim = RNA_property_array_dimension(&curptr, prop, dimension_size);
          for (const int d : IndexRange(dim)) {
            if (item_iter == path.end()) {
              /* Fewer items than dimensions. */
              return false;
            }

            if (const auto *lookup_index = std::get_if<rna_path::LookupIndex>(item_iter)) {
              array_indices[d] = int(lookup_index->index);
            }
            else if (const auto *lookup_key = std::get_if<rna_path::LookupKey>(item_iter)) {
              /* ["x"] quoted-bracket style. */
              array_indices[d] = RNA_property_array_item_index(prop, lookup_key->key[0]);
            }
            else if (dim == 1) {
              /* .x/.y/.x single letter collection property access. */
              const auto *member = std::get_if<rna_path::Member>(item_iter);
              if (!member) {
                return false;
              }
              array_indices[d] = RNA_property_array_item_index(prop, member->identifier[0]);
            }
            else {
              /* Multi-dimensional arrays cannot use a single letter #rna_path::Member. */
              return false;
            }

            if (array_indices[d] < 0 || array_indices[d] >= dimension_size[d]) {
              return false;
            }
            item_iter++;
          }

          /* Besides pointer and collections (handled above), indices are always the path end. */
          if (item_iter != path.end()) {
            return false;
          }

          /* Flatten index over all dimensions. */
          int dim_total = 1;
          int flat_index = 0;
          for (int d = dim - 1; d >= 0; d--) {
            flat_index += array_indices[d] * dim_total;
            dim_total *= dimension_size[d];
          }
          index = flat_index;

          if (r_elements) {
            r_elements->last().index = index;
          }
        }
        break;
    }
  }

  if (r_ptr) {
    *r_ptr = curptr;
  }
  if (r_prop) {
    *r_prop = prop;
  }
  if (r_index) {
    *r_index = index;
  }
  if (r_item_ptr && do_item_ptr) {
    *r_item_ptr = nextptr;
  }

  if (r_elements) {
    PropertyElemRNA &last = r_elements->last();
    if ((last.ptr.data != curptr.data || last.prop != prop || last.index != index)) {
      r_elements->append(PropertyElemRNA{
          .ptr = curptr,
          .prop = prop,
          .index = index,
      });
    }
  }

  return true;
}

bool RNA_path_resolve(const PointerRNA *ptr,
                      ParsedRNAPathRef path,
                      PointerRNA *r_ptr,
                      PropertyRNA **r_prop)
{
  if (!rna_path_parse(ptr, path, r_ptr, r_prop, nullptr, nullptr, nullptr, true)) {
    return false;
  }

  return *r_ptr;
}

bool RNA_path_resolve(const PointerRNA *ptr,
                      const char *path,
                      PointerRNA *r_ptr,
                      PropertyRNA **r_prop)
{
  if (!path) {
    return false;
  }
  const std::optional<ParsedRNAPath<>> parsed_path = ParsedRNAPath<>::from_string(path);
  if (!parsed_path) {
    return false;
  }
  return RNA_path_resolve(ptr, *parsed_path, r_ptr, r_prop);
}

bool RNA_path_resolve_full(
    const PointerRNA *ptr, const char *path, PointerRNA *r_ptr, PropertyRNA **r_prop, int *r_index)
{
  if (!path) {
    return false;
  }
  const std::optional<ParsedRNAPath<>> parsed_path = ParsedRNAPath<>::from_string(path);
  if (!parsed_path) {
    return false;
  }
  if (!rna_path_parse(ptr, *parsed_path, r_ptr, r_prop, r_index, nullptr, nullptr, true)) {
    return false;
  }

  return *r_ptr;
}

bool RNA_path_resolve_full_maybe_null(
    const PointerRNA *ptr, const char *path, PointerRNA *r_ptr, PropertyRNA **r_prop, int *r_index)
{
  if (!path) {
    return false;
  }
  const std::optional<ParsedRNAPath<>> parsed_path = ParsedRNAPath<>::from_string(path);
  if (!parsed_path) {
    return false;
  }
  return rna_path_parse(ptr, *parsed_path, r_ptr, r_prop, r_index, nullptr, nullptr, true);
}

bool RNA_path_resolve_property(const PointerRNA *ptr,
                               const char *path,
                               PointerRNA *r_ptr,
                               PropertyRNA **r_prop)
{
  if (!path) {
    return false;
  }
  const std::optional<ParsedRNAPath<>> parsed_path = ParsedRNAPath<>::from_string(path);
  if (!parsed_path) {
    return false;
  }
  return RNA_path_resolve_property(ptr, *parsed_path, r_ptr, r_prop);
}

bool RNA_path_resolve_property(const PointerRNA *ptr,
                               ParsedRNAPathRef path,
                               PointerRNA *r_ptr,
                               PropertyRNA **r_prop)
{
  if (!rna_path_parse(ptr, path, r_ptr, r_prop, nullptr, nullptr, nullptr, false)) {
    return false;
  }

  return *r_ptr && *r_prop != nullptr;
}

bool RNA_path_resolve_property_full(
    const PointerRNA *ptr, const char *path, PointerRNA *r_ptr, PropertyRNA **r_prop, int *r_index)
{
  if (!path) {
    return false;
  }
  const std::optional<ParsedRNAPath<>> parsed_path = ParsedRNAPath<>::from_string(path);
  if (!parsed_path) {
    return false;
  }
  if (!rna_path_parse(ptr, *parsed_path, r_ptr, r_prop, r_index, nullptr, nullptr, false)) {
    return false;
  }

  return *r_ptr && *r_prop != nullptr;
}

bool RNA_path_resolve_property_and_item_pointer(const PointerRNA *ptr,
                                                const char *path,
                                                PointerRNA *r_ptr,
                                                PropertyRNA **r_prop,
                                                PointerRNA *r_item_ptr)
{
  if (!path) {
    return false;
  }
  const std::optional<ParsedRNAPath<>> parsed_path = ParsedRNAPath<>::from_string(path);
  if (!parsed_path) {
    return false;
  }
  if (!rna_path_parse(ptr, *parsed_path, r_ptr, r_prop, nullptr, r_item_ptr, nullptr, false)) {
    return false;
  }

  return *r_ptr && *r_prop != nullptr;
}

bool RNA_path_resolve_property_and_item_pointer_full(const PointerRNA *ptr,
                                                     const char *path,
                                                     PointerRNA *r_ptr,
                                                     PropertyRNA **r_prop,
                                                     int *r_index,
                                                     PointerRNA *r_item_ptr)
{
  if (!path) {
    return false;
  }
  const std::optional<ParsedRNAPath<>> parsed_path = ParsedRNAPath<>::from_string(path);
  if (!parsed_path) {
    return false;
  }
  if (!rna_path_parse(ptr, *parsed_path, r_ptr, r_prop, r_index, r_item_ptr, nullptr, false)) {
    return false;
  }

  return *r_ptr && *r_prop != nullptr;
}
bool RNA_path_resolve_elements(PointerRNA *ptr,
                               const char *path,
                               Vector<PropertyElemRNA> *r_elements)
{
  if (!path) {
    return false;
  }
  const std::optional<ParsedRNAPath<>> parsed_path = ParsedRNAPath<>::from_string(path);
  if (!parsed_path) {
    return false;
  }
  return rna_path_parse(ptr, *parsed_path, nullptr, nullptr, nullptr, nullptr, r_elements, false);
}

char *RNA_path_append(const char *path,
                      const PointerRNA * /*ptr*/,
                      PropertyRNA *prop,
                      int intkey,
                      const char *strkey)
{
  DynStr *dynstr;
  char *result;

  dynstr = BLI_dynstr_new();

  /* add .identifier */
  if (path) {
    BLI_dynstr_append(dynstr, path);
    if (*path) {
      BLI_dynstr_append(dynstr, ".");
    }
  }

  BLI_dynstr_append(dynstr, RNA_property_identifier(prop));

  const bool has_key = (intkey > -1) || (strkey != nullptr);
  if (has_key && (RNA_property_type(prop) == PROP_COLLECTION)) {
    /* add ["strkey"] or [intkey] */
    BLI_dynstr_append(dynstr, "[");

    if (strkey) {
      const int strkey_esc_max_size = (strlen(strkey) * 2) + 1;
      char *strkey_esc = static_cast<char *>(BLI_array_alloca(strkey_esc, strkey_esc_max_size));
      BLI_str_escape(MutableCStr(strkey_esc, strkey_esc_max_size), strkey);
      BLI_dynstr_append(dynstr, "\"");
      BLI_dynstr_append(dynstr, strkey_esc);
      BLI_dynstr_append(dynstr, "\"");
    }
    else {
      char appendstr[128];
      SNPRINTF(appendstr, "%d", intkey);
      BLI_dynstr_append(dynstr, appendstr);
    }

    BLI_dynstr_append(dynstr, "]");
  }

  result = BLI_dynstr_get_cstring(dynstr);
  BLI_dynstr_free(dynstr);

  return result;
}

/* Having both path append & back seems like it could be useful,
 * this function isn't used at the moment. */
static UNUSED_FUNCTION_WITH_RETURN_TYPE(char *, RNA_path_back)(const char *path)
{
  char fixedbuf[256];
  const char *previous, *current;
  char *result;
  int i;

  if (!path) {
    return nullptr;
  }

  previous = nullptr;
  current = path;

  /* parse token by token until the end, then we back up to the previous
   * position and strip of the next token to get the path one step back */
  while (*current) {
    char *token;

    token = rna_path_token(&current, fixedbuf);

    if (!token) {
      return nullptr;
    }
    if (token != fixedbuf) {
      MEM_delete(token);
    }

    /* in case of collection we also need to strip off [] */
    bool quoted;
    token = rna_path_token_in_brackets(&current, fixedbuf, &quoted);
    if (token && token != fixedbuf) {
      MEM_delete(token);
    }

    if (!*current) {
      break;
    }

    previous = current;
  }

  if (!previous) {
    return nullptr;
  }

  /* copy and strip off last token */
  i = previous - path;
  result = BLI_strdup(path);

  if (i > 0 && result[i - 1] == '.') {
    i--;
  }
  result[i] = 0;

  return result;
}

const char *RNA_path_array_index_token_find(const char *rna_path, const PropertyRNA *array_prop)
{
  if (array_prop != nullptr) {
    if (!ELEM(array_prop->type, PROP_BOOLEAN, PROP_INT, PROP_FLOAT)) {
      BLI_assert(array_prop->arraydimension == 0);
      return nullptr;
    }
    if (array_prop->arraydimension == 0) {
      return nullptr;
    }
  }

  /* Valid 'array part' of a rna path can only have '[', ']' and digit characters.
   * It may have more than one of those (e.g. `[12][1]`) in case of multi-dimensional arrays. */
  if (rna_path[0] == '\0') [[unlikely]] {
    return nullptr;
  }
  size_t rna_path_len = strlen(rna_path) - 1;
  if (rna_path[rna_path_len] != ']') {
    return nullptr;
  }

  const char *last_valid_index_token_start = nullptr;
  while (rna_path_len--) {
    switch (rna_path[rna_path_len]) {
      case '[':
        if (rna_path_len <= 0 || rna_path[rna_path_len - 1] != ']') {
          return &rna_path[rna_path_len];
        }
        last_valid_index_token_start = &rna_path[rna_path_len];
        rna_path_len--;
        break;
      case '0':
      case '1':
      case '2':
      case '3':
      case '4':
      case '5':
      case '6':
      case '7':
      case '8':
      case '9':
        break;
      default:
        return last_valid_index_token_start;
    }
  }
  return last_valid_index_token_start;
}

/* generic path search func
 * if its needed this could also reference the IDProperty direct */
struct IDP_Chain {
  IDP_Chain *up; /* parent member, reverse and set to child for path conversion. */

  const char *name;
  int index;
};

static char *rna_idp_path_create(IDP_Chain *child_link)
{
  DynStr *dynstr = BLI_dynstr_new();
  char *path;
  bool is_first = true;

  IDP_Chain *link = child_link;

  /* reverse the list */
  IDP_Chain *link_prev;
  link_prev = nullptr;
  while (link) {
    IDP_Chain *link_next = link->up;
    link->up = link_prev;
    link_prev = link;
    link = link_next;
  }

  for (link = link_prev; link; link = link->up) {
    /* pass */
    if (link->index >= 0) {
      BLI_dynstr_appendf(dynstr, is_first ? "%s[%d]" : ".%s[%d]", link->name, link->index);
    }
    else {
      BLI_dynstr_appendf(dynstr, is_first ? "%s" : ".%s", link->name);
    }

    is_first = false;
  }

  path = BLI_dynstr_get_cstring(dynstr);
  BLI_dynstr_free(dynstr);

  if (*path == '\0') {
    MEM_delete(path);
    path = nullptr;
  }

  return path;
}

static char *rna_idp_path(PointerRNA *ptr,
                          const IDProperty *haystack,
                          const IDProperty *needle,
                          IDP_Chain *parent_link)
{
  char *path = nullptr;
  IDP_Chain link;

  const IDProperty *iter;

  BLI_assert(haystack->type == IDP_GROUP);

  link.up = parent_link;
  /* Always set both name and index, else a stale value might get used. */
  link.name = nullptr;
  link.index = -1;

  for (iter = haystack->data.group.first(); iter; iter = iter->next) {
    if (needle == iter) { /* found! */
      link.name = iter->name;
      link.index = -1;
      path = rna_idp_path_create(&link);
      break;
    }

    /* Early out in case the IDProperty type cannot contain RNA properties. */
    if (!ELEM(iter->type, IDP_GROUP, IDP_IDPARRAY)) {
      continue;
    }

    /* Ensure this is RNA. */
    /* NOTE: `iter` might be a fully user-defined IDProperty (a.k.a. custom data), which name
     * collides with an actual fully static RNA property of the same struct (which would then not
     * be flagged with `PROP_IDPROPERTY`).
     *
     * That case must be ignored here, we only want to deal with runtime RNA properties stored in
     * IDProps.
     *
     * See #84091. */
    PropertyRNA *prop = RNA_struct_find_property(ptr, iter->name);
    if (prop == nullptr || (prop->flag & PROP_IDPROPERTY) == 0) {
      continue;
    }

    if (iter->type == IDP_GROUP) {
      if (prop->type == PROP_POINTER) {
        PointerRNA child_ptr = RNA_property_pointer_get(ptr, prop);
        if (!child_ptr) {
          /* Pointer ID prop might be a 'leaf' in the IDProp group hierarchy, in which case a null
           * value is perfectly valid. Just means it won't match the searched needle. */
          continue;
        }

        link.name = iter->name;
        link.index = -1;
        if ((path = rna_idp_path(&child_ptr, iter, needle, &link))) {
          break;
        }
      }
    }
    else if (iter->type == IDP_IDPARRAY) {
      if (prop->type == PROP_COLLECTION) {
        const IDProperty *array = IDP_property_array_get(iter);
        if (needle >= array && needle < (iter->len + array)) { /* found! */
          link.name = iter->name;
          link.index = int(needle - array);
          path = rna_idp_path_create(&link);
          break;
        }
        int j;
        link.name = iter->name;
        for (j = 0; j < iter->len; j++, array++) {
          PointerRNA child_ptr;
          if (RNA_property_collection_lookup_int(ptr, prop, j, &child_ptr)) {
            if (!child_ptr) {
              /* Array item ID prop might be a 'leaf' in the IDProp group hierarchy, in which case
               * a null value is perfectly valid. Just means it won't match the searched needle. */
              continue;
            }
            link.index = j;
            if ((path = rna_idp_path(&child_ptr, array, needle, &link))) {
              break;
            }
          }
        }
        if (path) {
          break;
        }
      }
    }
  }

  return path;
}

std::optional<std::string> RNA_path_from_struct_to_idproperty(PointerRNA *ptr,
                                                              const IDProperty *needle)
{
  const IDProperty *haystack = RNA_struct_system_idprops(ptr, false);

  if (!haystack) { /* can fail when called on bones */
    return std::nullopt;
  }

  const char *path = rna_idp_path(ptr, haystack, needle, nullptr);
  if (!path) {
    return std::nullopt;
  }

  std::string string_path(path);
  MEM_delete(path);

  return string_path;
}

static std::optional<std::string> rna_path_from_ID_to_idpgroup(const PointerRNA *ptr)
{
  BLI_assert(ptr->owner_id != nullptr);

  /* TODO: Support Bones/PoseBones. no pointers stored to the bones from here, only the ID.
   *       See example in #25746.
   *       Unless this is added only way to find this is to also search
   *       all bones and pose bones of an armature or object.
   */
  PointerRNA id_ptr = RNA_id_pointer_create(ptr->owner_id);

  return RNA_path_from_struct_to_idproperty(&id_ptr, static_cast<const IDProperty *>(ptr->data));
}

ID *RNA_find_real_ID_and_path(ID *id, const char **r_path)
{
  if (r_path) {
    *r_path = "";
  }

  if ((id == nullptr) || (id->flag & ID_FLAG_EMBEDDED_DATA) == 0) {
    return id;
  }

  ID *owner_id = BKE_id_owner_get(id);
  BLI_assert_msg(owner_id != nullptr, "Missing handling of embedded id type.");
  if (owner_id == nullptr) {
    return id;
  }

  if (r_path) {
    /* Property of the owner that holds the embedded ID. */
    BKE_idtype_id_foreach_embedded_id_p(
        owner_id,
        [&](ID **embedded_id_p, const ID_Type /*id_type*/, StringRefNull rna_identifier) {
          if (*embedded_id_p == id) {
            *r_path = rna_identifier.c_str();
          }
        });
    BLI_assert_msg((*r_path)[0] != '\0', "Missing handling of embedded id type.");
  }

  return owner_id;
}

static std::optional<std::string> rna_prepend_real_ID_path(ID *id,
                                                           const StringRef path,
                                                           ID **r_real_id)
{
  if (r_real_id != nullptr) {
    *r_real_id = nullptr;
  }

  const char *prefix;
  ID *real_id = RNA_find_real_ID_and_path(id, &prefix);

  if (r_real_id != nullptr) {
    *r_real_id = real_id;
  }

  if (!path.is_empty()) {
    if (real_id) {
      if (prefix[0]) {
        return fmt::format("{}{}{}", prefix, path[0] == '[' ? "" : ".", path);
      }
      return path;
    }
  }

  if (prefix[0] == '\0') {
    return std::nullopt;
  }

  return prefix;
}

std::optional<std::string> RNA_path_from_ID_to_struct(const PointerRNA *ptr)
{
  std::optional<std::string> ptrpath;

  if (!ptr->has_owner_id() || !*ptr) {
    return std::nullopt;
  }

  if (!RNA_struct_is_ID(ptr->type)) {
    if (ptr->type->path) {
      /* if type has a path to some ID, use it */
      ptrpath = ptr->type->path(const_cast<PointerRNA *>(ptr));
    }
    else if (ptr->type->nested && RNA_struct_is_ID(ptr->type->nested)) {
      PropertyRNA *userprop;

      /* find the property in the struct we're nested in that references this struct, and
       * use its identifier as the first part of the path used...
       */
      PointerRNA parentptr = RNA_id_pointer_create(ptr->owner_id);
      userprop = rna_struct_find_nested(&parentptr, ptr->type);

      if (userprop) {
        ptrpath = RNA_property_identifier(userprop);
      }
      else {
        /* can't do anything about this case yet... */
        return std::nullopt;
      }
    }
    else if (RNA_struct_is_a(ptr->type, RNA_PropertyGroup)) {
      /* special case, easier to deal with here than in ptr->type->path() */
      return rna_path_from_ID_to_idpgroup(ptr);
    }
    else {
      return std::nullopt;
    }
  }

  return ptrpath;
}

std::optional<std::string> RNA_path_from_real_ID_to_struct(const PointerRNA *ptr, ID **r_real)
{
  const std::optional<std::string> path = RNA_path_from_ID_to_struct(ptr);

  /* Null path is valid in that case, when given struct is an ID one. */
  return rna_prepend_real_ID_path(ptr->owner_id, path.value_or(""), r_real);
}

static void rna_path_array_multi_from_flat_index(const int dimsize[RNA_MAX_ARRAY_DIMENSION],
                                                 const int totdims,
                                                 const int index_dim,
                                                 int index,
                                                 int r_index_multi[RNA_MAX_ARRAY_DIMENSION])
{
  int dimsize_step[RNA_MAX_ARRAY_DIMENSION + 1];
  int i = totdims - 1;
  dimsize_step[i + 1] = 1;
  dimsize_step[i] = dimsize[i];
  while (--i != -1) {
    dimsize_step[i] = dimsize[i] * dimsize_step[i + 1];
  }
  while (++i != index_dim) {
    int index_round = index / dimsize_step[i + 1];
    r_index_multi[i] = index_round;
    index -= (index_round * dimsize_step[i + 1]);
  }
  BLI_assert(index == 0);
}

static void rna_path_array_multi_string_from_flat_index(
    const PointerRNA *ptr, PropertyRNA *prop, int index_dim, int index, MutableCStr index_str)
{
  int dimsize[RNA_MAX_ARRAY_DIMENSION];
  int totdims = RNA_property_array_dimension(ptr, prop, dimsize);
  int index_multi[RNA_MAX_ARRAY_DIMENSION];

  rna_path_array_multi_from_flat_index(dimsize, totdims, index_dim, index, index_multi);

  for (int i = 0, offset = 0; (i < index_dim) && (offset < index_str.size()); i++) {
    offset += SNPRINTF_RLEN(index_str.drop_front(offset), "[%d]", index_multi[i]);
  }
}

static std::string rna_path_from_ptr_to_property_index_ex(const PointerRNA *ptr,
                                                          PropertyRNA *prop,
                                                          int index_dim,
                                                          int index,
                                                          const StringRef path_prefix)
{
  const bool is_rna = (prop->magic == RNA_MAGIC);

  const char *propname = RNA_property_identifier(prop);

  /* support indexing w/ multi-dimensional arrays */
  char index_str[RNA_MAX_ARRAY_DIMENSION * 12 + 1];
  if (index_dim == 0) {
    index_str[0] = '\0';
  }
  else {
    rna_path_array_multi_string_from_flat_index(ptr, prop, index_dim, index, index_str);
  }

  if (!path_prefix.is_empty()) {
    if (is_rna) {
      return fmt::format("{}.{}{}", path_prefix, propname, index_str);
    }
    char propname_esc[MAX_IDPROP_NAME * 2];
    BLI_str_escape(propname_esc, propname);
    return fmt::format("{}[\"{}\"]{}", path_prefix, propname_esc, index_str);
  }

  if (is_rna) {
    if (index_dim == 0) {
      /* Use direct duplication instead of #fmt::format because it's faster. */
      return propname;
    }
    return fmt::format("{}{}", propname, index_str);
  }

  char propname_esc[MAX_IDPROP_NAME * 2];
  BLI_str_escape(propname_esc, propname);
  return fmt::format("[\"{}\"]{}", propname_esc, index_str);
}

std::string RNA_path_from_ptr_to_property_index(const PointerRNA *ptr,
                                                PropertyRNA *prop,
                                                int index_dim,
                                                int index)
{
  return rna_path_from_ptr_to_property_index_ex(ptr, prop, index_dim, index, "");
}

std::optional<std::string> RNA_path_from_ID_to_property_index(const PointerRNA *ptr,
                                                              PropertyRNA *prop,
                                                              int index_dim,
                                                              int index)
{
  if (!ptr->has_owner_id() || !*ptr) {
    return std::nullopt;
  }
  /* Path from ID to the struct holding this property. */
  std::optional<std::string> ptrpath = RNA_path_from_ID_to_struct(ptr);
  /* When there is no path and this is not an ID, there is no path to the ID. */
  if (!ptrpath && !RNA_struct_is_ID(ptr->type)) {
    return std::nullopt;
  }
  return rna_path_from_ptr_to_property_index_ex(ptr, prop, index_dim, index, ptrpath.value_or(""));
}

std::optional<std::string> RNA_path_from_ID_to_property(const PointerRNA *ptr, PropertyRNA *prop)
{
  return RNA_path_from_ID_to_property_index(ptr, prop, 0, -1);
}

std::optional<std::string> RNA_path_from_real_ID_to_property_index(
    const PointerRNA *ptr, PropertyRNA *prop, int index_dim, int index, ID **r_real_id)
{
  const std::optional<std::string> path = RNA_path_from_ID_to_property_index(
      ptr, prop, index_dim, index);
  if (!path) {
    return std::nullopt;
  }

  /* Null path is always an error here, in that case do not return the 'fake ID from real ID' part
   * of the path either. */
  return rna_prepend_real_ID_path(ptr->owner_id, path->c_str(), r_real_id);
}

std::optional<std::string> RNA_path_resolve_from_type_to_property(const PointerRNA *ptr,
                                                                  PropertyRNA *prop,
                                                                  const StructRNA *type)
{
  /* Try to recursively find an "type"'d ancestor,
   * to handle situations where path from ID is not enough. */
  const std::optional<std::string> full_path = RNA_path_from_ID_to_property(ptr, prop);
  if (!full_path) {
    return std::nullopt;
  }

  PointerRNA idptr = RNA_id_pointer_create(ptr->owner_id);

  std::optional<std::string> path;
  Vector<PropertyElemRNA> path_elems;
  if (RNA_path_resolve_elements(&idptr, full_path->c_str(), &path_elems)) {
    for (PropertyElemRNA &prop_elem : path_elems | std::views::reverse) {
      if (RNA_struct_is_a(prop_elem.ptr.type, type)) {
        if (const std::optional<std::string> ref_path = RNA_path_from_ID_to_struct(&prop_elem.ptr))
        {
          path = StringRef(*full_path).drop_prefix(ref_path->size() + 1);
        }
        break;
      }
    }
  }

  return path;
}

std::string RNA_path_full_ID_py(ID *id)
{
  const char *path;
  ID *id_real = RNA_find_real_ID_and_path(id, &path);

  if (id_real) {
    id = id_real;
  }
  else {
    path = "";
  }

  char lib_filepath_esc[(sizeof(id->lib->filepath) * 2) + 4];
  if (ID_IS_LINKED(id)) {
    int ofs = 0;
    memcpy(lib_filepath_esc, ", \"", 3);
    ofs += 3;
    ofs += BLI_str_escape(
        MutableCStr(lib_filepath_esc + ofs, sizeof(lib_filepath_esc) - (ofs + 1)),
        id->lib->filepath);
    memcpy(lib_filepath_esc + ofs, "\"", 2);
  }
  else {
    lib_filepath_esc[0] = '\0';
  }

  char id_esc[(sizeof(id->name) - 2) * 2];
  BLI_str_escape(id_esc, id->name + 2);

  return fmt::format("bpy.data.{}[\"{}\"{}]{}{}",
                     BKE_idtype_idcode_to_name_plural(id->id_type()),
                     id_esc,
                     lib_filepath_esc,
                     path[0] ? "." : "",
                     path);
}

std::optional<std::string> RNA_path_full_struct_py(const PointerRNA *ptr)
{
  if (!ptr->owner_id) {
    return std::nullopt;
  }

  /* never fails */
  std::string id_path = RNA_path_full_ID_py(ptr->owner_id);

  std::optional<std::string> data_path = RNA_path_from_ID_to_struct(ptr);

  /* XXX data_path may be null (see #36788),
   * do we want to get the 'bpy.data.foo["bar"].(null)' stuff? */
  return fmt::format("{}.{}", id_path, data_path.value_or(""));
}

std::optional<std::string> RNA_path_full_property_py_ex(const PointerRNA *ptr,
                                                        PropertyRNA *prop,
                                                        int index,
                                                        bool use_fallback)
{
  const char *data_delim;

  if (!ptr->owner_id) {
    return std::nullopt;
  }

  /* never fails */
  std::string id_path = RNA_path_full_ID_py(ptr->owner_id);

  std::optional<std::string> data_path = RNA_path_from_ID_to_property(ptr, prop);
  if (data_path) {
    data_delim = ((*data_path)[0] == '[') ? "" : ".";
  }
  else {
    if (use_fallback) {
      /* Fuzzy fallback. Be explicit in our ignorance. */
      data_path = RNA_property_identifier(prop);
      data_delim = " ... ";
    }
    else {
      data_delim = ".";
    }
  }

  if ((index == -1) || (RNA_property_array_check(prop) == false)) {
    return fmt::format("{}{}{}", id_path, data_delim, data_path.value_or(""));
  }
  return fmt::format("{}{}{}[{}]", id_path, data_delim, data_path.value_or(""), index);
}

std::optional<std::string> RNA_path_full_property_py(const PointerRNA *ptr,
                                                     PropertyRNA *prop,
                                                     int index)
{
  return RNA_path_full_property_py_ex(ptr, prop, index, false);
}

std::optional<std::string> RNA_path_struct_property_py(PointerRNA *ptr,
                                                       PropertyRNA *prop,
                                                       int index)
{
  if (!ptr->owner_id) {
    return std::nullopt;
  }

  std::optional<std::string> data_path = RNA_path_from_ID_to_property(ptr, prop);

  if (!data_path) {
    /* This may not be an ID at all, check for simple when pointer owns property.
     * TODO: more complex nested case. */
    if (!RNA_struct_is_ID(ptr->type)) {
      const char *prop_identifier = RNA_property_identifier(prop);
      if (RNA_struct_find_property(ptr, prop_identifier) == prop) {
        data_path = prop_identifier;
      }
    }
  }

  if ((index == -1) || (RNA_property_array_check(prop) == false)) {
    return data_path;
  }
  return fmt::format("{}[{}]", data_path.value_or(""), index);
}

std::string RNA_path_property_py(const PointerRNA *ptr, PropertyRNA *prop, int index)
{
  if (RNA_property_array_check(prop) == false) {
    index = -1;
  }
  const int index_dim = (index == -1) ? 0 : 1;
  return RNA_path_from_ptr_to_property_index(ptr, prop, index_dim, index);
}

std::string RNA_path_name_to_infix(const StringRefNull string)
{
  const std::string old_name_esc = BLI_str_escape(string);
  return fmt::format("[\"{}\"]", old_name_esc);
}

std::string RNA_path_number_to_infix(const int number)
{
  return fmt::format("[{}]", number);
}

std::pair<std::string, std::string> RNA_generate_keys_for_path_rename(
    const StringRefNull old_infix,
    const StringRefNull new_infix,
    const int old_subscript,
    const int new_subscript,
    const bool infix_is_name)

{
  std::string old_key;
  std::string new_key;

  if (!old_infix.is_empty() && !new_infix.is_empty()) {
    if (infix_is_name) {
      old_key = RNA_path_name_to_infix(old_infix);
      new_key = RNA_path_name_to_infix(new_infix);
    }
    else {
      old_key = old_infix;
      new_key = new_infix;
    }
  }
  else {
    old_key = RNA_path_number_to_infix(old_subscript);
    new_key = RNA_path_number_to_infix(new_subscript);
  }

  return {old_key, new_key};
}

}  // namespace blender
