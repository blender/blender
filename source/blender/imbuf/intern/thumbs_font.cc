/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup imbuf
 */

#include "BLI_hash_md5.hh"

#include "IMB_imbuf.hh"
#include "IMB_imbuf_types.hh"

#include "IMB_thumbs.hh" /* own include. */

/* XXX, bad level call */
#include "../../blenfont/BLF_api.hh"

namespace blender {

/* Only change if we need to update the previews in the on-disk cache. */
#define FONT_THUMB_VERSION "1.0.1"

ImBuf *IMB_thumb_load_font(const char *filepath, uint x, uint y)
{
  ImBuf *ibuf = IMB_allocImBuf(x, y, ImBufFlags::ByteData | ImBufFlags::Metadata);

  /* fill with white and zero alpha */
  const float col[4] = {1.0f, 1.0f, 1.0f, 0.0f};
  IMB_rectfill(ibuf, col);

  if (!BLF_thumb_preview(filepath, ibuf->byte_data_for_write(), ibuf->x, ibuf->y, ibuf->channels))
  {
    IMB_freeImBuf(ibuf);
    ibuf = nullptr;
  }

  return ibuf;
}

bool IMB_thumb_load_font_get_hash(char *r_hash)
{
  uchar digest[16];
  BLI_hash_md5_buffer(FONT_THUMB_VERSION, sizeof(FONT_THUMB_VERSION), digest);
  r_hash[0] = '\0';
  BLI_hash_md5_to_hexdigest(digest, r_hash);

  return true;
}

ImBuf *IMB_font_preview(const char *filepath,
                        uint width,
                        const float color[4],
                        const char *sample_text)
{
  /* The built-in font is always loaded, other fonts are loaded while in use. */
  const bool is_builtin = (filepath[0] == '<');
  const int font_id = is_builtin ? BLF_load_default() : BLF_load(filepath);
  if (font_id == -1) {
    return nullptr;
  }
  const char default_sample[] = "ABCDabefg&0123";
  const char *sample = sample_text ? sample_text : default_sample;

  BLFStyle style;
  style.fontid = font_id;
  style.size = 50.0f;
  float name_w;
  float name_h;
  BLF_width_and_height(style, sample, &name_w, &name_h);
  ImBuf *ibuf = nullptr;
  /* Unlikely but possible when none of the glyphs can be drawn, see: #167687. */
  if (name_w > 0.0f && name_h > 0.0f) {
    const float scale = float(width) / name_w * 0.98f;
    style.size = scale * 50.0f;
    name_w *= scale;
    name_h *= scale;

    const int height = int(name_h * 1.8f);
    ibuf = IMB_allocImBuf(width, height, ImBufFlags::ByteData);
    /* Fill with white and zero alpha. */
    const float col[4] = {1.0f, 1.0f, 1.0f, 0.0f};
    IMB_rectfill(ibuf, col);

    BLFBuffer buffer;
    buffer.byte_data = ibuf->byte_data_for_write();
    buffer.size = int2(width, height);

    BLFDrawParams params;
    params.position = float3(0.0f, height * 0.3f, 0.0f);
    params.color = float4(color);
    BLF_draw_buffer(style, params, buffer, sample);
  }

  BLF_unload(font_id);

  return ibuf;
}

}  // namespace blender
