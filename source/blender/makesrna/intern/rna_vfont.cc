/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh"

#include "WM_types.hh"

#ifdef RNA_RUNTIME

#  include "DNA_object_types.h"
#  include "DNA_vfont_types.h"

#  include "BKE_library.hh"
#  include "BKE_vfont.hh"

#  include "DEG_depsgraph.hh"

#  include "WM_api.hh"

namespace blender {

/* Matching function in rna_ID.cc */
static int rna_VectorFont_filepath_editable(const PointerRNA *ptr, const char ** /*r_info*/)
{
  VFont *vfont = id_cast<VFont *>(ptr->owner_id);
  if (BKE_vfont_is_builtin(vfont)) {
    return 0;
  }
  return PROP_EDITABLE;
}

static void rna_VectorFont_reload_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  VFont *vf = id_cast<VFont *>(ptr->owner_id);
  BKE_vfont_data_free(vf);

  /* update */
  WM_main_add_notifier(NC_GEOM | ND_DATA, nullptr);
  DEG_id_tag_update(&vf->id, ID_RECALC_TRANSFORM | ID_RECALC_GEOMETRY);
}

}  // namespace blender

#else

namespace blender {

void RNA_def_vfont(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "VectorFont", "ID");
  srna.label("Vector Font")
      .description("Vector font for Text objects")
      .sdna("VFont")
      .icon(ICON_FILE_FONT);

  srna.add_string("filepath", PROP_FILEPATH)
      .sdna("filepath")
      .path_supports_blend_relative()
      .editable_func("rna_VectorFont_filepath_editable")
      .label("File Path")
      .update(NC_GEOM | ND_DATA, "rna_VectorFont_reload_update");

  srna.add_pointer("packed_file").sdna("packedfile").label("Packed File");

  RNA_api_vfont(srna);
}

}  // namespace blender

#endif
