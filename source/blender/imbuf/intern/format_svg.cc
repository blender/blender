/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup imbuf
 *
 * SVG vector graphics format support for the purpose of thumbnail-display.
 * Loading these as a full #ImBuf is deliberately not supported: users would end up needing more
 * advanced options specific to loading vector graphics (such as resolution control),
 * see #109567 for details.
 */

#include <algorithm>

#include "IMB_colormanagement.hh"
#include "IMB_filetype.hh"
#include "IMB_imbuf.hh"
#include "IMB_imbuf_types.hh"
#include "IMB_svg.hh"

namespace blender {

ImBuf *imb_load_filepath_thumbnail_svg(const char *filepath,
                                       const ImBufFlags /*flags*/,
                                       const size_t max_thumb_size,
                                       ImFileColorSpace & /*r_colorspace*/,
                                       size_t *r_width,
                                       size_t *r_height)
{
  std::optional<SVGImage> image = SVGImage::from_file(filepath);
  if (!image) {
    return nullptr;
  }

  const float2 size = image->size();
  if (size.x == 0.0f || size.y == 0.0f) {
    return nullptr;
  }

  const int w = int(size.x);
  const int h = int(size.y);

  /* Return full size of the image. */
  *r_width = size_t(w);
  *r_height = size_t(h);

  const float scale = float(max_thumb_size) / std::max(w, h);
  const int dest_w = std::max(int(w * scale), 1);
  const int dest_h = std::max(int(h * scale), 1);

  ImBuf *ibuf = IMB_allocImBuf(dest_w, dest_h, ImBufFlags::ByteData);
  if (ibuf == nullptr) {
    return nullptr;
  }

  const MutableSpan<uint8_t> dst(ibuf->byte_data_for_write(), int64_t(dest_w) * dest_h * 4);
  if (!image->rasterize(dst, int2(dest_w, dest_h), scale, float2(0.0f))) {
    IMB_freeImBuf(ibuf);
    return nullptr;
  }
  IMB_flipy(ibuf);

  return ibuf;
}

}  // namespace blender
