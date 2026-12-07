/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh" /* own include */

#ifdef RNA_RUNTIME

#  include "DNA_meta_types.h"

#  include "BKE_mball.hh"

#  include "DEG_depsgraph.hh"

namespace blender {

static void rna_Meta_transform(MetaBall *mb, const float mat[16])
{
  BKE_mball_transform(mb, reinterpret_cast<const float (*)[4]>(mat), true);

  DEG_id_tag_update(&mb->id, 0);
}

static void rna_Mball_update_gpu_tag(MetaBall *mb)
{
  DEG_id_tag_update(&mb->id, ID_RECALC_SHADING);
}

}  // namespace blender

#else

namespace blender {

void RNA_api_meta(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("transform", "rna_Meta_transform");
  func.description("Transform metaball elements by a matrix");
  func.add_float_array("matrix", {4, 4}, PROP_MATRIX)
      .label("")
      .description("Matrix")
      .soft_range(0.0f, 0.0f)
      .step(1)
      .required();

  srna.add_function("update_gpu_tag", "rna_Mball_update_gpu_tag");
}

}  // namespace blender

#endif
