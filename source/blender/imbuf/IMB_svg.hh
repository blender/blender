/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup imbuf
 */

#pragma once

#include <cstdint>
#include <optional>

#include "BLI_math_vector_types.hh"
#include "BLI_span.hh"
#include "BLI_string_ref.hh"
#include "BLI_utility_mixins.hh"

namespace tvg {
struct Picture;
}

namespace blender {

/**
 * A parsed SVG document for rasterization, as a thin wrapper around ThorVG to avoid including its
 * headers directly.
 */
class SVGImage : NonCopyable {
 private:
  /** Owned, and released by #rasterize or the destructor. */
  tvg::Picture *picture_;
  float2 size_;

  SVGImage(tvg::Picture *picture, const float2 &size);

  static std::optional<SVGImage> from_data(Span<char> data);

 public:
  SVGImage(SVGImage &&other) noexcept;
  SVGImage &operator=(SVGImage &&other) noexcept;
  ~SVGImage();

  static std::optional<SVGImage> from_memory(StringRef source);
  static std::optional<SVGImage> from_file(StringRefNull filepath);

  /**
   * Size of the document in pixels, at the fixed 96 DPI that SVG defines. May be zero for a
   * document that declares no size, in which case it cannot be rasterized meaningfully.
   */
  float2 size() const
  {
    return size_;
  }

  /**
   * Rasterize into \a dst as straight (not alpha pre-multiplied) RGBA bytes. The document is
   * scaled by \a scale and shifted by \a offset pixels.
   *
   * \note ThorVG paints cannot be shared between canvases, so the parsed document is consumed by
   * #rasterize and an instance can only be rasterized once.
   *
   * \return True on success, false if the document could not be rasterized.
   */
  bool rasterize(MutableSpan<uint8_t> dst,
                 const int2 &dst_size,
                 float scale,
                 const float2 &offset);
};

void imb_svg_init();
void imb_svg_exit();

}  // namespace blender
