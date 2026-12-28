/* SPDX-FileCopyrightText: 2011-2022 Blender Foundation
 *
 * SPDX-License-Identifier: Apache-2.0 */

#pragma once

#ifdef WITH_OSL

#  include <OSL/oslversion.h>

#  include "kernel/types.h"

#  include "kernel/osl/types.h"

/* Forward declare instead of including OSL and OIIO headers in the AVX2/APX specialized
 * kernels. Only including them adds static initializers to the CPU kernels, which run at
 * startup with wrong instructions even if the CPU does not support these kernels. */

OSL_NAMESPACE_BEGIN
class ShadingSystem;
class ShadingContext;
struct PerThreadInfo;
OSL_NAMESPACE_END

CCL_NAMESPACE_BEGIN

struct OSLGlobals;

/* trace() call result */
struct OSLTraceData {
  Ray ray;
  Intersection isect;
  ShaderData sd;
  bool setup;
  bool init;
  bool hit;
  bool self_hit;
};

/* thread key for thread specific data lookup */
struct OSLThreadData {
  /* Global Data */
  OSLGlobals *globals = nullptr;
  OSL::ShadingSystem *ss = nullptr;

  /* Per-thread data. */
  int thread_index = -1;

  mutable ShaderGlobals shader_globals;
  mutable OSLTraceData tracedata;

  OSL::PerThreadInfo *osl_thread_info = nullptr;
  OSL::ShadingContext *context = nullptr;

  OSLThreadData(OSLGlobals *globals, const int thread_index);
  ~OSLThreadData();

  OSLThreadData(OSLThreadData &other) = delete;
  OSLThreadData(OSLThreadData &&other) noexcept;
  OSLThreadData &operator=(const OSLThreadData &other) = delete;
  OSLThreadData &operator=(OSLThreadData &&other) = delete;
};

CCL_NAMESPACE_END

#endif
