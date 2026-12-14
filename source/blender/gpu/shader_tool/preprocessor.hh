/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shader_tool
 */

#pragma once

#include "utils.hh"

#include <string>
#include <string_view>
#include <unordered_map>

namespace blender::gpu::shader {

/**
 * Fast C preprocessor implementation for the shader sources.
 *
 * This is not a compliant implementation, but it supports most common features.
 *
 * What is not supported:
 * - Trigraphs.
 * - Backslash at end of a line does not continue a token.
 * - Error checking is incomplete.
 * - Stringify operator (`#`).
 * - `#include` and `#line` directives are left untouched.
 *
 * \param source : The source code. The lexer does not handle comments, so they should have been
 * removed beforehand.
 * \param external_defines : Macros defined outside of the current source file (name ->
 * definition). The definition text is parsed as if it was following a `#define` directive (with
 * the same limitations as the definitions of the source itself), so external macros are expanded
 * like locally defined macros and are honored by conditionals. Macros defined by the source that
 * are still defined at the end of the file are written back to this map (and `#undef` removes
 * entries), so that the same map can be fed to the next source file. The value is the raw
 * definition text (the source content following the macro name, including the parameter list of
 * function-like macros, or empty for empty definitions). Errors triggered by an invalid external
 * definition are reported on the first line of the source.
 * \param error_handler : Destination for the errors triggered by invalid input. The caller is
 * expected to check `error_handler.err` before using the result.
 */
std::string preprocess(std::string_view source,
                       std::unordered_map<std::string, std::string> &external_defines,
                       parser::ErrorHandler &error_handler);

}  // namespace blender::gpu::shader
