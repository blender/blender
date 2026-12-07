/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

/* Defines a structure with properties used for array manipulation tests in BPY. */

#include <cstdlib>
#include <cstring>

#include "rna_internal.hh"

namespace blender {

#ifdef RNA_RUNTIME

#  ifdef ARRAY_SIZE
#    undef ARRAY_SIZE
#  endif

#  define ARRAY_SIZE 3
#  define DYNAMIC_ARRAY_SIZE 64
#  define MARRAY_DIM [3][4][5]
#  define MARRAY_TOTDIM 3
#  define MARRAY_DIMSIZE 4, 5
#  define MARRAY_SIZE(type) (sizeof(type MARRAY_DIM) / sizeof(type))
#  define DYNAMIC_MARRAY_DIM [3][4][5]
#  define DYNAMIC_MARRAY_SIZE(type) (sizeof(type DYNAMIC_MARRAY_DIM) / sizeof(type))

#  ifdef UNIT_TEST

#    define DEF_VARS(type, prefix) \
      static type prefix##arr[ARRAY_SIZE]; \
      static type prefix##darr[DYNAMIC_ARRAY_SIZE]; \
      static int prefix##darr_len = ARRAY_SIZE; \
      static type prefix##marr MARRAY_DIM; \
      static type prefix##dmarr DYNAMIC_MARRAY_DIM; \
      static int prefix##dmarr_len = sizeof(prefix##dmarr); \
      (void)0

#    define DEF_GET_SET(type, arr) \
      void rna_Test_##arr##_get(PointerRNA *ptr, type *values) \
      { \
        memcpy(values, arr, sizeof(arr)); \
      } \
\
      void rna_Test_##arr##_set(PointerRNA *ptr, const type *values) \
      { \
        memcpy(arr, values, sizeof(arr)); \
      } \
      ((void)0)

#    define DEF_GET_SET_LEN(arr, max) \
      static int rna_Test_##arr##_get_length(PointerRNA *ptr) \
      { \
        return arr##_len; \
      } \
\
      static int rna_Test_##arr##_set_length(PointerRNA *ptr, int length) \
      { \
        if (length > max) { \
          return 0; \
        } \
        arr##_len = length; \
\
        return 1; \
      } \
      ((void)0)

DEF_VARS(float, f);
DEF_VARS(int, i);
DEF_VARS(int, b);

DEF_GET_SET(float, farr);
DEF_GET_SET(int, iarr);
DEF_GET_SET(int, barr);

DEF_GET_SET(float, fmarr);
DEF_GET_SET(int, imarr);
DEF_GET_SET(int, bmarr);

DEF_GET_SET(float, fdarr);
DEF_GET_SET_LEN(fdarr, DYNAMIC_ARRAY_SIZE);
DEF_GET_SET(int, idarr);
DEF_GET_SET_LEN(idarr, DYNAMIC_ARRAY_SIZE);
DEF_GET_SET(int, bdarr);
DEF_GET_SET_LEN(bdarr, DYNAMIC_ARRAY_SIZE);

DEF_GET_SET(float, fdmarr);
DEF_GET_SET_LEN(fdmarr, DYNAMIC_MARRAY_SIZE(float));
DEF_GET_SET(int, idmarr);
DEF_GET_SET_LEN(idmarr, DYNAMIC_MARRAY_SIZE(int));
DEF_GET_SET(int, bdmarr);
DEF_GET_SET_LEN(bdmarr, DYNAMIC_MARRAY_SIZE(int));

#  endif

#else

void RNA_def_test(BlenderRNA *brna)
{
#  ifdef UNIT_TEST
  const int dimsize[] = {MARRAY_DIMSIZE};

  rna::StructBuilder srna = rna::add_struct(brna, "Test");
  srna.sdna("Test");

  srna.add_float_array("farr", ARRAY_SIZE)
      .label("farr")
      .description("float array")
      .soft_range(0.0f, 0.0f)
      .step(1)
      .funcs("rna_Test_farr_get", "rna_Test_farr_set");

  srna.add_int_array("iarr", ARRAY_SIZE)
      .label("iarr")
      .description("int array")
      .soft_range(0, 0)
      .funcs("rna_Test_iarr_get", "rna_Test_iarr_set");

  srna.add_bool_array("barr", ARRAY_SIZE)
      .label("barr")
      .description("boolean array")
      .funcs("rna_Test_barr_get", "rna_Test_barr_set");

  /* dynamic arrays */

  srna.add_float_array("fdarr", DYNAMIC_ARRAY_SIZE)
      .label("fdarr")
      .description("dynamic float array")
      .soft_range(0.0f, 0.0f)
      .step(1)
      .dynamic("rna_Test_fdarr_get_length", "rna_Test_fdarr_set_length")
      .funcs("rna_Test_fdarr_get", "rna_Test_fdarr_set");

  srna.add_int_array("idarr", DYNAMIC_ARRAY_SIZE)
      .label("idarr")
      .description("int array")
      .soft_range(0, 0)
      .dynamic("rna_Test_idarr_get_length", "rna_Test_idarr_set_length")
      .funcs("rna_Test_idarr_get", "rna_Test_idarr_set");

  srna.add_bool_array("bdarr", DYNAMIC_ARRAY_SIZE)
      .label("bdarr")
      .description("boolean array")
      .dynamic("rna_Test_bdarr_get_length", "rna_Test_bdarr_set_length")
      .funcs("rna_Test_bdarr_get", "rna_Test_bdarr_set");

  /* multidimensional arrays */

  srna.add_float_array("fmarr", Span<int>(dimsize, MARRAY_TOTDIM))
      .funcs("rna_Test_fmarr_get", "rna_Test_fmarr_set", nullptr);

  srna.add_int_array("imarr", Span<int>(dimsize, MARRAY_TOTDIM))
      .funcs("rna_Test_imarr_get", "rna_Test_imarr_set", nullptr);

  srna.add_bool_array("bmarr", Span<int>(dimsize, MARRAY_TOTDIM))
      .funcs("rna_Test_bmarr_get", "rna_Test_bmarr_set");

  /* dynamic multidimensional arrays */

  srna.add_float_array("fdmarr", Span<int>(dimsize, MARRAY_TOTDIM))
      .dynamic("rna_Test_fdmarr_get_length", "rna_Test_fdmarr_set_length")
      .funcs("rna_Test_fdmarr_get", "rna_Test_fdmarr_set", nullptr);

  srna.add_int_array("idmarr", Span<int>(dimsize, MARRAY_TOTDIM))
      .dynamic("rna_Test_idmarr_get_length", "rna_Test_idmarr_set_length")
      .funcs("rna_Test_idmarr_get", "rna_Test_idmarr_set", nullptr);

  srna.add_bool_array("bdmarr", Span<int>(dimsize, MARRAY_TOTDIM))
      .dynamic("rna_Test_bdmarr_get_length", "rna_Test_bdmarr_set_length")
      .funcs("rna_Test_bdmarr_get", "rna_Test_bdmarr_set");
#  else
  (void)brna;
#  endif
}

#endif /* RNA_RUNTIME */

}  // namespace blender
