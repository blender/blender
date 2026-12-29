/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::summed_area_table_compute_complete_blocks {

enum Operation : uchar {
  OPERATION_IDENTITY = 0,
  OPERATION_SQUARE = 1,
};

struct Resources {
  [[compilation_constant]] const Operation operation;
  [[shared]] float4 block[16][16];
  [[sampler(0)]] const sampler2D input_tx;
  [[sampler(1)]] const sampler2D complete_x_prologues_tx;
  [[sampler(2)]] const sampler2D complete_y_prologues_tx;
  [[image(0, read_write, SFLOAT_32_32_32_32)]] image2D output_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id,
                  [[local_invocation_id]] const uint3 local_id,
                  [[work_group_id]] const uint3 group_id)
{
  constexpr int WORK_GROUP_SIZE = 16;
  /* Accumulate the block along the horizontal direction starting from the X prologue value,
   * writing each accumulation step to the intermediate shared memory. */
  if (local_id.x == 0) {
    int2 x_prologue_texel = int2(global_id.y, group_id.x);
    float4 x_accumulated_color = texture_load(
        srt.complete_x_prologues_tx, x_prologue_texel, float4(0.0f));
    for (uint i = 0; i < WORK_GROUP_SIZE; i++) {
      int2 texel = int2(group_id.x * WORK_GROUP_SIZE + i, global_id.y);
      const float4 input_color = texture_load(srt.input_tx, texel, float4(0.0f));
      if (srt.operation == OPERATION_IDENTITY) [[static_branch]] {
        x_accumulated_color += input_color;
      }
      else if (srt.operation == OPERATION_SQUARE) [[static_branch]] {
        x_accumulated_color += input_color * input_color;
      }
      srt.block[i][local_id.y] = x_accumulated_color;
    }
  }

  /* Make sure the result of X accumulation is completely done. */
  barrier();

  /* Accumulate the block along the vertical direction starting from the Y prologue value,
   * writing each accumulation step to the output image. */
  if (local_id.y == 0) {
    int2 y_prologue_texel = int2(global_id.x, group_id.y);
    float4 y_accumulated_color = texture_load(
        srt.complete_y_prologues_tx, y_prologue_texel, float4(0.0f));
    for (uint i = 0; i < WORK_GROUP_SIZE; i++) {
      y_accumulated_color += srt.block[local_id.x][i];
      int2 texel = int2(global_id.x, group_id.y * WORK_GROUP_SIZE + i);
      imageStore(srt.output_img, texel, y_accumulated_color);
    }
  }
}

}  // namespace compositor::summed_area_table_compute_complete_blocks

PipelineCompute compositor_summed_area_table_compute_complete_blocks_identity(
    compositor::summed_area_table_compute_complete_blocks::compute_main,
    compositor::summed_area_table_compute_complete_blocks::Resources{
        .operation = compositor::summed_area_table_compute_complete_blocks::OPERATION_IDENTITY,
    });

PipelineCompute compositor_summed_area_table_compute_complete_blocks_square(
    compositor::summed_area_table_compute_complete_blocks::compute_main,
    compositor::summed_area_table_compute_complete_blocks::Resources{
        .operation = compositor::summed_area_table_compute_complete_blocks::OPERATION_SQUARE,
    });
