/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cfloat>
#include <cstdlib>

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "BLI_math_rotation_c.hh"

#include "rna_internal.hh"

#include "DNA_world_types.h"

#include "WM_types.hh"

#ifdef RNA_RUNTIME

#  include "BKE_context.hh"
#  include "BKE_layer.hh"
#  include "BKE_main.hh"
#  include "BKE_texture.h"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "ED_node.hh"

#  include "WM_api.hh"

namespace blender {

static PointerRNA rna_World_lighting_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_WorldLighting, ptr->owner_id);
}

static PointerRNA rna_World_mist_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_WorldMistSettings, ptr->owner_id);
}

static void rna_World_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  World *wo = id_cast<World *>(ptr->owner_id);

  DEG_id_tag_update(&wo->id, 0);
  WM_main_add_notifier(NC_WORLD | ND_WORLD, wo);
}

#  if 0
static void rna_World_draw_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  World *wo = (World *)ptr->owner_id;

  DEG_id_tag_update(&wo->id, 0);
  WM_main_add_notifier(NC_WORLD | ND_WORLD_DRAW, wo);
}
#  endif

static void rna_World_draw_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  World *wo = id_cast<World *>(ptr->owner_id);

  DEG_id_tag_update(&wo->id, 0);
  WM_main_add_notifier(NC_WORLD | ND_WORLD_DRAW, wo);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, nullptr);
}

void rna_World_lightgroup_get(PointerRNA *ptr, char *value)
{
  LightgroupMembership *lgm = (id_cast<World *>(ptr->owner_id))->lightgroup;
  char value_buf[sizeof(lgm->name)];
  int len = BKE_lightgroup_membership_get(lgm, value_buf);
  memcpy(value, value_buf, len + 1);
}

int rna_World_lightgroup_length(PointerRNA *ptr)
{
  LightgroupMembership *lgm = (id_cast<World *>(ptr->owner_id))->lightgroup;
  return BKE_lightgroup_membership_length(lgm);
}

void rna_World_lightgroup_set(PointerRNA *ptr, const char *value)
{
  BKE_lightgroup_membership_set(&(id_cast<World *>(ptr->owner_id))->lightgroup, value);
}

bool rna_World_use_nodes_get(PointerRNA * /*ptr*/)
{
  /* #use_nodes is deprecated. Worlds always use nodes. */
  return true;
}

void rna_World_use_nodes_set(PointerRNA * /*ptr*/, bool /*new_value*/)
{
  /* #use_nodes is deprecated. Setting the property has no effect.
   * Note: Users will get a warning through the RNA deprecation warning, so no need to log a
   * warning here. */
}

}  // namespace blender

#else

namespace blender {

static const EnumPropertyItem world_probe_resolution_items[] = {
    {LIGHT_PROBE_RESOLUTION_128, "128", 0, "128", ""},
    {LIGHT_PROBE_RESOLUTION_256, "256", 0, "256", ""},
    {LIGHT_PROBE_RESOLUTION_512, "512", 0, "512", ""},
    {LIGHT_PROBE_RESOLUTION_1024, "1024", 0, "1024", ""},
    {LIGHT_PROBE_RESOLUTION_2048, "2048", 0, "2048", ""},
    {LIGHT_PROBE_RESOLUTION_4096, "4096", 0, "4096", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static void rna_def_lighting(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "WorldLighting");
  srna.sdna("World")
      .nested(brna, "World")
      .label("Lighting")
      .description("Lighting for a World data-block");

  /* ambient occlusion */
  srna.add_float("ao_factor", PROP_FACTOR)
      .sdna("aoenergy")
      .range(0, float(INT_MAX))
      .soft_range(0, 1)
      .step(0.1)
      .precision(2)
      .label("Factor")
      .description("Factor for ambient occlusion blending")
      .update("rna_World_update");

  srna.add_float("distance", PROP_DISTANCE)
      .sdna("aodist")
      .range(0, FLT_MAX)
      .label("Distance")
      .description("Length of rays, defines how far away other faces give occlusion effect")
      .update("rna_World_update");
}

static void rna_def_world_mist(BlenderRNA *brna)
{
  static const EnumPropertyItem falloff_items[] = {
      {WO_MIST_QUADRATIC, "QUADRATIC", 0, "Quadratic", "Use quadratic progression"},
      {WO_MIST_LINEAR, "LINEAR", 0, "Linear", "Use linear progression"},
      {WO_MIST_INVERSE_QUADRATIC,
       "INVERSE_QUADRATIC",
       0,
       "Inverse Quadratic",
       "Use inverse quadratic progression"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "WorldMistSettings");
  srna.sdna("World")
      .nested(brna, "World")
      .label("World Mist")
      .description("Mist settings for a World data-block");

  srna.add_bool("use_mist")
      .sdna("mode", WO_MIST)
      .label("Use Mist")
      .description("Occlude objects with the environment color as they are further away")
      .update("rna_World_draw_update");

  srna.add_float("intensity")
      .sdna("misi")
      .range(0, 1)
      .label("Minimum")
      .description("Overall minimum intensity of the mist effect")
      .update("rna_World_draw_update");

  srna.add_float("start", PROP_DISTANCE)
      .sdna("miststa")
      .range(0, FLT_MAX)
      .soft_range(0, 10000)
      .precision(2)
      .label("Start")
      .description("Starting distance of the mist, measured from the camera")
      .update("rna_World_draw_update");

  srna.add_float("depth", PROP_DISTANCE)
      .sdna("mistdist")
      .range(0, FLT_MAX)
      .soft_range(0, 10000)
      .precision(2)
      .label("Depth")
      .description("Distance over which the mist effect fades in")
      .update("rna_World_draw_update");

  srna.add_float("height", PROP_DISTANCE)
      .sdna("misthi")
      .range(0, 100)
      .label("Height")
      .description("Control how much mist density decreases with height")
      .update("rna_World_update");

  srna.add_enum("falloff")
      .sdna("mistype")
      .items(falloff_items)
      .label("Falloff")
      .description("Type of transition used to fade mist")
      .update("rna_World_draw_update");
}

void RNA_def_world(BlenderRNA *brna)
{
  static const float default_world_color[] = {0.05f, 0.05f, 0.05f};

  rna::StructBuilder srna = rna::add_struct(brna, "World", "ID");
  srna.label("World")
      .description("World data-block describing the environment and ambient lighting of a scene")
      .icon(ICON_WORLD_DATA);

  rna_def_animdata_common(srna);

  /* Flags */
  srna.add_bool("use_eevee_finite_volume")
      .sdna("flag", WO_USE_EEVEE_FINITE_VOLUME)
      .label("Finite Volume")
      .description(
          "The world's volume used to be rendered by EEVEE Legacy. Conversion is "
          "needed for it to render properly.")
      .animatable(false);

  /* colors */
  srna.add_float_array("color", 3, PROP_COLOR)
      .sdna("horr")
      .default_value(default_world_color)
      .label("Color")
      .description("Color of the background")
      // .update("rna_World_update")
      /* render-only uses this */
      .update("rna_World_draw_update");

  /* nested structs */
  srna.add_pointer("light_settings")
      .never_null()
      .struct_type("WorldLighting")
      .funcs("rna_World_lighting_get")
      .label("Lighting")
      .description("World lighting settings");

  srna.add_pointer("mist_settings")
      .never_null()
      .struct_type("WorldMistSettings")
      .funcs("rna_World_mist_get")
      .label("Mist")
      .description("World mist settings");

  /* nodes */
  srna.add_pointer("node_tree")
      .sdna("nodetree")
      .no_ownership(false)
      .overridable_library()
      .label("Node Tree")
      .description("Node tree for node based worlds");

  srna.add_bool("use_nodes")
      .sdna("use_nodes", 1)
      .animatable(false)
      .context_update()
      .label("Use Nodes")
      .description("Use shader nodes to render the world")
      .funcs("rna_World_use_nodes_get", "rna_World_use_nodes_set")
      .deprecated(
          "Unused but kept for compatibility reasons. Setting the property "
          "has no effect, and getting it always returns True.",
          500,
          600);

  /* Lightgroup Membership */
  srna.add_string("lightgroup")
      .funcs("rna_World_lightgroup_get", "rna_World_lightgroup_length", "rna_World_lightgroup_set")
      .editable()
      .label("Lightgroup")
      .description("Lightgroup that the world belongs to")
      .update("rna_World_draw_update");

  /* Reflection Probe Baking. */
  srna.add_enum("probe_resolution")
      .sdna("probe_resolution")
      .items(world_probe_resolution_items)
      .label("Resolution")
      .description("Resolution when baked to a texture")
      .update("rna_World_draw_update");

  srna.add_float("sun_threshold")
      .label("Sun Threshold")
      .description(
          "If non-zero, the maximum value for world contribution that will be "
          "recorded inside the world light probe. The excess contribution is "
          "converted to a sun light. This reduces the light bleeding caused by "
          "very bright light sources.")
      .range(0.0f, FLT_MAX)
      .update("rna_World_draw_update");

  srna.add_float("sun_angle", PROP_ANGLE)
      .range(DEG2RADF(0.0f), DEG2RADF(180.0f))
      .label("Sun Angle")
      .description("Angular diameter of the Sun as seen from the Earth")
      .update("rna_World_draw_update");

  srna.add_bool("use_sun_shadow")
      .sdna("flag", WO_USE_SUN_SHADOW)
      .label("Use Shadow")
      .description("Enable sun shadow casting")
      .update("rna_World_draw_update");

  srna.add_float("sun_shadow_maximum_resolution", PROP_DISTANCE)
      .range(0.0f, FLT_MAX)
      .soft_range(0.0001f, 0.020f)
      .step(0.05f)
      .precision(4)
      .label("Shadows Resolution Limit")
      .description(
          "Maximum size of a shadow map pixel. Higher values use less memory at "
          "the cost of shadow quality.")
      .overridable_library()
      .update("rna_World_draw_update");

  srna.add_float("sun_shadow_filter_radius")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 5.0f)
      .step(1.0f)
      .precision(2)
      .label("Shadow Filter Radius")
      .description("Blur shadow aliasing using Percentage Closer Filtering")
      .overridable_library()
      .update("rna_World_draw_update");

  srna.add_bool("use_sun_shadow_jitter")
      .sdna("flag", WO_USE_SUN_SHADOW_JITTER)
      .label("Shadow Jitter")
      .description(
          "Enable jittered soft shadows to increase shadow precision (disabled in viewport unless "
          "enabled in the render settings). Has a high performance impact.")
      .overridable_library()
      .update("rna_World_draw_update");

  srna.add_float("sun_shadow_jitter_overblur", PROP_PERCENTAGE)
      .range(0.0f, 100.0f)
      .soft_range(0.0f, 20.0f)
      .precision(0)
      .label("Shadow Jitter Overblur")
      .description(
          "Apply shadow tracing to each jittered sample to reduce under-sampling artifacts")
      .overridable_library()
      .update("rna_World_draw_update");

  rna_def_lighting(brna);
  rna_def_world_mist(brna);
}

}  // namespace blender

#endif
