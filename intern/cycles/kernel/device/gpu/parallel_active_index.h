/* SPDX-FileCopyrightText: 2021-2022 Blender Foundation
 *
 * SPDX-License-Identifier: Apache-2.0 */

#pragma once

CCL_NAMESPACE_BEGIN

/* Given an array of states, build an array of indices for which the states
 * are active.
 *
 * Shared memory requirement is `sizeof(int) * (number_of_warps + 1)`. */

#include "kernel/device/gpu/block_sizes.h"
#include "util/atomic.h"

#ifndef __KERNEL_METAL__
template<typename IsActiveOp>
__device__ void gpu_parallel_active_index_array_impl(const uint num_states,
                                                     ccl_global int *ccl_restrict indices,
                                                     ccl_global int *ccl_restrict num_indices,
                                                     IsActiveOp is_active_op)
{
#  ifdef __KERNEL_ONEAPI__
  int *warp_offset = *sycl::ext::oneapi::group_local_memory_for_overwrite<
      int[GPU_PARALLEL_ACTIVE_INDEX_DEFAULT_BLOCK_SIZE + 1]>(
      sycl::ext::oneapi::this_work_item::get_nd_item<1>().get_group());
#  else
  extern ccl_gpu_shared int warp_offset[];
#  endif

  const uint warp_size = ccl_gpu_warp_size;
  const uint thread_warp = ccl_gpu_thread_warp;
  const uint warp_index = ccl_gpu_warp_index;
  const uint num_warps = ccl_gpu_num_warps;
  const uint state_index = ccl_gpu_global_id_x();

  /* Test if state corresponding to this thread is active. */
  const uint is_active = (state_index < num_states) ? is_active_op(state_index) : 0;
#else
void gpu_parallel_active_index_array_impl(const uint num_states,
                                          ccl_global int *indices,
                                          ccl_global int *num_indices,
                                          const uint is_active,
                                          const uint state_index,
                                          const uint warp_size,
                                          const uint thread_warp,
                                          const uint warp_index,
                                          const uint num_warps,
                                          threadgroup int *warp_offset)
{
#endif
  /* For each thread within a warp compute how many other active states precede it. */
  const bool active = (is_active != 0);
  const uint thread_offset = ccl_gpu_warp_exclusive_scan_add(active);
  const uint warp_active = ccl_gpu_warp_reduce_add(active);

  /* First thread in warp stores number of active states for each warp. */
  if (ccl_gpu_warp_leader()) {
    warp_offset[warp_index] = warp_active;
  }

  ccl_gpu_syncthreads();

  /* First warp in block converts per-warp sizes to offsets, increments global size of
   * index array and gets offset to write to. */
  if (warp_index == 0) {
    int offset = 0;
    for (uint first = 0; first < num_warps; first += warp_size) {
      const uint i = first + thread_warp;
      const int num_active = (i < num_warps) ? warp_offset[i] : 0;
      const int exc_offset = ccl_gpu_warp_exclusive_scan_add(num_active);
      if (i < num_warps) {
        warp_offset[i] = offset + exc_offset;
      }
      offset += ccl_gpu_warp_reduce_add(num_active);
    }

    if (ccl_gpu_warp_leader() && offset > 0) {
      warp_offset[num_warps] = atomic_fetch_and_add_uint32(num_indices, offset);
    }
  }

  ccl_gpu_syncthreads();

  /* Write to index array. */
  if (is_active) {
    const uint block_offset = warp_offset[num_warps];
    indices[block_offset + warp_offset[warp_index] + thread_offset] = state_index;
  }
}

#ifdef __KERNEL_METAL__

#  define gpu_parallel_active_index_array(num_states, indices, num_indices, is_active_op) \
    const uint is_active = (ccl_gpu_global_id_x() < num_states) ? \
                               is_active_op(ccl_gpu_global_id_x()) : \
                               0; \
    gpu_parallel_active_index_array_impl(num_states, \
                                         indices, \
                                         num_indices, \
                                         is_active, \
                                         metal_global_id, \
                                         simdgroup_size, \
                                         simd_lane_index, \
                                         simd_group_index, \
                                         (uint(metal_local_size) + simdgroup_size - 1) / \
                                             simdgroup_size, \
                                         (threadgroup int *)threadgroup_array)
#else

#  define gpu_parallel_active_index_array gpu_parallel_active_index_array_impl

#endif

CCL_NAMESPACE_END
