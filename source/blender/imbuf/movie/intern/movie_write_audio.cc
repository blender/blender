/* SPDX-FileCopyrightText: 2024 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup imbuf
 */

#ifdef _MSC_VER
/* This needs to be included first to prevent FFmpeg's headers adding defines for various math
 * constants leading to duplicate definitions. */
#  include <cmath>
#endif

#include "movie_util.hh"
#include "movie_write.hh"

#ifdef WITH_FFMPEG

#  include <algorithm>
#  include <climits>
#  include <cmath>
#  include <cstdio>
#  include <cstring>

#  include "DNA_scene_types.h"

#  include "BLI_string.hh"
#  include "BLI_utildefines.hh"

#  include "BKE_report.hh"
#  include "BKE_sound.hh"

#  include "CLG_log.h"

namespace blender {

static CLG_LogRef LOG = {"video.write"};

/* If any of these codecs, we prefer the float sample format (if supported) */
static bool request_float_audio_buffer(int codec_id)
{
  return ELEM(codec_id, AV_CODEC_ID_AAC, AV_CODEC_ID_AC3, AV_CODEC_ID_VORBIS);
}

#  ifdef WITH_AUDASPACE

static bool write_audio_frame(MovieWriter *context, const int state_frame)
{
  AVFrame *frame = nullptr;
  AVCodecContext *c = context->audio_codec;

  BKE_sound_recording_mixdown_read(*context->audio_recording,
                                   context->audio_mixdown_sample,
                                   state_frame,
                                   context->audio_input_buffer,
                                   context->audio_input_samples);

  frame = av_frame_alloc();
  frame->pts = context->audio_time / av_q2d(c->time_base);
  frame->nb_samples = context->audio_input_samples;
  frame->format = c->sample_fmt;
  av_channel_layout_copy(&frame->ch_layout, &c->ch_layout);
  const int num_channels = c->ch_layout.nb_channels;

  if (context->audio_deinterleave) {
    int channel, i;
    uint8_t *temp;

    for (channel = 0; channel < num_channels; channel++) {
      for (i = 0; i < frame->nb_samples; i++) {
        memcpy(context->audio_deinterleave_buffer +
                   (i + channel * frame->nb_samples) * context->audio_sample_size,
               context->audio_input_buffer +
                   (num_channels * i + channel) * context->audio_sample_size,
               context->audio_sample_size);
      }
    }

    temp = context->audio_deinterleave_buffer;
    context->audio_deinterleave_buffer = context->audio_input_buffer;
    context->audio_input_buffer = temp;
  }

  avcodec_fill_audio_frame(frame,
                           num_channels,
                           c->sample_fmt,
                           context->audio_input_buffer,
                           context->audio_input_samples * num_channels *
                               context->audio_sample_size,
                           1);

  bool success = true;

  char error_str[AV_ERROR_MAX_STRING_SIZE];
  int ret = avcodec_send_frame(c, frame);
  if (ret < 0) {
    /* Can't send frame to encoder. This shouldn't happen. */
    av_make_error_string(error_str, AV_ERROR_MAX_STRING_SIZE, ret);
    CLOG_ERROR(&LOG, "Can't send audio frame: %s", error_str);
    success = false;
  }

  AVPacket *pkt = av_packet_alloc();

  while (ret >= 0) {

    ret = avcodec_receive_packet(c, pkt);
    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
      break;
    }
    if (ret < 0) {
      av_make_error_string(error_str, AV_ERROR_MAX_STRING_SIZE, ret);
      CLOG_ERROR(&LOG, "Error encoding audio frame: %s", error_str);
      success = false;
      break;
    }

    pkt->stream_index = context->audio_stream->index;
    av_packet_rescale_ts(pkt, c->time_base, context->audio_stream->time_base);

    pkt->flags |= AV_PKT_FLAG_KEY;

    int write_ret = av_interleaved_write_frame(context->outfile, pkt);
    if (write_ret != 0) {
      av_make_error_string(error_str, AV_ERROR_MAX_STRING_SIZE, write_ret);
      CLOG_ERROR(&LOG, "Error writing audio packet: %s", error_str);
      success = false;
      break;
    }
  }

  av_packet_free(&pkt);
  av_frame_free(&frame);

  return success;
}
#  endif /* #ifdef WITH_AUDASPACE */

bool movie_audio_open(MovieWriter *context,
                      const Scene *scene,
                      int start_frame,
                      int mixrate,
                      float volume,
                      ReportList *reports)
{
  bool success = true;
#  ifdef WITH_AUDASPACE
  if (context->audio_stream) {
    AVCodecContext *c = context->audio_codec;

    aud::DeviceSpecs specs;
    specs.channels = aud::Channels(c->ch_layout.nb_channels);

    switch (av_get_packed_sample_fmt(c->sample_fmt)) {
      case AV_SAMPLE_FMT_U8:
        specs.format = aud::FORMAT_U8;
        break;
      case AV_SAMPLE_FMT_S16:
        specs.format = aud::FORMAT_S16;
        break;
      case AV_SAMPLE_FMT_S32:
        specs.format = aud::FORMAT_S32;
        break;
      case AV_SAMPLE_FMT_FLT:
        specs.format = aud::FORMAT_FLOAT32;
        break;
      case AV_SAMPLE_FMT_DBL:
        specs.format = aud::FORMAT_FLOAT64;
        break;
      default:
        BKE_report(reports, RPT_ERROR, "Audio sample format unsupported");
        success = false;
        break;
    }

    specs.rate = mixrate;
    if (success) {
      context->audio_recording = BKE_sound_recording_ensure(scene);
      context->audio_start_frame = start_frame;
      /* The same sample that the mixdown seeks to. */
      context->audio_mixdown_fps = scene->frames_per_second();
      context->audio_mixdown_rate = mixrate;
      context->audio_mixdown_sample = std::max(
          int64_t(double(start_frame) / context->audio_mixdown_fps * mixrate), int64_t(0));
      BKE_sound_recording_mixdown_open(*context->audio_recording,
                                       scene,
                                       specs,
                                       start_frame,
                                       volume,
                                       context->audio_mixdown_sample);
    }
  }
#  else
  UNUSED_VARS(context, scene, start_frame, mixrate, volume, reports);
#  endif
  return success;
}

void movie_audio_close(MovieWriter *context, bool is_autosplit)
{
#  ifdef WITH_AUDASPACE
  if (!is_autosplit && context->audio_recording) {
    BKE_sound_recording_mixdown_close(*context->audio_recording, context->audio_mixdown_sample);
    context->audio_recording.reset();
  }
#  else
  UNUSED_VARS(context, is_autosplit);
#  endif
}

AVStream *alloc_audio_stream(MovieWriter *context,
                             int audio_mixrate,
                             int audio_channels,
                             AVCodecID codec_id,
                             AVFormatContext *of,
                             MutableCStr error,
                             ReportList *reports)
{
  AVStream *st;
  const AVCodec *codec;

  error[0] = '\0';

  st = avformat_new_stream(of, nullptr);
  if (!st) {
    return nullptr;
  }
  st->id = 1;

  codec = avcodec_find_encoder(codec_id);
  if (!codec) {
    CLOG_ERROR(&LOG, "Couldn't find valid audio codec");
    context->audio_codec = nullptr;
    return nullptr;
  }

  int channel_layout_mask = 0;
  int channel_count = 0;
  switch (audio_channels) {
    case FFM_CHANNELS_MONO:
      channel_layout_mask = AV_CH_LAYOUT_MONO;
      channel_count = 1;
      break;
    case FFM_CHANNELS_STEREO:
      channel_layout_mask = AV_CH_LAYOUT_STEREO;
      channel_count = 2;
      break;
    case FFM_CHANNELS_SURROUND4:
      channel_layout_mask = AV_CH_LAYOUT_QUAD;
      channel_count = 4;
      break;
    case FFM_CHANNELS_SURROUND51:
      channel_layout_mask = AV_CH_LAYOUT_5POINT1_BACK;
      channel_count = 6;
      break;
    case FFM_CHANNELS_SURROUND71:
      channel_layout_mask = AV_CH_LAYOUT_7POINT1;
      channel_count = 8;
      break;
    default:
      BLI_assert(false);
      break;
  }

  /* Clamp audio bitrate and report info if bitrate is set higher than the maximum bitrate of the
   * codec. */
  switch (codec_id) {
    case AV_CODEC_ID_MP2:
      if (context->ffmpeg_audio_bitrate > 384) {
        context->ffmpeg_audio_bitrate = 384;
        BKE_report(reports,
                   RPT_INFO,
                   "The audio is rendered with a bitrate of 384kbit/s, the maximum bitrate MP2 "
                   "supports.");
      }
      break;
    case AV_CODEC_ID_MP3:
      if (context->ffmpeg_audio_bitrate > 320) {
        context->ffmpeg_audio_bitrate = 320;
        BKE_report(reports,
                   RPT_INFO,
                   "The audio is rendered with a bitrate of 320kbit/s, the maximum bitrate MP3 "
                   "supports.");
      }
      break;
    case AV_CODEC_ID_AAC:
      if (context->ffmpeg_audio_bitrate > 250 * channel_count) {
        /* AAC doesn't specify a maximum bitrate. Instead, the maximum bitrate is dependent on the
         * encoder used. Clamping of the bitrate is therefore left to the encoder. */
        BKE_report(
            reports,
            RPT_INFO,
            "The audio is rendered with a bitrate of roughly 250kbit/s per channel, the maximum "
            "bitrate AAC supports.");
      }
      break;
    case AV_CODEC_ID_AC3:
      if (context->ffmpeg_audio_bitrate > 640) {
        context->ffmpeg_audio_bitrate = 640;
        BKE_report(reports,
                   RPT_INFO,
                   "The audio is rendered with a bitrate of 640kbit/s, the maximum bitrate AC3 "
                   "supports.");
      }
      break;
    case AV_CODEC_ID_OPUS:
      if (context->ffmpeg_audio_bitrate > 256 * channel_count) {
        context->ffmpeg_audio_bitrate = 256 * channel_count;
        BKE_report(reports,
                   RPT_INFO,
                   "The audio is rendered with a bitrate of 256kbit/s per channel, the maximum "
                   "bitrate Opus supports.");
      }
      break;
    case AV_CODEC_ID_VORBIS:
      if (context->ffmpeg_audio_bitrate > 240 * channel_count) {
        context->ffmpeg_audio_bitrate = 240 * channel_count;
        BKE_report(reports,
                   RPT_INFO,
                   "The audio is rendered with a bitrate of 240kbit/s per channel, the maximum "
                   "bitrate Vorbis supports.");
      }
      break;
    default:
      /* Default case for suppressing compiler warnings. */
      break;
  }

  context->audio_codec = avcodec_alloc_context3(codec);
  AVCodecContext *c = context->audio_codec;
  c->thread_count = MOV_thread_count();
  c->thread_type = FF_THREAD_SLICE;

  c->sample_rate = audio_mixrate;
  c->bit_rate = context->ffmpeg_audio_bitrate * 1000;
  c->sample_fmt = AV_SAMPLE_FMT_S16;

  av_channel_layout_from_mask(&c->ch_layout, channel_layout_mask);

  if (request_float_audio_buffer(codec_id)) {
    /* mainly for AAC codec which is experimental */
    c->strict_std_compliance = FF_COMPLIANCE_EXPERIMENTAL;
    c->sample_fmt = AV_SAMPLE_FMT_FLT;
  }

  const enum AVSampleFormat *sample_fmts = ffmpeg_get_sample_fmts(c, codec);
  if (sample_fmts) {
    /* Check if the preferred sample format for this codec is supported.
     * this is because, depending on the version of LIBAV,
     * and with the whole FFMPEG/LIBAV fork situation,
     * you have various implementations around.
     * Float samples in particular are not always supported. */
    const enum AVSampleFormat *p = sample_fmts;
    for (; *p != -1; p++) {
      if (*p == c->sample_fmt) {
        break;
      }
    }
    if (*p == -1) {
      /* sample format incompatible with codec. Defaulting to a format known to work */
      c->sample_fmt = sample_fmts[0];
    }
  }

  const int *supported_samplerates = ffmpeg_get_sample_rates(c, codec);
  if (supported_samplerates) {
    const int *p = supported_samplerates;
    int best = 0;
    int best_dist = INT_MAX;
    for (; *p; p++) {
      int dist = abs(c->sample_rate - *p);
      if (dist < best_dist) {
        best_dist = dist;
        best = *p;
      }
    }
    /* best is the closest supported sample rate (same as selected if best_dist == 0) */
    c->sample_rate = best;
  }

  if (of->oformat->flags & AVFMT_GLOBALHEADER) {
    c->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
  }

  int ret = avcodec_open2(c, codec, nullptr);

  if (ret < 0) {
    char error_str[AV_ERROR_MAX_STRING_SIZE];
    av_make_error_string(error_str, AV_ERROR_MAX_STRING_SIZE, ret);
    CLOG_ERROR(&LOG, "Couldn't initialize audio codec: %s", error_str);
    STRNCPY(error, ffmpeg_last_error());
    avcodec_free_context(&c);
    context->audio_codec = nullptr;
    return nullptr;
  }

  /* Need to prevent floating point exception when using VORBIS audio codec,
   * initialize this value in the same way as it's done in FFMPEG itself (sergey) */
  c->time_base.num = 1;
  c->time_base.den = c->sample_rate;

  if (c->codec->capabilities & AV_CODEC_CAP_VARIABLE_FRAME_SIZE) {
    /* If the audio format has a variable frame size, default to 1024.
     * This is because we won't try to encode any variable frame size.
     * 1024 seems to be a good compromise between size and speed.
     */
    context->audio_input_samples = 1024;
  }
  else {
    context->audio_input_samples = c->frame_size;
  }

  context->audio_deinterleave = av_sample_fmt_is_planar(c->sample_fmt);

  context->audio_sample_size = av_get_bytes_per_sample(c->sample_fmt);

  context->audio_input_buffer = (uint8_t *)av_malloc(context->audio_input_samples *
                                                     audio_channels * context->audio_sample_size);
  if (context->audio_deinterleave) {
    context->audio_deinterleave_buffer = (uint8_t *)av_malloc(
        context->audio_input_samples * audio_channels * context->audio_sample_size);
  }

  context->audio_time = 0.0f;

  avcodec_parameters_from_context(st->codecpar, c);

  return st;
}

#  ifdef WITH_AUDASPACE
/* Whether reading the next audio frame only depends on animation up to the given frame, and on
 * recorded values of Scenes used by Scene strips. */
static bool audio_frame_is_final(const MovieWriter *context, const int frame_final)
{
  if (frame_final == INT_MAX) {
    return true;
  }
  const int64_t last_sample = context->audio_mixdown_sample + context->audio_input_samples - 1;
  const double last_frame = double(last_sample) / context->audio_mixdown_rate *
                            context->audio_mixdown_fps;
  /* The audio is read in parts that are split at frame boundaries, each part reads animation at
   * its start, which is not after the last sample. Rounding up covers the single precision frame
   * computation of the audio reader. */
  return std::ceil(last_frame) + SOUND_ANIMATION_FRAMES_AHEAD <= frame_final &&
         BKE_sound_recording_references_recorded(
             *context->audio_recording, double(last_sample + 1) / context->audio_mixdown_rate);
}

/* The frame after whose evaluation the next audio frame used to be written, before writing waited
 * for later frames. Audio state that isn't animated is applied as it was at that frame. */
static int audio_frame_state_frame(const MovieWriter *context)
{
  const double fps = context->audio_mixdown_fps;
  int64_t frame = std::max(int64_t(context->audio_time_total * fps) - 1, int64_t(0));
  while (context->audio_time_total >= (frame + 1) / fps) {
    frame++;
  }
  return int(std::min(context->audio_start_frame + frame, int64_t(INT_MAX)));
}
#  endif

void write_audio_frames(MovieWriter *context, double to_pts, int frame_final)
{
#  ifdef WITH_AUDASPACE
  AVCodecContext *c = context->audio_codec;

  while (context->audio_stream) {
    if (context->audio_time_total >= to_pts) {
      break;
    }
    std::unique_lock lock = BKE_sound_recording_lock(*context->audio_recording);
    if (!audio_frame_is_final(context, frame_final)) {
      break;
    }
    if (!write_audio_frame(context, audio_frame_state_frame(context))) {
      context->write_failed = true;
      break;
    }
    context->audio_mixdown_sample += context->audio_input_samples;
    context->audio_time_total += double(context->audio_input_samples) / double(c->sample_rate);
    context->audio_time += double(context->audio_input_samples) / double(c->sample_rate);
  }
#  else
  UNUSED_VARS(context, to_pts, frame_final);
#  endif
}

}  // namespace blender

#endif /* WITH_FFMPEG */
