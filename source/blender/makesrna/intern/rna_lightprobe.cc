/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "DNA_lightprobe_types.h"

#include "WM_types.hh"

#ifdef RNA_RUNTIME

#  include "MEM_guardedalloc.h"

#  include "BKE_main.hh"
#  include "DEG_depsgraph.hh"

#  include "DNA_collection_types.h"
#  include "DNA_object_types.h"

#  include "WM_api.hh"

namespace blender {

static StructRNA *rna_LightProbe_refine(PointerRNA *ptr)
{
  LightProbe *probe = static_cast<LightProbe *>(ptr->data);
  switch (probe->type) {
    case LIGHTPROBE_TYPE_PLANE:
      return RNA_LightProbePlane;
    case LIGHTPROBE_TYPE_SPHERE:
      return RNA_LightProbeSphere;
    case LIGHTPROBE_TYPE_VOLUME:
      return RNA_LightProbeVolume;
    default:
      return RNA_LightProbe;
  }
}

static void rna_LightProbe_recalc(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
}

}  // namespace blender

#else

namespace blender {

static EnumPropertyItem parallax_type_items[] = {
    {LIGHTPROBE_SHAPE_ELLIPSOID, "ELIPSOID", ICON_NONE, "Sphere", ""},
    {LIGHTPROBE_SHAPE_BOX, "BOX", ICON_NONE, "Box", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static EnumPropertyItem lightprobe_type_items[] = {
    {LIGHTPROBE_TYPE_SPHERE,
     "SPHERE",
     ICON_LIGHTPROBE_SPHERE,
     "Sphere",
     "Light probe that captures precise lighting from all directions at a single point in space"},
    {LIGHTPROBE_TYPE_PLANE,
     "PLANE",
     ICON_LIGHTPROBE_PLANE,
     "Plane",
     "Light probe that captures incoming light from a single direction on a plane"},
    {LIGHTPROBE_TYPE_VOLUME,
     "VOLUME",
     ICON_LIGHTPROBE_VOLUME,
     "Volume",
     "Light probe that captures low frequency lighting inside a volume"},
    {0, nullptr, 0, nullptr, nullptr},
};

static void rna_def_lightprobe(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "LightProbe", "ID");
  srna.refine_func("rna_LightProbe_refine")
      .label("LightProbe")
      .description("Light Probe data-block for lighting capture objects")
      .icon(ICON_OUTLINER_DATA_LIGHTPROBE);

  srna.add_enum("type")
      .items(lightprobe_type_items)
      .label("Type")
      .description("Type of light probe")
      .editable(false);

  srna.add_float("clip_start", PROP_DISTANCE)
      .sdna("clipsta")
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .label("Clip Start")
      .description("Probe clip start, below which objects will not appear in reflections")
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_bool("show_clip")
      .sdna("flag", LIGHTPROBE_FLAG_SHOW_CLIP_DIST)
      .label("Clipping")
      .description("Show the clipping distances in the 3D view")
      .update(NC_MATERIAL | ND_SHADING);

  srna.add_bool("show_influence")
      .sdna("flag", LIGHTPROBE_FLAG_SHOW_INFLUENCE)
      .label("Influence")
      .description("Show the influence volume in the 3D view")
      .update(NC_MATERIAL | ND_SHADING);

  srna.add_float("influence_distance", PROP_DISTANCE)
      .sdna("distinf")
      .range(0.0f, FLT_MAX)
      .label("Influence Distance")
      .description("Influence distance of the probe")
      .update(NC_MATERIAL | ND_SHADING);

#  if 1 /* Deprecated: Remove in Blender 4.5 */
  srna.add_float("visibility_buffer_bias")
      .sdna("vis_bias")
      .range(0.001f, 9999.0f)
      .soft_range(0.001f, 5.0f)
      .step(1.0)
      .label("Visibility Bias")
      .description("Bias for reducing self shadowing (Deprecated)")
      .update(NC_MATERIAL | ND_SHADING);

  srna.add_float("visibility_bleed_bias", PROP_FACTOR)
      .sdna("vis_bleedbias")
      .range(0.0f, 1.0f)
      .label("Visibility Bleed Bias")
      .description("Bias for reducing light-bleed on variance shadow maps (Deprecated)")
      .update(NC_MATERIAL | ND_SHADING);

  srna.add_float("visibility_blur", PROP_FACTOR)
      .sdna("vis_blur")
      .range(0.0f, 1.0f)
      .label("Visibility Blur")
      .description("Filter size of the visibility blur (Deprecated)")
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_pointer("visibility_collection")
      .struct_type("Collection")
      .sdna("visibility_grp")
      .editable()
      .overridable_library()
      .label("Visibility Collection")
      .description("Restrict objects visible for this probe (Deprecated)")
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_bool("invert_visibility_collection")
      .sdna("flag", LIGHTPROBE_FLAG_INVERT_GROUP)
      .editable()
      .label("Invert Collection")
      .description("Invert visibility collection (Deprecated)")
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");
#  endif

  /* Data preview */
  srna.add_bool("show_data")
      .sdna("flag", LIGHTPROBE_FLAG_SHOW_DATA)
      .icon(ICON_HIDE_ON, 1)
      .label("Display Data (Deprecated)")
      .description("Deprecated, use use_data_display instead")
      .overridable_library()
      .update(NC_MATERIAL | ND_SHADING);

  srna.add_bool("use_data_display")
      .sdna("flag", LIGHTPROBE_FLAG_SHOW_DATA)
      .label("Display Data")
      .description("Display sampled data in the viewport to debug captured light")
      .overridable_library()
      .update(NC_MATERIAL | ND_SHADING);

  srna.add_float("data_display_size", PROP_FACTOR)
      .sdna("data_display_size")
      .range(0.0f, FLT_MAX)
      .soft_range(0.01f, 1.0f)
      .step(1)
      .label("Display Data Size")
      .description("Viewport display size of the sampled data")
      .update(NC_MATERIAL | ND_SHADING);

  /* common */
  rna_def_animdata_common(srna);
}

static void rna_def_lightprobe_plane(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "LightProbePlane", "LightProbe");
  srna.sdna("LightProbe")
      .label("Planar Probe")
      .description("Light probe that captures incoming light from a single direction on a plane")
      .icon(ICON_LIGHTPROBE_PLANE);

  srna.add_float("parallax_distance", PROP_DISTANCE)
      .sdna("distpar")
      .range(0.0f, FLT_MAX)
      .label("Parallax Radius")
      .description(
          "Amount of parallax to use for reflections on Blended materials or "
          "Shader To RGB evaluation")
      .update(NC_MATERIAL | ND_SHADING);
}

static void rna_def_lightprobe_sphere(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "LightProbeSphere", "LightProbe");
  srna.sdna("LightProbe")
      .label("Spherical Probe")
      .description(
          "Light probe that captures precise lighting from all directions at a single point in "
          "space")
      .icon(ICON_LIGHTPROBE_SPHERE);

  srna.add_enum("influence_type")
      .sdna("attenuation_type")
      .items(parallax_type_items)
      .label("Type")
      .description("Type of influence volume")
      .update(NC_MATERIAL | ND_SHADING);

  srna.add_float("falloff", PROP_FACTOR)
      .range(0.0f, 1.0f)
      .label("Falloff")
      .description("Control how fast the probe influence decreases")
      .update(NC_MATERIAL | ND_SHADING);

  srna.add_float("clip_end", PROP_DISTANCE)
      .sdna("clipend")
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .label("Clip End")
      .description("Probe clip end, beyond which objects will not appear in reflections")
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  /* Custom parallax */
  srna.add_bool("use_custom_parallax")
      .sdna("flag", LIGHTPROBE_FLAG_CUSTOM_PARALLAX)
      .label("Use Custom Parallax")
      .description("Enable custom settings for the parallax correction volume")
      .update(NC_MATERIAL | ND_SHADING);

  srna.add_bool("show_parallax")
      .sdna("flag", LIGHTPROBE_FLAG_SHOW_PARALLAX)
      .label("Parallax")
      .description("Show the parallax correction volume in the 3D view")
      .update(NC_MATERIAL | ND_SHADING);

  srna.add_enum("parallax_type")
      .items(parallax_type_items)
      .label("Type")
      .description("Type of parallax volume")
      .update(NC_MATERIAL | ND_SHADING);

  srna.add_float("parallax_distance", PROP_DISTANCE)
      .sdna("distpar")
      .range(0.0f, FLT_MAX)
      .label("Parallax Radius")
      .description("Lowest corner of the parallax bounding box")
      .update(NC_MATERIAL | ND_SHADING);
}

static void rna_def_lightprobe_volume(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "LightProbeVolume", "LightProbe");
  srna.sdna("LightProbe")
      .label("Volume Probe")
      .description("Light probe that captures low frequency lighting inside a volume")
      .icon(ICON_LIGHTPROBE_VOLUME);

  srna.add_float("intensity")
      .sdna("intensity")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 3.0f)
      .step(1.0)
      .label("Intensity")
      .description("Modify the intensity of the lighting captured by this probe")
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  /* Irradiance grid */
  srna.add_int("resolution_x")
      .sdna("grid_resolution_x")
      .range(1, 256)
      .label("Resolution X")
      .description("Number of samples along the x axis of the volume")
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_int("resolution_y")
      .sdna("grid_resolution_y")
      .range(1, 256)
      .label("Resolution Y")
      .description("Number of samples along the y axis of the volume")
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_int("resolution_z")
      .sdna("grid_resolution_z")
      .range(1, 256)
      .label("Resolution Z")
      .description("Number of samples along the z axis of the volume")
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  /* NOTE: We reuse the same DNA for this property for historical reason, but we want a different
   * name and tooltip for it. */
  srna.add_float("capture_distance", PROP_DISTANCE)
      .sdna("clipend")
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .precision(1)
      .label("Capture Distance")
      .description(
          "Distance around the probe volume that will be considered "
          "during the bake")
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_float("normal_bias", PROP_FACTOR)
      .sdna("grid_normal_bias")
      .label("Normal Bias")
      .description(
          "Offset sampling of the irradiance grid in "
          "the surface normal direction to reduce light bleeding")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(1)
      .precision(2)
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_float("view_bias", PROP_FACTOR)
      .sdna("grid_view_bias")
      .label("View Bias")
      .description(
          "Offset sampling of the irradiance grid in "
          "the viewing direction to reduce light bleeding")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(1)
      .precision(2)
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_float("facing_bias", PROP_FACTOR)
      .sdna("grid_facing_bias")
      .label("Facing Bias")
      .description("Smoother irradiance interpolation but introduce light bleeding")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(1)
      .precision(2)
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_int("bake_samples")
      .sdna("grid_bake_samples")
      .label("Bake Samples")
      .description("Number of ray directions to evaluate when baking")
      .range(1, INT_MAX)
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_float("surface_bias", PROP_FACTOR)
      .sdna("grid_surface_bias")
      .label("Surface Offset")
      .description("Moves capture points away from surfaces to prevent artifacts")
      .range(0.0f, 1.0f)
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_float("escape_bias", PROP_FACTOR)
      .sdna("grid_escape_bias")
      .label("Search Distance")
      .description(
          "Distance to search for valid capture positions to prevent "
          "lighting artifacts")
      .range(0.0f, 1.0f)
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_int("surfel_density")
      .sdna("grid_surfel_density")
      .range(1, INT_MAX)
      .label("Surfel Resolution")
      .description(
          "Number of surfels to spawn in one local unit distance (higher values improve quality)")
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_float("validity_threshold", PROP_FACTOR)
      .sdna("grid_validity_threshold")
      .label("Validity Threshold")
      .description(
          "Ratio of front-facing surface hits under which a grid sample will "
          "not be considered for lighting")
      .range(0.0f, 1.0f)
      .step(1)
      .precision(2)
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_float("dilation_threshold", PROP_FACTOR)
      .sdna("grid_dilation_threshold")
      .label("Dilation Threshold")
      .description(
          "Ratio of front-facing surface hits under which a grid sample will "
          "reuse neighbors grid sample lighting")
      .range(0.0f, 1.0f)
      .step(1)
      .precision(2)
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_float("dilation_radius", PROP_FACTOR)
      .sdna("grid_dilation_radius")
      .label("Dilation Radius")
      .description(
          "Radius in grid sample to search valid grid samples to copy into invalid grid samples")
      .range(1.0f, 5.0f)
      .step(1)
      .precision(2)
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_bool("capture_world")
      .sdna("grid_flag", LIGHTPROBE_GRID_CAPTURE_WORLD)
      .label("Capture World")
      .description(
          "Bake incoming light from the world instead of just the visibility "
          "for more accurate lighting, but lose correct blending to surrounding irradiance "
          "volumes")
      .update(NC_MATERIAL | ND_SHADING);

  srna.add_bool("capture_indirect")
      .sdna("grid_flag", LIGHTPROBE_GRID_CAPTURE_INDIRECT)
      .label("Capture Indirect")
      .description("Bake light bounces from light sources for more accurate lighting")
      .update(NC_MATERIAL | ND_SHADING);

  srna.add_bool("capture_emission")
      .sdna("grid_flag", LIGHTPROBE_GRID_CAPTURE_EMISSION)
      .label("Capture Emission")
      .description("Bake emissive surfaces for more accurate lighting")
      .update(NC_MATERIAL | ND_SHADING);

  srna.add_float("clamp_direct")
      .sdna("grid_clamp_direct")
      .range(0.0f, FLT_MAX)
      .step(1)
      .precision(2)
      .label("Clamp Direct")
      .description("Clamp the direct lighting intensity to reduce noise (0 to disable)")
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");

  srna.add_float("clamp_indirect")
      .sdna("grid_clamp_indirect")
      .range(0.0f, FLT_MAX)
      .step(1)
      .precision(2)
      .label("Clamp Indirect")
      .description("Clamp the indirect lighting intensity to reduce noise (0 to disable)")
      .update(NC_MATERIAL | ND_SHADING, "rna_LightProbe_recalc");
}

void RNA_def_lightprobe(BlenderRNA *brna)
{
  rna_def_lightprobe(brna);
  rna_def_lightprobe_plane(brna);
  rna_def_lightprobe_sphere(brna);
  rna_def_lightprobe_volume(brna);
}

}  // namespace blender

#endif
