/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "BLI_map.hh"
#include "BLI_ustring.hh"
#include "BLI_vector_set.hh"

#include "DNA_listBase.h"

#include "RNA_access.hh"
#include "RNA_define.hh"
#include "RNA_types.hh"

namespace blender {

struct BlenderRNA;
struct CollectionPropertyIterator;
struct ContainerRNA;
struct FunctionRNA;
struct IDOverrideLibrary;
struct IDOverrideLibraryPropertyOperation;
struct IDProperty;
struct Main;
struct PointerRNA;
struct PropertyRNA;
struct ReportList;
struct Scene;
struct StructRNA;
struct bContext;

/** Internal Property flags WARNING! 16bits only! */
enum PropertyFlagIntern : int16_t {
  PROP_INTERN_BUILTIN = (1 << 0),
  PROP_INTERN_RUNTIME = (1 << 1),
  PROP_INTERN_RAW_ACCESS = (1 << 2),
  PROP_INTERN_RAW_ARRAY = (1 << 3),
  PROP_INTERN_FREE_POINTERS = (1 << 4),
  /**
   * Negative mirror of #PROP_PTR_NO_OWNERSHIP,
   * used to prevent automatically setting that one in `makesrna` when pointer is an ID.
   */
  PROP_INTERN_PTR_OWNERSHIP_FORCED = (1 << 5),
  /**
   * Indicates that #PROP_ID_REFCOUNT has been explicitly set (using builder `flag`) or cleared
   * (using builder `clear_flag`) by property definition code, and should therefore not be
   * automatically defined based on #STRUCT_ID_REFCOUNT of the property type (in #rna_auto_types
   * or #rna::PointerPropertyBuilder::struct_type).
   */
  PROP_INTERN_PTR_ID_REFCOUNT_FORCED = (1 << 6),
  /**
   * Set on the RNA definition meta-types own properties (properties of `Struct`, `Property` and
   * their sub-types).
   *
   * See also #StructFlag::STRUCT_RNA_DEFINITION for details.
   */
  PROP_INTERN_RNA_DEFINITION = (1 << 7),
  /** Default array owned by the property, freed along with it. */
  PROP_INTERN_FREE_DEFAULT_ARRAY = (1 << 8),
};
ENUM_OPERATORS(PropertyFlagIntern)

/* Function Callbacks */

/**
 * Update callback for an RNA property.
 *
 * \note This is NOT called automatically when writing into the property, it needs to be called
 * manually (through #RNA_property_update or #RNA_property_update_main) when needed.
 *
 * \param bmain: the Main data-base to which `ptr` data belongs.
 * \param active_scene: The current active scene (may be NULL in some cases).
 * \param ptr: The RNA pointer data to update.
 */
using UpdateFunc = void (*)(Main *bmain, Scene *active_scene, PointerRNA *ptr);
using ContextPropUpdateFunc = void (*)(bContext *C, PointerRNA *ptr, PropertyRNA *prop);
using ContextUpdateFunc = void (*)(bContext *C, PointerRNA *ptr);

using EditableFunc = int (*)(const PointerRNA *ptr, const char **r_info);
using ItemEditableFunc = int (*)(const PointerRNA *ptr, int index);
using IDPropertiesFunc = IDProperty **(*)(PointerRNA * ptr);
using StructRefineFunc = StructRNA *(*)(PointerRNA * ptr);
using PropUINameFunc = const char *(*)(const PointerRNA *ptr,
                                       const PropertyRNA *prop,
                                       bool do_translate);

using PropArrayLengthGetFunc = int (*)(const PointerRNA *ptr, int length[RNA_MAX_ARRAY_DIMENSION]);
using PropBooleanGetFunc = bool (*)(PointerRNA *ptr);
using PropBooleanSetFunc = void (*)(PointerRNA *ptr, bool value);
using PropBooleanArrayGetFunc = void (*)(PointerRNA *ptr, bool *values);
using PropBooleanArraySetFunc = void (*)(PointerRNA *ptr, const bool *values);
using PropIntGetFunc = int (*)(PointerRNA *ptr);
using PropIntSetFunc = void (*)(PointerRNA *ptr, int value);
using PropIntArrayGetFunc = void (*)(PointerRNA *ptr, int *values);
using PropIntArraySetFunc = void (*)(PointerRNA *ptr, const int *values);
using PropIntRangeFunc = void (*)(PointerRNA *ptr, int *min, int *max, int *softmin, int *softmax);
using PropFloatGetFunc = float (*)(PointerRNA *ptr);
using PropFloatSetFunc = void (*)(PointerRNA *ptr, float value);
using PropFloatArrayGetFunc = void (*)(PointerRNA *ptr, float *values);
using PropFloatArraySetFunc = void (*)(PointerRNA *ptr, const float *values);
using PropFloatRangeFunc =
    void (*)(PointerRNA *ptr, float *min, float *max, float *softmin, float *softmax);
using PropFloatPrecisionFunc = void (*)(PointerRNA *ptr, float *step, float *precision);
using PropStringGetFunc = void (*)(PointerRNA *ptr, char *value);
using PropStringLengthFunc = int (*)(PointerRNA *ptr);
using PropStringSetFunc = void (*)(PointerRNA *ptr, const char *value);
using PropEnumGetFunc = int (*)(PointerRNA *ptr);
using PropEnumSetFunc = void (*)(PointerRNA *ptr, int value);
using PropEnumItemFunc = Span<EnumPropertyItem> (*)(bContext *C,
                                                    PointerRNA *ptr,
                                                    PropertyRNA *prop,
                                                    Vector<EnumPropertyItem> &r_items);
using PropPointerGetFunc = PointerRNA (*)(PointerRNA *ptr);
using PropPointerTypeFunc = StructRNA *(*)(PointerRNA * ptr);
using PropPointerSetFunc = void (*)(PointerRNA *ptr, const PointerRNA value, ReportList *reports);
using PropPointerPollFunc = bool (*)(PointerRNA *ptr, const PointerRNA value);
using PropPointerPollFuncPy = bool (*)(PointerRNA *ptr,
                                       const PointerRNA value,
                                       const PropertyRNA *prop);
using PropCollectionBeginFunc = void (*)(CollectionPropertyIterator *iter, PointerRNA *ptr);
using PropCollectionNextFunc = void (*)(CollectionPropertyIterator *iter);
using PropCollectionEndFunc = void (*)(CollectionPropertyIterator *iter);
using PropCollectionGetFunc = PointerRNA (*)(CollectionPropertyIterator *iter);
using PropCollectionLengthFunc = int (*)(PointerRNA *ptr);
using PropCollectionLookupIntFunc = bool (*)(PointerRNA *ptr, int key, PointerRNA *r_ptr);
using PropCollectionLookupStringFunc = bool (*)(PointerRNA *ptr,
                                                const char *key,
                                                PointerRNA *r_ptr);
using PropCollectionAssignIntFunc = bool (*)(PointerRNA *ptr,
                                             int key,
                                             const PointerRNA *assign_ptr);

/* Extended versions with #PropertyRNA argument. */
/* NOTE: All extended get/set callbacks will always get a 'real' PropertyRNA `prop` pointer, never
 * an 'IDProperty as PropertyRNA' one (i.e. when called, the given `prop` is the RNA result of a
 * call to `rna_property_rna_or_id_get` or one of its wrappers). */

using PropBooleanGetFuncEx = bool (*)(PointerRNA *ptr, PropertyRNA *prop);
using PropBooleanSetFuncEx = void (*)(PointerRNA *ptr, PropertyRNA *prop, bool value);
using PropBooleanArrayGetFuncEx = void (*)(PointerRNA *ptr, PropertyRNA *prop, bool *values);
using PropBooleanArraySetFuncEx = void (*)(PointerRNA *ptr, PropertyRNA *prop, const bool *values);
using PropIntGetFuncEx = int (*)(PointerRNA *ptr, PropertyRNA *prop);
using PropIntSetFuncEx = void (*)(PointerRNA *ptr, PropertyRNA *prop, int value);
using PropIntArrayGetFuncEx = void (*)(PointerRNA *ptr, PropertyRNA *prop, int *values);
using PropIntArraySetFuncEx = void (*)(PointerRNA *ptr, PropertyRNA *prop, const int *values);
using PropIntRangeFuncEx =
    void (*)(PointerRNA *ptr, PropertyRNA *prop, int *min, int *max, int *softmin, int *softmax);
using PropFloatGetFuncEx = float (*)(PointerRNA *ptr, PropertyRNA *prop);
using PropFloatSetFuncEx = void (*)(PointerRNA *ptr, PropertyRNA *prop, float value);
using PropFloatArrayGetFuncEx = void (*)(PointerRNA *ptr, PropertyRNA *prop, float *values);
using PropFloatArraySetFuncEx = void (*)(PointerRNA *ptr, PropertyRNA *prop, const float *values);
using PropFloatRangeFuncEx = void (*)(
    PointerRNA *ptr, PropertyRNA *prop, float *min, float *max, float *softmin, float *softmax);
using PropStringGetFuncEx = std::string (*)(PointerRNA *ptr, PropertyRNA *prop);
using PropStringLengthFuncEx = int (*)(PointerRNA *ptr, PropertyRNA *prop);
using PropStringSetFuncEx = void (*)(PointerRNA *ptr, PropertyRNA *prop, const std::string &value);
using PropEnumGetFuncEx = int (*)(PointerRNA *ptr, PropertyRNA *prop);
using PropEnumSetFuncEx = void (*)(PointerRNA *ptr, PropertyRNA *prop, int value);

/* Transform step (applied after getting, or before setting the value). Currently only used by
 * `bpy`, more details in the documentation of #BPyPropStore. */
/* NOTE: All transform get/set callbacks will always get a 'real' PropertyRNA `prop` pointer, never
 * an 'IDProperty as PropertyRNA' one (i.e. when called, the given `prop` is the RNA result of a
 * call to `rna_property_rna_or_id_get` or one of its wrappers). */

using PropBooleanGetTransformFunc = BooleanPropertyGetTransformFunc;
using PropBooleanSetTransformFunc = BooleanPropertySetTransformFunc;
using PropBooleanArrayGetTransformFunc = BooleanArrayPropertyGetTransformFunc;
using PropBooleanArraySetTransformFunc = BooleanArrayPropertySetTransformFunc;
using PropIntGetTransformFunc = IntPropertyGetTransformFunc;
using PropIntSetTransformFunc = IntPropertySetTransformFunc;
using PropIntArrayGetTransformFunc = IntArrayPropertyGetTransformFunc;
using PropIntArraySetTransformFunc = IntArrayPropertySetTransformFunc;
using PropFloatGetTransformFunc = FloatPropertyGetTransformFunc;
using PropFloatSetTransformFunc = FloatPropertySetTransformFunc;
using PropFloatArrayGetTransformFunc = FloatArrayPropertyGetTransformFunc;
using PropFloatArraySetTransformFunc = FloatArrayPropertySetTransformFunc;
using PropStringGetTransformFunc = StringPropertyGetTransformFunc;
using PropStringSetTransformFunc = StringPropertySetTransformFunc;
using PropEnumGetTransformFunc = EnumPropertyGetTransformFunc;
using PropEnumSetTransformFunc = EnumPropertySetTransformFunc;

/* Handling override operations, and also comparison. */

/** Structure storing all needed data to process all three kinds of RNA properties. */
struct PropertyRNAOrID {
  PointerRNA *ptr;

  /**
   * The PropertyRNA passed as parameter, used to generate that structure's content:
   * - Static RNA: The RNA property (same as `rnaprop`), never NULL.
   * - Runtime RNA: The RNA property (same as `rnaprop`), never NULL.
   * - IDProperty: The IDProperty, never NULL.
   */
  PropertyRNA *rawprop;
  /**
   * The real RNA property of this property, never NULL:
   * - Static RNA: The rna property, also gives direct access to the data (from any matching
   *               PointerRNA).
   * - Runtime RNA: The rna property, does not directly gives access to the data.
   * - IDProperty: The generic PropertyRNA matching its type.
   */
  PropertyRNA *rnaprop;
  /**
   * The IDProperty storing the data of this property, may be NULL:
   * - Static RNA: Always NULL.
   * - Runtime RNA: The IDProperty storing the data of that property, may be NULL if never set yet.
   * - IDProperty: The IDProperty, never NULL.
   */
  IDProperty *idprop;
  /** The name of the property. */
  StringRefNull identifier;

  /**
   * Whether this property is a 'pure' IDProperty or not.
   *
   * \note Mutually exclusive with #is_rna_storage_idprop.
   */
  bool is_idprop;
  /**
   * Whether this property is defined as a RNA one, but uses an #IDProperty to store its value
   * (aka Python-defined runtime RNA properties).
   *
   * \note In that case, the IDProperty itself may very well not exist (yet), when it has never
   * been set.
   *
   * \note Mutually exclusive with #is_idprop.
   */
  bool is_rna_storage_idprop;
  /**
   * For runtime RNA properties (i.e. when #is_rna_storage_idprop is true), whether it is set,
   * defined, or not.
   *
   * \warning This DOES take into account the `IDP_FLAG_GHOST` flag, i.e. it matches result of
   * `RNA_property_is_set`.
   */
  bool is_set;

  bool is_array;
  uint array_len;
};

/**
 * If \a liboverride is NULL, merely do comparison between prop_a and prop_b,
 * following comparison mode given.
 * If \a liboverride and \a rna_path are not NULL, it will add a new override operation for
 * overridable properties that differ and have not yet been overridden
 * (and set accordingly \a r_override_changed if given).
 *
 * \note \a liboverride and \a rna_path may be NULL pointers.
 */
struct RNAPropertyOverrideDiffContext {
  /** General diffing parameters. */

  /**
   * Using #PropertyRNAOrID for properties info here allows to cover all three cases
   * (*real* RNA properties, *runtime* RNA properties created from Python and stored in
   * ID-properties, and *pure* ID-properties).
   *
   * This is necessary, because we cannot perform 'set/unset' checks on resolved properties
   * (unset ID-properties would merely be nullptr then).
   */
  PropertyRNAOrID *prop_a = nullptr;
  PropertyRNAOrID *prop_b = nullptr;

  eRNACompareMode mode = RNA_EQ_COMPARE;

  /** LibOverride specific parameters. */
  IDOverrideLibrary *liboverride = nullptr;
  const char *rna_path = nullptr;
  size_t rna_path_len = 0;
  eRNAOverrideMatch liboverride_flags = eRNAOverrideMatch(0);

  /** Results. */

  /**
   * `0` is matching, `-1` if `prop_a < prop_b`, `1` if `prop_a > prop_b`. Note that for
   * unquantifiable properties (e.g. pointers or collections), return value should be interpreted
   * as a boolean (false == matching, true == not matching).
   */
  int comparison = 0;
  /**
   * Additional flags reporting potential actions taken by the function (e.g. resetting forbidden
   * overrides to their reference value).
   */
  eRNAOverrideMatchResult report_flag = eRNAOverrideMatchResult(0);
};
using RNAPropOverrideDiff = void (*)(Main *bmain, RNAPropertyOverrideDiffContext &rnadiff_ctx);

/**
 * Only used for differential override (add, sub, etc.).
 * Store into storage the value needed to transform reference's value into local's value.
 *
 * \note Given PropertyRNA are final (in case of IDProps...).
 * \note In non-array cases, \a len values are 0.
 * \note Might change given override operation (e.g. change 'add' one into 'sub'),
 * in case computed storage value is out of range
 * (or even change it to basic 'set' operation if nothing else works).
 */
using RNAPropOverrideStore = bool (*)(Main *bmain,
                                      PointerRNA *ptr_local,
                                      PointerRNA *ptr_reference,
                                      PointerRNA *ptr_storage,
                                      PropertyRNA *prop_local,
                                      PropertyRNA *prop_reference,
                                      PropertyRNA *prop_storage,
                                      int len_local,
                                      int len_reference,
                                      int len_storage,
                                      IDOverrideLibraryPropertyOperation *opop);

/**
 * Apply given override operation from src to dst (using value from storage as second operand
 * for differential operations).
 *
 * \return `true` if given operation is successfully applied to given data, false otherwise.
 *
 * \note Given PropertyRNA are final, fully resolved (in case of IDProps...).
 * \note In non-array cases, \a len values are 0.
 * \note `_storage` data is currently unused.
 */
struct RNAPropertyOverrideApplyContext {
  eRNAOverrideApplyFlag flag = RNA_OVERRIDE_APPLY_FLAG_NOP;
  bool do_insert = false;

  /** Main RNA data and property pointers. */
  PointerRNA ptr_dst = {};
  PointerRNA ptr_src = {};
  PointerRNA ptr_storage = {};
  PropertyRNA *prop_dst = nullptr;
  PropertyRNA *prop_src = nullptr;
  PropertyRNA *prop_storage = nullptr;

  /** Length, for array properties. */
  int len_dst = 0;
  int len_src = 0;
  int len_storage = 0;

  /** Items, for RNA collections. */
  PointerRNA ptr_item_dst = {};
  PointerRNA ptr_item_src = {};
  PointerRNA ptr_item_storage = {};

  /** LibOverride data. */
  IDOverrideLibrary *liboverride = nullptr;
  IDOverrideLibraryProperty *liboverride_property = nullptr;
  IDOverrideLibraryPropertyOperation *liboverride_operation = nullptr;
  /**
   * Previous liboverride property & operation. Only set when applying a generic 'REPLACE'
   * operation to revert changes in the liboverride to the reference data, null otherwise.
   */
  IDOverrideLibraryProperty *liboverride_removed_property = nullptr;
  IDOverrideLibraryPropertyOperation *liboverride_removed_operation = nullptr;

  /* TODO: Add more refined/descriptive result report? */
};
using RNAPropOverrideApply = bool (*)(Main *bmain, RNAPropertyOverrideApplyContext &rnaapply_ctx);

struct PropertyRNAIdentifierGetter {
  UString operator()(const PropertyRNA *prop) const;
};

/** Container - generic abstracted container of RNA properties */
struct ContainerRNA {
  CustomIDVectorSet<PropertyRNA *, PropertyRNAIdentifierGetter> *prop_lookup_set;
  ListBaseT<PropertyRNA> properties;
};

struct FunctionRNA {
  /** Structs are containers of properties. */
  ContainerRNA cont = {};
  /** Unique identifier, keep after `cont`. */
  UString identifier;

  /** Various options */
  FunctionFlag flag = {};

  /** Single line description, displayed in the tool-tip for example. */
  const char *description = nullptr;

  /** Callback to execute the function. */
  CallFunc call = {};

  /**
   * Parameter for the return value.
   *
   * \note this is only the C return value, rna functions can have multiple return values.
   */
  PropertyRNA *c_ret = nullptr;
};

struct PropertyRNA {
  PropertyRNA *next = nullptr, *prev = nullptr;

  /** Magic bytes to distinguish with #IDProperty. */
  int magic = 0;

  /** Unique identifier. */
  UString identifier;
  /** Various options. */
  PropertyFlag flag = {};
  /** Various override options. */
  PropertyOverrideFlag flag_override = {};
  /** Function parameters flags. */
  ParameterFlag flag_parameter = {};
  /** Internal ("private") flags. */
  PropertyFlagIntern flag_internal = {};
  /** The subset of #StructRNA::prop_tag_defines values that applies to this property. */
  short tags = 0;

  /**
   * Indicates which set of purpose-specific path template variables this
   * property supports.
   *
   * Note that the property must also be marked as supporting path templates
   * (`PROP_PATH_SUPPORTS_TEMPLATES` in `flag`) for this to have any effect.
   */
  PropertyPathTemplateType path_template_type = {};

  /** User readable name. */
  const char *name = nullptr;
  /** Single line description, displayed in the tool-tip for example. */
  const char *description = nullptr;
  /** Icon ID. */
  int icon = 0;
  /** Context for translation. */
  const char *translation_context = nullptr;

  /** Optional deprecation information. */
  const DeprecatedRNA *deprecated = nullptr;

  /** Property type as it appears to the outside. */
  PropertyType type = {};
  /** Subtype, 'interpretation' of the property. */
  PropertySubType subtype = {};
  /** If non-NULL, overrides arraylength. Must not return 0? */
  PropArrayLengthGetFunc getlength = nullptr;
  /** Dimension of array. */
  unsigned int arraydimension = 0;
  /** Array lengths for all dimensions (when `arraydimension > 0`). */
  unsigned int arraylength[RNA_MAX_ARRAY_DIMENSION] = {};
  unsigned int totarraylength = 0;

  /**
   * Callback for updates on change, the type depends on #PROP_CONTEXT_UPDATE flags.
   *
   * A union instead of a single pointer cast to the right type, because `reinterpret_cast` is
   * not allowed in the `constinit` data generated by makesrna.
   */
  union {
    UpdateFunc update = nullptr;
    /** With #PROP_CONTEXT_UPDATE. */
    ContextUpdateFunc update_context;
    /** With #PROP_CONTEXT_PROPERTY_UPDATE. */
    ContextPropUpdateFunc update_context_property;
  };
  int noteflag = 0;

  /**
   * Callback for testing if editable. Its r_info parameter can be used to
   * return info on editable state that might be shown to user. E.g. tool-tips
   * of disabled buttons can show reason why button is disabled using this.
   */
  EditableFunc editable = nullptr;
  /** Callback for testing if array-item editable (if applicable). */
  ItemEditableFunc itemeditable = nullptr;

  /** Optional function to dynamically override the user-readable #name. */
  PropUINameFunc ui_name_func = nullptr;

  /** Optional function to dynamically override the user-readable #description. */
  PropUINameFunc ui_description_func = nullptr;

  /** Override handling callbacks (diff is also used for comparison). */
  RNAPropOverrideDiff override_diff = nullptr;
  RNAPropOverrideStore override_store = nullptr;
  RNAPropOverrideApply override_apply = nullptr;

  /* Raw access. */

  int rawoffset = 0;
  RawPropertyType rawtype = {};

  /**
   * Attributes attached directly to this collection.
   *
   * This is used for accessing props/functions of this property
   * any property can have this but should only be used for collections and arrays
   * since python will convert int/bool/pointer's.
   */
  StructRNA *srna = nullptr;

  /**
   * Python handle to hold all callbacks
   * (in a pointer array at the moment, may later be a tuple).
   */
  void *py_data = nullptr;
};

inline UString PropertyRNAIdentifierGetter::operator()(const PropertyRNA *prop) const
{
  return prop->identifier;
}

/* Property Types. */

struct BoolPropertyRNA : public PropertyRNA {
  PropBooleanGetFunc get = nullptr;
  PropBooleanSetFunc set = nullptr;
  PropBooleanArrayGetFunc getarray = nullptr;
  PropBooleanArraySetFunc setarray = nullptr;

  PropBooleanGetFuncEx get_ex = nullptr;
  PropBooleanSetFuncEx set_ex = nullptr;
  PropBooleanArrayGetFuncEx getarray_ex = nullptr;
  PropBooleanArraySetFuncEx setarray_ex = nullptr;

  PropBooleanGetTransformFunc get_transform = nullptr;
  PropBooleanSetTransformFunc set_transform = nullptr;
  PropBooleanArrayGetTransformFunc getarray_transform = nullptr;
  PropBooleanArraySetTransformFunc setarray_transform = nullptr;

  PropBooleanGetFuncEx get_default = nullptr;
  PropBooleanArrayGetFuncEx get_default_array = nullptr;
  bool defaultvalue = false;
  const bool *defaultarray = nullptr;
};

struct IntPropertyRNA : public PropertyRNA {
  PropIntGetFunc get = nullptr;
  PropIntSetFunc set = nullptr;
  PropIntArrayGetFunc getarray = nullptr;
  PropIntArraySetFunc setarray = nullptr;
  PropIntRangeFunc range = nullptr;

  PropIntGetFuncEx get_ex = nullptr;
  PropIntSetFuncEx set_ex = nullptr;
  PropIntArrayGetFuncEx getarray_ex = nullptr;
  PropIntArraySetFuncEx setarray_ex = nullptr;
  PropIntRangeFuncEx range_ex = nullptr;

  PropIntGetTransformFunc get_transform = nullptr;
  PropIntSetTransformFunc set_transform = nullptr;
  PropIntArrayGetTransformFunc getarray_transform = nullptr;
  PropIntArraySetTransformFunc setarray_transform = nullptr;

  PropertyScaleType ui_scale_type = {};
  int softmin = 0, softmax = 0;
  int hardmin = 0, hardmax = 0;
  int step = 0;

  PropIntGetFuncEx get_default = nullptr;
  PropIntArrayGetFuncEx get_default_array = nullptr;
  int defaultvalue = 0;
  const int *defaultarray = nullptr;
};

struct FloatPropertyRNA : public PropertyRNA {
  PropFloatGetFunc get = nullptr;
  PropFloatSetFunc set = nullptr;
  PropFloatArrayGetFunc getarray = nullptr;
  PropFloatArraySetFunc setarray = nullptr;
  PropFloatRangeFunc range = nullptr;
  PropFloatPrecisionFunc precision_fn = nullptr;

  PropFloatGetFuncEx get_ex = nullptr;
  PropFloatSetFuncEx set_ex = nullptr;
  PropFloatArrayGetFuncEx getarray_ex = nullptr;
  PropFloatArraySetFuncEx setarray_ex = nullptr;
  PropFloatRangeFuncEx range_ex = nullptr;

  PropFloatGetTransformFunc get_transform = nullptr;
  PropFloatSetTransformFunc set_transform = nullptr;
  PropFloatArrayGetTransformFunc getarray_transform = nullptr;
  PropFloatArraySetTransformFunc setarray_transform = nullptr;

  PropertyScaleType ui_scale_type = {};
  float softmin = 0.0f, softmax = 0.0f;
  float hardmin = 0.0f, hardmax = 0.0f;
  float step = 0.0f;
  int precision = 0;

  PropFloatGetFuncEx get_default = nullptr;
  PropFloatArrayGetFuncEx get_default_array = nullptr;

  float defaultvalue = 0.0f;
  const float *defaultarray = nullptr;
};

struct StringPropertyRNA : public PropertyRNA {
  PropStringGetFunc get = nullptr;
  PropStringLengthFunc length = nullptr;
  PropStringSetFunc set = nullptr;

  PropStringGetFuncEx get_ex = nullptr;
  /* This callback only returns the 'storage' length (i.e. length of string returned by `get_ex`),
   * _not_ the final length (potentially modified by the `get_transform` callback). */
  PropStringLengthFuncEx length_ex = nullptr;
  PropStringSetFuncEx set_ex = nullptr;

  PropStringGetTransformFunc get_transform = nullptr;
  PropStringSetTransformFunc set_transform = nullptr;

  PropStringGetFuncEx get_default = nullptr;

  /**
   * Optional callback to list candidates for a string.
   * This is only for use as suggestions in UI, other values may be assigned.
   *
   * \note The callback type is public, hence the difference in naming convention.
   */
  StringPropertySearchFunc search = nullptr;
  eStringPropertySearchFlag search_flag = {};

  /**
   * Used for strings which are #PROP_FILEPATH to have a default filter when opening a file
   * browser.
   */
  StringPropertyPathFilterFunc path_filter = nullptr;

  /** Maximum length including the string terminator! */
  int maxlength = 0;

  const char *defaultvalue = nullptr;
};

struct EnumPropertyRNA : public PropertyRNA {
  PropEnumGetFunc get = nullptr;
  PropEnumSetFunc set = nullptr;
  PropEnumItemFunc item_fn = nullptr;

  PropEnumGetFuncEx get_ex = nullptr;
  PropEnumSetFuncEx set_ex = nullptr;

  PropEnumGetTransformFunc get_transform = nullptr;
  PropEnumSetTransformFunc set_transform = nullptr;

  PropEnumGetFuncEx get_default = nullptr;

  /** Static items, null data if not defined (only allowed with #item_fn). */
  Span<EnumPropertyItem> items;

  int defaultvalue = 0;
  const char *native_enum_type = nullptr;
};

struct PointerPropertyRNA : public PropertyRNA {
  PropPointerGetFunc get = nullptr;
  PropPointerSetFunc set = nullptr;
  PropPointerTypeFunc type_fn = nullptr;
  /** unlike operators, 'set' can still run if poll fails, used for filtering display. */
  PropPointerPollFunc poll = nullptr;

  /** Default ID data-block UID, only for properties registered at runtime. */
  uint32_t id_default_session_uid = 0;
  /** Creates a default value if this is e.g. a CurveMapping. */
  std::unique_ptr<std::function<void *()>> struct_default_fn;

  StructRNA *pointer_type = nullptr;
};

struct CollectionPropertyRNA : public PropertyRNA {
  PropCollectionBeginFunc begin = nullptr;
  PropCollectionNextFunc next = nullptr;
  PropCollectionEndFunc end = nullptr; /* optional */
  PropCollectionGetFunc get = nullptr;
  PropCollectionLengthFunc length = nullptr;             /* optional */
  PropCollectionLookupIntFunc lookupint = nullptr;       /* optional */
  PropCollectionLookupStringFunc lookupstring = nullptr; /* optional */
  PropCollectionAssignIntFunc assignint = nullptr;       /* optional */

  /** The type of this item. */
  StructRNA *item_type = nullptr;
};

/** Storage for functions defined with #RNA_def_function. */
struct StructFunctionsRNA {
  /** All functions of the struct, including static ones generated by makesrna. */
  Vector<FunctionRNA *> functions;
  Vector<std::unique_ptr<FunctionRNA>> owned;
};

/**
 * \note Changes to this struct require updating `rna_generate_struct` in `makesrna.cc`.
 */
struct StructRNA {
  /** Structs are containers of properties. */
  ContainerRNA cont = {};
  /** Unique identifier, keep after `cont`. */
  UString identifier;

  /**
   * Python type, this is a sub-type of #pyrna_struct_Type
   * but used so each struct can have its own type which is useful for subclassing RNA.
   *
   * Owns a reference so the value isn't freed by Python.
   */
  void *py_type = nullptr;
  void *blender_type = nullptr;

  /** Various options. */
  StructFlag flag = {};
  /**
   * Each StructRNA type can define its own tags which properties can set
   * (PropertyRNA.tags) for changed behavior based on struct-type.
   */
  Span<EnumPropertyItem> prop_tag_defines;

  /** User readable name. */
  const char *name = nullptr;
  /** Single line description, displayed in the tool-tip for example. */
  const char *description = nullptr;
  /** Context for translation. */
  const char *translation_context = nullptr;
  /** Icon ID. */
  int icon = 0;

  /** Property that defines the name. */
  PropertyRNA *nameproperty = nullptr;

  /** Property to iterate over properties. */
  PropertyRNA *iteratorproperty = nullptr;

  /** Struct this is derived from. */
  StructRNA *base = nullptr;

  /**
   * Only use for nested structs, where both the parent and child access
   * the same C Struct but nesting is used for grouping properties.
   * The parent property is used so we know NULL checks are not needed,
   * and that this struct will never exist without its parent.
   */
  StructRNA *nested = nullptr;

  /** Function to give the more specific type. */
  StructRefineFunc refine = nullptr;

  /** Function to find path to this struct in an ID. */
  StructPathFunc path = nullptr;

  /** Function to register/unregister sub-classes. */
  StructRegisterFunc reg = nullptr;
  /** Function to unregister sub-classes. */
  StructUnregisterFunc unreg = nullptr;
  /**
   * Optionally support reusing Python instances for this type.
   *
   * Without this, an operator class created for #wmOperatorType.invoke (for example)
   * would have a different instance passed to the #wmOperatorType.modal callback.
   * So any variables assigned to `self` from Python would not be available to other callbacks.
   *
   * Being able to access the instance also has the advantage that we can invalidate
   * the Python instance when the data has been removed, see: #BPY_DECREF_RNA_INVALIDATE
   * so accessing the variables from Python raises an exception instead of crashing.
   */
  StructInstanceFunc instance = nullptr;

  /** Return the location of the struct's pointer to the user-defined root group IDProperty. */
  IDPropertiesFunc idproperties = nullptr;

  /** Return the location of the struct's pointer to the system-defined root group IDProperty. */
  IDPropertiesFunc system_idproperties = nullptr;

  /** Functions of this struct, static data generated by makesrna or in #functions_storage. */
  Span<FunctionRNA *> functions;
  /**
   * Allocated when defining functions with #RNA_def_function, freed by #RNA_struct_free. Not a
   * `unique_ptr`, so static structs need no destructor registered on startup.
   */
  StructFunctionsRNA *functions_storage = nullptr;
};

/* Avoid registering destructors on startup for the static structs generated by makesrna. */
static_assert(std::is_trivially_destructible_v<StructRNA>);

/**
 * Blender RNA
 *
 * Root RNA data structure that lists all struct types.
 */
struct BlenderRNA {
  /** All struct types. Static structs generated by makesrna are not owned. */
  Vector<StructRNA *> structs;
  /** Storage for structs defined with #RNA_def_struct. */
  Vector<std::unique_ptr<StructRNA>> owned_structs;
  /**
   * A map of structs: `{StructRNA.identifier -> StructRNA}`
   * These are ensured to have unique names (with #STRUCT_PUBLIC_NAMESPACE enabled).
   */
  Map<UString, StructRNA *> structs_map;

  /**
   * This RNA container is created at runtime and is not the main static RNA. This is currently
   * needed because we the main RNA static RNA container is cleared via #RNA_exit() rather than
   * relying on static initialization order (and therefore the destructor), and we need some way to
   * signal this.
   */
  bool runtime;
};

#define CONTAINER_RNA_ID(cont) (((const UString *)(((ContainerRNA *)(cont)) + 1))->c_str())

/* Check compatibility of DNA types with RNA types. */
inline bool is_dnatype_float_compat(const StringRef dnatype)
{
  return ELEM(dnatype, "float", "double");
}
inline bool is_dnatype_int_compat(const StringRef dnatype)
{
  return ELEM(dnatype, "int", "short", "char", "uchar", "ushort", "int8_t");
}
inline bool is_dnatype_boolean_compat(const StringRef dnatype)
{
  return is_dnatype_int_compat(dnatype) || ELEM(dnatype, "int64_t", "uint64_t");
}
inline bool is_dnatype_boolean_bitshift_fullrange_compat(const StringRef dnatype)
{
  /* Several types cannot use all their bytes to store a bit-set (bit-shift operations on negative
   * numbers are "arithmetic", i.e. preserve the sign, i.e. are not "pure" binary shifting).
   *
   * Currently, all signed types and `uint64_t` cannot use their left-most bit (i.e. sign bit). */
  return ELEM(dnatype, "char", "uchar", "ushort", "uint", "uint8_t", "uint16_t", "uint32_t");
}

}  // namespace blender
