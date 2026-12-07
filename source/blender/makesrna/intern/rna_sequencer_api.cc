/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "DNA_scene_types.h"
#include "DNA_sequence_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "RNA_enum_types.hh"
#include "SEQ_edit.hh"
#include "SEQ_sequencer.hh"

#include "rna_internal.hh"

#ifdef RNA_RUNTIME

#  include "DNA_mask_types.h"

#  include "BLI_listbase.hh"
#  include "BLI_path_utils.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

#  include "BKE_report.hh"

#  include "SEQ_add.hh"
#  include "SEQ_effects.hh"
#  include "SEQ_relations.hh"
#  include "SEQ_render.hh"
#  include "SEQ_retiming.hh"
#  include "SEQ_utils.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "WM_api.hh"

namespace blender {

static StripElem *rna_Strip_elem_from_frame(ID *id, Strip *self, int timeline_frame)
{
  Scene *scene = id_cast<Scene *>(id);
  return seq::render_give_stripelem(scene, self, timeline_frame);
}

static void rna_Strip_swap_internal(ID *id,
                                    Strip *strip_self,
                                    ReportList *reports,
                                    Strip *strip_other)
{
  const char *error_msg;
  Scene *scene = id_cast<Scene *>(id);

  if (seq::edit_strip_swap(scene, strip_self, strip_other, &error_msg) == false) {
    BKE_report(reports, RPT_ERROR, error_msg);
  }
}

static void rna_Strips_move_strip_to_meta(
    ID *id, Strip *strip_self, Main *bmain, ReportList *reports, Strip *meta_dst)
{
  Scene *scene = id_cast<Scene *>(id);
  const char *error_msg;

  /* Move strip to meta. */
  if (!seq::edit_move_strip_to_meta(scene, strip_self, meta_dst, &error_msg)) {
    BKE_report(reports, RPT_ERROR, error_msg);
  }

  /* Update depsgraph. */
  DEG_relations_tag_update(bmain);
  DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS);

  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, scene);
}

static Strip *rna_Strip_split(ID *id,
                              Strip *strip,
                              Main *bmain,
                              ReportList *reports,
                              int frame,
                              int split_method,
                              bool ignore_connections)
{
  Scene *scene = id_cast<Scene *>(id);
  ListBaseT<Strip> *seqbase = seq::get_seqbase_by_strip(scene, strip);

  const char *error_msg = nullptr;
  Strip *strip_split = seq::edit_strip_split(bmain,
                                             scene,
                                             seqbase,
                                             strip,
                                             frame,
                                             seq::eSplitMethod(split_method),
                                             ignore_connections,
                                             &error_msg);
  if (error_msg != nullptr) {
    BKE_report(reports, RPT_ERROR, error_msg);
  }

  /* Update depsgraph. */
  DEG_relations_tag_update(bmain);
  DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS);

  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, scene);

  return strip_split;
}

static Strip *rna_Strip_parent_meta(ID *id, Strip *strip_self)
{
  Scene *scene = id_cast<Scene *>(id);
  return seq::lookup_meta_by_strip(seq::editing_get(scene), strip_self);
}

static Strip *rna_Strips_new_clip(ID *id,
                                  ListBaseT<Strip> *seqbase,
                                  Main *bmain,
                                  const char *name,
                                  MovieClip *clip,
                                  int channel,
                                  int frame_start)
{
  Scene *scene = id_cast<Scene *>(id);
  seq::LoadData load_data;
  seq::add_load_data_init(&load_data, name, nullptr, frame_start, channel);
  load_data.clip = clip;
  Strip *strip = seq::add_movieclip_strip(scene, seqbase, &load_data);

  DEG_relations_tag_update(bmain);
  DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS);
  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, scene);

  return strip;
}

static Strip *rna_Strips_editing_new_clip(ID *id,
                                          Editing *ed,
                                          Main *bmain,
                                          const char *name,
                                          MovieClip *clip,
                                          int channel,
                                          int frame_start)
{
  return rna_Strips_new_clip(id, &ed->seqbase, bmain, name, clip, channel, frame_start);
}

static Strip *rna_Strips_meta_new_clip(ID *id,
                                       Strip *strip,
                                       Main *bmain,
                                       const char *name,
                                       MovieClip *clip,
                                       int channel,
                                       int frame_start)
{
  return rna_Strips_new_clip(id, &strip->seqbase, bmain, name, clip, channel, frame_start);
}

static Strip *rna_Strips_new_mask(ID *id,
                                  ListBaseT<Strip> *seqbase,
                                  Main *bmain,
                                  const char *name,
                                  Mask *mask,
                                  int channel,
                                  int frame_start)
{
  Scene *scene = id_cast<Scene *>(id);
  seq::LoadData load_data;
  seq::add_load_data_init(&load_data, name, nullptr, frame_start, channel);
  load_data.mask = mask;
  Strip *strip = seq::add_mask_strip(scene, seqbase, &load_data);

  DEG_relations_tag_update(bmain);
  DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS);
  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, scene);

  return strip;
}
static Strip *rna_Strips_editing_new_mask(
    ID *id, Editing *ed, Main *bmain, const char *name, Mask *mask, int channel, int frame_start)
{
  return rna_Strips_new_mask(id, &ed->seqbase, bmain, name, mask, channel, frame_start);
}

static Strip *rna_Strips_meta_new_mask(
    ID *id, Strip *strip, Main *bmain, const char *name, Mask *mask, int channel, int frame_start)
{
  return rna_Strips_new_mask(id, &strip->seqbase, bmain, name, mask, channel, frame_start);
}

static Strip *rna_Strips_new_scene(ID *id,
                                   ListBaseT<Strip> *seqbase,
                                   Main *bmain,
                                   const char *name,
                                   Scene *sce_strip,
                                   int channel,
                                   int frame_start)
{
  Scene *scene = id_cast<Scene *>(id);
  seq::LoadData load_data;
  seq::add_load_data_init(&load_data, name, nullptr, frame_start, channel);
  load_data.scene = sce_strip;
  Strip *strip = seq::add_scene_strip(scene, seqbase, &load_data);

  DEG_relations_tag_update(bmain);
  DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS);
  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, scene);

  return strip;
}

static Strip *rna_Strips_editing_new_scene(ID *id,
                                           Editing *ed,
                                           Main *bmain,
                                           const char *name,
                                           Scene *sce_strip,
                                           int channel,
                                           int frame_start)
{
  return rna_Strips_new_scene(id, &ed->seqbase, bmain, name, sce_strip, channel, frame_start);
}

static Strip *rna_Strips_meta_new_scene(ID *id,
                                        Strip *strip,
                                        Main *bmain,
                                        const char *name,
                                        Scene *sce_strip,
                                        int channel,
                                        int frame_start)
{
  return rna_Strips_new_scene(id, &strip->seqbase, bmain, name, sce_strip, channel, frame_start);
}

static Strip *rna_Strips_new_image(ID *id,
                                   ListBaseT<Strip> *seqbase,
                                   Main *bmain,
                                   ReportList *reports,
                                   const char *name,
                                   const char *file,
                                   int channel,
                                   int frame_start,
                                   int fit_method)
{
  Scene *scene = id_cast<Scene *>(id);

  seq::LoadData load_data;
  seq::add_load_data_init(&load_data, name, file, frame_start, channel);
  load_data.image.count = 1;
  load_data.fit_method = eSeqImageFitMethod(fit_method);

  char vt_old[64];
  STRNCPY_UTF8(vt_old, scene->view_settings.view_transform);

  Strip *strip = seq::add_image_strip(bmain, scene, seqbase, &load_data);

  if (!STREQ(vt_old, scene->view_settings.view_transform)) {
    BKE_reportf(reports,
                RPT_WARNING,
                "View transform set to %s (converted from %s)",
                scene->view_settings.view_transform,
                vt_old);
  }

  char dirpath[FILE_MAX], filename[FILE_MAXFILE];
  BLI_path_split_dir_file(file, dirpath, filename);
  seq::add_image_set_directory(strip, dirpath);
  seq::add_image_load_file(scene, strip, 0, filename);
  seq::add_image_init_alpha_mode(bmain, scene, strip);

  DEG_relations_tag_update(bmain);
  DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS);
  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, scene);

  return strip;
}

static Strip *rna_Strips_editing_new_image(ID *id,
                                           Editing *ed,
                                           Main *bmain,
                                           ReportList *reports,
                                           const char *name,
                                           const char *file,
                                           int channel,
                                           int frame_start,
                                           int fit_method)
{
  return rna_Strips_new_image(
      id, &ed->seqbase, bmain, reports, name, file, channel, frame_start, fit_method);
}

static Strip *rna_Strips_meta_new_image(ID *id,
                                        Strip *strip,
                                        Main *bmain,
                                        ReportList *reports,
                                        const char *name,
                                        const char *file,
                                        int channel,
                                        int frame_start,
                                        int fit_method)
{
  return rna_Strips_new_image(
      id, &strip->seqbase, bmain, reports, name, file, channel, frame_start, fit_method);
}

static Strip *rna_Strips_new_movie(ID *id,
                                   ListBaseT<Strip> *seqbase,
                                   Main *bmain,
                                   ReportList *reports,
                                   const char *name,
                                   const char *file,
                                   int channel,
                                   int frame_start,
                                   int fit_method,
                                   int stream)
{
  Scene *scene = id_cast<Scene *>(id);
  seq::LoadData load_data;
  seq::add_load_data_init(&load_data, name, file, frame_start, channel);
  load_data.fit_method = eSeqImageFitMethod(fit_method);
  load_data.stream_index = stream;
  load_data.allow_invalid_file = true;

  char vt_old[64];
  STRNCPY_UTF8(vt_old, scene->view_settings.view_transform);
  float fps_old = scene->r.frs_sec / scene->r.frs_sec_base;

  Strip *strip = seq::add_movie_strip(bmain, scene, seqbase, &load_data);

  if (!STREQ(vt_old, scene->view_settings.view_transform)) {
    BKE_reportf(reports,
                RPT_WARNING,
                "View transform set to %s (converted from %s)",
                scene->view_settings.view_transform,
                vt_old);
  }

  if (fps_old != scene->r.frs_sec / scene->r.frs_sec_base) {
    BKE_reportf(reports,
                RPT_WARNING,
                "Scene frame rate set to %.4g (converted from %.4g)",
                scene->r.frs_sec / scene->r.frs_sec_base,
                fps_old);
  }

  DEG_relations_tag_update(bmain);
  DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS);
  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, scene);

  return strip;
}

static Strip *rna_Strips_editing_new_movie(ID *id,
                                           Editing *ed,
                                           Main *bmain,
                                           ReportList *reports,
                                           const char *name,
                                           const char *file,
                                           int channel,
                                           int frame_start,
                                           int fit_method,
                                           int stream)
{
  return rna_Strips_new_movie(
      id, &ed->seqbase, bmain, reports, name, file, channel, frame_start, fit_method, stream);
}

static Strip *rna_Strips_meta_new_movie(ID *id,
                                        Strip *strip,
                                        Main *bmain,
                                        ReportList *reports,
                                        const char *name,
                                        const char *file,
                                        int channel,
                                        int frame_start,
                                        int fit_method,
                                        int stream)
{
  return rna_Strips_new_movie(
      id, &strip->seqbase, bmain, reports, name, file, channel, frame_start, fit_method, stream);
}

#  ifdef WITH_AUDASPACE
static Strip *rna_Strips_new_sound(ID *id,
                                   ListBaseT<Strip> *seqbase,
                                   Main *bmain,
                                   ReportList *reports,
                                   const char *name,
                                   const char *file,
                                   int channel,
                                   int frame_start,
                                   int stream)
{
  Scene *scene = (Scene *)id;
  seq::LoadData load_data;
  seq::add_load_data_init(&load_data, name, file, frame_start, channel);
  load_data.allow_invalid_file = true;
  load_data.stream_index = stream;
  Strip *strip = seq::add_sound_strip(bmain, scene, seqbase, &load_data);

  if (strip == nullptr) {
    BKE_report(reports, RPT_ERROR, "Unable to open sound file");
    return nullptr;
  }

  DEG_relations_tag_update(bmain);
  DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS);
  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, scene);

  return strip;
}
#  else  /* WITH_AUDASPACE */
static Strip *rna_Strips_new_sound(ID * /*id*/,
                                   ListBaseT<Strip> * /*seqbase*/,
                                   Main * /*bmain*/,
                                   ReportList *reports,
                                   const char * /*name*/,
                                   const char * /*file*/,
                                   int /*channel*/,
                                   int /*frame_start*/,
                                   int /*stream*/)
{
  BKE_report(reports, RPT_ERROR, "Blender compiled without Audaspace support");
  return nullptr;
}
#  endif /* WITH_AUDASPACE */

static Strip *rna_Strips_editing_new_sound(ID *id,
                                           Editing *ed,
                                           Main *bmain,
                                           ReportList *reports,
                                           const char *name,
                                           const char *file,
                                           int channel,
                                           int frame_start,
                                           int stream)
{
  return rna_Strips_new_sound(
      id, &ed->seqbase, bmain, reports, name, file, channel, frame_start, stream);
}

static Strip *rna_Strips_meta_new_sound(ID *id,
                                        Strip *strip,
                                        Main *bmain,
                                        ReportList *reports,
                                        const char *name,
                                        const char *file,
                                        int channel,
                                        int frame_start,
                                        int stream)
{
  return rna_Strips_new_sound(
      id, &strip->seqbase, bmain, reports, name, file, channel, frame_start, stream);
}

/* Meta strip
 * Possibility to create an empty meta to avoid plenty of meta toggling
 * Created meta have a length equal to 1, must be set through the API. */
static Strip *rna_Strips_new_meta(
    ID *id, ListBaseT<Strip> *seqbase, const char *name, int channel, int frame_start)
{
  Scene *scene = id_cast<Scene *>(id);
  seq::LoadData load_data;
  seq::add_load_data_init(&load_data, name, nullptr, frame_start, channel);
  Strip *seqm = seq::add_meta_strip(scene, seqbase, &load_data);

  return seqm;
}

static Strip *rna_Strips_editing_new_meta(
    ID *id, Editing *ed, const char *name, int channel, int frame_start)
{
  return rna_Strips_new_meta(id, &ed->seqbase, name, channel, frame_start);
}

static Strip *rna_Strips_meta_new_meta(
    ID *id, Strip *strip, const char *name, int channel, int frame_start)
{
  return rna_Strips_new_meta(id, &strip->seqbase, name, channel, frame_start);
}

static Strip *rna_Strips_new_effect(ID *id,
                                    ListBaseT<Strip> *seqbase,
                                    ReportList *reports,
                                    const char *name,
                                    int type,
                                    int channel,
                                    int frame_start,
                                    int length,
                                    Strip *input1,
                                    Strip *input2)
{
  const int min_inputs = blender::seq::effect_type_get_min_num_inputs(StripType(type));
  const bool compositor_with_inputs = type == STRIP_TYPE_COMPOSITOR && input1 != nullptr;
  switch (min_inputs) {
    case 0:
      if (length <= 0 && !compositor_with_inputs) {
        BKE_report(reports, RPT_ERROR, "Invalid length");
        return nullptr;
      }
      break;
    case 1:
      if (input1 == nullptr) {
        BKE_report(reports, RPT_ERROR, "Effect takes 1 input strip");
        return nullptr;
      }
      break;
    case 2:
      if (input1 == nullptr || input2 == nullptr) {
        BKE_report(reports, RPT_ERROR, "Effect takes 2 input strips");
        return nullptr;
      }
      break;
    default:
      BKE_reportf(reports,
                  RPT_ERROR,
                  "Effect expects more than 2 inputs (%d, should never happen!)",
                  min_inputs);
      return nullptr;
  }
  seq::LoadData load_data;
  seq::add_load_data_init(&load_data, name, nullptr, frame_start, channel);
  load_data.effect.length = length;
  load_data.effect.type = StripType(type);
  load_data.effect.input1 = input1;
  load_data.effect.input2 = input2;
  Scene *scene = id_cast<Scene *>(id);
  Strip *strip = seq::add_effect_strip(scene, seqbase, &load_data);

  if (load_data.effect.type == STRIP_TYPE_COLOR) {
    SolidColorVars *colvars = static_cast<SolidColorVars *>(strip->effectdata);
    colvars->width = scene->r.xsch;
    colvars->height = scene->r.ysch;
  }

  DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS);
  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, scene);

  return strip;
}

static Strip *rna_Strips_editing_new_effect(ID *id,
                                            Editing *ed,
                                            ReportList *reports,
                                            const char *name,
                                            int type,
                                            int channel,
                                            int frame_start,
                                            int length,
                                            Strip *input1,
                                            Strip *input2)
{
  return rna_Strips_new_effect(
      id, &ed->seqbase, reports, name, type, channel, frame_start, length, input1, input2);
}

static Strip *rna_Strips_meta_new_effect(ID *id,
                                         Strip *strip,
                                         ReportList *reports,
                                         const char *name,
                                         int type,
                                         int channel,
                                         int frame_start,
                                         int length,
                                         Strip *input1,
                                         Strip *input2)
{
  return rna_Strips_new_effect(
      id, &strip->seqbase, reports, name, type, channel, frame_start, length, input1, input2);
}

static void rna_Strips_remove(
    ID *id, ListBaseT<Strip> *seqbase, Main *bmain, ReportList *reports, PointerRNA *strip_ptr)
{
  Strip *strip = static_cast<Strip *>(strip_ptr->data);
  Scene *scene = id_cast<Scene *>(id);

  if (BLI_findindex(seqbase, strip) == -1) {
    BKE_reportf(
        reports, RPT_ERROR, "Strip '%s' not in scene '%s'", strip->name + 2, scene->id.name + 2);
    return;
  }

  seq::edit_flag_for_removal(scene, strip);
  seq::edit_remove_flagged_strips(scene, seqbase);
  strip_ptr->invalidate();

  DEG_relations_tag_update(bmain);
  DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS);
  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, scene);
}

static void rna_Strips_editing_remove(
    ID *id, Editing *ed, Main *bmain, ReportList *reports, PointerRNA *strip_ptr)
{
  rna_Strips_remove(id, &ed->seqbase, bmain, reports, strip_ptr);
}

static void rna_Strips_meta_remove(
    ID *id, Strip *strip, Main *bmain, ReportList *reports, PointerRNA *strip_ptr)
{
  rna_Strips_remove(id, &strip->seqbase, bmain, reports, strip_ptr);
}

static StripElem *rna_StripElements_append(ID *id, Strip *strip, const char *filename)
{
  Scene *scene = id_cast<Scene *>(id);
  StripElem *se;

  const int old_len = strip->data->stripdata_num;
  StripElem *new_stripdata = MEM_new_array<StripElem>(old_len + 1, __func__);
  std::copy_n(strip->data->stripdata, old_len, new_stripdata);
  MEM_delete(strip->data->stripdata);
  strip->data->stripdata = new_stripdata;
  se = new_stripdata + old_len;
  STRNCPY(se->filename, filename);
  strip->data->stripdata_num = old_len + 1;
  strip->source_duration_set(strip->source_duration() + 1);

  strip->flag &= ~SEQ_SINGLE_FRAME_CONTENT;

  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, scene);

  return se;
}

static void rna_StripElements_pop(ID *id, Strip *strip, ReportList *reports, int index)
{
  Scene *scene = id_cast<Scene *>(id);
  StripElem *new_se, *se;

  /* `index` addresses the same full `stripdata` array as #StripElements (see
   * #rna_Strip_elements_begin), which may include elements hidden by content trim
   * (#Strip::anim_startofs / #Strip::anim_endofs), not just the visible ones. */
  const int old_len = strip->data->stripdata_num;
  if (old_len == 1) {
    BKE_report(reports, RPT_ERROR, "Cannot pop the last element");
    return;
  }

  /* python style negative indexing */
  if (index < 0) {
    index += old_len;
  }

  if (old_len <= index || index < 0) {
    BKE_report(reports, RPT_ERROR, "Index out of range");
    return;
  }

  const bool is_visible = index >= strip->anim_startofs &&
                          index < strip->anim_startofs + strip->source_duration();
  if (is_visible && strip->source_duration() == 1) {
    BKE_report(reports, RPT_ERROR, "StripElements.pop: cannot pop the last element");
    return;
  }

  /* Remove the popped slot from whichever count currently accounts for it, so the physical
   * array (`data->stripdata_num`) shrinks by exactly one element. */
  if (index < strip->anim_startofs) {
    strip->anim_startofs--;
  }
  else if (!is_visible) {
    strip->anim_endofs--;
  }
  else {
    strip->source_duration_set(strip->source_duration() - 1);
    if (strip->source_duration() == 1) {
      strip->flag |= SEQ_SINGLE_FRAME_CONTENT;
    }
  }

  new_se = MEM_new_array<StripElem>(old_len - 1, "StripElements_pop");

  se = strip->data->stripdata;
  if (index > 0) {
    memcpy(new_se, se, sizeof(StripElem) * index);
  }

  if (index < old_len - 1) {
    memcpy(&new_se[index], &se[index + 1], sizeof(StripElem) * (old_len - 1 - index));
  }

  MEM_delete(strip->data->stripdata);
  strip->data->stripdata = new_se;
  strip->data->stripdata_num = old_len - 1;

  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, scene);
}

static void rna_Strip_invalidate_cache_rnafunc(ID *id, Strip *self, int type)
{
  switch (type) {
    case SEQ_CACHE_STORE_RAW:
      seq::relations_invalidate_cache_raw(id_cast<Scene *>(id), self);
      break;
    case SEQ_CACHE_STORE_FINAL_OUT:
      seq::relations_invalidate_cache(id_cast<Scene *>(id), self);
      break;
  }
}

static SeqRetimingKey *rna_Strip_retiming_keys_add(ID *id,
                                                   Strip *strip,
                                                   ReportList *reports,
                                                   int timeline_frame)
{
  Scene *scene = id_cast<Scene *>(id);

  SeqRetimingKey *key = blender::seq::retiming_key_add_new_for_strip(
      scene, reports, strip, timeline_frame);

  seq::relations_invalidate_cache_raw(scene, strip);
  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, nullptr);
  return key;
}

static void rna_Strip_retiming_keys_reset(ID *id, Strip *strip)
{
  Scene *scene = id_cast<Scene *>(id);

  seq::retiming_data_clear(strip);

  seq::relations_invalidate_cache_raw(scene, strip);
  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, nullptr);
}

}  // namespace blender

#else

namespace blender {

void RNA_api_strip(rna::StructBuilder srna)
{
  static const EnumPropertyItem strip_cache_type_items[] = {
      {SEQ_CACHE_STORE_RAW, "RAW", 0, "Raw", ""},
      {SEQ_CACHE_STORE_FINAL_OUT, "COMPOSITE", 0, "Composite", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem strip_split_method_items[] = {
      {seq::SPLIT_SOFT, "SOFT", 0, "Soft", ""},
      {seq::SPLIT_HARD, "HARD", 0, "Hard", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::FunctionBuilder func = srna.add_function("strip_elem_from_frame",
                                                "rna_Strip_elem_from_frame");
  func.use_self_id().description("Return the strip element from a given frame or None");
  func.add_int("frame")
      .label("Frame")
      .description("The frame to get the strip element from")
      .range(-MAXFRAME, MAXFRAME)
      .required();
  func.add_pointer("elem")
      .struct_type("StripElement")
      .label("")
      .description("strip element of the current frame")
      .function_return();

  func = srna.add_function("swap", "rna_Strip_swap_internal");
  func.use_reports().use_self_id().use_reports().description(
      "Swap the position of this strip with another");
  func.add_pointer("other")
      .struct_type("Strip")
      .label("Other")
      .description("Other strip to swap with")
      .never_null()
      .required();

  func = srna.add_function("move_to_meta", "rna_Strips_move_strip_to_meta");
  func.use_reports().use_self_id().use_main().description("Move this strip into a meta Strip");
  func.add_pointer("meta_sequence")
      .struct_type("Strip")
      .label("Destination Meta Strip")
      .description("Meta to move the strip into")
      .never_null()
      .required();

  func = srna.add_function("parent_meta", "rna_Strip_parent_meta");
  func.use_self_id().description("Returns parent meta Strip");
  /* return type */
  func.add_pointer("sequence")
      .struct_type("Strip")
      .label("")
      .description("Parent meta strip")
      .function_return();

  func = srna.add_function("invalidate_cache", "rna_Strip_invalidate_cache_rnafunc");
  func.use_self_id().description("Invalidate cached images for strip and all dependent strips");
  func.add_enum("type")
      .label("Type")
      .description("Cache Type")
      .items(strip_cache_type_items)
      .required();

  func = srna.add_function("split", "rna_Strip_split");
  func.use_reports().use_self_id().use_main().description("Split Strip");
  func.add_int("frame")
      .label("")
      .description("Frame where to split the strip")
      .range(INT_MIN, INT_MAX)
      .required();
  func.add_enum("split_method")
      .label("Split Method")
      .description("The type of split operation to perform on strips")
      .items(strip_split_method_items)
      .required();
  func.add_bool("ignore_connections")
      .label("")
      .description("Don't propagate split to connected strips");

  /* Return type. */
  func.add_pointer("sequence")
      .struct_type("Strip")
      .label("")
      .description("Right side Strip")
      .function_return();
}

void RNA_api_strip_elements(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("StripElements");
  rna::StructBuilder srna = rna::add_struct(brna, "StripElements");
  srna.sdna("Strip").label("StripElements").description("Collection of StripElement");

  rna::FunctionBuilder func = srna.add_function("append", "rna_StripElements_append");
  func.use_self_id().description("Push an image from ImageStrip.directory");
  func.add_string("filename")
      .label("")
      .description("Filepath to image")
      .default_value("File")
      .required();
  /* return type */
  func.add_pointer("elem")
      .struct_type("StripElement")
      .label("")
      .description("New StripElement")
      .never_null()
      .function_return();

  func = srna.add_function("pop", "rna_StripElements_pop");
  func.use_reports().use_self_id().description("Pop an image off the collection");
  func.add_int("index")
      .label("")
      .description("Index of image to remove")
      .default_value(-1)
      .range(INT_MIN, INT_MAX)
      .required();
}

void RNA_api_strip_retiming_keys(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "RetimingKeys");
  srna.sdna("Strip").label("RetimingKeys").description("Collection of RetimingKey");

  rna::FunctionBuilder func = srna.add_function("add", "rna_Strip_retiming_keys_add");
  func.use_reports().use_self_id();
  func.add_int("timeline_frame")
      .label("Timeline Frame")
      .description("Where to add the retiming key in the timeline")
      .range(-MAXFRAME, MAXFRAME);
  func.description("Add retiming key");
  /* return type */
  func.add_pointer("retiming_key")
      .struct_type("RetimingKey")
      .label("")
      .description("New RetimingKey")
      .function_return();

  func = srna.add_function("reset", "rna_Strip_retiming_keys_reset");
  func.use_self_id().description("Remove all retiming keys");
}

void RNA_api_strips(rna::StructBuilder srna, const bool metastrip)
{
  rna::FunctionBuilder func;

  static const EnumPropertyItem strip_effect_items[] = {
      {STRIP_TYPE_CROSS, "CROSS", 0, "Crossfade", "Fade out of one video, fading into another"},
      {STRIP_TYPE_ADD, "ADD", 0, "Add", "Add together color channels from two videos"},
      {STRIP_TYPE_SUB, "SUBTRACT", 0, "Subtract", "Subtract one strip's color from another"},
      {STRIP_TYPE_ALPHAOVER, "ALPHA_OVER", 0, "Alpha Over", "Blend alpha on top of another video"},
      {STRIP_TYPE_ALPHAUNDER, "ALPHA_UNDER", 0, "Alpha Under", "Blend alpha below another video"},
      {STRIP_TYPE_GAMCROSS,
       "GAMMA_CROSS",
       0,
       "Gamma Crossfade",
       "Crossfade with color correction"},
      {STRIP_TYPE_COMPOSITOR, "COMPOSITOR", 0, "Compositor", "Compositor based effect"},
      {STRIP_TYPE_MUL, "MULTIPLY", 0, "Multiply", "Multiply color channels from two videos"},
      {STRIP_TYPE_WIPE, "WIPE", 0, "Wipe", "Sweep a transition line across the frame"},
      {STRIP_TYPE_GLOW, "GLOW", 0, "Glow", "Add blur and brightness to light areas"},
      {STRIP_TYPE_COLOR, "COLOR", 0, "Color", "Add a simple color strip"},
      {STRIP_TYPE_SPEED, "SPEED", 0, "Speed", "Timewarp video strips, modifying playback speed"},
      {STRIP_TYPE_MULTICAM, "MULTICAM", 0, "Multicam Selector", "Control active camera angles"},
      {STRIP_TYPE_ADJUSTMENT, "ADJUSTMENT", 0, "Adjustment Layer", "Apply nondestructive effects"},
      {STRIP_TYPE_GAUSSIAN_BLUR, "GAUSSIAN_BLUR", 0, "Gaussian Blur", "Soften details along axes"},
      {STRIP_TYPE_TEXT, "TEXT", 0, "Text", "Add a simple text strip"},
      {STRIP_TYPE_COLORMIX, "COLORMIX", 0, "Color Mix", "Combine two strips using blend modes"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  const char *new_clip_func_name = "rna_Strips_editing_new_clip";
  const char *new_mask_func_name = "rna_Strips_editing_new_mask";
  const char *new_scene_func_name = "rna_Strips_editing_new_scene";
  const char *new_image_func_name = "rna_Strips_editing_new_image";
  const char *new_movie_func_name = "rna_Strips_editing_new_movie";
  const char *new_sound_func_name = "rna_Strips_editing_new_sound";
  const char *new_meta_func_name = "rna_Strips_editing_new_meta";
  const char *new_effect_func_name = "rna_Strips_editing_new_effect";
  const char *remove_func_name = "rna_Strips_editing_remove";

  if (metastrip) {
    new_clip_func_name = "rna_Strips_meta_new_clip";
    new_mask_func_name = "rna_Strips_meta_new_mask";
    new_scene_func_name = "rna_Strips_meta_new_scene";
    new_image_func_name = "rna_Strips_meta_new_image";
    new_movie_func_name = "rna_Strips_meta_new_movie";
    new_sound_func_name = "rna_Strips_meta_new_sound";
    new_meta_func_name = "rna_Strips_meta_new_meta";
    new_effect_func_name = "rna_Strips_meta_new_effect";
    remove_func_name = "rna_Strips_meta_remove";
  }

  func = srna.add_function("new_clip", new_clip_func_name);
  func.use_self_id().use_main().description("Add a new movie clip strip");
  func.add_string("name")
      .label("")
      .description("Name for the new strip")
      .default_value("Name")
      .required();
  func.add_pointer("clip")
      .struct_type("MovieClip")
      .label("")
      .description("Movie clip to add")
      .never_null()
      .required();
  func.add_int("channel")
      .label("Channel")
      .description("The channel for the new strip")
      .range(1, seq::MAX_CHANNELS)
      .required();
  func.add_int("frame_start")
      .label("")
      .description("The start frame for the new strip")
      .range(-MAXFRAME, MAXFRAME)
      .required();
  /* return type */
  func.add_pointer("sequence")
      .struct_type("Strip")
      .label("")
      .description("New Strip")
      .never_null()
      .function_return();

  func = srna.add_function("new_mask", new_mask_func_name);
  func.use_self_id().use_main().description("Add a new mask strip");
  func.add_string("name")
      .label("")
      .description("Name for the new strip")
      .default_value("Name")
      .required();
  func.add_pointer("mask")
      .struct_type("Mask")
      .label("")
      .description("Mask to add")
      .never_null()
      .required();
  func.add_int("channel")
      .label("Channel")
      .description("The channel for the new strip")
      .range(1, seq::MAX_CHANNELS)
      .required();
  func.add_int("frame_start")
      .label("")
      .description("The start frame for the new strip")
      .range(-MAXFRAME, MAXFRAME)
      .required();
  /* return type */
  func.add_pointer("sequence")
      .struct_type("Strip")
      .label("")
      .description("New Strip")
      .never_null()
      .function_return();

  func = srna.add_function("new_scene", new_scene_func_name);
  func.use_self_id().use_main().description("Add a new scene strip");
  func.add_string("name")
      .label("")
      .description("Name for the new strip")
      .default_value("Name")
      .required();
  func.add_pointer("scene")
      .struct_type("Scene")
      .label("")
      .description("Scene to add")
      .never_null()
      .required();
  func.add_int("channel")
      .label("Channel")
      .description("The channel for the new strip")
      .range(1, seq::MAX_CHANNELS)
      .required();
  func.add_int("frame_start")
      .label("")
      .description("The start frame for the new strip")
      .range(-MAXFRAME, MAXFRAME)
      .required();
  /* return type */
  func.add_pointer("sequence")
      .struct_type("Strip")
      .label("")
      .description("New Strip")
      .never_null()
      .function_return();

  func = srna.add_function("new_image", new_image_func_name);
  func.use_reports().use_self_id().use_main().description("Add a new image strip");
  func.add_string("name")
      .label("")
      .description("Name for the new strip")
      .default_value("Name")
      .required();
  func.add_string("filepath")
      .label("")
      .description("Filepath to image")
      .default_value("File")
      .required();
  func.add_int("channel")
      .label("Channel")
      .description("The channel for the new strip")
      .range(1, seq::MAX_CHANNELS)
      .required();
  func.add_int("frame_start")
      .label("")
      .description("The start frame for the new strip")
      .range(-MAXFRAME, MAXFRAME)
      .required();
  func.add_enum("fit_method")
      .label("Image Fit Method")
      .description("Mode for fitting the image to the canvas")
      .items(rna_enum_strip_scale_method_items)
      .default_value(SEQ_USE_ORIGINAL_SIZE);
  /* return type */
  func.add_pointer("sequence")
      .struct_type("Strip")
      .label("")
      .description("New Strip")
      .never_null()
      .function_return();

  func = srna.add_function("new_movie", new_movie_func_name);
  func.use_reports().use_self_id().use_main().description("Add a new movie strip");
  func.add_string("name")
      .label("")
      .description("Name for the new strip")
      .default_value("Name")
      .required();
  func.add_string("filepath")
      .label("")
      .description("Filepath to movie")
      .default_value("File")
      .required();
  func.add_int("channel")
      .label("Channel")
      .description("The channel for the new strip")
      .range(1, seq::MAX_CHANNELS)
      .required();
  func.add_int("frame_start")
      .label("")
      .description("The start frame for the new strip")
      .range(-MAXFRAME, MAXFRAME)
      .required();
  func.add_enum("fit_method")
      .label("Image Fit Method")
      .description("Mode for fitting the image to the canvas")
      .items(rna_enum_strip_scale_method_items)
      .default_value(SEQ_USE_ORIGINAL_SIZE);
  func.add_int("stream")
      .label("Stream")
      .description("Stream index for multi-stream files")
      .range(0, SHRT_MAX)
      .soft_range(0, 20);
  /* return type */
  func.add_pointer("sequence")
      .struct_type("Strip")
      .label("")
      .description("New Strip")
      .never_null()
      .function_return();

  func = srna.add_function("new_sound", new_sound_func_name);
  func.use_reports().use_self_id().use_main().description("Add a new sound strip");
  func.add_string("name")
      .label("")
      .description("Name for the new strip")
      .default_value("Name")
      .required();
  func.add_string("filepath")
      .label("")
      .description("Filepath to movie")
      .default_value("File")
      .required();
  func.add_int("channel")
      .label("Channel")
      .description("The channel for the new strip")
      .range(1, seq::MAX_CHANNELS)
      .required();
  func.add_int("frame_start")
      .label("")
      .description("The start frame for the new strip")
      .range(-MAXFRAME, MAXFRAME)
      .required();
  func.add_int("stream")
      .label("Stream")
      .description("Stream index for multi-stream files")
      .range(0, SHRT_MAX)
      .soft_range(0, 20);
  /* return type */
  func.add_pointer("sequence")
      .struct_type("Strip")
      .label("")
      .description("New Strip")
      .never_null()
      .function_return();

  func = srna.add_function("new_meta", new_meta_func_name);
  func.use_self_id().description("Add a new meta strip");
  func.add_string("name")
      .label("")
      .description("Name for the new strip")
      .default_value("Name")
      .required();
  func.add_int("channel")
      .label("Channel")
      .description("The channel for the new strip")
      .range(1, seq::MAX_CHANNELS)
      .required();
  func.add_int("frame_start")
      .label("")
      .description("The start frame for the new strip")
      .range(-MAXFRAME, MAXFRAME)
      .required();
  /* return type */
  func.add_pointer("sequence")
      .struct_type("Strip")
      .label("")
      .description("New Strip")
      .never_null()
      .function_return();

  func = srna.add_function("new_effect", new_effect_func_name);
  func.use_reports().use_self_id().description("Add a new effect strip");
  func.add_string("name")
      .label("")
      .description("Name for the new strip")
      .default_value("Name")
      .required();
  func.add_enum("type")
      .label("Type")
      .description("type for the new strip")
      .items(strip_effect_items)
      .required();
  func.add_int("channel")
      .label("Channel")
      .description("The channel for the new strip")
      .range(1, seq::MAX_CHANNELS)
      /* don't use MAXFRAME since it makes importer scripts fail */
      .required();
  func.add_int("frame_start")
      .label("")
      .description("The start frame for the new strip")
      .range(INT_MIN, INT_MAX)
      .required();
  func.add_int("length")
      .label("")
      .description(
          "Length of the strip in frames, or the length of each strip if multiple are added")
      .range(INT_MIN, INT_MAX);
  func.add_pointer("input1").struct_type("Strip").label("").description(
      "First input strip for effect");
  func.add_pointer("input2").struct_type("Strip").label("").description(
      "Second input strip for effect");
  /* return type */
  func.add_pointer("sequence")
      .struct_type("Strip")
      .label("")
      .description("New Strip")
      .never_null()
      .function_return();

  func = srna.add_function("remove", remove_func_name);
  func.use_self_id().use_reports().use_main().description("Remove a Strip");
  func.add_pointer("sequence")
      .struct_type("Strip")
      .label("")
      .description("Strip to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

}  // namespace blender

#endif
