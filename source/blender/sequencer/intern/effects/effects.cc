/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 * SPDX-FileCopyrightText: 2003-2024 Blender Authors
 * SPDX-FileCopyrightText: 2005-2006 Peter Schlaile <peter [at] schlaile [dot] de>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup sequencer
 */

#include "BLI_math_filter.hh"

#include "BKE_fcurve.hh"
#include "BKE_scene.hh"

#include "DNA_scene_types.h"
#include "DNA_sequence_types.h"

#include "IMB_colormanagement.hh"
#include "IMB_imbuf.hh"
#include "IMB_metadata.hh"

#include "PRF_profile.hh"

#include "RNA_prototypes.hh"

#include "SEQ_render.hh"

#include "effects.hh"
#include "render.hh"

namespace blender::seq {

SeqResult prepare_effect_imbufs(const RenderData *context,
                                const SeqResult &ibuf1,
                                const SeqResult &ibuf2,
                                bool uninitialized_pixels)
{
  PRF_scope_with_name("SeqFxPrepareImbufs", ProfileCategory::Draw);
  SeqResult out;
  Scene *scene = context->scene;
  int x = context->rectx;
  int y = context->recty;
  ImBufFlags base_flags = uninitialized_pixels ? ImBufFlags::UninitializedPixels :
                                                 ImBufFlags::Zero;

  /* Convert everything to the sequencer colorspace before applying the effects. */
  const ColorSpace *sequencer_colorspace = IMB_colormanagement_space_get_named(
      scene->sequencer_colorspace_settings.name);
  const bool use_float =
      (ibuf1.is_valid() &&
       (ibuf1.image->float_data() || &ibuf1.image->byte_colorspace() != sequencer_colorspace)) ||
      (ibuf2.is_valid() &&
       (ibuf2.image->float_data() || &ibuf2.image->byte_colorspace() != sequencer_colorspace));

  out.image = IMB_allocImBuf(x,
                             y,
                             (use_float ? ImBufFlags::FloatData : ImBufFlags::ByteData) |
                                 base_flags | ImBufFlags::PoolPixels);
  seq_imbuf_assign_sequencer_space(scene, out.image);

  if (use_float) {
    if (ibuf1.is_valid()) {
      ensure_ibuf_is_sequencer_space(scene, ibuf1.image, true);
    }
    if (ibuf2.is_valid()) {
      ensure_ibuf_is_sequencer_space(scene, ibuf2.image, true);
    }
  }

  /* If effect only affecting a single channel, forward input's metadata to the output. */
  if (ibuf1.is_valid() && ibuf1.image == ibuf2.image) {
    IMB_metadata_copy(out.image, ibuf1.image);
  }

  return out;
}

Array<float> make_gaussian_blur_kernel(float rad, int size)
{
  int n = 2 * size + 1;
  Array<float> gaussian(n);

  float sum = 0.0f;
  float fac = (rad > 0.0f ? 1.0f / rad : 0.0f);
  for (int i = -size; i <= size; i++) {
    float val = math::filter_kernel_value(math::FilterKernel::Gauss, float(i) * fac);
    sum += val;
    gaussian[i + size] = val;
  }

  float inv_sum = 1.0f / sum;
  for (int i = 0; i < n; i++) {
    gaussian[i] *= inv_sum;
  }

  return gaussian;
}

static void init_noop(Strip * /*strip*/) {}

static void copy_effect_default(Strip *dst, const Strip *src, const int /*flag*/)
{
  /* Effects with data must have their own copy callback. */
  BLI_assert(src->effectdata == nullptr);
  UNUSED_VARS_NDEBUG(src);
  dst->effectdata = nullptr;
}

static StripEarlyOut early_out_noop(const Strip * /*strip*/, float /*fac*/)
{
  return StripEarlyOut::DoEffect;
}

StripEarlyOut early_out_fade(const Strip * /*strip*/, float fac)
{
  if (fac == 0.0f) {
    return StripEarlyOut::UseInput1;
  }
  if (fac == 1.0f) {
    return StripEarlyOut::UseInput2;
  }
  return StripEarlyOut::DoEffect;
}

StripEarlyOut early_out_mul_input2(const Strip * /*strip*/, float fac)
{
  if (fac == 0.0f) {
    return StripEarlyOut::UseInput1;
  }
  return StripEarlyOut::DoEffect;
}

StripEarlyOut early_out_mul_input1(const Strip * /*strip*/, float fac)
{
  if (fac == 0.0f) {
    return StripEarlyOut::UseInput2;
  }
  return StripEarlyOut::DoEffect;
}

void effect_ensure_initialized(Strip *strip)
{
  if (strip->effectdata == nullptr) {
    EffectHandle h = strip_effect_handle_get(strip);
    if (h.init != nullptr) {
      h.init(strip);
    }
  }
}

void effect_free(Strip *strip)
{
  EffectHandle h = strip_effect_handle_get(strip);
  if (h.free != nullptr) {
    h.free(strip, true);
    BLI_assert(strip->effectdata == nullptr);
  }
}

EffectHandle effect_handle_get(StripType strip_type)
{
  EffectHandle rval;

  rval.init = init_noop;
  rval.free = nullptr;
  rval.early_out = early_out_noop;
  rval.execute = nullptr;
  rval.copy = copy_effect_default;

  switch (strip_type) {
    case STRIP_TYPE_CROSS:
      cross_effect_get_handle(rval);
      break;
    case STRIP_TYPE_GAMCROSS:
      gamma_cross_effect_get_handle(rval);
      break;
    case STRIP_TYPE_COMPOSITOR:
      compositor_effect_get_handle(rval);
      break;
    case STRIP_TYPE_ADD:
      add_effect_get_handle(rval);
      break;
    case STRIP_TYPE_SUB:
      sub_effect_get_handle(rval);
      break;
    case STRIP_TYPE_MUL:
      mul_effect_get_handle(rval);
      break;
    case STRIP_TYPE_COLORMIX:
      color_mix_effect_get_handle(rval);
      break;
    case STRIP_TYPE_ALPHAOVER:
      alpha_over_effect_get_handle(rval);
      break;
    case STRIP_TYPE_ALPHAUNDER:
      alpha_under_effect_get_handle(rval);
      break;
    case STRIP_TYPE_WIPE:
      wipe_effect_get_handle(rval);
      break;
    case STRIP_TYPE_GLOW:
      glow_effect_get_handle(rval);
      break;
    case STRIP_TYPE_SPEED:
      speed_effect_get_handle(rval);
      break;
    case STRIP_TYPE_COLOR:
      solid_color_effect_get_handle(rval);
      break;
    case STRIP_TYPE_MULTICAM:
      multi_camera_effect_get_handle(rval);
      break;
    case STRIP_TYPE_ADJUSTMENT:
      adjustment_effect_get_handle(rval);
      break;
    case STRIP_TYPE_GAUSSIAN_BLUR:
      gaussian_blur_effect_get_handle(rval);
      break;
    case STRIP_TYPE_TEXT:
      text_effect_get_handle(rval);
      break;
    default:
      break;
  }

  return rval;
}

static EffectHandle effect_handle_for_blend_mode_get(StripBlendMode blend)
{
  EffectHandle rval;

  rval.init = init_noop;
  rval.free = nullptr;
  rval.early_out = early_out_noop;
  rval.execute = nullptr;
  rval.copy = nullptr;

  switch (blend) {
    case STRIP_BLEND_CROSS:
      cross_effect_get_handle(rval);
      break;
    case STRIP_BLEND_ADD:
      add_effect_get_handle(rval);
      break;
    case STRIP_BLEND_SUB:
      sub_effect_get_handle(rval);
      break;
    case STRIP_BLEND_ALPHAOVER:
      alpha_over_effect_get_handle(rval);
      break;
    case STRIP_BLEND_ALPHAUNDER:
      alpha_under_effect_get_handle(rval);
      break;
    case STRIP_BLEND_GAMCROSS:
      gamma_cross_effect_get_handle(rval);
      break;
    case STRIP_BLEND_MUL:
      mul_effect_get_handle(rval);
      break;
    case STRIP_BLEND_SCREEN:
    case STRIP_BLEND_LIGHTEN:
    case STRIP_BLEND_DODGE:
    case STRIP_BLEND_DARKEN:
    case STRIP_BLEND_COLOR_BURN:
    case STRIP_BLEND_LINEAR_BURN:
    case STRIP_BLEND_OVERLAY:
    case STRIP_BLEND_HARD_LIGHT:
    case STRIP_BLEND_SOFT_LIGHT:
    case STRIP_BLEND_PIN_LIGHT:
    case STRIP_BLEND_LIN_LIGHT:
    case STRIP_BLEND_VIVID_LIGHT:
    case STRIP_BLEND_HUE:
    case STRIP_BLEND_SATURATION:
    case STRIP_BLEND_VALUE:
    case STRIP_BLEND_BLEND_COLOR:
    case STRIP_BLEND_DIFFERENCE:
    case STRIP_BLEND_EXCLUSION:
      blend_mode_effect_get_handle(rval);
      break;
    default:
      break;
  }

  return rval;
}

EffectHandle strip_effect_handle_get(Strip *strip)
{
  EffectHandle h = {};
  if (strip->is_effect()) {
    h = effect_handle_get(strip->type);
  }
  return h;
}

EffectHandle strip_blend_mode_handle_get(Strip *strip)
{
  EffectHandle h = {};
  if (strip->blend_mode != STRIP_BLEND_REPLACE) {
    h = effect_handle_for_blend_mode_get(strip->blend_mode);
  }
  return h;
}

static float transition_fader_calc(const Scene *scene, const Strip *strip, float timeline_frame)
{
  float fac = float(timeline_frame - strip->left_handle());
  /* Compositor with no inputs can have strip->len not be updated,
   * since most of existing editing code assumes no-input effects never need the length.
   * So for the fader, just calculated it here directly. */
  if (strip->type == STRIP_TYPE_COMPOSITOR) {
    fac /= strip->enddisp - strip->startdisp;
  }
  else {
    fac /= strip->content_duration(scene);
  }
  fac = math::clamp(fac, 0.0f, 1.0f);
  return fac;
}

float effect_fader_calc(Scene *scene,
                        Strip *strip,
                        float timeline_frame,
                        const bool is_current_frame)
{
  if (strip->flag & SEQ_USE_EFFECT_DEFAULT_FADE) {
    if (effect_is_transition(strip->type)) {
      return transition_fader_calc(scene, strip, timeline_frame);
    }
    return 1.0f;
  }

  const FCurve *fcu = id_data_find_fcurve(
      &scene->id, strip, RNA_Strip, "effect_fader", 0, nullptr);
  if (fcu) {
    /* At the current frame, a value that differs from the curve is an interactive user edit
     * that has not been committed to the curve yet. Use it directly so that preview reflects
     * this edited state. Note that we need to evaluate at the scene time, so that a retimed
     * meta strip case is covered. */
    if (is_current_frame &&
        strip->effect_fader != evaluate_fcurve(fcu, BKE_scene_frame_get(scene)))
    {
      return strip->effect_fader;
    }
    return evaluate_fcurve(fcu, timeline_frame);
  }
  return strip->effect_fader;
}

int effect_type_get_min_num_inputs(StripType type)
{
  if (!strip_type_is_effect(type)) {
    return 0;
  }

  /* Zero input effects. Note: compositor is here too, but it supports
   * any input count. */
  if (ELEM(type,
           STRIP_TYPE_ADJUSTMENT,
           STRIP_TYPE_MULTICAM,
           STRIP_TYPE_COLOR,
           STRIP_TYPE_TEXT,
           STRIP_TYPE_COMPOSITOR))
  {
    return 0;
  }

  /* One input effects. */
  if (ELEM(type, STRIP_TYPE_GAUSSIAN_BLUR, STRIP_TYPE_GLOW, STRIP_TYPE_SPEED)) {
    return 1;
  }

  /* Others are two inputs. */
  return 2;
}

bool strip_type_is_effect(StripType type)
{
  return (type >= STRIP_TYPE_CROSS && type <= STRIP_TYPE_COMPOSITOR) ||
         (type >= STRIP_TYPE_WIPE && type <= STRIP_TYPE_ADJUSTMENT) ||
         (type >= STRIP_TYPE_GAUSSIAN_BLUR && type <= STRIP_TYPE_COLORMIX);
}

bool effect_is_transition(StripType type)
{
  return ELEM(type, STRIP_TYPE_CROSS, STRIP_TYPE_GAMCROSS, STRIP_TYPE_WIPE, STRIP_TYPE_COMPOSITOR);
}

}  // namespace blender::seq
