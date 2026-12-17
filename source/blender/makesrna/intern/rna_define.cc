/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "BLI_string_ref.hh"
#include "MEM_guardedalloc.h"

#include "DNA_sdna_type_ids.hh"

#include "BLI_asan.hh"
#include "BLI_function_ref.hh"
#include "BLI_listbase.hh"
#include "BLI_math_bits.hh"
#include "BLI_string.hh"
#include "BLI_utildefines.hh"

#include "BKE_blender_version.h" /* For #BLENDER_VERSION deprecation warnings. */

#include "BLT_translation.hh"

#include "UI_interface.hh" /* For things like UI_PRECISION_FLOAT_MAX... */

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_types.hh"

#include "rna_internal.hh"

#include "CLG_log.h"

#ifdef RNA_RUNTIME
#  include "RNA_prototypes.hh"
#  ifdef WITH_PYTHON
#    include "BPY_extern.hh"
#  endif
#else
#  include "dna_parse.h"
#  include "dna_utils.h"
#  include "rna_defaults.hh"
#endif

static CLG_LogRef LOG = {"rna.define"};

namespace blender {

#ifndef NDEBUG
#  define ASSERT_SOFT_HARD_LIMITS \
    if (softmin < hardmin || softmax > hardmax) { \
      CLOG_ERROR(&LOG, "error with soft/hard limits: %s.%s", CONTAINER_RNA_ID(cont), identifier); \
      BLI_assert_msg(0, "invalid soft/hard limits"); \
    } \
    (void)0
#else
#  define ASSERT_SOFT_HARD_LIMITS (void)0
#endif

/* Global used during defining */

BlenderDefRNA DefRNA;

#ifndef RNA_RUNTIME

/**
 * When set, report details about which defaults are used.
 * Noisy but handy when investigating default extraction.
 */
static bool debugSRNA_defaults = false;

static void print_default_info(const PropertyDefRNA *dp)
{
  fprintf(stderr,
          "dna_type=%s, dna_struct=%s, dna_name=%s, id=%s\n",
          dp->dnatype.c_str(),
          dp->dnastructname.c_str(),
          dp->dnaname.c_str(),
          dp->prop->identifier.c_str());
}
#endif /* !RNA_RUNTIME */

void rna_addtail(ListBase *listbase, void *vlink)
{
  Link *link = static_cast<Link *>(vlink);

  link->next = nullptr;
  link->prev = static_cast<Link *>(listbase->last_);

  if (listbase->last_) {
    (static_cast<Link *>(listbase->last_))->next = link;
  }
  if (listbase->first_ == nullptr) {
    listbase->first_ = link;
  }
  listbase->last_ = link;
}

static void rna_remlink(ListBase *listbase, void *vlink)
{
  Link *link = static_cast<Link *>(vlink);

  if (link->next) {
    link->next->prev = link->prev;
  }
  if (link->prev) {
    link->prev->next = link->next;
  }

  if (listbase->last_ == link) {
    listbase->last_ = link->prev;
  }
  if (listbase->first_ == link) {
    listbase->first_ = link->next;
  }
}

void rna_freelinkN(ListBase *listbase, void *vlink)
{
  rna_remlink(listbase, vlink);
  MEM_delete(static_cast<Link *>(vlink));
}

void rna_freelistN(ListBase *listbase)
{
  Link *link, *next;

  for (link = static_cast<Link *>(listbase->first_); link; link = next) {
    next = link->next;
    MEM_delete(link);
  }

  listbase->first_ = listbase->last_ = nullptr;
}

static PropertyRNA *rna_property_new(const PropertyType type)
{
  switch (type) {
    case PROP_BOOLEAN:
      return MEM_new<BoolPropertyRNA>(__func__);
    case PROP_INT:
      return MEM_new<IntPropertyRNA>(__func__);
    case PROP_FLOAT:
      return MEM_new<FloatPropertyRNA>(__func__);
    case PROP_STRING:
      return MEM_new<StringPropertyRNA>(__func__);
    case PROP_ENUM:
      return MEM_new<EnumPropertyRNA>(__func__);
    case PROP_POINTER:
      return MEM_new<PointerPropertyRNA>(__func__);
    case PROP_COLLECTION:
      return MEM_new<CollectionPropertyRNA>(__func__);
  }
  return nullptr;
}

static void rna_property_delete(PropertyRNA *prop)
{
  switch (prop->type) {
    case PROP_BOOLEAN:
      MEM_delete(static_cast<BoolPropertyRNA *>(prop));
      return;
    case PROP_INT:
      MEM_delete(static_cast<IntPropertyRNA *>(prop));
      return;
    case PROP_FLOAT:
      MEM_delete(static_cast<FloatPropertyRNA *>(prop));
      return;
    case PROP_STRING:
      MEM_delete(static_cast<StringPropertyRNA *>(prop));
      return;
    case PROP_ENUM:
      MEM_delete(static_cast<EnumPropertyRNA *>(prop));
      return;
    case PROP_POINTER:
      MEM_delete(static_cast<PointerPropertyRNA *>(prop));
      return;
    case PROP_COLLECTION:
      MEM_delete(static_cast<CollectionPropertyRNA *>(prop));
      return;
  }
  BLI_assert_unreachable();
}

static void rna_brna_structs_add(BlenderRNA *brna, std::unique_ptr<StructRNA> srna_ptr)
{
  StructRNA *srna = srna_ptr.get();
  brna->structs.append(srna);
  brna->owned_structs.append(std::move(srna_ptr));

  /* This exception is only needed for pre-processing.
   * otherwise we don't allow empty names. */
  if ((srna->flag & STRUCT_PUBLIC_NAMESPACE) && (srna->identifier[0] != '\0')) {
    brna->structs_map.add(srna->identifier, srna);
  }
}

#ifdef RNA_RUNTIME
static void rna_brna_structs_remove_and_free(BlenderRNA *brna, StructRNA *srna)
{
  if (!brna->structs_map.is_empty()) {
    if ((srna->flag & STRUCT_PUBLIC_NAMESPACE)) {
      if (srna->identifier[0] != '\0') {
        brna->structs_map.remove(srna->identifier);
      }
    }
  }

  RNA_def_struct_free_pointers(nullptr, srna);

  if (srna->flag & STRUCT_RUNTIME) {
    /* Reverse iteration because runtime structs should be at the end. */
    for (int i = brna->structs.size() - 1; i >= 0; i--) {
      if (brna->structs[i] == srna) {
        brna->structs.remove(i);
        break;
      }
    }
    for (int i = brna->owned_structs.size() - 1; i >= 0; i--) {
      if (brna->owned_structs[i].get() == srna) {
        brna->owned_structs.remove(i);
        break;
      }
    }
  }
}
#endif

#ifndef RNA_RUNTIME

StructDefRNA *rna_find_struct_def(StructRNA *srna)
{
  StructDefRNA *dsrna;

  dsrna = DefRNA.structs.last();
  for (; dsrna; dsrna = static_cast<StructDefRNA *>(dsrna->cont.prev)) {
    if (dsrna->srna == srna) {
      return dsrna;
    }
  }

  return nullptr;
}

PropertyDefRNA *rna_find_struct_property_def(StructRNA *srna, PropertyRNA *prop)
{
  StructDefRNA *dsrna;
  PropertyDefRNA *dprop;

  dsrna = rna_find_struct_def(srna);
  dprop = dsrna->cont.properties.last();
  for (; dprop; dprop = dprop->prev) {
    if (dprop->prop == prop) {
      return dprop;
    }
  }

  dsrna = DefRNA.structs.last();
  for (; dsrna; dsrna = static_cast<StructDefRNA *>(dsrna->cont.prev)) {
    dprop = dsrna->cont.properties.last();
    for (; dprop; dprop = dprop->prev) {
      if (dprop->prop == prop) {
        return dprop;
      }
    }
  }

  return nullptr;
}

FunctionDefRNA *rna_find_function_def(FunctionRNA *func)
{
  StructDefRNA *dsrna;
  FunctionDefRNA *dfunc;

  dsrna = rna_find_struct_def(DefRNA.laststruct);
  dfunc = dsrna->functions.last();
  for (; dfunc; dfunc = static_cast<FunctionDefRNA *>(dfunc->cont.prev)) {
    if (dfunc->func == func) {
      return dfunc;
    }
  }

  dsrna = DefRNA.structs.last();
  for (; dsrna; dsrna = static_cast<StructDefRNA *>(dsrna->cont.prev)) {
    dfunc = dsrna->functions.last();
    for (; dfunc; dfunc = static_cast<FunctionDefRNA *>(dfunc->cont.prev)) {
      if (dfunc->func == func) {
        return dfunc;
      }
    }
  }

  return nullptr;
}

PropertyDefRNA *rna_find_parameter_def(PropertyRNA *parm)
{
  StructDefRNA *dsrna;
  FunctionDefRNA *dfunc;
  PropertyDefRNA *dparm;

  dsrna = rna_find_struct_def(DefRNA.laststruct);
  dfunc = dsrna->functions.last();
  for (; dfunc; dfunc = static_cast<FunctionDefRNA *>(dfunc->cont.prev)) {
    dparm = dfunc->cont.properties.last();
    for (; dparm; dparm = dparm->prev) {
      if (dparm->prop == parm) {
        return dparm;
      }
    }
  }

  dsrna = DefRNA.structs.last();
  for (; dsrna; dsrna = static_cast<StructDefRNA *>(dsrna->cont.prev)) {
    dfunc = dsrna->functions.last();
    for (; dfunc; dfunc = static_cast<FunctionDefRNA *>(dfunc->cont.prev)) {
      dparm = dfunc->cont.properties.last();
      for (; dparm; dparm = dparm->prev) {
        if (dparm->prop == parm) {
          return dparm;
        }
      }
    }
  }

  return nullptr;
}

static ContainerDefRNA *rna_find_container_def(ContainerRNA *cont)
{
  StructDefRNA *ds;
  FunctionDefRNA *dfunc;

  ds = rna_find_struct_def(reinterpret_cast<StructRNA *>(cont));
  if (ds) {
    return &ds->cont;
  }

  dfunc = rna_find_function_def(reinterpret_cast<FunctionRNA *>(cont));
  if (dfunc) {
    return &dfunc->cont;
  }

  return nullptr;
}

/* DNA utility function for looking up members */

static int rna_find_parsed_struct_index(const StringRef structname)
{
  for (int i = 0; i < int(DefRNA.dna_structs.size()); i++) {
    if (DefRNA.dna_structs[i].type_name == structname) {
      return i;
    }
  }
  return -1;
}

static const void *rna_default_data(const int struct_idx,
                                    const int member_idx,
                                    const void *base_default_data)
{
  const void *member_default_data = DNA_member_default_table[struct_idx][member_idx];

  if (base_default_data) {
    /* For a nested member, offset into the parent struct's default instance. */
    const void *struct_default_base = DNA_member_default_table[struct_idx][0];
    return POINTER_OFFSET(base_default_data,
                          static_cast<const char *>(member_default_data) -
                              static_cast<const char *>(struct_default_base));
  }

  return member_default_data;
}

/** Find DNA type info, recursively following `.` and `->`. */
static bool rna_find_sdna_member(const StringRef structname,
                                 const StringRef path,
                                 PropertyDefRNA *r_dp = nullptr,
                                 const void *base_default_data = nullptr)
{
  const int struct_idx = rna_find_parsed_struct_index(structname);
  if (struct_idx == -1) {
    return false;
  }
  const dna::ParsedStruct &ps = DefRNA.dna_structs[struct_idx];

  for (const int member_idx : ps.members.index_range()) {
    const dna::ParsedMember &pm = ps.members[member_idx];
    const StringRef pm_name = DNA_member_id_string_ref(pm.member_name);

    if (!path.startswith(pm_name)) {
      continue;
    }
    StringRef remainder = path.drop_known_prefix(pm_name);

    if (remainder.is_empty() || remainder.startswith("[")) {
      /* Found a match. */
      if (r_dp) {
        r_dp->dnatype = pm.type_name;
        r_dp->dnaarraylength = remainder.is_empty() ?
                                   DNA_member_array_num(pm.member_name.c_str()) :
                                   0;
        r_dp->dnapointerlevel = 0;
        for (int b = 0; pm.member_name[b] == '*'; b++) {
          r_dp->dnapointerlevel++;
        }
        r_dp->dnadefaultdata = rna_default_data(struct_idx, member_idx, base_default_data);
      }
      return true;
    }

    /* Recursive into nested members. */
    const void *nested_default_data = nullptr;
    if (remainder.startswith(".")) {
      /* Nested struct, offset into parent default. */
      remainder = remainder.drop_known_prefix(".");
      nested_default_data = rna_default_data(struct_idx, member_idx, base_default_data);
    }
    else if (remainder.startswith("->")) {
      remainder = remainder.drop_known_prefix("->");
    }
    else {
      continue;
    }

    /* The return value for nested structs is ignored, to allow recursing into
     * runtime structs not covered by DNA. */
    rna_find_sdna_member(pm.type_name, remainder, r_dp, nested_default_data);
    return true;
  }

  return false;
}

/** Size and integer range for a primitive DNA type. Size is 0 for unknown types. */
struct RnaDnaTypeInfo {
  int size = 0;
  bool is_integer = false;
  /* Min and max value of this data type. */
  int value_min = 0;
  int value_max = 0;
};

static RnaDnaTypeInfo rna_dnatype_primitive_info(const StringRef dnatype)
{
  /* clang-format off */
  static const std::pair<const char *, RnaDnaTypeInfo> table[] = {
      {"char",    {sizeof(char),    true,  CHAR_MIN, CHAR_MAX}},
      {"uchar",   {sizeof(uchar),   true,  0,        UCHAR_MAX}},
      {"int8_t",  {sizeof(int8_t),  true,  INT8_MIN, INT8_MAX}},
      {"uint8_t", {sizeof(uint8_t), true,  0,        UINT8_MAX}},
      {"short",   {sizeof(short),   true,  SHRT_MIN, SHRT_MAX}},
      {"ushort",  {sizeof(ushort),  true,  0,        USHRT_MAX}},
      {"int",     {sizeof(int),     true,  INT_MIN,  INT_MAX}},
      {"float",   {sizeof(float),   false, }},
      {"int64_t", {sizeof(int64_t), false, }},
      {"uint64_t",{sizeof(uint64_t),false, }},
      {"double",  {sizeof(double),  false, }},
  };
  /* clang-format on */
  for (const auto &[name, info] : table) {
    if (dnatype == name) {
      return info;
    }
  }
  return {};
}

#endif /* !RNA_RUNTIME */

/**
 * List is from:
 * \code{.py}
 * ", ".join([
 *     '"%s"' % kw for kw in __import__("keyword").kwlist
 *     if kw not in {"False", "None", "True"}
 * ])
 * \endcode
 *
 * See also: http://docs.python.org/py3k/reference/lexical_analysis.html#keywords.
 */
constexpr const char *PYTHON_KEYWORDS[] = {
    /* "False", "None", "True", */
    "and",    "as",   "assert", "async",  "await",    "break", "class", "continue", "def",
    "del",    "elif", "else",   "except", "finally",  "for",   "from",  "global",   "if",
    "import", "in",   "is",     "lambda", "nonlocal", "not",   "or",    "pass",     "raise",
    "return", "try",  "while",  "with",   "yield",    nullptr,
};

/**
 * Not keywords, but reserved all the same because they are standard python property/accessor
 * names.
 */
constexpr const char *PYTHON_KEYWORDS_PROPERTIES[] = {
    "keys",
    "values",
    "items",
    "get",
    nullptr,
};

bool RNA_validate_identifier(const char *identifier, bool is_property, const char **r_error)
{
  int a = 0;

  if (!isalpha(identifier[0]) && identifier[0] != '_') {
    if (r_error) {
      *r_error = "first character failed isalpha() check";
    }
    return false;
  }

  for (a = 0; identifier[a]; a++) {
#ifndef RNA_RUNTIME
    if (is_property) {
      if (isalpha(identifier[a]) && isupper(identifier[a])) {
        if (r_error) {
          *r_error = "property names must contain lower case characters only";
        }
        return false;
      }
    }
#endif

    if (identifier[a] == '_') {
      continue;
    }

    if (identifier[a] == ' ') {
      if (r_error) {
        *r_error = "spaces are not okay in identifier names";
      }
      return false;
    }

    if (isalnum(identifier[a]) == 0) {
      if (r_error) {
        *r_error = "one of the characters failed an isalnum() check and is not an underscore";
      }
      return false;
    }
  }

  for (a = 0; PYTHON_KEYWORDS[a]; a++) {
    if (STREQ(identifier, PYTHON_KEYWORDS[a])) {
      if (r_error) {
        *r_error = "this keyword is reserved by Python";
      }
      return false;
    }
  }

  if (is_property) {
    for (a = 0; PYTHON_KEYWORDS_PROPERTIES[a]; a++) {
      if (STREQ(identifier, PYTHON_KEYWORDS_PROPERTIES[a])) {
        if (r_error) {
          *r_error = "this keyword is reserved by Python";
        }
        return false;
      }
    }
  }

  return true;
}

void RNA_identifier_sanitize(char *identifier, bool is_property)
{
  if (identifier[0] == '\0') {
    return;
  }

  int a = 0;

  if (!isalpha(identifier[0]) && identifier[0] != '_') {
    /* first character failed isalpha() check */
    identifier[0] = '_';
  }

  for (a = 0; identifier[a]; a++) {
#ifndef RNA_RUNTIME
    if (is_property) {
      if (isalpha(identifier[a]) && isupper(identifier[a])) {
        /* property names must contain lower case characters only */
        identifier[a] = tolower(identifier[a]);
      }
    }
#endif

    if (identifier[a] == '_') {
      continue;
    }

    if (identifier[a] == ' ') {
      /* spaces are not okay in identifier names */
      identifier[a] = '_';
    }

    if (isalnum(identifier[a]) == 0) {
      /* one of the characters failed an isalnum() check and is not an underscore */
      identifier[a] = '_';
    }
  }

  for (a = 0; PYTHON_KEYWORDS[a]; a++) {
    if (STREQ(identifier, PYTHON_KEYWORDS[a])) {
      /* This keyword is reserved by python.
       * Just replace the last character by '_' to keep it readable. */
      identifier[strlen(identifier) - 1] = '_';
      break;
    }
  }

  if (is_property) {
    for (a = 0; PYTHON_KEYWORDS_PROPERTIES[a]; a++) {
      if (STREQ(identifier, PYTHON_KEYWORDS_PROPERTIES[a])) {
        /* This keyword is reserved by python.
         * Just replace the last character by '_' to keep it readable. */
        identifier[strlen(identifier) - 1] = '_';
        break;
      }
    }
  }
}

void RNA_identifier_sanitize(std::string &identifier, const bool is_property)
{
  RNA_identifier_sanitize(identifier.data(), is_property);
}

/* Blender Data Definition */

BlenderRNA *RNA_create_runtime()
{
  BlenderRNA *brna = MEM_new<BlenderRNA>(__func__);
  brna->runtime = true;
  return brna;
}

#ifndef RNA_RUNTIME
BlenderRNA *RNA_create()
{
  BlenderRNA *brna = MEM_new<BlenderRNA>(__func__);

  DefRNA.structs.clear_no_delete();
  brna->structs_map.reserve(2048);

  DefRNA.error = false;

  return brna;
}

void RNA_define_free(BlenderRNA * /*brna*/)
{
  StructDefRNA *ds;
  FunctionDefRNA *dfunc;

  for (AllocDefRNA &alloc : DefRNA.allocs) {
    MEM_delete_void(alloc.mem);
  }
  rna_freelistN(&DefRNA.allocs);

  for (ds = DefRNA.structs.first(); ds; ds = static_cast<StructDefRNA *>(ds->cont.next)) {
    for (dfunc = ds->functions.first(); dfunc;
         dfunc = static_cast<FunctionDefRNA *>(dfunc->cont.next))
    {
      rna_freelistN(&dfunc->cont.properties);
    }

    rna_freelistN(&ds->cont.properties);
    rna_freelistN(&ds->functions);
  }

  rna_freelistN(&DefRNA.structs);
  DefRNA.dna_structs.clear_and_shrink();

  DefRNA.error = false;
}

void RNA_define_verify_sdna(bool verify)
{
  DefRNA.verify = verify;
}

void RNA_define_lib_overridable(const bool make_overridable)
{
  DefRNA.make_overridable = make_overridable;
}

void RNA_define_animate_sdna(bool animate)
{
  DefRNA.animate = animate;
}

void RNA_define_fallback_property_update(int noteflag, const char *updatefunc)
{
  DefRNA.fallback.property_update.noteflag = noteflag;
  DefRNA.fallback.property_update.updatefunc = updatefunc;
}
#endif

void RNA_struct_free_extension(StructRNA *srna, ExtensionRNA *rna_ext)
{
#ifdef RNA_RUNTIME
  rna_ext->free(rna_ext->data);
  RNA_struct_blender_type_set(srna, nullptr); /* FIXME: this gets accessed again. */

  /* Decrease the reference and set to null so #RNA_struct_free doesn't warn of a leak. */
  if (srna->py_type) {
#  ifdef WITH_PYTHON
    BPY_DECREF(srna->py_type);
#  endif
    RNA_struct_py_type_set(srna, nullptr);
  }
#else
  (void)srna;
  (void)rna_ext;
#endif
}

void RNA_struct_free(BlenderRNA *brna, StructRNA *srna)
{
#ifdef RNA_RUNTIME
  if (srna->flag & STRUCT_RUNTIME) {
    if (RNA_struct_py_type_get(srna)) {
      /* NOTE: Since this is called after finalizing python/BPY in WM_exit process, it may end
       * up accessing freed memory in `srna->identifier`, which will trigger an ASAN crash. */
      const char *srna_identifier = "UNKNOWN";
#  ifndef WITH_ASAN
      srna_identifier = srna->identifier.c_str();
#  endif
      fprintf(stderr,
              "RNA Struct definition '%s' freed while holding a Python reference.\n",
              srna_identifier);
    }
  }
  MEM_SAFE_DELETE(srna->cont.prop_lookup_set);
  for (PropertyRNA &prop : srna->cont.properties.items_mutable()) {
    RNA_def_property_free_pointers(&prop);

    if (prop.flag_internal & PROP_INTERN_RUNTIME) {
      rna_remlink(&srna->cont.properties, &prop);
      rna_property_delete(&prop);
    }
  }

  for (FunctionRNA *func : srna->functions) {
    for (PropertyRNA &parm : func->cont.properties.items_mutable()) {
      RNA_def_property_free_pointers(&parm);

      if (parm.flag_internal & PROP_INTERN_RUNTIME) {
        rna_remlink(&func->cont.properties, &parm);
        rna_property_delete(&parm);
      }
    }

    RNA_def_func_free_pointers(func);
  }

  /* Keep the static functions generated by makesrna, RNA may be initialized again. */
  if (srna->functions_storage) {
    srna->functions = {};
    MEM_SAFE_DELETE(srna->functions_storage);
  }

  rna_brna_structs_remove_and_free(brna, srna);
#else
  UNUSED_VARS(brna, srna);
#endif
}

#ifdef RNA_RUNTIME
void rna_static_struct_init(StructRNA &srna, const Span<char> identifiers)
{
  /* Consume the identifiers in the same order makesrna wrote them. */
  const char *str = identifiers.data();
  auto next_identifier = [&]() {
    const StringRef identifier(str);
    str += identifier.size() + 1;
    return UString(identifier);
  };

  srna.identifier = next_identifier();
  for (PropertyRNA &prop : srna.cont.properties) {
    prop.identifier = next_identifier();
  }
  for (FunctionRNA *func : srna.functions) {
    for (PropertyRNA &parm : func->cont.properties) {
      parm.identifier = next_identifier();
    }
    func->identifier = next_identifier();
  }

  /* The array has a terminating null character after the last identifier. */
  BLI_assert(str == identifiers.end() - 1);
}
#endif

void RNA_free(BlenderRNA *brna)
{
#ifndef RNA_RUNTIME
  RNA_define_free(brna);

  for (StructRNA *srna : brna->structs) {
    for (FunctionRNA *func : srna->functions) {
      for (PropertyRNA &parm : func->cont.properties.items_mutable()) {
        rna_property_delete(&parm);
      }
      func->cont.properties.clear_no_delete();
    }
    srna->functions = {};
    MEM_SAFE_DELETE(srna->functions_storage);

    for (PropertyRNA &prop : srna->cont.properties.items_mutable()) {
      rna_property_delete(&prop);
    }
    srna->cont.properties.clear_no_delete();
  }

  MEM_delete(brna);
#else
  /* Clear the map for two reasons:
   *  1. The struct identifiers may reference memory owned elsewhere in Blender and shouldn't be
   *     accessed at this point.
   *  2. All structs are being removed anyway; we may as well remove them all at once. */
  brna->structs_map.clear();

  /* Reverse iteration to make removing from vector faster. */
  for (auto srna = brna->structs.rbegin(); srna != brna->structs.rend(); srna++) {
    if (brna->runtime) {
#  ifdef WITH_PYTHON
      BPY_free_srna_pytype(*srna);
#  endif
    }
    RNA_struct_free(brna, *srna);
  }

  if (brna->runtime) {
    MEM_delete(brna);
  }
#endif
}

#ifndef RNA_RUNTIME
static StructDefRNA *rna_find_def_struct(StructRNA *srna)
{
  StructDefRNA *ds;

  for (ds = DefRNA.structs.first(); ds; ds = static_cast<StructDefRNA *>(ds->cont.next)) {
    if (ds->srna == srna) {
      return ds;
    }
  }

  return nullptr;
}
#endif

rna::StructBuilder rna::add_struct(BlenderRNA *brna, const UString identifier, StructRNA *srnafrom)
{
  StructRNA *srna;
  PropertyRNA *prop;

#ifndef RNA_RUNTIME
  StructDefRNA *dsfrom = nullptr;
  const char *error = nullptr;

  if (!RNA_validate_identifier(identifier.c_str(), false, &error)) {
    CLOG_ERROR(&LOG, "struct identifier \"%s\" error - %s", identifier.c_str(), error);
    DefRNA.error = true;
  }
#endif

  auto srna_ptr = std::make_unique<StructRNA>();
  srna = srna_ptr.get();
  DefRNA.laststruct = srna;

  if (srnafrom) {
    srna->blender_type = srnafrom->blender_type;
    srna->flag = srnafrom->flag;
    srna->prop_tag_defines = srnafrom->prop_tag_defines;
    srna->icon = srnafrom->icon;
    srna->nested = srnafrom->nested;
    srna->refine = srnafrom->refine;
    srna->path = srnafrom->path;
    srna->reg = srnafrom->reg;
    srna->unreg = srnafrom->unreg;
    srna->instance = srnafrom->instance;
    srna->idproperties = srnafrom->idproperties;
    srna->system_idproperties = srnafrom->system_idproperties;

    srna->base = srnafrom;

#ifndef RNA_RUNTIME
    dsfrom = rna_find_def_struct(srnafrom);
#else
    if (srnafrom->flag & STRUCT_PUBLIC_NAMESPACE_INHERIT) {
      srna->flag |= STRUCT_PUBLIC_NAMESPACE | STRUCT_PUBLIC_NAMESPACE_INHERIT;
    }
    else {
      srna->flag &= ~(STRUCT_PUBLIC_NAMESPACE | STRUCT_PUBLIC_NAMESPACE_INHERIT);
    }
#endif
  }

  srna->identifier = identifier;
  srna->name = identifier.c_str(); /* may be overwritten later by StructBuilder::label */
  srna->description = "";
  /* may be overwritten later by StructBuilder::translation_context */
  srna->translation_context = BLT_I18NCONTEXT_DEFAULT_BPYRNA;
  if (!srnafrom) {
    srna->icon = ICON_DOT;
    srna->flag |= STRUCT_UNDO;
  }

#ifndef RNA_RUNTIME
  srna->flag |= STRUCT_PUBLIC_NAMESPACE;
#endif

  rna_brna_structs_add(brna, std::move(srna_ptr));

#ifndef RNA_RUNTIME
  StructDefRNA *ds = MEM_new<StructDefRNA>("StructDefRNA");
  ds->srna = srna;
  rna_addtail(&DefRNA.structs, ds);

  if (dsfrom && !dsfrom->dnaname.is_empty()) {
    ds->dnafromname = dsfrom->dnaname;
  }

  /* in preprocess, try to find sdna */
  StructBuilder(srna).sdna(srna->identifier.c_str());
#else
  srna->flag |= STRUCT_RUNTIME;
  srna->cont.prop_lookup_set =
      MEM_new<CustomIDVectorSet<PropertyRNA *, PropertyRNAIdentifierGetter>>(__func__);
#endif

  if (srnafrom) {
    srna->nameproperty = srnafrom->nameproperty;
    srna->iteratorproperty = srnafrom->iteratorproperty;
  }
  else {
    /* define some builtin properties */
    prop = StructBuilder(srna).add_collection("rna_properties");
    prop->flag_internal |= PROP_INTERN_BUILTIN;
    /* Properties with internal flag #PROP_INTERN_BUILTIN are not included for lookup. */
    if (srna->cont.prop_lookup_set) {
      srna->cont.prop_lookup_set->remove_as(prop->identifier);
    }
    CollectionPropertyBuilder(prop).label("Properties").description("RNA property collection");

#ifndef RNA_RUNTIME
    CollectionPropertyBuilder(prop)
        .struct_type("Property")
        .funcs("rna_builtin_properties_begin",
               "rna_builtin_properties_next",
               "rna_iterator_listbase_end",
               "rna_builtin_properties_get",
               nullptr,
               nullptr,
               "rna_builtin_properties_lookup_string",
               nullptr);
#else
    CollectionPropertyRNA *cprop = reinterpret_cast<CollectionPropertyRNA *>(prop);
    cprop->begin = rna_builtin_properties_begin;
    cprop->next = rna_builtin_properties_next;
    cprop->get = rna_builtin_properties_get;
    cprop->item_type = RNA_Property;
#endif

    prop = StructBuilder(srna).add_pointer("rna_type").hidden().never_null();
    prop->flag_internal |= PROP_INTERN_RNA_DEFINITION;
    PointerPropertyBuilder(prop).label("RNA").description("RNA type definition");

#ifndef RNA_RUNTIME
    PointerPropertyBuilder(prop).struct_type("Struct").funcs("rna_builtin_type_get");
#else
    PointerPropertyRNA *pprop = reinterpret_cast<PointerPropertyRNA *>(prop);
    pprop->get = rna_builtin_type_get;
    pprop->pointer_type = RNA_Struct;
#endif
  }

  return srna;
}

rna::StructBuilder rna::add_struct(BlenderRNA *brna, const char *identifier, StructRNA *srnafrom)
{
  return add_struct(brna, UString(identifier), srnafrom);
}

#ifndef RNA_RUNTIME
rna::StructBuilder rna::add_struct(BlenderRNA *brna, const UString identifier, const char *from)
{
  StructRNA *srnafrom = nullptr;

  if (from) {
    /* find struct to derive from */
    /* Inline RNA_struct_find(...) because it won't link from here. */
    srnafrom = brna->structs_map.lookup_default(UString(from), nullptr);
    if (!srnafrom) {
      CLOG_ERROR(&LOG, "struct %s not found to define %s.", from, identifier.c_str());
      DefRNA.error = true;
    }
  }

  return add_struct(brna, identifier, srnafrom);
}

rna::StructBuilder rna::add_struct(BlenderRNA *brna, const char *identifier, const char *from)
{
  return add_struct(brna, UString(identifier), from);
}

rna::StructBuilder &rna::StructBuilder::sdna(const char *structname)
{
  StructDefRNA *ds;

  ds = rna_find_def_struct(srna_);

/* NOTE(@ideasman42): There are far too many structs which initialize without valid DNA struct
 * names, this can't be checked without adding an option to disable
 * (tested this and it means changes all over). */
#  if 0
  if (rna_find_parsed_struct_index(structname) == -1) {
    if (!DefRNA.silent) {
      CLOG_ERROR(&LOG, "%s not found.", structname);
      DefRNA.error = true;
    }
    return *this;
  }
#  endif

  ds->dnaname = structname;
  return *this;
}

rna::StructBuilder &rna::StructBuilder::sdna_from(const char *structname, const char *propname)
{
  StructDefRNA *ds;

  ds = rna_find_def_struct(srna_);

  if (ds->dnaname.is_empty()) {
    CLOG_ERROR(&LOG, "%s base struct must know DNA already.", structname);
    return *this;
  }

  if (rna_find_parsed_struct_index(structname) == -1) {
    if (!DefRNA.silent) {
      CLOG_ERROR(&LOG, "%s not found.", structname);
      DefRNA.error = true;
    }
    return *this;
  }

  if (propname) {
    ds->dnafromprop = propname;
  }
  ds->dnaname = structname;
  return *this;
}
#endif

rna::StringPropertyBuilder &rna::StringPropertyBuilder::name_property(const bool allow_replace)
{
  BLI_assert(owner_);
  if (owner_->nameproperty != nullptr && !allow_replace) {
    CLOG_ERROR(&LOG,
               "\"%s.%s\", name property is already set.",
               owner_->identifier.c_str(),
               prop_->identifier.c_str());
    DefRNA.error = true;
  }
  else {
    owner_->nameproperty = prop_;
  }
  return *this;
}

rna::StructBuilder &rna::StructBuilder::nested(BlenderRNA *brna, const char *structname)
{
  StructRNA *srnafrom;

  /* find struct to derive from */
  srnafrom = brna->structs_map.lookup_default(UString(structname), nullptr);
  if (!srnafrom) {
    CLOG_ERROR(&LOG, "struct %s not found for %s.", structname, srna_->identifier.c_str());
    DefRNA.error = true;
  }

  srna_->nested = srnafrom;
  return *this;
}

rna::StructBuilder &rna::StructBuilder::flag(const StructFlag flag)
{
  srna_->flag |= flag;
  return *this;
}

rna::StructBuilder &rna::StructBuilder::clear_flag(const StructFlag flag)
{
  srna_->flag &= ~flag;
  return *this;
}

rna::StructBuilder &rna::StructBuilder::id(const bool value)
{
  return value ? flag(STRUCT_ID) : clear_flag(STRUCT_ID);
}

rna::StructBuilder &rna::StructBuilder::id_refcount(const bool value)
{
  return value ? flag(STRUCT_ID_REFCOUNT) : clear_flag(STRUCT_ID_REFCOUNT);
}

rna::StructBuilder &rna::StructBuilder::undo(const bool value)
{
  return value ? flag(STRUCT_UNDO) : clear_flag(STRUCT_UNDO);
}

rna::StructBuilder &rna::StructBuilder::no_idproperties(const bool value)
{
  return value ? flag(STRUCT_NO_IDPROPERTIES) : clear_flag(STRUCT_NO_IDPROPERTIES);
}

rna::StructBuilder &rna::StructBuilder::no_datablock_idproperties(const bool value)
{
  return value ? flag(STRUCT_NO_DATABLOCK_IDPROPERTIES) :
                 clear_flag(STRUCT_NO_DATABLOCK_IDPROPERTIES);
}

rna::StructBuilder &rna::StructBuilder::no_dnastruct_idproperties(const bool value)
{
  return value ? flag(STRUCT_NO_DNASTRUCT_IDPROPERTIES) :
                 clear_flag(STRUCT_NO_DNASTRUCT_IDPROPERTIES);
}

rna::StructBuilder &rna::StructBuilder::contains_datablock_idproperties(const bool value)
{
  return value ? flag(STRUCT_CONTAINS_DATABLOCK_IDPROPERTIES) :
                 clear_flag(STRUCT_CONTAINS_DATABLOCK_IDPROPERTIES);
}

rna::StructBuilder &rna::StructBuilder::contains_dnastruct_idproperties(const bool value)
{
  return value ? flag(STRUCT_CONTAINS_DNASTRUCT_IDPROPERTIES) :
                 clear_flag(STRUCT_CONTAINS_DNASTRUCT_IDPROPERTIES);
}

rna::StructBuilder &rna::StructBuilder::public_namespace_inherit(const bool value)
{
  return value ? flag(STRUCT_PUBLIC_NAMESPACE_INHERIT) :
                 clear_flag(STRUCT_PUBLIC_NAMESPACE_INHERIT);
}

rna::StructBuilder &rna::StructBuilder::rna_definition(const bool value)
{
  return value ? flag(STRUCT_RNA_DEFINITION) : clear_flag(STRUCT_RNA_DEFINITION);
}

rna::StructBuilder &rna::StructBuilder::no_context_without_owner_id(const bool value)
{
  return value ? flag(STRUCT_NO_CONTEXT_WITHOUT_OWNER_ID) :
                 clear_flag(STRUCT_NO_CONTEXT_WITHOUT_OWNER_ID);
}

rna::StructBuilder &rna::StructBuilder::property_tags(
    const Span<EnumPropertyItem> prop_tag_defines)
{
  srna_->prop_tag_defines = prop_tag_defines;
  return *this;
}

#ifndef RNA_RUNTIME
rna::StructBuilder &rna::StructBuilder::refine_func(const char *refine)
{
  if (refine) {
    srna_->refine = reinterpret_cast<StructRefineFunc>(const_cast<char *>(refine));
  }
  return *this;
}

rna::StructBuilder &rna::StructBuilder::idprops_func(const char *idproperties)
{
  if (idproperties) {
    srna_->idproperties = reinterpret_cast<IDPropertiesFunc>(const_cast<char *>(idproperties));
  }
  return *this;
}
#endif

#ifdef RNA_RUNTIME
IDPropertyGroup *rna_struct_system_properties_get_func(PointerRNA ptr, bool do_create)
{
  return reinterpret_cast<IDPropertyGroup *>(RNA_struct_system_idprops(&ptr, do_create));
}
#else
rna::StructBuilder &rna::StructBuilder::system_idprops_func(const char *system_idproperties)
{
  if (!system_idproperties) {
    return *this;
  }
  srna_->system_idproperties = reinterpret_cast<IDPropertiesFunc>(
      const_cast<char *>(system_idproperties));

  FunctionBuilder func = add_function("bl_system_properties_get",
                                      "rna_struct_system_properties_get_func");
  func.description(
          "DEBUG ONLY. Internal access to runtime-defined RNA data storage, intended solely for "
          "testing and debugging purposes. Do not access it in regular scripting work, and in "
          "particular, do not assume that it contains writable data")
      .self_as_rna();
  func.add_bool("do_create")
      .label("")
      .description("Ensure that system properties are created if they do not exist yet");
  func.add_pointer("system_properties")
      .struct_type("PropertyGroup")
      .label("")
      .description(
          "The system properties root container, or None if there are no system properties "
          "stored in this data yet, and its creation was not requested")
      .function_return();
  return *this;
}

rna::StructBuilder &rna::StructBuilder::register_funcs(const char *reg,
                                                       const char *unreg,
                                                       const char *instance)
{
  if (reg) {
    srna_->reg = reinterpret_cast<StructRegisterFunc>(const_cast<char *>(reg));
  }
  if (unreg) {
    srna_->unreg = reinterpret_cast<StructUnregisterFunc>(const_cast<char *>(unreg));
  }
  if (instance) {
    srna_->instance = reinterpret_cast<StructInstanceFunc>(const_cast<char *>(instance));
  }
  return *this;
}

rna::StructBuilder &rna::StructBuilder::path_func(const char *path)
{
  if (path) {
    srna_->path = reinterpret_cast<StructPathFunc>(const_cast<char *>(path));
  }
  return *this;
}
#endif

rna::StructBuilder &rna::StructBuilder::path_func(const StructPathFunc path)
{
  srna_->path = path;
  return *this;
}

#ifdef RNA_RUNTIME
rna::StructBuilder &rna::StructBuilder::identifier(BlenderRNA &brna, const UString identifier)
{
  /* Operator registration may set twice, see: operator_properties_init */
  if (srna_->flag & STRUCT_PUBLIC_NAMESPACE) {
    if (identifier != srna_->identifier) {
      if (!srna_->identifier.is_empty()) {
        brna.structs_map.remove(srna_->identifier);
      }
      if (!identifier.is_empty()) {
        brna.structs_map.add(identifier, srna_);
      }
    }
  }

  srna_->identifier = identifier;
  return *this;
}

rna::StructBuilder &rna::StructBuilder::identifier(BlenderRNA &brna, const char *identifier)
{
  return this->identifier(brna, UString(identifier));
}

rna::StructBuilder &rna::StructBuilder::identifier(const UString identifier)
{
  srna_->identifier = identifier;
  return *this;
}

rna::StructBuilder &rna::StructBuilder::identifier(const char *identifier)
{
  return this->identifier(UString(identifier));
}
#endif

rna::StructBuilder &rna::StructBuilder::label(const char *label)
{
  srna_->name = label;
  return *this;
}

rna::StructBuilder &rna::StructBuilder::description(const char *description)
{
  srna_->description = description;
  return *this;
}

rna::StructBuilder &rna::StructBuilder::icon(const int icon)
{
  srna_->icon = icon;
  return *this;
}

rna::StructBuilder &rna::StructBuilder::translation_context(const char *context)
{
  srna_->translation_context = context ? context : BLT_I18NCONTEXT_DEFAULT_BPYRNA;
  return *this;
}

/* Property Definition */

static PropertyRNA *rna_def_property(StructOrFunctionRNA *cont_,
                                     const UString identifier,
                                     int type,
                                     int subtype)
{
  ContainerRNA *cont = static_cast<ContainerRNA *>(cont_);
  PropertyRNA *prop;

#ifndef RNA_RUNTIME
  PropertyDefRNA *dprop = nullptr;
  {
    const char *error = nullptr;

    if (!RNA_validate_identifier(identifier.c_str(), true, &error)) {
      CLOG_ERROR(&LOG,
                 "property identifier \"%s.%s\" - %s",
                 CONTAINER_RNA_ID(cont),
                 identifier.c_str(),
                 error);
      DefRNA.error = true;
    }

    ContainerDefRNA *dcont = rna_find_container_def(cont);

    /* TODO: detect super-type collisions. */
    for (PropertyDefRNA &other_def : dcont->properties) {
      if (other_def.prop && other_def.prop->identifier == identifier) {
        CLOG_ERROR(
            &LOG, "duplicate identifier \"%s.%s\"", CONTAINER_RNA_ID(cont), identifier.c_str());
        DefRNA.error = true;
        break;
      }
    }

    dprop = MEM_new<PropertyDefRNA>("PropertyDefRNA");
    rna_addtail(&dcont->properties, dprop);
  }
#elif !defined(NDEBUG)
  {
    const char *error = nullptr;
    if (!RNA_validate_identifier(identifier.c_str(), true, &error)) {
      CLOG_ERROR(&LOG,
                 "runtime property identifier \"%s.%s\" - %s",
                 CONTAINER_RNA_ID(cont),
                 identifier.c_str(),
                 error);
      DefRNA.error = true;
    }
  }
#endif

  prop = rna_property_new(PropertyType(type));

  switch (type) {
    case PROP_BOOLEAN:
#ifndef RNA_RUNTIME
      if ((subtype & ~PROP_LAYER_MEMBER) != PROP_NONE) {
        CLOG_ERROR(&LOG,
                   "subtype does not apply to 'PROP_BOOLEAN' \"%s.%s\"",
                   CONTAINER_RNA_ID(cont),
                   identifier.c_str());
        DefRNA.error = true;
      }
#endif
      break;
    case PROP_INT: {
      IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop);

#ifndef RNA_RUNTIME
      if (subtype == PROP_DISTANCE) {
        CLOG_ERROR(&LOG,
                   "subtype does not apply to 'PROP_INT' \"%s.%s\"",
                   CONTAINER_RNA_ID(cont),
                   identifier.c_str());
        DefRNA.error = true;
      }
#endif

      iprop->hardmin = (subtype == PROP_UNSIGNED) ? 0 : INT_MIN;
      iprop->hardmax = INT_MAX;

      iprop->softmin = (subtype == PROP_UNSIGNED) ? 0 : -10000; /* rather arbitrary. */
      iprop->softmax = 10000;
      iprop->step = 1;
      break;
    }
    case PROP_FLOAT: {
      FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop);

      fprop->hardmin = (subtype == PROP_UNSIGNED) ? 0.0f : -FLT_MAX;
      fprop->hardmax = FLT_MAX;

      if (ELEM(subtype, PROP_COLOR, PROP_COLOR_GAMMA)) {
        fprop->softmin = fprop->hardmin = 0.0f;
        fprop->softmax = 1.0f;
      }
      else if (subtype == PROP_FACTOR) {
        fprop->softmin = fprop->hardmin = 0.0f;
        fprop->softmax = fprop->hardmax = 1.0f;
      }
      else {
        fprop->softmin = (subtype == PROP_UNSIGNED) ? 0.0f : -10000.0f; /* rather arbitrary. */
        fprop->softmax = 10000.0f;
      }
      fprop->step = 10;
      fprop->precision = 3;
      break;
    }
    case PROP_STRING: {
      StringPropertyRNA *sprop = reinterpret_cast<StringPropertyRNA *>(prop);
      /* By default don't allow nullptr string args, callers may clear.
       * Used so generated 'get/length/set' functions skip a nullptr check
       * in some cases we want it */
      prop->flag |= PROP_NEVER_NULL;
      sprop->defaultvalue = "";
      break;
    }
    case PROP_POINTER:
      /* needed for default behavior when PARM_RNAPTR is set */
      prop->flag |= PROP_THICK_WRAP;
      break;
    case PROP_ENUM:
    case PROP_COLLECTION:
      break;
    default:
      CLOG_ERROR(
          &LOG, "\"%s.%s\", invalid property type.", CONTAINER_RNA_ID(cont), identifier.c_str());
      DefRNA.error = true;
      return nullptr;
  }

#ifndef RNA_RUNTIME
  dprop->cont = cont;
  dprop->prop = prop;
#endif

  prop->magic = RNA_MAGIC;
  prop->identifier = identifier;
  prop->type = PropertyType(type);
  prop->subtype = PropertySubType(subtype);
  prop->name = identifier.c_str();
  prop->description = "";
  prop->deprecated = nullptr;
  prop->translation_context = BLT_I18NCONTEXT_DEFAULT_BPYRNA;
  /* a priori not raw editable */
  prop->rawtype = RawPropertyType(-1);

  if (!ELEM(type, PROP_COLLECTION, PROP_POINTER)) {
    prop->flag |= PROP_EDITABLE;

    if (type != PROP_STRING) {
#ifdef RNA_RUNTIME
      prop->flag |= PROP_ANIMATABLE;
#else
      if (DefRNA.animate) {
        prop->flag |= PROP_ANIMATABLE;
      }
#endif
    }
  }

#ifndef RNA_RUNTIME
  if (DefRNA.make_overridable) {
    prop->flag_override |= PROPOVERRIDE_OVERRIDABLE_LIBRARY;
  }

  StructRNA *srna = DefRNA.laststruct;
  if (srna->flag & STRUCT_RNA_DEFINITION) {
    prop->flag_internal |= PROP_INTERN_RNA_DEFINITION;
  }

  switch (type) {
    case PROP_BOOLEAN:
      DefRNA.silent = true;
      rna::BoolPropertyBuilder(prop).sdna(identifier.c_str());
      DefRNA.silent = false;
      break;
    case PROP_INT: {
      DefRNA.silent = true;
      rna::IntPropertyBuilder(prop).sdna(identifier.c_str());
      DefRNA.silent = false;
      break;
    }
    case PROP_FLOAT: {
      DefRNA.silent = true;
      rna::FloatPropertyBuilder(prop).sdna(identifier.c_str());
      DefRNA.silent = false;
      break;
    }
    case PROP_STRING: {
      DefRNA.silent = true;
      rna::StringPropertyBuilder(prop).sdna(identifier.c_str());
      DefRNA.silent = false;
      break;
    }
    case PROP_ENUM:
      DefRNA.silent = true;
      rna::EnumPropertyBuilder(prop).sdna(identifier.c_str());
      DefRNA.silent = false;
      break;
    case PROP_POINTER:
      DefRNA.silent = true;
      rna::PointerPropertyBuilder(prop).sdna(identifier.c_str());
      DefRNA.silent = false;
      break;
    case PROP_COLLECTION:
      DefRNA.silent = true;
      rna::CollectionPropertyBuilder(prop).sdna(identifier.c_str());
      DefRNA.silent = false;
      break;
  }

  /* Both are typically cleared. */
  rna::PropertyBuilder(prop).update(DefRNA.fallback.property_update.noteflag,
                                    DefRNA.fallback.property_update.updatefunc);
#else
  prop->flag |= PROP_IDPROPERTY;
  prop->flag_internal |= PROP_INTERN_RUNTIME;
  if (cont->prop_lookup_set) {
    cont->prop_lookup_set->add(prop);
  }
#endif

  rna_addtail(&cont->properties, prop);

  return prop;
}

static void rna_def_property_array(PropertyRNA *prop, int length);
static void rna_def_property_multi_array(PropertyRNA *prop, int dimension, const int length[]);

/**
 * Add a struct property that is not an array. Mapping it to a DNA array is an error, checked
 * after all definitions since the DNA member may still change.
 */
static PropertyRNA *rna_def_scalar_property(StructRNA *srna,
                                            const UString identifier,
                                            const PropertyType type,
                                            const PropertySubType subtype)
{
  PropertyRNA *prop = rna_def_property(srna, identifier, type, subtype);
#ifndef RNA_RUNTIME
  if (PropertyDefRNA *dp = rna_find_struct_property_def(srna, prop)) {
    dp->scalar = true;
  }
#endif
  return prop;
}

/** Add an array property, with lengths overriding those from DNA mapping by identifier. */
static PropertyRNA *rna_def_array_property(StructOrFunctionRNA *cont,
                                           const UString identifier,
                                           const PropertyType type,
                                           const PropertySubType subtype,
                                           const Span<int> lengths)
{
  PropertyRNA *prop = rna_def_property(cont, identifier, type, subtype);
  if (lengths.size() == 1) {
    rna_def_property_array(prop, lengths[0]);
  }
  else {
    rna_def_property_multi_array(prop, int(lengths.size()), lengths.data());
  }
  return prop;
}

rna::BoolPropertyBuilder rna::StructBuilder::add_bool(const UString identifier,
                                                      const PropertySubType subtype)
{
  return {srna_, rna_def_scalar_property(srna_, identifier, PROP_BOOLEAN, subtype)};
}

rna::IntPropertyBuilder rna::StructBuilder::add_int(const UString identifier,
                                                    const PropertySubType subtype)
{
  return {srna_, rna_def_scalar_property(srna_, identifier, PROP_INT, subtype)};
}

rna::FloatPropertyBuilder rna::StructBuilder::add_float(const UString identifier,
                                                        const PropertySubType subtype)
{
  return {srna_, rna_def_scalar_property(srna_, identifier, PROP_FLOAT, subtype)};
}

rna::BoolArrayPropertyBuilder rna::StructBuilder::add_bool_array(const UString identifier,
                                                                 const int length,
                                                                 const PropertySubType subtype)
{
  return add_bool_array(identifier, Span<int>(&length, 1), subtype);
}

rna::BoolArrayPropertyBuilder rna::StructBuilder::add_bool_array(const UString identifier,
                                                                 const Span<int> lengths,
                                                                 const PropertySubType subtype)
{
  return {srna_, rna_def_array_property(srna_, identifier, PROP_BOOLEAN, subtype, lengths)};
}

rna::IntArrayPropertyBuilder rna::StructBuilder::add_int_array(const UString identifier,
                                                               const int length,
                                                               const PropertySubType subtype)
{
  return add_int_array(identifier, Span<int>(&length, 1), subtype);
}

rna::IntArrayPropertyBuilder rna::StructBuilder::add_int_array(const UString identifier,
                                                               const Span<int> lengths,
                                                               const PropertySubType subtype)
{
  return {srna_, rna_def_array_property(srna_, identifier, PROP_INT, subtype, lengths)};
}

rna::FloatArrayPropertyBuilder rna::StructBuilder::add_float_array(const UString identifier,
                                                                   const int length,
                                                                   const PropertySubType subtype)
{
  return add_float_array(identifier, Span<int>(&length, 1), subtype);
}

rna::FloatArrayPropertyBuilder rna::StructBuilder::add_float_array(const UString identifier,
                                                                   const Span<int> lengths,
                                                                   const PropertySubType subtype)
{
  return {srna_, rna_def_array_property(srna_, identifier, PROP_FLOAT, subtype, lengths)};
}

rna::StringPropertyBuilder rna::StructBuilder::add_string(const UString identifier,
                                                          const PropertySubType subtype)
{
  return {srna_, rna_def_property(srna_, identifier, PROP_STRING, subtype)};
}

rna::EnumPropertyBuilder rna::StructBuilder::add_enum(const UString identifier,
                                                      const PropertySubType subtype)
{
  return {srna_, rna_def_property(srna_, identifier, PROP_ENUM, subtype)};
}

rna::EnumPropertyBuilder rna::StructBuilder::add_enum_flag(const UString identifier,
                                                           const PropertySubType subtype)
{
  PropertyRNA *prop = rna_def_property(srna_, identifier, PROP_ENUM, subtype);
  prop->flag |= PROP_ENUM_FLAG;
  return {srna_, prop};
}

rna::PointerPropertyBuilder rna::StructBuilder::add_pointer(const UString identifier,
                                                            const PropertySubType subtype)
{
  return {srna_, rna_def_property(srna_, identifier, PROP_POINTER, subtype)};
}

rna::CollectionPropertyBuilder rna::StructBuilder::add_collection(const UString identifier,
                                                                  const PropertySubType subtype)
{
  return {srna_, rna_def_property(srna_, identifier, PROP_COLLECTION, subtype)};
}

rna::PropertyBuilder rna::StructBuilder::add_property(const UString identifier,
                                                      const PropertyType type,
                                                      const PropertySubType subtype)
{
  return {srna_, rna_def_property(srna_, identifier, type, subtype)};
}

rna::BoolParameterBuilder rna::FunctionBuilder::add_bool(const UString identifier,
                                                         const PropertySubType subtype)
{
  return {func_, rna_def_property(func_, identifier, PROP_BOOLEAN, subtype)};
}

rna::IntParameterBuilder rna::FunctionBuilder::add_int(const UString identifier,
                                                       const PropertySubType subtype)
{
  return {func_, rna_def_property(func_, identifier, PROP_INT, subtype)};
}

rna::FloatParameterBuilder rna::FunctionBuilder::add_float(const UString identifier,
                                                           const PropertySubType subtype)
{
  return {func_, rna_def_property(func_, identifier, PROP_FLOAT, subtype)};
}

rna::BoolArrayParameterBuilder rna::FunctionBuilder::add_bool_array(const UString identifier,
                                                                    const int length,
                                                                    const PropertySubType subtype)
{
  return add_bool_array(identifier, Span<int>(&length, 1), subtype);
}

rna::BoolArrayParameterBuilder rna::FunctionBuilder::add_bool_array(const UString identifier,
                                                                    const Span<int> lengths,
                                                                    const PropertySubType subtype)
{
  return {func_, rna_def_array_property(func_, identifier, PROP_BOOLEAN, subtype, lengths)};
}

rna::IntArrayParameterBuilder rna::FunctionBuilder::add_int_array(const UString identifier,
                                                                  const int length,
                                                                  const PropertySubType subtype)
{
  return add_int_array(identifier, Span<int>(&length, 1), subtype);
}

rna::IntArrayParameterBuilder rna::FunctionBuilder::add_int_array(const UString identifier,
                                                                  const Span<int> lengths,
                                                                  const PropertySubType subtype)
{
  return {func_, rna_def_array_property(func_, identifier, PROP_INT, subtype, lengths)};
}

rna::FloatArrayParameterBuilder rna::FunctionBuilder::add_float_array(
    const UString identifier, const int length, const PropertySubType subtype)
{
  return add_float_array(identifier, Span<int>(&length, 1), subtype);
}

rna::FloatArrayParameterBuilder rna::FunctionBuilder::add_float_array(
    const UString identifier, const Span<int> lengths, const PropertySubType subtype)
{
  return {func_, rna_def_array_property(func_, identifier, PROP_FLOAT, subtype, lengths)};
}

rna::StringParameterBuilder rna::FunctionBuilder::add_string(const UString identifier,
                                                             const PropertySubType subtype)
{
  return {func_, rna_def_property(func_, identifier, PROP_STRING, subtype)};
}

rna::EnumParameterBuilder rna::FunctionBuilder::add_enum(const UString identifier,
                                                         const PropertySubType subtype)
{
  return {func_, rna_def_property(func_, identifier, PROP_ENUM, subtype)};
}

rna::EnumParameterBuilder rna::FunctionBuilder::add_enum_flag(const UString identifier,
                                                              const PropertySubType subtype)
{
  PropertyRNA *prop = rna_def_property(func_, identifier, PROP_ENUM, subtype);
  prop->flag |= PROP_ENUM_FLAG;
  return {func_, prop};
}

rna::PointerParameterBuilder rna::FunctionBuilder::add_pointer(const UString identifier,
                                                               const PropertySubType subtype)
{
  return {func_, rna_def_property(func_, identifier, PROP_POINTER, subtype)};
}

rna::CollectionParameterBuilder rna::FunctionBuilder::add_collection(const UString identifier,
                                                                     const PropertySubType subtype)
{
  return {func_, rna_def_property(func_, identifier, PROP_COLLECTION, subtype)};
}

rna::ParameterBuilder rna::FunctionBuilder::add_property(const UString identifier,
                                                         const PropertyType type,
                                                         const PropertySubType subtype)
{
  return {func_, rna_def_property(func_, identifier, type, subtype)};
}

rna::BoolPropertyBuilder rna::StructBuilder::add_bool(const char *identifier,
                                                      const PropertySubType subtype)
{
  return add_bool(UString(identifier), subtype);
}

rna::IntPropertyBuilder rna::StructBuilder::add_int(const char *identifier,
                                                    const PropertySubType subtype)
{
  return add_int(UString(identifier), subtype);
}

rna::FloatPropertyBuilder rna::StructBuilder::add_float(const char *identifier,
                                                        const PropertySubType subtype)
{
  return add_float(UString(identifier), subtype);
}

rna::BoolArrayPropertyBuilder rna::StructBuilder::add_bool_array(const char *identifier,
                                                                 const int length,
                                                                 const PropertySubType subtype)
{
  return add_bool_array(UString(identifier), length, subtype);
}

rna::BoolArrayPropertyBuilder rna::StructBuilder::add_bool_array(const char *identifier,
                                                                 const Span<int> lengths,
                                                                 const PropertySubType subtype)
{
  return add_bool_array(UString(identifier), lengths, subtype);
}

rna::IntArrayPropertyBuilder rna::StructBuilder::add_int_array(const char *identifier,
                                                               const int length,
                                                               const PropertySubType subtype)
{
  return add_int_array(UString(identifier), length, subtype);
}

rna::IntArrayPropertyBuilder rna::StructBuilder::add_int_array(const char *identifier,
                                                               const Span<int> lengths,
                                                               const PropertySubType subtype)
{
  return add_int_array(UString(identifier), lengths, subtype);
}

rna::FloatArrayPropertyBuilder rna::StructBuilder::add_float_array(const char *identifier,
                                                                   const int length,
                                                                   const PropertySubType subtype)
{
  return add_float_array(UString(identifier), length, subtype);
}

rna::FloatArrayPropertyBuilder rna::StructBuilder::add_float_array(const char *identifier,
                                                                   const Span<int> lengths,
                                                                   const PropertySubType subtype)
{
  return add_float_array(UString(identifier), lengths, subtype);
}

rna::StringPropertyBuilder rna::StructBuilder::add_string(const char *identifier,
                                                          const PropertySubType subtype)
{
  return add_string(UString(identifier), subtype);
}

rna::EnumPropertyBuilder rna::StructBuilder::add_enum(const char *identifier,
                                                      const PropertySubType subtype)
{
  return add_enum(UString(identifier), subtype);
}

rna::EnumPropertyBuilder rna::StructBuilder::add_enum_flag(const char *identifier,
                                                           const PropertySubType subtype)
{
  return add_enum_flag(UString(identifier), subtype);
}

rna::PointerPropertyBuilder rna::StructBuilder::add_pointer(const char *identifier,
                                                            const PropertySubType subtype)
{
  return add_pointer(UString(identifier), subtype);
}

rna::CollectionPropertyBuilder rna::StructBuilder::add_collection(const char *identifier,
                                                                  const PropertySubType subtype)
{
  return add_collection(UString(identifier), subtype);
}

rna::PropertyBuilder rna::StructBuilder::add_property(const char *identifier,
                                                      const PropertyType type,
                                                      const PropertySubType subtype)
{
  return add_property(UString(identifier), type, subtype);
}

rna::BoolParameterBuilder rna::FunctionBuilder::add_bool(const char *identifier,
                                                         const PropertySubType subtype)
{
  return add_bool(UString(identifier), subtype);
}

rna::IntParameterBuilder rna::FunctionBuilder::add_int(const char *identifier,
                                                       const PropertySubType subtype)
{
  return add_int(UString(identifier), subtype);
}

rna::FloatParameterBuilder rna::FunctionBuilder::add_float(const char *identifier,
                                                           const PropertySubType subtype)
{
  return add_float(UString(identifier), subtype);
}

rna::BoolArrayParameterBuilder rna::FunctionBuilder::add_bool_array(const char *identifier,
                                                                    const int length,
                                                                    const PropertySubType subtype)
{
  return add_bool_array(UString(identifier), length, subtype);
}

rna::BoolArrayParameterBuilder rna::FunctionBuilder::add_bool_array(const char *identifier,
                                                                    const Span<int> lengths,
                                                                    const PropertySubType subtype)
{
  return add_bool_array(UString(identifier), lengths, subtype);
}

rna::IntArrayParameterBuilder rna::FunctionBuilder::add_int_array(const char *identifier,
                                                                  const int length,
                                                                  const PropertySubType subtype)
{
  return add_int_array(UString(identifier), length, subtype);
}

rna::IntArrayParameterBuilder rna::FunctionBuilder::add_int_array(const char *identifier,
                                                                  const Span<int> lengths,
                                                                  const PropertySubType subtype)
{
  return add_int_array(UString(identifier), lengths, subtype);
}

rna::FloatArrayParameterBuilder rna::FunctionBuilder::add_float_array(
    const char *identifier, const int length, const PropertySubType subtype)
{
  return add_float_array(UString(identifier), length, subtype);
}

rna::FloatArrayParameterBuilder rna::FunctionBuilder::add_float_array(
    const char *identifier, const Span<int> lengths, const PropertySubType subtype)
{
  return add_float_array(UString(identifier), lengths, subtype);
}

rna::StringParameterBuilder rna::FunctionBuilder::add_string(const char *identifier,
                                                             const PropertySubType subtype)
{
  return add_string(UString(identifier), subtype);
}

rna::EnumParameterBuilder rna::FunctionBuilder::add_enum(const char *identifier,
                                                         const PropertySubType subtype)
{
  return add_enum(UString(identifier), subtype);
}

rna::EnumParameterBuilder rna::FunctionBuilder::add_enum_flag(const char *identifier,
                                                              const PropertySubType subtype)
{
  return add_enum_flag(UString(identifier), subtype);
}

rna::PointerParameterBuilder rna::FunctionBuilder::add_pointer(const char *identifier,
                                                               const PropertySubType subtype)
{
  return add_pointer(UString(identifier), subtype);
}

rna::CollectionParameterBuilder rna::FunctionBuilder::add_collection(const char *identifier,
                                                                     const PropertySubType subtype)
{
  return add_collection(UString(identifier), subtype);
}

rna::ParameterBuilder rna::FunctionBuilder::add_property(const char *identifier,
                                                         const PropertyType type,
                                                         const PropertySubType subtype)
{
  return add_property(UString(identifier), type, subtype);
}

rna::BoolPropertyBuilder::BoolPropertyBuilder(PropertyRNA *prop)
    : StructPropertyMixin(nullptr, prop)
{
  BLI_assert(prop->type == PROP_BOOLEAN && prop->arraydimension == 0);
}

rna::IntPropertyBuilder::IntPropertyBuilder(PropertyRNA *prop) : StructPropertyMixin(nullptr, prop)
{
  BLI_assert(prop->type == PROP_INT && prop->arraydimension == 0);
}

rna::FloatPropertyBuilder::FloatPropertyBuilder(PropertyRNA *prop)
    : StructPropertyMixin(nullptr, prop)
{
  BLI_assert(prop->type == PROP_FLOAT && prop->arraydimension == 0);
}

rna::BoolArrayPropertyBuilder::BoolArrayPropertyBuilder(PropertyRNA *prop)
    : StructPropertyMixin(nullptr, prop)
{
  BLI_assert(prop->type == PROP_BOOLEAN && prop->arraydimension != 0);
}

rna::IntArrayPropertyBuilder::IntArrayPropertyBuilder(PropertyRNA *prop)
    : StructPropertyMixin(nullptr, prop)
{
  BLI_assert(prop->type == PROP_INT && prop->arraydimension != 0);
}

rna::FloatArrayPropertyBuilder::FloatArrayPropertyBuilder(PropertyRNA *prop)
    : StructPropertyMixin(nullptr, prop)
{
  BLI_assert(prop->type == PROP_FLOAT && prop->arraydimension != 0);
}

rna::StringPropertyBuilder::StringPropertyBuilder(PropertyRNA *prop)
    : StructPropertyMixin(nullptr, prop)
{
  BLI_assert(prop->type == PROP_STRING);
}

rna::EnumPropertyBuilder::EnumPropertyBuilder(PropertyRNA *prop)
    : StructPropertyMixin(nullptr, prop)
{
  BLI_assert(prop->type == PROP_ENUM);
}

rna::PointerPropertyBuilder::PointerPropertyBuilder(PropertyRNA *prop)
    : StructPropertyMixin(nullptr, prop)
{
  BLI_assert(prop->type == PROP_POINTER);
}

rna::CollectionPropertyBuilder::CollectionPropertyBuilder(PropertyRNA *prop)
    : StructPropertyMixin(nullptr, prop)
{
  BLI_assert(prop->type == PROP_COLLECTION);
}

static void property_flag(PropertyRNA *prop, const PropertyFlag flag)
{
  switch (prop->type) {
    case PROP_ENUM: {
      /* In some cases the flag will have been set, ignore that case. */
      if ((flag & PROP_ENUM_FLAG) && (prop->flag & PROP_ENUM_FLAG) == 0) {
        EnumPropertyRNA *eprop = reinterpret_cast<EnumPropertyRNA *>(prop);
        if (!eprop->items.is_empty()) {
          StructRNA *srna = DefRNA.laststruct;
          CLOG_ERROR(&LOG,
                     "\"%s.%s\", PROP_ENUM_FLAG must be set before setting items",
                     srna->identifier.c_str(),
                     prop->identifier.c_str());
          DefRNA.error = true;
        }
      }
    }
    default:
      break;
  }

  prop->flag |= flag;
  if (flag & PROP_ID_REFCOUNT) {
    prop->flag_internal |= PROP_INTERN_PTR_ID_REFCOUNT_FORCED;
  }
}

static void property_clear_flag(PropertyRNA *prop, const PropertyFlag flag)
{
  prop->flag &= ~flag;
  if (flag & PROP_PTR_NO_OWNERSHIP) {
    prop->flag_internal |= PROP_INTERN_PTR_OWNERSHIP_FORCED;
  }
  if (flag & PROP_ID_REFCOUNT) {
    prop->flag_internal |= PROP_INTERN_PTR_ID_REFCOUNT_FORCED;
  }
}

static void property_override_flag(PropertyRNA *prop, const PropertyOverrideFlag flag)
{
  prop->flag_override |= flag;
}

static void property_clear_override_flag(PropertyRNA *prop, const PropertyOverrideFlag flag)
{
  prop->flag_override &= ~flag;
}

static void property_set_flag(PropertyRNA *prop, const PropertyFlag flag, const bool value)
{
  if (value) {
    property_flag(prop, flag);
  }
  else {
    property_clear_flag(prop, flag);
  }
}

static void property_set_override_flag(PropertyRNA *prop,
                                       const PropertyOverrideFlag flag,
                                       const bool value)
{
  if (value) {
    property_override_flag(prop, flag);
  }
  else {
    property_clear_override_flag(prop, flag);
  }
}

static void property_parameter_flag(PropertyRNA *prop, const ParameterFlag flag)
{
  prop->flag_parameter |= flag;
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::hide_from_ui_workaround()
{
  /* Re-use the hidden flag.
   * This function is mainly used so it's clear that this is a workaround. */
  property_flag(prop(), PROP_HIDDEN);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::editable(const bool value)
{
  property_set_flag(prop(), PROP_EDITABLE, value);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::animatable(const bool value)
{
  property_set_flag(prop(), PROP_ANIMATABLE, value);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::hidden(const bool value)
{
  property_set_flag(prop(), PROP_HIDDEN, value);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::skip_save(const bool value)
{
  property_set_flag(prop(), PROP_SKIP_SAVE, value);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::no_deg_update(const bool value)
{
  property_set_flag(prop(), PROP_NO_DEG_UPDATE, value);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::context_update(const bool value)
{
  property_set_flag(prop(), PROP_CONTEXT_UPDATE, value);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::deg_sync_only(const bool value)
{
  property_set_flag(prop(), PROP_DEG_SYNC_ONLY, value);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::skip_preset(const bool value)
{
  property_set_flag(prop(), PROP_SKIP_PRESET, value);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::library_editable(const bool value)
{
  property_set_flag(prop(), PROP_LIB_EXCEPTION, value);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::idproperty(const bool value)
{
  property_set_flag(prop(), PROP_IDPROPERTY, value);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::force_geometry_eval(const bool value)
{
  property_set_flag(prop(), PROP_FORCE_GEOMETRY_EVAL, value);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::force_undo(const bool value)
{
  property_set_flag(prop(), PROP_FORCE_UNDO, value);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::registerable()
{
  property_flag(prop(), PROP_REGISTER);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::registerable_optional()
{
  property_flag(prop(), PROP_REGISTER_OPTIONAL);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::overridable_library(const bool value)
{
  property_set_override_flag(prop(), PROPOVERRIDE_OVERRIDABLE_LIBRARY, value);
  return self();
}

template<typename Self>
Self &rna::StructPropertyMixin<Self>::override_no_comparison(const bool value)
{
  property_set_override_flag(prop(), PROPOVERRIDE_NO_COMPARISON, value);
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::override_ignore(const bool value)
{
  property_set_override_flag(prop(), PROPOVERRIDE_IGNORE, value);
  return self();
}

template<typename Self> Self &rna::ParameterMixin<Self>::required()
{
  property_parameter_flag(prop(), PARM_REQUIRED);
  return self();
}

template<typename Self> Self &rna::ParameterMixin<Self>::output()
{
  property_parameter_flag(prop(), PARM_OUTPUT);
  return self();
}

template<typename Self> Self &rna::ParameterMixin<Self>::pyfunc_register_optional()
{
  property_parameter_flag(prop(), PARM_PYFUNC_REGISTER_OPTIONAL);
  return self();
}

/* Flags specific to property types. */

template<typename Self> Self &rna::IntBaseStructMixin<Self>::proportional(const bool value)
{
  property_set_flag(prop(), PROP_PROPORTIONAL, value);
  return self();
}

template<typename Self> Self &rna::IntBaseStructMixin<Self>::textedit_update(const bool value)
{
  property_set_flag(prop(), PROP_TEXTEDIT_UPDATE, value);
  return self();
}

template<typename Self> Self &rna::FloatBaseStructMixin<Self>::proportional(const bool value)
{
  property_set_flag(prop(), PROP_PROPORTIONAL, value);
  return self();
}

template<typename Self> Self &rna::FloatBaseStructMixin<Self>::textedit_update(const bool value)
{
  property_set_flag(prop(), PROP_TEXTEDIT_UPDATE, value);
  return self();
}

template<typename Self> Self &rna::StringMixin<Self>::never_null(const bool value)
{
  property_set_flag(prop(), PROP_NEVER_NULL, value);
  return self();
}

rna::StringPropertyBuilder &rna::StringPropertyBuilder::never_unlink(const bool value)
{
  property_set_flag(prop_, PROP_NEVER_UNLINK, value);
  return *this;
}

rna::StringPropertyBuilder &rna::StringPropertyBuilder::path_output(const bool value)
{
  property_set_flag(prop_, PROP_PATH_OUTPUT, value);
  return *this;
}

template<typename Self>
Self &rna::StringMixin<Self>::path_supports_blend_relative(const bool value)
{
  property_set_flag(prop(), PROP_PATH_SUPPORTS_BLEND_RELATIVE, value);
  return self();
}

rna::StringPropertyBuilder &rna::StringPropertyBuilder::path_supports_templates(const bool value)
{
  property_set_flag(prop_, PROP_PATH_SUPPORTS_TEMPLATES, value);
  return *this;
}

rna::StringPropertyBuilder &rna::StringPropertyBuilder::textedit_update(const bool value)
{
  property_set_flag(prop_, PROP_TEXTEDIT_UPDATE, value);
  return *this;
}

template<typename Self> Self &rna::EnumMixin<Self>::enum_no_translate(const bool value)
{
  property_set_flag(prop(), PROP_ENUM_NO_TRANSLATE, value);
  return self();
}

template<typename Self> Self &rna::EnumMixin<Self>::enum_no_context(const bool value)
{
  property_set_flag(prop(), PROP_ENUM_NO_CONTEXT, value);
  return self();
}

template<typename Self> Self &rna::PointerMixin<Self>::never_null(const bool value)
{
  property_set_flag(prop(), PROP_NEVER_NULL, value);
  return self();
}

rna::PointerPropertyBuilder &rna::PointerPropertyBuilder::never_unlink(const bool value)
{
  property_set_flag(prop_, PROP_NEVER_UNLINK, value);
  return *this;
}

rna::PointerPropertyBuilder &rna::PointerPropertyBuilder::no_ownership(const bool value)
{
  property_set_flag(prop_, PROP_PTR_NO_OWNERSHIP, value);
  return *this;
}

rna::PointerPropertyBuilder &rna::PointerPropertyBuilder::id_self_check(const bool value)
{
  property_set_flag(prop_, PROP_ID_SELF_CHECK, value);
  return *this;
}

rna::PointerPropertyBuilder &rna::PointerPropertyBuilder::id_refcount(const bool value)
{
  property_set_flag(prop_, PROP_ID_REFCOUNT, value);
  return *this;
}

rna::PointerParameterBuilder &rna::PointerParameterBuilder::rna_pointer()
{
  property_parameter_flag(prop_, PARM_RNAPTR);
  return *this;
}

rna::PointerParameterBuilder &rna::PointerParameterBuilder::rna_pointer_ref()
{
  /* #PROP_THICK_WRAP is set by default for pointer parameters, to store a copy. */
  property_parameter_flag(prop_, PARM_RNAPTR);
  property_clear_flag(prop_, PROP_THICK_WRAP);
  return *this;
}

/* Dynamic arrays and strings. */

static void rna_def_property_dynamic_array(PropertyRNA *prop, const char *getlength)
{
  prop->flag |= PROP_DYNAMIC;
  if (getlength) {
    prop->getlength = reinterpret_cast<PropArrayLengthGetFunc>(const_cast<char *>(getlength));
  }
}

template<typename Self> Self &rna::BoolArrayMixin<Self>::dynamic(const char *getlength)
{
  rna_def_property_dynamic_array(prop(), getlength);
  return self();
}

template<typename Self> Self &rna::IntArrayMixin<Self>::dynamic(const char *getlength)
{
  rna_def_property_dynamic_array(prop(), getlength);
  return self();
}

template<typename Self> Self &rna::FloatArrayMixin<Self>::dynamic(const char *getlength)
{
  rna_def_property_dynamic_array(prop(), getlength);
  return self();
}

rna::IntArrayPropertyBuilder &rna::IntArrayPropertyBuilder::py_copy()
{
  property_flag(prop_, PROP_THICK_WRAP);
  return *this;
}

rna::FloatArrayPropertyBuilder &rna::FloatArrayPropertyBuilder::py_copy()
{
  property_flag(prop_, PROP_THICK_WRAP);
  return *this;
}

rna::StringParameterBuilder &rna::StringParameterBuilder::buffer(const int maxlength)
{
  property_flag(prop_, PROP_THICK_WRAP);
  return this->maxlength(maxlength);
}

rna::StringParameterBuilder &rna::StringParameterBuilder::allocated()
{
  property_flag(prop_, PROP_DYNAMIC);
  return *this;
}

rna::CollectionPropertyBuilder &rna::CollectionPropertyBuilder::never_null(const bool value)
{
  property_set_flag(prop_, PROP_NEVER_NULL, value);
  return *this;
}

rna::CollectionPropertyBuilder &rna::CollectionPropertyBuilder::no_ownership(const bool value)
{
  property_set_flag(prop_, PROP_PTR_NO_OWNERSHIP, value);
  return *this;
}

rna::CollectionPropertyBuilder &rna::CollectionPropertyBuilder::override_library_insertion(
    const bool value)
{
  property_set_override_flag(prop_, PROPOVERRIDE_LIBRARY_INSERTION, value);
  return *this;
}

rna::CollectionPropertyBuilder &rna::CollectionPropertyBuilder::override_no_prop_name(
    const bool value)
{
  property_set_override_flag(prop_, PROPOVERRIDE_NO_PROP_NAME, value);
  return *this;
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::tags(const int tags)
{
  prop()->tags |= tags;
  return self();
}

template<typename Self>
Self &rna::StructPropertyMixin<Self>::path_template_type(
    const PropertyPathTemplateType path_template_type)
{
  prop()->path_template_type = path_template_type;
  return self();
}

template<typename Self, typename Owner>
Self &rna::PropertyMixin<Self, Owner>::subtype(const PropertySubType subtype)
{
  prop()->subtype = subtype;
  return self();
}

static void rna_def_property_array(PropertyRNA *prop, int length)
{
  StructRNA *srna = DefRNA.laststruct;

  if (length < 0) {
    CLOG_ERROR(&LOG,
               "\"%s.%s\", array length must be zero of greater.",
               srna->identifier.c_str(),
               prop->identifier.c_str());
    DefRNA.error = true;
    return;
  }

  if (prop->arraydimension > 1) {
    CLOG_ERROR(&LOG,
               "\"%s.%s\", array dimensions has been set to %u but would be overwritten as 1.",
               srna->identifier.c_str(),
               prop->identifier.c_str(),
               prop->arraydimension);
    DefRNA.error = true;
    return;
  }

  prop->arraylength[0] = length;
  prop->totarraylength = length;
  prop->arraydimension = 1;
}

const float rna_default_quaternion[4] = {1, 0, 0, 0};
const float rna_default_axis_angle[4] = {0, 0, 1, 0};
const float rna_default_scale_3d[3] = {1, 1, 1};

static void rna_def_property_multi_array(PropertyRNA *prop, int dimension, const int length[])
{
  StructRNA *srna = DefRNA.laststruct;
  int i;

  if (dimension < 1 || dimension > RNA_MAX_ARRAY_DIMENSION) {
    CLOG_ERROR(&LOG,
               "\"%s.%s\", array dimension must be between 1 and %d.",
               srna->identifier.c_str(),
               prop->identifier.c_str(),
               RNA_MAX_ARRAY_DIMENSION);
    DefRNA.error = true;
    return;
  }

  prop->arraydimension = dimension;
  prop->totarraylength = 0;

  if (length) {
    memcpy(prop->arraylength, length, sizeof(int) * dimension);

    prop->totarraylength = length[0];
    for (i = 1; i < dimension; i++) {
      prop->totarraylength *= length[i];
    }
  }
  else {
    memset(prop->arraylength, 0, sizeof(prop->arraylength));
  }

  /* TODO: make sure `arraylength` values are sane. */
}

void RNA_def_property_array_length_set(PropertyRNA *prop, const int length)
{
  BLI_assert(prop->arraydimension == 1);
  rna_def_property_array(prop, length);
}

template<typename Self, typename Owner>
Self &rna::PropertyMixin<Self, Owner>::label(const char *label)
{
  prop()->name = label;
  return self();
}

template<typename Self, typename Owner>
Self &rna::PropertyMixin<Self, Owner>::description(const char *description)
{
  prop()->description = description;
  return self();
}

template<typename Self, typename Owner>
Self &rna::PropertyMixin<Self, Owner>::deprecated(const char *note,
                                                  const short version,
                                                  const short removal_version)
{
  BLI_assert(prop()->deprecated == nullptr);
  BLI_assert(note != nullptr);
  BLI_assert(version > 0);
  BLI_assert(removal_version > version);
  /* Prevent adding deprecation warnings for future Blender versions, this should never be needed.
   * Note that one version in the future is still allowed, as this might be useful in some rare
   * cases. */
  BLI_assert_msg(version <= BLENDER_VERSION + 1,
                 "Deprecation version is set in a future version of Blender");

  /* This message is to alert developers of deprecation
   * without breaking the build after a version bump. */
  if (removal_version <= BLENDER_VERSION) {
    fprintf(stderr,
            "\nWARNING: \"%s.%s\" deprecation starting at %d.%d marks this property to be removed "
            "in the current Blender version!\n\n",
            self().owner_ ? self().owner_->identifier.c_str() : "(unknown)",
            prop()->identifier.c_str(),
            version / 100,
            version % 100);
  }

#ifndef RNA_RUNTIME
  DeprecatedRNA *deprecated = static_cast<DeprecatedRNA *>(rna_calloc(sizeof(DeprecatedRNA)));
#else
  /* Freed in #RNA_def_property_free_pointers. */
  DeprecatedRNA *deprecated = MEM_new<DeprecatedRNA>(__func__);
#endif
  deprecated->note = note;
  deprecated->version = version;
  deprecated->removal_version = removal_version;
  prop()->deprecated = deprecated;
  return self();
}

template<typename Self>
Self &rna::StructPropertyMixin<Self>::icon(const int icon, const int consecutive)
{
  prop()->icon = icon;
  if (consecutive != 0) {
    property_flag(prop(), PROP_ICONS_CONSECUTIVE);
  }
  if (consecutive < 0) {
    property_flag(prop(), PROP_ICONS_REVERSE);
  }
  return self();
}

/** Check the soft range, step and precision of an int or float property in debug builds. */
static void rna_def_property_ui_range_check(const PropertyRNA *prop,
                                            const double min,
                                            const double max,
                                            const double step,
                                            const int precision)
{
#ifndef NDEBUG
  StructRNA *srna = DefRNA.laststruct;

  if (min > max) {
    CLOG_ERROR(&LOG, "\"%s.%s\", min > max.", srna->identifier.c_str(), prop->identifier.c_str());
    DefRNA.error = true;
  }

  if (step < 0 || step > 1000) {
    CLOG_ERROR(&LOG,
               "\"%s.%s\", step outside range.",
               srna->identifier.c_str(),
               prop->identifier.c_str());
    DefRNA.error = true;
  }

  if (step == 0) {
    CLOG_ERROR(
        &LOG, "\"%s.%s\", step is zero.", srna->identifier.c_str(), prop->identifier.c_str());
    DefRNA.error = true;
  }

  if (precision < -1 || precision > UI_PRECISION_FLOAT_MAX) {
    CLOG_ERROR(&LOG,
               "\"%s.%s\", precision outside range.",
               srna->identifier.c_str(),
               prop->identifier.c_str());
    DefRNA.error = true;
  }
#else
  UNUSED_VARS(prop, min, max, step, precision);
#endif
}

template<typename Self> Self &rna::IntBaseMixin<Self>::soft_range(const int min, const int max)
{
  IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop());
  rna_def_property_ui_range_check(prop(), min, max, iprop->step, 0);
  iprop->softmin = min;
  iprop->softmax = max;
  return self();
}

template<typename Self> Self &rna::IntBaseMixin<Self>::step(const int step)
{
  IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop());
  rna_def_property_ui_range_check(prop(), iprop->softmin, iprop->softmax, step, 0);
  iprop->step = step;
  return self();
}

template<typename Self>
Self &rna::FloatBaseMixin<Self>::soft_range(const float min, const float max)
{
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop());
  rna_def_property_ui_range_check(prop(), min, max, fprop->step, fprop->precision);
  fprop->softmin = min;
  fprop->softmax = max;
  return self();
}

template<typename Self> Self &rna::FloatBaseMixin<Self>::step(const float step)
{
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop());
  rna_def_property_ui_range_check(prop(), fprop->softmin, fprop->softmax, step, fprop->precision);
  fprop->step = step;
  return self();
}

template<typename Self> Self &rna::FloatBaseMixin<Self>::precision(const int precision)
{
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop());
  rna_def_property_ui_range_check(prop(), fprop->softmin, fprop->softmax, fprop->step, precision);
  fprop->precision = precision;
  return self();
}

template<typename Self>
Self &rna::IntBaseStructMixin<Self>::scale_type(const PropertyScaleType scale_type)
{
  IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop());
  iprop->ui_scale_type = scale_type;
  return self();
}

template<typename Self>
Self &rna::FloatBaseStructMixin<Self>::scale_type(const PropertyScaleType scale_type)
{
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop());
  fprop->ui_scale_type = scale_type;
  return self();
}

/** Check the hard range of an int or float property in debug builds. */
static void rna_def_property_range_check(const PropertyRNA *prop,
                                         const double min,
                                         const double max)
{
#ifndef NDEBUG
  if (min > max) {
    StructRNA *srna = DefRNA.laststruct;
    CLOG_ERROR(&LOG, "\"%s.%s\", min > max.", srna->identifier.c_str(), prop->identifier.c_str());
    DefRNA.error = true;
  }
#else
  UNUSED_VARS(prop, min, max);
#endif
}

template<typename Self> Self &rna::IntBaseMixin<Self>::range(const int min, const int max)
{
  rna_def_property_range_check(prop(), min, max);

  IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop());
  iprop->hardmin = min;
  iprop->hardmax = max;
  iprop->softmin = std::max(min, iprop->hardmin);
  iprop->softmax = std::min(max, iprop->hardmax);
  return self();
}

template<typename Self> Self &rna::FloatBaseMixin<Self>::range(const float min, const float max)
{
  rna_def_property_range_check(prop(), min, max);

  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop());
  fprop->hardmin = min;
  fprop->hardmax = max;
  fprop->softmin = std::max(min, fprop->hardmin);
  fprop->softmax = std::min(max, fprop->hardmax);
  return self();
}

#ifndef RNA_RUNTIME
template<typename Self> Self &rna::PointerMixin<Self>::struct_type(const char *type)
{
  PointerPropertyRNA *pprop = reinterpret_cast<PointerPropertyRNA *>(prop());
  pprop->pointer_type = reinterpret_cast<StructRNA *>(const_cast<char *>(type));
  return self();
}

template<typename Self> Self &rna::CollectionMixin<Self>::struct_type(const char *type)
{
  CollectionPropertyRNA *cprop = reinterpret_cast<CollectionPropertyRNA *>(prop());
  cprop->item_type = reinterpret_cast<StructRNA *>(const_cast<char *>(type));
  return self();
}
#else
/** Owner struct of a property, null for function parameters. */
static StructRNA *owner_struct(StructRNA *srna)
{
  return srna;
}
static StructRNA *owner_struct(FunctionRNA * /*func*/)
{
  return nullptr;
}

template<typename Self> Self &rna::PointerMixin<Self>::struct_type(StructRNA *type)
{
  /* Never valid when defined from python. */
  StructRNA *srna = DefRNA.laststruct;
  /* Check between the owner struct and `srna` is mandatory, since when defined from python
   * `DefRNA.laststruct` is not valid.
   * This is not an issue as bpy code already checks for this case on its own. */
  const bool check_struct = owner_struct(self().owner_) == srna && srna != nullptr;

  const bool is_id_type = (type->flag & STRUCT_ID) != 0;

  PointerPropertyRNA *pprop = reinterpret_cast<PointerPropertyRNA *>(prop());
  pprop->pointer_type = type;

  /* ID pointers are editable. */
  if (is_id_type) {
    property_flag(prop(), PROP_EDITABLE);
  }

  if (check_struct && (srna->flag & STRUCT_NO_DATABLOCK_IDPROPERTIES) != 0 && is_id_type) {
    CLOG_ERROR(&LOG,
               "\"%s.%s\", this struct type (probably an Operator, Keymap or UserPreference) "
               "does not accept ID pointer properties.",
               srna->identifier.c_str(),
               prop()->identifier.c_str());
    DefRNA.error = true;
    return self();
  }
  if (check_struct && (srna->flag & STRUCT_NO_DNASTRUCT_IDPROPERTIES) != 0 &&
      RNA_struct_idprops_contains_struct(type))
  {
    CLOG_ERROR(&LOG,
               "\"%s.%s\", this struct type (probably an Operator) "
               "does not accept struct properties (e.g. CurveMapping).",
               srna->identifier.c_str(),
               prop()->identifier.c_str());
    DefRNA.error = true;
    return self();
  }

  if ((prop()->flag_internal & PROP_INTERN_PTR_ID_REFCOUNT_FORCED) == 0 && type &&
      (type->flag & STRUCT_ID_REFCOUNT))
  {
    /* Do not use #flag, to avoid this automatic flag definition to set
     * #PROP_INTERN_PTR_ID_REFCOUNT_FORCED. */
    prop()->flag |= PROP_ID_REFCOUNT;
  }

  if (is_id_type) {
    property_flag(prop(), PROP_PTR_NO_OWNERSHIP);
  }
  return self();
}

template<typename Self> Self &rna::CollectionMixin<Self>::struct_type(StructRNA *type)
{
  CollectionPropertyRNA *cprop = reinterpret_cast<CollectionPropertyRNA *>(prop());
  cprop->item_type = type;

  if (type->flag & STRUCT_ID) {
    property_flag(prop(), PROP_PTR_NO_OWNERSHIP);
  }
  return self();
}
#endif

template<typename Self> Self &rna::EnumMixin<Self>::native_type(const char *native_enum_type)
{
  EnumPropertyRNA *eprop = reinterpret_cast<EnumPropertyRNA *>(prop());
  eprop->native_enum_type = native_enum_type;
  return self();
}

template<typename Self> Self &rna::EnumMixin<Self>::items(const Span<EnumPropertyItem> items)
{
  int i, defaultfound = 0, defaultflag = 0;

#ifndef RNA_RUNTIME
  StructRNA *srna = DefRNA.laststruct;

  /* Access DNA size & range (for additional sanity checks). */
  int enum_dna_size = -1;
  int enum_dna_value_min = 0, enum_dna_value_max = 0;
  /* If this is larger, this is likely a string which can sometimes store enums. */
  if (PropertyDefRNA *dp = rna_find_struct_property_def(srna, prop())) {
    if (dp->dnatype.is_empty()) {
      /* Unfortunately this happens when #PropertyDefRNA::dnastructname is for example
       * `type->region_type` there isn't a convenient way to access the int size. */
    }
    else if (dp->dnaarraylength > 1) {
      /* When an array this is likely a string using get/set functions for enum access. */
    }
    else if (const RnaDnaTypeInfo type_info = rna_dnatype_primitive_info(dp->dnatype);
             type_info.size == 0)
    {
      /* Function-callback / non-primitive enums fall through here. */
    }
    else {
      enum_dna_size = type_info.size;
      if (!type_info.is_integer) {
        CLOG_ERROR(&LOG,
                   "\"%s.%s\", enum type \"%s\" size is not known.",
                   srna->identifier.c_str(),
                   prop()->identifier.c_str(),
                   dp->dnatype.c_str());
      }
      else {
        enum_dna_value_min = type_info.value_min;
        enum_dna_value_max = type_info.value_max;
      }
    }
  }
#endif

  EnumPropertyRNA *eprop = reinterpret_cast<EnumPropertyRNA *>(prop());
  eprop->items = items;
  for (i = 0; i < items.size(); i++) {
    if (items[i].identifier[0]) {
#ifndef RNA_RUNTIME
      /* Don't allow spaces in internal enum items (it's fine for Python ones). */
      if (strstr(items[i].identifier, " ")) {
        CLOG_ERROR(&LOG,
                   "\"%s.%s\", enum identifiers must not contain spaces.",
                   srna->identifier.c_str(),
                   prop()->identifier.c_str());
        DefRNA.error = true;
        break;
      }

      /* When the integer size is known, check the flag wont fit. */
      if (enum_dna_size != -1) {
        if (prop()->flag & PROP_ENUM_FLAG) {
          uint32_t enum_type_mask = 0;
          if (enum_dna_size == 1) {
            enum_type_mask = 0xff;
          }
          else if (enum_dna_size == 2) {
            enum_type_mask = 0xffff;
          }
          if (enum_type_mask != 0) {
            if (uint32_t(items[i].value) != (uint32_t(items[i].value) & enum_type_mask)) {
              CLOG_ERROR(&LOG,
                         "\"%s.%s\", enum value for '%s' does not fit into %d byte(s).",
                         srna->identifier.c_str(),
                         prop()->identifier.c_str(),
                         items[i].identifier,
                         enum_dna_size);
              DefRNA.error = true;
              break;
            }
          }
        }
        else {
          if (ELEM(enum_dna_size, 1, 2)) {
            if ((items[i].value < enum_dna_value_min) || (items[i].value > enum_dna_value_max)) {
              CLOG_ERROR(&LOG,
                         "\"%s.%s\", enum value for '%s' is outside of range [%d - %d].",
                         srna->identifier.c_str(),
                         prop()->identifier.c_str(),
                         items[i].identifier,
                         enum_dna_value_min,
                         enum_dna_value_max);
              DefRNA.error = true;
              break;
            }
          }
        }
      }
#endif

      if (prop()->flag & PROP_ENUM_FLAG) {
        defaultflag |= items[i].value;
      }
      else {
        if (items[i].value == eprop->defaultvalue) {
          defaultfound = 1;
        }
      }
    }
  }

  if (prop()->flag & PROP_ENUM_FLAG) {
    /* This may have been initialized from the DNA defaults.
     * In rare cases the DNA defaults define flags assigned to other RNA properties.
     * In this case it's necessary to mask the default. */
    eprop->defaultvalue &= defaultflag;
  }
  else {
    if (!defaultfound) {
      for (i = 0; i < items.size(); i++) {
        if (items[i].identifier[0]) {
          eprop->defaultvalue = items[i].value;
          break;
        }
      }
    }
  }

  return self();
}

template<typename Self> Self &rna::StringMixin<Self>::maxlength(const int maxlength)
{
  StringPropertyRNA *sprop = reinterpret_cast<StringPropertyRNA *>(prop());
  sprop->maxlength = maxlength;
  return self();
}

template<typename Self> Self &rna::BoolMixin<Self>::default_value(const bool value)
{
  BoolPropertyRNA *bprop = reinterpret_cast<BoolPropertyRNA *>(prop());
  BLI_assert(ELEM(value, false, true));
#ifndef RNA_RUNTIME
  /* Default may be set from items. */
  if (bprop->defaultvalue) {
    StructRNA *srna = DefRNA.laststruct;
    CLOG_ERROR(
        &LOG, "\"%s.%s\", set from DNA.", srna->identifier.c_str(), prop()->identifier.c_str());
  }
#endif
  bprop->defaultvalue = value;
  return self();
}

/** Copy array defaults, owned by the property. */
template<typename T>
static const T *rna_def_property_default_array(PropertyRNA *prop,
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
  T *array = static_cast<T *>(rna_calloc(values.size_in_bytes()));
#endif
  std::copy(values.begin(), values.end(), array);
  return array;
}

template<typename Self> Self &rna::BoolArrayMixin<Self>::default_value(const bool value)
{
  BoolPropertyRNA *bprop = reinterpret_cast<BoolPropertyRNA *>(prop());
  BLI_assert(ELEM(value, false, true));
  bprop->defaultvalue = value;
  return self();
}

template<typename Self> Self &rna::BoolArrayMixin<Self>::default_value(const Span<bool> values)
{
  BoolPropertyRNA *bprop = reinterpret_cast<BoolPropertyRNA *>(prop());
  bprop->defaultarray = rna_def_property_default_array(prop(), bprop->defaultarray, values);
  return self();
}

template<typename Self> Self &rna::IntMixin<Self>::default_value(const int value)
{
  IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop());
#ifndef RNA_RUNTIME
  if (iprop->defaultvalue != 0) {
    StructRNA *srna = DefRNA.laststruct;
    CLOG_ERROR(
        &LOG, "\"%s.%s\", set from DNA.", srna->identifier.c_str(), prop()->identifier.c_str());
  }
#endif
  iprop->defaultvalue = value;
  return self();
}

template<typename Self> Self &rna::IntArrayMixin<Self>::default_value(const int value)
{
  IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop());
#ifndef RNA_RUNTIME
  if (iprop->defaultvalue != 0) {
    StructRNA *srna = DefRNA.laststruct;
    CLOG_ERROR(
        &LOG, "\"%s.%s\", set from DNA.", srna->identifier.c_str(), prop()->identifier.c_str());
  }
#endif
  iprop->defaultvalue = value;
  return self();
}

template<typename Self> Self &rna::IntArrayMixin<Self>::default_value(const Span<int> values)
{
  IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop());
  iprop->defaultarray = rna_def_property_default_array(prop(), iprop->defaultarray, values);
  return self();
}

template<typename Self> Self &rna::FloatMixin<Self>::default_value(const float value)
{
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop());
#ifndef RNA_RUNTIME
  if (fprop->defaultvalue != 0) {
    StructRNA *srna = DefRNA.laststruct;
    CLOG_ERROR(
        &LOG, "\"%s.%s\", set from DNA.", srna->identifier.c_str(), prop()->identifier.c_str());
  }
#endif
  fprop->defaultvalue = value;
  return self();
}

template<typename Self> Self &rna::FloatArrayMixin<Self>::default_value(const float value)
{
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop());
#ifndef RNA_RUNTIME
  if (fprop->defaultvalue != 0) {
    StructRNA *srna = DefRNA.laststruct;
    CLOG_ERROR(
        &LOG, "\"%s.%s\", set from DNA.", srna->identifier.c_str(), prop()->identifier.c_str());
  }
#endif
  fprop->defaultvalue = value;
  return self();
}

template<typename Self> Self &rna::FloatArrayMixin<Self>::default_value(const Span<float> values)
{
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop());
  fprop->defaultarray = rna_def_property_default_array(prop(), fprop->defaultarray, values);
  return self();
}

template<typename Self> Self &rna::StringMixin<Self>::default_value(const char *value)
{
  if (value == nullptr) {
    return self();
  }

  StructRNA *srna = DefRNA.laststruct;
  StringPropertyRNA *sprop = reinterpret_cast<StringPropertyRNA *>(prop());

  if (!value[0]) {
    CLOG_ERROR(&LOG,
               "\"%s.%s\", empty string passed (don't call in this case).",
               srna->identifier.c_str(),
               prop()->identifier.c_str());
    DefRNA.error = true;
    // BLI_assert(0);
    return self();
  }
#ifndef RNA_RUNTIME
  if (sprop->defaultvalue != nullptr && sprop->defaultvalue[0]) {
    CLOG_ERROR(
        &LOG, "\"%s.%s\", set from DNA.", srna->identifier.c_str(), prop()->identifier.c_str());
  }
#endif
  sprop->defaultvalue = value;
  return self();
}

template<typename Self> Self &rna::EnumMixin<Self>::default_value(const int value)
{
  StructRNA *srna = DefRNA.laststruct;
  int defaultfound = 0;

  EnumPropertyRNA *eprop = reinterpret_cast<EnumPropertyRNA *>(prop());
  eprop->defaultvalue = value;

  if (prop()->flag & PROP_ENUM_FLAG) {
    /* check all bits are accounted for */
    int totflag = 0;
    for (const EnumPropertyItem &item : eprop->items) {
      if (item.identifier[0]) {
        totflag |= item.value;
      }
    }

    if (eprop->defaultvalue & ~totflag) {
      CLOG_ERROR(&LOG,
                 "\"%s.%s\", default includes unused bits (%d).",
                 srna->identifier.c_str(),
                 prop()->identifier.c_str(),
                 eprop->defaultvalue & ~totflag);
      DefRNA.error = true;
    }
  }
  else {
    for (const EnumPropertyItem &item : eprop->items) {
      if (item.identifier[0] && item.value == eprop->defaultvalue) {
        defaultfound = 1;
      }
    }

    if (!defaultfound && !eprop->items.is_empty()) {
      if (value == 0) {
        eprop->defaultvalue = eprop->items[0].value;
      }
      else {
        CLOG_ERROR(&LOG,
                   "\"%s.%s\", default is not in items.",
                   srna->identifier.c_str(),
                   prop()->identifier.c_str());
        DefRNA.error = true;
      }
    }
  }

  return self();
}

/* SDNA */

#ifndef RNA_RUNTIME

static PropertyDefRNA *rna_def_property_sdna(PropertyRNA *prop,
                                             const char *structname,
                                             const char *propname)
{
  StructDefRNA *ds;
  PropertyDefRNA *dp;

  dp = rna_find_struct_property_def(DefRNA.laststruct, prop);
  if (dp == nullptr) {
    return nullptr;
  }

  ds = rna_find_struct_def(reinterpret_cast<StructRNA *>(dp->cont));

  if (!structname) {
    structname = ds->dnaname.c_str();
  }
  if (!propname) {
    propname = prop->identifier.c_str();
  }

  if (!rna_find_sdna_member(structname, propname, dp)) {
    if (DefRNA.silent) {
      return nullptr;
    }
    if (!DefRNA.verify) {
      /* some basic values to survive even with sdna info */
      dp->dnastructname = structname;
      dp->dnaname = propname;
      dp->dnaarraylength = (prop->type == PROP_BOOLEAN) ? 1 : 0;
      dp->dnapointerlevel = (prop->type == PROP_POINTER) ? 1 : 0;
      return dp;
    }
    CLOG_ERROR(&LOG,
               "\"%s.%s\" (identifier \"%s\") not found. Struct must be in DNA.",
               structname,
               propname,
               prop->identifier.c_str());
    DefRNA.error = true;
    return nullptr;
  }

  if (dp->dnaarraylength > 1) {
    prop->arraylength[0] = dp->dnaarraylength;
    prop->totarraylength = dp->dnaarraylength;
    prop->arraydimension = 1;
  }
  else {
    prop->arraydimension = 0;
    prop->totarraylength = 0;
  }

  dp->dnastructname = structname;
  if (!ds->dnafromname.is_empty()) {
    dp->dnastructfromname = ds->dnafromname;
  }
  if (!ds->dnafromprop.is_empty()) {
    dp->dnastructfromprop = ds->dnafromprop;
  }
  dp->dnaname = propname;

  return dp;
}

static void rna_def_property_boolean_sdna(PropertyRNA *prop,
                                          const char *structname,
                                          const char *propname,
                                          const int64_t booleanbit,
                                          const bool booleannegative,
                                          const int length)
{
  PropertyDefRNA *dp;
  BoolPropertyRNA *bprop = reinterpret_cast<BoolPropertyRNA *>(prop);
  StructRNA *srna = DefRNA.laststruct;

  BLI_assert(length > 0);

  /* In 'bitset array' case, ensure that the booleanbit value has a single bit enabled, and find
   * its 'index'. */
  uint bit_index = 0;
  if (length > 1) {
    if (booleanbit <= 0) {
      CLOG_ERROR(&LOG,
                 "%s.%s is using a null or negative 'booleanbit' value of %" PRId64
                 ", which is invalid "
                 "for 'bitset arrays' boolean properties.",
                 srna->identifier.c_str(),
                 prop->identifier.c_str(),
                 booleanbit);
      DefRNA.error = true;
      return;
    }

    bit_index = bitscan_forward_uint64(*reinterpret_cast<const uint64_t *>(&booleanbit));
    if ((booleanbit & ~(1 << bit_index)) != 0) {
      CLOG_ERROR(&LOG,
                 "%s.%s is using a multi-bit 'booleanbit' value of %" PRId64
                 ", which is invalid for "
                 "'bitset arrays' boolean properties.",
                 srna->identifier.c_str(),
                 prop->identifier.c_str(),
                 booleanbit);
      DefRNA.error = true;
      return;
    }
  }

  dp = rna_def_property_sdna(prop, structname, propname);
  if (!dp) {
    return;
  }

  if (!DefRNA.silent) {
    /* Error check to ensure floats are not wrapped as integers/booleans. */
    if (!dp->dnatype.is_empty() && !is_dnatype_boolean_compat(dp->dnatype)) {
      CLOG_ERROR(&LOG,
                 "%s.%s is a '%s' but wrapped as type '%s'.",
                 srna->identifier.c_str(),
                 prop->identifier.c_str(),
                 dp->dnatype.c_str(),
                 RNA_property_typename(prop->type));
      DefRNA.error = true;
      return;
    }
  }

  const bool is_bitset_array = (length > 1);
  if (is_bitset_array) {
    if (DefRNA.verify) {
      const int dna_size = rna_dnatype_primitive_info(dp->dnatype).size *
                           std::max(dp->dnaarraylength, 1);
      const short max_length = (dna_size * 8) -
                               (is_dnatype_boolean_bitshift_fullrange_compat(dp->dnatype) ? 0 : 1);
      if ((bit_index + length) > max_length) {
        CLOG_ERROR(&LOG,
                   "%s.%s is a '%s' of %d bytes, but wrapped as type '%s' 'bitset array' of %d "
                   "items starting at bit %u.",
                   srna->identifier.c_str(),
                   prop->identifier.c_str(),
                   dp->dnatype.c_str(),
                   dna_size,
                   RNA_property_typename(prop->type),
                   length,
                   bit_index);
        DefRNA.error = true;
        return;
      }
    }
    rna_def_property_array(prop, length);
  }

  dp->booleanbit = booleanbit;
  dp->booleannegative = booleannegative;

  /* Set the default if possible. */
  if (dp->dnadefaultdata) {
    bool has_default = true;
    if (prop->totarraylength > 0) {
      has_default = false;
      if (debugSRNA_defaults) {
        fprintf(stderr, "%s default: unsupported boolean array default\n", __func__);
      }
    }
    else {
      if (dp->dnatype == "char") {
        bprop->defaultvalue = *(const char *)dp->dnadefaultdata & booleanbit;
      }
      else if (dp->dnatype == "short") {
        bprop->defaultvalue = *(const short *)dp->dnadefaultdata & booleanbit;
      }
      else if (dp->dnatype == "int") {
        bprop->defaultvalue = *(const int *)dp->dnadefaultdata & booleanbit;
      }
      else {
        has_default = false;
        if (debugSRNA_defaults) {
          fprintf(stderr,
                  "%s default: unsupported boolean type (%s)\n",
                  __func__,
                  dp->dnatype.c_str());
        }
      }

      if (has_default) {
        if (dp->booleannegative) {
          bprop->defaultvalue = !bprop->defaultvalue;
        }

        if (debugSRNA_defaults) {
          fprintf(stderr, "value=%d, ", bprop->defaultvalue);
          print_default_info(dp);
        }
      }
    }
  }
}

rna::BoolPropertyBuilder &rna::BoolPropertyBuilder::sdna(const char *member,
                                                         const int64_t booleanbit)
{
  return sdna_struct(nullptr, member, booleanbit);
}

rna::BoolPropertyBuilder &rna::BoolPropertyBuilder::sdna_struct(const char *structname,
                                                                const char *member,
                                                                const int64_t booleanbit)
{
  rna_def_property_boolean_sdna(prop_, structname, member, booleanbit, false, 1);
  return *this;
}

rna::BoolPropertyBuilder &rna::BoolPropertyBuilder::sdna_negative(const char *member,
                                                                  const int64_t booleanbit)
{
  return sdna_negative_struct(nullptr, member, booleanbit);
}

rna::BoolPropertyBuilder &rna::BoolPropertyBuilder::sdna_negative_struct(const char *structname,
                                                                         const char *member,
                                                                         const int64_t booleanbit)
{
  rna_def_property_boolean_sdna(prop_, structname, member, booleanbit, true, 1);
  return *this;
}

static void rna_def_property_int_sdna(PropertyRNA *prop,
                                      const char *structname,
                                      const char *member)
{
  PropertyDefRNA *dp;
  IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop);
  StructRNA *srna = DefRNA.laststruct;

  if ((dp = rna_def_property_sdna(prop, structname, member))) {

    /* Error check to ensure floats are not wrapped as integers/booleans. */
    if (!DefRNA.silent) {
      if (!dp->dnatype.is_empty() && !is_dnatype_int_compat(dp->dnatype)) {
        CLOG_ERROR(&LOG,
                   "%s.%s is a '%s' but wrapped as type '%s'.",
                   srna->identifier.c_str(),
                   prop->identifier.c_str(),
                   dp->dnatype.c_str(),
                   RNA_property_typename(prop->type));
        DefRNA.error = true;
        return;
      }
    }

    /* SDNA doesn't pass us unsigned unfortunately. */
    if (dp->dnatype != nullptr && (dp->dnatype[0] != '\0')) {
      const RnaDnaTypeInfo type_info = rna_dnatype_primitive_info(dp->dnatype);
      if (type_info.is_integer) {
        iprop->hardmin = iprop->softmin = type_info.value_min;
        iprop->hardmax = iprop->softmax = type_info.value_max;
      }
      else {
        CLOG_ERROR(&LOG,
                   "\"%s.%s\", type \"%s\" range not known.",
                   srna->identifier.c_str(),
                   prop->identifier.c_str(),
                   dp->dnatype.c_str());
        DefRNA.error = true;
      }

      /* Rather arbitrary that this is only done for one type. */
      if (dp->dnatype == "int") {
        iprop->softmin = -10000;
        iprop->softmax = 10000;
      }
    }

    if (ELEM(prop->subtype, PROP_UNSIGNED, PROP_PERCENTAGE, PROP_FACTOR)) {
      iprop->hardmin = iprop->softmin = 0;
    }

    /* Set the default if possible. */
    if (dp->dnadefaultdata) {
      /* NOTE: Currently doesn't store sign, assume chars are unsigned because
       * we build with this enabled, otherwise check 'PROP_UNSIGNED'. */
      bool has_default = true;
      if (prop->totarraylength > 0) {
        const int dna_size = rna_dnatype_primitive_info(dp->dnatype).size *
                             std::max(dp->dnaarraylength, 1);
        const void *default_data = dp->dnadefaultdata;
        const void *default_data_end = POINTER_OFFSET(default_data, dna_size);
        const int size_final = sizeof(int) * prop->totarraylength;
        if (dp->dnatype == "char") {
          int *defaultarray = static_cast<int *>(rna_calloc(size_final));
          for (int i = 0; i < prop->totarraylength && default_data < default_data_end; i++) {
            defaultarray[i] = *(const char *)default_data;
            default_data = POINTER_OFFSET(default_data, sizeof(char));
          }
          iprop->defaultarray = defaultarray;
        }
        else if (dp->dnatype == "short") {
          int *defaultarray = static_cast<int *>(rna_calloc(size_final));
          for (int i = 0; i < prop->totarraylength && default_data < default_data_end; i++) {
            defaultarray[i] = (prop->subtype != PROP_UNSIGNED) ? *(const short *)default_data :
                                                                 *(const ushort *)default_data;
            default_data = POINTER_OFFSET(default_data, sizeof(short));
          }
          iprop->defaultarray = defaultarray;
        }
        else if (dp->dnatype == "int") {
          int *defaultarray = static_cast<int *>(rna_calloc(size_final));
          memcpy(defaultarray, default_data, std::min(size_final, dna_size));
          iprop->defaultarray = defaultarray;
        }
        else {
          has_default = false;
          if (debugSRNA_defaults) {
            fprintf(stderr,
                    "%s default: unsupported int array type (%s)\n",
                    __func__,
                    dp->dnatype.c_str());
          }
        }

        if (has_default) {
          if (debugSRNA_defaults) {
            fprintf(stderr, "value=(");
            for (int i = 0; i < prop->totarraylength; i++) {
              fprintf(stderr, "%d, ", iprop->defaultarray[i]);
            }
            fprintf(stderr, "), ");
            print_default_info(dp);
          }
        }
      }
      else {
        if (dp->dnatype == "char") {
          iprop->defaultvalue = *(const char *)dp->dnadefaultdata;
        }
        else if (dp->dnatype == "short") {
          iprop->defaultvalue = (prop->subtype != PROP_UNSIGNED) ?
                                    *(const short *)dp->dnadefaultdata :
                                    *(const ushort *)dp->dnadefaultdata;
        }
        else if (dp->dnatype == "int") {
          iprop->defaultvalue = (prop->subtype != PROP_UNSIGNED) ?
                                    *(const int *)dp->dnadefaultdata :
                                    *(const uint *)dp->dnadefaultdata;
        }
        else {
          has_default = false;
          if (debugSRNA_defaults) {
            fprintf(
                stderr, "%s default: unsupported int type (%s)\n", __func__, dp->dnatype.c_str());
          }
        }

        if (has_default) {
          if (debugSRNA_defaults) {
            fprintf(stderr, "value=%d, ", iprop->defaultvalue);
            print_default_info(dp);
          }
        }
      }
    }
  }
  return;
}

rna::IntPropertyBuilder &rna::IntPropertyBuilder::sdna_struct(const char *structname,
                                                              const char *member)
{
  rna_def_property_int_sdna(prop_, structname, member);
  return *this;
}

rna::IntPropertyBuilder &rna::IntPropertyBuilder::sdna(const char *member)
{
  return sdna_struct(nullptr, member);
}

static void rna_def_property_float_sdna(PropertyRNA *prop,
                                        const char *structname,
                                        const char *member)
{
  PropertyDefRNA *dp;
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop);
  StructRNA *srna = DefRNA.laststruct;

  if ((dp = rna_def_property_sdna(prop, structname, member))) {
    /* silent is for internal use */
    if (!DefRNA.silent) {
      if (!dp->dnatype.is_empty() && !is_dnatype_float_compat(dp->dnatype)) {
        /* Colors are an exception. these get translated. */
        if (prop->subtype != PROP_COLOR_GAMMA) {
          CLOG_ERROR(&LOG,
                     "%s.%s is a '%s' but wrapped as type '%s'.",
                     srna->identifier.c_str(),
                     prop->identifier.c_str(),
                     dp->dnatype.c_str(),
                     RNA_property_typename(prop->type));
          DefRNA.error = true;
          return;
        }
      }
    }

    if (dp->dnatype == "char") {
      fprop->hardmin = fprop->softmin = 0.0f;
      fprop->hardmax = fprop->softmax = 1.0f;
    }

    /* Set the default if possible. */
    if (dp->dnadefaultdata) {
      bool has_default = true;
      if (prop->totarraylength > 0) {
        if (dp->dnatype == "float") {
          const int dna_size = rna_dnatype_primitive_info(dp->dnatype).size *
                               std::max(dp->dnaarraylength, 1);
          const int size_final = sizeof(float) * prop->totarraylength;
          float *defaultarray = static_cast<float *>(rna_calloc(size_final));
          memcpy(defaultarray, dp->dnadefaultdata, std::min(size_final, dna_size));
          fprop->defaultarray = defaultarray;
        }
        else {
          has_default = false;
          if (debugSRNA_defaults) {
            fprintf(stderr,
                    "%s default: unsupported float array type (%s)\n",
                    __func__,
                    dp->dnatype.c_str());
          }
        }

        if (has_default) {
          if (debugSRNA_defaults) {
            fprintf(stderr, "value=(");
            for (int i = 0; i < prop->totarraylength; i++) {
              fprintf(stderr, "%g, ", fprop->defaultarray[i]);
            }
            fprintf(stderr, "), ");
            print_default_info(dp);
          }
        }
      }
      else {
        if (dp->dnatype == "float") {
          fprop->defaultvalue = *(const float *)dp->dnadefaultdata;
        }
        else if (dp->dnatype == "char") {
          fprop->defaultvalue = float(*(const char *)dp->dnadefaultdata) * (1.0f / 255.0f);
        }
        else {
          has_default = false;
          if (debugSRNA_defaults) {
            fprintf(stderr,
                    "%s default: unsupported float type (%s)\n",
                    __func__,
                    dp->dnatype.c_str());
          }
        }

        if (has_default) {
          if (debugSRNA_defaults) {
            fprintf(stderr, "value=%g, ", fprop->defaultvalue);
            print_default_info(dp);
          }
        }
      }
    }
  }

  rna_def_property_sdna(prop, structname, member);
  return;
}

rna::FloatPropertyBuilder &rna::FloatPropertyBuilder::sdna_struct(const char *structname,
                                                                  const char *member)
{
  rna_def_property_float_sdna(prop_, structname, member);
  return *this;
}

rna::FloatPropertyBuilder &rna::FloatPropertyBuilder::sdna(const char *member)
{
  return sdna_struct(nullptr, member);
}

/**
 * Map an array property to DNA. DNA mapping sets the array length from the DNA member, so restore
 * the length the property was added with, and check that it fits.
 */
static void rna_def_array_property_sdna(PropertyRNA *prop, const FunctionRef<void()> sdna_fn)
{
  const int arraydimension = prop->arraydimension;
  const int totarraylength = prop->totarraylength;
  int arraylength[RNA_MAX_ARRAY_DIMENSION];
  std::copy_n(prop->arraylength, RNA_MAX_ARRAY_DIMENSION, arraylength);

  sdna_fn();

  prop->arraydimension = arraydimension;
  prop->totarraylength = totarraylength;
  std::copy_n(arraylength, RNA_MAX_ARRAY_DIMENSION, prop->arraylength);

#  ifndef RNA_RUNTIME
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
#  endif
}

rna::IntArrayPropertyBuilder &rna::IntArrayPropertyBuilder::sdna(const char *member)
{
  return sdna_struct(nullptr, member);
}

rna::IntArrayPropertyBuilder &rna::IntArrayPropertyBuilder::sdna_struct(const char *structname,
                                                                        const char *member)
{
  rna_def_array_property_sdna(prop_,
                              [&]() { rna_def_property_int_sdna(prop_, structname, member); });
  return *this;
}

rna::FloatArrayPropertyBuilder &rna::FloatArrayPropertyBuilder::sdna(const char *member)
{
  return sdna_struct(nullptr, member);
}

rna::FloatArrayPropertyBuilder &rna::FloatArrayPropertyBuilder::sdna_struct(const char *structname,
                                                                            const char *member)
{
  rna_def_array_property_sdna(prop_,
                              [&]() { rna_def_property_float_sdna(prop_, structname, member); });
  return *this;
}

rna::BoolArrayPropertyBuilder &rna::BoolArrayPropertyBuilder::sdna(const char *member,
                                                                   const int64_t booleanbit)
{
  return sdna_struct(nullptr, member, booleanbit);
}

rna::BoolArrayPropertyBuilder &rna::BoolArrayPropertyBuilder::sdna_struct(const char *structname,
                                                                          const char *member,
                                                                          const int64_t booleanbit)
{
  rna_def_array_property_sdna(prop_, [&]() {
    rna_def_property_boolean_sdna(prop_, structname, member, booleanbit, false, 1);
  });

#  ifndef RNA_RUNTIME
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
#  endif
  return *this;
}

rna::BoolArrayPropertyBuilder &rna::BoolArrayPropertyBuilder::sdna_bitset(const char *member,
                                                                          const int64_t booleanbit)
{
  const int length = prop_->totarraylength;
  rna_def_array_property_sdna(prop_, [&]() {
    rna_def_property_boolean_sdna(prop_, nullptr, member, booleanbit, false, length);
  });
  return *this;
}

rna::EnumPropertyBuilder &rna::EnumPropertyBuilder::sdna_struct(const char *structname,
                                                                const char *member)
{
  PropertyDefRNA *dp;
  EnumPropertyRNA *eprop = reinterpret_cast<EnumPropertyRNA *>(prop_);

  if ((dp = rna_def_property_sdna(prop_, structname, member))) {
    if (prop_->arraydimension) {
      prop_->arraydimension = 0;
      prop_->totarraylength = 0;

      if (!DefRNA.silent) {
        CLOG_ERROR(&LOG,
                   "\"%s.%s\", array not supported for enum type.",
                   dp->dnastructname.c_str(),
                   member);
        DefRNA.error = true;
      }
    }

    /* Set the default if possible. */
    if (dp->dnadefaultdata) {
      bool has_default = true;
      if (dp->dnatype == "char") {
        eprop->defaultvalue = *(const char *)dp->dnadefaultdata;
      }
      else if (dp->dnatype == "short") {
        eprop->defaultvalue = *(const short *)dp->dnadefaultdata;
      }
      else if (dp->dnatype == "uchar") {
        eprop->defaultvalue = *(const uchar *)dp->dnadefaultdata;
      }
      else if (dp->dnatype == "ushort") {
        eprop->defaultvalue = *(const ushort *)dp->dnadefaultdata;
      }
      else if (dp->dnatype == "int") {
        eprop->defaultvalue = *(const int *)dp->dnadefaultdata;
      }
      else {
        has_default = false;
        if (debugSRNA_defaults) {
          fprintf(
              stderr, "%s default: unsupported enum type (%s)\n", __func__, dp->dnatype.c_str());
        }
      }

      if (has_default) {
        if (debugSRNA_defaults) {
          fprintf(stderr, "value=%d, ", eprop->defaultvalue);
          print_default_info(dp);
        }
      }
    }
  }
  return *this;
}

rna::EnumPropertyBuilder &rna::EnumPropertyBuilder::sdna(const char *member)
{
  return sdna_struct(nullptr, member);
}

rna::EnumPropertyBuilder &rna::EnumPropertyBuilder::sdna_bitflag(const char *member)
{
  PropertyDefRNA *dp;

  sdna(member);

  dp = rna_find_struct_property_def(DefRNA.laststruct, prop_);

  if (dp) {
    dp->enumbitflags = 1;
  }
  return *this;
}

rna::StringPropertyBuilder &rna::StringPropertyBuilder::sdna_struct(const char *structname,
                                                                    const char *member)
{
  PropertyDefRNA *dp;
  StringPropertyRNA *sprop = reinterpret_cast<StringPropertyRNA *>(prop_);

  if ((dp = rna_def_property_sdna(prop_, structname, member))) {
    if (prop_->arraydimension) {
      sprop->maxlength = prop_->totarraylength;
      prop_->arraydimension = 0;
      prop_->totarraylength = 0;
    }

    /* Set the default if possible. */
    if (dp->dnadefaultdata) {
      sprop->defaultvalue = static_cast<const char *>(dp->dnadefaultdata);

      if (debugSRNA_defaults) {
        fprintf(stderr, "value=\"%s\", ", sprop->defaultvalue);
        print_default_info(dp);
      }
    }
  }
  return *this;
}

rna::StringPropertyBuilder &rna::StringPropertyBuilder::sdna(const char *member)
{
  return sdna_struct(nullptr, member);
}

rna::PointerPropertyBuilder &rna::PointerPropertyBuilder::sdna_struct(const char *structname,
                                                                      const char *member)
{
  if (const PropertyDefRNA *dp = rna_def_property_sdna(prop_, structname, member)) {
    if (prop_->arraydimension) {
      prop_->arraydimension = 0;
      prop_->totarraylength = 0;

      if (!DefRNA.silent) {
        CLOG_ERROR(&LOG,
                   "\"%s.%s\", array not supported for pointer type.",
                   dp->dnastructname.c_str(),
                   member);
        DefRNA.error = true;
      }
    }
  }
  return *this;
}

rna::PointerPropertyBuilder &rna::PointerPropertyBuilder::sdna(const char *member)
{
  return sdna_struct(nullptr, member);
}

rna::CollectionPropertyBuilder &rna::CollectionPropertyBuilder::sdna(const char *member,
                                                                     const char *length_member)
{
  const char *structname = nullptr;
  PropertyDefRNA *dp;
  CollectionPropertyRNA *cprop = reinterpret_cast<CollectionPropertyRNA *>(prop_);

  if ((dp = rna_def_property_sdna(prop_, structname, member))) {
    if (prop_->arraydimension && !length_member) {
      prop_->arraydimension = 0;
      prop_->totarraylength = 0;

      if (!DefRNA.silent) {
        CLOG_ERROR(&LOG,
                   "\"%s.%s\", array of collections not supported.",
                   dp->dnastructname.c_str(),
                   member);
        DefRNA.error = true;
      }
    }

    if (dp->dnatype == "ListBase") {
      cprop->next = (PropCollectionNextFunc)(void *)"rna_iterator_listbase_next";
      cprop->get = (PropCollectionGetFunc)(void *)"rna_iterator_listbase_get";
      cprop->end = (PropCollectionEndFunc)(void *)"rna_iterator_listbase_end";
    }
  }

  if (dp && length_member) {
    StructDefRNA *ds = rna_find_struct_def(reinterpret_cast<StructRNA *>(dp->cont));

    if (!structname) {
      structname = ds->dnaname.c_str();
    }

    if (length_member[0] == 0 || rna_find_sdna_member(structname, length_member)) {
      if (length_member[0] == 0) {
        dp->dnalengthfixed = prop_->totarraylength;
        prop_->arraydimension = 0;
        prop_->totarraylength = 0;
      }
      else {
        dp->dnalengthstructname = structname;
        dp->dnalengthname = length_member;
        prop_->totarraylength = 0;
      }

      cprop->next = (PropCollectionNextFunc)(void *)"rna_iterator_array_next";
      cprop->end = (PropCollectionEndFunc)(void *)"rna_iterator_array_end";

      if (dp->dnapointerlevel >= 2) {
        cprop->get = (PropCollectionGetFunc)(void *)"rna_iterator_array_dereference_get";
      }
      else {
        cprop->get = (PropCollectionGetFunc)(void *)"rna_iterator_array_get";
      }
    }
    else {
      if (!DefRNA.silent) {
        CLOG_ERROR(&LOG, "\"%s.%s\" not found.", dp->dnastructname.c_str(), length_member);
        DefRNA.error = true;
      }
    }
  }
  return *this;
}

/* Functions */

template<typename Self> Self &rna::StructPropertyMixin<Self>::editable_func(const char *editable)
{
  if (editable) {
    prop()->editable = reinterpret_cast<EditableFunc>(const_cast<char *>(editable));
  }
  return self();
}

static void rna_def_property_editable_item_func(PropertyRNA *prop, const char *editable)
{
  if (editable) {
    prop->itemeditable = reinterpret_cast<ItemEditableFunc>(const_cast<char *>(editable));
  }
}

rna::BoolArrayPropertyBuilder &rna::BoolArrayPropertyBuilder::editable_item_func(
    const char *editable)
{
  rna_def_property_editable_item_func(prop_, editable);
  return *this;
}

rna::IntArrayPropertyBuilder &rna::IntArrayPropertyBuilder::editable_item_func(
    const char *editable)
{
  rna_def_property_editable_item_func(prop_, editable);
  return *this;
}

rna::FloatArrayPropertyBuilder &rna::FloatArrayPropertyBuilder::editable_item_func(
    const char *editable)
{
  rna_def_property_editable_item_func(prop_, editable);
  return *this;
}

template<typename Self>
Self &rna::StructPropertyMixin<Self>::override_funcs(const char *diff,
                                                     const char *store,
                                                     const char *apply)
{
  if (diff) {
    prop()->override_diff = reinterpret_cast<RNAPropOverrideDiff>(const_cast<char *>(diff));
  }
  if (store) {
    prop()->override_store = reinterpret_cast<RNAPropOverrideStore>(const_cast<char *>(store));
  }
  if (apply) {
    prop()->override_apply = reinterpret_cast<RNAPropOverrideApply>(const_cast<char *>(apply));
  }
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::ui_name_func(const char *name_func)
{
  if (name_func) {
    prop()->ui_name_func = reinterpret_cast<PropUINameFunc>(const_cast<char *>(name_func));
  }
  return self();
}

template<typename Self>
Self &rna::StructPropertyMixin<Self>::ui_description_func(const char *description_func)
{
  if (description_func) {
    prop()->ui_description_func = reinterpret_cast<PropUINameFunc>(
        const_cast<char *>(description_func));
  }
  return self();
}

template<typename Self>
Self &rna::StructPropertyMixin<Self>::update(const int noteflag, const char *func)
{
  prop()->noteflag = noteflag;
  prop()->update = reinterpret_cast<UpdateFunc>(const_cast<char *>(func));
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::update(const char *func)
{
  return update(0, func);
}

template<typename Self>
Self &rna::BoolBaseStructMixin<Self>::funcs(const char *get, const char *set)
{
  BoolPropertyRNA *bprop = reinterpret_cast<BoolPropertyRNA *>(prop());

  if (prop()->arraydimension) {
    if (get) {
      bprop->getarray = reinterpret_cast<PropBooleanArrayGetFunc>(const_cast<char *>(get));
    }
    if (set) {
      bprop->setarray = reinterpret_cast<PropBooleanArraySetFunc>(const_cast<char *>(set));
    }
  }
  else {
    if (get) {
      bprop->get = reinterpret_cast<PropBooleanGetFunc>(const_cast<char *>(get));
    }
    if (set) {
      bprop->set = reinterpret_cast<PropBooleanSetFunc>(const_cast<char *>(set));
    }
  }
  return self();
}

#endif /* !RNA_RUNTIME */

template<typename Self, typename Owner>
Self &rna::PropertyMixin<Self, Owner>::translation_context(const char *context)
{
  prop()->translation_context = context ? context : BLT_I18NCONTEXT_DEFAULT_BPYRNA;
  return self();
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::update(const int noteflag)
{
  prop()->noteflag = noteflag;
#ifndef RNA_RUNTIME
  prop()->update = nullptr;
#endif
  return self();
}

template<typename Self>
Self &rna::StructPropertyMixin<Self>::update(const RNAPropertyUpdateFunc func)
{
  prop()->update = static_cast<UpdateFunc>(func);
  return self();
}

template<typename Self>
Self &rna::StructPropertyMixin<Self>::update(const int noteflag, const RNAPropertyUpdateFunc func)
{
  prop()->update = static_cast<UpdateFunc>(func);
  prop()->noteflag = noteflag;
  return self();
}

template<typename Self>
Self &rna::StructPropertyMixin<Self>::update(
    const RNAPropertyUpdateFuncWithContextAndProperty func)
{
  prop()->update_context_property = reinterpret_cast<ContextPropUpdateFunc>(func);
  property_flag(prop(), PROP_CONTEXT_PROPERTY_UPDATE);
  return self();
}

rna::PointerPropertyBuilder &rna::PointerPropertyBuilder::poll(const void *func)
{
  PointerPropertyRNA *pprop = reinterpret_cast<PointerPropertyRNA *>(prop_);
  pprop->poll = (PropPointerPollFunc)func;
  return *this;
}

rna::BoolPropertyBuilder &rna::BoolPropertyBuilder::funcs(
    const BooleanPropertyGetFunc get,
    const BooleanPropertySetFunc set,
    const BooleanPropertyGetTransformFunc get_transform,
    const BooleanPropertySetTransformFunc set_transform)
{
  BoolPropertyRNA *bprop = reinterpret_cast<BoolPropertyRNA *>(prop_);

  if (get) {
    bprop->get_ex = get;
  }
  if (set) {
    bprop->set_ex = set;
  }

  if (get || set) {
    /* don't save in id properties */
    property_clear_flag(prop_, PROP_IDPROPERTY);

    if (!set) {
      property_clear_flag(prop_, PROP_EDITABLE);
    }
  }

  if (get_transform) {
    bprop->get_transform = get_transform;
  }
  if (set_transform) {
    bprop->set_transform = set_transform;
  }
  return *this;
}

rna::BoolArrayPropertyBuilder &rna::BoolArrayPropertyBuilder::funcs(
    const BooleanArrayPropertyGetFunc get,
    const BooleanArrayPropertySetFunc set,
    const BooleanArrayPropertyGetTransformFunc get_transform,
    const BooleanArrayPropertySetTransformFunc set_transform)
{
  BoolPropertyRNA *bprop = reinterpret_cast<BoolPropertyRNA *>(prop_);

  if (get) {
    bprop->getarray_ex = get;
  }
  if (set) {
    bprop->setarray_ex = set;
  }

  if (get || set) {
    /* don't save in id properties */
    property_clear_flag(prop_, PROP_IDPROPERTY);

    if (!set) {
      property_clear_flag(prop_, PROP_EDITABLE);
    }
  }

  if (get_transform) {
    bprop->getarray_transform = get_transform;
  }
  if (set_transform) {
    bprop->setarray_transform = set_transform;
  }
  return *this;
}

#ifndef RNA_RUNTIME
template<typename Self>
Self &rna::IntBaseStructMixin<Self>::funcs(const char *get, const char *set, const char *range)
{
  IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop());

  if (prop()->arraydimension) {
    if (get) {
      iprop->getarray = reinterpret_cast<PropIntArrayGetFunc>(const_cast<char *>(get));
    }
    if (set) {
      iprop->setarray = reinterpret_cast<PropIntArraySetFunc>(const_cast<char *>(set));
    }
  }
  else {
    if (get) {
      iprop->get = reinterpret_cast<PropIntGetFunc>(const_cast<char *>(get));
    }
    if (set) {
      iprop->set = reinterpret_cast<PropIntSetFunc>(const_cast<char *>(set));
    }
  }
  if (range) {
    iprop->range = reinterpret_cast<PropIntRangeFunc>(const_cast<char *>(range));
  }
  return self();
}
#endif

rna::IntPropertyBuilder &rna::IntPropertyBuilder::funcs(
    const IntPropertyGetFunc get,
    const IntPropertySetFunc set,
    const IntPropertyRangeFunc range,
    const IntPropertyGetTransformFunc get_transform,
    const IntPropertySetTransformFunc set_transform)
{
  IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop_);

  if (get) {
    iprop->get_ex = get;
  }
  if (set) {
    iprop->set_ex = set;
  }
  if (range) {
    iprop->range_ex = range;
  }

  if (get || set) {
    /* don't save in id properties */
    property_clear_flag(prop_, PROP_IDPROPERTY);

    if (!set) {
      property_clear_flag(prop_, PROP_EDITABLE);
    }
  }

  if (get_transform) {
    iprop->get_transform = get_transform;
  }
  if (set_transform) {
    iprop->set_transform = set_transform;
  }
  return *this;
}

rna::IntArrayPropertyBuilder &rna::IntArrayPropertyBuilder::funcs(
    const IntArrayPropertyGetFunc get,
    const IntArrayPropertySetFunc set,
    const IntPropertyRangeFunc range,
    const IntArrayPropertyGetTransformFunc get_transform,
    const IntArrayPropertySetTransformFunc set_transform)
{
  IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop_);

  if (get) {
    iprop->getarray_ex = get;
  }
  if (set) {
    iprop->setarray_ex = set;
  }
  if (range) {
    iprop->range_ex = range;
  }

  if (get || set) {
    /* don't save in id properties */
    property_clear_flag(prop_, PROP_IDPROPERTY);

    if (!set) {
      property_clear_flag(prop_, PROP_EDITABLE);
    }
  }

  if (get_transform) {
    iprop->getarray_transform = get_transform;
  }
  if (set_transform) {
    iprop->setarray_transform = set_transform;
  }
  return *this;
}

#ifndef RNA_RUNTIME
template<typename Self>
Self &rna::FloatBaseStructMixin<Self>::funcs(const char *get,
                                             const char *set,
                                             const char *range,
                                             const char *precision)
{
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop());

  if (prop()->arraydimension) {
    if (get) {
      fprop->getarray = reinterpret_cast<PropFloatArrayGetFunc>(const_cast<char *>(get));
    }
    if (set) {
      fprop->setarray = reinterpret_cast<PropFloatArraySetFunc>(const_cast<char *>(set));
    }
  }
  else {
    if (get) {
      fprop->get = reinterpret_cast<PropFloatGetFunc>(const_cast<char *>(get));
    }
    if (set) {
      fprop->set = reinterpret_cast<PropFloatSetFunc>(const_cast<char *>(set));
    }
  }
  if (range) {
    fprop->range = reinterpret_cast<PropFloatRangeFunc>(const_cast<char *>(range));
  }
  if (precision) {
    fprop->precision_fn = reinterpret_cast<PropFloatPrecisionFunc>(const_cast<char *>(precision));
  }
  return self();
}
#endif

rna::FloatPropertyBuilder &rna::FloatPropertyBuilder::funcs(
    const FloatPropertyGetFunc get,
    const FloatPropertySetFunc set,
    const FloatPropertyRangeFunc range,
    const FloatPropertyGetTransformFunc get_transform,
    const FloatPropertySetTransformFunc set_transform)
{
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop_);

  if (get) {
    fprop->get_ex = get;
  }
  if (set) {
    fprop->set_ex = set;
  }
  if (range) {
    fprop->range_ex = range;
  }

  if (get || set) {
    /* don't save in id properties */
    property_clear_flag(prop_, PROP_IDPROPERTY);

    if (!set) {
      property_clear_flag(prop_, PROP_EDITABLE);
    }
  }

  if (get_transform) {
    fprop->get_transform = get_transform;
  }
  if (set_transform) {
    fprop->set_transform = set_transform;
  }
  return *this;
}

rna::FloatArrayPropertyBuilder &rna::FloatArrayPropertyBuilder::funcs(
    const FloatArrayPropertyGetFunc get,
    const FloatArrayPropertySetFunc set,
    const FloatPropertyRangeFunc range,
    const FloatArrayPropertyGetTransformFunc get_transform,
    const FloatArrayPropertySetTransformFunc set_transform)
{
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop_);

  if (get) {
    fprop->getarray_ex = get;
  }
  if (set) {
    fprop->setarray_ex = set;
  }
  if (range) {
    fprop->range_ex = range;
  }

  if (get || set) {
    /* don't save in id properties */
    property_clear_flag(prop_, PROP_IDPROPERTY);

    if (!set) {
      property_clear_flag(prop_, PROP_EDITABLE);
    }
  }

  if (get_transform) {
    fprop->getarray_transform = get_transform;
  }
  if (set_transform) {
    fprop->setarray_transform = set_transform;
  }
  return *this;
}

#ifndef RNA_RUNTIME
rna::EnumPropertyBuilder &rna::EnumPropertyBuilder::funcs(const char *get,
                                                          const char *set,
                                                          const char *item)
{
  EnumPropertyRNA *eprop = reinterpret_cast<EnumPropertyRNA *>(prop_);

  if (get) {
    eprop->get = reinterpret_cast<PropEnumGetFunc>(const_cast<char *>(get));
  }
  if (set) {
    eprop->set = reinterpret_cast<PropEnumSetFunc>(const_cast<char *>(set));
  }
  if (item) {
    eprop->item_fn = reinterpret_cast<PropEnumItemFunc>(const_cast<char *>(item));
  }
  return *this;
}
#endif

rna::EnumPropertyBuilder &rna::EnumPropertyBuilder::funcs(
    const EnumPropertyGetFunc get,
    const EnumPropertySetFunc set,
    const EnumPropertyItemFunc item,
    const EnumPropertyGetTransformFunc get_transform,
    const EnumPropertySetTransformFunc set_transform)
{
  EnumPropertyRNA *eprop = reinterpret_cast<EnumPropertyRNA *>(prop_);

  if (get) {
    eprop->get_ex = get;
  }
  if (set) {
    eprop->set_ex = set;
  }
  if (item) {
    eprop->item_fn = item;
  }

  if (get || set) {
    /* don't save in id properties */
    property_clear_flag(prop_, PROP_IDPROPERTY);

    if (!set) {
      property_clear_flag(prop_, PROP_EDITABLE);
    }
  }

  if (get_transform) {
    eprop->get_transform = get_transform;
  }
  if (set_transform) {
    eprop->set_transform = set_transform;
  }
  return *this;
}

#ifndef RNA_RUNTIME
template<typename Self> Self &rna::EnumMixin<Self>::items_func(const char *item)
{
  EnumPropertyRNA *eprop = reinterpret_cast<EnumPropertyRNA *>(prop());
  eprop->item_fn = reinterpret_cast<PropEnumItemFunc>(const_cast<char *>(item));
  return self();
}
#endif

template<typename Self> Self &rna::EnumMixin<Self>::items_func(const EnumPropertyItemFunc item)
{
  EnumPropertyRNA *eprop = reinterpret_cast<EnumPropertyRNA *>(prop());
  eprop->item_fn = item;
  return self();
}

#ifndef RNA_RUNTIME
rna::StringPropertyBuilder &rna::StringPropertyBuilder::funcs(const char *get,
                                                              const char *length,
                                                              const char *set)
{
  StringPropertyRNA *sprop = reinterpret_cast<StringPropertyRNA *>(prop_);

  if (get) {
    sprop->get = reinterpret_cast<PropStringGetFunc>(const_cast<char *>(get));
  }
  if (length) {
    sprop->length = reinterpret_cast<PropStringLengthFunc>(const_cast<char *>(length));
  }
  if (set) {
    sprop->set = reinterpret_cast<PropStringSetFunc>(const_cast<char *>(set));
  }
  return *this;
}

rna::StringPropertyBuilder &rna::StringPropertyBuilder::search_func(
    const char *search, const eStringPropertySearchFlag search_flag)
{
  StringPropertyRNA *sprop = reinterpret_cast<StringPropertyRNA *>(prop_);
  sprop->search = reinterpret_cast<StringPropertySearchFunc>(const_cast<char *>(search));
  if (search != nullptr) {
    sprop->search_flag = search_flag | PROP_STRING_SEARCH_SUPPORTED;
  }
  return *this;
}

rna::StringPropertyBuilder &rna::StringPropertyBuilder::filepath_filter_func(const char *filter)
{
  StringPropertyRNA *sprop = reinterpret_cast<StringPropertyRNA *>(prop_);
  sprop->path_filter = reinterpret_cast<StringPropertyPathFilterFunc>(const_cast<char *>(filter));
  return *this;
}
#endif

rna::StringPropertyBuilder &rna::StringPropertyBuilder::funcs(
    const StringPropertyGetFunc get,
    const StringPropertyLengthFunc length,
    const StringPropertySetFunc set,
    const StringPropertyGetTransformFunc get_transform,
    const StringPropertySetTransformFunc set_transform)
{
  StringPropertyRNA *sprop = reinterpret_cast<StringPropertyRNA *>(prop_);

  if (get) {
    sprop->get_ex = get;
  }
  if (length) {
    sprop->length_ex = length;
  }
  if (set) {
    sprop->set_ex = set;
  }

  if (get || set) {
    /* don't save in id properties */
    property_clear_flag(prop_, PROP_IDPROPERTY);

    if (!set) {
      property_clear_flag(prop_, PROP_EDITABLE);
    }
  }

  if (get_transform) {
    sprop->get_transform = get_transform;
  }
  if (set_transform) {
    sprop->set_transform = set_transform;
  }
  return *this;
}

rna::StringPropertyBuilder &rna::StringPropertyBuilder::search_func(
    const StringPropertySearchFunc search, const eStringPropertySearchFlag search_flag)
{
  StringPropertyRNA *sprop = reinterpret_cast<StringPropertyRNA *>(prop_);

  sprop->search = search;
  if (search != nullptr) {
    sprop->search_flag = search_flag | PROP_STRING_SEARCH_SUPPORTED;
  }
  return *this;
}

rna::PointerPropertyBuilder &rna::PointerPropertyBuilder::funcs(
    const PointerPropertyGetFunc get,
    const PointerPropertySetFunc set,
    const PointerPropertyTypeFunc type_fn)
{
  PointerPropertyRNA *pprop = reinterpret_cast<PointerPropertyRNA *>(prop_);
  if (get) {
    pprop->get = get;
  }
  if (set) {
    pprop->set = set;
  }
  if (type_fn) {
    pprop->type_fn = type_fn;
  }
  return *this;
}

rna::PointerPropertyBuilder &rna::PointerPropertyBuilder::default_session_uid(
    const uint32_t id_session_uid)
{
  PointerPropertyRNA *pprop = reinterpret_cast<PointerPropertyRNA *>(prop_);
  pprop->id_default_session_uid = id_session_uid;
  return *this;
}

rna::PointerPropertyBuilder &rna::PointerPropertyBuilder::default_struct_func(
    std::function<void *()> create_default_fn)
{
  PointerPropertyRNA *pprop = reinterpret_cast<PointerPropertyRNA *>(prop_);
  pprop->struct_default_fn = std::make_unique<std::function<void *()>>(
      std::move(create_default_fn));
  return *this;
}

#ifndef RNA_RUNTIME
rna::PointerPropertyBuilder &rna::PointerPropertyBuilder::funcs(const char *get,
                                                                const char *set,
                                                                const char *type_fn,
                                                                const char *poll)
{
  PointerPropertyRNA *pprop = reinterpret_cast<PointerPropertyRNA *>(prop_);

  if (get) {
    pprop->get = reinterpret_cast<PropPointerGetFunc>(const_cast<char *>(get));
  }
  if (set) {
    pprop->set = reinterpret_cast<PropPointerSetFunc>(const_cast<char *>(set));
  }
  if (type_fn) {
    pprop->type_fn = reinterpret_cast<PropPointerTypeFunc>(const_cast<char *>(type_fn));
  }
  if (poll) {
    pprop->poll = reinterpret_cast<PropPointerPollFunc>(const_cast<char *>(poll));
  }
  return *this;
}

rna::CollectionPropertyBuilder &rna::CollectionPropertyBuilder::funcs(const char *begin,
                                                                      const char *next,
                                                                      const char *end,
                                                                      const char *get,
                                                                      const char *length,
                                                                      const char *lookupint,
                                                                      const char *lookupstring,
                                                                      const char *assignint)
{
  CollectionPropertyRNA *cprop = reinterpret_cast<CollectionPropertyRNA *>(prop_);

  if (begin) {
    cprop->begin = reinterpret_cast<PropCollectionBeginFunc>(const_cast<char *>(begin));
  }
  if (next) {
    cprop->next = reinterpret_cast<PropCollectionNextFunc>(const_cast<char *>(next));
  }
  if (end) {
    cprop->end = reinterpret_cast<PropCollectionEndFunc>(const_cast<char *>(end));
  }
  if (get) {
    cprop->get = reinterpret_cast<PropCollectionGetFunc>(const_cast<char *>(get));
  }
  if (length) {
    cprop->length = reinterpret_cast<PropCollectionLengthFunc>(const_cast<char *>(length));
  }
  if (lookupint) {
    cprop->lookupint = reinterpret_cast<PropCollectionLookupIntFunc>(
        const_cast<char *>(lookupint));
  }
  if (lookupstring) {
    cprop->lookupstring = reinterpret_cast<PropCollectionLookupStringFunc>(
        const_cast<char *>(lookupstring));
  }
  if (assignint) {
    cprop->assignint = reinterpret_cast<PropCollectionAssignIntFunc>(
        const_cast<char *>(assignint));
  }
  return *this;
}

template<typename Self>
Self &rna::FloatBaseStructMixin<Self>::default_func(const char *get_default)
{
  FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop());
  if (prop()->arraydimension) {
    if (get_default) {
      fprop->get_default_array = reinterpret_cast<PropFloatArrayGetFuncEx>(
          const_cast<char *>(get_default));
    }
  }
  else {
    if (get_default) {
      fprop->get_default = reinterpret_cast<PropFloatGetFuncEx>(const_cast<char *>(get_default));
    }
  }
  return self();
}

template<typename Self> Self &rna::IntBaseStructMixin<Self>::default_func(const char *get_default)
{
  IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop());
  if (prop()->arraydimension) {
    if (get_default) {
      iprop->get_default_array = reinterpret_cast<PropIntArrayGetFuncEx>(
          const_cast<char *>(get_default));
    }
  }
  else {
    if (get_default) {
      iprop->get_default = reinterpret_cast<PropIntGetFuncEx>(const_cast<char *>(get_default));
    }
  }
  return self();
}

template<typename Self> Self &rna::BoolBaseStructMixin<Self>::default_func(const char *get_default)
{
  BoolPropertyRNA *bprop = reinterpret_cast<BoolPropertyRNA *>(prop());
  if (prop()->arraydimension) {
    if (get_default) {
      bprop->get_default_array = reinterpret_cast<PropBooleanArrayGetFuncEx>(
          const_cast<char *>(get_default));
    }
  }
  else {
    if (get_default) {
      bprop->get_default = reinterpret_cast<PropBooleanGetFuncEx>(const_cast<char *>(get_default));
    }
  }
  return self();
}

rna::EnumPropertyBuilder &rna::EnumPropertyBuilder::default_func(const char *get_default)
{
  EnumPropertyRNA *eprop = reinterpret_cast<EnumPropertyRNA *>(prop_);
  if (prop_->arraydimension) {
    /* Not supported yet. */
    BLI_assert_unreachable();
    CLOG_ERROR(&LOG, "enums don't support arrays");
    return *this;
  }
  eprop->get_default = reinterpret_cast<PropEnumGetFuncEx>(const_cast<char *>(get_default));
  return *this;
}

rna::StringPropertyBuilder &rna::StringPropertyBuilder::default_func(const char *get_default)
{
  StringPropertyRNA *sprop = reinterpret_cast<StringPropertyRNA *>(prop_);
  sprop->get_default = reinterpret_cast<PropStringGetFuncEx>(const_cast<char *>(get_default));
  return *this;
}
#endif

static void rna_def_property_srna(PropertyRNA *prop, const char *type)
{
  const char *error = nullptr;
  if (!RNA_validate_identifier(type, false, &error)) {
    CLOG_ERROR(&LOG, "struct identifier \"%s\" error - %s", type, error);
    DefRNA.error = true;
    return;
  }

  prop->srna = reinterpret_cast<StructRNA *>(const_cast<char *>(type));
}

rna::PointerPropertyBuilder &rna::PointerPropertyBuilder::srna(const char *type)
{
  rna_def_property_srna(prop_, type);
  return *this;
}

rna::CollectionPropertyBuilder &rna::CollectionPropertyBuilder::srna(const char *type)
{
  rna_def_property_srna(prop_, type);
  return *this;
}

template<typename Self> Self &rna::StructPropertyMixin<Self>::py_data(void *py_data)
{
  prop()->py_data = py_data;
  return self();
}

/* Function */

static FunctionRNA *rna_def_function(StructRNA *srna, const UString identifier)
{
#ifndef RNA_RUNTIME
  const char *error = nullptr;
  if (!RNA_validate_identifier(identifier.c_str(), false, &error)) {
    CLOG_ERROR(&LOG, "function identifier \"%s\" - %s", identifier.c_str(), error);
    DefRNA.error = true;
  }
#endif

  if (!srna->functions_storage) {
    srna->functions_storage = MEM_new<StructFunctionsRNA>(__func__);
    srna->functions_storage->functions.extend(srna->functions);
  }
  StructFunctionsRNA &storage = *srna->functions_storage;
  storage.owned.append(std::make_unique<FunctionRNA>());
  FunctionRNA *func = storage.owned.last().get();
  func->identifier = identifier;
  func->description = identifier.c_str();

  storage.functions.append(func);
  srna->functions = storage.functions;

#ifndef RNA_RUNTIME
  StructDefRNA *dsrna = rna_find_struct_def(srna);
  FunctionDefRNA *dfunc = MEM_new_zeroed<FunctionDefRNA>("FunctionDefRNA");
  rna_addtail(&dsrna->functions, dfunc);
  dfunc->func = func;
#else
  func->flag |= FUNC_RUNTIME;
#endif

  return func;
}

rna::FunctionBuilder rna::StructBuilder::add_function(const UString identifier, const char *call)
{
  FunctionRNA *func;

  if (std::find_if(srna_->functions.begin(),
                   srna_->functions.end(),
                   [&](const auto &func) { return func->identifier == identifier; }) !=
      srna_->functions.end())
  {
    CLOG_ERROR(&LOG, "%s.%s already defined.", srna_->identifier.c_str(), identifier.c_str());
    return nullptr;
  }

  func = rna_def_function(srna_, identifier);

#ifndef RNA_RUNTIME
  FunctionDefRNA *dfunc = rna_find_function_def(func);
  dfunc->call = call;
#else
  UNUSED_VARS(call);
#endif

  return func;
}

rna::FunctionBuilder rna::StructBuilder::add_function(const char *identifier, const char *call)
{
  return add_function(UString(identifier), call);
}

#ifdef RNA_RUNTIME
rna::FunctionBuilder rna::StructBuilder::add_function(const UString identifier,
                                                      const CallFunc call)
{
  FunctionRNA *func;

  func = rna_def_function(srna_, identifier);

  func->call = call;

  return func;
}

rna::FunctionBuilder rna::StructBuilder::add_function(const char *identifier, const CallFunc call)
{
  return add_function(UString(identifier), call);
}
#endif

template<typename Self> Self &rna::ParameterMixin<Self>::function_return()
{
  FunctionRNA *func = this->owner_;
  BLI_assert(func);
  if (prop()->flag & PROP_DYNAMIC) {
    CLOG_ERROR(&LOG,
               "\"%s.%s\", dynamic values are not allowed as strict returns, "
               "use function_output instead.",
               func->identifier.c_str(),
               prop()->identifier.c_str());
    return self();
  }
  if (prop()->arraydimension) {
    CLOG_ERROR(&LOG,
               "\"%s.%s\", arrays are not allowed as strict returns, "
               "use function_output instead.",
               func->identifier.c_str(),
               prop()->identifier.c_str());
    return self();
  }

  BLI_assert(func->c_ret == nullptr);
  func->c_ret = prop();

  return function_output();
}

template<typename Self> Self &rna::ParameterMixin<Self>::function_output()
{
  BLI_assert(this->owner_);
  prop()->flag_parameter |= PARM_OUTPUT;
  return self();
}

rna::FunctionBuilder &rna::FunctionBuilder::flag(const FunctionFlag flag)
{
  func_->flag |= flag;

  if (func_->flag & FUNC_USE_SELF_TYPE) {
    BLI_assert_msg((func_->flag & FUNC_NO_SELF) != 0, "FUNC_USE_SELF_TYPE requires FUNC_NO_SELF");
  }
  if (func_->flag & FUNC_SELF_AS_RNA) {
    BLI_assert_msg((func_->flag & FUNC_NO_SELF) == 0,
                   "FUNC_SELF_AS_RNA and FUNC_NO_SELF are mutually exclusive");
  }
  return *this;
}

rna::FunctionBuilder &rna::FunctionBuilder::use_reports()
{
  return flag(FUNC_USE_REPORTS);
}

rna::FunctionBuilder &rna::FunctionBuilder::use_self_id()
{
  return flag(FUNC_USE_SELF_ID);
}

rna::FunctionBuilder &rna::FunctionBuilder::use_context()
{
  return flag(FUNC_USE_CONTEXT);
}

rna::FunctionBuilder &rna::FunctionBuilder::use_main()
{
  return flag(FUNC_USE_MAIN);
}

rna::FunctionBuilder &rna::FunctionBuilder::no_self()
{
  return flag(FUNC_NO_SELF);
}

rna::FunctionBuilder &rna::FunctionBuilder::use_self_type()
{
  return flag(FUNC_NO_SELF | FUNC_USE_SELF_TYPE);
}

rna::FunctionBuilder &rna::FunctionBuilder::self_as_rna()
{
  return flag(FUNC_SELF_AS_RNA);
}

rna::FunctionBuilder &rna::FunctionBuilder::registerable()
{
  return flag(FUNC_REGISTER);
}

rna::FunctionBuilder &rna::FunctionBuilder::registerable_optional()
{
  return flag(FUNC_REGISTER_OPTIONAL);
}

rna::FunctionBuilder &rna::FunctionBuilder::allow_write()
{
  return flag(FUNC_ALLOW_WRITE);
}

rna::FunctionBuilder &rna::FunctionBuilder::description(const char *description)
{
  func_->description = description;
  return *this;
}

int rna_parameter_size(PropertyRNA *parm)
{
  PropertyType ptype = parm->type;
  int len = parm->totarraylength;

  /* XXX in other parts is mentioned that strings can be dynamic as well */
  if (parm->flag & PROP_DYNAMIC) {
    return sizeof(ParameterDynAlloc);
  }

  if (len > 0) {
    switch (ptype) {
      case PROP_BOOLEAN:
        return sizeof(bool) * len;
      case PROP_INT:
        return sizeof(int) * len;
      case PROP_FLOAT:
        return sizeof(float) * len;
      default:
        break;
    }
  }
  else {
    switch (ptype) {
      case PROP_BOOLEAN:
        return sizeof(bool);
      case PROP_INT:
      case PROP_ENUM:
        return sizeof(int);
      case PROP_FLOAT:
        return sizeof(float);
      case PROP_STRING:
        /* return values don't store a pointer to the original */
        if (parm->flag & PROP_THICK_WRAP) {
          StringPropertyRNA *sparm = reinterpret_cast<StringPropertyRNA *>(parm);
          return sizeof(char) * sparm->maxlength;
        }
        else {
          return sizeof(char *);
        }
      case PROP_POINTER: {
#ifdef RNA_RUNTIME
        if (parm->flag_parameter & PARM_RNAPTR) {
          if (parm->flag & PROP_THICK_WRAP) {
            return sizeof(PointerRNA);
          }
          return sizeof(PointerRNA *);
        }
        return sizeof(void *);

#else
        if (parm->flag_parameter & PARM_RNAPTR) {
          if (parm->flag & PROP_THICK_WRAP) {
            return sizeof(PointerRNA);
          }
          return sizeof(PointerRNA *);
        }
        return sizeof(void *);

#endif
      }
      case PROP_COLLECTION:
        return sizeof(CollectionVector);
    }
  }

  return sizeof(void *);
}

int rna_parameter_size_pad(const int size)
{
  /* Pad parameters in memory so the next parameter is properly aligned.
   * This silences warnings in UBSAN. More complicated logic to pack parameters
   * more tightly in memory is unlikely to improve performance, and aligning
   * to the requirements for pointers is enough for all data types we use. */
  const int alignment = sizeof(void *);
  return (size + alignment - 1) & ~(alignment - 1);
}

/* Dynamic Enums */

void RNA_enum_item_add_separator(Vector<EnumPropertyItem> &items)
{
  items.append(RNA_ENUM_ITEM_SEPR);
}

void RNA_enum_items_add_value(Vector<EnumPropertyItem> &items,
                              const Span<EnumPropertyItem> src_items,
                              const int value)
{
  for (const EnumPropertyItem &item : src_items) {
    if (item.value == value) {
      items.append(item);
      /* Break on first match - does this break anything?
       * (is quick hack to get `object->parent_type` working ok for armature/lattice). */
      break;
    }
  }
}

/* Memory management */

#ifdef RNA_RUNTIME
void RNA_def_struct_duplicate_pointers(BlenderRNA *brna, StructRNA *srna)
{
  if (!srna->identifier.is_empty()) {
    if (srna->flag & STRUCT_PUBLIC_NAMESPACE) {
      /* Replace the pointer to the identifier in the map. */
      brna->structs_map.remove(srna->identifier);
      brna->structs_map.add(srna->identifier, srna);
    }
  }
  if (srna->name) {
    srna->name = BLI_strdup(srna->name);
  }
  if (srna->description) {
    srna->description = BLI_strdup(srna->description);
  }

  srna->flag |= STRUCT_FREE_POINTERS;
}

void RNA_def_struct_free_pointers(BlenderRNA *brna, StructRNA *srna)
{
  if (srna->flag & STRUCT_FREE_POINTERS) {
    if (!srna->identifier.is_empty()) {
      if (srna->flag & STRUCT_PUBLIC_NAMESPACE) {
        if (brna != nullptr) {
          brna->structs_map.remove(srna->identifier);
        }
      }
    }
    if (srna->name) {
      MEM_delete(srna->name);
    }
    if (srna->description) {
      MEM_delete(srna->description);
    }
  }
}

void RNA_def_func_duplicate_pointers(FunctionRNA *func)
{
  if (func->description) {
    func->description = BLI_strdup(func->description);
  }

  func->flag |= FUNC_FREE_POINTERS;
}

void RNA_def_func_free_pointers(FunctionRNA *func)
{
  if (func->flag & FUNC_FREE_POINTERS) {
    if (func->description) {
      MEM_delete(func->description);
    }
  }
}

void RNA_def_property_duplicate_pointers(StructOrFunctionRNA * /*cont_*/, PropertyRNA *prop)
{
  int a;

  if (prop->name) {
    prop->name = BLI_strdup(prop->name);
  }
  if (prop->description) {
    prop->description = BLI_strdup(prop->description);
  }

  switch (prop->type) {
    case PROP_BOOLEAN: {
      BoolPropertyRNA *bprop = reinterpret_cast<BoolPropertyRNA *>(prop);

      if (bprop->defaultarray && !(prop->flag_internal & PROP_INTERN_FREE_DEFAULT_ARRAY)) {
        bool *array = MEM_new_array_uninitialized<bool>(size_t(prop->totarraylength),
                                                        "RNA_def_property_store");
        memcpy(array, bprop->defaultarray, sizeof(bool) * prop->totarraylength);
        bprop->defaultarray = array;
      }
      break;
    }
    case PROP_INT: {
      IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop);

      if (iprop->defaultarray && !(prop->flag_internal & PROP_INTERN_FREE_DEFAULT_ARRAY)) {
        int *array = MEM_new_array_uninitialized<int>(size_t(prop->totarraylength),
                                                      "RNA_def_property_store");
        memcpy(array, iprop->defaultarray, sizeof(int) * prop->totarraylength);
        iprop->defaultarray = array;
      }
      break;
    }
    case PROP_ENUM: {
      EnumPropertyRNA *eprop = reinterpret_cast<EnumPropertyRNA *>(prop);

      if (!eprop->items.is_empty()) {
        const int64_t items_num = eprop->items.size();
        EnumPropertyItem *array = MEM_new_array_uninitialized<EnumPropertyItem>(
            size_t(items_num), "RNA_def_property_store");
        memcpy(array, eprop->items.data(), sizeof(*array) * items_num);
        eprop->items = Span(array, items_num);

        for (a = 0; a < items_num; a++) {
          if (array[a].identifier) {
            array[a].identifier = BLI_strdup(array[a].identifier);
          }
          if (array[a].name) {
            array[a].name = BLI_strdup(array[a].name);
          }
          if (array[a].description) {
            array[a].description = BLI_strdup(array[a].description);
          }
        }
      }
      break;
    }
    case PROP_FLOAT: {
      FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop);

      if (fprop->defaultarray && !(prop->flag_internal & PROP_INTERN_FREE_DEFAULT_ARRAY)) {
        float *array = MEM_new_array_uninitialized<float>(size_t(prop->totarraylength),
                                                          "RNA_def_property_store");
        memcpy(array, fprop->defaultarray, sizeof(float) * prop->totarraylength);
        fprop->defaultarray = array;
      }
      break;
    }
    case PROP_STRING: {
      StringPropertyRNA *sprop = reinterpret_cast<StringPropertyRNA *>(prop);
      if (sprop->defaultvalue) {
        sprop->defaultvalue = BLI_strdup(sprop->defaultvalue);
      }
      break;
    }
    default:
      break;
  }

  prop->flag_internal |= PROP_INTERN_FREE_POINTERS;
}

static void (*g_py_data_clear_fn)(PropertyRNA *prop) = nullptr;

/**
 * Set the callback used to decrement the user count of a property.
 *
 * This function is called when freeing each dynamically defined property.
 */
void RNA_def_property_free_pointers_set_py_data_callback(
    void (*py_data_clear_fn)(PropertyRNA *prop))
{
  g_py_data_clear_fn = py_data_clear_fn;
}

void RNA_def_property_free_pointers(PropertyRNA *prop)
{
  if (prop->flag_internal & PROP_INTERN_RUNTIME) {
    /* Allocated by #PropertyMixin::deprecated at runtime, otherwise statically generated. */
    MEM_SAFE_DELETE(prop->deprecated);
  }

  if (prop->flag_internal & PROP_INTERN_FREE_POINTERS) {
    if (g_py_data_clear_fn) {
      g_py_data_clear_fn(prop);
    }

    if (prop->name) {
      MEM_delete(prop->name);
    }
    if (prop->description) {
      MEM_delete(prop->description);
    }
    if (prop->py_data) {
      MEM_delete_void(prop->py_data);
    }

    switch (prop->type) {
      case PROP_BOOLEAN: {
        BoolPropertyRNA *bprop = reinterpret_cast<BoolPropertyRNA *>(prop);
        if (bprop->defaultarray) {
          MEM_delete(bprop->defaultarray);
        }
        break;
      }
      case PROP_INT: {
        IntPropertyRNA *iprop = reinterpret_cast<IntPropertyRNA *>(prop);
        if (iprop->defaultarray) {
          MEM_delete(iprop->defaultarray);
        }
        break;
      }
      case PROP_FLOAT: {
        FloatPropertyRNA *fprop = reinterpret_cast<FloatPropertyRNA *>(prop);
        if (fprop->defaultarray) {
          MEM_delete(fprop->defaultarray);
        }
        break;
      }
      case PROP_ENUM: {
        EnumPropertyRNA *eprop = reinterpret_cast<EnumPropertyRNA *>(prop);

        for (const EnumPropertyItem &item : eprop->items) {
          if (item.identifier) {
            MEM_delete(item.identifier);
          }
          if (item.name) {
            MEM_delete(item.name);
          }
          if (item.description) {
            MEM_delete(item.description);
          }
        }

        if (!eprop->items.is_empty()) {
          MEM_delete(eprop->items.data());
        }
        break;
      }
      case PROP_STRING: {
        StringPropertyRNA *sprop = reinterpret_cast<StringPropertyRNA *>(prop);
        if (sprop->defaultvalue) {
          MEM_delete(sprop->defaultvalue);
        }
        break;
      }
      default:
        break;
    }
  }
  else if (prop->flag_internal & PROP_INTERN_FREE_DEFAULT_ARRAY) {
    switch (prop->type) {
      case PROP_BOOLEAN:
        MEM_delete(reinterpret_cast<BoolPropertyRNA *>(prop)->defaultarray);
        break;
      case PROP_INT:
        MEM_delete(reinterpret_cast<IntPropertyRNA *>(prop)->defaultarray);
        break;
      case PROP_FLOAT:
        MEM_delete(reinterpret_cast<FloatPropertyRNA *>(prop)->defaultarray);
        break;
      default:
        break;
    }
  }
}

static void rna_def_property_free(StructOrFunctionRNA *cont_, PropertyRNA *prop)
{
  ContainerRNA *cont = static_cast<ContainerRNA *>(cont_);

  if (prop->flag_internal & PROP_INTERN_RUNTIME) {
    if (cont->prop_lookup_set) {
      cont->prop_lookup_set->remove_as(prop->identifier);
    }

    RNA_def_property_free_pointers(prop);
    rna_remlink(&cont->properties, prop);
    rna_property_delete(prop);
  }
  else {
    RNA_def_property_free_pointers(prop);
  }
}

static PropertyRNA *rna_def_property_find_py_id(ContainerRNA *cont, const char *identifier_c_str)
{
  const StringRef identifier(identifier_c_str);
  for (PropertyRNA *prop = cont->properties.first(); prop; prop = prop->next) {
    if (prop->identifier == identifier) {
      return prop;
    }
  }
  return nullptr;
}

/* NOTE: only intended for removing dynamic props. */
int RNA_def_property_free_identifier(StructOrFunctionRNA *cont_, const char *identifier)
{
  ContainerRNA *cont = static_cast<ContainerRNA *>(cont_);
  PropertyRNA *prop = rna_def_property_find_py_id(cont, identifier);
  if (prop != nullptr) {
    if (prop->flag_internal & PROP_INTERN_RUNTIME) {
      rna_def_property_free(cont, prop);
      return 1;
    }
    return -1;
  }
  return 0;
}

int RNA_def_property_free_identifier_deferred_prepare(StructOrFunctionRNA *cont_,
                                                      const char *identifier,
                                                      void **r_handle)
{
  ContainerRNA *cont = static_cast<ContainerRNA *>(cont_);
  PropertyRNA *prop = rna_def_property_find_py_id(cont, identifier);
  if (prop != nullptr) {
    if (prop->flag_internal & PROP_INTERN_RUNTIME) {
      *r_handle = prop;
      return 1;
    }
    return -1;
  }
  return 0;
}

void RNA_def_property_free_identifier_deferred_finish(StructOrFunctionRNA *cont_, void *handle)
{
  ContainerRNA *cont = static_cast<ContainerRNA *>(cont_);
  PropertyRNA *prop = static_cast<PropertyRNA *>(handle);
  BLI_assert(BLI_findindex(&cont->properties, prop) != -1);
  BLI_assert(prop->flag_internal & PROP_INTERN_RUNTIME);
  rna_def_property_free(cont, prop);
}

#endif /* RNA_RUNTIME */

const char *RNA_property_typename(PropertyType type)
{
  switch (type) {
    case PROP_BOOLEAN:
      return "PROP_BOOLEAN";
    case PROP_INT:
      return "PROP_INT";
    case PROP_FLOAT:
      return "PROP_FLOAT";
    case PROP_STRING:
      return "PROP_STRING";
    case PROP_ENUM:
      return "PROP_ENUM";
    case PROP_POINTER:
      return "PROP_POINTER";
    case PROP_COLLECTION:
      return "PROP_COLLECTION";
  }

  return "PROP_UNKNOWN";
}

template class rna::PropertyMixin<rna::PropertyBuilder, StructRNA>;
template class rna::StructPropertyMixin<rna::PropertyBuilder>;
template class rna::PropertyMixin<rna::ParameterBuilder, FunctionRNA>;
template class rna::ParameterMixin<rna::ParameterBuilder>;
template class rna::PropertyMixin<rna::BoolPropertyBuilder, StructRNA>;
template class rna::StructPropertyMixin<rna::BoolPropertyBuilder>;
template class rna::BoolBaseStructMixin<rna::BoolPropertyBuilder>;
template class rna::BoolMixin<rna::BoolPropertyBuilder>;
template class rna::PropertyMixin<rna::BoolParameterBuilder, FunctionRNA>;
template class rna::ParameterMixin<rna::BoolParameterBuilder>;
template class rna::BoolMixin<rna::BoolParameterBuilder>;
template class rna::PropertyMixin<rna::BoolArrayPropertyBuilder, StructRNA>;
template class rna::StructPropertyMixin<rna::BoolArrayPropertyBuilder>;
template class rna::BoolBaseStructMixin<rna::BoolArrayPropertyBuilder>;
template class rna::BoolArrayMixin<rna::BoolArrayPropertyBuilder>;
template class rna::PropertyMixin<rna::BoolArrayParameterBuilder, FunctionRNA>;
template class rna::ParameterMixin<rna::BoolArrayParameterBuilder>;
template class rna::BoolArrayMixin<rna::BoolArrayParameterBuilder>;
template class rna::PropertyMixin<rna::IntPropertyBuilder, StructRNA>;
template class rna::StructPropertyMixin<rna::IntPropertyBuilder>;
template class rna::IntBaseMixin<rna::IntPropertyBuilder>;
template class rna::IntBaseStructMixin<rna::IntPropertyBuilder>;
template class rna::IntMixin<rna::IntPropertyBuilder>;
template class rna::PropertyMixin<rna::IntParameterBuilder, FunctionRNA>;
template class rna::ParameterMixin<rna::IntParameterBuilder>;
template class rna::IntBaseMixin<rna::IntParameterBuilder>;
template class rna::IntMixin<rna::IntParameterBuilder>;
template class rna::PropertyMixin<rna::IntArrayPropertyBuilder, StructRNA>;
template class rna::StructPropertyMixin<rna::IntArrayPropertyBuilder>;
template class rna::IntBaseMixin<rna::IntArrayPropertyBuilder>;
template class rna::IntBaseStructMixin<rna::IntArrayPropertyBuilder>;
template class rna::IntArrayMixin<rna::IntArrayPropertyBuilder>;
template class rna::PropertyMixin<rna::IntArrayParameterBuilder, FunctionRNA>;
template class rna::ParameterMixin<rna::IntArrayParameterBuilder>;
template class rna::IntBaseMixin<rna::IntArrayParameterBuilder>;
template class rna::IntArrayMixin<rna::IntArrayParameterBuilder>;
template class rna::PropertyMixin<rna::FloatPropertyBuilder, StructRNA>;
template class rna::StructPropertyMixin<rna::FloatPropertyBuilder>;
template class rna::FloatBaseMixin<rna::FloatPropertyBuilder>;
template class rna::FloatBaseStructMixin<rna::FloatPropertyBuilder>;
template class rna::FloatMixin<rna::FloatPropertyBuilder>;
template class rna::PropertyMixin<rna::FloatParameterBuilder, FunctionRNA>;
template class rna::ParameterMixin<rna::FloatParameterBuilder>;
template class rna::FloatBaseMixin<rna::FloatParameterBuilder>;
template class rna::FloatMixin<rna::FloatParameterBuilder>;
template class rna::PropertyMixin<rna::FloatArrayPropertyBuilder, StructRNA>;
template class rna::StructPropertyMixin<rna::FloatArrayPropertyBuilder>;
template class rna::FloatBaseMixin<rna::FloatArrayPropertyBuilder>;
template class rna::FloatBaseStructMixin<rna::FloatArrayPropertyBuilder>;
template class rna::FloatArrayMixin<rna::FloatArrayPropertyBuilder>;
template class rna::PropertyMixin<rna::FloatArrayParameterBuilder, FunctionRNA>;
template class rna::ParameterMixin<rna::FloatArrayParameterBuilder>;
template class rna::FloatBaseMixin<rna::FloatArrayParameterBuilder>;
template class rna::FloatArrayMixin<rna::FloatArrayParameterBuilder>;
template class rna::PropertyMixin<rna::StringPropertyBuilder, StructRNA>;
template class rna::StructPropertyMixin<rna::StringPropertyBuilder>;
template class rna::StringMixin<rna::StringPropertyBuilder>;
template class rna::PropertyMixin<rna::StringParameterBuilder, FunctionRNA>;
template class rna::ParameterMixin<rna::StringParameterBuilder>;
template class rna::StringMixin<rna::StringParameterBuilder>;
template class rna::PropertyMixin<rna::EnumPropertyBuilder, StructRNA>;
template class rna::StructPropertyMixin<rna::EnumPropertyBuilder>;
template class rna::EnumMixin<rna::EnumPropertyBuilder>;
template class rna::PropertyMixin<rna::EnumParameterBuilder, FunctionRNA>;
template class rna::ParameterMixin<rna::EnumParameterBuilder>;
template class rna::EnumMixin<rna::EnumParameterBuilder>;
template class rna::PropertyMixin<rna::PointerPropertyBuilder, StructRNA>;
template class rna::StructPropertyMixin<rna::PointerPropertyBuilder>;
template class rna::PointerMixin<rna::PointerPropertyBuilder>;
template class rna::PropertyMixin<rna::PointerParameterBuilder, FunctionRNA>;
template class rna::ParameterMixin<rna::PointerParameterBuilder>;
template class rna::PointerMixin<rna::PointerParameterBuilder>;
template class rna::PropertyMixin<rna::CollectionPropertyBuilder, StructRNA>;
template class rna::StructPropertyMixin<rna::CollectionPropertyBuilder>;
template class rna::CollectionMixin<rna::CollectionPropertyBuilder>;
template class rna::PropertyMixin<rna::CollectionParameterBuilder, FunctionRNA>;
template class rna::ParameterMixin<rna::CollectionParameterBuilder>;
template class rna::CollectionMixin<rna::CollectionParameterBuilder>;

}  // namespace blender
