/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup RNA
 *
 * Functions used during preprocess and runtime, for defining the RNA.
 */

#include <float.h>
#include <inttypes.h>
#include <limits.h>

#include "DNA_listBase.h"

#include "RNA_types.hh"

namespace blender {

#ifdef UNIT_TEST
#  define RNA_MAX_ARRAY_LENGTH 64
#else
#  define RNA_MAX_ARRAY_LENGTH 64
#endif

#define RNA_MAX_ARRAY_DIMENSION 3

/* Blender RNA */

BlenderRNA *RNA_create();
/**
 * Create a container for RNA types that are defined at runtime (in contrast to the main global
 * #BlenderRNA which contains RNA types defined at startup from static data).
 */
BlenderRNA *RNA_create_runtime();
void RNA_define_free(BlenderRNA *brna);
void RNA_free(BlenderRNA *brna);

/**
 * Tell the RNA maker to check whether the property exists in the matching DNA structure,
 *
 * When in DNA, RNA generates automatically the accessors code. Otherwise, you
 * have to give it explicit getters/setters/etc. By default, the RNA maker will
 * error if it cannot find the corresponding DNA properties; this is what can be
 * turned off with this function.
 *
 * This is used to generate RNA structs that do not (directly) match any DNA
 * data, passing `false` as parameter at the beginning of the struct definition,
 * and then calling it again at the end with `true` to restore default 'check
 * DNA' behavior.
 */
void RNA_define_verify_sdna(bool verify);
void RNA_define_animate_sdna(bool animate);
void RNA_define_fallback_property_update(int noteflag, const char *updatefunc);
/**
 * Properties defined when this is enabled are lib-overridable by default
 * (except for Pointer ones).
 */
void RNA_define_lib_overridable(bool make_overridable);

void RNA_init();
void RNA_bpy_exit();
void RNA_exit();

/* Struct */

void RNA_struct_free_extension(StructRNA *srna, ExtensionRNA *rna_ext);
void RNA_struct_free(BlenderRNA *brna, StructRNA *srna);

typedef void StructOrFunctionRNA;

/* Dynamic Enums
 * strings are not freed, assumed pointing to static location. */

void RNA_enum_item_add(EnumPropertyItem **items, int *totitem, const EnumPropertyItem *item);
void RNA_enum_item_add_separator(EnumPropertyItem **items, int *totitem);
void RNA_enum_items_add(EnumPropertyItem **items, int *totitem, const EnumPropertyItem *item);
void RNA_enum_items_add_value(EnumPropertyItem **items,
                              int *totitem,
                              const EnumPropertyItem *item,
                              int value);
void RNA_enum_item_end(EnumPropertyItem **items, int *totitem);

/* Memory management */

void RNA_def_struct_duplicate_pointers(BlenderRNA *brna, StructRNA *srna);
void RNA_def_struct_free_pointers(BlenderRNA *brna, StructRNA *srna);
void RNA_def_func_duplicate_pointers(FunctionRNA *func);
void RNA_def_func_free_pointers(FunctionRNA *func);
void RNA_def_property_duplicate_pointers(StructOrFunctionRNA *cont_, PropertyRNA *prop);
void RNA_def_property_free_pointers(PropertyRNA *prop);
int RNA_def_property_free_identifier(StructOrFunctionRNA *cont_, const char *identifier);

int RNA_def_property_free_identifier_deferred_prepare(StructOrFunctionRNA *cont_,
                                                      const char *identifier,
                                                      void **handle);
void RNA_def_property_free_identifier_deferred_finish(StructOrFunctionRNA *cont_, void *handle);

void RNA_def_property_free_pointers_set_py_data_callback(
    void (*py_data_clear_fn)(PropertyRNA *prop));

/* Utilities. */

const char *RNA_property_typename(PropertyType type);

bool RNA_validate_identifier(const char *identifier,
                             bool is_property,
                             const char **r_error = nullptr);
void RNA_identifier_sanitize(char *identifier, bool is_property);
void RNA_identifier_sanitize(std::string &identifier, bool is_property);

/** Change the length of an existing one-dimensional array property. */
void RNA_def_property_array_length_set(PropertyRNA *prop, int length);

/* Common arguments for defaults. */

extern const float rna_default_axis_angle[4];
extern const float rna_default_quaternion[4];
extern const float rna_default_scale_3d[3];

/** Maximum size for dynamic defined type descriptors, this value is arbitrary. */
#define RNA_DYN_DESCR_MAX 1024

}  // namespace blender
