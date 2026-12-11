/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup sequencer
 */

#include "BKE_colortools.hh"

#include "BLT_translation.hh"

#include "DNA_curve_enums.h"
#include "DNA_sequence_types.h"

#include "PRF_profile.hh"

#include "SEQ_modifier.hh"
#include "SEQ_render.hh"

#include "UI_interface.hh"
#include "UI_interface_c.hh"
#include "UI_interface_layout.hh"

#include "modifier.hh"
#include "render.hh"

namespace blender::seq {

static StripModifierData *curves_new_data()
{
  CurvesModifierData *cmd = MEM_new<CurvesModifierData>(__func__);

  BKE_curvemapping_set_defaults(&cmd->curve_mapping, 4, 0.0f, 0.0f, 1.0f, 1.0f, HD_AUTO);
  return &cmd->modifier;
}

static void curves_free_data(StripModifierData *smd)
{
  CurvesModifierData *cmd = reinterpret_cast<CurvesModifierData *>(smd);

  BKE_curvemapping_free_data(&cmd->curve_mapping);
}

static StripModifierData *curves_copy_data(const StripModifierData *smd)
{
  const CurvesModifierData *cmd = reinterpret_cast<const CurvesModifierData *>(smd);
  CurvesModifierData *cmd_target = MEM_dupalloc(cmd);

  BKE_curvemapping_copy_data(&cmd_target->curve_mapping, &cmd->curve_mapping);
  return &cmd_target->modifier;
}

struct CurvesApplyOp {
  const CurveMapping *curve_mapping;

  template<typename ImageT, typename MaskSampler>
  void apply(ImageT *image, MaskSampler &mask, int image_x, IndexRange y_range)
  {
    image += y_range.first() * image_x * 4;
    for (int64_t y : y_range) {
      mask.begin_row(y);
      for ([[maybe_unused]] int64_t x : IndexRange(image_x)) {
        float4 input = load_pixel_premul(image);

        float4 result;
        BKE_curvemapping_evaluate_premulRGBF(this->curve_mapping, result, input);
        result.w = input.w;

        mask.apply_mask(input, result);
        store_pixel_premul(result, image);
        image += 4;
      }
    }
  }
};

static void curves_apply(ModifierApplyContext &context, StripModifierData *smd)
{
  PRF_scope_with_name("SeqModCurves", ProfileCategory::Draw);
  ensure_ibuf_is_sequencer_space(context.render_data.scene, context.result.image, false);
  ImBuf *mask = modifier_render_mask_input(context, *smd);

  CurvesModifierData *cmd = reinterpret_cast<CurvesModifierData *>(smd);

  const float black[3] = {0.0f, 0.0f, 0.0f};
  const float white[3] = {1.0f, 1.0f, 1.0f};

  BKE_curvemapping_init(&cmd->curve_mapping);

  BKE_curvemapping_premultiply(&cmd->curve_mapping, false);
  BKE_curvemapping_set_black_white(&cmd->curve_mapping, black, white);

  CurvesApplyOp op;
  op.curve_mapping = &cmd->curve_mapping;
  apply_modifier_op(op, context.result.image, mask, context.transform);

  BKE_curvemapping_premultiply(&cmd->curve_mapping, true);
  if (mask != nullptr) {
    IMB_freeImBuf(mask);
  }
}

static void curves_panel_draw(const bContext *C, Panel *panel)
{
  ui::Layout &layout = *panel->layout;
  PointerRNA *ptr = ui::panel_custom_data_get(panel);

  template_curve_mapping(&layout,
                         ptr,
                         "curve_mapping",
                         ui::CurveMappingLabels::CRGB,
                         false,
                         false,
                         false,
                         true,
                         false);

  if (ui::Layout *mask_input_layout = layout.panel_prop(
          C, ptr, "open_mask_input_panel", IFACE_("Mask Input")))
  {
    draw_mask_input_type_settings(C, *mask_input_layout, ptr);
  }
}

static void curves_register(ARegionType *region_type)
{
  modifier_panel_register(region_type, eSeqModifierType_Curves, curves_panel_draw);
}

static void curves_write(BlendWriter *writer, const StripModifierData *smd)
{
  const CurvesModifierData *cmd = reinterpret_cast<const CurvesModifierData *>(smd);
  BKE_curvemapping_blend_write(writer, &cmd->curve_mapping);
}

static void curves_read(BlendDataReader *reader, StripModifierData *smd)
{
  CurvesModifierData *cmd = reinterpret_cast<CurvesModifierData *>(smd);
  BKE_curvemapping_blend_read(reader, &cmd->curve_mapping);
}

StripModifierTypeInfo seqModifierType_Curves = {
    /*idname*/ "Curves",
    /*name*/ CTX_N_(BLT_I18NCONTEXT_ID_SEQUENCE, "Curves"),
    /*struct_name*/ "CurvesModifierData",
    /*struct_size*/ sizeof(CurvesModifierData),
    /*new_data*/ curves_new_data,
    /*free_data*/ curves_free_data,
    /*copy_data*/ curves_copy_data,
    /*apply*/ curves_apply,
    /*panel_register*/ curves_register,
    /*blend_write*/ curves_write,
    /*blend_read*/ curves_read,
};

};  // namespace blender::seq
