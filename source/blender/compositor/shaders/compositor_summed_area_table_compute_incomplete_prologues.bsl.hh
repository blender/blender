/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::summed_area_table_compute_incomplete_prologues {

enum Operation : uchar {
  OPERATION_IDENTITY = 0,
  OPERATION_SQUARE = 1,
};

struct Resources {
  [[compilation_constant]] const Operation operation;
  [[shared]] float4 block[16][16];
  [[sampler(0)]] const sampler2D input_tx;
  [[image(0, write, SFLOAT_32_32_32_32)]] image2D incomplete_x_prologues_img;
  [[image(1, write, SFLOAT_32_32_32_32)]] image2D incomplete_y_prologues_img;
};

[[compute, local_size(16, 16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id,
                  [[local_invocation_id]] const uint3 local_id,
                  [[work_group_id]] const uint3 group_id)
{
  constexpr int WORK_GROUP_SIZE = 16;
  /* Accumulate the block along the horizontal direction writing each accumulation step to the
   * intermediate shared memory block, and writing the final accumulated value to the suitable
   * prologue. */
  if (local_id.x == 0) {
    float4 x_accumulated_color = float4(0.0f);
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

    /* Note that the first column of prologues is the result of accumulating a virtual block that
     * is before the first column of blocks and we assume that this block is all zeros, so we set
     * the prologue to zero as well. This is implemented by writing starting from the second column
     * and writing zero to the first column, hence the plus one in the write_texel. */
    int2 write_texel = int2(global_id.y, group_id.x + 1);
    imageStore(srt.incomplete_x_prologues_img, write_texel, x_accumulated_color);
    if (group_id.x == 0) {
      imageStore(srt.incomplete_x_prologues_img, int2(write_texel.x, 0), float4(0.0f));
    }
  }

  /* Make sure the result of X accumulation is completely done. */
  barrier();

  /* Accumulate the block along the vertical direction writing the final accumulated value to the
   * suitable prologue. */
  if (local_id.y == 0) {
    float4 y_accumulated_color = float4(0.0f);
    for (uint i = 0; i < WORK_GROUP_SIZE; i++) {
      y_accumulated_color += srt.block[local_id.x][i];
    }

    /* Note that the first row of prologues is the result of accumulating a virtual block that is
     * before the first row of blocks and we assume that this block is all zeros, so we set the
     * prologue to zero as well. This is implemented by writing starting from the second row and
     * writing zero to the first row, hence the plus one in the write_texel. */
    int2 write_texel = int2(global_id.x, group_id.y + 1);
    imageStore(srt.incomplete_y_prologues_img, write_texel, y_accumulated_color);
    if (group_id.y == 0) {
      imageStore(srt.incomplete_y_prologues_img, int2(write_texel.x, 0), float4(0.0f));
    }
  }
}

}  // namespace compositor::summed_area_table_compute_incomplete_prologues

PipelineCompute compositor_summed_area_table_compute_incomplete_prologues_identity(
    compositor::summed_area_table_compute_incomplete_prologues::compute_main,
    compositor::summed_area_table_compute_incomplete_prologues::Resources{
        .operation =
            compositor::summed_area_table_compute_incomplete_prologues::OPERATION_IDENTITY,
    });

PipelineCompute compositor_summed_area_table_compute_incomplete_prologues_square(
    compositor::summed_area_table_compute_incomplete_prologues::compute_main,
    compositor::summed_area_table_compute_incomplete_prologues::Resources{
        .operation = compositor::summed_area_table_compute_incomplete_prologues::OPERATION_SQUARE,
    });
