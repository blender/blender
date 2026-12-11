/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup sequencer
 */

#include "BLI_math_color_c.hh"

#include "BKE_colortools.hh"

#include "BLT_translation.hh"

#include "DNA_curve_enums.h"
#include "DNA_sequence_types.h"

#include "PRF_profile.hh"

#include "SEQ_modifier.hh"
#include "SEQ_render.hh"

#include "UI_interface.hh"
#include "UI_interface_layout.hh"

#include "modifier.hh"
#include "render.hh"

namespace blender::seq {

static StripModifierData *hue_correct_new_data()
{
  HueCorrectModifierData *hcmd = MEM_new<HueCorrectModifierData>(__func__);
  int c;

  BKE_curvemapping_set_defaults(&hcmd->curve_mapping, 1, 0.0f, 0.0f, 1.0f, 1.0f, HD_AUTO);
  hcmd->curve_mapping.preset = CURVE_PRESET_MID8;

  for (c = 0; c < 3; c++) {
    CurveMap *cuma = &hcmd->curve_mapping.cm[c];
    BKE_curvemap_reset(
        cuma, &hcmd->curve_mapping.clipr, hcmd->curve_mapping.preset, CurveMapSlopeType::Positive);
  }
  /* use wrapping for all hue correct modifiers */
  hcmd->curve_mapping.flag |= CUMA_USE_WRAPPING;
  /* default to showing Saturation */
  hcmd->curve_mapping.cur = 1;
  return &hcmd->modifier;
}

static void hue_correct_free_data(StripModifierData *smd)
{
  HueCorrectModifierData *hcmd = reinterpret_cast<HueCorrectModifierData *>(smd);

  BKE_curvemapping_free_data(&hcmd->curve_mapping);
}

static StripModifierData *hue_correct_copy_data(const StripModifierData *smd)
{
  const HueCorrectModifierData *hcmd = reinterpret_cast<const HueCorrectModifierData *>(smd);
  HueCorrectModifierData *hcmd_target = MEM_dupalloc(hcmd);

  BKE_curvemapping_copy_data(&hcmd_target->curve_mapping, &hcmd->curve_mapping);
  return &hcmd_target->modifier;
}

struct HueCorrectApplyOp {
  const CurveMapping *curve_mapping;

  template<typename ImageT, typename MaskSampler>
  void apply(ImageT *image, MaskSampler &mask, int image_x, IndexRange y_range)
  {
    image += y_range.first() * image_x * 4;
    for (int64_t y : y_range) {
      mask.begin_row(y);
      for ([[maybe_unused]] int64_t x : IndexRange(image_x)) {
        /* NOTE: arguably incorrect usage of "raw" values, should be un-premultiplied.
         * Not changing behavior for now, but would be good to fix someday. */
        float4 input = load_pixel_raw(image);
        float4 result;
        result.w = input.w;

        float3 hsv;
        rgb_to_hsv(input.x, input.y, input.z, &hsv.x, &hsv.y, &hsv.z);

        /* adjust hue, scaling returned default 0.5 up to 1 */
        float f;
        f = BKE_curvemapping_evaluateF(this->curve_mapping, 0, hsv.x);
        hsv.x += f - 0.5f;

        /* adjust saturation, scaling returned default 0.5 up to 1 */
        f = BKE_curvemapping_evaluateF(this->curve_mapping, 1, hsv.x);
        hsv.y *= (f * 2.0f);

        /* adjust value, scaling returned default 0.5 up to 1 */
        f = BKE_curvemapping_evaluateF(this->curve_mapping, 2, hsv.x);
        hsv.z *= (f * 2.0f);

        hsv.x = hsv.x - floorf(hsv.x); /* mod 1.0 */
        hsv.y = math::clamp(hsv.y, 0.0f, 1.0f);

        /* convert back to rgb */
        hsv_to_rgb(hsv.x, hsv.y, hsv.z, &result.x, &result.y, &result.z);

        mask.apply_mask(input, result);
        store_pixel_raw(result, image);
        image += 4;
      }
    }
  }
};

static void hue_correct_apply(ModifierApplyContext &context, StripModifierData *smd)
{
  PRF_scope_with_name("SeqModHueCorrect", ProfileCategory::Draw);
  ensure_ibuf_is_sequencer_space(context.render_data.scene, context.result.image, false);
  ImBuf *mask = modifier_render_mask_input(context, *smd);

  HueCorrectModifierData *hcmd = reinterpret_cast<HueCorrectModifierData *>(smd);

  BKE_curvemapping_init(&hcmd->curve_mapping);

  HueCorrectApplyOp op;
  op.curve_mapping = &hcmd->curve_mapping;
  apply_modifier_op(op, context.result.image, mask, context.transform);
  if (mask != nullptr) {
    IMB_freeImBuf(mask);
  }
}

static void hue_correct_panel_draw(const bContext *C, Panel *panel)
{
  ui::Layout &layout = *panel->layout;
  PointerRNA *ptr = ui::panel_custom_data_get(panel);

  template_curve_mapping(&layout,
                         ptr,
                         "curve_mapping",
                         ui::CurveMappingLabels::HSV,
                         false,
                         false,
                         false,
                         false,
                         false);

  if (ui::Layout *mask_input_layout = layout.panel_prop(
          C, ptr, "open_mask_input_panel", IFACE_("Mask Input")))
  {
    draw_mask_input_type_settings(C, *mask_input_layout, ptr);
  }
}

static void hue_correct_register(ARegionType *region_type)
{
  modifier_panel_register(region_type, eSeqModifierType_HueCorrect, hue_correct_panel_draw);
}

static void hue_correct_write(BlendWriter *writer, const StripModifierData *smd)
{
  const HueCorrectModifierData *hmd = reinterpret_cast<const HueCorrectModifierData *>(smd);
  BKE_curvemapping_blend_write(writer, &hmd->curve_mapping);
}

static void hue_correct_read(BlendDataReader *reader, StripModifierData *smd)
{
  HueCorrectModifierData *hmd = reinterpret_cast<HueCorrectModifierData *>(smd);
  BKE_curvemapping_blend_read(reader, &hmd->curve_mapping);
}

StripModifierTypeInfo seqModifierType_HueCorrect = {
    /*idname*/ "HueCorrect",
    /*name*/ CTX_N_(BLT_I18NCONTEXT_ID_SEQUENCE, "Hue Correct"),
    /*struct_name*/ "HueCorrectModifierData",
    /*struct_size*/ sizeof(HueCorrectModifierData),
    /*new_data*/ hue_correct_new_data,
    /*free_data*/ hue_correct_free_data,
    /*copy_data*/ hue_correct_copy_data,
    /*apply*/ hue_correct_apply,
    /*panel_register*/ hue_correct_register,
    /*blend_write*/ hue_correct_write,
    /*blend_read*/ hue_correct_read,
};

};  // namespace blender::seq
