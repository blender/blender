/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::summed_area_table_compute_complete_y_prologues {

struct Resources {
  [[sampler(0)]] const sampler2D incomplete_y_prologues_tx;
  [[sampler(1)]] const sampler2D complete_x_prologues_sum_tx;
  [[image(0, write, SFLOAT_32_32_32_32)]] image2D complete_y_prologues_img;
};

[[compute, local_size(16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id,
                  [[work_group_id]] const uint3 group_id)
{
  int x = int(global_id.x);
  int num_rows = texture_size(srt.incomplete_y_prologues_tx).y;

  float4 accumulated_color = float4(0.0f);
  for (int y = 0; y < num_rows; y++) {
    accumulated_color += texture_load(srt.incomplete_y_prologues_tx, int2(x, y));
    accumulated_color += texture_load(srt.complete_x_prologues_sum_tx, int2(group_id.x, y));
    imageStore(srt.complete_y_prologues_img, int2(x, y), accumulated_color);
  }
}

}  // namespace compositor::summed_area_table_compute_complete_y_prologues

PipelineCompute compositor_summed_area_table_compute_complete_y_prologues(
    compositor::summed_area_table_compute_complete_y_prologues::compute_main);
