/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "BKE_packedFile.hh"

#include "rna_internal.hh"

namespace blender {

static const EnumPropertyItem rna_enum_unpack_method_items_data[] = {
    {PF_REMOVE, "REMOVE", 0, "Remove Pack", ""},
    {PF_USE_LOCAL, "USE_LOCAL", 0, "Use Local File", ""},
    {PF_WRITE_LOCAL, "WRITE_LOCAL", 0, "Write Local File (overwrite existing)", ""},
    {PF_USE_ORIGINAL, "USE_ORIGINAL", 0, "Use Original File", ""},
    {PF_WRITE_ORIGINAL, "WRITE_ORIGINAL", 0, "Write Original File (overwrite existing)", ""},
};

const Span<EnumPropertyItem> rna_enum_unpack_method_items = rna_enum_unpack_method_items_data;

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "DNA_packedFile_types.h"

namespace blender {

static void rna_PackedImage_data_get(PointerRNA *ptr, char *value)
{
  PackedFile *pf = static_cast<PackedFile *>(ptr->data);
  memcpy(value, pf->data, size_t(pf->size));
  value[pf->size] = '\0';
}

static int rna_PackedImage_data_len(PointerRNA *ptr)
{
  PackedFile *pf = static_cast<PackedFile *>(ptr->data);
  return pf->size; /* No need to include trailing null char here! */
}

}  // namespace blender

#else

namespace blender {

void RNA_def_packedfile(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "PackedFile");
  srna.label("Packed File").description("External file packed into the .blend file");

  srna.add_int("size").editable(false).label("Size").description("Size of packed file in bytes");

  srna.add_string("data", PROP_BYTESTRING)
      .funcs("rna_PackedImage_data_get", "rna_PackedImage_data_len")
      .label("Data")
      .description("Raw data (bytes, exact content of the embedded file)")
      .editable(false);
}

}  // namespace blender

#endif
