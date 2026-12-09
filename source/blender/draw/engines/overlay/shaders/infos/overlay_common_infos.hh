/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#pragma once

#ifdef GPU_SHADER
#  pragma once
#  include "BLI_utildefines_variadic.hh"

#  include "gpu_shader_compat.hh"

#  include "overlay_shader_shared.hh"
#  include "select_shader_shared.hh"
#endif

#include "select_defines.hh"

#include "gpu_shader_create_info.hh"

GPU_SHADER_CREATE_INFO(draw_globals)
TYPEDEF_SOURCE("overlay_shader_shared.hh")
UNIFORM_BUF_FREQ(OVERLAY_GLOBALS_SLOT, UniformData, uniform_buf, PASS)
GPU_SHADER_CREATE_END()
