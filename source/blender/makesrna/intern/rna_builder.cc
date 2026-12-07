/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 *
 * Compiled both for `makesrna` and the runtime. Definitions that only exist in `makesrna` are
 * left out of the runtime, so using them there fails to link.
 */

#include <algorithm>

#include "BLI_assert.hh"
#include "BLI_function_ref.hh"

#include "MEM_guardedalloc.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh"
#include "rna_internal_types.hh"

#include "CLG_log.h"

namespace blender::rna {

static CLG_LogRef LOG = {"rna.define"};

/* -------------------------------------------------------------------- */
/** \name Helpers
 * \{ */

/** Add a struct property that is not an array. */
static PropertyRNA *def_scalar_property(StructRNA *srna,
                                        const char *identifier,
                                        const PropertyType type,
                                        const PropertySubType subtype)
{
  PropertyRNA *prop = RNA_def_property(srna, identifier, type, subtype);
#ifndef RNA_RUNTIME
  /* Mapping to a DNA array is an error, checked after all definitions since the DNA member may
   * still change. */
  if (PropertyDefRNA *dp = rna_find_struct_property_def(srna, prop)) {
    dp->scalar = true;
  }
#endif
  return prop;
}

/** Add an array property, with lengths overriding those from DNA mapping by identifier. */
static PropertyRNA *def_array_property(StructOrFunctionRNA *cont,
                                       const char *identifier,
                                       const PropertyType type,
                                       const PropertySubType subtype,
                                       const Span<int> lengths)
{
  PropertyRNA *prop = RNA_def_property(cont, identifier, type, subtype);
  if (lengths.size() == 1) {
    RNA_def_property_array(prop, lengths[0]);
  }
  else {
    RNA_def_property_multi_array(prop, int(lengths.size()), lengths.data());
  }
  return prop;
}

#ifndef RNA_RUNTIME
/**
 * Map an array property to DNA. DNA mapping sets the array length from the DNA member, so restore
 * the length the property was added with, and check that it fits.
 */
static void def_array_property_sdna(PropertyRNA *prop, const FunctionRef<void()> sdna_fn)
{
  const int arraydimension = prop->arraydimension;
  const int totarraylength = prop->totarraylength;
  int arraylength[RNA_MAX_ARRAY_DIMENSION];
  std::copy_n(prop->arraylength, RNA_MAX_ARRAY_DIMENSION, arraylength);

  sdna_fn();

  prop->arraydimension = arraydimension;
  prop->totarraylength = totarraylength;
  std::copy_n(arraylength, RNA_MAX_ARRAY_DIMENSION, prop->arraylength);

  PropertyDefRNA *dp = rna_find_struct_property_def(DefRNA.laststruct, prop);
  if (!DefRNA.verify || dp == nullptr || (prop->flag & PROP_DYNAMIC)) {
    return;
  }

  /* A DNA array may be longer than the property, other members map to consecutive members. */
  if (dp->dnaarraylength > 1 && totarraylength > dp->dnaarraylength) {
    CLOG_ERROR(&LOG,
               "\"%s.%s\", array length %d is larger than DNA member length %d.",
               DefRNA.laststruct->identifier.c_str(),
               prop->identifier.c_str(),
               totarraylength,
               dp->dnaarraylength);
    DefRNA.error = true;
  }
}
#endif

/** Copy array defaults, owned by the property. */
template<typename T>
static const T *def_property_default_array(PropertyRNA *prop,
                                           const T *old_values,
                                           const Span<T> values)
{
  if (values.size() != prop->totarraylength) {
    CLOG_ERROR(&LOG,
               "\"%s.%s\", default array length %d does not match property length %d.",
               DefRNA.laststruct->identifier.c_str(),
               prop->identifier.c_str(),
               int(values.size()),
               int(prop->totarraylength));
    DefRNA.error = true;
    return old_values;
  }

#ifdef RNA_RUNTIME
  /* Free a previous copy, either set here or by #RNA_def_property_duplicate_pointers. */
  if (prop->flag_internal & (PROP_INTERN_FREE_DEFAULT_ARRAY | PROP_INTERN_FREE_POINTERS)) {
    MEM_delete(old_values);
  }
  T *array = MEM_new_array_uninitialized<T>(size_t(values.size()), __func__);
  prop->flag_internal |= PROP_INTERN_FREE_DEFAULT_ARRAY;
#else
  if (old_values != nullptr) {
    CLOG_ERROR(&LOG,
               "\"%s.%s\", set from DNA.",
               DefRNA.laststruct->identifier.c_str(),
               prop->identifier.c_str());
  }
  T *array = static_cast<T *>(rna_calloc(int(values.size_in_bytes())));
#endif
  std::copy(values.begin(), values.end(), array);
  return array;
}

static void def_property_dynamic_array(PropertyRNA *prop, const char *getlength)
{
  RNA_def_property_flag(prop, PROP_DYNAMIC);
#ifndef RNA_RUNTIME
  if (getlength) {
    RNA_def_property_dynamic_array_funcs(prop, getlength);
  }
#else
  BLI_assert(getlength == nullptr);
  UNUSED_VARS_NDEBUG(getlength);
#endif
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Struct
 * \{ */

#ifdef RNA_RUNTIME
StructBuilder add_struct(BlenderRNA *brna, const char *identifier, StructRNA *from)
{
  return StructBuilder(RNA_def_struct_ptr(brna, identifier, from));
}

StructBuilder &StructBuilder::identifier(BlenderRNA &brna, const char *identifier)
{
  RNA_def_struct_identifier(&brna, srna_, identifier);
  return *this;
}

StructBuilder &StructBuilder::identifier(const char *identifier)
{
  RNA_def_struct_identifier_no_struct_map(srna_, identifier);
  return *this;
}

FunctionBuilder StructBuilder::add_function(const char *identifier, const CallFunc call)
{
  return FunctionBuilder(RNA_def_function_runtime(srna_, identifier, call));
}
#else
StructBuilder add_struct(BlenderRNA *brna, const char *identifier, const char *from)
{
  return StructBuilder(RNA_def_struct(brna, identifier, from));
}

StructBuilder &StructBuilder::sdna(const char *structname)
{
  RNA_def_struct_sdna(srna_, structname);
  return *this;
}

StructBuilder &StructBuilder::sdna_from(const char *structname, const char *propname)
{
  RNA_def_struct_sdna_from(srna_, structname, propname);
  return *this;
}
#endif

StructBuilder &StructBuilder::nested(BlenderRNA *brna, const char *structname)
{
  RNA_def_struct_nested(brna, srna_, structname);
  return *this;
}

StructBuilder &StructBuilder::label(const char *label)
{
  srna_->name = label;
  return *this;
}

StructBuilder &StructBuilder::description(const char *description)
{
  srna_->description = description;
  return *this;
}

StructBuilder &StructBuilder::icon(const int icon)
{
  RNA_def_struct_ui_icon(srna_, icon);
  return *this;
}

StructBuilder &StructBuilder::translation_context(const char *context)
{
  RNA_def_struct_translation_context(srna_, context);
  return *this;
}

StructBuilder &StructBuilder::flag(const StructFlag flag)
{
  RNA_def_struct_flag(srna_, flag);
  return *this;
}

StructBuilder &StructBuilder::clear_flag(const StructFlag flag)
{
  RNA_def_struct_clear_flag(srna_, flag);
  return *this;
}

StructBuilder &StructBuilder::id(const bool value)
{
  return value ? flag(STRUCT_ID) : clear_flag(STRUCT_ID);
}

StructBuilder &StructBuilder::id_refcount(const bool value)
{
  return value ? flag(STRUCT_ID_REFCOUNT) : clear_flag(STRUCT_ID_REFCOUNT);
}

StructBuilder &StructBuilder::undo(const bool value)
{
  return value ? flag(STRUCT_UNDO) : clear_flag(STRUCT_UNDO);
}

StructBuilder &StructBuilder::no_idproperties(const bool value)
{
  return value ? flag(STRUCT_NO_IDPROPERTIES) : clear_flag(STRUCT_NO_IDPROPERTIES);
}

StructBuilder &StructBuilder::no_datablock_idproperties(const bool value)
{
  return value ? flag(STRUCT_NO_DATABLOCK_IDPROPERTIES) :
                 clear_flag(STRUCT_NO_DATABLOCK_IDPROPERTIES);
}

StructBuilder &StructBuilder::no_dnastruct_idproperties(const bool value)
{
  return value ? flag(STRUCT_NO_DNASTRUCT_IDPROPERTIES) :
                 clear_flag(STRUCT_NO_DNASTRUCT_IDPROPERTIES);
}

StructBuilder &StructBuilder::contains_datablock_idproperties(const bool value)
{
  return value ? flag(STRUCT_CONTAINS_DATABLOCK_IDPROPERTIES) :
                 clear_flag(STRUCT_CONTAINS_DATABLOCK_IDPROPERTIES);
}

StructBuilder &StructBuilder::contains_dnastruct_idproperties(const bool value)
{
  return value ? flag(STRUCT_CONTAINS_DNASTRUCT_IDPROPERTIES) :
                 clear_flag(STRUCT_CONTAINS_DNASTRUCT_IDPROPERTIES);
}

StructBuilder &StructBuilder::public_namespace_inherit(const bool value)
{
  return value ? flag(STRUCT_PUBLIC_NAMESPACE_INHERIT) :
                 clear_flag(STRUCT_PUBLIC_NAMESPACE_INHERIT);
}

StructBuilder &StructBuilder::rna_definition(const bool value)
{
  return value ? flag(STRUCT_RNA_DEFINITION) : clear_flag(STRUCT_RNA_DEFINITION);
}

StructBuilder &StructBuilder::no_context_without_owner_id(const bool value)
{
  return value ? flag(STRUCT_NO_CONTEXT_WITHOUT_OWNER_ID) :
                 clear_flag(STRUCT_NO_CONTEXT_WITHOUT_OWNER_ID);
}

StructBuilder &StructBuilder::property_tags(const EnumPropertyItem *prop_tag_defines)
{
  RNA_def_struct_property_tags(srna_, prop_tag_defines);
  return *this;
}

#ifndef RNA_RUNTIME
StructBuilder &StructBuilder::refine_func(const char *refine)
{
  RNA_def_struct_refine_func(srna_, refine);
  return *this;
}

StructBuilder &StructBuilder::path_func(const char *path)
{
  RNA_def_struct_path_func(srna_, path);
  return *this;
}

StructBuilder &StructBuilder::idprops_func(const char *idproperties)
{
  RNA_def_struct_idprops_func(srna_, idproperties);
  return *this;
}

StructBuilder &StructBuilder::system_idprops_func(const char *system_idproperties)
{
  RNA_def_struct_system_idprops_func(srna_, system_idproperties);
  return *this;
}

StructBuilder &StructBuilder::register_funcs(const char *reg,
                                             const char *unreg,
                                             const char *instance)
{
  RNA_def_struct_register_funcs(srna_, reg, unreg, instance);
  return *this;
}
#endif

StructBuilder &StructBuilder::path_func(const StructPathFunc path)
{
  RNA_def_struct_path_func_runtime(srna_, path);
  return *this;
}

FunctionBuilder StructBuilder::add_function(const char *identifier, const char *call)
{
  return FunctionBuilder(RNA_def_function(srna_, identifier, call));
}

BoolPropertyBuilder StructBuilder::add_bool(const char *identifier, const PropertySubType subtype)
{
  return {srna_, nullptr, def_scalar_property(srna_, identifier, PROP_BOOLEAN, subtype)};
}

IntPropertyBuilder StructBuilder::add_int(const char *identifier, const PropertySubType subtype)
{
  return {srna_, nullptr, def_scalar_property(srna_, identifier, PROP_INT, subtype)};
}

FloatPropertyBuilder StructBuilder::add_float(const char *identifier,
                                              const PropertySubType subtype)
{
  return {srna_, nullptr, def_scalar_property(srna_, identifier, PROP_FLOAT, subtype)};
}

StringPropertyBuilder StructBuilder::add_string(const char *identifier,
                                                const PropertySubType subtype)
{
  return {srna_, nullptr, RNA_def_property(srna_, identifier, PROP_STRING, subtype)};
}

EnumPropertyBuilder StructBuilder::add_enum(const char *identifier, const PropertySubType subtype)
{
  return {srna_, nullptr, RNA_def_property(srna_, identifier, PROP_ENUM, subtype)};
}

EnumPropertyBuilder StructBuilder::add_enum_flag(const char *identifier,
                                                 const PropertySubType subtype)
{
  PropertyRNA *prop = RNA_def_property(srna_, identifier, PROP_ENUM, subtype);
  RNA_def_property_flag(prop, PROP_ENUM_FLAG);
  return {srna_, nullptr, prop};
}

PointerPropertyBuilder StructBuilder::add_pointer(const char *identifier,
                                                  const PropertySubType subtype)
{
  return {srna_, nullptr, RNA_def_property(srna_, identifier, PROP_POINTER, subtype)};
}

CollectionPropertyBuilder StructBuilder::add_collection(const char *identifier,
                                                        const PropertySubType subtype)
{
  return {srna_, nullptr, RNA_def_property(srna_, identifier, PROP_COLLECTION, subtype)};
}

PropertyBuilder StructBuilder::add_property(const char *identifier,
                                            const PropertyType type,
                                            const PropertySubType subtype)
{
  return {srna_, nullptr, RNA_def_property(srna_, identifier, type, subtype)};
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Function
 * \{ */

FunctionBuilder &FunctionBuilder::description(const char *description)
{
  RNA_def_function_ui_description(func_, description);
  return *this;
}

FunctionBuilder &FunctionBuilder::flag(const FunctionFlag flag)
{
  RNA_def_function_flag(func_, flag);
  return *this;
}

FunctionBuilder &FunctionBuilder::use_reports()
{
  return flag(FUNC_USE_REPORTS);
}

FunctionBuilder &FunctionBuilder::use_self_id()
{
  return flag(FUNC_USE_SELF_ID);
}

FunctionBuilder &FunctionBuilder::use_context()
{
  return flag(FUNC_USE_CONTEXT);
}

FunctionBuilder &FunctionBuilder::use_main()
{
  return flag(FUNC_USE_MAIN);
}

FunctionBuilder &FunctionBuilder::no_self()
{
  return flag(FUNC_NO_SELF);
}

FunctionBuilder &FunctionBuilder::use_self_type()
{
  return flag(FUNC_NO_SELF | FUNC_USE_SELF_TYPE);
}

FunctionBuilder &FunctionBuilder::self_as_rna()
{
  return flag(FUNC_SELF_AS_RNA);
}

FunctionBuilder &FunctionBuilder::registerable()
{
  return flag(FUNC_REGISTER);
}

FunctionBuilder &FunctionBuilder::registerable_optional()
{
  return flag(FUNC_REGISTER_OPTIONAL);
}

FunctionBuilder &FunctionBuilder::allow_write()
{
  return flag(FUNC_ALLOW_WRITE);
}

BoolPropertyBuilder FunctionBuilder::add_bool(const char *identifier,
                                              const PropertySubType subtype)
{
  return {nullptr, func_, RNA_def_property(func_, identifier, PROP_BOOLEAN, subtype)};
}

IntPropertyBuilder FunctionBuilder::add_int(const char *identifier, const PropertySubType subtype)
{
  return {nullptr, func_, RNA_def_property(func_, identifier, PROP_INT, subtype)};
}

FloatPropertyBuilder FunctionBuilder::add_float(const char *identifier,
                                                const PropertySubType subtype)
{
  return {nullptr, func_, RNA_def_property(func_, identifier, PROP_FLOAT, subtype)};
}

StringPropertyBuilder FunctionBuilder::add_string(const char *identifier,
                                                  const PropertySubType subtype)
{
  return {nullptr, func_, RNA_def_property(func_, identifier, PROP_STRING, subtype)};
}

EnumPropertyBuilder FunctionBuilder::add_enum(const char *identifier,
                                              const PropertySubType subtype)
{
  return {nullptr, func_, RNA_def_property(func_, identifier, PROP_ENUM, subtype)};
}

EnumPropertyBuilder FunctionBuilder::add_enum_flag(const char *identifier,
                                                   const PropertySubType subtype)
{
  PropertyRNA *prop = RNA_def_property(func_, identifier, PROP_ENUM, subtype);
  RNA_def_property_flag(prop, PROP_ENUM_FLAG);
  return {nullptr, func_, prop};
}

PointerPropertyBuilder FunctionBuilder::add_pointer(const char *identifier,
                                                    const PropertySubType subtype)
{
  return {nullptr, func_, RNA_def_property(func_, identifier, PROP_POINTER, subtype)};
}

CollectionPropertyBuilder FunctionBuilder::add_collection(const char *identifier,
                                                          const PropertySubType subtype)
{
  return {nullptr, func_, RNA_def_property(func_, identifier, PROP_COLLECTION, subtype)};
}

PropertyBuilder FunctionBuilder::add_property(const char *identifier,
                                              const PropertyType type,
                                              const PropertySubType subtype)
{
  return {nullptr, func_, RNA_def_property(func_, identifier, type, subtype)};
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Property
 * \{ */

template<typename Self> Self &PropertyBuilderBase<Self>::subtype(const PropertySubType subtype)
{
  RNA_def_property_subtype(prop_, subtype);
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::label(const char *label)
{
  prop_->name = label;
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::description(const char *description)
{
  prop_->description = description;
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::translation_context(const char *context)
{
  RNA_def_property_translation_context(prop_, context);
  return self();
}

template<typename Self>
Self &PropertyBuilderBase<Self>::icon(const int icon, const int consecutive)
{
  RNA_def_property_ui_icon(prop_, icon, consecutive);
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::flag(const PropertyFlag flag)
{
  RNA_def_property_flag(prop_, flag);
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::clear_flag(const PropertyFlag flag)
{
  RNA_def_property_clear_flag(prop_, flag);
  return self();
}

template<typename Self>
Self &PropertyBuilderBase<Self>::override_flag(const PropertyOverrideFlag flag)
{
  RNA_def_property_override_flag(prop_, flag);
  return self();
}

template<typename Self>
Self &PropertyBuilderBase<Self>::clear_override_flag(const PropertyOverrideFlag flag)
{
  RNA_def_property_override_clear_flag(prop_, flag);
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::parameter_flag(const ParameterFlag flag)
{
  RNA_def_parameter_flags(prop_, PropertyFlag(0), flag);
  return self();
}

template<typename Self>
Self &PropertyBuilderBase<Self>::clear_parameter_flag(const ParameterFlag flag)
{
  RNA_def_parameter_clear_flags(prop_, PropertyFlag(0), flag);
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::editable(const bool value)
{
  return value ? flag(PROP_EDITABLE) : clear_flag(PROP_EDITABLE);
}

template<typename Self> Self &PropertyBuilderBase<Self>::animatable(const bool value)
{
  return value ? flag(PROP_ANIMATABLE) : clear_flag(PROP_ANIMATABLE);
}

template<typename Self> Self &PropertyBuilderBase<Self>::hidden(const bool value)
{
  return value ? flag(PROP_HIDDEN) : clear_flag(PROP_HIDDEN);
}

template<typename Self> Self &PropertyBuilderBase<Self>::skip_save(const bool value)
{
  return value ? flag(PROP_SKIP_SAVE) : clear_flag(PROP_SKIP_SAVE);
}

template<typename Self> Self &PropertyBuilderBase<Self>::no_deg_update(const bool value)
{
  return value ? flag(PROP_NO_DEG_UPDATE) : clear_flag(PROP_NO_DEG_UPDATE);
}

template<typename Self> Self &PropertyBuilderBase<Self>::context_update(const bool value)
{
  return value ? flag(PROP_CONTEXT_UPDATE) : clear_flag(PROP_CONTEXT_UPDATE);
}

template<typename Self> Self &PropertyBuilderBase<Self>::deg_sync_only(const bool value)
{
  return value ? flag(PROP_DEG_SYNC_ONLY) : clear_flag(PROP_DEG_SYNC_ONLY);
}

template<typename Self> Self &PropertyBuilderBase<Self>::skip_preset(const bool value)
{
  return value ? flag(PROP_SKIP_PRESET) : clear_flag(PROP_SKIP_PRESET);
}

template<typename Self> Self &PropertyBuilderBase<Self>::library_editable(const bool value)
{
  return value ? flag(PROP_LIB_EXCEPTION) : clear_flag(PROP_LIB_EXCEPTION);
}

template<typename Self> Self &PropertyBuilderBase<Self>::idproperty(const bool value)
{
  return value ? flag(PROP_IDPROPERTY) : clear_flag(PROP_IDPROPERTY);
}

template<typename Self> Self &PropertyBuilderBase<Self>::force_geometry_eval(const bool value)
{
  return value ? flag(PROP_FORCE_GEOMETRY_EVAL) : clear_flag(PROP_FORCE_GEOMETRY_EVAL);
}

template<typename Self> Self &PropertyBuilderBase<Self>::force_undo(const bool value)
{
  return value ? flag(PROP_FORCE_UNDO) : clear_flag(PROP_FORCE_UNDO);
}

template<typename Self> Self &PropertyBuilderBase<Self>::registerable()
{
  return flag(PROP_REGISTER);
}

template<typename Self> Self &PropertyBuilderBase<Self>::registerable_optional()
{
  return flag(PROP_REGISTER_OPTIONAL);
}

template<typename Self> Self &PropertyBuilderBase<Self>::overridable_library(const bool value)
{
  return value ? override_flag(PROPOVERRIDE_OVERRIDABLE_LIBRARY) :
                 clear_override_flag(PROPOVERRIDE_OVERRIDABLE_LIBRARY);
}

template<typename Self> Self &PropertyBuilderBase<Self>::override_no_comparison(const bool value)
{
  return value ? override_flag(PROPOVERRIDE_NO_COMPARISON) :
                 clear_override_flag(PROPOVERRIDE_NO_COMPARISON);
}

template<typename Self> Self &PropertyBuilderBase<Self>::override_ignore(const bool value)
{
  return value ? override_flag(PROPOVERRIDE_IGNORE) : clear_override_flag(PROPOVERRIDE_IGNORE);
}

template<typename Self> Self &PropertyBuilderBase<Self>::required()
{
  return parameter_flag(PARM_REQUIRED);
}

template<typename Self> Self &PropertyBuilderBase<Self>::output()
{
  return parameter_flag(PARM_OUTPUT);
}

template<typename Self> Self &PropertyBuilderBase<Self>::pyfunc_register_optional()
{
  return parameter_flag(PARM_PYFUNC_REGISTER_OPTIONAL);
}

template<typename Self> Self &PropertyBuilderBase<Self>::tags(const int tags)
{
  RNA_def_property_tags(prop_, tags);
  return self();
}

template<typename Self>
Self &PropertyBuilderBase<Self>::path_template_type(
    const PropertyPathTemplateType path_template_type)
{
  RNA_def_property_path_template_type(prop_, path_template_type);
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::hide_from_ui_workaround()
{
  RNA_def_property_flag_hide_from_ui_workaround(prop_);
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::update(const int noteflag)
{
#ifdef RNA_RUNTIME
  RNA_def_property_update_notifier(prop_, noteflag);
#else
  RNA_def_property_update(prop_, noteflag, nullptr);
#endif
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::update(const RNAPropertyUpdateFunc func)
{
  RNA_def_property_update_runtime(prop_, func);
  return self();
}

template<typename Self>
Self &PropertyBuilderBase<Self>::update(const int noteflag, const RNAPropertyUpdateFunc func)
{
  RNA_def_property_update_runtime(prop_, func);
  RNA_def_property_update_notifier(prop_, noteflag);
  return self();
}

template<typename Self>
Self &PropertyBuilderBase<Self>::update(const RNAPropertyUpdateFuncWithContextAndProperty func)
{
  RNA_def_property_update_runtime_with_context_and_property(prop_, func);
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::function_return()
{
  BLI_assert(func_);
  RNA_def_function_return(func_, prop_);
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::function_output()
{
  BLI_assert(func_);
  RNA_def_function_output(func_, prop_);
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::py_data(void *py_data)
{
  RNA_def_py_data(prop_, py_data);
  return self();
}

#ifndef RNA_RUNTIME
template<typename Self>
Self &PropertyBuilderBase<Self>::deprecated(const char *note,
                                            const short version,
                                            const short removal_version)
{
  RNA_def_property_deprecated(prop_, note, version, removal_version);
  return self();
}

template<typename Self>
Self &PropertyBuilderBase<Self>::update(const int noteflag, const char *func)
{
  RNA_def_property_update(prop_, noteflag, func);
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::update(const char *func)
{
  RNA_def_property_update(prop_, 0, func);
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::editable_func(const char *editable)
{
  RNA_def_property_editable_func(prop_, editable);
  return self();
}

template<typename Self> Self &PropertyBuilderBase<Self>::ui_name_func(const char *name_func)
{
  RNA_def_property_ui_name_func(prop_, name_func);
  return self();
}

template<typename Self>
Self &PropertyBuilderBase<Self>::ui_description_func(const char *description_func)
{
  RNA_def_property_ui_description_func(prop_, description_func);
  return self();
}

template<typename Self>
Self &PropertyBuilderBase<Self>::override_funcs(const char *diff,
                                                const char *store,
                                                const char *apply)
{
  RNA_def_property_override_funcs(prop_, diff, store, apply);
  return self();
}
#endif

template class PropertyBuilderBase<PropertyBuilder>;
template class PropertyBuilderBase<BoolPropertyBuilder>;
template class PropertyBuilderBase<IntPropertyBuilder>;
template class PropertyBuilderBase<FloatPropertyBuilder>;
template class PropertyBuilderBase<BoolArrayPropertyBuilder>;
template class PropertyBuilderBase<IntArrayPropertyBuilder>;
template class PropertyBuilderBase<FloatArrayPropertyBuilder>;
template class PropertyBuilderBase<StringPropertyBuilder>;
template class PropertyBuilderBase<EnumPropertyBuilder>;
template class PropertyBuilderBase<PointerPropertyBuilder>;
template class PropertyBuilderBase<CollectionPropertyBuilder>;

/** \} */

/* -------------------------------------------------------------------- */
/** \name Array Properties
 * \{ */

BoolArrayPropertyBuilder StructBuilder::add_bool_array(const char *identifier,
                                                       const int length,
                                                       const PropertySubType subtype)
{
  return add_bool_array(identifier, Span<int>(&length, 1), subtype);
}

BoolArrayPropertyBuilder StructBuilder::add_bool_array(const char *identifier,
                                                       const Span<int> lengths,
                                                       const PropertySubType subtype)
{
  return {srna_, nullptr, def_array_property(srna_, identifier, PROP_BOOLEAN, subtype, lengths)};
}

IntArrayPropertyBuilder StructBuilder::add_int_array(const char *identifier,
                                                     const int length,
                                                     const PropertySubType subtype)
{
  return add_int_array(identifier, Span<int>(&length, 1), subtype);
}

IntArrayPropertyBuilder StructBuilder::add_int_array(const char *identifier,
                                                     const Span<int> lengths,
                                                     const PropertySubType subtype)
{
  return {srna_, nullptr, def_array_property(srna_, identifier, PROP_INT, subtype, lengths)};
}

FloatArrayPropertyBuilder StructBuilder::add_float_array(const char *identifier,
                                                         const int length,
                                                         const PropertySubType subtype)
{
  return add_float_array(identifier, Span<int>(&length, 1), subtype);
}

FloatArrayPropertyBuilder StructBuilder::add_float_array(const char *identifier,
                                                         const Span<int> lengths,
                                                         const PropertySubType subtype)
{
  return {srna_, nullptr, def_array_property(srna_, identifier, PROP_FLOAT, subtype, lengths)};
}

BoolArrayPropertyBuilder FunctionBuilder::add_bool_array(const char *identifier,
                                                         const int length,
                                                         const PropertySubType subtype)
{
  return add_bool_array(identifier, Span<int>(&length, 1), subtype);
}

BoolArrayPropertyBuilder FunctionBuilder::add_bool_array(const char *identifier,
                                                         const Span<int> lengths,
                                                         const PropertySubType subtype)
{
  return {nullptr, func_, def_array_property(func_, identifier, PROP_BOOLEAN, subtype, lengths)};
}

IntArrayPropertyBuilder FunctionBuilder::add_int_array(const char *identifier,
                                                       const int length,
                                                       const PropertySubType subtype)
{
  return add_int_array(identifier, Span<int>(&length, 1), subtype);
}

IntArrayPropertyBuilder FunctionBuilder::add_int_array(const char *identifier,
                                                       const Span<int> lengths,
                                                       const PropertySubType subtype)
{
  return {nullptr, func_, def_array_property(func_, identifier, PROP_INT, subtype, lengths)};
}

FloatArrayPropertyBuilder FunctionBuilder::add_float_array(const char *identifier,
                                                           const int length,
                                                           const PropertySubType subtype)
{
  return add_float_array(identifier, Span<int>(&length, 1), subtype);
}

FloatArrayPropertyBuilder FunctionBuilder::add_float_array(const char *identifier,
                                                           const Span<int> lengths,
                                                           const PropertySubType subtype)
{
  return {nullptr, func_, def_array_property(func_, identifier, PROP_FLOAT, subtype, lengths)};
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Boolean Property
 * \{ */

BoolPropertyBuilder::BoolPropertyBuilder(PropertyRNA *prop)
    : BoolPropertyBuilderBase(nullptr, nullptr, prop)
{
  BLI_assert(prop->type == PROP_BOOLEAN && prop->arraydimension == 0);
}

BoolArrayPropertyBuilder::BoolArrayPropertyBuilder(PropertyRNA *prop)
    : BoolPropertyBuilderBase(nullptr, nullptr, prop)
{
  BLI_assert(prop->type == PROP_BOOLEAN && prop->arraydimension != 0);
}

#ifndef RNA_RUNTIME
template<typename Self>
Self &BoolPropertyBuilderBase<Self>::funcs(const char *get, const char *set)
{
  RNA_def_property_boolean_funcs(prop_, get, set);
  return self();
}

template<typename Self> Self &BoolPropertyBuilderBase<Self>::default_func(const char *get_default)
{
  RNA_def_property_boolean_default_func(prop_, get_default);
  return self();
}

BoolPropertyBuilder &BoolPropertyBuilder::sdna(const char *member, const int64_t booleanbit)
{
  RNA_def_property_boolean_sdna(prop_, nullptr, member, booleanbit);
  return *this;
}

BoolPropertyBuilder &BoolPropertyBuilder::sdna_struct(const char *structname,
                                                      const char *member,
                                                      const int64_t booleanbit)
{
  RNA_def_property_boolean_sdna(prop_, structname, member, booleanbit);
  return *this;
}

BoolPropertyBuilder &BoolPropertyBuilder::sdna_negative(const char *member,
                                                        const int64_t booleanbit)
{
  RNA_def_property_boolean_negative_sdna(prop_, nullptr, member, booleanbit);
  return *this;
}

BoolPropertyBuilder &BoolPropertyBuilder::sdna_negative_struct(const char *structname,
                                                               const char *member,
                                                               const int64_t booleanbit)
{
  RNA_def_property_boolean_negative_sdna(prop_, structname, member, booleanbit);
  return *this;
}

BoolArrayPropertyBuilder &BoolArrayPropertyBuilder::sdna(const char *member,
                                                         const int64_t booleanbit)
{
  return sdna_struct(nullptr, member, booleanbit);
}

BoolArrayPropertyBuilder &BoolArrayPropertyBuilder::sdna_struct(const char *structname,
                                                                const char *member,
                                                                const int64_t booleanbit)
{
  def_array_property_sdna(
      prop_, [&]() { RNA_def_property_boolean_sdna(prop_, structname, member, booleanbit); });

  /* Testing a bit requires an array with that bit in each item. */
  PropertyDefRNA *dp = rna_find_struct_property_def(DefRNA.laststruct, prop_);
  if (DefRNA.verify && dp && booleanbit && dp->dnaarraylength < prop_->totarraylength) {
    CLOG_ERROR(&LOG,
               "\"%s.%s\", cannot define a bitflags boolean array wrapping a scalar DNA member. "
               "`sdna_bitset` should be used instead.",
               DefRNA.laststruct->identifier.c_str(),
               prop_->identifier.c_str());
    DefRNA.error = true;
  }
  return *this;
}

BoolArrayPropertyBuilder &BoolArrayPropertyBuilder::sdna_bitset(const char *member,
                                                                const int64_t booleanbit)
{
  const int length = prop_->totarraylength;
  def_array_property_sdna(prop_, [&]() {
    RNA_def_property_boolean_bitset_array_sdna(prop_, nullptr, member, booleanbit, length);
  });
  return *this;
}

BoolArrayPropertyBuilder &BoolArrayPropertyBuilder::editable_item_func(const char *editable)
{
  RNA_def_property_editable_array_func(prop_, editable);
  return *this;
}
#endif

BoolPropertyBuilder &BoolPropertyBuilder::default_value(const bool value)
{
  RNA_def_property_boolean_default(prop_, value);
  return *this;
}

BoolArrayPropertyBuilder &BoolArrayPropertyBuilder::default_value(const bool value)
{
  RNA_def_property_boolean_default(prop_, value);
  return *this;
}

BoolArrayPropertyBuilder &BoolArrayPropertyBuilder::default_value(const Span<bool> values)
{
  BoolPropertyRNA *bprop = reinterpret_cast<BoolPropertyRNA *>(prop_);
  bprop->defaultarray = def_property_default_array(prop_, bprop->defaultarray, values);
  return *this;
}

BoolArrayPropertyBuilder &BoolArrayPropertyBuilder::dynamic(const char *getlength)
{
  def_property_dynamic_array(prop_, getlength);
  return *this;
}

BoolPropertyBuilder &BoolPropertyBuilder::funcs(
    const BooleanPropertyGetFunc get,
    const BooleanPropertySetFunc set,
    const BooleanPropertyGetTransformFunc get_transform,
    const BooleanPropertySetTransformFunc set_transform)
{
  RNA_def_property_boolean_funcs_runtime(prop_, get, set, get_transform, set_transform);
  return *this;
}

BoolArrayPropertyBuilder &BoolArrayPropertyBuilder::funcs(
    const BooleanArrayPropertyGetFunc get,
    const BooleanArrayPropertySetFunc set,
    const BooleanArrayPropertyGetTransformFunc get_transform,
    const BooleanArrayPropertySetTransformFunc set_transform)
{
  RNA_def_property_boolean_array_funcs_runtime(prop_, get, set, get_transform, set_transform);
  return *this;
}

template class BoolPropertyBuilderBase<BoolPropertyBuilder>;
template class BoolPropertyBuilderBase<BoolArrayPropertyBuilder>;

/** \} */

/* -------------------------------------------------------------------- */
/** \name Int Property
 * \{ */

IntPropertyBuilder::IntPropertyBuilder(PropertyRNA *prop)
    : IntPropertyBuilderBase(nullptr, nullptr, prop)
{
  BLI_assert(prop->type == PROP_INT && prop->arraydimension == 0);
}

IntArrayPropertyBuilder::IntArrayPropertyBuilder(PropertyRNA *prop)
    : IntPropertyBuilderBase(nullptr, nullptr, prop)
{
  BLI_assert(prop->type == PROP_INT && prop->arraydimension != 0);
}

#ifndef RNA_RUNTIME
template<typename Self>
Self &IntPropertyBuilderBase<Self>::funcs(const char *get, const char *set, const char *range)
{
  RNA_def_property_int_funcs(prop_, get, set, range);
  return self();
}

template<typename Self> Self &IntPropertyBuilderBase<Self>::default_func(const char *get_default)
{
  RNA_def_property_int_default_func(prop_, get_default);
  return self();
}

IntPropertyBuilder &IntPropertyBuilder::sdna(const char *member)
{
  RNA_def_property_int_sdna(prop_, nullptr, member);
  return *this;
}

IntPropertyBuilder &IntPropertyBuilder::sdna_struct(const char *structname, const char *member)
{
  RNA_def_property_int_sdna(prop_, structname, member);
  return *this;
}

IntArrayPropertyBuilder &IntArrayPropertyBuilder::sdna(const char *member)
{
  return sdna_struct(nullptr, member);
}

IntArrayPropertyBuilder &IntArrayPropertyBuilder::sdna_struct(const char *structname,
                                                              const char *member)
{
  def_array_property_sdna(prop_, [&]() { RNA_def_property_int_sdna(prop_, structname, member); });
  return *this;
}

IntArrayPropertyBuilder &IntArrayPropertyBuilder::editable_item_func(const char *editable)
{
  RNA_def_property_editable_array_func(prop_, editable);
  return *this;
}
#endif

IntPropertyBuilder &IntPropertyBuilder::default_value(const int value)
{
  RNA_def_property_int_default(prop_, value);
  return *this;
}

IntArrayPropertyBuilder &IntArrayPropertyBuilder::default_value(const int value)
{
  RNA_def_property_int_default(prop_, value);
  return *this;
}

IntArrayPropertyBuilder &IntArrayPropertyBuilder::default_value(const Span<int> values)
{
  IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop_);
  iprop->defaultarray = def_property_default_array(prop_, iprop->defaultarray, values);
  return *this;
}

IntArrayPropertyBuilder &IntArrayPropertyBuilder::dynamic(const char *getlength)
{
  def_property_dynamic_array(prop_, getlength);
  return *this;
}

template<typename Self> Self &IntPropertyBuilderBase<Self>::range(const int min, const int max)
{
  RNA_def_property_range(prop_, min, max);
  return self();
}

template<typename Self>
Self &IntPropertyBuilderBase<Self>::soft_range(const int min, const int max)
{
  IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop_);
  RNA_def_property_ui_range(prop_, min, max, iprop->step, 0);
  return self();
}

template<typename Self> Self &IntPropertyBuilderBase<Self>::step(const int step)
{
  IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop_);
  RNA_def_property_ui_range(prop_, iprop->softmin, iprop->softmax, step, 0);
  return self();
}

template<typename Self>
Self &IntPropertyBuilderBase<Self>::scale_type(const PropertyScaleType scale_type)
{
  RNA_def_property_ui_scale_type(prop_, scale_type);
  return self();
}

IntPropertyBuilder &IntPropertyBuilder::funcs(const IntPropertyGetFunc get,
                                              const IntPropertySetFunc set,
                                              const IntPropertyRangeFunc range,
                                              const IntPropertyGetTransformFunc get_transform,
                                              const IntPropertySetTransformFunc set_transform)
{
  RNA_def_property_int_funcs_runtime(prop_, get, set, range, get_transform, set_transform);
  return *this;
}

IntArrayPropertyBuilder &IntArrayPropertyBuilder::funcs(
    const IntArrayPropertyGetFunc get,
    const IntArrayPropertySetFunc set,
    const IntPropertyRangeFunc range,
    const IntArrayPropertyGetTransformFunc get_transform,
    const IntArrayPropertySetTransformFunc set_transform)
{
  RNA_def_property_int_array_funcs_runtime(prop_, get, set, range, get_transform, set_transform);
  return *this;
}

template<typename Self> Self &IntPropertyBuilderBase<Self>::proportional(const bool value)
{
  return value ? flag(PROP_PROPORTIONAL) : clear_flag(PROP_PROPORTIONAL);
}

template<typename Self> Self &IntPropertyBuilderBase<Self>::textedit_update(const bool value)
{
  return value ? flag(PROP_TEXTEDIT_UPDATE) : clear_flag(PROP_TEXTEDIT_UPDATE);
}

IntArrayPropertyBuilder &IntArrayPropertyBuilder::py_copy()
{
  return flag(PROP_THICK_WRAP);
}

template class IntPropertyBuilderBase<IntPropertyBuilder>;
template class IntPropertyBuilderBase<IntArrayPropertyBuilder>;

/** \} */

/* -------------------------------------------------------------------- */
/** \name Float Property
 * \{ */

FloatPropertyBuilder::FloatPropertyBuilder(PropertyRNA *prop)
    : FloatPropertyBuilderBase(nullptr, nullptr, prop)
{
  BLI_assert(prop->type == PROP_FLOAT && prop->arraydimension == 0);
}

FloatArrayPropertyBuilder::FloatArrayPropertyBuilder(PropertyRNA *prop)
    : FloatPropertyBuilderBase(nullptr, nullptr, prop)
{
  BLI_assert(prop->type == PROP_FLOAT && prop->arraydimension != 0);
}

#ifndef RNA_RUNTIME
template<typename Self>
Self &FloatPropertyBuilderBase<Self>::funcs(const char *get,
                                            const char *set,
                                            const char *range,
                                            const char *precision)
{
  RNA_def_property_float_funcs(prop_, get, set, range, precision);
  return self();
}

template<typename Self> Self &FloatPropertyBuilderBase<Self>::default_func(const char *get_default)
{
  RNA_def_property_float_default_func(prop_, get_default);
  return self();
}

FloatPropertyBuilder &FloatPropertyBuilder::sdna(const char *member)
{
  RNA_def_property_float_sdna(prop_, nullptr, member);
  return *this;
}

FloatPropertyBuilder &FloatPropertyBuilder::sdna_struct(const char *structname, const char *member)
{
  RNA_def_property_float_sdna(prop_, structname, member);
  return *this;
}

FloatArrayPropertyBuilder &FloatArrayPropertyBuilder::sdna(const char *member)
{
  return sdna_struct(nullptr, member);
}

FloatArrayPropertyBuilder &FloatArrayPropertyBuilder::sdna_struct(const char *structname,
                                                                  const char *member)
{
  def_array_property_sdna(prop_,
                          [&]() { RNA_def_property_float_sdna(prop_, structname, member); });
  return *this;
}

FloatArrayPropertyBuilder &FloatArrayPropertyBuilder::editable_item_func(const char *editable)
{
  RNA_def_property_editable_array_func(prop_, editable);
  return *this;
}
#endif

FloatPropertyBuilder &FloatPropertyBuilder::default_value(const float value)
{
  RNA_def_property_float_default(prop_, value);
  return *this;
}

FloatArrayPropertyBuilder &FloatArrayPropertyBuilder::default_value(const float value)
{
  RNA_def_property_float_default(prop_, value);
  return *this;
}

FloatArrayPropertyBuilder &FloatArrayPropertyBuilder::default_value(const Span<float> values)
{
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop_);
  fprop->defaultarray = def_property_default_array(prop_, fprop->defaultarray, values);
  return *this;
}

FloatArrayPropertyBuilder &FloatArrayPropertyBuilder::dynamic(const char *getlength)
{
  def_property_dynamic_array(prop_, getlength);
  return *this;
}

template<typename Self>
Self &FloatPropertyBuilderBase<Self>::range(const float min, const float max)
{
  RNA_def_property_range(prop_, min, max);
  return self();
}

template<typename Self>
Self &FloatPropertyBuilderBase<Self>::soft_range(const float min, const float max)
{
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop_);
  RNA_def_property_ui_range(prop_, min, max, fprop->step, fprop->precision);
  return self();
}

template<typename Self> Self &FloatPropertyBuilderBase<Self>::step(const float step)
{
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop_);
  RNA_def_property_ui_range(prop_, fprop->softmin, fprop->softmax, step, fprop->precision);
  return self();
}

template<typename Self> Self &FloatPropertyBuilderBase<Self>::precision(const int precision)
{
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop_);
  RNA_def_property_ui_range(prop_, fprop->softmin, fprop->softmax, fprop->step, precision);
  return self();
}

template<typename Self>
Self &FloatPropertyBuilderBase<Self>::scale_type(const PropertyScaleType scale_type)
{
  RNA_def_property_ui_scale_type(prop_, scale_type);
  return self();
}

FloatPropertyBuilder &FloatPropertyBuilder::funcs(
    const FloatPropertyGetFunc get,
    const FloatPropertySetFunc set,
    const FloatPropertyRangeFunc range,
    const FloatPropertyGetTransformFunc get_transform,
    const FloatPropertySetTransformFunc set_transform)
{
  RNA_def_property_float_funcs_runtime(prop_, get, set, range, get_transform, set_transform);
  return *this;
}

FloatArrayPropertyBuilder &FloatArrayPropertyBuilder::funcs(
    const FloatArrayPropertyGetFunc get,
    const FloatArrayPropertySetFunc set,
    const FloatPropertyRangeFunc range,
    const FloatArrayPropertyGetTransformFunc get_transform,
    const FloatArrayPropertySetTransformFunc set_transform)
{
  RNA_def_property_float_array_funcs_runtime(prop_, get, set, range, get_transform, set_transform);
  return *this;
}

template<typename Self> Self &FloatPropertyBuilderBase<Self>::proportional(const bool value)
{
  return value ? flag(PROP_PROPORTIONAL) : clear_flag(PROP_PROPORTIONAL);
}

template<typename Self> Self &FloatPropertyBuilderBase<Self>::textedit_update(const bool value)
{
  return value ? flag(PROP_TEXTEDIT_UPDATE) : clear_flag(PROP_TEXTEDIT_UPDATE);
}

FloatArrayPropertyBuilder &FloatArrayPropertyBuilder::py_copy()
{
  return flag(PROP_THICK_WRAP);
}

template class FloatPropertyBuilderBase<FloatPropertyBuilder>;
template class FloatPropertyBuilderBase<FloatArrayPropertyBuilder>;

/** \} */

/* -------------------------------------------------------------------- */
/** \name String Property
 * \{ */

StringPropertyBuilder::StringPropertyBuilder(PropertyRNA *prop)
    : PropertyBuilderBase(nullptr, nullptr, prop)
{
  BLI_assert(prop->type == PROP_STRING);
}

#ifndef RNA_RUNTIME
StringPropertyBuilder &StringPropertyBuilder::sdna(const char *member)
{
  RNA_def_property_string_sdna(prop_, nullptr, member);
  return *this;
}

StringPropertyBuilder &StringPropertyBuilder::sdna_struct(const char *structname,
                                                          const char *member)
{
  RNA_def_property_string_sdna(prop_, structname, member);
  return *this;
}

StringPropertyBuilder &StringPropertyBuilder::funcs(const char *get,
                                                    const char *length,
                                                    const char *set)
{
  RNA_def_property_string_funcs(prop_, get, length, set);
  return *this;
}

StringPropertyBuilder &StringPropertyBuilder::search_func(
    const char *search, const eStringPropertySearchFlag search_flag)
{
  RNA_def_property_string_search_func(prop_, search, search_flag);
  return *this;
}

StringPropertyBuilder &StringPropertyBuilder::filepath_filter_func(const char *filter)
{
  RNA_def_property_string_filepath_filter_func(prop_, filter);
  return *this;
}

StringPropertyBuilder &StringPropertyBuilder::default_func(const char *get_default)
{
  RNA_def_property_string_default_func(prop_, get_default);
  return *this;
}
#endif

StringPropertyBuilder &StringPropertyBuilder::maxlength(const int maxlength)
{
  RNA_def_property_string_maxlength(prop_, maxlength);
  return *this;
}

StringPropertyBuilder &StringPropertyBuilder::default_value(const char *value)
{
  if (value) {
    RNA_def_property_string_default(prop_, value);
  }
  return *this;
}

StringPropertyBuilder &StringPropertyBuilder::name_property(const bool allow_replace)
{
  BLI_assert(srna_);
  RNA_def_struct_name_property(srna_, prop_, allow_replace);
  return *this;
}

StringPropertyBuilder &StringPropertyBuilder::funcs(
    const StringPropertyGetFunc get,
    const StringPropertyLengthFunc length,
    const StringPropertySetFunc set,
    const StringPropertyGetTransformFunc get_transform,
    const StringPropertySetTransformFunc set_transform)
{
  RNA_def_property_string_funcs_runtime(prop_, get, length, set, get_transform, set_transform);
  return *this;
}

StringPropertyBuilder &StringPropertyBuilder::search_func(
    const StringPropertySearchFunc search, const eStringPropertySearchFlag search_flag)
{
  RNA_def_property_string_search_func_runtime(prop_, search, search_flag);
  return *this;
}

StringPropertyBuilder &StringPropertyBuilder::never_null(const bool value)
{
  return value ? flag(PROP_NEVER_NULL) : clear_flag(PROP_NEVER_NULL);
}

StringPropertyBuilder &StringPropertyBuilder::never_unlink(const bool value)
{
  return value ? flag(PROP_NEVER_UNLINK) : clear_flag(PROP_NEVER_UNLINK);
}

StringPropertyBuilder &StringPropertyBuilder::path_output(const bool value)
{
  return value ? flag(PROP_PATH_OUTPUT) : clear_flag(PROP_PATH_OUTPUT);
}

StringPropertyBuilder &StringPropertyBuilder::path_supports_blend_relative(const bool value)
{
  return value ? flag(PROP_PATH_SUPPORTS_BLEND_RELATIVE) :
                 clear_flag(PROP_PATH_SUPPORTS_BLEND_RELATIVE);
}

StringPropertyBuilder &StringPropertyBuilder::path_supports_templates(const bool value)
{
  return value ? flag(PROP_PATH_SUPPORTS_TEMPLATES) : clear_flag(PROP_PATH_SUPPORTS_TEMPLATES);
}

StringPropertyBuilder &StringPropertyBuilder::textedit_update(const bool value)
{
  return value ? flag(PROP_TEXTEDIT_UPDATE) : clear_flag(PROP_TEXTEDIT_UPDATE);
}

StringPropertyBuilder &StringPropertyBuilder::buffer(const int maxlength)
{
  return flag(PROP_THICK_WRAP).maxlength(maxlength);
}

StringPropertyBuilder &StringPropertyBuilder::allocated()
{
  return flag(PROP_DYNAMIC);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Enum Property
 * \{ */

EnumPropertyBuilder::EnumPropertyBuilder(PropertyRNA *prop)
    : PropertyBuilderBase(nullptr, nullptr, prop)
{
  BLI_assert(prop->type == PROP_ENUM);
}

#ifndef RNA_RUNTIME
EnumPropertyBuilder &EnumPropertyBuilder::sdna(const char *member)
{
  RNA_def_property_enum_sdna(prop_, nullptr, member);
  return *this;
}

EnumPropertyBuilder &EnumPropertyBuilder::sdna_struct(const char *structname, const char *member)
{
  RNA_def_property_enum_sdna(prop_, structname, member);
  return *this;
}

EnumPropertyBuilder &EnumPropertyBuilder::sdna_bitflag(const char *member)
{
  RNA_def_property_enum_bitflag_sdna(prop_, nullptr, member);
  return *this;
}

EnumPropertyBuilder &EnumPropertyBuilder::funcs(const char *get, const char *set, const char *item)
{
  RNA_def_property_enum_funcs(prop_, get, set, item);
  return *this;
}

EnumPropertyBuilder &EnumPropertyBuilder::default_func(const char *get_default)
{
  RNA_def_property_enum_default_func(prop_, get_default);
  return *this;
}
#endif

EnumPropertyBuilder &EnumPropertyBuilder::items(const EnumPropertyItem *items)
{
  RNA_def_property_enum_items(prop_, items);
  return *this;
}

EnumPropertyBuilder &EnumPropertyBuilder::native_type(const char *native_enum_type)
{
  RNA_def_property_enum_native_type(prop_, native_enum_type);
  return *this;
}

EnumPropertyBuilder &EnumPropertyBuilder::default_value(const int value)
{
  RNA_def_property_enum_default(prop_, value);
  return *this;
}

EnumPropertyBuilder &EnumPropertyBuilder::funcs(const EnumPropertyGetFunc get,
                                                const EnumPropertySetFunc set,
                                                const EnumPropertyItemFunc item,
                                                const EnumPropertyGetTransformFunc get_transform,
                                                const EnumPropertySetTransformFunc set_transform)
{
  RNA_def_property_enum_funcs_runtime(prop_, get, set, item, get_transform, set_transform);
  return *this;
}

EnumPropertyBuilder &EnumPropertyBuilder::items_func(const EnumPropertyItemFunc item)
{
  RNA_def_enum_funcs(prop_, item);
  return *this;
}

EnumPropertyBuilder &EnumPropertyBuilder::enum_no_translate(const bool value)
{
  return value ? flag(PROP_ENUM_NO_TRANSLATE) : clear_flag(PROP_ENUM_NO_TRANSLATE);
}

EnumPropertyBuilder &EnumPropertyBuilder::enum_no_context(const bool value)
{
  return value ? flag(PROP_ENUM_NO_CONTEXT) : clear_flag(PROP_ENUM_NO_CONTEXT);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Pointer Property
 * \{ */

PointerPropertyBuilder::PointerPropertyBuilder(PropertyRNA *prop)
    : PropertyBuilderBase(nullptr, nullptr, prop)
{
  BLI_assert(prop->type == PROP_POINTER);
}

#ifndef RNA_RUNTIME
PointerPropertyBuilder &PointerPropertyBuilder::sdna(const char *member)
{
  RNA_def_property_pointer_sdna(prop_, nullptr, member);
  return *this;
}

PointerPropertyBuilder &PointerPropertyBuilder::sdna_struct(const char *structname,
                                                            const char *member)
{
  RNA_def_property_pointer_sdna(prop_, structname, member);
  return *this;
}

PointerPropertyBuilder &PointerPropertyBuilder::struct_type(const char *type)
{
  RNA_def_property_struct_type(prop_, type);
  return *this;
}

PointerPropertyBuilder &PointerPropertyBuilder::funcs(const char *get,
                                                      const char *set,
                                                      const char *type_fn,
                                                      const char *poll)
{
  RNA_def_property_pointer_funcs(prop_, get, set, type_fn, poll);
  return *this;
}
#endif

PointerPropertyBuilder &PointerPropertyBuilder::srna(const char *type)
{
  RNA_def_property_srna(prop_, type);
  return *this;
}

#ifdef RNA_RUNTIME
PointerPropertyBuilder &PointerPropertyBuilder::struct_type(StructRNA *type)
{
  RNA_def_property_struct_runtime(srna_ ? static_cast<void *>(srna_) : func_, prop_, type);
  /* Same as #RNA_def_pointer_runtime. */
  if (type->flag & STRUCT_ID) {
    RNA_def_property_flag(prop_, PROP_EDITABLE);
  }
  return *this;
}
#endif

PointerPropertyBuilder &PointerPropertyBuilder::funcs(const PointerPropertyGetFunc get,
                                                      const PointerPropertySetFunc set,
                                                      const PointerPropertyTypeFunc type_fn)
{
  RNA_def_property_pointer_funcs_runtime(prop_, get, set, type_fn);
  return *this;
}

PointerPropertyBuilder &PointerPropertyBuilder::default_session_uid(const uint32_t id_session_uid)
{
  RNA_def_property_pointer_default_runtime(prop_, id_session_uid);
  return *this;
}

PointerPropertyBuilder &PointerPropertyBuilder::poll(const void *func)
{
  RNA_def_property_poll_runtime(prop_, func);
  return *this;
}

PointerPropertyBuilder &PointerPropertyBuilder::never_null(const bool value)
{
  return value ? flag(PROP_NEVER_NULL) : clear_flag(PROP_NEVER_NULL);
}

PointerPropertyBuilder &PointerPropertyBuilder::never_unlink(const bool value)
{
  return value ? flag(PROP_NEVER_UNLINK) : clear_flag(PROP_NEVER_UNLINK);
}

PointerPropertyBuilder &PointerPropertyBuilder::no_ownership(const bool value)
{
  return value ? flag(PROP_PTR_NO_OWNERSHIP) : clear_flag(PROP_PTR_NO_OWNERSHIP);
}

PointerPropertyBuilder &PointerPropertyBuilder::id_self_check(const bool value)
{
  return value ? flag(PROP_ID_SELF_CHECK) : clear_flag(PROP_ID_SELF_CHECK);
}

PointerPropertyBuilder &PointerPropertyBuilder::id_refcount(const bool value)
{
  return value ? flag(PROP_ID_REFCOUNT) : clear_flag(PROP_ID_REFCOUNT);
}

PointerPropertyBuilder &PointerPropertyBuilder::rna_pointer()
{
  return parameter_flag(PARM_RNAPTR);
}

PointerPropertyBuilder &PointerPropertyBuilder::rna_pointer_ref()
{
  /* #PROP_THICK_WRAP is set by default for pointer parameters, to store a copy. */
  return parameter_flag(PARM_RNAPTR).clear_flag(PROP_THICK_WRAP);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Collection Property
 * \{ */

CollectionPropertyBuilder::CollectionPropertyBuilder(PropertyRNA *prop)
    : PropertyBuilderBase(nullptr, nullptr, prop)
{
  BLI_assert(prop->type == PROP_COLLECTION);
}

#ifndef RNA_RUNTIME
CollectionPropertyBuilder &CollectionPropertyBuilder::sdna(const char *member,
                                                           const char *length_member)
{
  RNA_def_property_collection_sdna(prop_, nullptr, member, length_member);
  return *this;
}

CollectionPropertyBuilder &CollectionPropertyBuilder::struct_type(const char *type)
{
  RNA_def_property_struct_type(prop_, type);
  return *this;
}

CollectionPropertyBuilder &CollectionPropertyBuilder::funcs(const char *begin,
                                                            const char *next,
                                                            const char *end,
                                                            const char *get,
                                                            const char *length,
                                                            const char *lookupint,
                                                            const char *lookupstring,
                                                            const char *assignint)
{
  RNA_def_property_collection_funcs(
      prop_, begin, next, end, get, length, lookupint, lookupstring, assignint);
  return *this;
}
#endif

CollectionPropertyBuilder &CollectionPropertyBuilder::srna(const char *type)
{
  RNA_def_property_srna(prop_, type);
  return *this;
}

#ifdef RNA_RUNTIME
CollectionPropertyBuilder &CollectionPropertyBuilder::struct_type(StructRNA *type)
{
  RNA_def_property_struct_runtime(srna_ ? static_cast<void *>(srna_) : func_, prop_, type);
  return *this;
}
#endif

CollectionPropertyBuilder &CollectionPropertyBuilder::never_null(const bool value)
{
  return value ? flag(PROP_NEVER_NULL) : clear_flag(PROP_NEVER_NULL);
}

CollectionPropertyBuilder &CollectionPropertyBuilder::no_ownership(const bool value)
{
  return value ? flag(PROP_PTR_NO_OWNERSHIP) : clear_flag(PROP_PTR_NO_OWNERSHIP);
}

CollectionPropertyBuilder &CollectionPropertyBuilder::override_library_insertion(const bool value)
{
  return value ? override_flag(PROPOVERRIDE_LIBRARY_INSERTION) :
                 clear_override_flag(PROPOVERRIDE_LIBRARY_INSERTION);
}

CollectionPropertyBuilder &CollectionPropertyBuilder::override_no_prop_name(const bool value)
{
  return value ? override_flag(PROPOVERRIDE_NO_PROP_NAME) :
                 clear_override_flag(PROPOVERRIDE_NO_PROP_NAME);
}

/** \} */

}  // namespace blender::rna
