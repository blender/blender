/* SPDX-FileCopyrightText: 2007 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edsnd
 */

#include <cstddef>
#include <cstdlib>
#include <cstring>

#include "MEM_guardedalloc.h"

#include "BLI_listbase.hh"
#include "BLI_path_utils.hh"
#include "BLI_string.hh"
#include "BLI_utildefines.hh"

#include "DNA_scene_types.h"
#include "DNA_sequence_types.h"
#include "DNA_sound_types.h"
#include "DNA_space_types.h"

#include "BKE_context.hh"
#include "BKE_fcurve.hh"
#include "BKE_global.hh"
#include "BKE_lib_id.hh"
#include "BKE_library.hh"
#include "BKE_main.hh"
#include "BKE_packedFile.hh"
#include "BKE_report.hh"
#include "BKE_scene.hh"
#include "BKE_scene_runtime.hh"
#include "BKE_sound.hh"

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "RNA_prototypes.hh"

#include "SEQ_iterator.hh"
#include "SEQ_sequencer.hh"

#include "UI_interface.hh"
#include "UI_interface_layout.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#ifdef WITH_AUDASPACE
#  include <file/IWriter.h>
#endif

#include "DEG_depsgraph_query.hh"

#include "ED_sound.hh"
#include "ED_util.hh"

namespace blender {

/******************** open sound operator ********************/

static void sound_open_cancel(bContext * /*C*/, wmOperator *op)
{
  MEM_delete(static_cast<PropertyPointerRNA *>(op->customdata));
  op->customdata = nullptr;
}

static void sound_open_init(bContext *C, wmOperator *op)
{
  PropertyPointerRNA *pprop;

  op->customdata = pprop = MEM_new<PropertyPointerRNA>(__func__);
  ui::context_active_but_prop_get_templateID(C, &pprop->ptr, &pprop->prop);
}

#ifdef WITH_AUDASPACE
static wmOperatorStatus sound_open_exec(bContext *C, wmOperator *op)
{
  char filepath[FILE_MAX];
  bSound *sound;
  PropertyPointerRNA *pprop;
  Main *bmain = CTX_data_main(C);

  RNA_string_get(op->ptr, "filepath", filepath);
  sound = BKE_sound_new_file_exists(bmain, filepath);

  if (!op->customdata) {
    sound_open_init(C, op);
  }

  if (RNA_boolean_get(op->ptr, "mono")) {
    sound->flags |= SOUND_FLAGS_MONO;
  }

  if (RNA_boolean_get(op->ptr, "cache")) {
    sound->flags |= SOUND_FLAGS_CACHING;
  }

  /* hook into UI */
  pprop = static_cast<PropertyPointerRNA *>(op->customdata);

  if (pprop->prop) {
    /* when creating new ID blocks, use is already 1, but RNA
     * pointer use also increases user, so this compensates it */
    id_us_min(&sound->id);

    PointerRNA idptr = RNA_id_pointer_create(&sound->id);
    RNA_property_pointer_set(&pprop->ptr, pprop->prop, idptr, nullptr);
    RNA_property_update(C, &pprop->ptr, pprop->prop);
  }

  DEG_relations_tag_update(bmain);

  MEM_delete(pprop);
  return OPERATOR_FINISHED;
}

#else /* WITH_AUDASPACE */

static wmOperatorStatus sound_open_exec(bContext * /*C*/, wmOperator *op)
{
  BKE_report(op->reports, RPT_ERROR, "Compiled without sound support");

  return OPERATOR_CANCELLED;
}

#endif

static wmOperatorStatus sound_open_invoke(bContext *C, wmOperator *op, const wmEvent *event)
{
  if (RNA_struct_property_is_set(op->ptr, "filepath")) {
    return sound_open_exec(C, op);
  }

  sound_open_init(C, op);

  return WM_operator_filesel(C, op, event);
}

static void SOUND_OT_open(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Open Sound";
  ot->description = "Load a sound file";
  ot->idname = "SOUND_OT_open";

  /* API callbacks. */
  ot->exec = sound_open_exec;
  ot->invoke = sound_open_invoke;
  ot->cancel = sound_open_cancel;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* properties */
  WM_operator_properties_filesel(ot,
                                 FILE_TYPE_FOLDER | FILE_TYPE_SOUND | FILE_TYPE_MOVIE,
                                 FILE_SPECIAL,
                                 FILE_OPENFILE,
                                 WM_FILESEL_FILEPATH | WM_FILESEL_RELPATH,
                                 FILE_DEFAULTDISPLAY,
                                 FILE_SORT_DEFAULT);
  rna::StructBuilder srna = ot->srna;
  srna.add_bool("cache").label("Cache").description("Cache the sound in memory");
  srna.add_bool("mono").label("Mono").description("Merge all the sound's channels into one");
}

static void SOUND_OT_open_mono(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Open Sound Mono";
  ot->description = "Load a sound file as mono";
  ot->idname = "SOUND_OT_open_mono";

  /* API callbacks. */
  ot->exec = sound_open_exec;
  ot->invoke = sound_open_invoke;
  ot->cancel = sound_open_cancel;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* properties */
  WM_operator_properties_filesel(ot,
                                 FILE_TYPE_FOLDER | FILE_TYPE_SOUND | FILE_TYPE_MOVIE,
                                 FILE_SPECIAL,
                                 FILE_OPENFILE,
                                 WM_FILESEL_FILEPATH | WM_FILESEL_RELPATH,
                                 FILE_DEFAULTDISPLAY,
                                 FILE_SORT_DEFAULT);
  rna::StructBuilder srna = ot->srna;
  srna.add_bool("cache").label("Cache").description("Cache the sound in memory");
  srna.add_bool("mono").label("Mono").description("Mixdown the sound to mono").default_value(true);
}

/* ******************************************************* */

static void sound_update_animation_flags(Scene *scene);

static bool sound_update_animation_flags_fn(Strip *strip, void *user_data)
{
  const FCurve *fcu;
  Scene *scene = static_cast<Scene *>(user_data);
  bool driven;

  fcu = id_data_find_fcurve(&scene->id, strip, RNA_Strip, "volume", 0, &driven);
  if (fcu || driven) {
    strip->flag |= SEQ_AUDIO_VOLUME_ANIMATED;
  }
  else {
    strip->flag &= ~SEQ_AUDIO_VOLUME_ANIMATED;
  }

  fcu = id_data_find_fcurve(&scene->id, strip, RNA_Strip, "pitch", 0, &driven);
  if (fcu || driven) {
    strip->flag |= SEQ_AUDIO_PITCH_ANIMATED;
  }
  else {
    strip->flag &= ~SEQ_AUDIO_PITCH_ANIMATED;
  }

  fcu = id_data_find_fcurve(&scene->id, strip, RNA_Strip, "pan", 0, &driven);
  if (fcu || driven) {
    strip->flag |= SEQ_AUDIO_PAN_ANIMATED;
  }
  else {
    strip->flag &= ~SEQ_AUDIO_PAN_ANIMATED;
  }

  if (strip->type == STRIP_TYPE_SCENE) {
    /* TODO(sergey): For now we do manual recursion into the scene strips,
     * but perhaps it should be covered by recursive_apply?
     */
    sound_update_animation_flags(strip->scene);
  }

  return true;
}

static void sound_update_animation_flags(Scene *scene)
{
  const FCurve *fcu;
  bool driven;

  if (scene->id.tag & ID_TAG_DOIT) {
    return;
  }
  scene->id.tag |= ID_TAG_DOIT;

  if (scene->ed != nullptr) {
    seq::foreach_strip(&scene->ed->seqbase, sound_update_animation_flags_fn, scene);
  }

  fcu = id_data_find_fcurve(&scene->id, scene, RNA_Scene, "audio_volume", 0, &driven);
  if (fcu || driven) {
    scene->audio.flag |= AUDIO_VOLUME_ANIMATED;
  }
  else {
    scene->audio.flag &= ~AUDIO_VOLUME_ANIMATED;
  }
}

static wmOperatorStatus sound_update_animation_flags_exec(bContext *C, wmOperator * /*op*/)
{
  Scene *scene = CTX_data_scene(C);

  BKE_main_id_tag_idcode(CTX_data_main(C), ID_SCE, ID_TAG_DOIT, false);
  sound_update_animation_flags(CTX_data_scene(C));
  DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS);
  return OPERATOR_FINISHED;
}

static void SOUND_OT_update_animation_flags(wmOperatorType *ot)
{
  /*
   * This operator is needed to set a correct state of the sound animation
   * System. Unfortunately there's no really correct place to call the exec
   * function, that's why I made it an operator that's only visible in the
   * search menu. Apart from that the bake animation operator calls it too.
   */

  /* identifiers */
  ot->name = "Update Animation";
  ot->description = "Update animation flags";
  ot->idname = "SOUND_OT_update_animation_flags";

  /* API callbacks. */
  ot->exec = sound_update_animation_flags_exec;

  /* flags */
  ot->flag = OPTYPE_REGISTER;
}

/* ******************************************************* */

static wmOperatorStatus sound_bake_animation_exec(bContext *C, wmOperator *op)
{
  Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  /* NOTE: We will be forcefully evaluating dependency graph at every frame, so no need to ensure
   * current scene state is evaluated as it will be lost anyway. */
  Depsgraph *depsgraph = CTX_data_depsgraph_pointer(C);

  /* A Mixdown of the Scene reads the animation that is replaced, stop it first. */
  WM_jobs_kill_type(CTX_wm_manager(C), scene, WM_JOB_TYPE_SOUND_MIXDOWN);

  sound_update_animation_flags_exec(C, nullptr);
  if (!BKE_sound_bake_animation(bmain, scene, depsgraph, scene->r.sfra, scene->r.efra)) {
    BKE_report(op->reports,
               RPT_ERROR,
               "Cannot update the audio animation cache while it is used for rendering");
    return OPERATOR_CANCELLED;
  }

  return OPERATOR_FINISHED;
}

static void SOUND_OT_bake_animation(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Update Animation Cache";
  ot->description = "Update the audio animation cache";
  ot->idname = "SOUND_OT_bake_animation";

  /* API callbacks. */
  ot->exec = sound_bake_animation_exec;

  /* flags */
  ot->flag = OPTYPE_REGISTER;
}

/******************** mixdown operator ********************/

#ifdef WITH_AUDASPACE
static bool sound_mixdown_progress(float progress, void *data)
{
  wmJobWorkerStatus *worker_status = static_cast<wmJobWorkerStatus *>(data);
  worker_status->progress = progress;
  worker_status->do_update = true;
  return G.is_break == false && worker_status->stop == false;
}

struct SoundMixdownJobData {
  wmWindowManager *wm = nullptr;
  bool interface_locked = false;

  Scene *scene_eval = nullptr;
  std::string filepath;
  aud::Container container{};
  aud::Codec codec{};
  aud::DeviceSpecs specs{};
  int bitrate = 0;
  int accuracy = 0;
  bool split = false;
  /* The job reads the audio animation of the Scene, changes only mark it as outdated. */
  std::shared_ptr<bke::SoundAnimationUse> animation_use;

  bool succeeded = false;
  std::string error_message;
};

static void sound_mixdown_startjob(void *customdata, wmJobWorkerStatus *worker_status)
{
  SoundMixdownJobData *mixdown_job_data = static_cast<SoundMixdownJobData *>(customdata);

  Scene *scene_eval = mixdown_job_data->scene_eval;
  const char *filepath = mixdown_job_data->filepath.c_str();
  aud::Container container = mixdown_job_data->container;
  aud::Codec codec = mixdown_job_data->codec;
  int bitrate = mixdown_job_data->bitrate;
  int accuracy = mixdown_job_data->accuracy;
  aud::DeviceSpecs specs = mixdown_job_data->specs;
  bool split = mixdown_job_data->split;

  const double fps = scene_eval->frames_per_second();
  const int start_frame = scene_eval->r.sfra;
  const int end_frame = scene_eval->r.efra;

  std::string error_message;
  bool result = bke::sound_mixdown(scene_eval->runtime->audio.sound_scene,
                                   start_frame * specs.rate / fps,
                                   (end_frame - start_frame + 1) * specs.rate / fps,
                                   accuracy,
                                   filepath,
                                   specs,
                                   container,
                                   codec,
                                   bitrate,
                                   split,
                                   error_message,
                                   sound_mixdown_progress,
                                   worker_status);

  BKE_sound_reset_scene_specs(scene_eval);
  /* Also in background mode, where the job doesn't end. */
  mixdown_job_data->animation_use.reset();

  mixdown_job_data->succeeded = result;
  mixdown_job_data->error_message = error_message;
}

static void sound_mixdown_endjob_ex(SoundMixdownJobData *mixdown_job_data, ReportList *reports)
{
  if (mixdown_job_data->interface_locked) {
    WM_locked_interface_set(mixdown_job_data->wm, false);
  }

  if (!mixdown_job_data->succeeded) {
    if (reports) {
      BKE_report(reports, RPT_ERROR, mixdown_job_data->error_message.c_str());
    }
    else {
      WM_global_report(RPT_ERROR, mixdown_job_data->error_message.c_str());
    }
  }
}

static void sound_mixdown_endjob(void *customdata)
{
  SoundMixdownJobData *mixdown_job_data = static_cast<SoundMixdownJobData *>(customdata);
  sound_mixdown_endjob_ex(mixdown_job_data, nullptr);
}
#endif

static wmOperatorStatus sound_mixdown_exec(bContext *C, wmOperator *op)
{
#ifdef WITH_AUDASPACE
  if (!RNA_struct_property_is_set_ex(op->ptr, "filepath", false)) {
    BKE_report(op->reports, RPT_ERROR, "No filepath given");
    return OPERATOR_CANCELLED;
  }

  char filepath[FILE_MAX];
  Depsgraph *depsgraph = CTX_data_ensure_evaluated_depsgraph(C);
  Scene *scene_eval = DEG_get_evaluated_scene(depsgraph);
  Main *bmain = CTX_data_main(C);
  wmWindowManager *wm = CTX_wm_manager(C);

  int bitrate, accuracy;
  aud::DeviceSpecs specs;

  if (sound_bake_animation_exec(C, op) == OPERATOR_CANCELLED) {
    return OPERATOR_CANCELLED;
  }

  RNA_string_get(op->ptr, "filepath", filepath);
  bitrate = RNA_int_get(op->ptr, "bitrate") * 1000;
  accuracy = RNA_int_get(op->ptr, "accuracy");
  specs.format = RNA_enum_get<aud::SampleFormat>(op->ptr, "format");
  aud::Container container = RNA_enum_get<aud::Container>(op->ptr, "container");
  aud::Codec codec = RNA_enum_get<aud::Codec>(op->ptr, "codec");
  bool split = RNA_boolean_get(op->ptr, "split_channels");
  specs.channels = RNA_enum_get<aud::Channels>(op->ptr, "channels");
  specs.rate = RNA_int_get(op->ptr, "mixrate");

  BLI_path_abs(filepath, BKE_main_blendfile_path(bmain));

  SoundMixdownJobData *mixdown_job_data = MEM_new<SoundMixdownJobData>(__func__);
  mixdown_job_data->wm = wm;
  mixdown_job_data->scene_eval = scene_eval;
  mixdown_job_data->filepath = filepath;
  mixdown_job_data->container = container;
  mixdown_job_data->codec = codec;
  mixdown_job_data->specs = specs;
  mixdown_job_data->bitrate = bitrate;
  mixdown_job_data->accuracy = accuracy;
  mixdown_job_data->split = split;
  mixdown_job_data->animation_use = BKE_sound_audio_animation_use(scene_eval);

  if (scene_eval->r.use_lock_interface) {
    WM_locked_interface_set(mixdown_job_data->wm, true);
    /* Save the state in the main thread to avoid any issues if the user messes with the setting
     * during rendering. */
    mixdown_job_data->interface_locked = true;
  }

  if (op->flag & OP_IS_INVOKE) {
    /* Non blocking call. For when the operator has been called from the GUI. */
    wmJob *wm_job = WM_jobs_get(wm,
                                CTX_wm_window(C),
                                CTX_data_scene(C),
                                "Rendering Audio...",
                                WM_JOB_PROGRESS,
                                WM_JOB_TYPE_SOUND_MIXDOWN);

    WM_jobs_customdata_set(wm_job, mixdown_job_data, [](void *j) {
      MEM_delete(static_cast<SoundMixdownJobData *>(j));
    });
    WM_jobs_timer(wm_job, 0.1, NC_SCENE | ND_SEQUENCER, NC_SCENE | ND_SEQUENCER);
    WM_jobs_callbacks(wm_job, sound_mixdown_startjob, nullptr, nullptr, sound_mixdown_endjob);

    WM_jobs_start(wm, wm_job);
  }
  else {
    /* This is called directly from the exec operator, this operation is now blocking. */
    wmJobWorkerStatus worker_status = {};

    sound_mixdown_startjob(mixdown_job_data, &worker_status);
    sound_mixdown_endjob_ex(mixdown_job_data, op->reports);
    const bool succeeded = mixdown_job_data->succeeded;

    MEM_delete(mixdown_job_data);

    if (!succeeded) {
      return OPERATOR_CANCELLED;
    }
  }

#else  /* WITH_AUDASPACE */
  (void)C;
  (void)op;
#endif /* WITH_AUDASPACE */
  return OPERATOR_FINISHED;
}

#ifdef WITH_AUDASPACE
static const EnumPropertyItem container_items[] = {
#  ifdef WITH_FFMPEG
    {aud::CONTAINER_AAC, "AAC", 0, "AAC", "Advanced Audio Coding"},
    {aud::CONTAINER_AC3, "AC3", 0, "AC3", "Dolby Digital ATRAC 3"},
#  endif
    {aud::CONTAINER_FLAC, "FLAC", 0, "FLAC", "Free Lossless Audio Codec"},
#  ifdef WITH_FFMPEG
    {aud::CONTAINER_MATROSKA, "MATROSKA", 0, "MKV", "Matroska"},
    {aud::CONTAINER_MP2, "MP2", 0, "MP2", "MPEG-1 Audio Layer II"},
    {aud::CONTAINER_MP3, "MP3", 0, "MP3", "MPEG-2 Audio Layer III"},
#  endif
    {aud::CONTAINER_OGG, "OGG", 0, "OGG", "Xiph.Org Ogg Container"},
    {aud::CONTAINER_WAV, "WAV", 0, "WAV", "Waveform Audio File Format"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const char *snd_ext_sound[] = {
    ".ac3",
    ".flac",
    ".mkv",
    ".mp2",
    ".mp3",
    ".ogg",
    ".wav",
    ".aac",
    nullptr,
};

static bool sound_mixdown_check(bContext * /*C*/, wmOperator *op)
{
  aud::Container container = RNA_enum_get<aud::Container>(op->ptr, "container");

  const char *extension = nullptr;

  const EnumPropertyItem *item = container_items;
  while (item->identifier != nullptr) {
    if (item->value == container) {
      const char **ext = snd_ext_sound;
      while (*ext != nullptr) {
        if (STRCASEEQ(*ext + 1, item->name)) {
          extension = *ext;
          break;
        }

        ext++;
      }
    }
    item++;
  }

  if (extension) {
    PropertyRNA *prop;
    char filepath[FILE_MAX];

    int check;

    prop = RNA_struct_find_property(op->ptr, "filepath");
    RNA_property_string_get(op->ptr, prop, filepath);

    if (BLI_path_extension_check_array(filepath, snd_ext_sound)) {
      check = BLI_path_extension_replace(filepath, extension);
    }
    else {
      check = BLI_path_extension_ensure(filepath, extension);
    }

    if (!check) {
      return check;
    }

    RNA_property_string_set(op->ptr, prop, filepath);
    return true;
  }

  return false;
}

#endif /* WITH_AUDASPACE */

static wmOperatorStatus sound_mixdown_invoke(bContext *C, wmOperator *op, const wmEvent *event)
{
  if (RNA_struct_property_is_set(op->ptr, "filepath")) {
    return sound_mixdown_exec(C, op);
  }

  return WM_operator_filesel(C, op, event);
}

#ifdef WITH_AUDASPACE

static bool sound_mixdown_draw_check_prop(PointerRNA * /*ptr*/,
                                          PropertyRNA *prop,
                                          void * /*user_data*/)
{
  const char *prop_id = RNA_property_identifier(prop);
  return !STR_ELEM(prop_id, "filepath", "directory", "filename");
}

static void sound_mixdown_draw(bContext *C, wmOperator *op)
{
  static const EnumPropertyItem pcm_format_items[] = {
      {aud::FORMAT_U8, "U8", 0, "U8", "8-bit unsigned"},
      {aud::FORMAT_S16, "S16", 0, "S16", "16-bit signed"},
#  ifdef WITH_SNDFILE
      {aud::FORMAT_S24, "S24", 0, "S24", "24-bit signed"},
#  endif
      {aud::FORMAT_S32, "S32", 0, "S32", "32-bit signed"},
      {aud::FORMAT_FLOAT32, "F32", 0, "F32", "32-bit floating-point"},
      {aud::FORMAT_FLOAT64, "F64", 0, "F64", "64-bit floating-point"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem mp3_format_items[] = {
      {aud::FORMAT_S16, "S16", 0, "S16", "16-bit signed"},
      {aud::FORMAT_S32, "S32", 0, "S32", "32-bit signed"},
      {0, nullptr, 0, nullptr, nullptr},
  };

#  ifdef WITH_SNDFILE
  static const EnumPropertyItem flac_format_items[] = {
      {aud::FORMAT_S16, "S16", 0, "S16", "16-bit signed"},
      {aud::FORMAT_S24, "S24", 0, "S24", "24-bit signed"},
      {0, nullptr, 0, nullptr, nullptr},
  };
#  endif

  static const EnumPropertyItem all_codec_items[] = {
      {aud::CODEC_AAC, "AAC", 0, "AAC", "Advanced Audio Coding"},
      {aud::CODEC_AC3, "AC3", 0, "AC3", "Dolby Digital ATRAC 3"},
      {aud::CODEC_FLAC, "FLAC", 0, "FLAC", "Free Lossless Audio Codec"},
      {aud::CODEC_MP2, "MP2", 0, "MP2", "MPEG-1 Audio Layer II"},
      {aud::CODEC_MP3, "MP3", 0, "MP3", "MPEG-2 Audio Layer III"},
      {aud::CODEC_PCM, "PCM", 0, "PCM", "Pulse Code Modulation (RAW)"},
      {aud::CODEC_OPUS, "OPUS", 0, "Opus", "Opus Interactive Audio Codec"},
      {aud::CODEC_VORBIS, "VORBIS", 0, "Vorbis", "Xiph.Org Vorbis Codec"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem ogg_codec_items[] = {
      {aud::CODEC_FLAC, "FLAC", 0, "FLAC", "Free Lossless Audio Codec"},
      {aud::CODEC_OPUS, "OPUS", 0, "Opus", "Opus Interactive Audio Codec"},
      {aud::CODEC_VORBIS, "VORBIS", 0, "Vorbis", "Xiph.Org Vorbis Codec"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  ui::Layout &layout = *op->layout;
  wmWindowManager *wm = CTX_wm_manager(C);
  PropertyRNA *prop_format;
  PropertyRNA *prop_codec;
  PropertyRNA *prop_bitrate;

  layout.use_property_split_set(true);
  layout.use_property_decorate_set(false);

  aud::Container container = RNA_enum_get<aud::Container>(op->ptr, "container");
  aud::Codec codec = RNA_enum_get<aud::Codec>(op->ptr, "codec");

  prop_format = RNA_struct_find_property(op->ptr, "format");
  prop_codec = RNA_struct_find_property(op->ptr, "codec");
  prop_bitrate = RNA_struct_find_property(op->ptr, "bitrate");

  rna::PropertyBuilder(prop_bitrate).hidden(false);
  rna::PropertyBuilder(prop_codec).hidden();
  rna::PropertyBuilder(prop_format).hidden();

  switch (container) {
    case aud::CONTAINER_AAC:
      rna::EnumPropertyBuilder(prop_codec).items(all_codec_items);
      RNA_enum_set(op->ptr, "codec", aud::CODEC_AAC);
      RNA_enum_set(op->ptr, "format", aud::FORMAT_FLOAT32);
      break;
    case aud::CONTAINER_AC3:
      rna::EnumPropertyBuilder(prop_codec).items(all_codec_items);
      RNA_enum_set(op->ptr, "codec", aud::CODEC_AC3);
      RNA_enum_set(op->ptr, "format", aud::FORMAT_FLOAT32);
      break;
    case aud::CONTAINER_FLAC:
      rna::PropertyBuilder(prop_bitrate).hidden();
      rna::EnumPropertyBuilder(prop_codec).items(all_codec_items);
      RNA_enum_set(op->ptr, "codec", aud::CODEC_FLAC);
#  ifdef WITH_SNDFILE
      rna::PropertyBuilder(prop_format).hidden(false);
      rna::EnumPropertyBuilder(prop_format).items(flac_format_items);
#  else
      RNA_enum_set(op->ptr, "format", aud::FORMAT_S16);
#  endif
      break;
    case aud::CONTAINER_MATROSKA:
      rna::PropertyBuilder(prop_codec).hidden(false);
      rna::EnumPropertyBuilder(prop_codec).items(all_codec_items);

      switch (codec) {
        case aud::CODEC_AAC:
          RNA_enum_set(op->ptr, "format", aud::FORMAT_S16);
          break;
        case aud::CODEC_AC3:
          RNA_enum_set(op->ptr, "format", aud::FORMAT_FLOAT32);
          break;
        case aud::CODEC_FLAC:
          rna::PropertyBuilder(prop_bitrate).hidden();
          RNA_enum_set(op->ptr, "format", aud::FORMAT_S16);
          break;
        case aud::CODEC_MP2:
          RNA_enum_set(op->ptr, "format", aud::FORMAT_S16);
          break;
        case aud::CODEC_MP3:
          rna::EnumPropertyBuilder(prop_format).items(mp3_format_items);
          rna::PropertyBuilder(prop_format).hidden(false);
          break;
        case aud::CODEC_PCM:
          rna::PropertyBuilder(prop_bitrate).hidden();
          rna::EnumPropertyBuilder(prop_format).items(pcm_format_items);
          rna::PropertyBuilder(prop_format).hidden(false);
          break;
        case aud::CODEC_VORBIS:
          RNA_enum_set(op->ptr, "format", aud::FORMAT_S16);
          break;
        default:
          break;
      }

      break;
    case aud::CONTAINER_MP2:
      RNA_enum_set(op->ptr, "format", aud::FORMAT_S16);
      RNA_enum_set(op->ptr, "codec", aud::CODEC_MP2);
      rna::EnumPropertyBuilder(prop_codec).items(all_codec_items);
      break;
    case aud::CONTAINER_MP3:
      rna::PropertyBuilder(prop_format).hidden(false);
      rna::EnumPropertyBuilder(prop_format).items(mp3_format_items);
      rna::EnumPropertyBuilder(prop_codec).items(all_codec_items);
      RNA_enum_set(op->ptr, "codec", aud::CODEC_MP3);
      break;
    case aud::CONTAINER_OGG:
      rna::PropertyBuilder(prop_codec).hidden(false);
      rna::EnumPropertyBuilder(prop_codec).items(ogg_codec_items);
      RNA_enum_set(op->ptr, "format", aud::FORMAT_S16);
      break;
    case aud::CONTAINER_WAV:
      rna::PropertyBuilder(prop_bitrate).hidden();
      rna::PropertyBuilder(prop_format).hidden(false);
      rna::EnumPropertyBuilder(prop_format).items(pcm_format_items);
      rna::EnumPropertyBuilder(prop_codec).items(all_codec_items);
      RNA_enum_set(op->ptr, "codec", aud::CODEC_PCM);
      break;
    default:
      break;
  }

  PointerRNA ptr = RNA_pointer_create_discrete(&wm->id, op->type->srna, op->properties);

  /* main draw call */
  uiDefAutoButsRNA(&layout,
                   &ptr,
                   sound_mixdown_draw_check_prop,
                   nullptr,
                   nullptr,
                   ui::BUT_LABEL_ALIGN_NONE,
                   false);
}
#endif /* WITH_AUDASPACE */

static void SOUND_OT_mixdown(wmOperatorType *ot)
{
#ifdef WITH_AUDASPACE
  static const EnumPropertyItem format_items[] = {
      {aud::FORMAT_U8, "U8", 0, "U8", "8-bit unsigned"},
      {aud::FORMAT_S16, "S16", 0, "S16", "16-bit signed"},
      {aud::FORMAT_S24, "S24", 0, "S24", "24-bit signed"},
      {aud::FORMAT_S32, "S32", 0, "S32", "32-bit signed"},
      {aud::FORMAT_FLOAT32, "F32", 0, "F32", "32-bit floating-point"},
      {aud::FORMAT_FLOAT64, "F64", 0, "F64", "64-bit floating-point"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem codec_items[] = {
#  ifdef WITH_FFMPEG
      {aud::CODEC_AAC, "AAC", 0, "AAC", "Advanced Audio Coding"},
      {aud::CODEC_AC3, "AC3", 0, "AC3", "Dolby Digital ATRAC 3"},
#  endif
      {aud::CODEC_FLAC, "FLAC", 0, "FLAC", "Free Lossless Audio Codec"},
#  ifdef WITH_FFMPEG
      {aud::CODEC_MP2, "MP2", 0, "MP2", "MPEG-1 Audio Layer II"},
      {aud::CODEC_MP3, "MP3", 0, "MP3", "MPEG-2 Audio Layer III"},
#  endif
      {aud::CODEC_PCM, "PCM", 0, "PCM", "Pulse Code Modulation (RAW)"},
      {aud::CODEC_VORBIS, "VORBIS", 0, "Vorbis", "Xiph.Org Vorbis Codec"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem channel_items[] = {
      {aud::CHANNELS_MONO, "MONO", 0, "Mono", "Single audio channel"},
      {aud::CHANNELS_STEREO, "STEREO", 0, "Stereo", "Stereo audio channels"},
      {aud::CHANNELS_STEREO_LFE, "STEREO_LFE", 0, "Stereo LFE", "Stereo with LFE channel"},
      {aud::CHANNELS_SURROUND4, "SURROUND4", 0, "4 Channels", "4 channel surround sound"},
      {aud::CHANNELS_SURROUND5, "SURROUND5", 0, "5 Channels", "5 channel surround sound"},
      {aud::CHANNELS_SURROUND51, "SURROUND51", 0, "5.1 Surround", "5.1 surround sound"},
      {aud::CHANNELS_SURROUND61, "SURROUND61", 0, "6.1 Surround", "6.1 surround sound"},
      {aud::CHANNELS_SURROUND71, "SURROUND71", 0, "7.1 Surround", "7.1 surround sound"},
      {0, nullptr, 0, nullptr, nullptr}};

#endif /* WITH_AUDASPACE */

  /* identifiers */
  ot->name = "Mixdown";
  ot->description = "Mix the scene's audio to a sound file";
  ot->idname = "SOUND_OT_mixdown";

  /* API callbacks. */
  ot->exec = sound_mixdown_exec;
  ot->invoke = sound_mixdown_invoke;

#ifdef WITH_AUDASPACE
  ot->check = sound_mixdown_check;
  ot->ui = sound_mixdown_draw;
#endif
  /* flags */
  ot->flag = OPTYPE_REGISTER;

  /* properties */
  WM_operator_properties_filesel(ot,
                                 FILE_TYPE_FOLDER | FILE_TYPE_SOUND,
                                 FILE_SPECIAL,
                                 FILE_SAVE,
                                 WM_FILESEL_FILEPATH | WM_FILESEL_RELPATH | WM_FILESEL_SHOW_PROPS,
                                 FILE_DEFAULTDISPLAY,
                                 FILE_SORT_DEFAULT);
  rna::StructBuilder srna = ot->srna;
#ifdef WITH_AUDASPACE
  srna.add_int("accuracy")
      .label("Accuracy")
      .description(
          "Sample accuracy, important for animation data (the lower the value, the more accurate)")
      .default_value(1024)
      .range(1, 16777216);
  srna.add_enum("container")
      .label("Container")
      .description("File format")
      .items(container_items)
      .default_value(aud::CONTAINER_FLAC);
  srna.add_enum("codec")
      .label("Codec")
      .description("Audio Codec")
      .items(codec_items)
      .default_value(aud::CODEC_FLAC);
  srna.add_enum("channels")
      .label("Channels")
      .description("Audio channel count")
      .items(channel_items)
      .default_value(aud::CHANNELS_STEREO);
  srna.add_enum("format")
      .label("Format")
      .description("Sample format")
      .items(format_items)
      .default_value(aud::FORMAT_S16);
  srna.add_int("mixrate")
      .label("Sample Rate")
      .description("Sample rate in samples/s")
      .default_value(48000)
      .range(8000, 192000);
  srna.add_int("bitrate")
      .label("Bitrate")
      .description("Bitrate in kbit/s")
      .default_value(192)
      .range(32, 512);
  srna.add_bool("split_channels")
      .label("Split channels")
      .description("Each channel will be rendered into a mono file");
#endif /* WITH_AUDASPACE */
}

/* ******************************************************* */

static bool sound_poll(bContext *C)
{
  Editing *ed = seq::editing_get(CTX_data_sequencer_scene(C));

  if (!ed || !ed->act_strip || ed->act_strip->type != STRIP_TYPE_SOUND) {
    return false;
  }

  return true;
}
/********************* pack operator *********************/

static wmOperatorStatus sound_pack_exec(bContext *C, wmOperator *op)
{
  Main *bmain = CTX_data_main(C);
  Editing *ed = seq::editing_get(CTX_data_sequencer_scene(C));
  bSound *sound;

  if (!ed || !ed->act_strip || ed->act_strip->type != STRIP_TYPE_SOUND) {
    return OPERATOR_CANCELLED;
  }

  sound = ed->act_strip->sound;

  if (!sound || sound->packedfile) {
    return OPERATOR_CANCELLED;
  }

  sound->packedfile = BKE_packedfile_new(
      op->reports, sound->filepath, ID_BLEND_PATH(bmain, &sound->id));

  DEG_id_tag_update_ex(bmain, &sound->id, ID_RECALC_AUDIO);

  return OPERATOR_FINISHED;
}

static void SOUND_OT_pack(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Pack Sound";
  ot->description = "Pack the sound into the current blend file";
  ot->idname = "SOUND_OT_pack";

  /* API callbacks. */
  ot->exec = sound_pack_exec;
  ot->poll = sound_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;
}

/********************* unpack operator *********************/

static wmOperatorStatus sound_unpack_exec(bContext *C, wmOperator *op)
{
  Main *bmain = CTX_data_main(C);
  int method = RNA_enum_get(op->ptr, "method");
  bSound *sound = nullptr;

  /* find the supplied image by name */
  if (RNA_struct_property_is_set(op->ptr, "id")) {
    char sndname[MAX_ID_NAME - 2];
    RNA_string_get(op->ptr, "id", sndname);
    sound = static_cast<bSound *>(BLI_findstring(&bmain->sounds, sndname, offsetof(ID, name) + 2));
  }

  if (!sound || !sound->packedfile) {
    return OPERATOR_CANCELLED;
  }

  if (!ID_IS_EDITABLE(&sound->id)) {
    BKE_report(op->reports, RPT_ERROR, "Sound is not editable");
    return OPERATOR_CANCELLED;
  }

  if (G.fileflags & G_FILE_AUTOPACK) {
    BKE_report(op->reports,
               RPT_WARNING,
               "AutoPack is enabled, so image will be packed again on file save");
  }

  BKE_packedfile_unpack_sound(bmain, op->reports, sound, ePF_FileStatus(method));

  return OPERATOR_FINISHED;
}

static wmOperatorStatus sound_unpack_invoke(bContext *C, wmOperator *op, const wmEvent * /*event*/)
{
  Editing *ed = seq::editing_get(CTX_data_sequencer_scene(C));
  bSound *sound;

  if (RNA_struct_property_is_set(op->ptr, "id")) {
    return sound_unpack_exec(C, op);
  }

  if (!ed || !ed->act_strip || ed->act_strip->type != STRIP_TYPE_SOUND) {
    return OPERATOR_CANCELLED;
  }

  sound = ed->act_strip->sound;

  if (!sound || !sound->packedfile) {
    return OPERATOR_CANCELLED;
  }

  if (!ID_IS_EDITABLE(&sound->id)) {
    BKE_report(op->reports, RPT_ERROR, "Sound is not editable");
    return OPERATOR_CANCELLED;
  }

  if (G.fileflags & G_FILE_AUTOPACK) {
    BKE_report(op->reports,
               RPT_WARNING,
               "AutoPack is enabled, so image will be packed again on file save");
  }

  unpack_menu(
      C, "SOUND_OT_unpack", sound->id.name + 2, sound->filepath, "sounds", sound->packedfile);

  return OPERATOR_FINISHED;
}

static void SOUND_OT_unpack(wmOperatorType *ot)
{
  /* identifiers */
  ot->name = "Unpack Sound";
  ot->description = "Unpack the sound to the samples filename";
  ot->idname = "SOUND_OT_unpack";

  /* API callbacks. */
  ot->exec = sound_unpack_exec;
  ot->invoke = sound_unpack_invoke;
  ot->poll = sound_poll;

  /* flags */
  ot->flag = OPTYPE_REGISTER | OPTYPE_UNDO;

  /* properties */
  rna::StructBuilder srna = ot->srna;
  srna.add_enum("method")
      .label("Method")
      .description("How to unpack")
      .items(rna_enum_unpack_method_items)
      .default_value(PF_USE_LOCAL);
  /* XXX: weak!, will fail with library, name collisions */
  srna.add_string("id")
      .label("Sound Name")
      .description("Sound data-block name to unpack")
      .maxlength(MAX_ID_NAME - 2);
}

/* ******************************************************* */

void ED_operatortypes_sound()
{
  WM_operatortype_append(SOUND_OT_open);
  WM_operatortype_append(SOUND_OT_open_mono);
  WM_operatortype_append(SOUND_OT_mixdown);
  WM_operatortype_append(SOUND_OT_pack);
  WM_operatortype_append(SOUND_OT_unpack);
  WM_operatortype_append(SOUND_OT_update_animation_flags);
  WM_operatortype_append(SOUND_OT_bake_animation);
}

}  // namespace blender
