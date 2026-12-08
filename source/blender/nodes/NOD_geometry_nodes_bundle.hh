/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup nodes
 */

#pragma once

#include "BKE_node.hh"
#include "BKE_node_socket_value.hh"

#include "BLI_memory_counter_fwd.hh"
#include "BLI_ustring.hh"

#include "NOD_geometry_nodes_bundle_fwd.hh"
#include "NOD_geometry_nodes_list.hh"
#include "NOD_geometry_nodes_values.hh"

#include "DNA_node_types.h"

namespace blender::nodes {

struct BundleItemSocketValue {
  /** The type of referenced data. */
  const bke::bNodeSocketType *type;
  bke::SocketValueVariant value;
};

/**
 * Other classes can derive from this to be able to store custom internal data in a bundle.
 */
class BundleItemInternalValueMixin : public ImplicitSharingMixin {
 public:
  /** UI name for the type. */
  virtual StringRefNull type_name() const = 0;
};

struct BundleItemInternalValue {
  ImplicitSharingPtr<BundleItemInternalValueMixin> value;
};

struct BundleItemValue {
  std::variant<BundleItemSocketValue, BundleItemInternalValue> value;

  /**
   * Attempts to cast the stored value to the given type. This may do implicit conversions.
   */
  std::optional<bke::SocketValueVariant> as_socket_value(
      const bke::bNodeSocketType &dst_socket_type) const;
  template<typename T>
  std::optional<T> as_socket_value(const bke::bNodeSocketType &socket_type) const;
  template<typename T> std::optional<T> as() const;

  /**
   * Get a pointer to the underlying stored single value.
   */
  template<typename T> T *as_pointer();
  template<typename T> const T *as_pointer() const;
};

class BundleKey {
 private:
  UString key_;

  BundleKey(UString key);

 public:
  static std::optional<BundleKey> from_ustr(UString key);
  static std::optional<BundleKey> from_str(StringRef key);

  uint64_t hash() const;
  bool operator==(const BundleKey &other) const = default;

  UString ustr() const;

  /* Disallow certain characters so that we can use them to e.g. build a bundle path or
   * expressions referencing multiple bundle items. We might not need all of them in the future,
   * but better reserve them now while we still can. */
  static constexpr StringRefNull forbidden_key_chars = "/*&|\"^~!,{}()+$#@[];:?<>.-%\\=";
  static bool is_valid_key(StringRef key);
};

/**
 * A bundle is a map containing keys and their corresponding values.
 *
 * The API also supports working with paths in nested bundles like `root/child/data`.
 */
class Bundle : public ImplicitSharingMixin {
 public:
  using BundleItemMap = Map<BundleKey, BundleItemValue>;

 private:
  BundleItemMap items_;

 public:
  static const BundleKey &type_item_name()
  {
    /* Construct on first use, a static member would create a #UString before `main`. */
    static const BundleKey key = *BundleKey::from_str("Type");
    return key;
  }
  static BundlePtr create();

  bool add(BundleKey key, const BundleItemValue &value);
  bool add(BundleKey key, BundleItemValue &&value);
  void add_new(BundleKey key, const BundleItemValue &value);
  void add_new(BundleKey key, BundleItemValue &&value);
  void add_override(BundleKey key, const BundleItemValue &value);
  bool add_path(StringRef path, const BundleItemValue &value);
  void add_path_new(StringRef path, const BundleItemValue &value);
  void add_path_override(StringRef path, const BundleItemValue &value);
  void add_path_override(Span<BundleKey> path, const BundleItemValue &value);

  template<typename T>
    requires(!std::is_same_v<std::decay_t<T>, BundleItemValue>)
  void add(BundleKey key, T &&value);
  template<typename T>
    requires(!std::is_same_v<std::decay_t<T>, BundleItemValue>)
  void add_new(BundleKey key, T &&value);
  template<typename T>
    requires(!std::is_same_v<std::decay_t<T>, BundleItemValue>)
  void add_override(BundleKey key, T &&value);
  template<typename T>
    requires(!std::is_same_v<std::decay_t<T>, BundleItemValue>)
  void add_path(StringRef path, T &&value);
  template<typename T>
    requires(!std::is_same_v<std::decay_t<T>, BundleItemValue>)
  void add_path_override(Span<BundleKey> path, T &&value);
  template<typename T>
    requires(!std::is_same_v<std::decay_t<T>, BundleItemValue>)
  void add_path_override(StringRef path, T &&value);

  bool remove(BundleKey key);
  bool remove_path(StringRef path);
  bool remove_path(Span<BundleKey> path);
  bool contains(BundleKey key) const;
  bool contains_path(StringRef path) const;
  bool contains_path(Span<BundleKey> path) const;

  const BundleItemValue *lookup(BundleKey key) const;
  BundleItemValue *lookup(BundleKey key);
  const BundleItemValue *lookup_path(Span<BundleKey> path) const;
  const BundleItemValue *lookup_path(StringRef path) const;
  BundleItemValue *lookup_path_for_write(Span<BundleKey> path);
  BundleItemValue *lookup_path_for_write(StringRef path);
  template<typename T> std::optional<T> lookup(BundleKey key) const;
  template<typename T> std::optional<T> lookup_path(Span<BundleKey> path) const;
  template<typename T> std::optional<T> lookup_path(StringRef path) const;
  template<typename T> T *lookup_ptr(BundleKey key);
  template<typename T> const T *lookup_ptr(BundleKey key) const;
  template<typename T> const T *lookup_path_ptr(StringRef path) const;
  template<typename T> const T *lookup_path_ptr(Span<BundleKey> path) const;
  template<typename T> T *lookup_path_for_write_ptr(StringRef path);
  template<typename T> T *lookup_path_for_write_ptr(Span<BundleKey> path);

  Bundle &ensure_nested_bundle(StringRef path);

  void merge(const Bundle &other);
  void merge_override(const Bundle &other);

  bool is_empty() const;
  int64_t size() const;

  void clear();

  std::optional<StringRef> type() const;

  /** Also see #GeometrySet.ensure_owns_direct_data. */
  void ensure_owns_direct_data();
  bool owns_direct_data() const;

  BundleItemMap::ItemIterator items() const;
  BundleItemMap::MutableItemIterator items();

  BundlePtr copy() const;

  void delete_self() override;

  void count_memory(MemoryCounter &memory) const;

  Vector<std::string> gather_paths(FunctionRef<bool(const Bundle &bundle)> fn) const;

  /** Create the combined path by inserting '/' between each element. */
  static std::string combine_path(Span<StringRef> path);
  static std::string combine_path(Span<BundleKey> path);

  static bool is_valid_path(StringRef path);
  static std::optional<Vector<BundleKey>> split_path(StringRef path);
};

enum class BundlePathsGatherFilterResult {
  None,
  Recurse,
  Take,
};

Vector<std::string> gather_bundle_paths_by_bundle_type(
    const Bundle &bundle, FunctionRef<bool(StringRef type)> type_filter_fn);
Vector<std::string> gather_bundle_paths_by_data_type(const Bundle &bundle,
                                                     eNodeSocketDatatype data_type);

void foreach_nested_bundle_item(
    const Bundle &bundle,
    FunctionRef<void(Span<BundleKey> path, const BundleItemValue &value)> fn);

template<typename T>
inline std::optional<T> BundleItemValue::as_socket_value(
    const bke::bNodeSocketType &dst_socket_type) const
{
  if (const std::optional<bke::SocketValueVariant> value = this->as_socket_value(dst_socket_type))
  {
    return *value->get_if<T>();
  }
  return std::nullopt;
}

template<typename T> inline T *BundleItemValue::as_pointer()
{
  return const_cast<T *>(std::as_const(*this).as_pointer<T>());
}
template<typename T> inline const T *BundleItemValue::as_pointer() const
{
  const BundleItemSocketValue *socket_value = std::get_if<BundleItemSocketValue>(&this->value);
  if (!socket_value) {
    return nullptr;
  }
  const GPointer ptr = socket_value->value.get();
  if (!ptr.is_type<T>()) {
    return nullptr;
  }
  return ptr.get<T>();
}

template<typename T> inline const bke::bNodeSocketType *socket_type_info_by_static_type()
{
  if constexpr (fn::is_field_v<T>) {
    const std::optional<eNodeSocketDatatype> socket_type =
        bke::geo_nodes_base_cpp_type_to_socket_type(CPPType::get<typename T::base_type>());
    BLI_assert(socket_type);
    const bke::bNodeSocketType *socket_type_info = bke::node_socket_type_find_static(*socket_type);
    BLI_assert(socket_type_info);
    return socket_type_info;
  }
  else {
    const std::optional<eNodeSocketDatatype> socket_type =
        bke::geo_nodes_base_cpp_type_to_socket_type(CPPType::get<T>());
    if (!socket_type) {
      return nullptr;
    }
    return bke::node_socket_type_find_static(*socket_type);
  }
}

template<typename T> constexpr bool is_valid_internal_bundle_item_type()
{
  if constexpr (is_ImplicitSharingPtr_strong_v<T>) {
    if constexpr (std::is_base_of_v<BundleItemInternalValueMixin, typename T::element_type>) {
      return true;
    }
  }
  return false;
}

template<typename T> inline std::optional<T> BundleItemValue::as() const
{
  if constexpr (is_valid_internal_bundle_item_type<T>()) {
    using SharingInfoT = typename T::element_type;
    const auto *internal_value = std::get_if<BundleItemInternalValue>(&this->value);
    if (!internal_value) {
      return std::nullopt;
    }
    const BundleItemInternalValueMixin *sharing_info = internal_value->value.get();
    const SharingInfoT *converted_value = dynamic_cast<const SharingInfoT *>(sharing_info);
    if (!converted_value) {
      return std::nullopt;
    }
    sharing_info->add_user();
    return ImplicitSharingPtr<SharingInfoT>{converted_value};
  }
  else if constexpr (std::is_same_v<T, bke::SocketValueVariant>) {
    if (const BundleItemSocketValue *socket_value = std::get_if<BundleItemSocketValue>(
            &this->value))
    {
      return socket_value->value;
    }
    return std::nullopt;
  }
  else if constexpr (std::is_same_v<T, GListPtr>) {
    const BundleItemSocketValue *socket_value = std::get_if<BundleItemSocketValue>(&this->value);
    if (!socket_value) {
      return std::nullopt;
    }
    if (socket_value->value.get().is_type<GListPtr>()) {
      return *socket_value->value.get().get<GListPtr>();
    }
    return std::nullopt;
  }
  else if (const bke::bNodeSocketType *dst_socket_type = socket_type_info_by_static_type<T>()) {
    return this->as_socket_value<T>(*dst_socket_type);
  }
  /* Can't lookup this type directly currently. */
  BLI_assert_unreachable();
  return std::nullopt;
}

template<typename T> inline std::optional<T> Bundle::lookup(const BundleKey key) const
{
  const BundleItemValue *item = this->lookup(key);
  if (!item) {
    return std::nullopt;
  }
  return item->as<T>();
}

template<typename T> inline T *Bundle::lookup_ptr(const BundleKey key)
{
  BundleItemValue *item = this->lookup(key);
  return item ? item->as_pointer<T>() : nullptr;
}

template<typename T> inline const T *Bundle::lookup_path_ptr(const StringRef path) const
{
  const BundleItemValue *item = this->lookup_path(path);
  return item ? item->as_pointer<T>() : nullptr;
}

template<typename T> inline const T *Bundle::lookup_path_ptr(const Span<BundleKey> path) const
{
  const BundleItemValue *item = this->lookup_path(path);
  return item ? item->as_pointer<T>() : nullptr;
}

template<typename T> inline const T *Bundle::lookup_ptr(const BundleKey key) const
{
  const BundleItemValue *item = this->lookup(key);
  return item ? item->as_pointer<T>() : nullptr;
}

template<typename T> inline T *Bundle::lookup_path_for_write_ptr(const Span<BundleKey> path)
{
  BundleItemValue *item = this->lookup_path_for_write(path);
  return item ? item->as_pointer<T>() : nullptr;
}

template<typename T> inline T *Bundle::lookup_path_for_write_ptr(const StringRef path)
{
  BundleItemValue *item = this->lookup_path_for_write(path);
  return item ? item->as_pointer<T>() : nullptr;
}

template<typename T> inline std::optional<T> Bundle::lookup_path(const Span<BundleKey> path) const
{
  const BundleItemValue *item = this->lookup_path(path);
  if (!item) {
    return std::nullopt;
  }
  return item->as<T>();
}

template<typename T> inline std::optional<T> Bundle::lookup_path(const StringRef path) const
{
  const BundleItemValue *item = this->lookup_path(path);
  if (!item) {
    return std::nullopt;
  }
  return item->as<T>();
}

inline eNodeSocketDatatype socket_type_for_value_variant(const bke::SocketValueVariant &value)
{
  const CPPType *base_type;
  if (value.is_field()) {
    base_type = &value.get_if<fn::GField>()->cpp_type();
  }
  else if (value.is_list()) {
    const GListPtr &list = *value.get_if<GListPtr>();
    BLI_assert(list);
    base_type = &list->cpp_type();
  }
  else {
    base_type = value.get().type();
  }
  const std::optional<eNodeSocketDatatype> socket_type =
      bke::geo_nodes_base_cpp_type_to_socket_type(*base_type);
  BLI_assert(socket_type);
  return *socket_type;
}

template<typename T, typename Fn> inline void to_stored_type(T &&value, Fn &&fn)
{
  using DecayT = std::decay_t<T>;
  if constexpr (std::is_same_v<DecayT, BundleItemValue>) {
    fn(std::forward<T>(value));
  }
  else if constexpr (std::is_same_v<DecayT, BundleItemSocketValue>) {
    fn(BundleItemValue{std::forward<T>(value)});
  }
  else if constexpr (std::is_same_v<DecayT, BundleItemInternalValue>) {
    fn(BundleItemValue{std::forward<T>(value)});
  }
  else if constexpr (std::is_same_v<DecayT, bke::SocketValueVariant>) {
    const eNodeSocketDatatype socket_type = socket_type_for_value_variant(value);
    const bke::bNodeSocketType *socket_type_info = bke::node_socket_type_find_static(socket_type);
    fn(BundleItemValue{BundleItemSocketValue{socket_type_info, std::forward<T>(value)}});
  }
  else if constexpr (is_valid_internal_bundle_item_type<DecayT>()) {
    const BundleItemInternalValueMixin *sharing_info = value.get();
    if (sharing_info) {
      sharing_info->add_user();
    }
    fn(BundleItemValue{BundleItemInternalValue{ImplicitSharingPtr{sharing_info}}});
  }
  else if (const bke::bNodeSocketType *socket_type = socket_type_info_by_static_type<DecayT>()) {
    auto value_variant = bke::SocketValueVariant::from(std::forward<T>(value));
    fn(BundleItemValue{BundleItemSocketValue{socket_type, value_variant}});
  }
  else {
    /* All allowed types should be handled above already. */
    BLI_assert_unreachable();
  }
}

template<typename T>
  requires(!std::is_same_v<std::decay_t<T>, BundleItemValue>)
inline void Bundle::add(const BundleKey key, T &&value)
{
  to_stored_type(std::forward<T>(value),
                 [&]<typename U>(U &&item_value) { this->add(key, std::forward<U>(item_value)); });
}

template<typename T>
  requires(!std::is_same_v<std::decay_t<T>, BundleItemValue>)
inline void Bundle::add_new(const BundleKey key, T &&value)
{
  to_stored_type(std::forward<T>(value), [&]<typename U>(U &&item_value) {
    this->add_new(key, std::forward<U>(item_value));
  });
}

template<typename T>
  requires(!std::is_same_v<std::decay_t<T>, BundleItemValue>)
inline void Bundle::add_path(const StringRef path, T &&value)
{
  to_stored_type(std::forward<T>(value), [&]<typename U>(U &&item_value) {
    this->add_path(path, std::forward<U>(item_value));
  });
}

template<typename T>
  requires(!std::is_same_v<std::decay_t<T>, BundleItemValue>)
inline void Bundle::add_override(const BundleKey key, T &&value)
{
  to_stored_type(std::forward<T>(value), [&]<typename U>(U &&item_value) {
    this->add_override(key, std::forward<U>(item_value));
  });
}

template<typename T>
  requires(!std::is_same_v<std::decay_t<T>, BundleItemValue>)
inline void Bundle::add_path_override(const StringRef path, T &&value)
{
  to_stored_type(std::forward<T>(value), [&]<typename U>(U &&item_value) {
    this->add_path_override(path, std::forward<U>(item_value));
  });
}

template<typename T>
  requires(!std::is_same_v<std::decay_t<T>, BundleItemValue>)
inline void Bundle::add_path_override(Span<BundleKey> path, T &&value)
{
  to_stored_type(std::forward<T>(value), [&]<typename U>(U &&item_value) {
    this->add_path_override(path, std::forward<U>(item_value));
  });
}

inline Bundle::BundleItemMap::ItemIterator Bundle::items() const
{
  return items_.items();
}

inline Bundle::BundleItemMap::MutableItemIterator Bundle::items()
{
  return items_.items();
}

inline bool Bundle::is_empty() const
{
  return items_.is_empty();
}

inline int64_t Bundle::size() const
{
  return items_.size();
}

inline BundleKey::BundleKey(const UString key) : key_(key) {}

inline uint64_t BundleKey::hash() const
{
  return get_default_hash(key_);
}

std::optional<BundleKey> inline BundleKey::from_ustr(const UString key)
{
  if (is_valid_key(key.ref())) {
    return BundleKey(key);
  }
  return std::nullopt;
}

std::optional<BundleKey> inline BundleKey::from_str(const StringRef key)
{
  /* Check validity before converting to UString. */
  if (is_valid_key(key)) {
    return BundleKey(UString(key));
  }
  return std::nullopt;
}

inline UString BundleKey::ustr() const
{
  return key_;
}

inline std::string_view format_as(const BundleKey key)
{
  return key.ustr().ref();
}

}  // namespace blender::nodes
