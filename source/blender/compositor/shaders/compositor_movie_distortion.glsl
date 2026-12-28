/* SPDX-FileCopyrightText: 2022-2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "infos/compositor_movie_distortion_infos.hh"

COMPUTE_SHADER_CREATE_INFO(compositor_movie_distortion)

#include "gpu_shader_compositor_texture_utilities.bsl.hh"

void main()
{
  int2 texel = int2(gl_GlobalInvocationID.xy);
  imageStore(output_img, texel, texture(input_tx, texture_load(distortion_grid_tx, texel).xy));
}
