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

#  include "BKE_context.hh"
#  include "BKE_global.hh"
#  include "BLI_math_vector_c.hh"
#  include "DNA_scene_types.h"
#  include "IMB_imbuf.hh"
#  include "IMB_imbuf_types.hh"
#  include "RE_pipeline.h"
#  include "RE_texture.h"

namespace blender {

static void texture_evaluate(Tex *tex, const float value[3], float r_color[4])
{
  TexResult texres = {0.0f};

  /* TODO(sergey): always use color management now. */
  multitex_ext(tex, value, &texres, 0, nullptr, true, false);

  copy_v3_v3(r_color, texres.trgba);
  r_color[3] = texres.tin;
}

}  // namespace blender

#else

namespace blender {

void RNA_api_texture(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("evaluate", "texture_evaluate");
  func.description("Evaluate the texture at the given coordinate and returns the result");

  func.add_float_array("value", 3, PROP_XYZ)
      .label(
          "The coordinates (x,y,z) of the texture, in case of a 3D texture, the z value is the "
          "slice "
          "of the texture that is evaluated. For 2D textures such as images, the z value is "
          "ignored.")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .required();

  /* return location and normal */
  func.add_float_array("result", 4, PROP_XYZ)
      .label(
          "The result of the texture where (x,y,z,w) are (red, green, blue, intensity). "
          "For grayscale textures, often intensity only will be used.")
      .description(nullptr)
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .function_output();
}

}  // namespace blender

#endif
