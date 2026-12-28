/* SPDX-FileCopyrightText: 2022 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "infos/compositor_image_crop_infos.hh"

COMPUTE_SHADER_CREATE_INFO(compositor_image_crop_float4)

#include "gpu_shader_compositor_texture_utilities.bsl.hh"

void main()
{
  int2 texel = int2(gl_GlobalInvocationID.xy);
  imageStore(output_img, texel, texture_load(input_tx, texel + lower_bound));
}
