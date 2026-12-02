/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup imbuf
 */

#include <thorvg.h>

#include "BLI_assert.hh"
#include "BLI_fileops.hh"

#include "MEM_guardedalloc.h"

#include "IMB_svg.hh"

namespace blender {

void imb_svg_init()
{
  /* Zero threads: rasterization runs on the calling thread rather than competing with Blender's
   * own task scheduler. Callers rasterize small documents from worker threads already. */
  tvg::Initializer::init(0);
}

void imb_svg_exit()
{
  tvg::Initializer::term();
}

std::optional<SVGImage> SVGImage::from_data(const Span<char> data)
{
  if (data.is_empty()) {
    return std::nullopt;
  }

  tvg::Picture *picture = tvg::Picture::gen();
  if (picture == nullptr) {
    return std::nullopt;
  }

  if (picture->load(data.data(), uint32_t(data.size()), "svg", nullptr, true) !=
      tvg::Result::Success)
  {
    tvg::Paint::rel(picture);
    return std::nullopt;
  }

  float width = 0.0f, height = 0.0f;
  picture->size(&width, &height);

  return SVGImage(picture, float2(width, height));
}

SVGImage::SVGImage(tvg::Picture *picture, const float2 &size) : picture_(picture), size_(size) {}

SVGImage::SVGImage(SVGImage &&other) noexcept : picture_(other.picture_), size_(other.size_)
{
  other.picture_ = nullptr;
}

SVGImage &SVGImage::operator=(SVGImage &&other) noexcept
{
  if (this != &other) {
    tvg::Paint::rel(picture_);
    picture_ = other.picture_;
    size_ = other.size_;
    other.picture_ = nullptr;
  }
  return *this;
}

SVGImage::~SVGImage()
{
  tvg::Paint::rel(picture_);
}

std::optional<SVGImage> SVGImage::from_memory(const StringRef source)
{
  return SVGImage::from_data(source);
}

std::optional<SVGImage> SVGImage::from_file(const StringRefNull filepath)
{
  /* Read the file with Blender's file API so that non-ASCII paths work on Windows. */
  size_t size = 0;
  char *data = BLI_file_read_text_as_mem(filepath.c_str(), 0, &size);
  BLI_SCOPED_DEFER([&]() { MEM_delete(data); })
  if (data == nullptr) {
    return std::nullopt;
  }
  return SVGImage::from_data({data, int64_t(size)});
}

bool SVGImage::rasterize(MutableSpan<uint8_t> dst,
                         const int2 &dst_size,
                         const float scale,
                         const float2 &offset)
{
  BLI_assert(dst_size.x > 0 && dst_size.y > 0);
  BLI_assert(dst.size() >= int64_t(dst_size.x) * dst_size.y * 4);
  BLI_assert(picture_ != nullptr);
  if (picture_ == nullptr) {
    return false;
  }

  /* Ownership moves to the canvas below, which releases it when destroyed. */
  tvg::Picture *picture = picture_;
  picture_ = nullptr;

  tvg::SwCanvas *canvas = tvg::SwCanvas::gen();
  if (canvas == nullptr) {
    tvg::Paint::rel(picture);
    return false;
  }

  bool success = false;
  /* The stride is in pixels, and #ColorSpace::ABGR8888S is straight alpha with the channels in
   * R, G, B, A byte order. */
  if (canvas->target(reinterpret_cast<uint32_t *>(dst.data()),
                     uint32_t(dst_size.x),
                     uint32_t(dst_size.x),
                     uint32_t(dst_size.y),
                     tvg::ColorSpace::ABGR8888S) == tvg::Result::Success)
  {
    const tvg::Matrix transform = {scale, 0.0f, offset.x, 0.0f, scale, offset.y, 0.0f, 0.0f, 1.0f};
    picture->transform(transform);

    if (canvas->add(picture) == tvg::Result::Success) {
      success = canvas->draw(true) == tvg::Result::Success &&
                canvas->sync() == tvg::Result::Success;
    }
    else {
      tvg::Paint::rel(picture);
    }
  }
  else {
    tvg::Paint::rel(picture);
  }

  delete canvas;
  return success;
}

}  // namespace blender
