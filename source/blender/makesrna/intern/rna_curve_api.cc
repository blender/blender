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
#  include "DNA_curve_types.h"

#  include "BLI_string.hh"

#  include "BKE_curve.hh"

#  include "DEG_depsgraph.hh"

namespace blender {

static void rna_Curve_transform(Curve *cu, const float mat[16], bool shape_keys)
{
  BKE_curve_transform(cu, reinterpret_cast<const float (*)[4]>(mat), shape_keys, true);

  DEG_id_tag_update(&cu->id, 0);
}

static void rna_Curve_update_gpu_tag(Curve *cu)
{
  BKE_curve_batch_cache_dirty_tag(cu, BKE_CURVE_BATCH_DIRTY_ALL);
}

static float rna_Nurb_calc_length(Nurb *nu, int resolution_u)
{
  return BKE_nurb_calc_length(nu, resolution_u);
}

static void rna_Nurb_valid_message(Nurb *nu, int direction, const char **r_result, int *result_len)
{
  const bool is_surf = nu->pntsv > 1;
  const short type = nu->type;

  int pnts;
  short order, flag;
  if (direction == 0) {
    pnts = nu->pntsu;
    order = nu->orderu;
    flag = nu->flagu;
  }
  else {
    pnts = nu->pntsv;
    order = nu->orderv;
    flag = nu->flagv;
  }

  char buf[64];
  if (BKE_nurb_valid_message(pnts, order, flag, type, is_surf, direction, buf)) {
    const int buf_len = strlen(buf);
    *r_result = BLI_strdupn(buf, buf_len);
    *result_len = buf_len;
  }
  else {
    *r_result = nullptr;
    *result_len = 0;
  }
}

}  // namespace blender

#else

namespace blender {

void RNA_api_curve(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("transform", "rna_Curve_transform");
  func.description("Transform curve by a matrix");
  func.add_float_array("matrix", {4, 4}, PROP_MATRIX)
      .label("")
      .description("Matrix")
      .soft_range(0.0f, 0.0f)
      .step(1)
      .required();
  func.add_bool("shape_keys").label("").description("Transform Shape Keys");

  func = srna.add_function("validate_material_indices", "BKE_curve_material_index_validate");
  func.description(
      "Validate material indices of splines or letters, return True when the curve "
      "has had invalid indices corrected (to default 0)");
  func.add_bool("result").label("Result").function_return();

  srna.add_function("update_gpu_tag", "rna_Curve_update_gpu_tag");
}

void RNA_api_curve_nurb(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("calc_length", "rna_Nurb_calc_length");
  func.description("Calculate spline length");
  func.add_int("resolution")
      .label("Resolution")
      .description("Spline resolution to be used, 0 defaults to the resolution_u")
      .range(0, 1024)
      .soft_range(0, 64);
  func.add_float("length", PROP_DISTANCE)
      .label("Length")
      .description("Length of the polygonally approximated spline")
      .range(0.0f, FLT_MAX)
      .step(1)
      .function_return();

  func = srna.add_function("valid_message", "rna_Nurb_valid_message");
  func.description("Return the message");
  func.add_int("direction")
      .label("Direction")
      .description("The direction where 0-1 maps to U-V")
      .range(0, 1)
      .required();
  /* return value */
  func.add_string("result")
      .label("Return value")
      .description("The message or an empty string when there is no error")
      .maxlength(64)
      .default_value("nothing")
      .allocated()
      .output()
      .never_null(false);
}

}  // namespace blender

#endif
