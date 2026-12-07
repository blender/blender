/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "BLI_math_rotation_c.hh"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "RNA_types.hh"
#include "rna_internal.hh"

#include "DNA_light_types.h"

#include "IMB_colormanagement.hh"

#ifdef RNA_RUNTIME

#  include "MEM_guardedalloc.h"

#  include "BLI_math_matrix_types.hh"

#  include "BKE_context.hh"
#  include "BKE_light.h"
#  include "BKE_main.hh"
#  include "BKE_texture.h"

#  include "DEG_depsgraph.hh"

#  include "NOD_defaults.hh"

#  include "WM_api.hh"
#  include "WM_types.hh"

#  include "ED_node.hh"

namespace blender {

static StructRNA *rna_Light_refine(PointerRNA *ptr)
{
  Light *la = static_cast<Light *>(ptr->data);

  switch (la->type) {
    case LA_LOCAL:
      return RNA_PointLight;
    case LA_SUN:
      return RNA_SunLight;
    case LA_SPOT:
      return RNA_SpotLight;
    case LA_AREA:
      return RNA_AreaLight;
    default:
      return RNA_Light;
  }
}

static void rna_Light_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Light *la = id_cast<Light *>(ptr->owner_id);

  DEG_id_tag_update(&la->id, 0);
  WM_main_add_notifier(NC_LAMP | ND_LIGHTING, la);
}

static void rna_Light_draw_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Light *la = id_cast<Light *>(ptr->owner_id);

  DEG_id_tag_update(&la->id, 0);
  WM_main_add_notifier(NC_LAMP | ND_LIGHTING_DRAW, la);
}

static bool rna_Light_use_nodes_get(PointerRNA * /*ptr*/)
{
  /* #use_nodes is deprecated. All lights now use nodes. */
  return true;
}

static void rna_Light_use_nodes_set(PointerRNA * /*ptr*/, bool /*new_value*/)
{
  /* #use_nodes is deprecated. Setting the property has no effect.
   * Note: Users will get a warning through the RNA deprecation warning, so no need to log a
   * warning here. */
  return;
}

static void rna_Light_temperature_color_get(PointerRNA *ptr, float *color)
{
  Light *la = static_cast<Light *>(ptr->data);

  if (la->mode & LA_USE_TEMPERATURE) {
    float rgb[4];
    IMB_colormanagement_blackbody_temperature_to_rgb(rgb, la->temperature);

    color[0] = rgb[0];
    color[1] = rgb[1];
    color[2] = rgb[2];
  }
  else {
    copy_v3_fl(color, 1.0f);
  }
}

static float rna_Light_area(Light *light, const float matrix_world[16])
{
  float4x4 mat(matrix_world);
  return BKE_light_area(*light, mat);
}

}  // namespace blender

#else

namespace blender {

/* NOTE(@dingto): Don't define icons here,
 * so they don't show up in the Light UI (properties editor). */

static const EnumPropertyItem rna_enum_light_type_items_data[] = {
    {LA_LOCAL, "POINT", 0, "Point", "Omnidirectional point light source"},
    {LA_SUN, "SUN", 0, "Sun", "Constant direction parallel ray light source"},
    {LA_SPOT, "SPOT", 0, "Spot", "Directional cone light source"},
    {LA_AREA, "AREA", 0, "Area", "Directional area light source"},
};

const Span<EnumPropertyItem> rna_enum_light_type_items = rna_enum_light_type_items_data;

static void rna_def_light_api(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("area", "rna_Light_area");
  func.description(
      "Compute light area based on type and shape. The normalize "
      "option divides light intensity by this area");
  func.add_float_array("matrix_world", {4, 4}, PROP_MATRIX)
      .label("")
      .description("Object to world space transformation matrix");
  func.add_float("area").function_return();
}

static void rna_def_light(BlenderRNA *brna)
{
  static const float default_color[3] = {1.0f, 1.0f, 1.0f};

  rna::StructBuilder srna = rna::add_struct(brna, "Light", "ID");
  srna.sdna("Light")
      .refine_func("rna_Light_refine")
      .label("Light")
      .description("Light data-block for lighting a scene")
      .translation_context(BLT_I18NCONTEXT_ID_LIGHT)
      .icon(ICON_LIGHT_DATA);

  RNA_define_lib_overridable(true);

  srna.add_enum("type")
      .items(rna_enum_light_type_items)
      .label("Type")
      .description("Type of light")
      .translation_context(BLT_I18NCONTEXT_ID_LIGHT)
      .update("rna_Light_draw_update");

  srna.add_bool("use_temperature")
      .sdna("mode", LA_USE_TEMPERATURE)
      .label("Use Temperature")
      .description("Use blackbody temperature to define a natural light color")
      .translation_context(BLT_I18NCONTEXT_ID_LIGHT)
      .update("rna_Light_draw_update");

  srna.add_float_array("color", 3, PROP_COLOR)
      .sdna("r")
      .default_value(default_color)
      .label("Color")
      .description("Light color")
      .update("rna_Light_draw_update");

  srna.add_float("temperature", PROP_COLOR_TEMPERATURE)
      .sdna("temperature")
      .range(800.0f, 20000.0f)
      .step(400.0f)
      .precision(1)
      .label("Temperature")
      .description("Light color temperature in Kelvin")
      .update("rna_Light_update");

  RNA_define_lib_overridable(false);

  /* Excluded from being overridable because it's a read-only property with a
   * dynamically-generated value based on the 'temperature' property above. */
  srna.add_float_array("temperature_color", 3, PROP_COLOR)
      .editable(false)
      .funcs("rna_Light_temperature_color_get")
      .label("Temperature Color")
      .description("Color from Temperature")
      .update("rna_Light_draw_update");

  RNA_define_lib_overridable(true);

  srna.add_float("specular_factor", PROP_FACTOR)
      .sdna("spec_fac")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(0.01)
      .precision(2)
      .label("Specular Factor")
      .description("Specular reflection multiplier")
      .update("rna_Light_update");

  srna.add_float("diffuse_factor", PROP_FACTOR)
      .sdna("diff_fac")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(0.01)
      .precision(2)
      .label("Diffuse Factor")
      .description("Diffuse reflection multiplier")
      .update("rna_Light_update");

  srna.add_float("transmission_factor", PROP_FACTOR)
      .sdna("transmission_fac")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(0.01)
      .precision(2)
      .label("Transmission Factor")
      .description("Transmission light multiplier")
      .update("rna_Light_update");

  srna.add_float("volume_factor", PROP_FACTOR)
      .sdna("volume_fac")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(0.01)
      .precision(2)
      .label("Volume Factor")
      .description("Volume light multiplier")
      .update("rna_Light_update");

  srna.add_bool("use_custom_distance")
      .sdna("mode", LA_CUSTOM_ATTENUATION)
      .label("Custom Attenuation")
      .description("Use custom attenuation distance instead of global light threshold")
      .update("rna_Light_update");

  srna.add_float("cutoff_distance", PROP_DISTANCE)
      .sdna("att_dist")
      .range(0.0f, FLT_MAX)
      .soft_range(0.01f, 100.0f)
      .step(1.0)
      .precision(2)
      .label("Cutoff Distance")
      .description("Distance at which the light influence will be set to 0")
      .update("rna_Light_update");

  srna.add_bool("use_shadow").sdna("mode", LA_SHADOW).update("rna_Light_draw_update");

  srna.add_float("exposure", PROP_FACTOR)
      .default_value(0.0f)
      .range(-32.0f, 32.0f)
      .soft_range(-10.0f, 10.0f)
      .step(1)
      .label("Exposure")
      .description(
          "Scales the power of the light exponentially, multiplying the intensity by 2^exposure")
      .update("rna_Light_update");

  srna.add_bool("normalize")
      .sdna_negative("mode", LA_UNNORMALIZED)
      .animatable(false)
      .label("Normalize")
      .description(
          "Normalize intensity by light area, for consistent total light "
          "output regardless of size and shape")
      .update("rna_Light_draw_update");

  RNA_define_lib_overridable(false);

  /* nodes */
  srna.add_pointer("node_tree")
      .sdna("nodetree")
      .no_ownership(false)
      .overridable_library()
      .label("Node Tree")
      .description("Node tree for node based lights");

  srna.add_bool("use_nodes")
      .sdna("use_nodes", 1)
      .animatable(false)
      .label("Use Nodes")
      .description("Use shader nodes to render the light")
      .funcs("rna_Light_use_nodes_get", "rna_Light_use_nodes_set")
      .deprecated(
          "Unused but kept for compatibility reasons. Setting the property "
          "has no effect, and getting it always returns True.",
          501,
          600);

  /* common */
  rna_def_animdata_common(srna);
  rna_def_light_api(srna);
}

static void rna_def_light_energy(rna::StructBuilder srna, const short light_type)
{
  RNA_define_lib_overridable(true);

  switch (light_type) {
    case LA_SUN: {
      /* Distant light strength has no unit defined,
       * it's proportional to 'watt/m^2' and is not sensitive to scene unit scale. */
      srna.add_float("energy")
          .soft_range(0.0f, 10.0f)
          .step(1)
          .label("Strength")
          .description("Sunlight strength in watts per meter squared (W/m²)")
          .translation_context(BLT_I18NCONTEXT_ID_LIGHT)
          .update("rna_Light_draw_update");
      break;
    }
    case LA_SPOT: {
      /* Lights with a location have radiometric power in Watts,
       * which is sensitive to scene unit scale. */
      srna.add_float("energy")
          .soft_range(0.0f, 1000000.0f)
          .label("Power")
          .description(
              "The energy this light would emit over its entire area "
              "if it wasn't limited by the spot angle, in units of radiant power (W)")
          .translation_context(BLT_I18NCONTEXT_ID_LIGHT)
          .update("rna_Light_draw_update");
      break;
    }
    default: {
      /* Lights with a location have radiometric power in Watts,
       * which is sensitive to scene unit scale. */
      srna.add_float("energy")
          .soft_range(0.0f, 1000000.0f)
          .label("Power")
          .description(
              "Light energy emitted over the entire area of the light in all "
              "directions, in units of radiant power (W)")
          .translation_context(BLT_I18NCONTEXT_ID_LIGHT)
          .update("rna_Light_draw_update");
      break;
    }
  }

  RNA_define_lib_overridable(false);
}

static void rna_def_light_shadow(rna::StructBuilder srna, bool sun)
{
  RNA_define_lib_overridable(true);

  srna.add_float("shadow_buffer_clip_start", PROP_DISTANCE)
      .sdna("clipsta")
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .label("Shadow Buffer Clip Start")
      .description("Shadow map clip start, below which objects will not generate shadows")
      .update("rna_Light_draw_update");

  srna.add_float("shadow_soft_size", PROP_DISTANCE)
      .sdna("radius")
      .range(0.0f, FLT_MAX)
      .soft_range(0, 100)
      .step(0.1)
      .label("Shadow Soft Size")
      .description("Light size for ray shadow sampling (Raytraced shadows)")
      .update("rna_Light_draw_update");

  /* Eevee */
  srna.add_float("shadow_filter_radius")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 5.0f)
      .step(1.0f)
      .precision(2)
      .label("Shadow Filter Radius")
      .description("Blur shadow aliasing using Percentage Closer Filtering")
      .update("rna_Light_update");

  srna.add_float("shadow_maximum_resolution", PROP_DISTANCE)
      .range(0.0f, FLT_MAX)
      .soft_range(0.0001f, 0.020f)
      .step(0.05f)
      .precision(4)
      .label("Shadows Resolution Limit")
      .description(
          "Minimum size of a shadow map pixel. Higher values use less memory at "
          "the cost of shadow quality.")
      .update("rna_Light_update");

  srna.add_bool("use_shadow_jitter")
      .sdna("mode", LA_SHADOW_JITTER)
      .label("Shadow Jitter")
      .description(
          "Enable jittered soft shadows to increase shadow precision (disabled in viewport unless "
          "enabled in the render settings). Has a high performance impact.")
      .update("rna_Light_update");

  srna.add_float("shadow_jitter_overblur", PROP_PERCENTAGE)
      .range(0.0f, 100.0f)
      .soft_range(0.0f, 20.0f)
      .precision(0)
      .label("Shadow Jitter Overblur")
      .description(
          "Apply shadow tracing to each jittered sample to reduce under-sampling artifacts")
      .update("rna_Light_update");

  if (sun) {
    srna.add_float("shadow_cascade_max_distance", PROP_DISTANCE)
        .sdna("cascade_max_dist")
        .range(0.0f, FLT_MAX)
        .label("Cascade Max Distance")
        .description("End distance of the cascaded shadow map (only in perspective view)")
        .update("rna_Light_update");

    srna.add_int("shadow_cascade_count")
        .sdna("cascade_count")
        .range(1, 4)
        .label("Cascade Count")
        .description("Number of texture used by the cascaded shadow map")
        .update("rna_Light_update");

    srna.add_float("shadow_cascade_exponent", PROP_FACTOR)
        .sdna("cascade_exponent")
        .range(0.0f, 1.0f)
        .label("Exponential Distribution")
        .description("Higher value increase resolution towards the viewpoint")
        .update("rna_Light_update");

    srna.add_float("shadow_cascade_fade", PROP_FACTOR)
        .sdna("cascade_fade")
        .range(0.0f, 1.0f)
        .label("Cascade Fade")
        .description("How smooth is the transition between each cascade")
        .update("rna_Light_update");
  }
  else {
    srna.add_bool("use_absolute_resolution")
        .sdna("mode", LA_SHAD_RES_ABSOLUTE)
        .label("Absolute Resolution Limit")
        .description(
            "Limit the resolution at 1 unit from the light origin instead of "
            "relative to the shadowed pixel")
        .update("rna_Light_update");
  }

  RNA_define_lib_overridable(false);
}

static void rna_def_point_light(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "PointLight", "Light");
  srna.sdna("Light")
      .label("Point Light")
      .description("Omnidirectional point Light")
      .icon(ICON_LIGHT_POINT);

  srna.add_bool("use_soft_falloff")
      .sdna("mode", LA_USE_SOFT_FALLOFF)
      .label("Soft Falloff")
      .description(
          "Apply falloff to avoid sharp edges when the light geometry intersects with other "
          "objects")
      .overridable_library()
      .update("rna_Light_draw_update");

  rna_def_light_energy(srna, LA_LOCAL);
  rna_def_light_shadow(srna, false);
}

static void rna_def_area_light(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_areashape_items[] = {
      {LA_AREA_SQUARE, "SQUARE", 0, "Square", ""},
      {LA_AREA_RECT, "RECTANGLE", 0, "Rectangle", ""},
      {LA_AREA_DISK, "DISK", 0, "Disk", ""},
      {LA_AREA_ELLIPSE, "ELLIPSE", 0, "Ellipse", ""},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "AreaLight", "Light");
  srna.sdna("Light")
      .label("Area Light")
      .description("Directional area Light")
      .icon(ICON_LIGHT_AREA);

  rna_def_light_energy(srna, LA_AREA);
  rna_def_light_shadow(srna, false);

  RNA_define_lib_overridable(true);

  srna.add_enum("shape")
      .sdna("area_shape")
      .items(prop_areashape_items)
      .label("Shape")
      .description("Shape of the area Light")
      .update("rna_Light_draw_update");

  srna.add_float("size", PROP_DISTANCE)
      .sdna("area_size")
      .range(0.0f, FLT_MAX)
      .soft_range(0, 100)
      .step(0.1)
      .label("Size")
      .description("Size of the area of the area light, X direction size for rectangle shapes")
      .update("rna_Light_draw_update");

  srna.add_float("size_y", PROP_DISTANCE)
      .sdna("area_sizey")
      .range(0.0f, FLT_MAX)
      .soft_range(0, 100)
      .step(0.1)
      .label("Size Y")
      .description("Size of the area of the area light in the Y direction for rectangle shapes")
      .update("rna_Light_draw_update");

  srna.add_float("spread", PROP_ANGLE)
      .sdna("area_spread")
      .range(DEG2RADF(0.0f), DEG2RADF(180.0f))
      .label("Spread")
      .description("How widely the emitted light fans out, as in the case of a gridded softbox")
      .update("rna_Light_draw_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_spot_light(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SpotLight", "Light");
  srna.sdna("Light")
      .label("Spot Light")
      .description("Directional cone Light")
      .icon(ICON_LIGHT_SPOT);

  rna_def_light_energy(srna, LA_SPOT);
  rna_def_light_shadow(srna, false);

  RNA_define_lib_overridable(true);

  srna.add_bool("use_square")
      .sdna("mode", LA_SQUARE)
      .label("Square")
      .description("Cast a square spot light shape")
      .update("rna_Light_draw_update");

  srna.add_float("spot_blend")
      .sdna("spotblend")
      .range(0.0f, 1.0f)
      .label("Spot Blend")
      .description("The softness of the spotlight edge")
      .update("rna_Light_draw_update");

  srna.add_float("spot_size", PROP_ANGLE)
      .sdna("spotsize")
      .range(DEG2RADF(1.0f), DEG2RADF(180.0f))
      .label("Beam Angle")
      .description("Angular diameter of the spotlight beam")
      .update("rna_Light_draw_update");

  srna.add_bool("show_cone")
      .sdna("mode", LA_SHOW_CONE)
      .label("Show Cone")
      .description(
          "Display transparent cone in 3D view to visualize which objects are contained in it")
      .update("rna_Light_draw_update");

  srna.add_bool("use_soft_falloff")
      .sdna("mode", LA_USE_SOFT_FALLOFF)
      .label("Soft Falloff")
      .description(
          "Apply falloff to avoid sharp edges when the light geometry intersects with other "
          "objects")
      .update("rna_Light_draw_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_sun_light(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SunLight", "Light");
  srna.sdna("Light")
      .label("Sun Light")
      .description("Constant direction parallel ray Light")
      .icon(ICON_LIGHT_SUN);

  srna.add_float("angle", PROP_ANGLE)
      .sdna("sun_angle")
      .range(DEG2RADF(0.0f), DEG2RADF(180.0f))
      .label("Angle")
      .description("Angular diameter of the Sun as seen from the Earth")
      .overridable_library()
      .update("rna_Light_update");

  rna_def_light_energy(srna, LA_SUN);
  rna_def_light_shadow(srna, true);
}

void RNA_def_light(BlenderRNA *brna)
{
  rna_def_light(brna);
  rna_def_point_light(brna);
  rna_def_area_light(brna);
  rna_def_spot_light(brna);
  rna_def_sun_light(brna);
}

}  // namespace blender

#endif
