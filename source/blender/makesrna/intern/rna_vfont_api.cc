/* SPDX-FileCopyrightText: 2015 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "BKE_packedFile.hh"

#include "rna_internal.hh"

#ifdef RNA_RUNTIME

namespace blender {

#  include "DNA_vfont_types.h"

#  include "BKE_lib_id.hh"
#  include "BKE_library.hh"
#  include "BKE_main.hh"
#  include "BKE_report.hh"
#  include "BKE_vfont.hh"

static void rna_VectorFont_pack(VFont *vfont, Main *bmain, ReportList *reports)
{
  BKE_vfont_packfile_ensure(bmain, vfont, reports);
}

static void rna_VectorFont_unpack(VFont *vfont, Main *bmain, ReportList *reports, int method)
{
  if (!vfont->packedfile) {
    BKE_report(reports, RPT_ERROR, "Font not packed");
    return;
  }

  if (!ID_IS_EDITABLE(&vfont->id)) {
    BKE_report(reports, RPT_ERROR, "Font is not editable");
    return;
  }

  /* reports its own error on failure */
  BKE_packedfile_unpack_vfont(bmain, reports, vfont, ePF_FileStatus(method));
}

}  // namespace blender

#else

namespace blender {

void RNA_api_vfont(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("pack", "rna_VectorFont_pack");
  func.description("Pack the font into the current blend file").use_main().use_reports();

  func = srna.add_function("unpack", "rna_VectorFont_unpack");
  func.description("Unpack the font to the samples filename").use_main().use_reports();
  func.add_enum("method")
      .label("method")
      .description("How to unpack")
      .items(rna_enum_unpack_method_items)
      .default_value(PF_USE_LOCAL);
}

}  // namespace blender

#endif
