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
#include <cstring>
#include <iostream>
#include <xxhash.h>

#include "MEM_guardedalloc.h"

#include "DNA_curve_types.h"
#include "DNA_scene_types.h"
#include "DNA_sequence_types.h"
#include "DNA_sound_types.h"

#include "BLI_array.hh"
#include "BLI_listbase.hh"
#include "BLI_utildefines.hh"

#include "BKE_colortools.hh"
#include "BKE_sound.hh"

#include "SEQ_modifier.hh"
#include "SEQ_sequencer.hh"
#include "SEQ_sound.hh"

#include "strip_time.hh"

#ifdef WITH_AUDASPACE
#  include <fx/Compressor.h>
#  include <fx/Echo.h>
#  ifdef WITH_CONVOLUTION
#    include <fx/Equalizer.h>
#  endif
#  include <fx/PeakDetector.h>
#  include <fx/TimeStretchPitchScale.h>
#  include <util/Buffer.h>
#endif

namespace blender::seq {

/* Unlike _update_sound_ functions,
 * these ones take info from audaspace to update sequence length! */
const SoundModifierWorkerInfo workersSoundModifiers[] = {
    {eSeqModifierType_SoundEqualizer, sound_equalizermodifier_recreator},
    {eSeqModifierType_Pitch, pitchmodifier_recreator},
    {eSeqModifierType_Echo, echomodifier_recreator},
    {eSeqModifierType_Compressor, compressormodifier_recreator},
    {0, nullptr}};

#ifdef WITH_CONVOLUTION
static bool sequencer_refresh_sound_length_recursive(Main *bmain,
                                                     Scene *scene,
                                                     ListBaseT<Strip> *seqbase)
{
  bool changed = false;

  for (Strip &strip : *seqbase) {
    if (strip.type == STRIP_TYPE_META) {
      if (sequencer_refresh_sound_length_recursive(bmain, scene, &strip.seqbase)) {
        changed = true;
      }
    }
    else if (strip.type == STRIP_TYPE_SOUND && strip.sound) {
      SoundInfo info;
      if (!BKE_sound_info_get(bmain, strip.sound, &info)) {
        continue;
      }

      int old = strip.source_duration();
      float fac;

      strip.source_duration_set(std::max(
          1, int(round((info.length - strip.sound->offset_time) * scene->frames_per_second()))));
      fac = float(strip.source_duration()) / float(old);
      old = strip.startofs;
      strip.startofs *= fac;
      strip.endofs = strip.end_offset() * fac;
      strip.start += (old -
                      strip.startofs); /* So that visual/"real" start frame does not change! */

      changed = true;
    }
  }
  return changed;
}
#endif

void sound_update_length(Main *bmain, Scene *scene)
{
#ifdef WITH_CONVOLUTION
  if (scene->ed) {
    sequencer_refresh_sound_length_recursive(bmain, scene, &scene->ed->seqbase);
  }
#else
  UNUSED_VARS(bmain, scene);
#endif
}

void sound_update_bounds_all(Scene *scene)
{
  Editing *ed = scene->ed;

  if (ed) {
    for (Strip &strip : ed->seqbase) {
      if (strip.type == STRIP_TYPE_META) {
        strip_update_sound_bounds_recursive(scene, &strip);
      }
      else if (ELEM(strip.type, STRIP_TYPE_SOUND, STRIP_TYPE_SCENE)) {
        sound_update_bounds(scene, &strip);
      }
    }
  }
}

void sound_update_bounds(Scene *scene, Strip *strip)
{
  if (strip->type == STRIP_TYPE_SCENE) {
    if (strip->scene && strip->runtime->scene_sound) {
      /* We have to take into account start frame of the sequence's scene! */
      int startofs = strip->startofs + strip->anim_startofs + strip->scene->r.sfra;

      BKE_sound_move_scene_sound(scene,
                                 strip->runtime->scene_sound,
                                 strip->left_handle(),
                                 strip->right_handle(scene),
                                 startofs,
                                 0.0);
    }
  }
  else {
    BKE_sound_move_scene_sound_defaults(scene, strip);
  }
  /* mute is set in strip_update_muting_recursive */
}

static void strip_update_sound_recursive(Scene *scene, ListBaseT<Strip> *seqbasep, bSound *sound)
{
  for (Strip &strip : *seqbasep) {
    if (strip.type == STRIP_TYPE_META) {
      strip_update_sound_recursive(scene, &strip.seqbase, sound);
    }
    else if (strip.type == STRIP_TYPE_SOUND) {
      if (strip.runtime->scene_sound && sound == strip.sound) {
        BKE_sound_update_scene_sound(scene, strip.runtime->scene_sound, sound);
      }
    }
  }
}

void sound_update(Scene *scene, bSound *sound)
{
  if (scene->ed) {
    strip_update_sound_recursive(scene, &scene->ed->seqbase, sound);
  }
}

float sound_pitch_get(const Scene *scene, const Strip *strip)
{
  const Strip *meta_parent = lookup_meta_by_strip(scene->ed, strip);
  if (meta_parent != nullptr) {
    return strip->speed_factor * sound_pitch_get(scene, meta_parent);
  }
  return strip->speed_factor;
}

EQCurveMappingData *sound_equalizer_add(SoundEqualizerModifierData *semd, float minX, float maxX)
{
  EQCurveMappingData *eqcmd;

  if (maxX < 0) {
    maxX = SOUND_EQUALIZER_DEFAULT_MAX_FREQ;
  }
  if (minX < 0) {
    minX = 0.0;
  }
  /* It's the same as #BKE_curvemapping_add, but changing the name. */
  eqcmd = MEM_new<EQCurveMappingData>("Equalizer");
  BKE_curvemapping_set_defaults(&eqcmd->curve_mapping,
                                1, /* Total. */
                                minX,
                                -SOUND_EQUALIZER_DEFAULT_MAX_DB, /* Min x, y */
                                maxX,
                                SOUND_EQUALIZER_DEFAULT_MAX_DB, /* Max x, y */
                                HD_AUTO_ANIM);

  eqcmd->curve_mapping.preset = CURVE_PRESET_CONSTANT_MEDIAN;

  rctf clipr;
  clipr.xmin = minX;
  clipr.xmax = maxX;
  clipr.ymin = 0.0;
  clipr.ymax = 0.0;

  BKE_curvemap_reset(&eqcmd->curve_mapping.cm[0],
                     &clipr,
                     CURVE_PRESET_CONSTANT_MEDIAN,
                     CurveMapSlopeType::Negative);

  BLI_addtail(&semd->graphics, eqcmd);

  return eqcmd;
}

void sound_equalizermodifier_set_graphs(SoundEqualizerModifierData *semd, int number)
{
  sound_equalizermodifier_free(reinterpret_cast<StripModifierData *>(semd));
  if (number == 1) {
    sound_equalizer_add(semd, SOUND_EQUALIZER_DEFAULT_MIN_FREQ, SOUND_EQUALIZER_DEFAULT_MAX_FREQ);
  }
  else if (number == 2) {
    sound_equalizer_add(semd, 30.0, 2000.0);
    sound_equalizer_add(semd, 2000.1, 20000.0);
  }
  else if (number == 3) {
    sound_equalizer_add(semd, 30.0, 1000.0);
    sound_equalizer_add(semd, 1000.1, 5000.0);
    sound_equalizer_add(semd, 5000.1, 20000.0);
  }
}

EQCurveMappingData *sound_equalizermodifier_add_graph(SoundEqualizerModifierData *semd,
                                                      float min_freq,
                                                      float max_freq)
{
  if (min_freq < 0.0) {
    return nullptr;
  }
  if (max_freq < 0.0) {
    return nullptr;
  }
  if (max_freq <= min_freq) {
    return nullptr;
  }
  return sound_equalizer_add(semd, min_freq, max_freq);
}

void sound_equalizermodifier_init_data(StripModifierData *smd)
{
  SoundEqualizerModifierData *semd = reinterpret_cast<SoundEqualizerModifierData *>(smd);

  sound_equalizer_add(semd, SOUND_EQUALIZER_DEFAULT_MIN_FREQ, SOUND_EQUALIZER_DEFAULT_MAX_FREQ);
}

void sound_equalizermodifier_free(StripModifierData *smd)
{
  SoundEqualizerModifierData *semd = reinterpret_cast<SoundEqualizerModifierData *>(smd);
  for (EQCurveMappingData &eqcmd : semd->graphics.items_mutable()) {
    BKE_curvemapping_free_data(&eqcmd.curve_mapping);
    MEM_delete(&eqcmd);
  }
  BLI_listbase_clear(&semd->graphics);
}

void sound_equalizermodifier_copy_data(StripModifierData *target, StripModifierData *smd)
{
  SoundEqualizerModifierData *semd = reinterpret_cast<SoundEqualizerModifierData *>(smd);
  SoundEqualizerModifierData *semd_target = reinterpret_cast<SoundEqualizerModifierData *>(target);
  EQCurveMappingData *eqcmd_n;

  BLI_listbase_clear(&semd_target->graphics);

  for (EQCurveMappingData &eqcmd : semd->graphics) {
    eqcmd_n = MEM_dupalloc(&eqcmd);
    BKE_curvemapping_copy_data(&eqcmd_n->curve_mapping, &eqcmd.curve_mapping);

    eqcmd_n->next = eqcmd_n->prev = nullptr;
    BLI_addtail(&semd_target->graphics, eqcmd_n);
  }
}

#ifdef WITH_CONVOLUTION
static uint64_t sound_equalizermodifier_get_params_hash(float *buf)
{
  return XXH3_64bits(buf, sizeof(float) * SOUND_EQUALIZER_SIZE_DEFINITION);
}
#endif

AUD_Sound sound_equalizermodifier_recreator(Strip *strip,
                                            StripModifierData *smd,
                                            AUD_Sound sound_in,
                                            bool &needs_update)
{
#ifdef WITH_CONVOLUTION
  UNUSED_VARS(strip);

  SoundEqualizerModifierData *semd = (SoundEqualizerModifierData *)smd;

  /* No equalizer definition. */
  if (semd->graphics.is_empty()) {
    return sound_in;
  }

  Array<float> buf(SOUND_EQUALIZER_SIZE_DEFINITION, 0.0f);
  float interval = SOUND_EQUALIZER_DEFAULT_MAX_FREQ / float(SOUND_EQUALIZER_SIZE_DEFINITION);

  /* Visit all equalizer definitions. */
  for (EQCurveMappingData &mapping : semd->graphics) {
    CurveMapping *eq_mapping = &mapping.curve_mapping;
    BKE_curvemapping_init(eq_mapping);
    CurveMap *cm = eq_mapping->cm;
    const float minX = eq_mapping->curr.xmin;
    const float maxX = eq_mapping->curr.xmax;
    int idx = int(ceil(minX / interval));
    int i = idx;
    for (; i * interval <= maxX && i < SOUND_EQUALIZER_SIZE_DEFINITION; i++) {
      float freq = i * interval;
      float val = BKE_curvemap_evaluateF(eq_mapping, cm, freq);
      if (fabs(val) > SOUND_EQUALIZER_DEFAULT_MAX_DB) {
        val = (val / fabs(val)) * SOUND_EQUALIZER_DEFAULT_MAX_DB;
      }
      buf[i] = val;
      /* To soften lower limit, but not the first position which is the constant value */
      if (i == idx && i > 2) {
        buf[i - 1] = 0.5 * (buf[i] + buf[i - 1]);
      }
    }
    /* To soften higher limit */
    if (i < SOUND_EQUALIZER_SIZE_DEFINITION) {
      buf[i] = 0.5 * (buf[i] + buf[i - 1]);
    }
  }

  const uint64_t curr_params_hash = sound_equalizermodifier_get_params_hash(buf.data());
  /* Only make new sound when necessary. It is faster and it prevents audio glitches. */
  if (!needs_update && smd->runtime->last_sound_in == sound_in &&
      curr_params_hash == smd->runtime->params_hash)
  {
    return smd->runtime->last_sound_out;
  }

  std::shared_ptr<aud::Buffer> aud_buf = std::make_shared<aud::Buffer>(
      sizeof(float) * SOUND_EQUALIZER_SIZE_DEFINITION);
  std::memcpy(aud_buf->getBuffer(), buf.data(), sizeof(float) * SOUND_EQUALIZER_SIZE_DEFINITION);
  AUD_Sound sound_out = AUD_Sound(new aud::Equalizer(sound_in,
                                                     aud_buf,
                                                     SOUND_EQUALIZER_SIZE_DEFINITION,
                                                     SOUND_EQUALIZER_DEFAULT_MAX_FREQ,
                                                     SOUND_EQUALIZER_SIZE_CONVERSION));

  needs_update = true;
  smd->runtime->last_sound_in = sound_in;
  smd->runtime->last_sound_out = sound_out;
  smd->runtime->params_hash = curr_params_hash;

  return sound_out;
#else
  UNUSED_VARS(strip, smd, sound_in, needs_update);
  return sound_in;
#endif
}

static uint64_t pitchmodifier_get_params_hash(PitchModifierData *pmd)
{
  XXH3_state_t *state = XXH3_createState();
  XXH3_64bits_reset(state);

  XXH3_64bits_update(state, &pmd->mode, sizeof(pmd->mode));
  XXH3_64bits_update(state, &pmd->quality, sizeof(pmd->quality));
  XXH3_64bits_update(state, &pmd->semitones, sizeof(pmd->semitones));
  XXH3_64bits_update(state, &pmd->cents, sizeof(pmd->cents));
  XXH3_64bits_update(state, &pmd->ratio, sizeof(pmd->ratio));
  XXH3_64bits_update(state, &pmd->preserve_formant, sizeof(pmd->preserve_formant));

  uint64_t hash = XXH3_64bits_digest(state);
  XXH3_freeState(state);
  return hash;
}

AUD_Sound pitchmodifier_recreator(Strip * /*strip*/,
                                  StripModifierData *smd,
                                  AUD_Sound sound_in,
                                  bool &needs_update)
{
  const uint64_t curr_params_hash = pitchmodifier_get_params_hash((PitchModifierData *)smd);
  if (!needs_update && smd->runtime->last_sound_in == sound_in &&
      curr_params_hash == smd->runtime->params_hash)
  {
    return smd->runtime->last_sound_out;
  }

#if defined(WITH_AUDASPACE) && defined(WITH_RUBBERBAND)
  PitchModifierData *pmd = (PitchModifierData *)smd;

  aud::StretcherQuality quality;
  switch (pmd->quality) {
    case PITCH_QUALITY_HIGH:
      quality = aud::StretcherQuality::HIGH;
      break;
    case PITCH_QUALITY_FAST:
      quality = aud::StretcherQuality::FAST;
      break;
    case PITCH_QUALITY_CONSISTENT:
      quality = aud::StretcherQuality::CONSISTENT;
      break;
    default:
      quality = aud::StretcherQuality::HIGH;
  }

  double pitch_scale = 0;
  int mode = pmd->mode;
  if (mode == PITCH_MODE_SEMITONES) {
    pitch_scale = pow(2.0, (pmd->semitones + (pmd->cents / 100.0)) / 12.0);
  }
  else if (mode == PITCH_MODE_RATIO) {
    pitch_scale = pmd->ratio;

    if (pitch_scale <= 0.0) {
      pitch_scale = 1.0;
      pmd->ratio = 1.0;
    }
  }

  if (pitch_scale == 0) {
    if (smd->runtime->last_sound_in == sound_in) {
      return smd->runtime->last_sound_out;
    }
    return sound_in;
  }

  AUD_Sound sound_out = AUD_Sound(
      new aud::TimeStretchPitchScale(sound_in, 1, pitch_scale, quality, pmd->preserve_formant));
  needs_update = true;
  smd->runtime->last_sound_in = sound_in;
  smd->runtime->last_sound_out = sound_out;
  smd->runtime->params_hash = curr_params_hash;

  return sound_out;
#else
  if (smd->runtime->last_sound_in == sound_in) {
    return smd->runtime->last_sound_out;
  }
  else {
    return sound_in;
  }
#endif
}

#ifdef WITH_AUDASPACE
static uint64_t echomodifier_get_params_hash(EchoModifierData *emd)
{
  XXH3_state_t *state = XXH3_createState();
  XXH3_64bits_reset(state);

  XXH3_64bits_update(state, &emd->delay, sizeof(emd->delay));
  XXH3_64bits_update(state, &emd->feedback, sizeof(emd->feedback));
  XXH3_64bits_update(state, &emd->mix, sizeof(emd->mix));

  uint64_t hash = XXH3_64bits_digest(state);
  XXH3_freeState(state);
  return hash;
}
#endif

AUD_Sound echomodifier_recreator(Strip * /*strip*/,
                                 StripModifierData *smd,
                                 AUD_Sound sound_in,
                                 bool &needs_update)
{
#if defined(WITH_AUDASPACE)
  const uint64_t curr_params_hash = echomodifier_get_params_hash((EchoModifierData *)smd);
  if (!needs_update && smd->runtime->last_sound_in == sound_in &&
      curr_params_hash == smd->runtime->params_hash)
  {
    return smd->runtime->last_sound_out;
  }
  EchoModifierData *emd = (EchoModifierData *)smd;

  AUD_Sound sound_out = AUD_Sound(
      new aud::Echo(sound_in, emd->delay, emd->feedback, emd->mix, true));
  needs_update = true;
  smd->runtime->last_sound_in = sound_in;
  smd->runtime->last_sound_out = sound_out;
  smd->runtime->params_hash = curr_params_hash;
  return sound_out;
#else
  UNUSED_VARS(smd, sound_in, needs_update);
  return sound_in;
#endif
}

#ifdef WITH_AUDASPACE
static uint64_t compressormodifier_get_params_hash(CompressorModifierData *cmd)
{
  XXH3_state_t *state = XXH3_createState();
  XXH3_64bits_reset(state);

  XXH3_64bits_update(state, &cmd->threshold, sizeof(cmd->threshold));
  XXH3_64bits_update(state, &cmd->ratio, sizeof(cmd->ratio));
  XXH3_64bits_update(state, &cmd->knee, sizeof(cmd->knee));
  XXH3_64bits_update(state, &cmd->attack, sizeof(cmd->attack));
  XXH3_64bits_update(state, &cmd->release, sizeof(cmd->release));
  XXH3_64bits_update(state, &cmd->makeup_gain, sizeof(cmd->makeup_gain));

  uint64_t hash = XXH3_64bits_digest(state);
  XXH3_freeState(state);
  return hash;
}
#endif

AUD_Sound compressormodifier_recreator(Strip * /*strip*/,
                                       StripModifierData *smd,
                                       AUD_Sound sound_in,
                                       bool &needs_update)
{
#if defined(WITH_AUDASPACE)
  const uint64_t curr_params_hash = compressormodifier_get_params_hash(
      (CompressorModifierData *)smd);
  if (!needs_update && smd->runtime->last_sound_in == sound_in &&
      curr_params_hash == smd->runtime->params_hash)
  {
    return smd->runtime->last_sound_out;
  }
  CompressorModifierData *cmd = (CompressorModifierData *)smd;

  const float threshold_ratio = std::pow(10.0f, cmd->threshold / 20.0f);
  const float makeup_gain_ratio = std::pow(10.0f, cmd->makeup_gain / 20.0f);
  const float knee_ratio = std::pow(10.0f, cmd->knee / 20.0f);

  AUD_Sound sidechain = AUD_Sound(new aud::PeakDetector(sound_in));
  AUD_Sound sound_out = AUD_Sound(new aud::Compressor(sound_in,
                                                      sidechain,
                                                      threshold_ratio,
                                                      cmd->ratio,
                                                      cmd->attack,
                                                      cmd->release,
                                                      makeup_gain_ratio,
                                                      knee_ratio));
  needs_update = true;
  smd->runtime->last_sound_in = sound_in;
  smd->runtime->last_sound_out = sound_out;
  smd->runtime->params_hash = curr_params_hash;
  return sound_out;
#else
  UNUSED_VARS(smd, sound_in, needs_update);
  return sound_in;
#endif
}

const SoundModifierWorkerInfo *sound_modifier_worker_info_get(int type)
{
  for (int i = 0; workersSoundModifiers[i].type > 0; i++) {
    if (workersSoundModifiers[i].type == type) {
      return &workersSoundModifiers[i];
    }
  }
  return nullptr;
}

AUD_Sound sound_modifier_recreator(Strip *strip,
                                   StripModifierData *smd,
                                   AUD_Sound sound,
                                   bool &needs_update)
{

  /* Check if the modifier mute flag has changed. */
  if ((smd->flag & STRIP_MODIFIER_FLAG_MUTE) != (smd->runtime->flag & STRIP_MODIFIER_FLAG_MUTE)) {
    eStripModifierFlag runtime_flag = smd->runtime->flag;
    /* Update the runtime mute flag and flag the sound handle for update. */
    runtime_flag &= ~(STRIP_MODIFIER_FLAG_MUTE);            /* Clear the bit. */
    runtime_flag |= (smd->flag & STRIP_MODIFIER_FLAG_MUTE); /* Set the bit. */
    smd->runtime->flag = runtime_flag;
    needs_update = true;
  }

  if (!(smd->flag & STRIP_MODIFIER_FLAG_MUTE)) {
    const SoundModifierWorkerInfo *smwi = sound_modifier_worker_info_get(smd->type);
    return smwi->recreator(strip, smd, sound, needs_update);
  }
  return sound;
}

}  // namespace blender::seq
