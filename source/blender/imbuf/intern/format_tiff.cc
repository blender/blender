/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup imbuf
 */

#include "oiio/openimageio_support.hh"

#include "IMB_colormanagement.hh"
#include "IMB_filetype.hh"
#include "IMB_imbuf_types.hh"

namespace blender {

const char *imb_file_extensions_tiff[] = {".tif", ".tiff", ".tx", nullptr};

OIIO_NAMESPACE_USING
using namespace blender::imbuf;

bool imb_is_a_tiff(const uchar *mem, size_t size)
{
  return imb_oiio_check(mem, size, "tif");
}

ImBuf *imb_load_tiff(const uchar *mem,
                     size_t size,
                     ImBufFlags flags,
                     ImFileColorSpace &r_colorspace)
{
  ImageSpec config, spec;
  config.attribute("oiio:UnassociatedAlpha", 1);

  ReadContext ctx{mem, size, "tif", IMB_FTYPE_TIF, flags};

  ImBuf *ibuf = imb_oiio_read(ctx, config, r_colorspace, spec);
  if (ibuf) {
    if (flag_is_set(flags, ImBufFlags::AlphaDetect)) {
      /* Gray-scale + alpha requires declared alpha, unspecified extra samples load as straight. */
      const bool has_alpha = (spec.nchannels == 4) ||
                             (spec.nchannels == 2 && spec.alpha_channel != -1);
      if (has_alpha && spec.format == TypeDesc::UINT16 &&
          !spec.get_int_attribute("oiio:UnassociatedAlpha"))
      {
        ibuf->flags |= ImBufFlags::AlphaPremul;
      }
    }
  }

  /* All TIFFs should be in default byte colorspace. */
  r_colorspace.is_hdr_float = false;

  return ibuf;
}

static std::tuple<WriteContext, ImageSpec> prepare_save_tiff(ImBuf *ibuf, ImBufFlags flags)
{
  const bool is_16bit = ((ibuf->foptions.flag & TIF_16BIT) && ibuf->float_data());
  const int file_channels = ibuf->color_mode_channels_get();
  const TypeDesc data_format = is_16bit ? TypeDesc::UINT16 : TypeDesc::UINT8;

  WriteContext ctx = imb_create_write_context("tif", ibuf, flags, is_16bit);
  ImageSpec file_spec = imb_create_write_spec(ctx, file_channels, data_format);

  if (is_16bit && ELEM(file_channels, 2, 4)) {
    file_spec.attribute("oiio:UnassociatedAlpha", 0);
  }
  else {
    file_spec.attribute("oiio:UnassociatedAlpha", 1);
  }

  if (ibuf->foptions.flag & TIF_COMPRESS_DEFLATE) {
    file_spec.attribute("compression", "zip");
  }
  else if (ibuf->foptions.flag & TIF_COMPRESS_LZW) {
    file_spec.attribute("compression", "lzw");
  }
  else if (ibuf->foptions.flag & TIF_COMPRESS_PACKBITS) {
    file_spec.attribute("compression", "packbits");
  }
  else if (ibuf->foptions.flag & TIF_COMPRESS_NONE) {
    file_spec.attribute("compression", "none");
  }

  return {ctx, file_spec};
}

bool imb_save_tiff(ImBuf *ibuf, const char *filepath, ImBufFlags flags)
{
  const auto [ctx, file_spec] = prepare_save_tiff(ibuf, flags);
  return imb_oiio_write(ctx, filepath, file_spec);
}

Vector<uint8_t> imb_save_buffer_tiff(ImBuf *ibuf, ImBufFlags flags)
{
  const auto [ctx, file_spec] = prepare_save_tiff(ibuf, flags);
  return imb_oiio_write_buffer(ctx, file_spec);
}

}  // namespace blender
