/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>
#include <cstring>
#include <ctime>

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh" /* own include */

#ifdef RNA_RUNTIME

#  include "BKE_action.hh"
#  include "BKE_report.hh"

#  include "DNA_object_types.h"

#  include "WM_api.hh"

namespace blender {

static void rna_Action_flip_with_pose(bAction *act, ReportList *reports, Object *ob)
{
  if (ob->type != OB_ARMATURE) {
    BKE_report(reports, RPT_ERROR, "Only armature objects are supported");
    return;
  }
  BKE_action_flip_with_pose(act, {ob});

  /* Only for redraw. */
  WM_main_add_notifier(NC_ANIMATION | ND_KEYFRAME | NA_EDITED, nullptr);
}

}  // namespace blender

#else

namespace blender {

void RNA_api_action(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("flip_with_pose", "rna_Action_flip_with_pose");
  func.description("Flip the action around the X axis using a pose").use_reports();

  func.add_pointer("object")
      .struct_type("Object")
      .label("")
      .description("The reference armature object to use when flipping")
      .never_null()
      .required();
}

}  // namespace blender

#endif
