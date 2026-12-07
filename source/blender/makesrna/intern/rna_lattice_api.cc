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

#  include "BKE_geometry_compare.hh"
#  include "BKE_lattice.hh"

#  include "DEG_depsgraph.hh"

namespace blender {

static const char *rna_Lattice_unit_test_compare(Lattice *lt, Lattice *lt2, float threshold)
{
  using namespace bke::compare_geometry;
  const std::optional<GeoMismatch> mismatch = compare_lattices(*lt, *lt2, threshold);

  if (!mismatch) {
    return "Same";
  }

  return mismatch_to_string(mismatch.value());
}

static void rna_Lattice_transform(Lattice *lt, const float mat[16], bool shape_keys)
{
  BKE_lattice_transform(lt, reinterpret_cast<const float (*)[4]>(mat), shape_keys);

  DEG_id_tag_update(&lt->id, 0);
}

static void rna_Lattice_update_gpu_tag(Lattice *lt)
{
  BKE_lattice_batch_cache_dirty_tag(lt, BKE_LATTICE_BATCH_DIRTY_ALL);
}

}  // namespace blender

#else

namespace blender {

void RNA_api_lattice(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("transform", "rna_Lattice_transform");
  func.description("Transform lattice by a matrix");
  func.add_float_array("matrix", {4, 4}, PROP_MATRIX)
      .label("")
      .description("Matrix")
      .soft_range(0.0f, 0.0f)
      .step(1)
      .required();
  func.add_bool("shape_keys").label("").description("Transform Shape Keys");

  srna.add_function("update_gpu_tag", "rna_Lattice_update_gpu_tag");

  func = srna.add_function("unit_test_compare", "rna_Lattice_unit_test_compare");
  func.add_pointer("lattice").struct_type("Lattice").label("").description(
      "Lattice to compare to");
  func.add_float("threshold", PROP_FACTOR)
      .label("Threshold")
      .description("Comparison tolerance threshold")
      .default_value(FLT_EPSILON * 60)
      .range(0.0f, FLT_MAX)
      .step(1);
  /* return value */
  func.add_string("result")
      .label("Return value")
      .description("String description of result of comparison")
      .maxlength(64)
      .default_value("nothing")
      .function_return();
}

}  // namespace blender

#endif
