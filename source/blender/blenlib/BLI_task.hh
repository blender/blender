/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

/** \file
 * \ingroup bli
 *
 * Overall, these functions are thin wrappers around the TBB library, as thin as they be without
 * significant binary size and compile time impacts. For the cost of a function call for each of
 * these API functions, we avoid including TBB headers in the rest of Blender (which can give a few
 * percent decrease in the CPU time cost of a Blender build), and avoid instantiating callback
 * lambdas multiple times (every callback goes through a type-erased FunctionRef that is not
 * instantiated inline). The largest downside of this approach is function call overhead for very
 * small amounts of work, but paying a few nanoseconds for a task expensive enough to potentially
 * spread over multiple threads is worth it; this overhead is barely visible even in
 * microbenchmarks.
 */

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

#include "BLI_any.hh"
#include "BLI_function_ref.hh"
#include "BLI_index_range.hh"
#include "BLI_span.hh"
#include "BLI_task_size_hints.hh"

namespace blender::threading {

namespace detail {

void parallel_for_each_index_impl(int64_t size, FunctionRef<void(int64_t)> function);

}  // namespace detail

template<typename Range, typename Function>
inline void parallel_for_each(Range &&range, const Function &function)
  requires requires {
    std::end(range) - std::begin(range);
    *(std::begin(range) + int64_t(0));
  }
{
  auto it_begin = std::begin(range);
  const int64_t size = int64_t(std::end(range) - it_begin);
  detail::parallel_for_each_index_impl(size, [&](const int64_t i) { function(*(it_begin + i)); });
}

/**
 * Executes the given function for sub-ranges of the given range, potentially in parallel.
 * This is the main primitive for parallelizing code.
 *
 * \param range: The indices that should be iterated over in parallel.
 * \param grain_size: The approximate amount of work that should be scheduled at once.
 *   For example of the range is [0 - 1000] and the grain size is 200, then the function will be
 *   called 5 times with [0 - 200], [201 - 400], ... (approximately). The `size_hints` parameter
 *   can be used to adjust how the work is split up if the tasks have different sizes.
 * \param function: A callback that actually does the work in parallel. It should have one
 *   #IndexRange parameter.
 * \param size_hints: Can be used to specify the size of the tasks *relative to* each other and the
 *   grain size. If all tasks have approximately the same size, this can be ignored. Otherwise, one
 *   can use `threading::individual_task_sizes(...)` or `threading::accumulated_task_sizes(...)`.
 *   If the grain size is e.g. 200 and each task has the size 100, then only two tasks will be
 *   scheduled at once.
 */
void parallel_for(IndexRange range, int64_t grain_size, FunctionRef<void(IndexRange)> function);
void parallel_for(IndexRange range,
                  int64_t grain_size,
                  FunctionRef<void(IndexRange)> function,
                  const TaskSizeHints &size_hints);

/**
 * Move the sub-range boundaries down to the next aligned index. The "global" begin and end
 * remain fixed though.
 */
inline IndexRange align_sub_range(const IndexRange unaligned_range,
                                  const int64_t alignment,
                                  const IndexRange global_range)
{
  const int64_t global_begin = global_range.start();
  const int64_t global_end = global_range.one_after_last();
  const int64_t alignment_mask = ~(alignment - 1);

  const int64_t unaligned_begin = unaligned_range.start();
  const int64_t unaligned_end = unaligned_range.one_after_last();
  const int64_t aligned_begin = std::max(global_begin, unaligned_begin & alignment_mask);
  const int64_t aligned_end = unaligned_end == global_end ?
                                  unaligned_end :
                                  std::max(global_begin, unaligned_end & alignment_mask);
  const IndexRange aligned_range = IndexRange::from_begin_end(aligned_begin, aligned_end);
  return aligned_range;
}

/**
 * Same as #parallel_for but tries to make the sub-range sizes multiples of the given alignment.
 * This can improve performance when the range is processed using vectorized and/or unrolled loops,
 * because the fallback loop that processes remaining values is used less often. A disadvantage of
 * using this instead of #parallel_for is that the size differences between sub-ranges can be
 * larger, which means that work is distributed less evenly.
 */
void parallel_for_aligned(IndexRange range,
                          int64_t grain_size,
                          int64_t alignment,
                          FunctionRef<void(IndexRange)> function);

namespace detail {

/** Type erase the reduction type with an inline buffer to avoid allocations in most cases. */
using ReduceValue = Any<void, 64, alignof(std::max_align_t)>;

ReduceValue parallel_reduce_impl(IndexRange range,
                                 int64_t grain_size,
                                 const ReduceValue &identity,
                                 FunctionRef<void(IndexRange, void *)> eval,
                                 FunctionRef<void(void *, const void *)> join,
                                 bool deterministic);

template<typename Value, typename Function, typename Reduction>
inline Value parallel_reduce_wrapper(const IndexRange range,
                                     const int64_t grain_size,
                                     const Value &identity,
                                     const Function &function,
                                     const Reduction &reduction,
                                     const bool deterministic)
{
  ReduceValue result = parallel_reduce_impl(
      range,
      grain_size,
      ReduceValue(std::in_place_type<Value>, identity),
      [&](const IndexRange subrange, void *value) {
        Value &val = *static_cast<Value *>(value);
        val = function(subrange, std::as_const(val));
      },
      [&](void *dst, const void *src) {
        Value &dst_val = *static_cast<Value *>(dst);
        const Value &src_val = *static_cast<const Value *>(src);
        dst_val = reduction(std::as_const(dst_val), src_val);
      },
      deterministic);
  return std::move(result.get<Value>());
}

}  // namespace detail

template<typename Value, typename Function, typename Reduction>
inline Value parallel_reduce(IndexRange range,
                             int64_t grain_size,
                             const Value &identity,
                             const Function &function,
                             const Reduction &reduction)
{
  return detail::parallel_reduce_wrapper(range, grain_size, identity, function, reduction, false);
}

template<typename Value, typename Function, typename Reduction>
inline Value parallel_reduce_aligned(const IndexRange range,
                                     const int64_t grain_size,
                                     const int64_t alignment,
                                     const Value &identity,
                                     const Function &function,
                                     const Reduction &reduction)
{
  return parallel_reduce(
      range,
      grain_size,
      identity,
      [&](const IndexRange unaligned_range, const Value &ident) {
        const IndexRange aligned_range = align_sub_range(unaligned_range, alignment, range);
        return function(aligned_range, ident);
      },
      reduction);
}

template<typename Value, typename Function, typename Reduction>
inline Value parallel_deterministic_reduce(IndexRange range,
                                           int64_t grain_size,
                                           const Value &identity,
                                           const Function &function,
                                           const Reduction &reduction)
{
  return detail::parallel_reduce_wrapper(range, grain_size, identity, function, reduction, true);
}

namespace detail {

void parallel_invoke_impl(Span<FunctionRef<void()>> functions);
void parallel_invoke_impl(bool use_threading, Span<FunctionRef<void()>> functions);

}  // namespace detail

/**
 * Execute all of the provided functions. The functions might be executed in parallel or in serial
 * or some combination of both.
 */
template<typename... Functions> inline void parallel_invoke(Functions &&...functions)
{
  const std::array<FunctionRef<void()>, sizeof...(Functions)> fns = {functions...};
  detail::parallel_invoke_impl(fns);
}

/**
 * Same #parallel_invoke, but allows disabling threading dynamically. This is useful because when
 * the individual functions do very little work, there is a lot of overhead from starting parallel
 * tasks.
 */
template<typename... Functions>
inline void parallel_invoke(const bool use_threading, Functions &&...functions)
{
  const std::array<FunctionRef<void()>, sizeof...(Functions)> fns = {functions...};
  detail::parallel_invoke_impl(use_threading, fns);
}

namespace detail {

void isolate_task_impl(FunctionRef<void()> function);

}

/** See #BLI_task_isolate for a description of what isolating a task means. */
template<typename Function> inline auto isolate_task(const Function &function)
{
  using ReturnT = decltype(function());
  if constexpr (std::is_void_v<ReturnT>) {
    detail::isolate_task_impl(function);
  }
  else if constexpr (std::is_reference_v<ReturnT>) {
    std::remove_reference_t<ReturnT> *result = nullptr;
    detail::isolate_task_impl([&]() { result = &function(); });
    return static_cast<ReturnT>(*result);
  }
  else {
    std::optional<ReturnT> result;
    detail::isolate_task_impl([&]() { result.emplace(function()); });
    return std::move(*result);
  }
}

/**
 * Runs the function with at most #max_threads threads participating in parallel work,
 * including the calling thread.
 */
void max_threads_task(int max_threads, FunctionRef<void()> function);

/**
 * Should surround parallel code that is highly bandwidth intensive, e.g. it just fills a buffer
 * with no or just few additional operations. If the buffers are large, it's beneficial to limit
 * the number of threads doing the work because that just creates more overhead on the hardware
 * level and doesn't provide a notable performance benefit beyond a certain point.
 */
void memory_bandwidth_bound_task(int64_t approximate_bytes_touched, FunctionRef<void()> function);

}  // namespace blender::threading
