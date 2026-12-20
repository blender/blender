/* SPDX-FileCopyrightText: 2006 Peter Schlaile.
 * SPDX-FileCopyrightText: 2023-2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup imbuf
 */

#include "movie_write.hh"

#include "BLI_string_ref.hh"

#include "DNA_camera_types.h"
#include "DNA_object_types.h"
#include "DNA_scene_types.h"

#include "MOV_write.hh"

#include "BKE_image_metadata.hh"
#include "BKE_report.hh"
#include "BKE_scene.hh"

#ifdef WITH_FFMPEG
#  include <cstdio>
#  include <cstring>

#  include "MEM_guardedalloc.h"

#  include "BLI_fileops.hh"
#  include "BLI_math_base.hh"
#  include "BLI_math_base_c.hh"
#  include "BLI_math_color_c.hh"
#  include "BLI_path_utils.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"
#  include "BLI_task.hh"
#  include "BLI_utildefines.hh"

#  include "BKE_blender_project.hh"
#  include "BKE_image.hh"
#  include "BKE_main.hh"
#  include "BKE_path_templates.hh"

#  include "IMB_imbuf.hh"

#  include "MOV_enums.hh"
#  include "MOV_util.hh"

#  include "IMB_colormanagement.hh"

#  include "CLG_log.h"

#  include "ffmpeg_swscale.hh"
#  include "movie_util.hh"
#endif

namespace blender {

#ifdef WITH_FFMPEG
static CLG_LogRef LOG = {"video.write"};
static constexpr int64_t ffmpeg_autosplit_size = 2'000'000'000;

static void ffmpeg_dict_set_int(AVDictionary **dict, const char *key, int value)
{
  av_dict_set_int(dict, key, value, 0);
}

static bool ffmpeg_movie_close(MovieWriter *context);
static bool ffmpeg_filepath_get(MovieWriter *context,
                                char filepath[FILE_MAX],
                                const Scene *scene,
                                const bke::BlenderProject *project,
                                const RenderData *rd,
                                bool preview,
                                const char *suffix,
                                ReportList *reports);

static AVFrame *alloc_sw_frame(AVPixelFormat pix_fmt, const int width, const int height)
{
  AVFrame *f = av_frame_alloc();
  if (f == nullptr) {
    return nullptr;
  }
  const size_t align = ffmpeg_get_buffer_alignment();
  f->format = pix_fmt;
  f->width = width;
  f->height = height;
  if (av_frame_get_buffer(f, align) < 0) {
    av_frame_free(&f);
    return nullptr;
  }
  return f;
}

static AVFrame *alloc_hw_frame(AVBufferRef *hw_frames_ctx)
{
  AVFrame *frame = av_frame_alloc();
  if (frame == nullptr) {
    return nullptr;
  }
  if (av_hwframe_get_buffer(hw_frames_ctx, frame, 0) < 0) {
    av_frame_free(&frame);
    return nullptr;
  }
  return frame;
}

/* Get the correct file extensions for the requested format,
 * first is always desired guess_format parameter */
static const char **get_file_extensions(int format)
{
  switch (format) {
    case FFMPEG_DV: {
      static const char *rv[] = {".dv", nullptr};
      return rv;
    }
    case FFMPEG_MPEG1: {
      static const char *rv[] = {".mpg", ".mpeg", nullptr};
      return rv;
    }
    case FFMPEG_MPEG2: {
      static const char *rv[] = {".dvd", ".vob", ".mpg", ".mpeg", nullptr};
      return rv;
    }
    case FFMPEG_MPEG4: {
      static const char *rv[] = {".mp4", ".mpg", ".mpeg", nullptr};
      return rv;
    }
    case FFMPEG_AVI: {
      static const char *rv[] = {".avi", nullptr};
      return rv;
    }
    case FFMPEG_MOV: {
      static const char *rv[] = {".mov", nullptr};
      return rv;
    }
    case FFMPEG_H264: {
      /* FIXME: avi for now... */
      static const char *rv[] = {".avi", nullptr};
      return rv;
    }

    case FFMPEG_XVID: {
      /* FIXME: avi for now... */
      static const char *rv[] = {".avi", nullptr};
      return rv;
    }
    case FFMPEG_FLV: {
      static const char *rv[] = {".flv", nullptr};
      return rv;
    }
    case FFMPEG_MKV: {
      static const char *rv[] = {".mkv", nullptr};
      return rv;
    }
    case FFMPEG_OGG: {
      static const char *rv[] = {".ogv", ".ogg", nullptr};
      return rv;
    }
    case FFMPEG_WEBM: {
      static const char *rv[] = {".webm", nullptr};
      return rv;
    }
    case FFMPEG_AV1: {
      static const char *rv[] = {".mp4", ".mkv", nullptr};
      return rv;
    }
    default:
      return nullptr;
  }
}

static void add_hdr_mastering_display_metadata(AVCodecParameters *codecpar,
                                               AVCodecContext *c,
                                               const ImageFormatData *imf)
{
  if (c->color_primaries != AVCOL_PRI_BT2020) {
    return;
  }

  /* Get max nits from the view transform. */
  int max_luminance = IMB_colormanagement_view_max_nits(imf->display_settings.display_device,
                                                        imf->view_settings.view_transform);
  if (c->color_trc == AVCOL_TRC_ARIB_STD_B67) {
    /* HLG is max 1000 nits, and also a good guess if not found. */
    max_luminance = (max_luminance == 0) ? 1000 : std::min(max_luminance, 1000);
  }
  else if (c->color_trc == AVCOL_TRC_SMPTEST2084) {
    /* PQ is max 10000 nits. */
    max_luminance = std::min(max_luminance, 10000);
  }

  /* If we don't know anything, don't write metadata. The video player will make some
   * default assumption, often 1000 nits. */
  if (max_luminance == 0) {
    return;
  }

  AVPacketSideData *side_data = av_packet_side_data_new(&codecpar->coded_side_data,
                                                        &codecpar->nb_coded_side_data,
                                                        AV_PKT_DATA_MASTERING_DISPLAY_METADATA,
                                                        sizeof(AVMasteringDisplayMetadata),
                                                        0);
  if (side_data == nullptr) {
    CLOG_ERROR(&LOG, "Failed to attached mastering display metadata to stream");
    return;
  }

  AVMasteringDisplayMetadata *mastering_metadata = reinterpret_cast<AVMasteringDisplayMetadata *>(
      side_data->data);

  /* Rec.2020 primaries and D65 white point. */
  mastering_metadata->has_primaries = 1;
  mastering_metadata->display_primaries[0][0] = av_make_q(34000, 50000);
  mastering_metadata->display_primaries[0][1] = av_make_q(16000, 50000);
  mastering_metadata->display_primaries[1][0] = av_make_q(13250, 50000);
  mastering_metadata->display_primaries[1][1] = av_make_q(34500, 50000);
  mastering_metadata->display_primaries[2][0] = av_make_q(7500, 50000);
  mastering_metadata->display_primaries[2][1] = av_make_q(3000, 50000);

  mastering_metadata->white_point[0] = av_make_q(15635, 50000);
  mastering_metadata->white_point[1] = av_make_q(16450, 50000);

  mastering_metadata->has_luminance = 1;
  mastering_metadata->min_luminance = av_make_q(1, 10000);
  mastering_metadata->max_luminance = av_make_q(max_luminance, 1);
}

/**
 * \brief Add stereoscopic side data metadata if the output is side-by-side or top-bottom.
 *
 * The side data is only added when the scene uses stereoscopic with stereo views and the image
 * format also contains stereo views.
 */
static void add_stereo3d_metadata(AVCodecParameters *codecpar,
                                  const RenderData &render_data,
                                  const ImageFormatData &imf)
{
  if (!BKE_scene_multiview_is_stereo3d(&render_data)) {
    return;
  }
  if (imf.views_format != R_IMF_VIEWS_STEREO_3D) {
    return;
  }
  if (imf.stereo3d_format.display_mode == S3D_DISPLAY_ANAGLYPH) {
    return;
  }
  if (imf.stereo3d_format.display_mode == S3D_DISPLAY_PAGEFLIP) {
    /* Could be supported, but requires metadata to be set for each frame. */
    return;
  }
  AVPacketSideData *side_data = av_packet_side_data_new(&codecpar->coded_side_data,
                                                        &codecpar->nb_coded_side_data,
                                                        AV_PKT_DATA_STEREO3D,
                                                        sizeof(AVStereo3D),
                                                        0);
  if (side_data == nullptr) {
    CLOG_ERROR(&LOG, "Failed to attach stereo3d metadata to stream");
    return;
  }
  AVStereo3D *stereo_3d = reinterpret_cast<AVStereo3D *>(side_data->data);
  AVStereo3DType interlace_type = AV_STEREO3D_LINES;
  switch (imf.stereo3d_format.interlace_type) {
    case S3D_INTERLACE_ROW:
      interlace_type = AV_STEREO3D_LINES;
      break;
    case S3D_INTERLACE_COLUMN:
      interlace_type = AV_STEREO3D_COLUMNS;
      break;
    case S3D_INTERLACE_CHECKERBOARD:
      interlace_type = AV_STEREO3D_CHECKERBOARD;
      break;
    default:
      break;
  }

  switch (imf.stereo3d_format.display_mode) {
    case S3D_DISPLAY_SIDEBYSIDE: {
      stereo_3d->type = AV_STEREO3D_SIDEBYSIDE;
      stereo_3d->view = AV_STEREO3D_VIEW_PACKED;
      const bool is_swapped = bool(imf.stereo3d_format.flag & S3D_SIDEBYSIDE_CROSSEYED);
      if (is_swapped) {
        stereo_3d->flags |= AV_STEREO3D_FLAG_INVERT;
      }
      break;
    }

    case S3D_DISPLAY_TOPBOTTOM: {
      stereo_3d->type = AV_STEREO3D_TOPBOTTOM;
      stereo_3d->view = AV_STEREO3D_VIEW_PACKED;
      break;
    }

    case S3D_DISPLAY_INTERLACE: {
      stereo_3d->type = interlace_type;
      stereo_3d->view = AV_STEREO3D_VIEW_PACKED;
      const bool is_swapped = bool(imf.stereo3d_format.flag & S3D_INTERLACE_SWAP);
      if (is_swapped) {
        stereo_3d->flags |= AV_STEREO3D_FLAG_INVERT;
      }
      break;
    }

    case S3D_DISPLAY_ANAGLYPH:
    case S3D_DISPLAY_PAGEFLIP: {
      BLI_assert_unreachable();
    }
  }
}

static void add_spherical_mapping_metadata(AVCodecParameters *codecpar, const Scene &scene)
{
  if (scene.camera == nullptr) {
    return;
  }
  if (scene.camera->type != OB_CAMERA) {
    return;
  }
  const Camera &camera = *reinterpret_cast<const Camera *>(scene.camera->data);

  /* Only create the side data for full equirectangular cameras. */
  if (camera.type != CAM_PANO) {
    return;
  }
  if (camera.panorama_type != CAM_PANORAMA_EQUIRECTANGULAR) {
    return;
  }
  if (!compare_ff(camera.latitude_min, -M_PI_2, 1e-6) ||
      !compare_ff(camera.latitude_max, M_PI_2, 1e-6) ||
      !compare_ff(camera.longitude_min, -M_PI, 1e-6) ||
      !compare_ff(camera.longitude_max, M_PI, 1e-6))
  {
    return;
  }

  AVPacketSideData *side_data = av_packet_side_data_new(&codecpar->coded_side_data,
                                                        &codecpar->nb_coded_side_data,
                                                        AV_PKT_DATA_SPHERICAL,
                                                        sizeof(AVSphericalMapping),
                                                        0);
  if (side_data == nullptr) {
    CLOG_ERROR(&LOG, "Failed to attach spherical mapping metadata to stream");
    return;
  }
  AVSphericalMapping &spherical = *reinterpret_cast<AVSphericalMapping *>(side_data->data);
  spherical.projection = AV_SPHERICAL_EQUIRECTANGULAR;
}

/* Write a frame to the output file */
static bool write_video_frame(MovieWriter *context, AVFrame *frame, ReportList *reports)
{
  bool success = true;
  AVPacket *packet = av_packet_alloc();
  if (packet == nullptr) {
    BKE_report(reports, RPT_ERROR, "Could not allocate video packet");
    return false;
  }

  AVCodecContext *c = context->video_codec;

  frame->pts = context->video_time;
  context->video_time++;

  char error_str[AV_ERROR_MAX_STRING_SIZE];
  int ret = avcodec_send_frame(c, frame);
  if (ret < 0) {
    /* Can't send frame to encoder. This shouldn't happen. */
    av_make_error_string(error_str, AV_ERROR_MAX_STRING_SIZE, ret);
    CLOG_ERROR(&LOG, "Can't send video frame: %s", error_str);
    success = false;
  }

  while (ret >= 0) {
    ret = avcodec_receive_packet(c, packet);

    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
      /* No more packets available. */
      break;
    }
    if (ret < 0) {
      av_make_error_string(error_str, AV_ERROR_MAX_STRING_SIZE, ret);
      CLOG_ERROR(&LOG, "Error encoding frame: %s", error_str);
      success = false;
      break;
    }

    packet->stream_index = context->video_stream->index;
    av_packet_rescale_ts(packet, c->time_base, context->video_stream->time_base);

    ret = av_interleaved_write_frame(context->outfile, packet);
    if (ret < 0) {
      success = false;
      break;
    }
  }

  if (!success) {
    av_make_error_string(error_str, AV_ERROR_MAX_STRING_SIZE, ret);
    BKE_reportf(reports, RPT_ERROR, "Error writing video frame: %s", error_str);
    CLOG_INFO(&LOG, "ffmpeg: error writing video frame: %s", error_str);
  }

  av_packet_free(&packet);

  return success;
}

/* Allocate new ImBuf of the size of the given input which only contains float buffer with pixels
 * from the input.
 *
 * For the float image buffers it is similar to IMB_dupImBuf() but it ensures that the byte buffer
 * is not allocated.
 *
 * For the byte image buffers it is similar to IMB_dupImBuf() followed by IMB_float_from_byte(),
 * but without temporary allocation, and result containing only single float buffer.
 *
 * No color space conversion is performed. The result float buffer might be in a non-linear space
 * denoted by the float_buffer.colorspace. */
static ImBuf *alloc_imbuf_for_colorspace_transform(const ImBuf *input_ibuf)
{
  if (!input_ibuf) {
    return nullptr;
  }

  /* Allocate new image buffer without float buffer just yet.
   * This allows to properly initialize the number of channels used in the buffer. */
  /* TODO(sergey): Make it a reusable function.
   * This is a common pattern used in few areas with the goal to bypass the hardcoded number of
   * channels used by IMB_allocImBuf(). */
  ImBuf *result_ibuf = IMB_allocImBuf(input_ibuf->x, input_ibuf->y, ImBufFlags::Zero);
  result_ibuf->color_mode = input_ibuf->color_mode;
  result_ibuf->channels = input_ibuf->float_data() ? input_ibuf->channels : 4;

  /* Transfer flags related to color space conversion from the original image buffer. */
  result_ibuf->flags |= (input_ibuf->flags & ImBufFlags::AlphaChannelPacked);

  if (input_ibuf->float_data()) {
    /* Simple case: copy pixels from the source image as-is, without any conversion.
     * The result has the same colorspace as the input. */
    result_ibuf->float_buffer = input_ibuf->float_buffer;
  }
  else {
    /* Convert byte buffer to float buffer. */
    /* Allocate float buffer with the proper number of channels. */
    const size_t num_pixels = IMB_get_pixel_count(input_ibuf);
    float *buffer = MEM_new_array_uninitialized<float>(num_pixels * result_ibuf->channels,
                                                       "movie hdr image");
    result_ibuf->assign_float_data(buffer);
    IMB_buffer_float_from_byte(result_ibuf->float_data_for_write(),
                               input_ibuf->byte_data(),
                               input_ibuf->x,
                               input_ibuf->y,
                               result_ibuf->x,
                               input_ibuf->x);
  }

  return result_ibuf;
}

/* Convert interleaved RGBA floats to planar GBRA/GBR and flip vertically, since swscale does not
 * support packed RGBA float input. Only preserve and un-premultiply alpha when needed. */
static void float_interleaved_to_planar(const ImBuf *image, AVFrame *frame)
{
  const bool use_alpha = frame->format == AV_PIX_FMT_GBRAPF32LE;
  const size_t linesize = frame->linesize[0];
  BLI_assert(ELEM(frame->format, AV_PIX_FMT_GBRPF32LE, AV_PIX_FMT_GBRAPF32LE));
  BLI_assert(frame->linesize[1] == linesize && frame->linesize[2] == linesize &&
             (!use_alpha || frame->linesize[3] == linesize));
  const float *pixels = image->float_data();
  threading::parallel_for(IndexRange(frame->height), 64, [&](const IndexRange y_range) {
    for (const int64_t y : y_range) {
      const size_t dst_offset = linesize * (frame->height - y - 1);
      float *dst_g = reinterpret_cast<float *>(frame->data[0] + dst_offset);
      float *dst_b = reinterpret_cast<float *>(frame->data[1] + dst_offset);
      float *dst_r = reinterpret_cast<float *>(frame->data[2] + dst_offset);
      const float *src = pixels + int64_t(image->x) * y * 4;

      if (use_alpha) {
        float *dst_a = reinterpret_cast<float *>(frame->data[3] + dst_offset);
        for (int x = 0; x < frame->width; x++) {
          float tmp[4];
          premul_to_straight_v4_v4(tmp, src);
          *dst_r++ = tmp[0];
          *dst_g++ = tmp[1];
          *dst_b++ = tmp[2];
          *dst_a++ = tmp[3];
          src += 4;
        }
      }
      else {
        for (int x = 0; x < frame->width; x++) {
          *dst_r++ = src[0];
          *dst_g++ = src[1];
          *dst_b++ = src[2];
          src += 4;
        }
      }
    }
  });
}

/* read and encode a frame of video from the buffer */
static AVFrame *generate_video_frame(MovieWriter *context, const ImBuf *input_ibuf)
{
  /* Use float input if needed. */
  const bool use_float =
      context->img_convert_frame != nullptr &&
      !(context->img_convert_frame->format == AV_PIX_FMT_RGBA &&
        ELEM(context->img_convert_frame->colorspace, AVCOL_SPC_RGB, AVCOL_SPC_UNSPECIFIED));

  const ImBuf *image = (use_float && input_ibuf->float_data() == nullptr) ?
                           alloc_imbuf_for_colorspace_transform(input_ibuf) :
                           input_ibuf;

  const uint8_t *pixels = image->byte_data();
  const float *pixels_fl = image->float_data();

  if ((!use_float && (pixels == nullptr)) || (use_float && (pixels_fl == nullptr))) {
    if (image != input_ibuf) {
      IMB_freeImBuf(const_cast<ImBuf *>(image));
    }
    return nullptr;
  }

  AVCodecParameters *codec = context->video_stream->codecpar;
  const int height = codec->height;

  AVFrame *rgb_sw_frame;
  if (context->img_convert_frame != nullptr) {
    /* Pixel format conversion is needed. */
    rgb_sw_frame = context->img_convert_frame;
  }
  else {
    /* The output pixel format is Blender's internal pixel format. */
    rgb_sw_frame = context->current_sw_frame;
  }

  /* Ensure frame is writable when filling it. Byte input for swscale is borrowed directly
   * from the ImBuf below. */
  if (use_float || context->img_convert_frame == nullptr) {
    av_frame_make_writable(rgb_sw_frame);
  }

  if (use_float) {
    float_interleaved_to_planar(image, rgb_sw_frame);
  }
  else if (context->img_convert_frame == nullptr) {
    /* Byte image: flip the image vertically. */
    const size_t linesize_dst = rgb_sw_frame->linesize[0];
    const size_t linesize_src = rgb_sw_frame->width * 4;
    for (int y = 0; y < height; y++) {
      uint8_t *target = rgb_sw_frame->data[0] + linesize_dst * (height - y - 1);
      const uint8_t *src = pixels + linesize_src * y;

      /* NOTE: this is endianness-sensitive. */
      /* The target buffer is always expected to contain little-endian RGBA values. */
      memcpy(target, src, linesize_src);
    }
  }

  /* Convert to the output pixel format, if it's different that Blender's internal one. */
  if (context->img_convert_frame != nullptr) {
    BLI_assert(context->sws_ctx != nullptr);
    /* Ensure the frame we are scaling to is writable as well. */
    av_frame_make_writable(context->current_sw_frame);

    uint8_t *rgb_data = rgb_sw_frame->data[0];
    const int rgb_linesize = rgb_sw_frame->linesize[0];
    if (!use_float) {
      /* Convert directly from the ImBuf, flipping vertically via negative source stride.
       * The borrowed pixels are only used during this conversion. */
      const int linesize_src = image->x * 4;
      rgb_sw_frame->data[0] = const_cast<uint8_t *>(pixels) + size_t(height - 1) * linesize_src;
      rgb_sw_frame->linesize[0] = -linesize_src;
    }
    sws_scale_frame(context->sws_ctx, context->current_sw_frame, rgb_sw_frame);
    rgb_sw_frame->data[0] = rgb_data;
    rgb_sw_frame->linesize[0] = rgb_linesize;
  }

  /* Transfer data to the encoding device if needed. */
  if (context->current_hw_frame) {
    /* Note: get a new frame; the encoder might still reference the previous frame (e.g. for
     * B-frame reasons). */
    av_frame_unref(context->current_hw_frame);
    int err = av_hwframe_get_buffer(
        context->video_codec->hw_frames_ctx, context->current_hw_frame, 0);
    if (err >= 0) {
      err = av_hwframe_transfer_data(context->current_hw_frame, context->current_sw_frame, 0);
    }
    if (err < 0) {
      char error_str[AV_ERROR_MAX_STRING_SIZE];
      av_make_error_string(error_str, AV_ERROR_MAX_STRING_SIZE, err);
      CLOG_ERROR(&LOG, "ffmpeg: couldn't prepare frame on the encoding device: %s", error_str);
      if (image != input_ibuf) {
        IMB_freeImBuf(const_cast<ImBuf *>(image));
      }
      return nullptr;
    }
    if (image != input_ibuf) {
      IMB_freeImBuf(const_cast<ImBuf *>(image));
    }
    return context->current_hw_frame;
  }

  if (image != input_ibuf) {
    IMB_freeImBuf(const_cast<ImBuf *>(image));
  }

  return context->current_sw_frame;
}

static AVRational calc_time_base(uint den, double num, AVCodecID codec_id)
{
  /* Convert the input 'num' to an integer. Simply shift the decimal places until we get an integer
   * (within a floating point error range).
   * For example if we have `den = 3` and `num = 0.1` then the fps is: `den/num = 30` fps.
   * When converting this to a FFMPEG time base, we want num to be an integer.
   * So we simply move the decimal places of both numbers. i.e. `den = 30`, `num = 1`. */
  float eps = FLT_EPSILON;
  const uint DENUM_MAX = (codec_id == AV_CODEC_ID_MPEG4) ? (1UL << 16) - 1 : (1UL << 31) - 1;

  /* Calculate the precision of the initial floating point number. */
  if (num > 1.0) {
    const uint num_integer_bits = log2_floor_u(uint(num));

    /* Formula for calculating the epsilon value: (power of two range) / (pow mantissa bits)
     * For example, a float has 23 mantissa bits and the float value 3.5f as a pow2 range of
     * (4-2=2):
     * (2) / pow2(23) = floating point precision for 3.5f
     */
    eps = float(1 << num_integer_bits) * FLT_EPSILON;
  }

  /* Calculate how many decimal shifts we can do until we run out of precision. */
  const int max_num_shift = fabsf(log10f(eps));
  /* Calculate how many times we can shift the denominator. */
  const int max_den_shift = log10f(DENUM_MAX) - log10f(den);
  const int max_iter = min_ii(max_num_shift, max_den_shift);

  for (int i = 0; i < max_iter && fabs(num - round(num)) > eps; i++) {
    /* Increase the number and denominator until both are integers. */
    num *= 10;
    den *= 10;
    eps *= 10;
  }

  AVRational time_base;
  time_base.den = den;
  time_base.num = int(num);

  return time_base;
}

static const AVCodec *get_av1_encoder(MovieWriter *context,
                                      const ImageFormatData *imf,
                                      AVDictionary **opts)
{
  /* We bundle two AV1 encoders:
   * - `libaom-av1`: fully featured, produces smaller files, much slower.
   * - `libsvtav1`: much faster to encode, can't do 4:4:4 or 12 bit.
   *
   * We prefer `libsvtav1`, since `libaom-av1` is just very slow, and
   * also has "keyframes are worse quality" issues like #103849 on some content.
   */
  /* Lossless output uses 4:4:4, which requires libaom just like 12-bit output. */
  const bool requires_libaom = imf->depth == R_IMF_CHAN_DEPTH_12 ||
                               context->ffmpeg_crf == FFM_CRF_LOSSLESS;
  const char *encoder_name = requires_libaom ? "libaom-av1" : "libsvtav1";
  const AVCodec *codec = avcodec_find_encoder_by_name(encoder_name);

  /* Custom/system FFmpeg builds may omit SVT. Keep the generic fallback for ordinary output,
   * but do not fallback to encoder that lacks 12-bit or 4:4:4 support. */
  if (!codec && !requires_libaom) {
    codec = avcodec_find_encoder(AV_CODEC_ID_AV1);
  }

  /* Apply AV1 encoder specific settings. */
  if (codec) {
    if (STREQ(codec->name, "libsvtav1")) {
      /* Tune for perceptual visual quality instead of PSNR. */
      av_dict_set(opts, "svtav1-params", "tune=0", 0);
      /* Set preset value based on ffmpeg_preset.
       * Must check `context->ffmpeg_preset` again in case this encoder was selected due to the
       * absence of another. */
      switch (context->ffmpeg_preset) {
        case FFM_PRESET_REALTIME:
          ffmpeg_dict_set_int(opts, "preset", 8);
          break;
        case FFM_PRESET_BEST:
          ffmpeg_dict_set_int(opts, "preset", 3);
          break;
        case FFM_PRESET_GOOD:
        default:
          ffmpeg_dict_set_int(opts, "preset", 5);
          break;
      }
    }
    else if (STREQ(codec->name, "libaom-av1")) {
      /* Use structural similarity tuning for general visual quality. */
      av_dict_set(opts, "tune", "ssim", 0);
      /* Turn on auto-tiling and row threading. */
      av_dict_set(opts, "aom-params", "auto-tiles=1", 0);
      ffmpeg_dict_set_int(opts, "row-mt", 1);
      /* libaom-av1 uses "cpu-used" instead of "preset" for defining compression quality.
       * This value is in a range from 0-8. 0 and 8 are extremes, but we will allow 8.
       * Must check context->ffmpeg_preset again in case this encoder was selected due to the
       * absence of another. */
      switch (context->ffmpeg_preset) {
        case FFM_PRESET_REALTIME:
          ffmpeg_dict_set_int(opts, "cpu-used", 8);
          break;
        case FFM_PRESET_BEST:
          ffmpeg_dict_set_int(opts, "cpu-used", 4);
          break;
        case FFM_PRESET_GOOD:
        default:
          ffmpeg_dict_set_int(opts, "cpu-used", 6);
          break;
      }
    }
  }

  return codec;
}

/* Match the H.264 quality presets so they produce approximately the same PSNR/VMAF quality. */
static int remap_crf_to_libaom_crf(int crf)
{
  switch (crf) {
    case FFM_CRF_PERC_LOSSLESS:
      return 15;
    case FFM_CRF_HIGH:
      return 21;
    case FFM_CRF_MEDIUM:
      return 27;
    case FFM_CRF_LOW:
      return 33;
    case FFM_CRF_VERYLOW:
      return 38;
    case FFM_CRF_LOWEST:
      return 44;
    default:
      return crf;
  }
}

static int remap_crf_to_svt_crf(int crf)
{
  switch (crf) {
    case FFM_CRF_PERC_LOSSLESS:
      return 17;
    case FFM_CRF_HIGH:
      return 25;
    case FFM_CRF_MEDIUM:
      return 31;
    case FFM_CRF_LOW:
      return 36;
    case FFM_CRF_VERYLOW:
      return 42;
    case FFM_CRF_LOWEST:
      return 49;
    default:
      return crf;
  }
}

static const AVCodec *get_prores_encoder(const ImageFormatData *imf, int rectx, int recty)
{
  /* The prores_aw encoder currently (April 2025) has issues when encoding alpha with high
   * resolution but is faster in most cases for similar quality. Use it instead of prores_ks
   * if possible. (Upstream issue https://trac.ffmpeg.org/ticket/11536) */
  if (imf->color_mode == ImColorMode::RGBA) {
    if ((size_t(rectx) * size_t(recty)) > (3840 * 2160)) {
      return avcodec_find_encoder_by_name("prores_ks");
    }
  }
  return avcodec_find_encoder_by_name("prores_aw");
}

static void set_quality_rate_options(const MovieWriter *context,
                                     const AVCodecID codec_id,
                                     const FFMpegCodecData *ffcodecdata,
                                     const ImageFormatData *imf,
                                     AVDictionary **opts)
{
  AVCodecContext *c = context->video_codec;

  /* Handle constant bit rate (CBR) case. */
  if (!MOV_codec_supports_crf(codec_id) || context->ffmpeg_crf < 0) {
    c->bit_rate = context->ffmpeg_video_bitrate * 1000;
    c->rc_max_rate = ffcodecdata->rc_max_rate * 1000;
    c->rc_min_rate = ffcodecdata->rc_min_rate * 1000;
    c->rc_buffer_size = ffcodecdata->rc_buffer_size * 1024;
    return;
  }

  /* For VP9 bit rate must be set to zero to get CRF mode, just set it to zero for all codecs:
   * https://trac.ffmpeg.org/wiki/Encode/VP9 */
  c->bit_rate = 0;

  const bool is_10_bpp = imf->depth == R_IMF_CHAN_DEPTH_10;
  const bool av1_libsvtav1 = codec_id == AV_CODEC_ID_AV1 && STREQ(c->codec->name, "libsvtav1");
  const bool av1_libaom = codec_id == AV_CODEC_ID_AV1 && STREQ(c->codec->name, "libaom-av1");

  /* Handle "lossless" case. */
  if (context->ffmpeg_crf == FFM_CRF_LOSSLESS) {
    if (codec_id == AV_CODEC_ID_VP9) {
      /* VP9 needs "lossless": https://trac.ffmpeg.org/wiki/Encode/VP9#LosslessVP9 */
      ffmpeg_dict_set_int(opts, "lossless", 1);
    }
    else if (codec_id == AV_CODEC_ID_H264 && is_10_bpp) {
      /* 10bpp H264 needs "qp": https://trac.ffmpeg.org/wiki/Encode/H.264#a1.ChooseaCRFvalue */
      ffmpeg_dict_set_int(opts, "qp", 0);
    }
    else if (codec_id == AV_CODEC_ID_H265) {
      /* H.265 needs "lossless" in private params; also make it much less verbose. */
      av_dict_set(opts, "x265-params", "log-level=1:lossless=1", 0);
    }
    else if (av1_libsvtav1) {
      /* AV1 in some encoders needs qp=0 for lossless. */
      ffmpeg_dict_set_int(opts, "qp", 0);
    }
    else {
      /* For others crf=0 means lossless. */
      ffmpeg_dict_set_int(opts, "crf", 0);
    }
    return;
  }

  /* Handle CRF setting cases. */
  int crf = context->ffmpeg_crf;
  if (!context->custom_crf) {
    if (av1_libaom) {
      crf = remap_crf_to_libaom_crf(crf);
    }
    else if (av1_libsvtav1) {
      crf = remap_crf_to_svt_crf(crf);
    }
  }

  if (codec_id == AV_CODEC_ID_H265) {
    /* Make H.265 much less verbose. */
    av_dict_set(opts, "x265-params", "log-level=1", 0);
  }

  ffmpeg_dict_set_int(opts, "crf", crf);
}

/* If we leave max bitrate at default, NVENC chooses some sort of internal cap,
 * which can limit practically achievable quality (e.g. making hardware encode
 * be much worse quality than software).
 *
 * We could just set a "very high" max bitrate, but that raises the decoding device
 * "supported level" requirement, and thus might make the video non decodable somewhere.
 * https://docs.nvidia.com/video-technologies/video-codec-sdk/13.1/nvenc-video-encoder-api-prog-guide/index.html#rate-control
 *
 * So, we pick the max bitrate that still fits within the regular level of the resolution /
 * frame rate that we are rendering at. */
static int64_t nvenc_quality_max_rate(const AVCodecContext *c,
                                      const AVCodecID codec_id,
                                      const AVPixelFormat sw_format,
                                      AVDictionary **opts)
{
  struct LevelLimit {
    int64_t picture_size;
    int64_t sample_rate;
    int64_t bit_rate;
  };
  const double fps = av_q2d(av_inv_q(c->time_base));
  if (codec_id == AV_CODEC_ID_H264) {
    /* H.264 uses 16x16 macroblocks. The table stores High profile's VCL bitrate limits (1250).
     * Match the profiles selected by ffmpeg, where NV12 defaults to Main (factor 1000),
     * while P010 forces High 10 (factor 3000). Level limits:
     * https://github.com/FFmpeg/FFmpeg/blob/n9.0.2/libavcodec/h264_levels.c */
    static constexpr LevelLimit limits[] = {
        /* 1.0 */ {99, 1485, 80'000},
        /* 1.1 */ {396, 3000, 240'000},
        /* 1.2 */ {396, 6000, 480'000},
        /* 1.3 */ {396, 11880, 960'000},
        /* 2.0 */ {396, 11880, 2'500'000},
        /* 2.1 */ {792, 19800, 5'000'000},
        /* 2.2 */ {1620, 20250, 5'000'000},
        /* 3.0 */ {1620, 40500, 12'500'000},
        /* 3.1 */ {3600, 108000, 17'500'000},
        /* 3.2 */ {5120, 216000, 25'000'000},
        /* 4.0 */ {8192, 245760, 25'000'000},
        /* 4.1 */ {8192, 245760, 62'500'000},
        /* 4.2 */ {8704, 522240, 62'500'000},
        /* 5.0 */ {22080, 589824, 168'750'000},
        /* 5.1 */ {36864, 983040, 300'000'000},
        /* 5.2 */ {36864, 2073600, 300'000'000},
        /* 6.0 */ {139264, 4177920, 300'000'000},
        /* 6.1 */ {139264, 8355840, 600'000'000},
        /* 6.2 */ {139264, 16711680, 1'000'000'000},
    };
    const int bit_rate_factor = sw_format == AV_PIX_FMT_P010 ? 3000 : 1000;
    const int64_t width = (int64_t(c->width) + 15) / 16;
    const int64_t height = (int64_t(c->height) + 15) / 16;
    const int64_t picture_size = width * height;
    for (const LevelLimit &limit : limits) {
      if (picture_size <= limit.picture_size && picture_size * fps <= limit.sample_rate &&
          width * width <= 8 * limit.picture_size && height * height <= 8 * limit.picture_size)
      {
        return limit.bit_rate * bit_rate_factor / 1250;
      }
    }
    return limits[ARRAY_SIZE(limits) - 1].bit_rate * bit_rate_factor / 1250;
  }

  if (codec_id == AV_CODEC_ID_H265) {
    /* H.265 uses luma samples and High tier where available (level 4 and above).
     * Level limits:
     * https://github.com/FFmpeg/FFmpeg/blob/n9.0.2/libavcodec/h265_profile_level.c */
    static constexpr LevelLimit limits[] = {
        /* 1.0 */ {36864, 552960, 128'000},
        /* 2.0 */ {122880, 3686400, 1'500'000},
        /* 2.1 */ {245760, 7372800, 3'000'000},
        /* 3.0 */ {552960, 16588800, 6'000'000},
        /* 3.1 */ {983040, 33177600, 10'000'000},
        /* 4.0 */ {2228224, 66846720, 30'000'000},
        /* 4.1 */ {2228224, 133693440, 50'000'000},
        /* 5.0 */ {8912896, 267386880, 100'000'000},
        /* 5.1 */ {8912896, 534773760, 160'000'000},
        /* 5.2 */ {8912896, 1069547520, 240'000'000},
        /* 6.0 */ {35651584, 1069547520, 240'000'000},
        /* 6.1 */ {35651584, 2139095040, 480'000'000},
        /* 6.2 */ {35651584, 4278190080LL, 800'000'000},
    };
    const int64_t width = c->width;
    const int64_t height = c->height;
    const int64_t picture_size = width * height;
    int64_t max_rate = limits[ARRAY_SIZE(limits) - 1].bit_rate;
    for (const LevelLimit &limit : limits) {
      if (picture_size <= limit.picture_size && picture_size * fps <= limit.sample_rate &&
          width * width <= 8 * limit.picture_size && height * height <= 8 * limit.picture_size)
      {
        max_rate = limit.bit_rate;
        break;
      }
    }
    av_dict_set(opts, "tier", max_rate >= 30'000'000 ? "high" : "main", 0);
    return max_rate;
  }

  if (codec_id == AV_CODEC_ID_AV1) {
    /* AV1 uses luma samples, separate width/height limits, and High tier from level 4.
     * Level limits:
     * https://github.com/FFmpeg/FFmpeg/blob/n9.0.2/libavcodec/av1_levels.c
     * NVENC's AV1 tier option uses 0/1 rather than main/high:
     * https://github.com/FFmpeg/FFmpeg/blob/n9.0.2/libavcodec/nvenc_av1.c */
    struct AV1LevelLimit {
      int64_t picture_size;
      int max_width;
      int max_height;
      int64_t sample_rate;
      int64_t bit_rate;
    };
    static constexpr AV1LevelLimit limits[] = {
        /* 2.0 */ {147456, 2048, 1152, 4423680, 1'500'000},
        /* 2.1 */ {278784, 2816, 1584, 8363520, 3'000'000},
        /* 3.0 */ {665856, 4352, 2448, 19975680, 6'000'000},
        /* 3.1 */ {1065024, 5504, 3096, 31950720, 10'000'000},
        /* 4.0 */ {2359296, 6144, 3456, 70778880, 30'000'000},
        /* 4.1 */ {2359296, 6144, 3456, 141557760, 50'000'000},
        /* 5.0 */ {8912896, 8192, 4352, 267386880, 100'000'000},
        /* 5.1 */ {8912896, 8192, 4352, 534773760, 160'000'000},
        /* 5.2 */ {8912896, 8192, 4352, 1069547520, 240'000'000},
        /* 6.0 */ {35651584, 16384, 8704, 1069547520, 240'000'000},
        /* 6.1 */ {35651584, 16384, 8704, 2139095040, 480'000'000},
        /* 6.2 */ {35651584, 16384, 8704, 4278190080LL, 800'000'000},
    };
    const int64_t picture_size = int64_t(c->width) * c->height;
    int64_t max_rate = limits[ARRAY_SIZE(limits) - 1].bit_rate;
    for (const AV1LevelLimit &limit : limits) {
      if (picture_size <= limit.picture_size && c->width <= limit.max_width &&
          c->height <= limit.max_height && picture_size * fps <= limit.sample_rate)
      {
        max_rate = limit.bit_rate;
        break;
      }
    }
    ffmpeg_dict_set_int(opts, "tier", max_rate >= 30'000'000 ? 1 : 0);
    return max_rate;
  }

  return 500'000'000;
}

/* Map the quality enum / custom CRF to encoder-specific quality controls. */
static void set_hardware_quality_rate_options(const MovieWriter *context,
                                              const AVCodecID codec_id,
                                              const FFMpegCodecData *ffcodecdata,
                                              const AVPixelFormat sw_format,
                                              AVDictionary **opts)
{
  AVCodecContext *c = context->video_codec;
  const bool is_nvenc = BLI_str_endswith(c->codec->name, "_nvenc");
  const bool is_amf = BLI_str_endswith(c->codec->name, "_amf");
  const bool is_videotoolbox = BLI_str_endswith(c->codec->name, "_videotoolbox");

  if (context->ffmpeg_crf < 0) {
    /* Bit-rate based path. Unsupported minimum bitrate was already checked by
     * #ffmpeg_hw_encode_settings_unsupported_reason. */
    const bool use_cbr = ffcodecdata->rc_min_rate == context->ffmpeg_video_bitrate;
    c->bit_rate = int64_t(context->ffmpeg_video_bitrate) * 1000;
    c->rc_min_rate = int64_t(ffcodecdata->rc_min_rate) * 1000;
    c->rc_max_rate = int64_t(ffcodecdata->rc_max_rate) * 1000;
    c->rc_buffer_size = ffcodecdata->rc_buffer_size * 1024;
    if (is_nvenc) {
      av_dict_set(opts, "rc", use_cbr ? "cbr" : "vbr", 0);
    }
    else if (is_amf) {
      av_dict_set(opts, "rc", use_cbr ? "cbr" : "vbr_peak", 0);
    }
    else if (is_videotoolbox) {
      /* FFmpeg reports unsupported OS/device configurations during encoder initialization. */
      ffmpeg_dict_set_int(opts, "constant_bit_rate", use_cbr);
    }
    return;
  }

  /* Quality & custom CRF use 0..51 input scale (0 implies "lossless"). */
  constexpr int reference_max = 51;
  const int quality = math::clamp(context->ffmpeg_crf, 1, reference_max);
  c->bit_rate = 0;
  c->rc_min_rate = 0;
  c->rc_max_rate = 0;
  c->rc_buffer_size = 0;

  if (is_nvenc) {
    /* NVENC references:
     * https://github.com/FFmpeg/FFmpeg/blob/n8.1/libavcodec/nvenc_h264.c
     * https://github.com/FFmpeg/FFmpeg/blob/n8.1/libavcodec/nvenc_hevc.c
     * https://github.com/FFmpeg/FFmpeg/blob/n8.1/libavcodec/nvenc_av1.c
     * nvenc_setup_rate_control implements CQ with VBR and discards the average bitrate/VBV:
     * https://github.com/FFmpeg/FFmpeg/blob/n8.1/libavcodec/nvenc.c */
    /* Empirical mappings to approximately match software quality. */
    int cq = codec_id == AV_CODEC_ID_AV1 ? int(1.4f * quality - 0.5f) : quality + 2;
    /* Avoid zero CQ (zero means automatic, not highest quality). */
    cq = math::clamp(cq, 1, codec_id == AV_CODEC_ID_AV1 ? 63 : 51);
    av_dict_set(opts, "rc", "vbr", 0);
    ffmpeg_dict_set_int(opts, "cq", cq);
    c->rc_max_rate = nvenc_quality_max_rate(c, codec_id, sw_format, opts);
  }
  else if (is_amf) {
    /* AMF references:
     * https://github.com/FFmpeg/FFmpeg/blob/n9.0.2/libavcodec/amfenc_h264.c
     * https://github.com/FFmpeg/FFmpeg/blob/n9.0.2/libavcodec/amfenc_hevc.c
     * https://github.com/FFmpeg/FFmpeg/blob/n9.0.2/libavcodec/amfenc_av1.c
     *
     * Empirical mappings to approximately match software quality. Use CQP since QVBR
     * seems to not be able to reach high enough quality. */
    int qp = codec_id == AV_CODEC_ID_AV1 ? 6 * quality - 28 : quality + 5;
    const int qp_max = codec_id == AV_CODEC_ID_AV1 ? 255 : 51;
    qp = math::clamp(qp, 1, qp_max);
    av_dict_set(opts, "rc", "cqp", 0);
    ffmpeg_dict_set_int(opts, "qp_i", qp);
    ffmpeg_dict_set_int(opts, "qp_p", qp);
    if (ELEM(codec_id, AV_CODEC_ID_H264, AV_CODEC_ID_AV1)) {
      ffmpeg_dict_set_int(opts, "qp_b", qp);
    }
  }
  else if (is_videotoolbox) {
    /* VideoToolbox uses increasing quality in 0..100 range. The formula for remapping
     * was determined empirically.
     * QSCALE expresses the native quality scale through global_quality / FF_QP2LAMBDA.
     * https://github.com/FFmpeg/FFmpeg/blob/n9.0.2/libavcodec/videotoolboxenc.c */
    const float mapped_quality = codec_id == AV_CODEC_ID_H264 ? 100.0f - 2.0f * quality :
                                                                114.0f - 2.35f * quality;
    const int qscale = math::clamp(int(mapped_quality + 0.5f), 1, 100);
    c->flags |= AV_CODEC_FLAG_QSCALE;
    c->global_quality = qscale * FF_QP2LAMBDA;
  }
}

static void set_colorspace_options(AVCodecContext *c, const ColorSpace *colorspace)
{
  const AVPixFmtDescriptor *pix_fmt_desc = av_pix_fmt_desc_get(c->pix_fmt);
  const bool is_rgb_format = (pix_fmt_desc->flags & AV_PIX_FMT_FLAG_RGB);
  const bool rgb_matrix = false;

  int cicp[4];
  if (colorspace && IMB_colormanagement_space_to_cicp(
                        colorspace, ColorManagedFileOutput::Video, rgb_matrix, cicp))
  {
    /* Note ffmpeg enums are documented to match CICP. */
    c->color_primaries = AVColorPrimaries(cicp[0]);
    c->color_trc = AVColorTransferCharacteristic(cicp[1]);
    c->colorspace = (is_rgb_format) ? AVCOL_SPC_RGB : AVColorSpace(cicp[2]);
    /* CICP 1 means full range, FFmpeg enum is the other way around. */
    c->color_range = (is_rgb_format || cicp[3] == 1) ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
  }
  else if (!is_rgb_format) {
    /* Most colorspaces will have valid CICP values from the above but if not
     * set to unspecified (which most players treat as sRGB) */
    c->color_primaries = AVCOL_PRI_UNSPECIFIED;
    c->color_trc = AVCOL_TRC_UNSPECIFIED;
    c->colorspace = AVCOL_SPC_BT709;
    /* TODO(sergey): Consider making the range an option to cover more use-cases. */
    c->color_range = AVCOL_RANGE_MPEG;
  }
  else {
    /* We don't set anything for pure sRGB writing, for backwards compatibility. */
  }
}

static const AVCodec *find_hardware_encoder(MovieWriter *context,
                                            const AVCodecID codec_id,
                                            const AVPixelFormat sw_format,
                                            const AVCodecHWConfig *&r_config,
                                            const char *&r_fallback_reason)
{
  r_config = nullptr;
  const FFmpegHardwareEncoder encoder = ffmpeg_hw_encoder_find(codec_id, sw_format);
  if (!encoder.codec) {
    CLOG_INFO(&LOG, "ffmpeg: no hardware encoder available, falling back to software");
    r_fallback_reason = "no supported hardware encoder was found";
    return nullptr;
  }
  AVBufferRef *hw_device_ctx = ffmpeg_hw_device_get(encoder.config->device_type);
  context->hw_device_ctx = hw_device_ctx ? av_buffer_ref(hw_device_ctx) : nullptr;
  if (!context->hw_device_ctx) {
    CLOG_ERROR(&LOG, "ffmpeg: couldn't reference encoding device for %s", encoder.codec->name);
    r_fallback_reason = "the encoding device could not be used";
    return nullptr;
  }
  r_config = encoder.config;
  return encoder.codec;
}

enum class VideoEncoderInitResult {
  Success,
  Failed,
  RetrySoftware,
};

static VideoEncoderInitResult init_video_encoder(MovieWriter *context,
                                                 const Scene &scene,
                                                 const ImageFormatData *imf,
                                                 AVCodecID codec_id,
                                                 AVFormatContext *of,
                                                 AVStream *st,
                                                 int rectx,
                                                 int recty,
                                                 const bool use_hw_encoding,
                                                 const char *&r_hw_fallback_reason,
                                                 MutableCStr error)
{
  const AVCodec *codec = nullptr;
  const AVCodecHWConfig *hw_config = nullptr;
  AVDictionary *opts = nullptr;
  const RenderData *rd = &scene.r;
  const AVPixelFormat hw_sw_format = ffmpeg_hw_encode_sw_format(imf->depth);

  /* Release hardware encoder state, so that the caller can retry with software encoding. */
  auto retry_software = [&](const char *reason) {
    r_hw_fallback_reason = reason;
    av_dict_free(&opts);
    avcodec_free_context(&context->video_codec);
    av_buffer_unref(&context->hw_device_ctx);
    return VideoEncoderInitResult::RetrySoftware;
  };

  if (use_hw_encoding && ELEM(codec_id, AV_CODEC_ID_H264, AV_CODEC_ID_H265, AV_CODEC_ID_AV1)) {
    if (const char *reason = ffmpeg_hw_encode_settings_unsupported_reason(
            codec_id,
            context->ffmpeg_crf,
            rd->ffcodecdata.rc_min_rate,
            context->ffmpeg_video_bitrate,
            imf->depth,
            rectx,
            recty))
    {
      CLOG_INFO(&LOG,
                "ffmpeg: hardware encoding not possible (%s); "
                "falling back to software for %dx%d at depth %d",
                reason,
                rectx,
                recty,
                imf->depth);
      r_hw_fallback_reason = reason;
    }
    else {
      codec = find_hardware_encoder(
          context, codec_id, hw_sw_format, hw_config, r_hw_fallback_reason);
    }
  }
  if (!codec) {
    if (codec_id == AV_CODEC_ID_AV1) {
      /* Select and configure the software AV1 encoder for the output format. */
      codec = get_av1_encoder(context, imf, &opts);
    }
    else if (codec_id == AV_CODEC_ID_PRORES) {
      codec = get_prores_encoder(imf, rectx, recty);
    }
    else {
      codec = avcodec_find_encoder(codec_id);
    }
  }
  if (!codec) {
    CLOG_ERROR(&LOG, "Couldn't find valid video codec");
    context->video_codec = nullptr;
    return VideoEncoderInitResult::Failed;
  }

  context->video_codec = avcodec_alloc_context3(codec);
  AVCodecContext *c = context->video_codec;

  /* Get some values from the current render settings */

  c->width = rectx;
  c->height = recty;

  if (context->ffmpeg_type == FFMPEG_DV && rd->frs_sec != 25) {
    /* FIXME: Really bad hack (tm) for NTSC support */
    c->time_base.den = 2997;
    c->time_base.num = 100;
  }
  else if (float(int(rd->frs_sec_base)) == rd->frs_sec_base) {
    c->time_base.den = rd->frs_sec;
    c->time_base.num = int(rd->frs_sec_base);
  }
  else {
    c->time_base = calc_time_base(rd->frs_sec, rd->frs_sec_base, codec_id);
  }

  /* As per the time-base documentation here:
   * https://www.ffmpeg.org/ffmpeg-codecs.html#Codec-Options
   * We want to set the time base to (1 / fps) for fixed frame rate video.
   * If it is not possible, we want to set the time-base numbers to something as
   * small as possible.
   */
  if (c->time_base.num != 1) {
    AVRational new_time_base;
    if (av_reduce(
            &new_time_base.num, &new_time_base.den, c->time_base.num, c->time_base.den, INT_MAX))
    {
      /* Exact reduction was possible. Use the new value. */
      c->time_base = new_time_base;
    }
  }

  st->time_base = c->time_base;

  c->gop_size = context->ffmpeg_gop_size;
  const bool use_max_b_frames = (rd->ffcodecdata.flags & FFMPEG_USE_MAX_B_FRAMES) != 0;
  /* Preserve encoder defaults unless the user explicitly limits B-frames. */
  if (use_max_b_frames) {
    c->max_b_frames = context->ffmpeg_max_b_frames;
  }
  if (hw_config && use_max_b_frames && BLI_str_endswith(codec->name, "_amf") &&
      ELEM(codec_id, AV_CODEC_ID_H264, AV_CODEC_ID_AV1))
  {
    /* AMF uses a "bf" option, rather than max_b_frames.
     * Adaptive mini-GOP takes precedence over this option, so disable it for explicit limits.
     * https://github.com/FFmpeg/FFmpeg/blob/n8.1/libavcodec/amfenc_h264.c
     * https://github.com/FFmpeg/FFmpeg/blob/n8.1/libavcodec/amfenc_av1.c */
    ffmpeg_dict_set_int(&opts, "bf", math::min(context->ffmpeg_max_b_frames, 3));
    ffmpeg_dict_set_int(&opts, "pa_adaptive_mini_gop", 0);
  }

  if (hw_config) {
    set_hardware_quality_rate_options(context, codec_id, &rd->ffcodecdata, hw_sw_format, &opts);
  }
  else {
    set_quality_rate_options(context, codec_id, &rd->ffcodecdata, imf, &opts);
  }

  if (context->ffmpeg_preset) {
    /* 'preset' is used by h.264, 'deadline' is used by WEBM/VP9. I'm not
     * setting those properties conditionally based on the video codec,
     * as the FFmpeg encoder simply ignores unknown settings anyway. */
    char const *preset_name = nullptr;   /* Used by h.264. */
    char const *deadline_name = nullptr; /* Used by WEBM/VP9. */
    switch (context->ffmpeg_preset) {
      case FFM_PRESET_GOOD:
        preset_name = "medium";
        deadline_name = "good";
        break;
      case FFM_PRESET_BEST:
        preset_name = "slower";
        deadline_name = "best";
        break;
      case FFM_PRESET_REALTIME:
        preset_name = "superfast";
        deadline_name = "realtime";
        break;
      default:
        CLOG_WARN(&LOG, "Unknown preset number %i, ignoring.", context->ffmpeg_preset);
    }
    /* NVENC uses p1/p4/p7 for fast/default/best. */
    if (preset_name != nullptr && BLI_str_endswith(codec->name, "_nvenc")) {
      preset_name = "p4";
      deadline_name = nullptr;
      if (context->ffmpeg_preset == FFM_PRESET_BEST) {
        preset_name = "p7";
      }
      else if (context->ffmpeg_preset == FFM_PRESET_REALTIME) {
        preset_name = "p1";
      }
    }
    /* AMF uses speed/balanced/quality. */
    if (preset_name != nullptr && BLI_str_endswith(codec->name, "_amf")) {
      switch (context->ffmpeg_preset) {
        case FFM_PRESET_BEST:
          preset_name = "quality";
          break;
        case FFM_PRESET_REALTIME:
          preset_name = "speed";
          break;
        default:
          preset_name = "balanced";
          break;
      }
      deadline_name = nullptr;
    }
    if (BLI_str_endswith(codec->name, "_videotoolbox")) {
      ffmpeg_dict_set_int(&opts, "prio_speed", context->ffmpeg_preset == FFM_PRESET_REALTIME);
      preset_name = nullptr;
      deadline_name = nullptr;
    }
    /* Software AV1 encoders already set their own preset in #get_av1_encoder. */
    if (preset_name != nullptr && (codec_id != AV_CODEC_ID_AV1 || hw_config)) {
      av_dict_set(&opts, "preset", preset_name, 0);
    }
    if (deadline_name != nullptr) {
      av_dict_set(&opts, "deadline", deadline_name, 0);
    }
  }

  /* Be sure to use the correct pixel format(e.g. RGB, YUV) */

  const enum AVPixelFormat *pix_fmts = ffmpeg_get_pix_fmts(c, codec);
  if (pix_fmts) {
    c->pix_fmt = pix_fmts[0];
  }
  else {
    /* makes HuffYUV happy ... */
    c->pix_fmt = AV_PIX_FMT_YUV422P;
  }

  const bool is_10_bpp = imf->depth == R_IMF_CHAN_DEPTH_10;
  const bool is_12_bpp = imf->depth == R_IMF_CHAN_DEPTH_12;
  const bool is_16_bpp = imf->depth == R_IMF_CHAN_DEPTH_16;

  if (is_10_bpp) {
    c->pix_fmt = AV_PIX_FMT_YUV420P10LE;
  }
  else if (is_12_bpp) {
    c->pix_fmt = AV_PIX_FMT_YUV420P12LE;
  }

  if (context->ffmpeg_type == FFMPEG_XVID) {
    /* Alas! */
    c->pix_fmt = AV_PIX_FMT_YUV420P;
    c->codec_tag = (('D' << 24) + ('I' << 16) + ('V' << 8) + 'X');
  }

  if (codec_id == AV_CODEC_ID_H265) {
    /* H.265 needs hvc1 tag for Apple compatibility, see
     * https://trac.ffmpeg.org/wiki/Encode/H.265#FinalCutandApplestuffcompatibility
     * Note that in case we are doing H.265 into an XviD container,
     * this overwrites the tag set above. But that should not be what anyone does. */
    c->codec_tag = MKTAG('h', 'v', 'c', '1');
  }

  /* Keep lossless encodes in the RGB domain. */
  if (codec_id == AV_CODEC_ID_HUFFYUV) {
    if (imf->color_mode == ImColorMode::RGBA) {
      c->pix_fmt = AV_PIX_FMT_BGRA;
    }
    else {
      c->pix_fmt = AV_PIX_FMT_RGB32;
    }
  }

  if (codec_id == AV_CODEC_ID_DNXHD) {
    if (rd->ffcodecdata.flags & FFMPEG_LOSSLESS_OUTPUT) {
      /* Set the block decision algorithm to be of the highest quality ("rd" == 2). */
      c->mb_decision = 2;
    }
  }

  if (codec_id == AV_CODEC_ID_FFV1) {
    if (imf->color_mode == ImColorMode::BW) {
      c->pix_fmt = AV_PIX_FMT_GRAY8;
      if (is_10_bpp) {
        c->pix_fmt = AV_PIX_FMT_GRAY10;
      }
      else if (is_12_bpp) {
        c->pix_fmt = AV_PIX_FMT_GRAY12;
      }
      else if (is_16_bpp) {
        c->pix_fmt = AV_PIX_FMT_GRAY16;
      }
    }
    else if (imf->color_mode == ImColorMode::RGBA) {
      c->pix_fmt = AV_PIX_FMT_RGB32;
      if (is_10_bpp) {
        c->pix_fmt = AV_PIX_FMT_GBRAP10;
      }
      else if (is_12_bpp) {
        c->pix_fmt = AV_PIX_FMT_GBRAP12;
      }
      else if (is_16_bpp) {
        c->pix_fmt = AV_PIX_FMT_GBRAP16;
      }
    }
    else { /* RGB */
      c->pix_fmt = AV_PIX_FMT_0RGB32;
      if (is_10_bpp) {
        c->pix_fmt = AV_PIX_FMT_GBRP10;
      }
      else if (is_12_bpp) {
        c->pix_fmt = AV_PIX_FMT_GBRP12;
      }
      else if (is_16_bpp) {
        c->pix_fmt = AV_PIX_FMT_GBRP16;
      }
    }
  }

  if (codec_id == AV_CODEC_ID_QTRLE) {
    if (imf->color_mode == ImColorMode::BW) {
      c->pix_fmt = AV_PIX_FMT_GRAY8;
    }
    else if (imf->color_mode == ImColorMode::RGBA) {
      c->pix_fmt = AV_PIX_FMT_ARGB;
    }
    else { /* RGB */
      c->pix_fmt = AV_PIX_FMT_RGB24;
    }
  }

  if (codec_id == AV_CODEC_ID_VP9 && imf->color_mode == ImColorMode::RGBA) {
    c->pix_fmt = AV_PIX_FMT_YUVA420P;
  }
  else if (ELEM(codec_id, AV_CODEC_ID_H264, AV_CODEC_ID_H265, AV_CODEC_ID_VP9, AV_CODEC_ID_AV1) &&
           (context->ffmpeg_crf == 0))
  {
    /* Use 4:4:4 instead of 4:2:0 pixel format for lossless rendering. */
    c->pix_fmt = AV_PIX_FMT_YUV444P;
    if (is_10_bpp) {
      c->pix_fmt = AV_PIX_FMT_YUV444P10LE;
    }
    else if (is_12_bpp) {
      c->pix_fmt = AV_PIX_FMT_YUV444P12LE;
    }
  }

  if (codec_id == AV_CODEC_ID_PNG) {
    if (imf->color_mode == ImColorMode::BW) {
      c->pix_fmt = AV_PIX_FMT_GRAY8;
    }
    else if (imf->color_mode == ImColorMode::RGBA) {
      c->pix_fmt = AV_PIX_FMT_RGBA;
    }
    else { /* RGB */
      c->pix_fmt = AV_PIX_FMT_RGB24;
    }
  }
  if (codec_id == AV_CODEC_ID_PRORES) {
    if ((context->ffmpeg_profile >= FFM_PRORES_PROFILE_422_PROXY) &&
        (context->ffmpeg_profile <= FFM_PRORES_PROFILE_422_HQ))
    {
      c->profile = context->ffmpeg_profile;
      c->pix_fmt = AV_PIX_FMT_YUV422P10LE;
    }
    else if ((context->ffmpeg_profile >= FFM_PRORES_PROFILE_4444) &&
             (context->ffmpeg_profile <= FFM_PRORES_PROFILE_4444_XQ))
    {
      c->profile = context->ffmpeg_profile;
      c->pix_fmt = AV_PIX_FMT_YUV444P10LE;

      if (imf->color_mode == ImColorMode::RGBA) {
        c->pix_fmt = AV_PIX_FMT_YUVA444P10LE;
      }
    }
    else {
      CLOG_ERROR(&LOG, "ffmpeg: invalid profile %d", context->ffmpeg_profile);
    }
  }
  if (hw_config) {
    /* Override software pixel formats after the bit-depth and lossless handling above. */
    if (const int err = ffmpeg_hw_setup_frames(c, context->hw_device_ctx, hw_config, hw_sw_format);
        err < 0)
    {
      char error_str[AV_ERROR_MAX_STRING_SIZE];
      av_make_error_string(error_str, sizeof(error_str), err);
      CLOG_INFO(&LOG,
                "ffmpeg: couldn't set up hardware frames for %s: %s; falling back to software",
                codec->name,
                error_str);
      return retry_software("the hardware encoder could not be initialized");
    }
  }

  if (of->oformat->flags & AVFMT_GLOBALHEADER) {
    CLOG_STR_INFO(&LOG, "ffmpeg: using global video header");
    c->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
  }

  /* Set colorspace based on display space of image. */
  const ColorSpace *display_colorspace = IMB_colormangement_display_get_color_space(
      &imf->view_settings, &imf->display_settings);
  set_colorspace_options(c, display_colorspace);

  /* xasp & yasp got float lately... */

  st->sample_aspect_ratio = c->sample_aspect_ratio = av_d2q((double(rd->xasp) / double(rd->yasp)),
                                                            255);
  st->avg_frame_rate = av_inv_q(c->time_base);

  if (codec->capabilities & AV_CODEC_CAP_OTHER_THREADS) {
    c->thread_count = 0;
  }
  else {
    c->thread_count = MOV_thread_count();
  }

  if (codec->capabilities & AV_CODEC_CAP_FRAME_THREADS) {
    c->thread_type = FF_THREAD_FRAME;
  }
  else if (codec->capabilities & AV_CODEC_CAP_SLICE_THREADS) {
    c->thread_type = FF_THREAD_SLICE;
  }

  int ret = avcodec_open2(c, codec, &opts);

  if (ret < 0) {
    char error_str[AV_ERROR_MAX_STRING_SIZE];
    av_make_error_string(error_str, AV_ERROR_MAX_STRING_SIZE, ret);
    if (hw_config) {
      CLOG_INFO(&LOG,
                "ffmpeg: couldn't initialize hardware encoder %s: %s; "
                "falling back to software",
                codec->name,
                error_str);
      return retry_software("the hardware encoder could not be initialized");
    }
    CLOG_ERROR(&LOG, "Couldn't initialize video codec: %s\n", error_str);
    STRNCPY(error, ffmpeg_last_error());
    av_dict_free(&opts);
    avcodec_free_context(&c);
    context->video_codec = nullptr;
    return VideoEncoderInitResult::Failed;
  }
  /* avcodec_open2 leaves unrecognized options in the dictionary; a successful open does not
   * guarantee that the requested options were applied. See its options parameter documentation:
   * https://github.com/FFmpeg/FFmpeg/blob/n8.1/libavcodec/avcodec.h */
  if (hw_config && av_dict_count(opts) != 0) {
    const AVDictionaryEntry *entry = nullptr;
    while ((entry = av_dict_get(opts, "", entry, AV_DICT_IGNORE_SUFFIX))) {
      CLOG_WARN(&LOG,
                "ffmpeg: hardware encoder %s did not consume option %s=%s; "
                "falling back to software",
                codec->name,
                entry->key,
                entry->value);
    }
    return retry_software("the hardware encoder does not support the requested settings");
  }
  if (hw_config) {
    context->current_hw_frame = alloc_hw_frame(c->hw_frames_ctx);
    if (!context->current_hw_frame) {
      CLOG_INFO(&LOG,
                "ffmpeg: couldn't allocate a hardware surface for %s; falling back to software",
                codec->name);
      return retry_software("the hardware encoder could not be initialized");
    }
  }
  CLOG_INFO(&LOG, "ffmpeg: using video encoder %s", codec->name);
  av_dict_free(&opts);

  return VideoEncoderInitResult::Success;
}

static AVStream *alloc_video_stream(MovieWriter *context,
                                    const Scene &scene,
                                    const ImageFormatData *imf,
                                    AVCodecID codec_id,
                                    AVFormatContext *of,
                                    int rectx,
                                    int recty,
                                    MutableCStr error,
                                    ReportList *reports)
{
  error[0] = '\0';
  AVStream *st = avformat_new_stream(of, nullptr);
  if (!st) {
    return nullptr;
  }
  st->id = 0;

  const RenderData *rd = &scene.r;
  const bool use_hw_encoding = rd->ffcodecdata.encoder == FFM_ENCODER_HARDWARE;
  const char *hw_fallback_reason = nullptr;
  VideoEncoderInitResult result = init_video_encoder(context,
                                                     scene,
                                                     imf,
                                                     codec_id,
                                                     of,
                                                     st,
                                                     rectx,
                                                     recty,
                                                     use_hw_encoding,
                                                     hw_fallback_reason,
                                                     error);
  if (result == VideoEncoderInitResult::RetrySoftware) {
    const char *unused_reason = nullptr;
    result = init_video_encoder(
        context, scene, imf, codec_id, of, st, rectx, recty, false, unused_reason, error);
  }
  if (result != VideoEncoderInitResult::Success) {
    return nullptr;
  }

  if (hw_fallback_reason != nullptr && context->ffmpeg_autosplit_count == 0) {
    BKE_reportf(reports,
                RPT_INFO,
                "Hardware video encoding is not available (%s), using software encoding",
                hw_fallback_reason);
  }

  AVCodecContext *c = context->video_codec;
  const bool is_10_bpp = imf->depth == R_IMF_CHAN_DEPTH_10;
  const bool is_12_bpp = imf->depth == R_IMF_CHAN_DEPTH_12;
  const bool is_16_bpp = imf->depth == R_IMF_CHAN_DEPTH_16;

  /* Allocate the CPU frame in the format used for encoding or hardware upload. */
  if (c->hw_frames_ctx) {
    const AVHWFramesContext *frames_ctx = reinterpret_cast<const AVHWFramesContext *>(
        c->hw_frames_ctx->data);
    context->current_sw_frame = alloc_sw_frame(frames_ctx->sw_format, c->width, c->height);
  }
  else {
    /* FFMPEG expects its data in the output pixel format. */
    context->current_sw_frame = alloc_sw_frame(c->pix_fmt, c->width, c->height);
  }
  if (!context->current_sw_frame) {
    CLOG_ERROR(&LOG, "ffmpeg: couldn't allocate video frame");
    return nullptr;
  }

  if (context->current_sw_frame->format == AV_PIX_FMT_RGBA &&
      ELEM(c->colorspace, AVCOL_SPC_RGB, AVCOL_SPC_UNSPECIFIED))
  {
    /* Output pixel format is the same we use internally, no conversion necessary. */
    context->img_convert_frame = nullptr;
    context->sws_ctx = nullptr;
  }
  else {
    /* Output pixel format is different, allocate frame for conversion.
     * Setup RGB->YUV conversion with proper coefficients, depending on range and colorspace. */
    AVPixelFormat src_format = AV_PIX_FMT_RGBA;
    if (is_10_bpp || is_12_bpp || is_16_bpp) {
      src_format = MOV_codec_supports_alpha(context->ffmpeg_codec, context->ffmpeg_profile) ?
                       AV_PIX_FMT_GBRAPF32LE :
                       AV_PIX_FMT_GBRPF32LE;
    }
    context->img_convert_frame = alloc_sw_frame(src_format, c->width, c->height);
    context->sws_ctx = ffmpeg_sws_get_context(c->width,
                                              c->height,
                                              src_format,
                                              true,
                                              -1,
                                              c->width,
                                              c->height,
                                              context->current_sw_frame->format,
                                              c->color_range == AVCOL_RANGE_JPEG,
                                              c->colorspace != AVCOL_SPC_RGB ? c->colorspace : -1,
                                              SWS_BICUBIC);

    if (!context->sws_ctx) {
      CLOG_ERROR(&LOG,
                 "ffmpeg: swscale can't transform from pixel format %s to %s",
                 av_get_pix_fmt_name(src_format),
                 av_get_pix_fmt_name(AVPixelFormat(context->current_sw_frame->format)));
      return nullptr;
    }
  }

  avcodec_parameters_from_context(st->codecpar, c);

  add_hdr_mastering_display_metadata(st->codecpar, c, imf);
  add_stereo3d_metadata(st->codecpar, *rd, *imf);
  add_spherical_mapping_metadata(st->codecpar, scene);

  context->video_time = 0.0f;

  return st;
}

static void ffmpeg_add_metadata_callback(void *data, const char *propname, MutableCStr propvalue)
{
  AVDictionary **metadata = (AVDictionary **)data;
  av_dict_set(metadata, propname, propvalue.data(), 0);
}

static bool start_ffmpeg_impl(MovieWriter *context,
                              const Scene *scene,
                              const bke::BlenderProject *project,
                              const RenderData *rd,
                              const ImageFormatData *imf,
                              int rectx,
                              int recty,
                              const char *suffix,
                              ReportList *reports)
{
  /* Handle to the output file */
  AVFormatContext *of;
  const AVOutputFormat *fmt;
  char filepath[FILE_MAX], error[1024];
  const char **exts;
  int ret = 0;

  context->ffmpeg_type = rd->ffcodecdata.type;
  context->ffmpeg_codec = mov_av_codec_id_get(rd->ffcodecdata.codec_id_get());
  context->ffmpeg_audio_codec = mov_av_codec_id_get(rd->ffcodecdata.audio_codec_id_get());
  context->ffmpeg_video_bitrate = rd->ffcodecdata.video_bitrate;
  context->ffmpeg_audio_bitrate = rd->ffcodecdata.audio_bitrate;
  context->ffmpeg_gop_size = rd->ffcodecdata.gop_size;
  context->ffmpeg_autosplit = (rd->ffcodecdata.flags & FFMPEG_AUTOSPLIT_OUTPUT) != 0;
  context->ffmpeg_crf = rd->ffcodecdata.constant_rate_factor;
  context->custom_crf = rd->ffcodecdata.constant_rate_factor == FFM_CRF_CUSTOM;
  if (context->custom_crf) {
    context->ffmpeg_crf = rd->ffcodecdata.custom_constant_rate_factor;
  }
  context->ffmpeg_preset = rd->ffcodecdata.ffmpeg_preset;
  context->ffmpeg_profile = 0;

  if ((rd->ffcodecdata.flags & FFMPEG_USE_MAX_B_FRAMES) != 0) {
    context->ffmpeg_max_b_frames = rd->ffcodecdata.max_b_frames;
  }

  /* Determine the correct filename */
  if (!ffmpeg_filepath_get(
          context, filepath, scene, project, rd, context->ffmpeg_preview, suffix, reports))
  {
    return false;
  }
  if (!BLI_file_ensure_parent_dir_exists(filepath)) {
    CLOG_ERROR(&LOG, "Couldn't create directory for file %s: %s", filepath, std::strerror(errno));
    return false;
  }
  CLOG_INFO(&LOG,
            "ffmpeg: starting output to %s:\n"
            "  type=%d, codec=%d, audio_codec=%d,\n"
            "  video_bitrate=%d, audio_bitrate=%d,\n"
            "  gop_size=%d, autosplit=%d\n"
            "  width=%d, height=%d",
            filepath,
            context->ffmpeg_type,
            context->ffmpeg_codec,
            context->ffmpeg_audio_codec,
            context->ffmpeg_video_bitrate,
            context->ffmpeg_audio_bitrate,
            context->ffmpeg_gop_size,
            context->ffmpeg_autosplit,
            rectx,
            recty);

  /* Sanity checks for the output file extensions. */
  exts = get_file_extensions(context->ffmpeg_type);
  if (!exts) {
    BKE_report(reports, RPT_ERROR, "No valid formats found");
    return false;
  }

  fmt = av_guess_format(nullptr, exts[0], nullptr);
  if (!fmt) {
    BKE_report(reports, RPT_ERROR, "No valid formats found");
    return false;
  }

  of = avformat_alloc_context();
  if (!of) {
    BKE_report(reports, RPT_ERROR, "Cannot allocate FFmpeg format context");
    return false;
  }

  enum AVCodecID audio_codec = context->ffmpeg_audio_codec;
  enum AVCodecID video_codec = context->ffmpeg_codec;

  of->url = av_strdup(filepath);
  /* Check if we need to force change the codec because of file type codec restrictions */
  switch (context->ffmpeg_type) {
    case FFMPEG_OGG:
      video_codec = AV_CODEC_ID_THEORA;
      break;
    case FFMPEG_DV:
      video_codec = AV_CODEC_ID_DVVIDEO;
      break;
    case FFMPEG_MPEG1:
      video_codec = AV_CODEC_ID_MPEG1VIDEO;
      break;
    case FFMPEG_MPEG2:
      video_codec = AV_CODEC_ID_MPEG2VIDEO;
      break;
    case FFMPEG_H264:
      video_codec = AV_CODEC_ID_H264;
      break;
    case FFMPEG_XVID:
      video_codec = AV_CODEC_ID_MPEG4;
      break;
    case FFMPEG_FLV:
      video_codec = AV_CODEC_ID_FLV1;
      break;
    case FFMPEG_AV1:
      video_codec = AV_CODEC_ID_AV1;
      break;
    default:
      /* These containers are not restricted to any specific codec types.
       * Currently we expect these to be `.avi`, `.mov`, `.mkv`, and `.mp4`. */
      video_codec = context->ffmpeg_codec;
      break;
  }

  if (context->custom_crf) {
    if ((video_codec == AV_CODEC_ID_AV1) || (video_codec == AV_CODEC_ID_H264) ||
        (video_codec == AV_CODEC_ID_H265))
    {
      context->ffmpeg_crf = math::clamp(context->ffmpeg_crf, 0, 51);
    }
    else if (video_codec == AV_CODEC_ID_VP9) {
      context->ffmpeg_crf = math::clamp(context->ffmpeg_crf, 0, 63);
    }
    else if (video_codec == AV_CODEC_ID_MPEG4) {
      context->ffmpeg_crf = math::clamp(context->ffmpeg_crf, 1, 31);
    }
  }

  /* Returns after this must 'goto fail;' */

  of->oformat = fmt;

  if (video_codec == AV_CODEC_ID_DVVIDEO) {
    if (rectx != 720) {
      BKE_report(reports, RPT_ERROR, "Render width has to be 720 pixels for DV!");
      goto fail;
    }
    if (rd->frs_sec != 25 && recty != 480) {
      BKE_report(reports, RPT_ERROR, "Render height has to be 480 pixels for DV-NTSC!");
      goto fail;
    }
    if (rd->frs_sec == 25 && recty != 576) {
      BKE_report(reports, RPT_ERROR, "Render height has to be 576 pixels for DV-PAL!");
      goto fail;
    }
  }

  if (context->ffmpeg_type == FFMPEG_DV) {
    audio_codec = AV_CODEC_ID_PCM_S16LE;
    if (context->ffmpeg_audio_codec != AV_CODEC_ID_NONE &&
        rd->ffcodecdata.audio_mixrate != 48000 && rd->ffcodecdata.audio_channels != 2)
    {
      BKE_report(reports, RPT_ERROR, "FFmpeg only supports 48khz / stereo audio for DV!");
      goto fail;
    }
  }

  if (video_codec == AV_CODEC_ID_PRORES) {
    context->ffmpeg_profile = rd->ffcodecdata.ffmpeg_prores_profile;
  }

  if (video_codec != AV_CODEC_ID_NONE) {
    context->video_stream = alloc_video_stream(
        context, *scene, imf, video_codec, of, rectx, recty, error, reports);
    CLOG_INFO(&LOG, "ffmpeg: alloc video stream %p", context->video_stream);
    if (!context->video_stream) {
      if (error[0]) {
        BKE_report(reports, RPT_ERROR, error);
        CLOG_INFO(&LOG, "ffmpeg: video stream error: %s", error);
      }
      else {
        BKE_report(reports, RPT_ERROR, "Error initializing video stream");
        CLOG_STR_INFO(&LOG, "ffmpeg: error initializing video stream");
      }
      goto fail;
    }
  }

  if (context->ffmpeg_audio_codec != AV_CODEC_ID_NONE) {
    context->audio_stream = alloc_audio_stream(context,
                                               rd->ffcodecdata.audio_mixrate,
                                               rd->ffcodecdata.audio_channels,
                                               audio_codec,
                                               of,
                                               error,
                                               reports);
    if (!context->audio_stream) {
      if (error[0]) {
        BKE_report(reports, RPT_ERROR, error);
        CLOG_INFO(&LOG, "ffmpeg: audio stream error: %s", error);
      }
      else {
        BKE_report(reports, RPT_ERROR, "Error initializing audio stream");
        CLOG_STR_INFO(&LOG, "ffmpeg: error initializing audio stream");
      }
      goto fail;
    }
  }
  if (!(fmt->flags & AVFMT_NOFILE)) {
    if (avio_open(&of->pb, filepath, AVIO_FLAG_WRITE) < 0) {
      BKE_report(reports, RPT_ERROR, "Could not open file for writing");
      CLOG_INFO(&LOG, "ffmpeg: could not open file %s for writing", filepath);
      goto fail;
    }
  }

  if (context->stamp_data != nullptr) {
    BKE_stamp_info_callback(
        &of->metadata, context->stamp_data, ffmpeg_add_metadata_callback, false);
  }

  ret = avformat_write_header(of, nullptr);
  if (ret < 0) {
    BKE_report(reports,
               RPT_ERROR,
               "Could not initialize streams, probably unsupported codec combination");
    char error_str[AV_ERROR_MAX_STRING_SIZE];
    av_make_error_string(error_str, AV_ERROR_MAX_STRING_SIZE, ret);
    CLOG_INFO(&LOG, "ffmpeg: could not write media header: %s", error_str);
    goto fail;
  }

  context->outfile = of;
  av_dump_format(of, 0, filepath, 1);

  return true;

fail:
  if (of->pb) {
    avio_close(of->pb);
  }

  context->video_stream = nullptr;
  context->audio_stream = nullptr;

  avformat_free_context(of);
  return false;
}

/* Flush any pending frames. An encoder may use both past and future frames
 * to predict inter-frames (H.264 B-frames, for example); it can output
 * the frames in a different order from the one it was given. The delayed
 * frames must be flushed before we close the stream. */
static bool flush_delayed_frames(AVCodecContext *c, AVStream *stream, AVFormatContext *outfile)
{
  char error_str[AV_ERROR_MAX_STRING_SIZE];
  AVPacket *packet = av_packet_alloc();
  bool success = true;

  avcodec_send_frame(c, nullptr);

  /* Get the packets frames. */
  int ret = 1;
  while (ret >= 0) {
    ret = avcodec_receive_packet(c, packet);

    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
      /* No more packets to flush. */
      break;
    }
    if (ret < 0) {
      av_make_error_string(error_str, AV_ERROR_MAX_STRING_SIZE, ret);
      CLOG_ERROR(&LOG, "Error encoding delayed frame: %s", error_str);
      success = false;
      break;
    }

    packet->stream_index = stream->index;
    av_packet_rescale_ts(packet, c->time_base, stream->time_base);

    int write_ret = av_interleaved_write_frame(outfile, packet);
    if (write_ret != 0) {
      av_make_error_string(error_str, AV_ERROR_MAX_STRING_SIZE, write_ret);
      CLOG_ERROR(&LOG, "Error writing delayed frame: %s", error_str);
      success = false;
      break;
    }
  }

  av_packet_free(&packet);
  return success;
}

/**
 * Get the output filename-- similar to the other output formats.
 *
 * \param reports: If non-null, will report errors with `RPT_ERROR` level reports.
 *
 * \return true on success, false on failure due to errors.
 */
static bool ffmpeg_filepath_get(MovieWriter *context,
                                char filepath[FILE_MAX],
                                const Scene *scene,
                                const bke::BlenderProject *project,
                                const RenderData *rd,
                                bool preview,
                                const char *suffix,
                                ReportList *reports)
{
  char autosplit[20];

  const char **exts = get_file_extensions(rd->ffcodecdata.type);
  const char **fe = exts;
  int sfra, efra;

  if (!filepath || !exts) {
    return false;
  }

  if (preview) {
    sfra = rd->psfra;
    efra = rd->pefra;
  }
  else {
    sfra = rd->sfra;
    efra = rd->efra;
  }

  BLI_strncpy(filepath, rd->pic, FILE_MAX);

  bke::path_templates::VariableMap template_variables;
  BKE_add_template_variables_general(template_variables, &scene->id, project);
  BKE_add_template_variables_for_render_path(template_variables, *scene);

  const Vector<bke::path_templates::Error> errors = BKE_path_apply_template(
      MutableCStr(filepath, FILE_MAX), template_variables);
  if (!errors.is_empty()) {
    BKE_report_path_template_errors(reports, RPT_ERROR, filepath, errors);
    return false;
  }

  BLI_path_abs(filepath, BKE_main_blendfile_path_from_global());

  autosplit[0] = '\0';

  if ((rd->ffcodecdata.flags & FFMPEG_AUTOSPLIT_OUTPUT) != 0) {
    if (context) {
      SNPRINTF(autosplit, "_%03d", context->ffmpeg_autosplit_count);
    }
  }

  if (rd->scemode & R_EXTENSION) {
    while (*fe) {
      if (BLI_strcasecmp(filepath + strlen(filepath) - strlen(*fe), *fe) == 0) {
        break;
      }
      fe++;
    }

    if (*fe == nullptr) {
      BLI_strncat(MutableCStr(filepath, FILE_MAX), autosplit);

      BLI_path_frame_range(MutableCStr(filepath, FILE_MAX), sfra, efra, 4);
      BLI_strncat(MutableCStr(filepath, FILE_MAX), *exts);
    }
    else {
      *(filepath + strlen(filepath) - strlen(*fe)) = '\0';
      BLI_strncat(MutableCStr(filepath, FILE_MAX), autosplit);
      BLI_strncat(MutableCStr(filepath, FILE_MAX), *fe);
    }
  }
  else {
    if (BLI_path_frame_check_chars(filepath)) {
      BLI_path_frame_range(MutableCStr(filepath, FILE_MAX), sfra, efra, 4);
    }

    BLI_strncat(MutableCStr(filepath, FILE_MAX), autosplit);
  }

  BLI_path_suffix(MutableCStr(filepath, FILE_MAX), suffix, "");

  return true;
}

static void ffmpeg_get_filepath(char filepath[/*FILE_MAX*/ 1024],
                                const Scene *scene,
                                const bke::BlenderProject *project,
                                const RenderData *rd,
                                bool preview,
                                const char *suffix,
                                ReportList *reports)
{
  if (!ffmpeg_filepath_get(nullptr, filepath, scene, project, rd, preview, suffix, reports)) {
    filepath[0] = '\0';
  }
}

static MovieWriter *ffmpeg_movie_open(const Scene *scene,
                                      const bke::BlenderProject *project,
                                      const RenderData *rd,
                                      const ImageFormatData *imf,
                                      int rectx,
                                      int recty,
                                      ReportList *reports,
                                      bool preview,
                                      const char *suffix)
{
  MovieWriter *context = MEM_new<MovieWriter>("new FFMPEG context");

  context->ffmpeg_codec = AV_CODEC_ID_MPEG4;
  context->ffmpeg_audio_codec = AV_CODEC_ID_NONE;
  context->ffmpeg_video_bitrate = 1150;
  context->ffmpeg_audio_bitrate = 128;
  context->ffmpeg_gop_size = 12;
  context->ffmpeg_autosplit = false;
  context->stamp_data = nullptr;
  context->audio_time_total = 0.0;

  context->ffmpeg_autosplit_count = 0;
  context->ffmpeg_preview = preview;
  context->stamp_data = BKE_stamp_info_from_scene_static(scene);

  bool success = start_ffmpeg_impl(
      context, scene, project, rd, imf, rectx, recty, suffix, reports);

  if (success) {
    success = movie_audio_open(context,
                               scene,
                               preview ? rd->psfra : rd->sfra,
                               rd->ffcodecdata.audio_mixrate,
                               rd->ffcodecdata.audio_volume,
                               reports);
  }

  if (!success) {
    ffmpeg_movie_close(context);
    return nullptr;
  }
  return context;
}

static bool end_ffmpeg_impl(MovieWriter *context, bool is_autosplit);

/**
 * Write the audio of the written video frames as far as it only depends on animation up to
 * \a frame_final. Earlier files of an autosplit movie are completed and closed first, since the
 * audio is read in order. Returns whether all audio of the video frames is written.
 */
static bool ffmpeg_write_audio(MovieWriter *context, const int frame_final)
{
  if (MovieWriter *previous = context->autosplit_previous) {
    const bool previous_complete = ffmpeg_write_audio(previous, frame_final);
    context->write_failed |= previous->write_failed;
    if (!previous_complete) {
      return false;
    }
    context->audio_mixdown_sample = previous->audio_mixdown_sample;
    context->audio_time_total = previous->audio_time_total;
    if (!end_ffmpeg_impl(previous, true)) {
      context->write_failed = true;
    }
    MEM_delete(previous);
    context->autosplit_previous = nullptr;
  }
  if (context->audio_stream) {
    write_audio_frames(context, context->video_time_end, frame_final);
  }
  return frame_final == INT_MAX || context->audio_time_total >= context->video_time_end;
}

#  ifdef WITH_AUDASPACE
/**
 * Keep the file of an autosplit movie open until the audio of its last video frames is written,
 * which depends on animation of frames that are not evaluated yet. The writer continues with a new
 * file.
 */
static void ffmpeg_autosplit_keep_open(MovieWriter *context)
{
  MovieWriter *previous = MEM_new<MovieWriter>(__func__, *context);
  previous->stamp_data = nullptr;
  context->autosplit_previous = previous;
  context->outfile = nullptr;
  context->video_codec = nullptr;
  context->audio_codec = nullptr;
  context->video_stream = nullptr;
  context->audio_stream = nullptr;
  context->current_sw_frame = nullptr;
  context->current_hw_frame = nullptr;
  context->hw_device_ctx = nullptr;
  context->img_convert_frame = nullptr;
  context->sws_ctx = nullptr;
  context->audio_input_buffer = nullptr;
  context->audio_deinterleave_buffer = nullptr;
}
#  endif

static bool ffmpeg_movie_append(MovieWriter *context,
                                const Scene *scene,
                                const bke::BlenderProject *project,
                                const RenderData *rd,
                                const ImageFormatData *imf,
                                int start_frame,
                                int frame,
                                const ImBuf *image,
                                const char *suffix,
                                ReportList *reports)
{
  AVFrame *avframe;
  bool success = true;

  CLOG_INFO(&LOG, "ffmpeg: writing frame #%i (%ix%i)", frame, image->x, image->y);

  if (context->video_stream) {
    avframe = generate_video_frame(context, image);
    success = (avframe && write_video_frame(context, avframe, reports));
  }

  if (success) {
    /* Add +1 frame because we want to encode audio up until the next video frame. */
    context->video_time_end = (frame - start_frame + 1) /
                              (double(rd->frs_sec) / double(rd->frs_sec_base));
  }

  /* Only write audio whose animation is known, the rest is written when the movie ends. */
  ffmpeg_write_audio(context, frame);
  if (context->write_failed) {
    BKE_report(reports, RPT_ERROR, "Could not write audio or finish movie file");
    return false;
  }

  if (success && context->ffmpeg_autosplit) {
    if (avio_tell(context->outfile->pb) > ffmpeg_autosplit_size) {
#  ifdef WITH_AUDASPACE
      if (context->audio_stream) {
        ffmpeg_autosplit_keep_open(context);
      }
      else
#  endif
      {
        if (!end_ffmpeg_impl(context, true)) {
          BKE_report(reports, RPT_ERROR, "Could not finish movie file");
          success = false;
        }
      }
      context->ffmpeg_autosplit_count++;

      success &= start_ffmpeg_impl(
          context, scene, project, rd, imf, image->x, image->y, suffix, reports);
    }
  }

  return success;
}

/** Finish and close the movie file, returns false if writing failed. */
static bool end_ffmpeg_impl(MovieWriter *context, bool is_autosplit)
{
  CLOG_STR_INFO(&LOG, "ffmpeg: closing");

  /* Write the remaining audio of the written video frames. */
  ffmpeg_write_audio(context, INT_MAX);
  movie_audio_close(context, is_autosplit);
  bool success = !context->write_failed;

  if (context->video_stream) {
    CLOG_STR_INFO(&LOG, "ffmpeg: flush delayed video frames");
    success &= flush_delayed_frames(context->video_codec, context->video_stream, context->outfile);
  }

  if (context->audio_stream) {
    CLOG_STR_INFO(&LOG, "ffmpeg: flush delayed audio frames");
    success &= flush_delayed_frames(context->audio_codec, context->audio_stream, context->outfile);
  }

  if (context->outfile) {
    if (av_write_trailer(context->outfile) < 0) {
      CLOG_ERROR(&LOG, "Error writing movie trailer");
      success = false;
    }
  }

  /* Close the video codec */

  context->video_stream = nullptr;
  context->audio_stream = nullptr;

  av_frame_free(&context->current_sw_frame);
  av_frame_free(&context->current_hw_frame);
  av_frame_free(&context->img_convert_frame);

  av_buffer_unref(&context->hw_device_ctx);

  if (context->outfile != nullptr && context->outfile->oformat) {
    if (!(context->outfile->oformat->flags & AVFMT_NOFILE)) {
      if (avio_close(context->outfile->pb) < 0) {
        CLOG_ERROR(&LOG, "Error closing movie file");
        success = false;
      }
    }
  }

  if (context->video_codec != nullptr) {
    avcodec_free_context(&context->video_codec);
    context->video_codec = nullptr;
  }
  if (context->audio_codec != nullptr) {
    avcodec_free_context(&context->audio_codec);
    context->audio_codec = nullptr;
  }

  if (context->outfile != nullptr) {
    avformat_free_context(context->outfile);
    context->outfile = nullptr;
  }
  if (context->audio_input_buffer != nullptr) {
    av_free(context->audio_input_buffer);
    context->audio_input_buffer = nullptr;
  }

  if (context->audio_deinterleave_buffer != nullptr) {
    av_free(context->audio_deinterleave_buffer);
    context->audio_deinterleave_buffer = nullptr;
  }

  if (context->sws_ctx != nullptr) {
    ffmpeg_sws_release_context(context->sws_ctx);
    context->sws_ctx = nullptr;
  }

  return success;
}

static bool ffmpeg_movie_close(MovieWriter *context)
{
  if (context == nullptr) {
    return true;
  }
  const bool success = end_ffmpeg_impl(context, false);
  if (context->stamp_data) {
    BKE_stamp_data_free(context->stamp_data);
  }
  MEM_delete(context);
  return success;
}

#endif /* WITH_FFMPEG */

MovieWriter *MOV_write_begin(const Scene *scene,
                             const bke::BlenderProject *project,
                             const RenderData *rd,
                             const ImageFormatData *imf,
                             int rectx,
                             int recty,
                             ReportList *reports,
                             bool preview,
                             const char *suffix)
{
  if (imf->imtype != R_IMF_IMTYPE_FFMPEG) {
    BKE_report(reports, RPT_ERROR, "Image format is not a movie format");
    return nullptr;
  }

  MovieWriter *writer = nullptr;
#ifdef WITH_FFMPEG
  writer = ffmpeg_movie_open(scene, project, rd, imf, rectx, recty, reports, preview, suffix);
#else
  UNUSED_VARS(scene, project, rd, imf, rectx, recty, reports, preview, suffix);
#endif
  return writer;
}

bool MOV_write_append(MovieWriter *writer,
                      const Scene *scene,
                      const bke::BlenderProject *project,
                      const RenderData *rd,
                      const ImageFormatData *imf,
                      int start_frame,
                      int frame,
                      const ImBuf *image,
                      const char *suffix,
                      ReportList *reports)
{
  if (writer == nullptr) {
    return false;
  }

#ifdef WITH_FFMPEG
  bool ok = ffmpeg_movie_append(
      writer, scene, project, rd, imf, start_frame, frame, image, suffix, reports);
  return ok;
#else
  UNUSED_VARS(scene, project, rd, imf, start_frame, frame, image, suffix, reports);
  return false;
#endif
}

bool MOV_write_end(MovieWriter *writer, ReportList *reports)
{
#ifdef WITH_FFMPEG
  if (writer && !ffmpeg_movie_close(writer)) {
    BKE_report(reports, RPT_ERROR, "Could not finish writing movie file");
    return false;
  }
#else
  UNUSED_VARS(writer, reports);
#endif
  return true;
}

void MOV_filepath_from_settings(char filepath[/*FILE_MAX*/ 1024],
                                const Scene *scene,
                                const bke::BlenderProject *project,
                                const RenderData *rd,
                                bool preview,
                                const char *suffix,
                                ReportList *reports)
{
#ifdef WITH_FFMPEG
  if (rd->im_format.imtype == R_IMF_IMTYPE_FFMPEG) {
    ffmpeg_get_filepath(filepath, scene, project, rd, preview, suffix, reports);
    return;
  }
#else
  UNUSED_VARS(scene, project, rd, preview, suffix, reports);
#endif
  filepath[0] = '\0';
}

}  // namespace blender
