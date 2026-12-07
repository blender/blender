/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>
#include <cstring>

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh" /* own include */

#ifdef RNA_RUNTIME

#  include "DNA_scene_types.h"

#  include "BLI_math_vector_c.hh"

#  include "BKE_camera.h"
#  include "BKE_context.hh"
#  include "BKE_object.hh"

namespace blender {

static void rna_camera_view_frame(Camera *camera,
                                  Scene *scene,
                                  float r_vec1[3],
                                  float r_vec2[3],
                                  float r_vec3[3],
                                  float r_vec4[3])
{
  float vec[4][3];

  BKE_camera_view_frame(scene, camera, vec);

  copy_v3_v3(r_vec1, vec[0]);
  copy_v3_v3(r_vec2, vec[1]);
  copy_v3_v3(r_vec3, vec[2]);
  copy_v3_v3(r_vec4, vec[3]);
}

}  // namespace blender

#else

namespace blender {

void RNA_api_camera(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("view_frame", "rna_camera_view_frame");
  func.description("Return 4 points for the cameras frame (before object transformation)");

  func.add_pointer("scene").struct_type("Scene").label("").description(
      "Scene to use for aspect calculation, when omitted 1:1 aspect is used");

  /* return location and normal */
  func.add_float_array("result_1", 3, PROP_XYZ)
      .label("Result")
      .description(nullptr)
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .function_output();

  func.add_float_array("result_2", 3, PROP_XYZ)
      .label("Result")
      .description(nullptr)
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .function_output();

  func.add_float_array("result_3", 3, PROP_XYZ)
      .label("Result")
      .description(nullptr)
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .function_output();

  func.add_float_array("result_4", 3, PROP_XYZ)
      .label("Result")
      .description(nullptr)
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .function_output();
}

}  // namespace blender

#endif
