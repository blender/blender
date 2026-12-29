/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#include "gpu_shader_compat.hh"
#include "gpu_shader_compositor_texture_utilities.bsl.hh"

namespace compositor::summed_area_table_compute_complete_x_prologues {

struct Resources {
  [[shared]] float4 complete_prologue[16];
  [[sampler(0)]] const sampler2D incomplete_x_prologues_tx;
  [[image(0, write, SFLOAT_32_32_32_32)]] image2D complete_x_prologues_img;
  [[image(1, write, SFLOAT_32_32_32_32)]] image2D complete_x_prologues_sum_img;
};

[[compute, local_size(16)]]
void compute_main([[resource_table]] Resources &srt,
                  [[global_invocation_id]] const uint3 global_id,
                  [[local_invocation_index]] const uint local_index,
                  [[work_group_id]] const uint3 group_id)
{
  constexpr int WORK_GROUP_SIZE = 16;
  /* Note that the X prologues are stored transposed, hence the horizontal dispatch domain, even
   * though, conceptually, the dispatch domain covers the vertical axis of the image. */
  int x = int(global_id.x);

  float4 accumulated_color = float4(0.0f);
  for (int y = 0; y < texture_size(srt.incomplete_x_prologues_tx).y; y++) {
    accumulated_color += texture_load(srt.incomplete_x_prologues_tx, int2(x, y), float4(0.0f));
    imageStore(srt.complete_x_prologues_img, int2(x, y), accumulated_color);

    if (group_id.x == 0) {
      /* Note that the first row of sums is the result of summing the prologues of a virtual block
       * that is before the first row of blocks and we assume that those prologues are all zeros,
       * so we set the sum to zero in that case. This is implemented by setting the sums of the
       * first vertical work-group to zero, white latter work-groups are summed as usual and
       * stored starting from the second row. */
      imageStore(srt.complete_x_prologues_sum_img, int2(y, 0), float4(0.0f));
    }

    /* Synchronize between iterations: ensure the read of complete_prologue[0] from the previous
     * iteration is visible before any invocation writes to the shared array for the next
     * iteration. */
    barrier();

    /* A parallel reduction loop to sum the prologues. This is exactly the same as the parallel
     * reduction loop in the shader `compositor_parallel_reduction.glsl`, see that shader for
     * more information. */
    srt.complete_prologue[local_index] = accumulated_color;
    for (uint stride = WORK_GROUP_SIZE / 2; stride > 0; stride /= 2) {
      barrier();
      float4 first_value = srt.complete_prologue[local_index];
      float4 second_value = float4(0.0f);
      if (local_index + stride < WORK_GROUP_SIZE) {
        second_value = srt.complete_prologue[local_index + stride];
      }
      barrier();

      if (local_index < stride) {
        srt.complete_prologue[local_index] = first_value + second_value;
      }
    }

    barrier();
    if (local_index == 0) {
      /* Note that we store using a transposed texel, but that is only to undo the transposition
       * mentioned above. Also note that we start from the second row because the first row is
       * set to zero as mentioned above. */
      float4 sum = srt.complete_prologue[0];
      imageStore(srt.complete_x_prologues_sum_img, int2(y, group_id.x + 1), sum);
    }
  }
}

}  // namespace compositor::summed_area_table_compute_complete_x_prologues

PipelineCompute compositor_summed_area_table_compute_complete_x_prologues(
    compositor::summed_area_table_compute_complete_x_prologues::compute_main);
