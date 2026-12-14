/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup RNA
 *
 * Builder API for defining RNA structs, functions and properties.
 *
 * \code{.cc}
 * rna::StructBuilder srna = rna::add_struct(brna, "Lattice", "ID")
 *                               .label("Lattice")
 *                               .description("Lattice data-block");
 *
 * srna.add_int("points_u")
 *     .sdna("pntsu")
 *     .label("U")
 *     .range(1, 64)
 *     .update("rna_Lattice_update_size");
 * \endcode
 *
 * Calls are applied immediately and in order, which matters as for example `.sdna` initializes
 * properties from DNA headers. Strings are not copied, so they must be string literals.
 *
 * Functions are specified by string name in makesrna preprocessing (since the actualy
 * implementation is not compiled), and at runtime with function pointers.
 */

#include <functional>

#include "BLI_span.hh"

#include "RNA_define.hh"
#include "RNA_types.hh"

namespace blender {

struct Scene;
class UString;
template<typename T, int Size> struct VecBase;

using RNAPropertyUpdateFunc = void (*)(Main *, Scene *, PointerRNA *);
using RNAPropertyUpdateFuncWithContextAndProperty = void (*)(bContext *C,
                                                             PointerRNA *ptr,
                                                             PropertyRNA *prop);

}  // namespace blender

namespace blender::rna {

class FunctionBuilder;
class PropertyBuilder;
class BoolPropertyBuilder;
class BoolArrayPropertyBuilder;
class IntPropertyBuilder;
class IntArrayPropertyBuilder;
class FloatPropertyBuilder;
class FloatArrayPropertyBuilder;
class StringPropertyBuilder;
class EnumPropertyBuilder;
class PointerPropertyBuilder;
class CollectionPropertyBuilder;

/* -------------------------------------------------------------------- */
/** \name Struct
 * \{ */

class StructBuilder {
 private:
  StructRNA *srna_ = nullptr;

  StructBuilder &flag(StructFlag flag);
  StructBuilder &clear_flag(StructFlag flag);

 public:
  StructBuilder() = default;
  StructBuilder(StructRNA *srna) : srna_(srna) {}
  StructBuilder(StructRNA &srna) : srna_(&srna) {}

  operator StructRNA *() const
  {
    return srna_;
  }
  operator StructRNA &() const
  {
    return *srna_;
  }

  /** Map to a DNA struct. */
  StructBuilder &sdna(const char *structname);
  /** Map to a DNA struct accessed through member `propname` of DNA struct `structname`. */
  StructBuilder &sdna_from(const char *structname, const char *propname);
  /** Nest the struct inside another struct, for Python API naming and documentation. */
  StructBuilder &nested(BlenderRNA *brna, const char *structname);

  StructBuilder &label(const char *label);
  StructBuilder &description(const char *description);
  StructBuilder &icon(int icon);
  StructBuilder &translation_context(const char *context);

  /** Set or clear #STRUCT_ID, for the ID struct. */
  StructBuilder &id(bool value = true);
  /** Set or clear #STRUCT_ID_REFCOUNT. */
  StructBuilder &id_refcount(bool value = true);
  /** Set or clear #STRUCT_UNDO, enabled by default. */
  StructBuilder &undo(bool value = true);
  /** Set or clear #STRUCT_NO_IDPROPERTIES. */
  StructBuilder &no_idproperties(bool value = true);
  /** Set or clear #STRUCT_NO_DATABLOCK_IDPROPERTIES. */
  StructBuilder &no_datablock_idproperties(bool value = true);
  /** Set or clear #STRUCT_NO_DNASTRUCT_IDPROPERTIES. */
  StructBuilder &no_dnastruct_idproperties(bool value = true);
  /** Set or clear #STRUCT_CONTAINS_DATABLOCK_IDPROPERTIES. */
  StructBuilder &contains_datablock_idproperties(bool value = true);
  /** Set or clear #STRUCT_CONTAINS_DNASTRUCT_IDPROPERTIES. */
  StructBuilder &contains_dnastruct_idproperties(bool value = true);
  /** Set or clear #STRUCT_PUBLIC_NAMESPACE_INHERIT. */
  StructBuilder &public_namespace_inherit(bool value = true);
  /** Set or clear #STRUCT_RNA_DEFINITION. */
  StructBuilder &rna_definition(bool value = true);
  /** Set or clear #STRUCT_NO_CONTEXT_WITHOUT_OWNER_ID. */
  StructBuilder &no_context_without_owner_id(bool value = true);
  StructBuilder &property_tags(Span<EnumPropertyItem> prop_tag_defines);

  StructBuilder &refine_func(const char *refine);
  /**
   * Return an allocated string for the RNA data-path:
   *
   * - Double quotes must be used for string access, e.g: `collection["%s"]`.
   * - Strings containing arbitrary characters must be escaped using #BLI_str_escape.
   *
   * Paths must be compatible with #RNA_path_resolve & related functions.
   */
  StructBuilder &path_func(const char *path);
  StructBuilder &path_func(StructPathFunc path);
  StructBuilder &idprops_func(const char *idproperties);
  /** Define the callback to access the struct's system IDProperty root. */
  StructBuilder &system_idprops_func(const char *system_idproperties);
  StructBuilder &register_funcs(const char *reg, const char *unreg, const char *instance);

  /** Function calling C function `call`, or a callback for registerable structs if null. */
  FunctionBuilder add_function(const char *identifier, const char *call = nullptr);
  FunctionBuilder add_function(const char *identifier, CallFunc call);
  FunctionBuilder add_function(UString identifier, const char *call = nullptr);
  FunctionBuilder add_function(UString identifier, CallFunc call);

  /** Change the identifier, and update the struct lookup map of `brna`. */
  StructBuilder &identifier(BlenderRNA &brna, const char *identifier);
  /**
   * Change the identifier, without updating the struct lookup map. Only used in one case when we
   * name the struct for the purpose of useful error messages.
   */
  StructBuilder &identifier(const char *identifier);
  StructBuilder &identifier(BlenderRNA &brna, UString identifier);
  StructBuilder &identifier(UString identifier);

  BoolPropertyBuilder add_bool(const char *identifier, PropertySubType subtype = PROP_NONE);
  IntPropertyBuilder add_int(const char *identifier, PropertySubType subtype = PROP_NONE);
  FloatPropertyBuilder add_float(const char *identifier, PropertySubType subtype = PROP_NONE);
  /**
   * Array of `length` items. Multi-dimensional arrays take a length per dimension, e.g. `{4, 4}`
   * for a matrix.
   */
  BoolArrayPropertyBuilder add_bool_array(const char *identifier,
                                          int length,
                                          PropertySubType subtype = PROP_NONE);
  BoolArrayPropertyBuilder add_bool_array(const char *identifier,
                                          Span<int> lengths,
                                          PropertySubType subtype = PROP_NONE);
  IntArrayPropertyBuilder add_int_array(const char *identifier,
                                        int length,
                                        PropertySubType subtype = PROP_NONE);
  IntArrayPropertyBuilder add_int_array(const char *identifier,
                                        Span<int> lengths,
                                        PropertySubType subtype = PROP_NONE);
  FloatArrayPropertyBuilder add_float_array(const char *identifier,
                                            int length,
                                            PropertySubType subtype = PROP_NONE);
  FloatArrayPropertyBuilder add_float_array(const char *identifier,
                                            Span<int> lengths,
                                            PropertySubType subtype = PROP_NONE);
  StringPropertyBuilder add_string(const char *identifier, PropertySubType subtype = PROP_NONE);
  EnumPropertyBuilder add_enum(const char *identifier, PropertySubType subtype = PROP_NONE);
  /** Same as #add_enum but sets #PROP_ENUM_FLAG before setting the default value. */
  EnumPropertyBuilder add_enum_flag(const char *identifier, PropertySubType subtype = PROP_NONE);
  PointerPropertyBuilder add_pointer(const char *identifier, PropertySubType subtype = PROP_NONE);
  CollectionPropertyBuilder add_collection(const char *identifier,
                                           PropertySubType subtype = PROP_NONE);
  /** Property with type known only at runtime, prefer the typed functions. */
  PropertyBuilder add_property(const char *identifier,
                               PropertyType type,
                               PropertySubType subtype = PROP_NONE);

  /** Variants taking an existing #UString identifier. */
  BoolPropertyBuilder add_bool(UString identifier, PropertySubType subtype = PROP_NONE);
  IntPropertyBuilder add_int(UString identifier, PropertySubType subtype = PROP_NONE);
  FloatPropertyBuilder add_float(UString identifier, PropertySubType subtype = PROP_NONE);
  BoolArrayPropertyBuilder add_bool_array(UString identifier,
                                          int length,
                                          PropertySubType subtype = PROP_NONE);
  BoolArrayPropertyBuilder add_bool_array(UString identifier,
                                          Span<int> lengths,
                                          PropertySubType subtype = PROP_NONE);
  IntArrayPropertyBuilder add_int_array(UString identifier,
                                        int length,
                                        PropertySubType subtype = PROP_NONE);
  IntArrayPropertyBuilder add_int_array(UString identifier,
                                        Span<int> lengths,
                                        PropertySubType subtype = PROP_NONE);
  FloatArrayPropertyBuilder add_float_array(UString identifier,
                                            int length,
                                            PropertySubType subtype = PROP_NONE);
  FloatArrayPropertyBuilder add_float_array(UString identifier,
                                            Span<int> lengths,
                                            PropertySubType subtype = PROP_NONE);
  StringPropertyBuilder add_string(UString identifier, PropertySubType subtype = PROP_NONE);
  EnumPropertyBuilder add_enum(UString identifier, PropertySubType subtype = PROP_NONE);
  EnumPropertyBuilder add_enum_flag(UString identifier, PropertySubType subtype = PROP_NONE);
  PointerPropertyBuilder add_pointer(UString identifier, PropertySubType subtype = PROP_NONE);
  CollectionPropertyBuilder add_collection(UString identifier,
                                           PropertySubType subtype = PROP_NONE);
  PropertyBuilder add_property(UString identifier,
                               PropertyType type,
                               PropertySubType subtype = PROP_NONE);
};

/** Define a new struct, inheriting from struct `from` if not null. */
StructBuilder add_struct(BlenderRNA *brna, const char *identifier, const char *from = nullptr);
StructBuilder add_struct(BlenderRNA *brna, const char *identifier, StructRNA *from);
StructBuilder add_struct(BlenderRNA *brna, UString identifier, const char *from = nullptr);
StructBuilder add_struct(BlenderRNA *brna, UString identifier, StructRNA *from);

/** \} */

/* -------------------------------------------------------------------- */
/** \name Function
 * \{ */

class FunctionBuilder {
 private:
  FunctionRNA *func_ = nullptr;

  FunctionBuilder &flag(FunctionFlag flag);

 public:
  FunctionBuilder() = default;
  FunctionBuilder(FunctionRNA *func) : func_(func) {}

  operator FunctionRNA *() const
  {
    return func_;
  }

  FunctionBuilder &description(const char *description);
  /** Pass a #ReportList argument to the C function (#FUNC_USE_REPORTS). */
  FunctionBuilder &use_reports();
  /** Pass the owner ID argument to the C function (#FUNC_USE_SELF_ID). */
  FunctionBuilder &use_self_id();
  /** Pass a #bContext argument to the C function (#FUNC_USE_CONTEXT). */
  FunctionBuilder &use_context();
  /** Pass a #Main argument to the C function (#FUNC_USE_MAIN). */
  FunctionBuilder &use_main();
  /** Don't pass the struct it's called on, for static and class functions (#FUNC_NO_SELF). */
  FunctionBuilder &no_self();
  /** Pass the RNA type instead of the struct, for class functions (#FUNC_USE_SELF_TYPE). */
  FunctionBuilder &use_self_type();
  /** Pass the struct as #PointerRNA instead of its DNA pointer (#FUNC_SELF_AS_RNA). */
  FunctionBuilder &self_as_rna();
  /** Function of a registerable class, implemented in Python (#FUNC_REGISTER). */
  FunctionBuilder &registerable();
  /** Like #registerable, but subclasses don't have to implement it (#FUNC_REGISTER_OPTIONAL). */
  FunctionBuilder &registerable_optional();
  /** Allow the Python implementation to write to data-blocks (#FUNC_ALLOW_WRITE). */
  FunctionBuilder &allow_write();

  BoolPropertyBuilder add_bool(const char *identifier, PropertySubType subtype = PROP_NONE);
  IntPropertyBuilder add_int(const char *identifier, PropertySubType subtype = PROP_NONE);
  FloatPropertyBuilder add_float(const char *identifier, PropertySubType subtype = PROP_NONE);
  /** See #StructBuilder::add_bool_array. */
  BoolArrayPropertyBuilder add_bool_array(const char *identifier,
                                          int length,
                                          PropertySubType subtype = PROP_NONE);
  BoolArrayPropertyBuilder add_bool_array(const char *identifier,
                                          Span<int> lengths,
                                          PropertySubType subtype = PROP_NONE);
  IntArrayPropertyBuilder add_int_array(const char *identifier,
                                        int length,
                                        PropertySubType subtype = PROP_NONE);
  IntArrayPropertyBuilder add_int_array(const char *identifier,
                                        Span<int> lengths,
                                        PropertySubType subtype = PROP_NONE);
  FloatArrayPropertyBuilder add_float_array(const char *identifier,
                                            int length,
                                            PropertySubType subtype = PROP_NONE);
  FloatArrayPropertyBuilder add_float_array(const char *identifier,
                                            Span<int> lengths,
                                            PropertySubType subtype = PROP_NONE);
  StringPropertyBuilder add_string(const char *identifier, PropertySubType subtype = PROP_NONE);
  EnumPropertyBuilder add_enum(const char *identifier, PropertySubType subtype = PROP_NONE);
  /** Same as #add_enum but sets #PROP_ENUM_FLAG before setting the default value. */
  EnumPropertyBuilder add_enum_flag(const char *identifier, PropertySubType subtype = PROP_NONE);
  PointerPropertyBuilder add_pointer(const char *identifier, PropertySubType subtype = PROP_NONE);
  CollectionPropertyBuilder add_collection(const char *identifier,
                                           PropertySubType subtype = PROP_NONE);
  /** Property with type known only at runtime, prefer the typed functions. */
  PropertyBuilder add_property(const char *identifier,
                               PropertyType type,
                               PropertySubType subtype = PROP_NONE);

  /** Variants taking an existing #UString identifier. */
  BoolPropertyBuilder add_bool(UString identifier, PropertySubType subtype = PROP_NONE);
  IntPropertyBuilder add_int(UString identifier, PropertySubType subtype = PROP_NONE);
  FloatPropertyBuilder add_float(UString identifier, PropertySubType subtype = PROP_NONE);
  BoolArrayPropertyBuilder add_bool_array(UString identifier,
                                          int length,
                                          PropertySubType subtype = PROP_NONE);
  BoolArrayPropertyBuilder add_bool_array(UString identifier,
                                          Span<int> lengths,
                                          PropertySubType subtype = PROP_NONE);
  IntArrayPropertyBuilder add_int_array(UString identifier,
                                        int length,
                                        PropertySubType subtype = PROP_NONE);
  IntArrayPropertyBuilder add_int_array(UString identifier,
                                        Span<int> lengths,
                                        PropertySubType subtype = PROP_NONE);
  FloatArrayPropertyBuilder add_float_array(UString identifier,
                                            int length,
                                            PropertySubType subtype = PROP_NONE);
  FloatArrayPropertyBuilder add_float_array(UString identifier,
                                            Span<int> lengths,
                                            PropertySubType subtype = PROP_NONE);
  StringPropertyBuilder add_string(UString identifier, PropertySubType subtype = PROP_NONE);
  EnumPropertyBuilder add_enum(UString identifier, PropertySubType subtype = PROP_NONE);
  EnumPropertyBuilder add_enum_flag(UString identifier, PropertySubType subtype = PROP_NONE);
  PointerPropertyBuilder add_pointer(UString identifier, PropertySubType subtype = PROP_NONE);
  CollectionPropertyBuilder add_collection(UString identifier,
                                           PropertySubType subtype = PROP_NONE);
  PropertyBuilder add_property(UString identifier,
                               PropertyType type,
                               PropertySubType subtype = PROP_NONE);
};

/** \} */

/* -------------------------------------------------------------------- */
/** \name Property
 *
 * Methods shared by all property types.
 * \{ */

template<typename Self> class BoolPropertyBuilderBase;
template<typename Self> class IntPropertyBuilderBase;
template<typename Self> class FloatPropertyBuilderBase;

template<typename Self> class PropertyBuilderBase {
 private:
  friend Self;
  friend BoolPropertyBuilderBase<Self>;
  friend IntPropertyBuilderBase<Self>;
  friend FloatPropertyBuilderBase<Self>;

  PropertyBuilderBase(StructRNA *srna, FunctionRNA *func, PropertyRNA *prop)
      : srna_(srna), func_(func), prop_(prop)
  {
  }

 protected:
  /** Owner, one of these is null depending on if this is a struct property or function
   * parameter. */
  StructRNA *srna_;
  FunctionRNA *func_;
  PropertyRNA *prop_;

  Self &self()
  {
    return static_cast<Self &>(*this);
  }

  /* Implementation of the named setters. */
  Self &flag(PropertyFlag flag);
  Self &clear_flag(PropertyFlag flag);
  Self &override_flag(PropertyOverrideFlag flag);
  Self &clear_override_flag(PropertyOverrideFlag flag);
  Self &parameter_flag(ParameterFlag flag);

 public:
  operator PropertyRNA *() const
  {
    return prop_;
  }

  Self &subtype(PropertySubType subtype);

  Self &label(const char *label);
  Self &description(const char *description);
  Self &translation_context(const char *context);
  Self &icon(int icon, int consecutive = 0);

  /** Set or clear #PROP_EDITABLE. */
  Self &editable(bool value = true);
  /** Set or clear #PROP_ANIMATABLE. */
  Self &animatable(bool value = true);
  /** Set or clear #PROP_HIDDEN. */
  Self &hidden(bool value = true);
  /** Set or clear #PROP_SKIP_SAVE. */
  Self &skip_save(bool value = true);
  /** Set or clear #PROP_NO_DEG_UPDATE. */
  Self &no_deg_update(bool value = true);
  /** Set or clear #PROP_CONTEXT_UPDATE. */
  Self &context_update(bool value = true);
  /** Set or clear #PROP_DEG_SYNC_ONLY. */
  Self &deg_sync_only(bool value = true);
  /** Set or clear #PROP_SKIP_PRESET. */
  Self &skip_preset(bool value = true);
  /** Set or clear #PROP_LIB_EXCEPTION. */
  Self &library_editable(bool value = true);
  /** Set or clear #PROP_IDPROPERTY. */
  Self &idproperty(bool value = true);
  /** Set or clear #PROP_FORCE_GEOMETRY_EVAL. */
  Self &force_geometry_eval(bool value = true);
  /** Set or clear #PROP_FORCE_UNDO. */
  Self &force_undo(bool value = true);
  /** Property of a registerable class, defined in Python (#PROP_REGISTER). */
  Self &registerable();
  /** Like #registerable, but subclasses don't have to define it (#PROP_REGISTER_OPTIONAL). */
  Self &registerable_optional();

  /** Set or clear #PROPOVERRIDE_OVERRIDABLE_LIBRARY. */
  Self &overridable_library(bool value = true);
  /** Set or clear #PROPOVERRIDE_NO_COMPARISON. */
  Self &override_no_comparison(bool value = true);
  /** Set or clear #PROPOVERRIDE_IGNORE. */
  Self &override_ignore(bool value = true);

  /** Function parameter that must be passed (#PARM_REQUIRED). */
  Self &required();
  /** Function return value (#PARM_OUTPUT). */
  Self &output();
  /**
   * Parameter that Python implementations of registerable functions may omit
   * (#PARM_PYFUNC_REGISTER_OPTIONAL).
   */
  Self &pyfunc_register_optional();

  /**
   * Add the property-tags passed as \a tags (if valid).
   *
   * \note Multiple tags can be set by passing them within \a tags (using bit-flags).
   * \note Doesn't do any type-checking with the tags defined in the parent #StructRNA
   * of the property. This should be done before (e.g. see #WM_operatortype_prop_tag).
   */
  Self &tags(int tags);
  Self &path_template_type(PropertyPathTemplateType path_template_type);
  /**
   * Mark a property as deprecated.
   *
   * See #DeprecatedRNA for details.
   *
   * \note The version values represent major, minor versions (sub-version isn't supported).
   * Compatible with #Main::versionfile (e.g. `502` for `v5.2`).
   */
  Self &deprecated(const char *note, short version, short removal_version);
  /**
   * In some cases showing properties in the outliner crashes.
   * It's a bug that occurs when accessing a value re-allocates
   * memory which may already be referenced by other RNA.
   * See: #145877.
   */
  Self &hide_from_ui_workaround();

  /** Call `func` and send notifier `noteflag` when the property changes. */
  Self &update(int noteflag, const char *func);
  Self &update(const char *func);
  Self &update(int noteflag);
  Self &update(RNAPropertyUpdateFunc func);
  Self &update(int noteflag, RNAPropertyUpdateFunc func);
  /** Also sets #PROP_CONTEXT_PROPERTY_UPDATE. */
  Self &update(RNAPropertyUpdateFuncWithContextAndProperty func);
  Self &editable_func(const char *editable);
  Self &ui_name_func(const char *name_func);
  Self &ui_description_func(const char *description_func);
  /**
   * Set custom callbacks for override operations handling.
   *
   * \note \a diff callback will also be used by RNA comparison/equality functions.
   */
  Self &override_funcs(const char *diff, const char *store, const char *apply);

  /** C return value only! multiple RNA returns can be done with #function_output. */
  Self &function_return();
  /** Use as output of the function, for functions with multiple outputs. */
  Self &function_output();

  /** Data owned by the Python API. */
  Self &py_data(void *py_data);
};

/** Builder for any property type, for code handling properties generically. */
class PropertyBuilder : public PropertyBuilderBase<PropertyBuilder> {
 public:
  PropertyBuilder(StructRNA *srna, FunctionRNA *func, PropertyRNA *prop)
      : PropertyBuilderBase(srna, func, prop)
  {
  }
  /** Builder for existing property, without owner. */
  PropertyBuilder(PropertyRNA *prop) : PropertyBuilderBase(nullptr, nullptr, prop) {}
};

/** \} */

/* -------------------------------------------------------------------- */
/** \name Property Types
 *
 * `sdna(member)` maps to a member of the DNA struct of the owner struct,
 * `sdna_struct(structname, member)` to a member of another DNA struct.
 *
 * `funcs` taking function pointers define callbacks for runtime-defined properties (mainly for
 * Operators, and from the Python `bpy.props` API).
 *
 * These expect 'extended' versions of the callbacks, with both the StructRNA owner and the
 * PropertyRNA as first arguments.
 *
 * The 'Transform' ones allow to add a transform step (applied after getting, or before setting the
 * value), which only modifies the value, but does not handle actual storage. Currently only used
 * by `bpy`, more details in the documentation of #BPyPropStore.
 * \{ */

/**
 * Methods shared by #BoolPropertyBuilder and #BoolArrayPropertyBuilder.
 */
template<typename Self> class BoolPropertyBuilderBase : public PropertyBuilderBase<Self> {
 private:
  friend Self;

  BoolPropertyBuilderBase(StructRNA *srna, FunctionRNA *func, PropertyRNA *prop)
      : PropertyBuilderBase<Self>(srna, func, prop)
  {
  }

 protected:
  using PropertyBuilderBase<Self>::prop_;
  using PropertyBuilderBase<Self>::self;
  using PropertyBuilderBase<Self>::flag;
  using PropertyBuilderBase<Self>::clear_flag;

 public:
  Self &funcs(const char *get, const char *set = nullptr);
  Self &default_func(const char *get_default);
};

class BoolPropertyBuilder : public BoolPropertyBuilderBase<BoolPropertyBuilder> {
 public:
  BoolPropertyBuilder(StructRNA *srna, FunctionRNA *func, PropertyRNA *prop)
      : BoolPropertyBuilderBase(srna, func, prop)
  {
  }
  /** Builder for existing property, without owner. */
  BoolPropertyBuilder(PropertyRNA *prop);

  /** Define a boolean property controlling one or more bitflags in the DNA member. */
  BoolPropertyBuilder &sdna(const char *member, int64_t booleanbit = 0);
  BoolPropertyBuilder &sdna_struct(const char *structname,
                                   const char *member,
                                   int64_t booleanbit = 0);
  /** Map to DNA member with inverted value. */
  BoolPropertyBuilder &sdna_negative(const char *member, int64_t booleanbit = 0);
  BoolPropertyBuilder &sdna_negative_struct(const char *structname,
                                            const char *member,
                                            int64_t booleanbit = 0);

  BoolPropertyBuilder &default_value(bool value);

  using BoolPropertyBuilderBase::funcs;
  BoolPropertyBuilder &funcs(BooleanPropertyGetFunc get,
                             BooleanPropertySetFunc set = nullptr,
                             BooleanPropertyGetTransformFunc get_transform = nullptr,
                             BooleanPropertySetTransformFunc set_transform = nullptr);
};

class BoolArrayPropertyBuilder : public BoolPropertyBuilderBase<BoolArrayPropertyBuilder> {
 public:
  BoolArrayPropertyBuilder(StructRNA *srna, FunctionRNA *func, PropertyRNA *prop)
      : BoolPropertyBuilderBase(srna, func, prop)
  {
  }
  /** Builder for existing property, without owner. */
  BoolArrayPropertyBuilder(PropertyRNA *prop);

  /**
   * Define a boolean property controlling one or more bitflags in the DNA member.
   *
   * \note The wrapped DNA member must be an array of integers. Do not confuse it with defining a
   * RNA boolean array property using a single DNA member as a bitset (use #sdna_bitset for this).
   */
  BoolArrayPropertyBuilder &sdna(const char *member, int64_t booleanbit = 0);
  BoolArrayPropertyBuilder &sdna_struct(const char *structname,
                                        const char *member,
                                        int64_t booleanbit = 0);
  /**
   * Used to define an array of boolean values using a single int/char/etc. member of a DNA struct
   * (aka 'bitset array').
   *
   * The #booleanbit value should strictly have a single bit enabled (so typically come from a
   * bit-shift expression like `1 << 0`), and be strictly positive (i.e. the left-most bit in the
   * valid range should not be used). Multi-bit values are not valid. It will be used as first bit
   * for the `0`-indexed item of the array.
   *
   * The maximum array length depends on the type of the DNA member, and the #booleanbit value. The
   * left-most bit is not usable (because bit-shift operations over signed negative values are
   * typically 'arithmetic', and not 'bitwise', in C++). So e.g. `31` for an `int32_t` with a
   * `booleanbit` value of `1 << 0`, and so on.
   */
  BoolArrayPropertyBuilder &sdna_bitset(const char *member, int64_t booleanbit);

  /**
   * Array with a length that can change (#PROP_DYNAMIC). The array length given when adding the
   * property is used when the actual length is unknown, and properties get the actual length
   * from function `getlength`.
   */
  BoolArrayPropertyBuilder &dynamic(const char *getlength = nullptr);

  /** Default for all items. */
  BoolArrayPropertyBuilder &default_value(bool value);
  BoolArrayPropertyBuilder &default_value(Span<bool> values);

  using BoolPropertyBuilderBase::funcs;
  BoolArrayPropertyBuilder &funcs(BooleanArrayPropertyGetFunc get,
                                  BooleanArrayPropertySetFunc set = nullptr,
                                  BooleanArrayPropertyGetTransformFunc get_transform = nullptr,
                                  BooleanArrayPropertySetTransformFunc set_transform = nullptr);
  /** Function checking if an individual item is editable. */
  BoolArrayPropertyBuilder &editable_item_func(const char *editable);
};

/**
 * Methods shared by #IntPropertyBuilder and #IntArrayPropertyBuilder.
 */
template<typename Self> class IntPropertyBuilderBase : public PropertyBuilderBase<Self> {
 private:
  friend Self;

  IntPropertyBuilderBase(StructRNA *srna, FunctionRNA *func, PropertyRNA *prop)
      : PropertyBuilderBase<Self>(srna, func, prop)
  {
  }

 protected:
  using PropertyBuilderBase<Self>::prop_;
  using PropertyBuilderBase<Self>::self;
  using PropertyBuilderBase<Self>::flag;
  using PropertyBuilderBase<Self>::clear_flag;

 public:
  /** Hard range, also sets the soft range. */
  Self &range(int min, int max);
  /** Soft range for UI editing. */
  Self &soft_range(int min, int max);
  /**
   * Used as the value to increase/decrease when clicking on number buttons,
   * as well as scaling mouse input for click-dragging number buttons.
   */
  Self &step(int step);
  Self &scale_type(PropertyScaleType scale_type);

  Self &funcs(const char *get, const char *set = nullptr, const char *range = nullptr);
  Self &default_func(const char *get_default);

  /** Set or clear #PROP_PROPORTIONAL. */
  Self &proportional(bool value = true);
  /** Set or clear #PROP_TEXTEDIT_UPDATE. */
  Self &textedit_update(bool value = true);
};

class IntPropertyBuilder : public IntPropertyBuilderBase<IntPropertyBuilder> {
 public:
  IntPropertyBuilder(StructRNA *srna, FunctionRNA *func, PropertyRNA *prop)
      : IntPropertyBuilderBase(srna, func, prop)
  {
  }
  /** Builder for existing property, without owner. */
  IntPropertyBuilder(PropertyRNA *prop);

  IntPropertyBuilder &sdna(const char *member);
  IntPropertyBuilder &sdna_struct(const char *structname, const char *member);

  IntPropertyBuilder &default_value(int value);

  using IntPropertyBuilderBase::funcs;
  IntPropertyBuilder &funcs(IntPropertyGetFunc get,
                            IntPropertySetFunc set = nullptr,
                            IntPropertyRangeFunc range = nullptr,
                            IntPropertyGetTransformFunc get_transform = nullptr,
                            IntPropertySetTransformFunc set_transform = nullptr);
};

class IntArrayPropertyBuilder : public IntPropertyBuilderBase<IntArrayPropertyBuilder> {
 public:
  IntArrayPropertyBuilder(StructRNA *srna, FunctionRNA *func, PropertyRNA *prop)
      : IntPropertyBuilderBase(srna, func, prop)
  {
  }
  /** Builder for existing property, without owner. */
  IntArrayPropertyBuilder(PropertyRNA *prop);

  /**
   * Map to DNA member. An array member may be longer than the property. A non-array member is
   * mapped to consecutive members of the same type, like `x`, `y` and `z`.
   */
  IntArrayPropertyBuilder &sdna(const char *member);
  IntArrayPropertyBuilder &sdna_struct(const char *structname, const char *member);

  /** See #BoolArrayPropertyBuilder::dynamic. */
  IntArrayPropertyBuilder &dynamic(const char *getlength = nullptr);
  /**
   * Give Python a copy of the values instead of a reference to the property, for values computed
   * on access (#PROP_THICK_WRAP).
   */
  IntArrayPropertyBuilder &py_copy();

  /** Default for all items. */
  IntArrayPropertyBuilder &default_value(int value);
  IntArrayPropertyBuilder &default_value(Span<int> values);
  template<int Size> IntArrayPropertyBuilder &default_value(const VecBase<int, Size> &value)
  {
    return default_value(Span<int>(&value[0], Size));
  }

  using IntPropertyBuilderBase::funcs;
  IntArrayPropertyBuilder &funcs(IntArrayPropertyGetFunc get,
                                 IntArrayPropertySetFunc set = nullptr,
                                 IntPropertyRangeFunc range = nullptr,
                                 IntArrayPropertyGetTransformFunc get_transform = nullptr,
                                 IntArrayPropertySetTransformFunc set_transform = nullptr);
  /** Function checking if an individual item is editable. */
  IntArrayPropertyBuilder &editable_item_func(const char *editable);
};

/**
 * Methods shared by #FloatPropertyBuilder and #FloatArrayPropertyBuilder.
 */
template<typename Self> class FloatPropertyBuilderBase : public PropertyBuilderBase<Self> {
 private:
  friend Self;

  FloatPropertyBuilderBase(StructRNA *srna, FunctionRNA *func, PropertyRNA *prop)
      : PropertyBuilderBase<Self>(srna, func, prop)
  {
  }

 protected:
  using PropertyBuilderBase<Self>::prop_;
  using PropertyBuilderBase<Self>::self;
  using PropertyBuilderBase<Self>::flag;
  using PropertyBuilderBase<Self>::clear_flag;

 public:
  /** Hard range, also sets the soft range. */
  Self &range(float min, float max);
  /** Soft range for UI editing. */
  Self &soft_range(float min, float max);
  /**
   * Used as the value to increase/decrease when clicking on number buttons,
   * as well as scaling mouse input for click-dragging number buttons.
   * This is (step * #UI_PRECISION_FLOAT_SCALE), why? - nobody knows.
   */
  Self &step(float step);
  /**
   * The number of zeros to show
   * (as a whole number - common range is 1 - 6), see #UI_PRECISION_FLOAT_MAX.
   */
  Self &precision(int precision);
  Self &scale_type(PropertyScaleType scale_type);

  Self &funcs(const char *get,
              const char *set = nullptr,
              const char *range = nullptr,
              const char *precision = nullptr);
  Self &default_func(const char *get_default);

  /** Set or clear #PROP_PROPORTIONAL. */
  Self &proportional(bool value = true);
  /** Set or clear #PROP_TEXTEDIT_UPDATE. */
  Self &textedit_update(bool value = true);
};

class FloatPropertyBuilder : public FloatPropertyBuilderBase<FloatPropertyBuilder> {
 public:
  FloatPropertyBuilder(StructRNA *srna, FunctionRNA *func, PropertyRNA *prop)
      : FloatPropertyBuilderBase(srna, func, prop)
  {
  }
  /** Builder for existing property, without owner. */
  FloatPropertyBuilder(PropertyRNA *prop);

  FloatPropertyBuilder &sdna(const char *member);
  FloatPropertyBuilder &sdna_struct(const char *structname, const char *member);

  FloatPropertyBuilder &default_value(float value);

  using FloatPropertyBuilderBase::funcs;
  FloatPropertyBuilder &funcs(FloatPropertyGetFunc get,
                              FloatPropertySetFunc set = nullptr,
                              FloatPropertyRangeFunc range = nullptr,
                              FloatPropertyGetTransformFunc get_transform = nullptr,
                              FloatPropertySetTransformFunc set_transform = nullptr);
};

class FloatArrayPropertyBuilder : public FloatPropertyBuilderBase<FloatArrayPropertyBuilder> {
 public:
  FloatArrayPropertyBuilder(StructRNA *srna, FunctionRNA *func, PropertyRNA *prop)
      : FloatPropertyBuilderBase(srna, func, prop)
  {
  }
  /** Builder for existing property, without owner. */
  FloatArrayPropertyBuilder(PropertyRNA *prop);

  /** See #IntArrayPropertyBuilder::sdna. */
  FloatArrayPropertyBuilder &sdna(const char *member);
  FloatArrayPropertyBuilder &sdna_struct(const char *structname, const char *member);

  /** See #BoolArrayPropertyBuilder::dynamic. */
  FloatArrayPropertyBuilder &dynamic(const char *getlength = nullptr);
  /** See #IntArrayPropertyBuilder::py_copy. */
  FloatArrayPropertyBuilder &py_copy();

  /** Default for all items. */
  FloatArrayPropertyBuilder &default_value(float value);
  FloatArrayPropertyBuilder &default_value(Span<float> values);
  template<int Size> FloatArrayPropertyBuilder &default_value(const VecBase<float, Size> &value)
  {
    return default_value(Span<float>(&value[0], Size));
  }

  using FloatPropertyBuilderBase::funcs;
  FloatArrayPropertyBuilder &funcs(FloatArrayPropertyGetFunc get,
                                   FloatArrayPropertySetFunc set = nullptr,
                                   FloatPropertyRangeFunc range = nullptr,
                                   FloatArrayPropertyGetTransformFunc get_transform = nullptr,
                                   FloatArrayPropertySetTransformFunc set_transform = nullptr);
  /** Function checking if an individual item is editable. */
  FloatArrayPropertyBuilder &editable_item_func(const char *editable);
};

class StringPropertyBuilder : public PropertyBuilderBase<StringPropertyBuilder> {
 public:
  StringPropertyBuilder(StructRNA *srna, FunctionRNA *func, PropertyRNA *prop)
      : PropertyBuilderBase(srna, func, prop)
  {
  }
  /** Builder for existing property, without owner. */
  StringPropertyBuilder(PropertyRNA *prop);

  StringPropertyBuilder &sdna(const char *member);
  StringPropertyBuilder &sdna_struct(const char *structname, const char *member);

  /** Maximum length including null terminator. */
  StringPropertyBuilder &maxlength(int maxlength);
  /**
   * Store a function parameter in a buffer of `maxlength`, instead of a pointer to the string
   * (#PROP_THICK_WRAP). Used for strings written by the function.
   */
  StringPropertyBuilder &buffer(int maxlength);
  /** Function output allocated by the function, and freed after the call (#PROP_DYNAMIC). */
  StringPropertyBuilder &allocated();
  /** No default if `value` is null. */
  StringPropertyBuilder &default_value(const char *value);

  /**
   * Define the struct's String property used to retrieve the name of a PointerRNA of that type.
   * Used e.g. in several UI widget displaying content of RNA collections.
   *
   * \param allow_replace: If true, allow replacing an already defined struct name property.
   */
  StringPropertyBuilder &name_property(bool allow_replace = false);

  StringPropertyBuilder &funcs(const char *get,
                               const char *length = nullptr,
                               const char *set = nullptr);
  StringPropertyBuilder &search_func(const char *search, eStringPropertySearchFlag search_flag);
  StringPropertyBuilder &filepath_filter_func(const char *filter);
  StringPropertyBuilder &default_func(const char *get_default);

  StringPropertyBuilder &funcs(StringPropertyGetFunc get,
                               StringPropertyLengthFunc length = nullptr,
                               StringPropertySetFunc set = nullptr,
                               StringPropertyGetTransformFunc get_transform = nullptr,
                               StringPropertySetTransformFunc set_transform = nullptr);
  StringPropertyBuilder &search_func(StringPropertySearchFunc search,
                                     eStringPropertySearchFlag search_flag);

  /** Set or clear #PROP_NEVER_NULL. */
  StringPropertyBuilder &never_null(bool value = true);
  /** Set or clear #PROP_NEVER_UNLINK. */
  StringPropertyBuilder &never_unlink(bool value = true);
  /** Set or clear #PROP_PATH_OUTPUT. */
  StringPropertyBuilder &path_output(bool value = true);
  /** Set or clear #PROP_PATH_SUPPORTS_BLEND_RELATIVE. */
  StringPropertyBuilder &path_supports_blend_relative(bool value = true);
  /** Set or clear #PROP_PATH_SUPPORTS_TEMPLATES. */
  StringPropertyBuilder &path_supports_templates(bool value = true);
  /** Set or clear #PROP_TEXTEDIT_UPDATE. */
  StringPropertyBuilder &textedit_update(bool value = true);
};

class EnumPropertyBuilder : public PropertyBuilderBase<EnumPropertyBuilder> {
 public:
  EnumPropertyBuilder(StructRNA *srna, FunctionRNA *func, PropertyRNA *prop)
      : PropertyBuilderBase(srna, func, prop)
  {
  }
  /** Builder for existing property, without owner. */
  EnumPropertyBuilder(PropertyRNA *prop);

  /**
   * Define a regular, non-bitflags-aware enum property.
   *
   * The key aspect of using this call is that when setting the property, the whole underlying DNA
   * property will be overwritten.
   *
   * This should typically be used for:
   *   - Non-bitflags enums.
   *   - Bitflags enums using a callback function to define their items.
   *
   * \note This behavior is the only one available for runtime-defined enum properties. C++-defined
   * runtime properties can work around this limitation by defining their own setter to handle the
   * bitmasking.
   *
   * \note This is not related to the #PROP_ENUM_FLAG property option.
   */
  EnumPropertyBuilder &sdna(const char *member);
  EnumPropertyBuilder &sdna_struct(const char *structname, const char *member);
  /**
   * Define a bitflags-aware enum property.
   *
   * The key aspect of using this call is that when setting the property, a bitmask is used to
   * avoid overwriting unrelated bits in the underlying DNA property.
   *
   * The bitmask is computed from the values defined in the static 'items' array defined by
   * #items, so it won't be valid in case an `items` callback function is defined, that may use
   * bitflags outside of that statically computed bitmask.
   *
   * This should typically be used for bitflags enums. It is especially critical when several
   * bitflags enums and/or bitflag booleans (defined with #BoolPropertyBuilder::sdna or
   * #BoolPropertyBuilder::sdna_negative) share the same DNA variable. Otherwise, setting one
   * RNA property may affect unrelated bitflags.
   *
   * \note This is not related to the #PROP_ENUM_FLAG property option.
   */
  EnumPropertyBuilder &sdna_bitflag(const char *member);

  /** \warning take care not to reference stack memory as the reference to `items` is held. */
  EnumPropertyBuilder &items(Span<EnumPropertyItem> items);
  EnumPropertyBuilder &native_type(const char *native_enum_type);
  EnumPropertyBuilder &default_value(int value);

  EnumPropertyBuilder &funcs(const char *get,
                             const char *set = nullptr,
                             const char *item = nullptr);
  EnumPropertyBuilder &default_func(const char *get_default);

  EnumPropertyBuilder &funcs(EnumPropertyGetFunc get,
                             EnumPropertySetFunc set = nullptr,
                             EnumPropertyItemFunc item = nullptr,
                             EnumPropertyGetTransformFunc get_transform = nullptr,
                             EnumPropertySetTransformFunc set_transform = nullptr);
  /** Function returning the items, for items depending on the context. */
  EnumPropertyBuilder &items_func(EnumPropertyItemFunc item);

  /** Set or clear #PROP_ENUM_NO_TRANSLATE. */
  EnumPropertyBuilder &enum_no_translate(bool value = true);
  /** Set or clear #PROP_ENUM_NO_CONTEXT. */
  EnumPropertyBuilder &enum_no_context(bool value = true);
};

class PointerPropertyBuilder : public PropertyBuilderBase<PointerPropertyBuilder> {
 public:
  PointerPropertyBuilder(StructRNA *srna, FunctionRNA *func, PropertyRNA *prop)
      : PropertyBuilderBase(srna, func, prop)
  {
  }
  /** Builder for existing property, without owner. */
  PointerPropertyBuilder(PropertyRNA *prop);

  PointerPropertyBuilder &sdna(const char *member);
  PointerPropertyBuilder &sdna_struct(const char *structname, const char *member);

  /** Type of the struct pointed to. */
  PointerPropertyBuilder &struct_type(const char *type);
  /** Struct to define functions and properties of the property itself. */
  PointerPropertyBuilder &srna(const char *type);

  PointerPropertyBuilder &funcs(const char *get,
                                const char *set = nullptr,
                                const char *type_fn = nullptr,
                                const char *poll = nullptr);

  /** Also makes ID pointers editable. */
  PointerPropertyBuilder &struct_type(StructRNA *type);
  PointerPropertyBuilder &funcs(PointerPropertyGetFunc get,
                                PointerPropertySetFunc set = nullptr,
                                PointerPropertyTypeFunc type_fn = nullptr);
  /** Default ID, by #ID.session_uid. */
  PointerPropertyBuilder &default_session_uid(uint32_t id_session_uid);
  /** TODO: Comment. */
  PointerPropertyBuilder &default_struct_func(std::function<void *()> create_default_fn);
  /** Poll function filtering the IDs that can be assigned, for Python properties. */
  PointerPropertyBuilder &poll(const void *func);

  /** Set or clear #PROP_NEVER_NULL. */
  PointerPropertyBuilder &never_null(bool value = true);
  /** Set or clear #PROP_NEVER_UNLINK. */
  PointerPropertyBuilder &never_unlink(bool value = true);
  /** Set or clear #PROP_PTR_NO_OWNERSHIP. */
  PointerPropertyBuilder &no_ownership(bool value = true);
  /** Set or clear #PROP_ID_SELF_CHECK. */
  PointerPropertyBuilder &id_self_check(bool value = true);
  /** Set or clear #PROP_ID_REFCOUNT. */
  PointerPropertyBuilder &id_refcount(bool value = true);
  /**
   * Use #PointerRNA instead of the DNA pointer for a function parameter or return value
   * (#PARM_RNAPTR). Parameters get a copy of the caller's #PointerRNA.
   */
  PointerPropertyBuilder &rna_pointer();
  /**
   * Like #rna_pointer, but pass the caller's #PointerRNA, so the function can invalidate it when
   * removing the data.
   */
  PointerPropertyBuilder &rna_pointer_ref();
};

class CollectionPropertyBuilder : public PropertyBuilderBase<CollectionPropertyBuilder> {
 public:
  CollectionPropertyBuilder(StructRNA *srna, FunctionRNA *func, PropertyRNA *prop)
      : PropertyBuilderBase(srna, func, prop)
  {
  }
  /** Builder for existing property, without owner. */
  CollectionPropertyBuilder(PropertyRNA *prop);

  /** Map to a DNA ListBase, or array with its length in DNA member `length_member`. */
  CollectionPropertyBuilder &sdna(const char *member, const char *length_member = nullptr);

  /** Type of the items. */
  CollectionPropertyBuilder &struct_type(const char *type);
  /** Struct to define functions and properties of the collection itself, like `new()`. */
  CollectionPropertyBuilder &srna(const char *type);

  CollectionPropertyBuilder &funcs(const char *begin,
                                   const char *next,
                                   const char *end,
                                   const char *get,
                                   const char *length = nullptr,
                                   const char *lookupint = nullptr,
                                   const char *lookupstring = nullptr,
                                   const char *assignint = nullptr);

  CollectionPropertyBuilder &struct_type(StructRNA *type);

  /** Set or clear #PROP_NEVER_NULL. */
  CollectionPropertyBuilder &never_null(bool value = true);
  /** Set or clear #PROP_PTR_NO_OWNERSHIP. */
  CollectionPropertyBuilder &no_ownership(bool value = true);
  /** Set or clear #PROPOVERRIDE_LIBRARY_INSERTION. */
  CollectionPropertyBuilder &override_library_insertion(bool value = true);
  /** Set or clear #PROPOVERRIDE_NO_PROP_NAME. */
  CollectionPropertyBuilder &override_no_prop_name(bool value = true);
};

/** \} */

}  // namespace blender::rna
