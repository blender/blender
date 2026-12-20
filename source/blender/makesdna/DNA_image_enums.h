/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup DNA
 */

#pragma once

namespace blender {

/** #Image.alpha_mode and #Strip.alpha_mode */
enum eImageAlphaMode : char {
  IMA_ALPHA_STRAIGHT = 0,
  IMA_ALPHA_PREMUL = 1,
  IMA_ALPHA_CHANNEL_PACKED = 2,
  IMA_ALPHA_IGNORE = 3,
};

enum class ImColorMode : char {
  BW = 8,
  BW_A = 16,
  RGB = 24,
  RGBA = 32,
};

}  // namespace blender
