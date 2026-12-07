/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cfloat>
#include <climits>
#include <cstdlib>

#include "DNA_gpencil_legacy_types.h"
#include "DNA_shader_fx_types.h"

#include "BLI_math_rotation_c.hh"

#include "BLT_translation.hh"

#include "BKE_animsys.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "RNA_path.hh"

#include "rna_internal.hh"

#include "WM_api.hh"
#include "WM_types.hh"

namespace blender {

const EnumPropertyItem rna_enum_object_shaderfx_type_items[] = {
    {eShaderFxType_Blur, "FX_BLUR", ICON_SHADERFX, "Blur", "Apply Gaussian Blur to object"},
    {eShaderFxType_Colorize,
     "FX_COLORIZE",
     ICON_SHADERFX,
     "Colorize",
     "Apply different tint effects"},
    {eShaderFxType_Flip, "FX_FLIP", ICON_SHADERFX, "Flip", "Flip image"},
    {eShaderFxType_Glow, "FX_GLOW", ICON_SHADERFX, "Glow", "Create a glow effect"},
    {eShaderFxType_Pixel, "FX_PIXEL", ICON_SHADERFX, "Pixelate", "Pixelate image"},
    {eShaderFxType_Rim, "FX_RIM", ICON_SHADERFX, "Rim", "Add a rim to the image"},
    {eShaderFxType_Shadow, "FX_SHADOW", ICON_SHADERFX, "Shadow", "Create a shadow effect"},
    {eShaderFxType_Swirl, "FX_SWIRL", ICON_SHADERFX, "Swirl", "Create a rotation distortion"},
    {eShaderFxType_Wave,
     "FX_WAVE",
     ICON_SHADERFX,
     "Wave Distortion",
     "Apply sinusoidal deformation"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_enum_shaderfx_rim_modes_items[] = {
    {eShaderFxRimMode_Normal, "NORMAL", 0, "Regular", ""},
    {eShaderFxRimMode_Overlay, "OVERLAY", 0, "Overlay", ""},
    {eShaderFxRimMode_Add, "ADD", 0, "Add", ""},
    {eShaderFxRimMode_Subtract, "SUBTRACT", 0, "Subtract", ""},
    {eShaderFxRimMode_Multiply, "MULTIPLY", 0, "Multiply", ""},
    {eShaderFxRimMode_Divide, "DIVIDE", 0, "Divide", ""},
    {0, nullptr, 0, nullptr, nullptr}};

static const EnumPropertyItem rna_enum_shaderfx_glow_modes_items[] = {
    {eShaderFxGlowMode_Luminance, "LUMINANCE", 0, "Luminance", ""},
    {eShaderFxGlowMode_Color, "COLOR", 0, "Color", ""},
    {0, nullptr, 0, nullptr, nullptr}};

static const EnumPropertyItem rna_enum_shaderfx_colorize_modes_items[] = {
    {eShaderFxColorizeMode_GrayScale, "GRAYSCALE", 0, "Gray Scale", ""},
    {eShaderFxColorizeMode_Sepia, "SEPIA", 0, "Sepia", ""},
    {eShaderFxColorizeMode_Duotone, "DUOTONE", 0, "Duotone", ""},
    {eShaderFxColorizeMode_Transparent, "TRANSPARENT", 0, "Transparent", ""},
    {eShaderFxColorizeMode_Custom, "CUSTOM", 0, "Custom", ""},
    {0, nullptr, 0, nullptr, nullptr}};

static const EnumPropertyItem rna_enum_glow_blend_modes_items[] = {
    {eGplBlendMode_Regular, "REGULAR", 0, "Regular", ""},
    {eGplBlendMode_Add, "ADD", 0, "Add", ""},
    {eGplBlendMode_Subtract, "SUBTRACT", 0, "Subtract", ""},
    {eGplBlendMode_Multiply, "MULTIPLY", 0, "Multiply", ""},
    {eGplBlendMode_Divide, "DIVIDE", 0, "Divide", ""},
    {0, nullptr, 0, nullptr, nullptr}};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

#  include "BKE_dynamic_override.hh"
#  include "BKE_global.hh"
#  include "BKE_lib_id.hh"
#  include "BKE_shader_fx.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

namespace blender {

static StructRNA *rna_ShaderFx_refine(PointerRNA *ptr)
{
  ShaderFxData *md = static_cast<ShaderFxData *>(ptr->data);

  switch (ShaderFxType(md->type)) {
    case eShaderFxType_Blur:
      return RNA_ShaderFxBlur;
    case eShaderFxType_Colorize:
      return RNA_ShaderFxColorize;
    case eShaderFxType_Wave:
      return RNA_ShaderFxWave;
    case eShaderFxType_Pixel:
      return RNA_ShaderFxPixel;
    case eShaderFxType_Rim:
      return RNA_ShaderFxRim;
    case eShaderFxType_Shadow:
      return RNA_ShaderFxShadow;
    case eShaderFxType_Swirl:
      return RNA_ShaderFxSwirl;
    case eShaderFxType_Flip:
      return RNA_ShaderFxFlip;
    case eShaderFxType_Glow:
      return RNA_ShaderFxGlow;
      /* Default */
    case eShaderFxType_None:
    case NUM_SHADER_FX_TYPES:
    default:
      return RNA_ShaderFx;
  }

  return RNA_ShaderFx;
}

static void rna_ShaderFx_name_set(PointerRNA *ptr, const char *value)
{
  ShaderFxData *gmd = static_cast<ShaderFxData *>(ptr->data);
  char oldname[sizeof(gmd->name)];

  /* make a copy of the old name first */
  STRNCPY(oldname, gmd->name);

  /* copy the new name into the name slot */
  STRNCPY_UTF8(gmd->name, value);

  /* make sure the name is truly unique */
  if (ptr->owner_id) {
    Object *ob = id_cast<Object *>(ptr->owner_id);
    BKE_shaderfx_unique_name(&ob->shader_fx, gmd);

    /* Fix all the animation data and dynoverrides which may link to this. */
    if (Main *bmain = ob->id.owner_bmain_for_write()) {
      const std::string old_infix = RNA_path_name_to_infix(oldname);
      const std::string new_infix = RNA_path_name_to_infix(gmd->name);
      BKE_animdata_fix_paths(ob->id,
                             "shader_effects",
                             old_infix,
                             new_infix,
                             /*verify_paths=*/true,
                             *bmain);
      bke::dynoverride::fix_rna_paths_rename(*bmain,
                                             ob->id,
                                             "shader_effects",
                                             old_infix,
                                             new_infix,
                                             0,
                                             0,
                                             /*verify_paths=*/true,
                                             /*infix_is_name=*/false);
    }
  }
}

static std::optional<std::string> rna_ShaderFx_path(const PointerRNA *ptr)
{
  const ShaderFxData *gmd = static_cast<ShaderFxData *>(ptr->data);
  char name_esc[sizeof(gmd->name) * 2];

  BLI_str_escape(name_esc, gmd->name);
  return fmt::format("shader_effects[\"{}\"]", name_esc);
}

static void rna_ShaderFx_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_SHADERFX, ptr->owner_id);
}

static void rna_ShaderFx_dependency_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_ShaderFx_update(bmain, scene, ptr);
  DEG_relations_tag_update(bmain);
}

/* Objects */

static void shaderfx_object_set(Object *self, Object **ob_p, int type, PointerRNA value)
{
  Object *ob = static_cast<Object *>(value.data);

  if (!self || ob != self) {
    if (!ob || type == OB_EMPTY || ob->type == type) {
      id_lib_extern(id_cast<ID *>(ob));
      *ob_p = ob;
    }
  }
}

#  define RNA_FX_OBJECT_SET(_type, _prop, _obtype) \
    static void rna_##_type##ShaderFx_##_prop##_set( \
        PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/) \
    { \
      _type##ShaderFxData *tmd = (_type##ShaderFxData *)ptr->data; \
      shaderfx_object_set((Object *)ptr->owner_id, &tmd->_prop, _obtype, value); \
    }

RNA_FX_OBJECT_SET(Shadow, object, OB_EMPTY);
RNA_FX_OBJECT_SET(Swirl, object, OB_EMPTY);

#  undef RNA_FX_OBJECT_SET

}  // namespace blender

#else

namespace blender {

static void rna_def_shader_fx_blur(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ShaderFxBlur", "ShaderFx");
  srna.label("Gaussian Blur Effect")
      .description("Gaussian Blur effect")
      .sdna("BlurShaderFxData")
      .icon(ICON_SHADERFX);

  RNA_define_lib_overridable(true);

  srna.add_float_array("size", 2, PROP_XYZ)
      .sdna("radius")
      .range(0.0f, FLT_MAX)
      .label("Size")
      .description("Factor of Blur")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_int("samples")
      .sdna("samples")
      .range(0, 32)
      .step(2)
      .default_value(4)
      .label("Samples")
      .description("Number of Blur Samples (zero, disable blur)")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float("rotation", PROP_ANGLE)
      .sdna("rotation")
      .range(-FLT_MAX, FLT_MAX)
      .label("Rotation")
      .description("Rotation of the effect")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_bool("use_dof_mode")
      .sdna("flag", FX_BLUR_DOF_MODE)
      .label("Use as Depth Of Field")
      .description("Blur using camera depth of field")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_shader_fx_colorize(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ShaderFxColorize", "ShaderFx");
  srna.label("Colorize Effect")
      .description("Colorize effect")
      .sdna("ColorizeShaderFxData")
      .icon(ICON_SHADERFX);

  RNA_define_lib_overridable(true);

  srna.add_float("factor")
      .sdna("factor")
      .range(0, 1.0)
      .label("Factor")
      .description("Mix factor")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float_array("low_color", 4, PROP_COLOR)
      .range(0.0, 1.0)
      .sdna("low_color")
      .label("Low Color")
      .description("First color used for effect")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float_array("high_color", 4, PROP_COLOR)
      .range(0.0, 1.0)
      .sdna("high_color")
      .label("High Color")
      .description("Second color used for effect")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_enum("mode")
      .sdna("mode")
      .items(rna_enum_shaderfx_colorize_modes_items)
      .label("Mode")
      .description("Effect mode")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_shader_fx_wave(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_shaderfx_wave_type_items[] = {
      {0, "HORIZONTAL", 0, "Horizontal", ""},
      {1, "VERTICAL", 0, "Vertical", ""},
      {0, nullptr, 0, nullptr, nullptr}};

  rna::StructBuilder srna = rna::add_struct(brna, "ShaderFxWave", "ShaderFx");
  srna.label("Wave Deformation Effect")
      .description("Wave Deformation effect")
      .sdna("WaveShaderFxData")
      .icon(ICON_SHADERFX);

  RNA_define_lib_overridable(true);

  srna.add_enum("orientation")
      .sdna("orientation")
      .items(prop_shaderfx_wave_type_items)
      .label("Orientation")
      .description("Direction of the wave")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float("amplitude")
      .sdna("amplitude")
      .range(0, FLT_MAX)
      .label("Amplitude")
      .description("Amplitude of Wave")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float("period")
      .sdna("period")
      .range(0, FLT_MAX)
      .label("Period")
      .description("Period of Wave")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float("phase")
      .sdna("phase")
      .range(-FLT_MAX, FLT_MAX)
      .label("Phase")
      .description("Phase Shift of Wave")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_shader_fx_pixel(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ShaderFxPixel", "ShaderFx");
  srna.label("Pixelate Effect")
      .description("Pixelate effect")
      .sdna("PixelShaderFxData")
      .icon(ICON_SHADERFX);

  RNA_define_lib_overridable(true);

  srna.add_int_array("size", 2, PROP_PIXEL)
      .sdna("size")
      .range(1, SHRT_MAX)
      .label("Size")
      .description("Pixel size")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_bool("use_antialiasing")
      .sdna_negative("flag", FX_PIXEL_FILTER_NEAREST)
      .label("Antialiasing")
      .description("Antialias pixels")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_shader_fx_rim(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ShaderFxRim", "ShaderFx");
  srna.label("Rim Effect").description("Rim effect").sdna("RimShaderFxData").icon(ICON_SHADERFX);

  RNA_define_lib_overridable(true);

  srna.add_int_array("offset", 2, PROP_PIXEL)
      .sdna("offset")
      .range(SHRT_MIN, SHRT_MAX)
      .label("Offset")
      .description("Offset of the rim")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float_array("rim_color", 3, PROP_COLOR)
      .range(0.0, 1.0)
      .sdna("rim_rgb")
      .label("Rim Color")
      .description("Color used for Rim")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float_array("mask_color", 3, PROP_COLOR)
      .range(0.0, 1.0)
      .sdna("mask_rgb")
      .label("Mask Color")
      .description("Color that must be kept")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_enum("mode")
      .sdna("mode")
      .items(rna_enum_shaderfx_rim_modes_items)
      .label("Mode")
      .description("Blend mode")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_int_array("blur", 2, PROP_PIXEL)
      .sdna("blur")
      .range(0, SHRT_MAX)
      .label("Blur")
      .description("Number of pixels for blurring rim (set to 0 to disable)")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_int("samples")
      .sdna("samples")
      .range(0, 32)
      .step(2)
      .default_value(4)
      .label("Samples")
      .description("Number of Blur Samples (zero, disable blur)")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_shader_fx_shadow(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_shaderfx_shadow_type_items[] = {
      {0, "HORIZONTAL", 0, "Horizontal", ""},
      {1, "VERTICAL", 0, "Vertical", ""},
      {0, nullptr, 0, nullptr, nullptr}};

  rna::StructBuilder srna = rna::add_struct(brna, "ShaderFxShadow", "ShaderFx");
  srna.label("Shadow Effect")
      .description("Shadow effect")
      .sdna("ShadowShaderFxData")
      .icon(ICON_SHADERFX);

  RNA_define_lib_overridable(true);

  srna.add_pointer("object")
      .label("Object")
      .description("Object to determine center of rotation")
      .funcs(nullptr, "rna_ShadowShaderFx_object_set")
      .editable()
      .id_self_check()
      .update("rna_ShaderFx_dependency_update");

  srna.add_int_array("offset", 2, PROP_PIXEL)
      .sdna("offset")
      .range(SHRT_MIN, SHRT_MAX)
      .label("Offset")
      .description("Offset of the shadow")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float_array("scale", 2, PROP_XYZ)
      .sdna("scale")
      .range(-FLT_MAX, FLT_MAX)
      .label("Scale")
      .description("Scale of the shadow")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float_array("shadow_color", 4, PROP_COLOR)
      .range(0.0, 1.0)
      .sdna("shadow_rgba")
      .label("Shadow Color")
      .description("Color used for Shadow")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_enum("orientation")
      .sdna("orientation")
      .items(prop_shaderfx_shadow_type_items)
      .label("Orientation")
      .description("Direction of the wave")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float("amplitude")
      .sdna("amplitude")
      .range(0, FLT_MAX)
      .label("Amplitude")
      .description("Amplitude of Wave")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float("period")
      .sdna("period")
      .range(0, FLT_MAX)
      .label("Period")
      .description("Period of Wave")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float("phase")
      .sdna("phase")
      .range(-FLT_MAX, FLT_MAX)
      .label("Phase")
      .description("Phase Shift of Wave")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float("rotation", PROP_ANGLE)
      .sdna("rotation")
      .range(DEG2RAD(-360), DEG2RAD(360))
      .step(5)
      .precision(2)
      .label("Rotation")
      .description("Rotation around center or object")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_int_array("blur", 2, PROP_PIXEL)
      .sdna("blur")
      .range(0, SHRT_MAX)
      .label("Blur")
      .description("Number of pixels for blurring shadow (set to 0 to disable)")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_int("samples")
      .sdna("samples")
      .range(0, 32)
      .step(2)
      .default_value(4)
      .label("Samples")
      .description("Number of Blur Samples (zero, disable blur)")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_bool("use_object")
      .sdna("flag", FX_SHADOW_USE_OBJECT)
      .label("Use Object")
      .description("Use object as center of rotation")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_bool("use_wave")
      .sdna("flag", FX_SHADOW_USE_WAVE)
      .label("Wave")
      .description("Use wave effect")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_shader_fx_glow(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ShaderFxGlow", "ShaderFx");
  srna.label("Glow Effect")
      .description("Glow effect")
      .sdna("GlowShaderFxData")
      .icon(ICON_SHADERFX);

  RNA_define_lib_overridable(true);

  srna.add_float_array("glow_color", 3, PROP_COLOR)
      .range(0.0, 1.0)
      .sdna("glow_color")
      .label("Glow Color")
      .description("Color used for generated glow")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float("opacity", PROP_FACTOR)
      .sdna("glow_color[3]")
      .range(0.0, 1.0f)
      .label("Opacity")
      .description("Effect Opacity")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float_array("select_color", 3, PROP_COLOR)
      .range(0.0, 1.0)
      .sdna("select_color")
      .label("Select Color")
      .description("Color selected to apply glow")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_enum("mode")
      .sdna("mode")
      .items(rna_enum_shaderfx_glow_modes_items)
      .label("Mode")
      .description("Glow mode")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float("threshold", PROP_FACTOR)
      .sdna("threshold")
      .range(0.0f, 1.0f)
      .step(0.1f)
      .label("Threshold")
      .description("Limit to select color for glow effect")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  /* Use blur fields to make compatible with blur filter */
  srna.add_float_array("size", 2, PROP_XYZ)
      .sdna("blur")
      .range(0.0f, FLT_MAX)
      .label("Size")
      .description("Size of the effect")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_int("samples")
      .sdna("samples")
      .range(1, 32)
      .step(2)
      .default_value(4)
      .label("Samples")
      .description("Number of Blur Samples")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_bool("use_glow_under")
      .sdna("flag", FX_GLOW_USE_ALPHA)
      .label("Glow Under")
      .description("Glow only areas with alpha (not supported with Regular blend mode)")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float("rotation", PROP_ANGLE)
      .sdna("rotation")
      .range(-FLT_MAX, FLT_MAX)
      .label("Rotation")
      .description("Rotation of the effect")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  /* blend mode */
  srna.add_enum("blend_mode")
      .sdna("blend_mode")
      .items(rna_enum_glow_blend_modes_items)
      .label("Blend Mode")
      .description("Blend mode")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_shader_fx_swirl(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ShaderFxSwirl", "ShaderFx");
  srna.label("Swirl Effect")
      .description("Swirl effect")
      .sdna("SwirlShaderFxData")
      .icon(ICON_SHADERFX);

  RNA_define_lib_overridable(true);

  srna.add_int("radius", PROP_PIXEL)
      .sdna("radius")
      .range(0, SHRT_MAX)
      .label("Radius")
      .description("Radius to apply")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_float("angle", PROP_ANGLE)
      .sdna("angle")
      .range(DEG2RAD(-5 * 360), DEG2RAD(5 * 360))
      .step(5)
      .precision(2)
      .label("Angle")
      .description("Angle of rotation")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_bool("use_transparent")
      .sdna("flag", FX_SWIRL_MAKE_TRANSPARENT)
      .label("Transparent")
      .description("Make image transparent outside of radius")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_pointer("object")
      .label("Object")
      .description("Object to determine center location")
      .funcs(nullptr, "rna_SwirlShaderFx_object_set")
      .editable()
      .id_self_check()
      .update("rna_ShaderFx_dependency_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_shader_fx_flip(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ShaderFxFlip", "ShaderFx");
  srna.label("Flip Effect")
      .description("Flip effect")
      .sdna("FlipShaderFxData")
      .icon(ICON_SHADERFX);

  RNA_define_lib_overridable(true);

  srna.add_bool("use_flip_x")
      .sdna("flag", FX_FLIP_HORIZONTAL)
      .label("Horizontal")
      .description("Flip image horizontally")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  srna.add_bool("use_flip_y")
      .sdna("flag", FX_FLIP_VERTICAL)
      .label("Vertical")
      .description("Flip image vertically")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update");

  RNA_define_lib_overridable(false);
}

void RNA_def_shader_fx(BlenderRNA *brna)
{
  /* data */
  rna::StructBuilder srna = rna::add_struct(brna, "ShaderFx");
  srna.label("ShaderFx")
      .description("Effect affecting the Grease Pencil object")
      .refine_func("rna_ShaderFx_refine")
      .path_func("rna_ShaderFx_path")
      .sdna("ShaderFxData");

  /* strings */
  srna.add_string("name")
      .funcs(nullptr, nullptr, "rna_ShaderFx_name_set")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .label("Name")
      .description("Effect name")
      .update(NC_OBJECT | ND_SHADERFX | NA_RENAME)
      .name_property();

  /* enums */
  srna.add_enum("type")
      .editable(false)
      .sdna("type")
      .items(rna_enum_object_shaderfx_type_items)
      .label("Type")
      .translation_context(BLT_I18NCONTEXT_ID_ID); /* Abused, for "Light"... */

  /* flags */
  srna.add_bool("show_viewport")
      .sdna("mode", eShaderFxMode_Realtime)
      .label("Realtime")
      .description("Display effect in viewport")
      .library_editable()
      .overridable_library()
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update")
      .icon(ICON_RESTRICT_VIEW_ON, 1);

  srna.add_bool("show_render")
      .sdna("mode", eShaderFxMode_Render)
      .overridable_library()
      .label("Render")
      .description("Use effect during render")
      .icon(ICON_RESTRICT_RENDER_ON, 1)
      .update(NC_OBJECT | ND_SHADERFX);

  srna.add_bool("show_in_editmode")
      .sdna("mode", eShaderFxMode_Editmode)
      .label("Edit Mode")
      .description("Display effect in Edit mode")
      .update(NC_OBJECT | ND_SHADERFX, "rna_ShaderFx_update")
      .icon(ICON_EDITMODE_HLT);

  srna.add_bool("show_expanded")
      .no_deg_update()
      .sdna("ui_expand_flag")
      .overridable_library()
      .label("Expanded")
      .description("Set effect expansion in the user interface")
      .icon(ICON_RIGHTARROW, 1);

  /* types */
  rna_def_shader_fx_blur(brna);
  rna_def_shader_fx_colorize(brna);
  rna_def_shader_fx_wave(brna);
  rna_def_shader_fx_pixel(brna);
  rna_def_shader_fx_rim(brna);
  rna_def_shader_fx_shadow(brna);
  rna_def_shader_fx_glow(brna);
  rna_def_shader_fx_swirl(brna);
  rna_def_shader_fx_flip(brna);
}

}  // namespace blender

#endif
