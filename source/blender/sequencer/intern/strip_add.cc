/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2009 Blender Authors
 * SPDX-FileCopyrightText: 2005-2006 Peter Schlaile <peter [at] schlaile [dot] de>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup sequencer
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "MEM_guardedalloc.h"

#include "DNA_mask_types.h"
#include "DNA_scene_types.h"
#include "DNA_sequence_types.h"
#include "DNA_sound_types.h"
#include "DNA_userdef_types.h"

#include "BLI_listbase.hh"
#include "BLI_math_base.hh"
#include "BLI_path_utils.hh"
#include "BLI_string.hh"
#include "BLI_string_utf8.hh"

#include "BKE_image.hh"
#include "BKE_layer.hh"
#include "BKE_lib_id.hh"
#include "BKE_main.hh"
#include "BKE_mask.hh"
#include "BKE_movieclip.hh"
#include "BKE_scene.hh"
#include "BKE_sound.hh"

#include "DEG_depsgraph_query.hh"

#include "IMB_colormanagement.hh"
#include "IMB_imbuf.hh"
#include "IMB_imbuf_types.hh"

#include "MOV_read.hh"

#include "SEQ_add.hh"
#include "SEQ_edit.hh"
#include "SEQ_relations.hh"
#include "SEQ_render.hh"
#include "SEQ_sequencer.hh"
#include "SEQ_time.hh"
#include "SEQ_transform.hh"
#include "SEQ_utils.hh"

#include "cache/movie_reader_cache.hh"
#include "effects/effects.hh"
#include "multiview.hh"
#include "proxy.hh"
#include "strip_time.hh"
#include "utils.hh"

namespace blender::seq {

int default_strip_length(const double scene_fps)
{
  return std::max(1, int(std::round(U.sequencer_default_strip_length * scene_fps)));
}

void add_load_data_init(LoadData *load_data,
                        const char *name,
                        const char *path,
                        const int start_frame,
                        const int channel)
{
  memset(load_data, 0, sizeof(LoadData));
  if (name != nullptr) {
    STRNCPY(load_data->name, name);
  }
  if (path != nullptr) {
    STRNCPY(load_data->path, path);
  }
  load_data->start_frame = start_frame;
  load_data->channel = channel;
}

static void strip_add_generic_update(Scene *scene, Strip *strip)
{
  strip_unique_name_set(scene, &scene->ed->seqbase, strip);
  /* Set effect time range values before cache invalidation. */
  strip_time_effect_range_set(scene, strip);
  relations_invalidate_cache(scene, strip);
  strip_lookup_invalidate(scene->ed);
  time_update_meta_strip_range(scene, lookup_meta_by_strip(scene->ed, strip));
}

static void strip_add_set_name(Scene *scene, Strip *strip, LoadData *load_data)
{
  if (load_data->name[0] != '\0') {
    edit_strip_name_set(scene, strip, load_data->name);
  }
  else {
    if (strip->type == STRIP_TYPE_SCENE) {
      edit_strip_name_set(scene, strip, load_data->scene->id.name + 2);
    }
    else if (strip->type == STRIP_TYPE_MOVIECLIP) {
      edit_strip_name_set(scene, strip, load_data->clip->id.name + 2);
    }
    else if (strip->type == STRIP_TYPE_MASK) {
      edit_strip_name_set(scene, strip, load_data->mask->id.name + 2);
    }
    else if (strip->is_effect()) {
      edit_strip_name_set(scene, strip, strip_give_name(strip));
    }
    else { /* Image, sound and movie. */
      edit_strip_name_set(scene, strip, load_data->name);
    }
  }
}

static void strip_add_set_view_transform(Scene *scene, Strip *strip, LoadData *load_data)
{
  const char *strip_colorspace = strip->data->colorspace_settings.name;

  if (load_data->flags & SEQ_LOAD_SET_VIEW_TRANSFORM) {
    const char *role_colorspace_byte;
    role_colorspace_byte = IMB_colormanagement_role_colorspace_name_get(COLOR_ROLE_DEFAULT_BYTE);

    if (STREQ(strip_colorspace, role_colorspace_byte)) {
      const ColorManagedDisplay *display = IMB_colormanagement_display_get_named(
          scene->display_settings.display_device);
      const char *default_view_transform =
          IMB_colormanagement_display_get_default_view_transform_name(display);
      STRNCPY_UTF8(scene->view_settings.view_transform, default_view_transform);
    }
  }
}

Strip *add_scene_strip(Scene *scene, ListBaseT<Strip> *seqbase, LoadData *load_data)
{
  Strip *strip = strip_alloc(
      seqbase, load_data->start_frame, load_data->channel, STRIP_TYPE_SCENE);
  strip->scene = load_data->scene;
  strip->scene_view_layer_name = BLI_strdup(BKE_view_layer_default_render(strip->scene)->name);
  strip->source_duration_set(load_data->scene->r.efra - load_data->scene->r.sfra + 1);
  id_us_ensure_real(id_cast<ID *>(load_data->scene));
  strip_add_set_name(scene, strip, load_data);
  strip_add_generic_update(scene, strip);
  return strip;
}

Strip *add_movieclip_strip(Scene *scene, ListBaseT<Strip> *seqbase, LoadData *load_data)
{
  Strip *strip = strip_alloc(
      seqbase, load_data->start_frame, load_data->channel, STRIP_TYPE_MOVIECLIP);
  strip->clip = load_data->clip;
  strip->source_duration_set(BKE_movieclip_get_duration(load_data->clip));
  id_us_ensure_real(id_cast<ID *>(load_data->clip));
  strip_add_set_name(scene, strip, load_data);
  strip_add_generic_update(scene, strip);
  return strip;
}

Strip *add_mask_strip(Scene *scene, ListBaseT<Strip> *seqbase, LoadData *load_data)
{
  Strip *strip = strip_alloc(seqbase, load_data->start_frame, load_data->channel, STRIP_TYPE_MASK);
  strip->mask = load_data->mask;
  strip->source_duration_set(BKE_mask_get_duration(load_data->mask));
  id_us_ensure_real(id_cast<ID *>(load_data->mask));
  strip_add_set_name(scene, strip, load_data);
  strip_add_generic_update(scene, strip);
  return strip;
}

Strip *add_effect_strip(Scene *scene, ListBaseT<Strip> *seqbase, LoadData *load_data)
{
  Strip *strip = strip_alloc(
      seqbase, load_data->start_frame, load_data->channel, load_data->effect.type);

  strip->flag |= SEQ_USE_EFFECT_DEFAULT_FADE;
  effect_ensure_initialized(strip);

  const int min_inputs = effect_type_get_min_num_inputs(load_data->effect.type);
  if (min_inputs != 0 || load_data->effect.type == STRIP_TYPE_COMPOSITOR) {
    strip->input1 = load_data->effect.input1;
    strip->input2 = load_data->effect.input2;
  }

  if (min_inputs == 1) {
    strip->blend_mode = strip->input1->blend_mode;
    strip->blend_opacity = strip->input1->blend_opacity;
  }

  if (strip->input1 == nullptr) {
    strip->source_duration_set(1); /* Effect is generator, set non zero length. */
    strip->flag |= SEQ_SINGLE_FRAME_CONTENT;
    strip->right_handle_set(scene, load_data->start_frame + load_data->effect.length);
  }

  strip_add_set_name(scene, strip, load_data);
  strip_add_generic_update(scene, strip);

  return strip;
}

void add_image_set_directory(Strip *strip, const char *dirpath)
{
  STRNCPY(strip->data->dirpath, dirpath);
}

void add_image_load_file(Scene *scene, Strip *strip, size_t strip_frame, const char *filename)
{
  StripElem *se = render_give_stripelem(scene, strip, strip->content_start() + strip_frame);
  STRNCPY(se->filename, filename);
}

void add_image_init_alpha_mode(Main *bmain, Scene *scene, Strip *strip)
{
  if (strip->data && strip->data->stripdata) {
    char filepath[FILE_MAX];
    ImBuf *ibuf;

    BLI_path_join(filepath, strip->data->dirpath, strip->data->stripdata->filename);
    BLI_path_abs(filepath, ID_BLEND_PATH(bmain, &scene->id));

    /* Initialize input color space. */
    if (strip->type == STRIP_TYPE_IMAGE) {
      ibuf = IMB_load_image_from_filepath(
          filepath, ImBufFlags::Test | ImBufFlags::AlphaDetect, &strip->data->colorspace_settings);

      /* Byte images are default to straight alpha, however sequencer
       * works in pre-multiply space, so mark strip to be pre-multiplied first. */
      strip->alpha_mode = SEQ_ALPHA_STRAIGHT;
      if (ibuf) {
        if (flag_is_set(ibuf->flags, ImBufFlags::AlphaPremul)) {
          strip->alpha_mode = SEQ_ALPHA_PREMUL;
        }

        IMB_freeImBuf(ibuf);
      }
    }
  }
}

Strip *add_image_strip(Main *bmain, Scene *scene, ListBaseT<Strip> *seqbase, LoadData *load_data)
{
  Strip *strip = strip_alloc(
      seqbase, load_data->start_frame, load_data->channel, STRIP_TYPE_IMAGE);
  strip->source_duration_set(load_data->image.count);
  StripData *data = strip->data;
  data->stripdata = MEM_new_array<StripElem>(load_data->image.count, "stripelem");
  data->stripdata_num = load_data->image.count;

  if (strip->source_duration() == 1) {
    strip->flag |= SEQ_SINGLE_FRAME_CONTENT;
  }

  /* Multiview settings. */
  if (load_data->use_multiview) {
    strip->flag |= SEQ_USE_VIEWS;
    strip->views_format = load_data->views_format;
  }
  if (load_data->stereo3d_format) {
    strip->stereo3d_format = MEM_new<Stereo3dFormat>("strip stereo3d format");
    *strip->stereo3d_format = *load_data->stereo3d_format;
  }

  /* Set initial scale based on load_data->fit_method. */
  char file_path[FILE_MAX];
  STRNCPY(file_path, load_data->path);
  BLI_path_abs(file_path, ID_BLEND_PATH(bmain, &scene->id));

  ImBuf *ibuf = IMB_load_image_from_filepath(
      file_path, ImBufFlags::ByteData | ImBufFlags::PoolPixels, &strip->data->colorspace_settings);
  if (ibuf != nullptr) {
    /* Set image resolution. Assume that all images in sequence are same size. This fields are only
     * informative. */
    StripElem *strip_elem = data->stripdata;
    for (int i = 0; i < load_data->image.count; i++) {
      strip_elem->orig_width = ibuf->x;
      strip_elem->orig_height = ibuf->y;
      strip_elem++;
    }

    set_scale_to_fit(strip, ibuf->x, ibuf->y, scene->r.xsch, scene->r.ysch, load_data->fit_method);
    IMB_freeImBuf(ibuf);
  }

  /* Adjust starting length of strip from handle to handle.
   * Note that this differs from the content `strip->len`, which is always 1 for single images. */
  if (seq::transform_single_image_check(strip)) {
    strip->right_handle_set(scene, load_data->start_frame + load_data->image.length);
  }

  strip_add_set_view_transform(scene, strip, load_data);
  strip_add_set_name(scene, strip, load_data);
  strip_add_generic_update(scene, strip);

  return strip;
}

#ifdef WITH_AUDASPACE

Strip *add_sound_strip(Main *bmain, Scene *scene, ListBaseT<Strip> *seqbase, LoadData *load_data)
{
  /* Handles relative paths. */
  bSound *sound = BKE_sound_new_file_exists(bmain, load_data->path, load_data->stream_index);
  SoundInfo info;
  bool sound_loaded = BKE_sound_info_get(bmain, sound, &info);

  if (!sound_loaded && !load_data->allow_invalid_file) {
    BKE_id_free_us(bmain, sound);
    return nullptr;
  }

  if (info.specs.channels == SOUND_CHANNELS_INVALID && !load_data->allow_invalid_file) {
    BKE_id_free_us(bmain, sound);
    return nullptr;
  }

  Strip *strip = strip_alloc(
      seqbase, load_data->start_frame, load_data->channel, STRIP_TYPE_SOUND);
  strip->sound = sound;
  strip->streamindex = load_data->stream_index;

  /* We round the frame duration as the audio sample lengths usually does not
   * line up with the video frames. Therefore we round this number to the
   * nearest frame as the audio track usually overshoots or undershoots the
   * end frame of the video by a little bit.
   * See #47135 for under shoot example. */
  strip->source_duration_set(
      std::max(1, int(round((info.length - sound->offset_time) * scene->frames_per_second()))));

  StripData *data = strip->data;
  /* We only need 1 element to store the filename. */
  StripElem *se = data->stripdata = MEM_new<StripElem>("stripelem");
  data->stripdata_num = 1;
  BLI_path_split_dir_file(load_data->path, data->dirpath, se->filename);

  if (strip->sound != nullptr) {
    if (load_data->flags & SEQ_LOAD_SOUND_MONO) {
      strip->sound->flags |= SOUND_FLAGS_MONO;
    }

    if (load_data->flags & SEQ_LOAD_SOUND_CACHE) {
      if (strip->sound) {
        strip->sound->flags |= SOUND_FLAGS_CACHING;
      }
    }

    /* Turn on Display Waveform by default. */
    strip->flag |= SEQ_AUDIO_DRAW_WAVEFORM;

    /* Turn on Preserve Pitch by default. */
    strip->flag |= SEQ_AUDIO_PITCH_CORRECTION;
  }

  strip_add_set_name(scene, strip, load_data);
  strip_add_generic_update(scene, strip);

  return strip;
}

#else   // WITH_AUDASPACE

Strip *add_sound_strip(Main * /*bmain*/,
                       Scene * /*scene*/,
                       ListBaseT<Strip> * /*seqbase*/,
                       LoadData * /*load_data*/)
{
  return nullptr;
}
#endif  // WITH_AUDASPACE

Strip *add_meta_strip(Scene *scene, ListBaseT<Strip> *seqbase, LoadData *load_data)
{
  /* Allocate strip. */
  Strip *strip_meta = strip_alloc(
      seqbase, load_data->start_frame, load_data->channel, STRIP_TYPE_META);

  /* Set name. */
  strip_add_set_name(scene, strip_meta, load_data);

  /* Set frames start and length. */
  strip_meta->start = load_data->start_frame;
  strip_meta->source_duration_set(1);

  strip_add_generic_update(scene, strip_meta);

  return strip_meta;
}

Strip *add_movie_strip(Main *bmain, Scene *scene, ListBaseT<Strip> *seqbase, LoadData *load_data)
{
  char filepath[sizeof(load_data->path)];
  STRNCPY(filepath, load_data->path);
  BLI_path_abs(filepath, ID_BLEND_PATH(bmain, &scene->id));

  ColorManagedColorspaceSettings colorspace_settings;
  bool is_multiview_loaded = false;
  const int totfiles = load_data->use_multiview ?
                           seq_multiview_num_files_get(scene, load_data->views_format) :
                           1;
  Array<MovieReaderPtr> anim_arr(totfiles);

  int orig_width = 0;
  int orig_height = 0;

  if (load_data->use_multiview && (load_data->views_format == R_IMF_VIEWS_INDIVIDUAL)) {
    char prefix[FILE_MAX];
    const char *ext = nullptr;
    int64_t j = 0;

    BKE_scene_multiview_view_prefix_get(scene, filepath, prefix, &ext);

    if (prefix[0] != '\0') {
      for (int i = 0; i < totfiles; i++) {
        char filepath_view[FILE_MAX];

        seq_multiview_name(scene, i, prefix, ext, filepath_view);
        /* Sequencer takes care of colorspace conversion of the result. The input is the best to be
         * kept unchanged for the performance reasons. */
        anim_arr[j].reset(MOV_open_valid_file(
            filepath_view, ImBufFlags::PoolPixels, 0, true, &colorspace_settings));

        if (anim_arr[j]) {
          seq_anim_add_suffix(scene, anim_arr[j].get(), i);
          j++;
        }
      }
      is_multiview_loaded = true;
    }
  }

  if (is_multiview_loaded == false) {
    /* Sequencer takes care of colorspace conversion of the result. The input is the best to be
     * kept unchanged for the performance reasons. */
    anim_arr[0].reset(MOV_open_valid_file(
        filepath, ImBufFlags::PoolPixels, load_data->stream_index, true, &colorspace_settings));
  }

  if (anim_arr[0] == nullptr && !load_data->allow_invalid_file) {
    return nullptr;
  }

  float video_fps = 0.0f;
  load_data->video_stream_start = 0.0;

  if (anim_arr[0] != nullptr) {
    short fps_num;
    float fps_denom;
    bool have_fps = MOV_get_fps_num_denom(anim_arr[0].get(), fps_num, fps_denom);
    if (have_fps) {
      video_fps = fps_num / fps_denom;
    }

    /* Adjust scene's frame rate settings to match. */
    if (have_fps && (load_data->flags & SEQ_LOAD_MOVIE_SYNC_FPS)) {
      scene->r.frs_sec = fps_num;
      scene->r.frs_sec_base = fps_denom;
      DEG_id_tag_update(&scene->id, ID_RECALC_AUDIO_FPS | ID_RECALC_SEQUENCER_STRIPS);
    }

    load_data->video_stream_start = MOV_get_start_offset_seconds(anim_arr[0].get());
  }

  Strip *strip = strip_alloc(
      seqbase, load_data->start_frame, load_data->channel, STRIP_TYPE_MOVIE);
  strip->streamindex = load_data->stream_index;

  /* Multiview settings. */
  if (load_data->use_multiview) {
    strip->flag |= SEQ_USE_VIEWS;
    strip->views_format = load_data->views_format;
  }
  if (load_data->stereo3d_format) {
    strip->stereo3d_format = MEM_new<Stereo3dFormat>("strip stereo3d format");
    *strip->stereo3d_format = *load_data->stereo3d_format;
  }

  if (anim_arr[0] != nullptr) {
    strip->source_duration_set(MOV_get_duration_frames(anim_arr[0].get()));

    movie_metadata_set_from_reader(*strip, *anim_arr[0]);

    /* Set initial scale based on load_data->fit_method. */
    orig_width = MOV_get_image_width(anim_arr[0].get());
    orig_height = MOV_get_image_height(anim_arr[0].get());
    set_scale_to_fit(
        strip, orig_width, orig_height, scene->r.xsch, scene->r.ysch, load_data->fit_method);

    float fps = MOV_get_fps(anim_arr[0].get());
    if (fps > 0.0f) {
      strip->media_playback_rate = fps;
    }
  }

  strip->source_duration_set(std::max(1, strip->source_duration()));
  if (load_data->adjust_playback_rate) {
    strip->flag |= SEQ_AUTO_PLAYBACK_RATE;
  }

  strip->data->colorspace_settings = colorspace_settings;

  StripData *data = strip->data;
  /* We only need 1 element for MOVIE strips. */
  StripElem *se;
  data->stripdata = se = MEM_new<StripElem>("stripelem");
  data->stripdata_num = 1;
  data->stripdata->orig_width = orig_width;
  data->stripdata->orig_height = orig_height;
  data->stripdata->orig_fps = video_fps;
  BLI_path_split_dir_file(load_data->path, data->dirpath, se->filename);

  strip_add_set_view_transform(scene, strip, load_data);
  strip_add_set_name(scene, strip, load_data);
  strip_add_generic_update(scene, strip);

  return strip;
}

static void add_reload_new_file_impl(
    Main *bmain, Scene *scene, Strip *strip, const bool lock_range, const bool source_changed)
{
  int prev_start_frame = 0, prev_end_frame = 0;
  /* NOTE: don't rename the strip, will break animation curves. */

  if (ELEM(strip->type,
           STRIP_TYPE_MOVIE,
           STRIP_TYPE_IMAGE,
           STRIP_TYPE_SOUND,
           STRIP_TYPE_SCENE,
           STRIP_TYPE_META,
           STRIP_TYPE_MOVIECLIP,
           STRIP_TYPE_MASK) == 0)
  {
    return;
  }

  if (lock_range) {
    /* keep so we don't have to move the actual start and end points (only the data) */
    prev_start_frame = strip->left_handle();
    prev_end_frame = strip->right_handle(scene);
  }

  switch (strip->type) {
    case STRIP_TYPE_IMAGE: {
      int new_len = strip->data->stripdata_num;
      new_len -= strip->anim_startofs;
      new_len -= strip->anim_endofs;
      new_len = std::max(new_len, 0);
      strip->source_duration_set(new_len);
      break;
    }
    case STRIP_TYPE_MOVIE: {
      if (source_changed) {
        /* The file may have changed on disk without changing the cache key. */
        movie_reader_cache_invalidate(*scene, *strip);
        movie_metadata_invalidate(*strip);
      }
      MovieReaderAccessor reader = movie_reader_cache_acquire_any(*scene, *strip);
      if (!reader) {
        return;
      }

      if (source_changed) {
        movie_metadata_set_from_reader(*strip, *reader.reader());
      }

      int new_len = MOV_get_duration_frames(reader.reader());

      new_len -= strip->anim_startofs;
      new_len -= strip->anim_endofs;
      new_len = std::max(new_len, 0);
      strip->source_duration_set(new_len);
      break;
    }
    case STRIP_TYPE_MOVIECLIP: {
      if (strip->clip == nullptr) {
        return;
      }

      int new_len = BKE_movieclip_get_duration(strip->clip);

      new_len -= strip->anim_startofs;
      new_len -= strip->anim_endofs;
      new_len = std::max(new_len, 0);
      strip->source_duration_set(new_len);
      break;
    }
    case STRIP_TYPE_MASK: {
      if (strip->mask == nullptr) {
        return;
      }
      int new_len = BKE_mask_get_duration(strip->mask);
      new_len -= strip->anim_startofs;
      new_len -= strip->anim_endofs;
      new_len = std::max(new_len, 0);
      strip->source_duration_set(new_len);
      break;
    }
    case STRIP_TYPE_SOUND: {
#ifdef WITH_AUDASPACE
      if (!strip->sound) {
        return;
      }
      int new_len = ceil(double(BKE_sound_get_length(bmain, strip->sound)) *
                         scene->frames_per_second());
      new_len -= strip->anim_startofs;
      new_len -= strip->anim_endofs;
      new_len = std::max(new_len, 0);
      strip->source_duration_set(new_len);
#else
      UNUSED_VARS(bmain);
      return;
#endif
      break;
    }
    case STRIP_TYPE_SCENE: {
      int new_len = (strip->scene) ? strip->scene->r.efra - strip->scene->r.sfra + 1 : 0;
      new_len -= strip->anim_startofs;
      new_len -= strip->anim_endofs;
      new_len = std::max(new_len, 0);
      strip->source_duration_set(new_len);
      break;
    }
    case STRIP_TYPE_META: {
      if (strip->seqbase.is_empty()) {
        break;
      }
      int min = MAXFRAME * 2;
      int max = -MAXFRAME * 2;
      for (Strip &child : strip->seqbase) {
        min = std::min(child.left_handle(), min);
        max = std::max(child.right_handle(scene), max);
      }
      int new_len = max - min;
      new_len -= strip->anim_startofs;
      new_len -= strip->anim_endofs;
      new_len = std::max(new_len, 0);
      strip->source_duration_set(new_len);
      break;
    }
    default:
      break;
  }

  if (source_changed) {
    free_strip_proxy(strip);
  }

  if (lock_range) {
    strip->handles_set(scene, prev_start_frame, prev_end_frame);
  }

  relations_invalidate_cache_raw(scene, strip);
}

void add_reload_new_file(Main *bmain, Scene *scene, Strip *strip, const bool lock_range)
{
  add_reload_new_file_impl(bmain, scene, strip, lock_range, true);
}

void add_update_source_duration(Main *bmain, Scene *scene, Strip *strip)
{
  add_reload_new_file_impl(bmain, scene, strip, false, false);
}

void add_movie_reload_if_needed(
    Main *bmain, Scene *scene, Strip *strip, bool *r_was_reloaded, bool *r_can_produce_frames)
{
  BLI_assert_msg(strip->type == STRIP_TYPE_MOVIE,
                 "This function is only implemented for movie strips.");

  if (movie_reader_cache_can_produce_frames(*scene, *strip)) {
    /* All good! */
    *r_was_reloaded = false;
    *r_can_produce_frames = true;
    return;
  }

  add_reload_new_file(bmain, scene, strip, true);
  *r_was_reloaded = true;
  *r_can_produce_frames = movie_reader_cache_can_produce_frames(*scene, *strip);
}

}  // namespace blender::seq
