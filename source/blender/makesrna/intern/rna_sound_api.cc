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

#  include "DNA_sound_types.h"

#  include "BKE_library.hh"
#  include "BKE_main.hh"
#  include "BKE_report.hh"
#  include "BKE_sound.hh"

namespace blender {

static void rna_Sound_pack(bSound *sound, Main *bmain, ReportList *reports)
{
  BKE_sound_packfile_ensure(bmain, sound, reports);
}

static void rna_Sound_unpack(bSound *sound, Main *bmain, ReportList *reports, int method)
{
  if (!sound->packedfile) {
    BKE_report(reports, RPT_ERROR, "Sound not packed");
    return;
  }

  if (!ID_IS_EDITABLE(&sound->id)) {
    BKE_report(reports, RPT_ERROR, "Sound is not editable");
    return;
  }

  /* reports its own error on failure */
  BKE_packedfile_unpack_sound(bmain, reports, sound, ePF_FileStatus(method));
}

}  // namespace blender

#else

namespace blender {

void RNA_api_sound(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("pack", "rna_Sound_pack");
  func.description("Pack the sound into the current blend file").use_reports().use_main();

  func = srna.add_function("unpack", "rna_Sound_unpack");
  func.description("Unpack the sound to the samples filename").use_reports().use_main();
  func.add_enum("method")
      .label("method")
      .description("How to unpack")
      .items(rna_enum_unpack_method_items)
      .default_value(PF_USE_LOCAL);
}

}  // namespace blender

#endif
