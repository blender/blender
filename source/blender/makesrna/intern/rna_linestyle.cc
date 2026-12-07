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

#include "rna_internal.hh"

#include "DNA_linestyle_types.h"
#include "DNA_material_types.h"
#include "DNA_texture_types.h"

#include "WM_api.hh"
#include "WM_types.hh"

namespace blender {

const EnumPropertyItem rna_enum_linestyle_color_modifier_type_items[] = {
    {LS_MODIFIER_ALONG_STROKE, "ALONG_STROKE", ICON_MODIFIER, "Along Stroke", ""},
    {LS_MODIFIER_CREASE_ANGLE, "CREASE_ANGLE", ICON_MODIFIER, "Crease Angle", ""},
    {LS_MODIFIER_CURVATURE_3D, "CURVATURE_3D", ICON_MODIFIER, "Curvature 3D", ""},
    {LS_MODIFIER_DISTANCE_FROM_CAMERA,
     "DISTANCE_FROM_CAMERA",
     ICON_MODIFIER,
     "Distance from Camera",
     ""},
    {LS_MODIFIER_DISTANCE_FROM_OBJECT,
     "DISTANCE_FROM_OBJECT",
     ICON_MODIFIER,
     "Distance from Object",
     ""},
    {LS_MODIFIER_MATERIAL, "MATERIAL", ICON_MODIFIER, "Material", ""},
    {LS_MODIFIER_NOISE, "NOISE", ICON_MODIFIER, "Noise", ""},
    {LS_MODIFIER_TANGENT, "TANGENT", ICON_MODIFIER, "Tangent", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_linestyle_alpha_modifier_type_items[] = {
    {LS_MODIFIER_ALONG_STROKE, "ALONG_STROKE", ICON_MODIFIER, "Along Stroke", ""},
    {LS_MODIFIER_CREASE_ANGLE, "CREASE_ANGLE", ICON_MODIFIER, "Crease Angle", ""},
    {LS_MODIFIER_CURVATURE_3D, "CURVATURE_3D", ICON_MODIFIER, "Curvature 3D", ""},
    {LS_MODIFIER_DISTANCE_FROM_CAMERA,
     "DISTANCE_FROM_CAMERA",
     ICON_MODIFIER,
     "Distance from Camera",
     ""},
    {LS_MODIFIER_DISTANCE_FROM_OBJECT,
     "DISTANCE_FROM_OBJECT",
     ICON_MODIFIER,
     "Distance from Object",
     ""},
    {LS_MODIFIER_MATERIAL, "MATERIAL", ICON_MODIFIER, "Material", ""},
    {LS_MODIFIER_NOISE, "NOISE", ICON_MODIFIER, "Noise", ""},
    {LS_MODIFIER_TANGENT, "TANGENT", ICON_MODIFIER, "Tangent", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_linestyle_thickness_modifier_type_items[] = {
    {LS_MODIFIER_ALONG_STROKE, "ALONG_STROKE", ICON_MODIFIER, "Along Stroke", ""},
    {LS_MODIFIER_CALLIGRAPHY, "CALLIGRAPHY", ICON_MODIFIER, "Calligraphy", ""},
    {LS_MODIFIER_CREASE_ANGLE, "CREASE_ANGLE", ICON_MODIFIER, "Crease Angle", ""},
    {LS_MODIFIER_CURVATURE_3D, "CURVATURE_3D", ICON_MODIFIER, "Curvature 3D", ""},
    {LS_MODIFIER_DISTANCE_FROM_CAMERA,
     "DISTANCE_FROM_CAMERA",
     ICON_MODIFIER,
     "Distance from Camera",
     ""},
    {LS_MODIFIER_DISTANCE_FROM_OBJECT,
     "DISTANCE_FROM_OBJECT",
     ICON_MODIFIER,
     "Distance from Object",
     ""},
    {LS_MODIFIER_MATERIAL, "MATERIAL", ICON_MODIFIER, "Material", ""},
    {LS_MODIFIER_NOISE, "NOISE", ICON_MODIFIER, "Noise", ""},
    {LS_MODIFIER_TANGENT, "TANGENT", ICON_MODIFIER, "Tangent", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_linestyle_geometry_modifier_type_items[] = {
    {LS_MODIFIER_2D_OFFSET, "2D_OFFSET", ICON_MODIFIER, "2D Offset", ""},
    {LS_MODIFIER_2D_TRANSFORM, "2D_TRANSFORM", ICON_MODIFIER, "2D Transform", ""},
    {LS_MODIFIER_BACKBONE_STRETCHER,
     "BACKBONE_STRETCHER",
     ICON_MODIFIER,
     "Backbone Stretcher",
     ""},
    {LS_MODIFIER_BEZIER_CURVE, "BEZIER_CURVE", ICON_MODIFIER, "Bézier Curve", ""},
    {LS_MODIFIER_BLUEPRINT, "BLUEPRINT", ICON_MODIFIER, "Blueprint", ""},
    {LS_MODIFIER_GUIDING_LINES, "GUIDING_LINES", ICON_MODIFIER, "Guiding Lines", ""},
    {LS_MODIFIER_PERLIN_NOISE_1D, "PERLIN_NOISE_1D", ICON_MODIFIER, "Perlin Noise 1D", ""},
    {LS_MODIFIER_PERLIN_NOISE_2D, "PERLIN_NOISE_2D", ICON_MODIFIER, "Perlin Noise 2D", ""},
    {LS_MODIFIER_POLYGONIZATION, "POLYGONIZATION", ICON_MODIFIER, "Polygonization", ""},
    {LS_MODIFIER_SAMPLING, "SAMPLING", ICON_MODIFIER, "Sampling", ""},
    {LS_MODIFIER_SIMPLIFICATION, "SIMPLIFICATION", ICON_MODIFIER, "Simplification", ""},
    {LS_MODIFIER_SINUS_DISPLACEMENT,
     "SINUS_DISPLACEMENT",
     ICON_MODIFIER,
     "Sinus Displacement",
     ""},
    {LS_MODIFIER_SPATIAL_NOISE, "SPATIAL_NOISE", ICON_MODIFIER, "Spatial Noise", ""},
    {LS_MODIFIER_TIP_REMOVER, "TIP_REMOVER", ICON_MODIFIER, "Tip Remover", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"
#  include "BLI_string_utils.hh"

#  include "BKE_context.hh"
#  include "BKE_linestyle.h"
#  include "BKE_texture.h"

#  include "DEG_depsgraph.hh"

#  include "ED_node.hh"

#  include "RNA_access.hh"

namespace blender {

static StructRNA *rna_LineStyle_color_modifier_refine(PointerRNA *ptr)
{
  LineStyleModifier *m = static_cast<LineStyleModifier *>(ptr->data);

  switch (m->type) {
    case LS_MODIFIER_ALONG_STROKE:
      return RNA_LineStyleColorModifier_AlongStroke;
    case LS_MODIFIER_DISTANCE_FROM_CAMERA:
      return RNA_LineStyleColorModifier_DistanceFromCamera;
    case LS_MODIFIER_DISTANCE_FROM_OBJECT:
      return RNA_LineStyleColorModifier_DistanceFromObject;
    case LS_MODIFIER_MATERIAL:
      return RNA_LineStyleColorModifier_Material;
    case LS_MODIFIER_TANGENT:
      return RNA_LineStyleColorModifier_Tangent;
    case LS_MODIFIER_NOISE:
      return RNA_LineStyleColorModifier_Noise;
    case LS_MODIFIER_CREASE_ANGLE:
      return RNA_LineStyleColorModifier_CreaseAngle;
    case LS_MODIFIER_CURVATURE_3D:
      return RNA_LineStyleColorModifier_Curvature_3D;
    default:
      return RNA_LineStyleColorModifier;
  }
}

static StructRNA *rna_LineStyle_alpha_modifier_refine(PointerRNA *ptr)
{
  LineStyleModifier *m = static_cast<LineStyleModifier *>(ptr->data);

  switch (m->type) {
    case LS_MODIFIER_ALONG_STROKE:
      return RNA_LineStyleAlphaModifier_AlongStroke;
    case LS_MODIFIER_DISTANCE_FROM_CAMERA:
      return RNA_LineStyleAlphaModifier_DistanceFromCamera;
    case LS_MODIFIER_DISTANCE_FROM_OBJECT:
      return RNA_LineStyleAlphaModifier_DistanceFromObject;
    case LS_MODIFIER_MATERIAL:
      return RNA_LineStyleAlphaModifier_Material;
    case LS_MODIFIER_TANGENT:
      return RNA_LineStyleAlphaModifier_Tangent;
    case LS_MODIFIER_NOISE:
      return RNA_LineStyleAlphaModifier_Noise;
    case LS_MODIFIER_CREASE_ANGLE:
      return RNA_LineStyleAlphaModifier_CreaseAngle;
    case LS_MODIFIER_CURVATURE_3D:
      return RNA_LineStyleAlphaModifier_Curvature_3D;
    default:
      return RNA_LineStyleAlphaModifier;
  }
}

static StructRNA *rna_LineStyle_thickness_modifier_refine(PointerRNA *ptr)
{
  LineStyleModifier *m = static_cast<LineStyleModifier *>(ptr->data);

  switch (m->type) {
    case LS_MODIFIER_ALONG_STROKE:
      return RNA_LineStyleThicknessModifier_AlongStroke;
    case LS_MODIFIER_DISTANCE_FROM_CAMERA:
      return RNA_LineStyleThicknessModifier_DistanceFromCamera;
    case LS_MODIFIER_DISTANCE_FROM_OBJECT:
      return RNA_LineStyleThicknessModifier_DistanceFromObject;
    case LS_MODIFIER_MATERIAL:
      return RNA_LineStyleThicknessModifier_Material;
    case LS_MODIFIER_CALLIGRAPHY:
      return RNA_LineStyleThicknessModifier_Calligraphy;
    case LS_MODIFIER_TANGENT:
      return RNA_LineStyleThicknessModifier_Tangent;
    case LS_MODIFIER_NOISE:
      return RNA_LineStyleThicknessModifier_Noise;
    case LS_MODIFIER_CREASE_ANGLE:
      return RNA_LineStyleThicknessModifier_CreaseAngle;
    case LS_MODIFIER_CURVATURE_3D:
      return RNA_LineStyleThicknessModifier_Curvature_3D;
    default:
      return RNA_LineStyleThicknessModifier;
  }
}

static StructRNA *rna_LineStyle_geometry_modifier_refine(PointerRNA *ptr)
{
  LineStyleModifier *m = static_cast<LineStyleModifier *>(ptr->data);

  switch (m->type) {
    case LS_MODIFIER_SAMPLING:
      return RNA_LineStyleGeometryModifier_Sampling;
    case LS_MODIFIER_BEZIER_CURVE:
      return RNA_LineStyleGeometryModifier_BezierCurve;
    case LS_MODIFIER_SINUS_DISPLACEMENT:
      return RNA_LineStyleGeometryModifier_SinusDisplacement;
    case LS_MODIFIER_SPATIAL_NOISE:
      return RNA_LineStyleGeometryModifier_SpatialNoise;
    case LS_MODIFIER_PERLIN_NOISE_1D:
      return RNA_LineStyleGeometryModifier_PerlinNoise1D;
    case LS_MODIFIER_PERLIN_NOISE_2D:
      return RNA_LineStyleGeometryModifier_PerlinNoise2D;
    case LS_MODIFIER_BACKBONE_STRETCHER:
      return RNA_LineStyleGeometryModifier_BackboneStretcher;
    case LS_MODIFIER_TIP_REMOVER:
      return RNA_LineStyleGeometryModifier_TipRemover;
    case LS_MODIFIER_POLYGONIZATION:
      return RNA_LineStyleGeometryModifier_Polygonalization;
    case LS_MODIFIER_GUIDING_LINES:
      return RNA_LineStyleGeometryModifier_GuidingLines;
    case LS_MODIFIER_BLUEPRINT:
      return RNA_LineStyleGeometryModifier_Blueprint;
    case LS_MODIFIER_2D_OFFSET:
      return RNA_LineStyleGeometryModifier_2DOffset;
    case LS_MODIFIER_2D_TRANSFORM:
      return RNA_LineStyleGeometryModifier_2DTransform;
    case LS_MODIFIER_SIMPLIFICATION:
      return RNA_LineStyleGeometryModifier_Simplification;
    default:
      return RNA_LineStyleGeometryModifier;
  }
}

static std::optional<std::string> rna_LineStyle_color_modifier_path(const PointerRNA *ptr)
{
  const LineStyleModifier *m = static_cast<LineStyleModifier *>(ptr->data);
  char name_esc[sizeof(m->name) * 2];
  BLI_str_escape(name_esc, m->name);
  return fmt::format("color_modifiers[\"{}\"]", name_esc);
}

static std::optional<std::string> rna_LineStyle_alpha_modifier_path(const PointerRNA *ptr)
{
  const LineStyleModifier *m = static_cast<LineStyleModifier *>(ptr->data);
  char name_esc[sizeof(m->name) * 2];
  BLI_str_escape(name_esc, m->name);
  return fmt::format("alpha_modifiers[\"{}\"]", name_esc);
}

static std::optional<std::string> rna_LineStyle_thickness_modifier_path(const PointerRNA *ptr)
{
  const LineStyleModifier *m = static_cast<LineStyleModifier *>(ptr->data);
  char name_esc[sizeof(m->name) * 2];
  BLI_str_escape(name_esc, m->name);
  return fmt::format("thickness_modifiers[\"{}\"]", name_esc);
}

static std::optional<std::string> rna_LineStyle_geometry_modifier_path(const PointerRNA *ptr)
{
  const LineStyleModifier *m = static_cast<LineStyleModifier *>(ptr->data);
  char name_esc[sizeof(m->name) * 2];
  BLI_str_escape(name_esc, m->name);
  return fmt::format("geometry_modifiers[\"{}\"]", name_esc);
}

static void rna_LineStyleColorModifier_name_set(PointerRNA *ptr, const char *value)
{
  FreestyleLineStyle *linestyle = id_cast<FreestyleLineStyle *>(ptr->owner_id);
  LineStyleModifier *m = static_cast<LineStyleModifier *>(ptr->data);

  STRNCPY_UTF8(m->name, value);
  BLI_uniquename(&linestyle->color_modifiers,
                 m,
                 "ColorModifier",
                 '.',
                 offsetof(LineStyleModifier, name),
                 sizeof(m->name));
}

static void rna_LineStyleAlphaModifier_name_set(PointerRNA *ptr, const char *value)
{
  FreestyleLineStyle *linestyle = id_cast<FreestyleLineStyle *>(ptr->owner_id);
  LineStyleModifier *m = static_cast<LineStyleModifier *>(ptr->data);

  STRNCPY_UTF8(m->name, value);
  BLI_uniquename(&linestyle->alpha_modifiers,
                 m,
                 "AlphaModifier",
                 '.',
                 offsetof(LineStyleModifier, name),
                 sizeof(m->name));
}

static void rna_LineStyleThicknessModifier_name_set(PointerRNA *ptr, const char *value)
{
  FreestyleLineStyle *linestyle = id_cast<FreestyleLineStyle *>(ptr->owner_id);
  LineStyleModifier *m = static_cast<LineStyleModifier *>(ptr->data);

  STRNCPY_UTF8(m->name, value);
  BLI_uniquename(&linestyle->thickness_modifiers,
                 m,
                 "ThicknessModifier",
                 '.',
                 offsetof(LineStyleModifier, name),
                 sizeof(m->name));
}

static void rna_LineStyleGeometryModifier_name_set(PointerRNA *ptr, const char *value)
{
  FreestyleLineStyle *linestyle = id_cast<FreestyleLineStyle *>(ptr->owner_id);
  LineStyleModifier *m = static_cast<LineStyleModifier *>(ptr->data);

  STRNCPY_UTF8(m->name, value);
  BLI_uniquename(&linestyle->geometry_modifiers,
                 m,
                 "GeometryModifier",
                 '.',
                 offsetof(LineStyleModifier, name),
                 sizeof(m->name));
}

static void rna_LineStyle_mtex_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  FreestyleLineStyle *linestyle = id_cast<FreestyleLineStyle *>(ptr->owner_id);
  rna_iterator_array_begin(
      iter, ptr, static_cast<void *>(linestyle->mtex), sizeof(MTex *), MAX_MTEX, 0, nullptr);
}

static PointerRNA rna_LineStyle_active_texture_get(PointerRNA *ptr)
{
  FreestyleLineStyle *linestyle = id_cast<FreestyleLineStyle *>(ptr->owner_id);
  Tex *tex;

  tex = give_current_linestyle_texture(linestyle);
  return RNA_id_pointer_create(reinterpret_cast<ID *>(tex));
}

static void rna_LineStyle_active_texture_set(PointerRNA *ptr,
                                             PointerRNA value,
                                             ReportList * /*reports*/)
{
  FreestyleLineStyle *linestyle = id_cast<FreestyleLineStyle *>(ptr->owner_id);

  set_current_linestyle_texture(linestyle, static_cast<Tex *>(value.data));
}

static void rna_LineStyle_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  FreestyleLineStyle *linestyle = id_cast<FreestyleLineStyle *>(ptr->owner_id);

  DEG_id_tag_update(&linestyle->id, 0);
  WM_main_add_notifier(NC_LINESTYLE, linestyle);
}

static void rna_LineStyle_use_nodes_update(bContext *C, PointerRNA *ptr)
{
  FreestyleLineStyle *linestyle = static_cast<FreestyleLineStyle *>(ptr->data);

  if (linestyle->use_nodes && linestyle->nodetree == nullptr) {
    BKE_linestyle_default_shader(C, linestyle);
  }

  rna_LineStyle_update(CTX_data_main(C), CTX_data_scene(C), ptr);
}

static LineStyleModifier *rna_LineStyle_color_modifier_add(FreestyleLineStyle *linestyle,
                                                           ReportList *reports,
                                                           const char *name,
                                                           int type)
{
  LineStyleModifier *modifier = BKE_linestyle_color_modifier_add(
      linestyle, name, eLineStyleModifier_Type(type));

  if (!modifier) {
    BKE_report(reports, RPT_ERROR, "Failed to add the color modifier");
    return nullptr;
  }

  DEG_id_tag_update(&linestyle->id, 0);
  WM_main_add_notifier(NC_LINESTYLE, linestyle);

  return modifier;
}

static void rna_LineStyle_color_modifier_remove(FreestyleLineStyle *linestyle,
                                                ReportList *reports,
                                                PointerRNA *modifier_ptr)
{
  LineStyleModifier *modifier = static_cast<LineStyleModifier *>(modifier_ptr->data);

  if (BKE_linestyle_color_modifier_remove(linestyle, modifier) == -1) {
    BKE_reportf(reports, RPT_ERROR, "Color modifier '%s' could not be removed", modifier->name);
    return;
  }

  modifier_ptr->invalidate();

  DEG_id_tag_update(&linestyle->id, 0);
  WM_main_add_notifier(NC_LINESTYLE, linestyle);
}

static LineStyleModifier *rna_LineStyle_alpha_modifier_add(FreestyleLineStyle *linestyle,
                                                           ReportList *reports,
                                                           const char *name,
                                                           int type)
{
  LineStyleModifier *modifier = BKE_linestyle_alpha_modifier_add(
      linestyle, name, eLineStyleModifier_Type(type));

  if (!modifier) {
    BKE_report(reports, RPT_ERROR, "Failed to add the alpha modifier");
    return nullptr;
  }

  DEG_id_tag_update(&linestyle->id, 0);
  WM_main_add_notifier(NC_LINESTYLE, linestyle);

  return modifier;
}

static void rna_LineStyle_alpha_modifier_remove(FreestyleLineStyle *linestyle,
                                                ReportList *reports,
                                                PointerRNA *modifier_ptr)
{
  LineStyleModifier *modifier = static_cast<LineStyleModifier *>(modifier_ptr->data);

  if (BKE_linestyle_alpha_modifier_remove(linestyle, modifier) == -1) {
    BKE_reportf(reports, RPT_ERROR, "Alpha modifier '%s' could not be removed", modifier->name);
    return;
  }

  modifier_ptr->invalidate();

  DEG_id_tag_update(&linestyle->id, 0);
  WM_main_add_notifier(NC_LINESTYLE, linestyle);
}

static LineStyleModifier *rna_LineStyle_thickness_modifier_add(FreestyleLineStyle *linestyle,
                                                               ReportList *reports,
                                                               const char *name,
                                                               int type)
{
  LineStyleModifier *modifier = BKE_linestyle_thickness_modifier_add(
      linestyle, name, eLineStyleModifier_Type(type));

  if (!modifier) {
    BKE_report(reports, RPT_ERROR, "Failed to add the thickness modifier");
    return nullptr;
  }

  DEG_id_tag_update(&linestyle->id, 0);
  WM_main_add_notifier(NC_LINESTYLE, linestyle);

  return modifier;
}

static void rna_LineStyle_thickness_modifier_remove(FreestyleLineStyle *linestyle,
                                                    ReportList *reports,
                                                    PointerRNA *modifier_ptr)
{
  LineStyleModifier *modifier = static_cast<LineStyleModifier *>(modifier_ptr->data);

  if (BKE_linestyle_thickness_modifier_remove(linestyle, modifier) == -1) {
    BKE_reportf(
        reports, RPT_ERROR, "Thickness modifier '%s' could not be removed", modifier->name);
    return;
  }

  modifier_ptr->invalidate();

  DEG_id_tag_update(&linestyle->id, 0);
  WM_main_add_notifier(NC_LINESTYLE, linestyle);
}

static LineStyleModifier *rna_LineStyle_geometry_modifier_add(FreestyleLineStyle *linestyle,
                                                              ReportList *reports,
                                                              const char *name,
                                                              int type)
{
  LineStyleModifier *modifier = BKE_linestyle_geometry_modifier_add(
      linestyle, name, eLineStyleModifier_Type(type));

  if (!modifier) {
    BKE_report(reports, RPT_ERROR, "Failed to add the geometry modifier");
    return nullptr;
  }

  DEG_id_tag_update(&linestyle->id, 0);
  WM_main_add_notifier(NC_LINESTYLE, linestyle);

  return modifier;
}

static void rna_LineStyle_geometry_modifier_remove(FreestyleLineStyle *linestyle,
                                                   ReportList *reports,
                                                   PointerRNA *modifier_ptr)
{
  LineStyleModifier *modifier = static_cast<LineStyleModifier *>(modifier_ptr->data);

  if (BKE_linestyle_geometry_modifier_remove(linestyle, modifier) == -1) {
    BKE_reportf(reports, RPT_ERROR, "Geometry modifier '%s' could not be removed", modifier->name);
    return;
  }

  modifier_ptr->invalidate();

  DEG_id_tag_update(&linestyle->id, 0);
  WM_main_add_notifier(NC_LINESTYLE, linestyle);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_linestyle_mtex(BlenderRNA *brna)
{
  static const EnumPropertyItem texco_items[] = {
      {TEXCO_WINDOW, "WINDOW", 0, "Window", "Use screen coordinates as texture coordinates"},
      {TEXCO_GLOB, "GLOBAL", 0, "Global", "Use global coordinates for the texture coordinates"},
      {TEXCO_STROKE,
       "ALONG_STROKE",
       0,
       "Along stroke",
       "Use stroke length for texture coordinates"},
      {TEXCO_ORCO,
       "ORCO",
       0,
       "Generated",
       "Use the original undeformed coordinates of the object"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_mapping_items[] = {
      {MTEX_FLAT, "FLAT", 0, "Flat", "Map X and Y coordinates directly"},
      {MTEX_CUBE, "CUBE", 0, "Cube", "Map using the normal vector"},
      {MTEX_TUBE, "TUBE", 0, "Tube", "Map with Z as central axis"},
      {MTEX_SPHERE, "SPHERE", 0, "Sphere", "Map with Z as central axis"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_x_mapping_items[] = {
      {0, "NONE", 0, "None", ""},
      {1, "X", 0, "X", ""},
      {2, "Y", 0, "Y", ""},
      {3, "Z", 0, "Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_y_mapping_items[] = {
      {0, "NONE", 0, "None", ""},
      {1, "X", 0, "X", ""},
      {2, "Y", 0, "Y", ""},
      {3, "Z", 0, "Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_z_mapping_items[] = {
      {0, "NONE", 0, "None", ""},
      {1, "X", 0, "X", ""},
      {2, "Y", 0, "Y", ""},
      {3, "Z", 0, "Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "LineStyleTextureSlot", "TextureSlot");
  srna.sdna("MTex")
      .label("LineStyle Texture Slot")
      .description("Texture slot for textures in a LineStyle data-block");

  srna.add_enum("mapping_x")
      .sdna("projx")
      .items(prop_x_mapping_items)
      .label("X Mapping")
      .update("rna_LineStyle_update");

  srna.add_enum("mapping_y")
      .sdna("projy")
      .items(prop_y_mapping_items)
      .label("Y Mapping")
      .update("rna_LineStyle_update");

  srna.add_enum("mapping_z")
      .sdna("projz")
      .items(prop_z_mapping_items)
      .label("Z Mapping")
      .update("rna_LineStyle_update");

  srna.add_enum("mapping")
      .items(prop_mapping_items)
      .label("Mapping")
      .translation_context(BLT_I18NCONTEXT_ID_IMAGE)
      .update("rna_LineStyle_update");

  /* map to */
  srna.add_bool("use_map_color_diffuse")
      .sdna("mapto", MAP_COL)
      .label("Diffuse Color")
      .description("The texture affects basic color of the stroke")
      .update("rna_LineStyle_update");

  srna.add_bool("use_map_alpha")
      .sdna("mapto", MAP_ALPHA)
      .label("Alpha")
      .description("The texture affects the alpha value")
      .update("rna_LineStyle_update");

  srna.add_enum("texture_coords")
      .sdna("texco")
      .items(texco_items)
      .translation_context(BLT_I18NCONTEXT_ID_TEXTURE)
      .label("Texture Coordinates")
      .description("Texture coordinates used to map the texture onto the background")
      .update("rna_LineStyle_update");

  srna.add_float("alpha_factor")
      .sdna("alphafac")
      .soft_range(-1, 1)
      .label("Alpha Factor")
      .description("Amount texture affects alpha")
      .update("rna_LineStyle_update");

  srna.add_float("diffuse_color_factor")
      .sdna("colfac")
      .soft_range(0, 1)
      .label("Diffuse Color Factor")
      .description("Amount texture affects diffuse color")
      .update("rna_LineStyle_update");
}

static void rna_def_modifier_type_common(rna::StructBuilder srna,
                                         const EnumPropertyItem *modifier_type_items,
                                         const bool blend,
                                         const bool color)
{
  /* TODO: Check this is not already defined somewhere else, e.g. in nodes... */
  static const EnumPropertyItem value_blend_items[] = {
      {LS_VALUE_BLEND, "MIX", 0, "Mix", ""},
      {LS_VALUE_ADD, "ADD", 0, "Add", ""},
      {LS_VALUE_SUB, "SUBTRACT", 0, "Subtract", ""},
      {LS_VALUE_MULT, "MULTIPLY", 0, "Multiply", ""},
      {LS_VALUE_DIV, "DIVIDE", 0, "Divide", ""},
      {LS_VALUE_DIFF, "DIFFERENCE", 0, "Difference", ""},
      {LS_VALUE_MIN, "MINIMUM", 0, "Minimum", ""},
      {LS_VALUE_MAX, "MAXIMUM", 0, "Maximum", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("type")
      .sdna("modifier.type")
      .items(modifier_type_items)
      .editable(false)
      .label("Modifier Type")
      .description("Type of the modifier");

  if (blend) {
    srna.add_enum("blend")
        .sdna("modifier.blend")
        .items((color) ? rna_enum_ramp_blend_items : value_blend_items)
        .label("Blend")
        .description("Specify how the modifier value is blended into the base value")
        .update(NC_LINESTYLE, "rna_LineStyle_update");

    srna.add_float("influence", PROP_FACTOR)
        .sdna("modifier.influence")
        .range(0.0f, 1.0f)
        .label("Influence")
        .description("Influence factor by which the modifier changes the property")
        .update(NC_LINESTYLE, "rna_LineStyle_update");
  }

  srna.add_bool("use")
      .sdna("modifier.flags", LS_MODIFIER_ENABLED)
      .label("Use")
      .description("Enable or disable this modifier during stroke rendering")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("expanded")
      .sdna("modifier.flags", LS_MODIFIER_EXPANDED)
      .label("Expanded")
      .description("True if the modifier tab is expanded");
}

static void rna_def_color_modifier(StructRNA *srna)
{
  rna_def_modifier_type_common(srna, rna_enum_linestyle_color_modifier_type_items, true, true);
}

static void rna_def_alpha_modifier(StructRNA *srna)
{
  rna_def_modifier_type_common(srna, rna_enum_linestyle_alpha_modifier_type_items, true, false);
}

static void rna_def_thickness_modifier(StructRNA *srna)
{
  rna_def_modifier_type_common(
      srna, rna_enum_linestyle_thickness_modifier_type_items, true, false);
}

static void rna_def_geometry_modifier(StructRNA *srna)
{
  rna_def_modifier_type_common(
      srna, rna_enum_linestyle_geometry_modifier_type_items, false, false);
}

static void rna_def_modifier_color_ramp_common(rna::StructBuilder srna, int range)
{
  srna.add_pointer("color_ramp")
      .sdna("color_ramp")
      .struct_type("ColorRamp")
      .label("Color Ramp")
      .description("Color ramp used to change line color")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  if (range) {
    srna.add_float("range_min", PROP_DISTANCE)
        .sdna("range_min")
        .label("Range Min")
        .description("Lower bound of the input range the mapping is applied")
        .update(NC_LINESTYLE, "rna_LineStyle_update");

    srna.add_float("range_max", PROP_DISTANCE)
        .sdna("range_max")
        .label("Range Max")
        .description("Upper bound of the input range the mapping is applied")
        .update(NC_LINESTYLE, "rna_LineStyle_update");
  }
}

static void rna_def_modifier_curve_common(rna::StructBuilder srna, bool range, bool value)
{
  static const EnumPropertyItem mapping_items[] = {
      {0, "LINEAR", 0, "Linear", "Use linear mapping"},
      {LS_MODIFIER_USE_CURVE, "CURVE", 0, "Curve", "Use curve mapping"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("mapping")
      .sdna_bitflag("flags")
      .items(mapping_items)
      .label("Mapping")
      .description("Select the mapping type")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("invert")
      .sdna("flags", LS_MODIFIER_INVERT)
      .label("Invert")
      .description("Invert the fade-out direction of the linear mapping")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_pointer("curve")
      .sdna("curve")
      .struct_type("CurveMapping")
      .label("Curve")
      .description("Curve used for the curve mapping")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  if (range) {
    srna.add_float("range_min", PROP_DISTANCE)
        .sdna("range_min")
        .label("Range Min")
        .description("Lower bound of the input range the mapping is applied")
        .update(NC_LINESTYLE, "rna_LineStyle_update");

    srna.add_float("range_max", PROP_DISTANCE)
        .sdna("range_max")
        .label("Range Max")
        .description("Upper bound of the input range the mapping is applied")
        .update(NC_LINESTYLE, "rna_LineStyle_update");
  }

  if (value) {
    srna.add_float("value_min")
        .sdna("value_min")
        .label("Value Min")
        .description("Minimum output value of the mapping")
        .update(NC_LINESTYLE, "rna_LineStyle_update");

    srna.add_float("value_max")
        .sdna("value_max")
        .label("Value Max")
        .description("Maximum output value of the mapping")
        .update(NC_LINESTYLE, "rna_LineStyle_update");
  }
}

static void rna_def_modifier_material_common(rna::StructBuilder srna)
{
  static const EnumPropertyItem mat_attr_items[] = {
      {LS_MODIFIER_MATERIAL_LINE, "LINE", 0, "Line Color", ""},
      {LS_MODIFIER_MATERIAL_LINE_R, "LINE_R", 0, "Line Color Red", ""},
      {LS_MODIFIER_MATERIAL_LINE_G, "LINE_G", 0, "Line Color Green", ""},
      {LS_MODIFIER_MATERIAL_LINE_B, "LINE_B", 0, "Line Color Blue", ""},
      {LS_MODIFIER_MATERIAL_LINE_A, "LINE_A", 0, "Line Color Alpha", ""},
      {LS_MODIFIER_MATERIAL_DIFF, "DIFF", 0, "Diffuse Color", ""},
      {LS_MODIFIER_MATERIAL_DIFF_R, "DIFF_R", 0, "Diffuse Color Red", ""},
      {LS_MODIFIER_MATERIAL_DIFF_G, "DIFF_G", 0, "Diffuse Color Green", ""},
      {LS_MODIFIER_MATERIAL_DIFF_B, "DIFF_B", 0, "Diffuse Color Blue", ""},
      {LS_MODIFIER_MATERIAL_SPEC, "SPEC", 0, "Specular Color", ""},
      {LS_MODIFIER_MATERIAL_SPEC_R, "SPEC_R", 0, "Specular Color Red", ""},
      {LS_MODIFIER_MATERIAL_SPEC_G, "SPEC_G", 0, "Specular Color Green", ""},
      {LS_MODIFIER_MATERIAL_SPEC_B, "SPEC_B", 0, "Specular Color Blue", ""},
      {LS_MODIFIER_MATERIAL_SPEC_HARD, "SPEC_HARD", 0, "Specular Hardness", ""},
      {LS_MODIFIER_MATERIAL_ALPHA, "ALPHA", 0, "Alpha Transparency", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("material_attribute")
      .sdna("mat_attr")
      .items(mat_attr_items)
      .label("Material Attribute")
      .description("Specify which material attribute is used")
      .update(NC_LINESTYLE, "rna_LineStyle_update");
}

static void rna_def_linestyle_modifiers(BlenderRNA *brna)
{
  static const EnumPropertyItem blueprint_shape_items[] = {
      {LS_MODIFIER_BLUEPRINT_CIRCLES,
       "CIRCLES",
       0,
       "Circles",
       "Draw a blueprint using circular contour strokes"},
      {LS_MODIFIER_BLUEPRINT_ELLIPSES,
       "ELLIPSES",
       0,
       "Ellipses",
       "Draw a blueprint using elliptic contour strokes"},
      {LS_MODIFIER_BLUEPRINT_SQUARES,
       "SQUARES",
       0,
       "Squares",
       "Draw a blueprint using square contour strokes"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem transform_pivot_items[] = {
      {LS_MODIFIER_2D_TRANSFORM_PIVOT_CENTER, "CENTER", 0, "Stroke Center", ""},
      {LS_MODIFIER_2D_TRANSFORM_PIVOT_START, "START", 0, "Stroke Start", ""},
      {LS_MODIFIER_2D_TRANSFORM_PIVOT_END, "END", 0, "Stroke End", ""},
      {LS_MODIFIER_2D_TRANSFORM_PIVOT_PARAM, "PARAM", 0, "Stroke Point Parameter", ""},
      {LS_MODIFIER_2D_TRANSFORM_PIVOT_ABSOLUTE, "ABSOLUTE", 0, "Absolute 2D Point", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "LineStyleModifier");
  srna.label("Line Style Modifier").description("Base type to define modifiers");

  /* line color modifiers */

  srna = rna::add_struct(brna, "LineStyleColorModifier", "LineStyleModifier");
  srna.sdna("LineStyleModifier")
      .refine_func("rna_LineStyle_color_modifier_refine")
      .path_func("rna_LineStyle_color_modifier_path")
      .label("Line Style Color Modifier")
      .description("Base type to define line color modifiers");

  srna.add_string("name")
      .sdna("name")
      .funcs(nullptr, nullptr, "rna_LineStyleColorModifier_name_set")
      .label("Modifier Name")
      .description("Name of the modifier")
      .update(NC_LINESTYLE)
      .name_property();

  srna = rna::add_struct(brna, "LineStyleColorModifier_AlongStroke", "LineStyleColorModifier");
  srna.label("Along Stroke").description("Change line color along stroke");
  rna_def_color_modifier(srna);
  rna_def_modifier_color_ramp_common(srna, false);

  srna = rna::add_struct(
      brna, "LineStyleColorModifier_DistanceFromCamera", "LineStyleColorModifier");
  srna.label("Distance from Camera")
      .description("Change line color based on the distance from the camera");
  rna_def_color_modifier(srna);
  rna_def_modifier_color_ramp_common(srna, true);

  srna = rna::add_struct(
      brna, "LineStyleColorModifier_DistanceFromObject", "LineStyleColorModifier");
  srna.label("Distance from Object")
      .description("Change line color based on the distance from an object");
  rna_def_color_modifier(srna);
  rna_def_modifier_color_ramp_common(srna, true);

  srna.add_pointer("target")
      .sdna("target")
      .struct_type("Object")
      .editable()
      .label("Target")
      .description("Target object from which the distance is measured")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(brna, "LineStyleColorModifier_Material", "LineStyleColorModifier");
  srna.label("Material").description("Change line color based on a material attribute");
  rna_def_color_modifier(srna);
  rna_def_modifier_material_common(srna);
  rna_def_modifier_color_ramp_common(srna, false);

  srna.add_bool("use_ramp")
      .sdna("flags", LS_MODIFIER_USE_RAMP)
      .label("Ramp")
      .description("Use color ramp to map the BW average into an RGB color")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(brna, "LineStyleColorModifier_Tangent", "LineStyleColorModifier");
  srna.label("Tangent").description("Change line color based on the direction of a stroke");
  rna_def_color_modifier(srna);
  rna_def_modifier_color_ramp_common(srna, false);

  srna = rna::add_struct(brna, "LineStyleColorModifier_Noise", "LineStyleColorModifier");
  srna.label("Noise").description("Change line color based on random noise");
  rna_def_color_modifier(srna);
  rna_def_modifier_color_ramp_common(srna, false);

  srna.add_float("amplitude")
      .sdna("amplitude")
      .label("Amplitude")
      .description("Amplitude of the noise")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("period")
      .sdna("period")
      .label("Period")
      .description("Period of the noise")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("seed", PROP_UNSIGNED)
      .sdna("seed")
      .range(1, SHRT_MAX)
      .label("Seed")
      .description("Seed for the noise generation")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(brna, "LineStyleColorModifier_CreaseAngle", "LineStyleColorModifier");
  srna.label("Crease Angle").description("Change line color based on the underlying crease angle");
  rna_def_color_modifier(srna);
  rna_def_modifier_color_ramp_common(srna, false);

  srna.add_float("angle_min", PROP_ANGLE)
      .sdna("min_angle")
      .label("Min Angle")
      .description("Minimum angle to modify thickness")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("angle_max", PROP_ANGLE)
      .sdna("max_angle")
      .label("Max Angle")
      .description("Maximum angle to modify thickness")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(brna, "LineStyleColorModifier_Curvature_3D", "LineStyleColorModifier");
  srna.label("Curvature 3D")
      .description("Change line color based on the radial curvature of 3D mesh surfaces");
  rna_def_color_modifier(srna);
  rna_def_modifier_color_ramp_common(srna, false);

  srna.add_float("curvature_min")
      .sdna("min_curvature")
      .label("Min Curvature")
      .description("Minimum Curvature")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("curvature_max")
      .sdna("max_curvature")
      .label("Max Curvature")
      .description("Maximum Curvature")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  /* alpha transparency modifiers */

  srna = rna::add_struct(brna, "LineStyleAlphaModifier", "LineStyleModifier");
  srna.sdna("LineStyleModifier")
      .refine_func("rna_LineStyle_alpha_modifier_refine")
      .path_func("rna_LineStyle_alpha_modifier_path")
      .label("Line Style Alpha Modifier")
      .description("Base type to define alpha transparency modifiers");

  srna.add_string("name")
      .sdna("name")
      .funcs(nullptr, nullptr, "rna_LineStyleAlphaModifier_name_set")
      .label("Modifier Name")
      .description("Name of the modifier")
      .update(NC_LINESTYLE)
      .name_property();

  srna = rna::add_struct(brna, "LineStyleAlphaModifier_AlongStroke", "LineStyleAlphaModifier");
  srna.label("Along Stroke").description("Change alpha transparency along stroke");
  rna_def_alpha_modifier(srna);
  rna_def_modifier_curve_common(srna, false, false);

  srna = rna::add_struct(
      brna, "LineStyleAlphaModifier_DistanceFromCamera", "LineStyleAlphaModifier");
  srna.label("Distance from Camera")
      .description("Change alpha transparency based on the distance from the camera");
  rna_def_alpha_modifier(srna);
  rna_def_modifier_curve_common(srna, true, false);

  srna = rna::add_struct(
      brna, "LineStyleAlphaModifier_DistanceFromObject", "LineStyleAlphaModifier");
  srna.label("Distance from Object")
      .description("Change alpha transparency based on the distance from an object");
  rna_def_alpha_modifier(srna);
  rna_def_modifier_curve_common(srna, true, false);

  srna.add_pointer("target")
      .sdna("target")
      .struct_type("Object")
      .editable()
      .label("Target")
      .description("Target object from which the distance is measured")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(brna, "LineStyleAlphaModifier_Material", "LineStyleAlphaModifier");
  srna.label("Material").description("Change alpha transparency based on a material attribute");
  rna_def_alpha_modifier(srna);
  rna_def_modifier_material_common(srna);
  rna_def_modifier_curve_common(srna, false, false);

  srna = rna::add_struct(brna, "LineStyleAlphaModifier_Tangent", "LineStyleAlphaModifier");
  srna.label("Tangent").description("Alpha transparency based on the direction of the stroke");
  rna_def_alpha_modifier(srna);
  rna_def_modifier_curve_common(srna, false, false);

  srna = rna::add_struct(brna, "LineStyleAlphaModifier_Noise", "LineStyleAlphaModifier");
  srna.label("Noise").description("Alpha transparency based on random noise");
  rna_def_alpha_modifier(srna);
  rna_def_modifier_curve_common(srna, false, false);

  srna.add_float("amplitude")
      .sdna("amplitude")
      .label("Amplitude")
      .description("Amplitude of the noise")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("period")
      .sdna("period")
      .label("Period")
      .description("Period of the noise")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("seed", PROP_UNSIGNED)
      .sdna("seed")
      .range(1, SHRT_MAX)
      .label("Seed")
      .description("Seed for the noise generation")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(brna, "LineStyleAlphaModifier_CreaseAngle", "LineStyleAlphaModifier");
  srna.label("Crease Angle")
      .description("Alpha transparency based on the angle between two adjacent faces");
  rna_def_alpha_modifier(srna);
  rna_def_modifier_curve_common(srna, false, false);

  srna.add_float("angle_min", PROP_ANGLE)
      .sdna("min_angle")
      .label("Min Angle")
      .description("Minimum angle to modify thickness")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("angle_max", PROP_ANGLE)
      .sdna("max_angle")
      .label("Max Angle")
      .description("Maximum angle to modify thickness")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(brna, "LineStyleAlphaModifier_Curvature_3D", "LineStyleAlphaModifier");
  srna.label("Curvature 3D")
      .description("Alpha transparency based on the radial curvature of 3D mesh surfaces");
  rna_def_alpha_modifier(srna);
  rna_def_modifier_curve_common(srna, false, false);

  srna.add_float("curvature_min")
      .sdna("min_curvature")
      .range(0.0f, 10000.0f)
      .label("Min Curvature")
      .description("Minimum Curvature")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("curvature_max")
      .sdna("max_curvature")
      .range(0.0f, 10000.0f)
      .label("Max Curvature")
      .description("Maximum Curvature")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  /* line thickness modifiers */
  srna = rna::add_struct(brna, "LineStyleThicknessModifier", "LineStyleModifier");
  srna.sdna("LineStyleModifier")
      .refine_func("rna_LineStyle_thickness_modifier_refine")
      .path_func("rna_LineStyle_thickness_modifier_path")
      .label("Line Style Thickness Modifier")
      .description("Base type to define line thickness modifiers");

  srna.add_string("name")
      .sdna("name")
      .funcs(nullptr, nullptr, "rna_LineStyleThicknessModifier_name_set")
      .label("Modifier Name")
      .description("Name of the modifier")
      .update(NC_LINESTYLE)
      .name_property();

  srna = rna::add_struct(brna, "LineStyleThicknessModifier_Tangent", "LineStyleThicknessModifier");
  srna.label("Tangent").description("Thickness based on the direction of the stroke");
  rna_def_thickness_modifier(srna);
  rna_def_modifier_curve_common(srna, false, false);

  srna.add_float("thickness_min")
      .sdna("min_thickness")
      .range(0.0f, 10000.0f)
      .label("Min Thickness")
      .description("Minimum thickness")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("thickness_max")
      .sdna("max_thickness")
      .range(0.0f, 10000.0f)
      .label("Max Thickness")
      .description("Maximum thickness")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(
      brna, "LineStyleThicknessModifier_AlongStroke", "LineStyleThicknessModifier");
  srna.label("Along Stroke").description("Change line thickness along stroke");
  rna_def_thickness_modifier(srna);
  rna_def_modifier_curve_common(srna, false, true);

  srna = rna::add_struct(
      brna, "LineStyleThicknessModifier_DistanceFromCamera", "LineStyleThicknessModifier");
  srna.label("Distance from Camera")
      .description("Change line thickness based on the distance from the camera");
  rna_def_thickness_modifier(srna);
  rna_def_modifier_curve_common(srna, true, true);

  srna = rna::add_struct(
      brna, "LineStyleThicknessModifier_DistanceFromObject", "LineStyleThicknessModifier");
  srna.label("Distance from Object")
      .description("Change line thickness based on the distance from an object");
  rna_def_thickness_modifier(srna);
  rna_def_modifier_curve_common(srna, true, true);

  srna.add_pointer("target")
      .sdna("target")
      .struct_type("Object")
      .editable()
      .label("Target")
      .description("Target object from which the distance is measured")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(
      brna, "LineStyleThicknessModifier_Material", "LineStyleThicknessModifier");
  srna.label("Material").description("Change line thickness based on a material attribute");
  rna_def_thickness_modifier(srna);
  rna_def_modifier_material_common(srna);
  rna_def_modifier_curve_common(srna, false, true);

  srna = rna::add_struct(
      brna, "LineStyleThicknessModifier_Calligraphy", "LineStyleThicknessModifier");
  srna.label("Calligraphy")
      .description("Change line thickness so that stroke looks like made with a calligraphic pen");
  rna_def_thickness_modifier(srna);

  srna.add_float("orientation", PROP_ANGLE)
      .sdna("orientation")
      .label("Orientation")
      .description("Angle of the main direction")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("thickness_min")
      .sdna("min_thickness")
      .range(0.0f, 10000.0f)
      .label("Min Thickness")
      .description("Minimum thickness in the direction perpendicular to the main direction")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("thickness_max")
      .sdna("max_thickness")
      .range(0.0f, 10000.0f)
      .label("Max Thickness")
      .description("Maximum thickness in the main direction")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(brna, "LineStyleThicknessModifier_Noise", "LineStyleThicknessModifier");
  srna.label("Noise").description("Line thickness based on random noise");
  rna_def_thickness_modifier(srna);

  srna.add_float("amplitude")
      .sdna("amplitude")
      .label("Amplitude")
      .description("Amplitude of the noise")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("period")
      .sdna("period")
      .label("Period")
      .description("Period of the noise")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("seed", PROP_UNSIGNED)
      .sdna("seed")
      .range(1, SHRT_MAX)
      .label("Seed")
      .description("Seed for the noise generation")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("use_asymmetric")
      .sdna("flags", LS_THICKNESS_ASYMMETRIC)
      .label("Asymmetric")
      .description("Allow thickness to be assigned asymmetrically")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(
      brna, "LineStyleThicknessModifier_Curvature_3D", "LineStyleThicknessModifier");
  srna.label("Curvature 3D")
      .description("Line thickness based on the radial curvature of 3D mesh surfaces");
  rna_def_thickness_modifier(srna);
  rna_def_modifier_curve_common(srna, false, false);

  srna.add_float("thickness_min")
      .sdna("min_thickness")
      .range(0.0f, 10000.0f)
      .label("Min Thickness")
      .description("Minimum thickness")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("thickness_max")
      .sdna("max_thickness")
      .range(0.0f, 10000.0f)
      .label("Max Thickness")
      .description("Maximum thickness")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("curvature_min")
      .sdna("min_curvature")
      .range(0.0f, 10000.0f)
      .label("Min Curvature")
      .description("Minimum Curvature")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("curvature_max")
      .sdna("max_curvature")
      .range(0.0f, 10000.0f)
      .label("Max Curvature")
      .description("Maximum Curvature")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(
      brna, "LineStyleThicknessModifier_CreaseAngle", "LineStyleThicknessModifier");
  srna.label("Crease Angle")
      .description("Line thickness based on the angle between two adjacent faces");
  rna_def_thickness_modifier(srna);
  rna_def_modifier_curve_common(srna, false, false);

  srna.add_float("angle_min", PROP_ANGLE)
      .sdna("min_angle")
      .label("Min Angle")
      .description("Minimum angle to modify thickness")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("angle_max", PROP_ANGLE)
      .sdna("max_angle")
      .label("Max Angle")
      .description("Maximum angle to modify thickness")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("thickness_min")
      .sdna("min_thickness")
      .range(0.0f, 10000.0f)
      .label("Min Thickness")
      .description("Minimum thickness")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("thickness_max")
      .sdna("max_thickness")
      .range(0.0f, 10000.0f)
      .label("Max Thickness")
      .description("Maximum thickness")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  /* geometry modifiers */

  srna = rna::add_struct(brna, "LineStyleGeometryModifier", "LineStyleModifier");
  srna.sdna("LineStyleModifier")
      .refine_func("rna_LineStyle_geometry_modifier_refine")
      .path_func("rna_LineStyle_geometry_modifier_path")
      .label("Line Style Geometry Modifier")
      .description("Base type to define stroke geometry modifiers");

  srna.add_string("name")
      .sdna("name")
      .funcs(nullptr, nullptr, "rna_LineStyleGeometryModifier_name_set")
      .label("Modifier Name")
      .description("Name of the modifier")
      .update(NC_LINESTYLE)
      .name_property();

  srna = rna::add_struct(brna, "LineStyleGeometryModifier_Sampling", "LineStyleGeometryModifier");
  srna.label("Sampling")
      .description(
          "Specify a new sampling value that determines the resolution of stroke polylines");
  rna_def_geometry_modifier(srna);

  srna.add_float("sampling")
      .sdna("sampling")
      .range(0.0f, 10000.0f)
      .label("Sampling")
      .description("New sampling value to be used for subsequent modifiers")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(
      brna, "LineStyleGeometryModifier_BezierCurve", "LineStyleGeometryModifier");
  srna.label("Bézier Curve")
      .description(
          "Replace stroke backbone geometry by a Bézier curve approximation of the "
          "original backbone geometry");
  rna_def_geometry_modifier(srna);

  srna.add_float("error")
      .sdna("error")
      .label("Error")
      .description(
          "Maximum distance allowed between the new Bézier curve and the "
          "original backbone geometry")
      .translation_context(BLT_I18NCONTEXT_AMOUNT)
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(
      brna, "LineStyleGeometryModifier_SinusDisplacement", "LineStyleGeometryModifier");
  srna.label("Sinus Displacement")
      .description("Add sinus displacement to stroke backbone geometry");
  rna_def_geometry_modifier(srna);

  srna.add_float("wavelength", PROP_UNSIGNED)
      .sdna("wavelength")
      .range(0.0001f, FLT_MAX)
      .label("Wavelength")
      .description("Wavelength of the sinus displacement")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("amplitude")
      .sdna("amplitude")
      .label("Amplitude")
      .description("Amplitude of the sinus displacement")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("phase")
      .sdna("phase")
      .label("Phase")
      .description("Phase of the sinus displacement")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(
      brna, "LineStyleGeometryModifier_SpatialNoise", "LineStyleGeometryModifier");
  srna.label("Spatial Noise").description("Add spatial noise to stroke backbone geometry");
  rna_def_geometry_modifier(srna);

  srna.add_float("amplitude")
      .sdna("amplitude")
      .label("Amplitude")
      .description("Amplitude of the spatial noise")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("scale")
      .sdna("scale")
      .label("Scale")
      .description("Scale of the spatial noise")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("octaves", PROP_UNSIGNED)
      .sdna("octaves")
      .label("Octaves")
      .description("Number of octaves (i.e., the amount of detail of the spatial noise)")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("smooth")
      .sdna("flags", LS_MODIFIER_SPATIAL_NOISE_SMOOTH)
      .label("Smooth")
      .description("If true, the spatial noise is smooth")
      .translation_context(BLT_I18NCONTEXT_ID_FREESTYLELINESTYLE)
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("use_pure_random")
      .sdna("flags", LS_MODIFIER_SPATIAL_NOISE_PURERANDOM)
      .label("Pure Random")
      .description("If true, the spatial noise does not show any coherence")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(
      brna, "LineStyleGeometryModifier_PerlinNoise1D", "LineStyleGeometryModifier");
  srna.label("Perlin Noise 1D")
      .description("Add one-dimensional Perlin noise to stroke backbone geometry");
  rna_def_geometry_modifier(srna);

  srna.add_float("frequency")
      .sdna("frequency")
      .label("Frequency")
      .description("Frequency of the Perlin noise")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("amplitude")
      .sdna("amplitude")
      .label("Amplitude")
      .description("Amplitude of the Perlin noise")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("octaves", PROP_UNSIGNED)
      .sdna("octaves")
      .label("Octaves")
      .description("Number of octaves (i.e., the amount of detail of the Perlin noise)")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("angle", PROP_ANGLE)
      .sdna("angle")
      .label("Angle")
      .description("Displacement direction")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("seed")
      .sdna("seed")
      .label("Seed")
      .description(
          "Seed for random number generation (if negative, time is used as a seed instead)")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(
      brna, "LineStyleGeometryModifier_PerlinNoise2D", "LineStyleGeometryModifier");
  srna.label("Perlin Noise 2D")
      .description("Add two-dimensional Perlin noise to stroke backbone geometry");
  rna_def_geometry_modifier(srna);

  srna.add_float("frequency")
      .sdna("frequency")
      .label("Frequency")
      .description("Frequency of the Perlin noise")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("amplitude")
      .sdna("amplitude")
      .label("Amplitude")
      .description("Amplitude of the Perlin noise")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("octaves", PROP_UNSIGNED)
      .sdna("octaves")
      .label("Octaves")
      .description("Number of octaves (i.e., the amount of detail of the Perlin noise)")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("angle", PROP_ANGLE)
      .sdna("angle")
      .label("Angle")
      .description("Displacement direction")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("seed")
      .sdna("seed")
      .label("Seed")
      .description(
          "Seed for random number generation (if negative, time is used as a seed instead)")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(
      brna, "LineStyleGeometryModifier_BackboneStretcher", "LineStyleGeometryModifier");
  srna.label("Backbone Stretcher")
      .description("Stretch the beginning and the end of stroke backbone");
  rna_def_geometry_modifier(srna);

  srna.add_float("backbone_length")
      .sdna("backbone_length")
      .label("Backbone Length")
      .description("Amount of backbone stretching")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(
      brna, "LineStyleGeometryModifier_TipRemover", "LineStyleGeometryModifier");
  srna.label("Tip Remover")
      .description("Remove a piece of stroke at the beginning and the end of stroke backbone");
  rna_def_geometry_modifier(srna);

  srna.add_float("tip_length")
      .sdna("tip_length")
      .label("Tip Length")
      .description("Length of tips to be removed")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(
      brna, "LineStyleGeometryModifier_Polygonalization", "LineStyleGeometryModifier");
  srna.label("Polygonalization")
      .description("Modify the stroke geometry so that it looks more 'polygonal'");
  rna_def_geometry_modifier(srna);

  srna.add_float("error")
      .sdna("error")
      .label("Error")
      .description("Maximum distance between the original stroke and its polygonal approximation")
      .translation_context(BLT_I18NCONTEXT_AMOUNT)
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(
      brna, "LineStyleGeometryModifier_GuidingLines", "LineStyleGeometryModifier");
  srna.label("Guiding Lines")
      .description("Modify the stroke geometry so that it corresponds to its main direction line");
  rna_def_geometry_modifier(srna);

  srna.add_float("offset")
      .sdna("offset")
      .label("Offset")
      .description("Displacement that is applied to the main direction line along its normal")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(brna, "LineStyleGeometryModifier_Blueprint", "LineStyleGeometryModifier");
  srna.label("Blueprint")
      .description("Produce a blueprint using circular, elliptic, and square contour strokes");
  rna_def_geometry_modifier(srna);

  srna.add_enum("shape")
      .sdna_bitflag("flags")
      .items(blueprint_shape_items)
      .label("Shape")
      .description("Select the shape of blueprint contour strokes")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("rounds", PROP_UNSIGNED)
      .sdna("rounds")
      .range(1, 1000)
      .label("Rounds")
      .description("Number of rounds in contour strokes")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("backbone_length")
      .sdna("backbone_length")
      .label("Backbone Length")
      .description("Amount of backbone stretching")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("random_radius", PROP_UNSIGNED)
      .sdna("random_radius")
      .label("Random Radius")
      .description("Randomness of the radius")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("random_center", PROP_UNSIGNED)
      .sdna("random_center")
      .label("Random Center")
      .description("Randomness of the center")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("random_backbone", PROP_UNSIGNED)
      .sdna("random_backbone")
      .label("Random Backbone")
      .description("Randomness of the backbone stretching")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(brna, "LineStyleGeometryModifier_2DOffset", "LineStyleGeometryModifier");
  srna.label("2D Offset").description("Add two-dimensional offsets to stroke backbone geometry");
  rna_def_geometry_modifier(srna);

  srna.add_float("start")
      .sdna("start")
      .label("Start")
      .description("Displacement that is applied from the beginning of the stroke")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("end")
      .sdna("end")
      .label("End")
      .description("Displacement that is applied from the end of the stroke")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("x")
      .sdna("x")
      .label("X")
      .description("Displacement that is applied to the X coordinates of stroke vertices")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("y")
      .sdna("y")
      .label("Y")
      .description("Displacement that is applied to the Y coordinates of stroke vertices")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(
      brna, "LineStyleGeometryModifier_2DTransform", "LineStyleGeometryModifier");
  srna.label("2D Transform")
      .description("Apply two-dimensional scaling and rotation to stroke backbone geometry");
  rna_def_geometry_modifier(srna);

  srna.add_enum("pivot")
      .sdna("pivot")
      .items(transform_pivot_items)
      .label("Pivot")
      .description("Pivot of scaling and rotation operations")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("scale_x")
      .sdna("scale_x")
      .proportional()
      .label("Scale X")
      .description("Scaling factor that is applied along the X axis")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("scale_y")
      .sdna("scale_y")
      .proportional()
      .label("Scale Y")
      .description("Scaling factor that is applied along the Y axis")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("angle", PROP_ANGLE)
      .sdna("angle")
      .label("Rotation Angle")
      .description("Rotation angle")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("pivot_u", PROP_FACTOR)
      .sdna("pivot_u")
      .range(0.0f, 1.0f)
      .label("Stroke Point Parameter")
      .description("Pivot in terms of the stroke point parameter u (0 <= u <= 1)")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("pivot_x")
      .sdna("pivot_x")
      .label("Pivot X")
      .description("2D X coordinate of the absolute pivot")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("pivot_y")
      .sdna("pivot_y")
      .label("Pivot Y")
      .description("2D Y coordinate of the absolute pivot")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna = rna::add_struct(
      brna, "LineStyleGeometryModifier_Simplification", "LineStyleGeometryModifier");
  srna.label("Simplification").description("Simplify the stroke set");
  rna_def_geometry_modifier(srna);

  srna.add_float("tolerance")
      .sdna("tolerance")
      .label("Tolerance")
      .description("Distance below which segments will be merged")
      .update(NC_LINESTYLE, "rna_LineStyle_update");
}

static void rna_def_freestyle_color_modifiers(BlenderRNA *brna,
                                              rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("LineStyleColorModifiers");
  rna::StructBuilder srna = rna::add_struct(brna, "LineStyleColorModifiers");
  srna.sdna("FreestyleLineStyle")
      .label("Color Modifiers")
      .description("Color modifiers for changing line colors");

  rna::FunctionBuilder func = srna.add_function("new", "rna_LineStyle_color_modifier_add");
  func.description("Add a color modifier to line style").use_reports();
  func.add_string("name")
      .label("")
      .description("New name for the color modifier (not unique)")
      .default_value("ColorModifier")
      .required();
  func.add_enum("type")
      .label("")
      .description("Color modifier type to add")
      .items(rna_enum_linestyle_color_modifier_type_items)
      .required();
  func.add_pointer("modifier")
      .struct_type("LineStyleColorModifier")
      .label("")
      .description("Newly added color modifier")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_LineStyle_color_modifier_remove");
  func.description("Remove a color modifier from line style").use_reports();
  func.add_pointer("modifier")
      .struct_type("LineStyleColorModifier")
      .label("")
      .description("Color modifier to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_freestyle_alpha_modifiers(BlenderRNA *brna,
                                              rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("LineStyleAlphaModifiers");
  rna::StructBuilder srna = rna::add_struct(brna, "LineStyleAlphaModifiers");
  srna.sdna("FreestyleLineStyle")
      .label("Alpha Modifiers")
      .description("Alpha modifiers for changing line alphas");

  rna::FunctionBuilder func = srna.add_function("new", "rna_LineStyle_alpha_modifier_add");
  func.description("Add a alpha modifier to line style").use_reports();
  func.add_string("name")
      .label("")
      .description("New name for the alpha modifier (not unique)")
      .default_value("AlphaModifier")
      .required();
  func.add_enum("type")
      .label("")
      .description("Alpha modifier type to add")
      .items(rna_enum_linestyle_alpha_modifier_type_items)
      .required();
  func.add_pointer("modifier")
      .struct_type("LineStyleAlphaModifier")
      .label("")
      .description("Newly added alpha modifier")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_LineStyle_alpha_modifier_remove");
  func.description("Remove a alpha modifier from line style").use_reports();
  func.add_pointer("modifier")
      .struct_type("LineStyleAlphaModifier")
      .label("")
      .description("Alpha modifier to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_freestyle_thickness_modifiers(BlenderRNA *brna,
                                                  rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("LineStyleThicknessModifiers");
  rna::StructBuilder srna = rna::add_struct(brna, "LineStyleThicknessModifiers");
  srna.sdna("FreestyleLineStyle")
      .label("Thickness Modifiers")
      .description("Thickness modifiers for changing line thickness");

  rna::FunctionBuilder func = srna.add_function("new", "rna_LineStyle_thickness_modifier_add");
  func.description("Add a thickness modifier to line style").use_reports();
  func.add_string("name")
      .label("")
      .description("New name for the thickness modifier (not unique)")
      .default_value("ThicknessModifier")
      .required();
  func.add_enum("type")
      .label("")
      .description("Thickness modifier type to add")
      .items(rna_enum_linestyle_thickness_modifier_type_items)
      .required();
  func.add_pointer("modifier")
      .struct_type("LineStyleThicknessModifier")
      .label("")
      .description("Newly added thickness modifier")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_LineStyle_thickness_modifier_remove");
  func.description("Remove a thickness modifier from line style").use_reports();
  func.add_pointer("modifier")
      .struct_type("LineStyleThicknessModifier")
      .label("")
      .description("Thickness modifier to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_freestyle_geometry_modifiers(BlenderRNA *brna,
                                                 rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("LineStyleGeometryModifiers");
  rna::StructBuilder srna = rna::add_struct(brna, "LineStyleGeometryModifiers");
  srna.sdna("FreestyleLineStyle")
      .label("Geometry Modifiers")
      .description("Geometry modifiers for changing line geometries");

  rna::FunctionBuilder func = srna.add_function("new", "rna_LineStyle_geometry_modifier_add");
  func.description("Add a geometry modifier to line style").use_reports();
  func.add_string("name")
      .label("")
      .description("New name for the geometry modifier (not unique)")
      .default_value("GeometryModifier")
      .required();
  func.add_enum("type")
      .label("")
      .description("Geometry modifier type to add")
      .items(rna_enum_linestyle_geometry_modifier_type_items)
      .required();
  func.add_pointer("modifier")
      .struct_type("LineStyleGeometryModifier")
      .label("")
      .description("Newly added geometry modifier")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_LineStyle_geometry_modifier_remove");
  func.description("Remove a geometry modifier from line style").use_reports();
  func.add_pointer("modifier")
      .struct_type("LineStyleGeometryModifier")
      .label("")
      .description("Geometry modifier to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_linestyle(BlenderRNA *brna)
{
  rna::StructBuilder srna;
  PropertyRNA *prop;

  static const EnumPropertyItem panel_items[] = {
      {LS_PANEL_STROKES, "STROKES", 0, "Strokes", "Show the panel for stroke construction"},
      {LS_PANEL_COLOR, "COLOR", 0, "Color", "Show the panel for line color options"},
      {LS_PANEL_ALPHA, "ALPHA", 0, "Alpha", "Show the panel for alpha transparency options"},
      {LS_PANEL_THICKNESS,
       "THICKNESS",
       0,
       "Thickness",
       "Show the panel for line thickness options"},
      {LS_PANEL_GEOMETRY, "GEOMETRY", 0, "Geometry", "Show the panel for stroke geometry options"},
      {LS_PANEL_TEXTURE, "TEXTURE", 0, "Texture", "Show the panel for stroke texture options"},
#  if 0 /* hidden for now */
    {LS_PANEL_MISC, "MISC", 0, "Misc", "Show the panel for miscellaneous options"},
#  endif
      {0, nullptr, 0, nullptr, nullptr},
  };
  static const EnumPropertyItem chaining_items[] = {
      {LS_CHAINING_PLAIN, "PLAIN", 0, "Plain", "Plain chaining"},
      {LS_CHAINING_SKETCHY, "SKETCHY", 0, "Sketchy", "Sketchy chaining with a multiple touch"},
      {0, nullptr, 0, nullptr, nullptr},
  };
  static const EnumPropertyItem cap_items[] = {
      {LS_CAPS_BUTT, "BUTT", 0, "Butt", "Butt cap (flat)"},
      {LS_CAPS_ROUND, "ROUND", 0, "Round", "Round cap (half-circle)"},
      {LS_CAPS_SQUARE, "SQUARE", 0, "Square", "Square cap (flat and extended)"},
      {0, nullptr, 0, nullptr, nullptr},
  };
  static const EnumPropertyItem thickness_position_items[] = {
      {LS_THICKNESS_CENTER,
       "CENTER",
       0,
       "Center",
       "Silhouettes and border edges are centered along stroke geometry"},
      {LS_THICKNESS_INSIDE,
       "INSIDE",
       0,
       "Inside",
       "Silhouettes and border edges are drawn inside of stroke geometry"},
      {LS_THICKNESS_OUTSIDE,
       "OUTSIDE",
       0,
       "Outside",
       "Silhouettes and border edges are drawn outside of stroke geometry"},
      {LS_THICKNESS_RELATIVE,
       "RELATIVE",
       0,
       "Relative",
       "Silhouettes and border edges are shifted by a user-defined ratio"},
      {0, nullptr, 0, nullptr, nullptr},
  };
  static const EnumPropertyItem sort_key_items[] = {
      {LS_SORT_KEY_DISTANCE_FROM_CAMERA,
       "DISTANCE_FROM_CAMERA",
       0,
       "Distance from Camera",
       "Sort by distance from camera (closer lines lie on top of further lines)"},
      {LS_SORT_KEY_2D_LENGTH,
       "2D_LENGTH",
       0,
       "2D Length",
       "Sort by curvilinear 2D length (longer lines lie on top of shorter lines)"},
      {LS_SORT_KEY_PROJECTED_X,
       "PROJECTED_X",
       0,
       "Projected X",
       "Sort by the projected X value in the image coordinate system"},
      {LS_SORT_KEY_PROJECTED_Y,
       "PROJECTED_Y",
       0,
       "Projected Y",
       "Sort by the projected Y value in the image coordinate system"},
      {0, nullptr, 0, nullptr, nullptr},
  };
  static const EnumPropertyItem sort_order_items[] = {
      {0, "DEFAULT", 0, "Default", "Default order of the sort key"},
      {LS_REVERSE_ORDER, "REVERSE", 0, "Reverse", "Reverse order"},
      {0, nullptr, 0, nullptr, nullptr},
  };
  static const EnumPropertyItem integration_type_items[] = {
      {LS_INTEGRATION_MEAN,
       "MEAN",
       0,
       "Mean",
       "The value computed for the chain is the mean of the values obtained for chain vertices"},
      {LS_INTEGRATION_MIN,
       "MIN",
       0,
       "Min",
       "The value computed for the chain is the minimum of the values obtained for chain "
       "vertices"},
      {LS_INTEGRATION_MAX,
       "MAX",
       0,
       "Max",
       "The value computed for the chain is the maximum of the values obtained for chain "
       "vertices"},
      {LS_INTEGRATION_FIRST,
       "FIRST",
       0,
       "First",
       "The value computed for the chain is the value obtained for the first chain vertex"},
      {LS_INTEGRATION_LAST,
       "LAST",
       0,
       "Last",
       "The value computed for the chain is the value obtained for the last chain vertex"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna = rna::add_struct(brna, "FreestyleLineStyle", "ID");
  srna.label("Freestyle Line Style")
      .description("Freestyle line style, reusable by multiple line sets")
      .icon(ICON_LINE_DATA);

  rna_def_mtex_common(brna,
                      srna,
                      "rna_LineStyle_mtex_begin",
                      "rna_LineStyle_active_texture_get",
                      "rna_LineStyle_active_texture_set",
                      nullptr,
                      "LineStyleTextureSlot",
                      "LineStyleTextureSlots",
                      "rna_LineStyle_update",
                      "rna_LineStyle_update");

  srna.add_enum("panel")
      .sdna_bitflag("panel")
      .items(panel_items)
      .animatable(false)
      .label("Panel")
      .description("Select the property panel to be shown");

  srna.add_float_array("color", 3, PROP_COLOR)
      .sdna("r")
      .label("Color")
      .description("Base line color, possibly modified by line color modifiers")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("alpha", PROP_FACTOR)
      .sdna("alpha")
      .range(0.0f, 1.0f)
      .label("Alpha Transparency")
      .description("Base alpha transparency, possibly modified by alpha transparency modifiers")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("thickness")
      .sdna("thickness")
      .range(0.0f, 10000.0f)
      .label("Thickness")
      .description("Base line thickness, possibly modified by line thickness modifiers")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_enum("thickness_position")
      .sdna_bitflag("thickness_position")
      .items(thickness_position_items)
      .label("Thickness Position")
      .description(
          "Thickness position of silhouettes and border edges (applicable when "
          "plain chaining is used with the Same Object option)")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("thickness_ratio", PROP_FACTOR)
      .sdna("thickness_ratio")
      .range(0.0f, 1.0f)
      .label("Thickness Ratio")
      .description(
          "A number between 0 (inside) and 1 (outside) specifying the relative position of "
          "stroke thickness")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  prop = srna.add_collection("color_modifiers")
             .sdna("color_modifiers")
             .struct_type("LineStyleColorModifier")
             .label("Color Modifiers")
             .description("List of line color modifiers");
  rna_def_freestyle_color_modifiers(brna, prop);

  prop = srna.add_collection("alpha_modifiers")
             .sdna("alpha_modifiers")
             .struct_type("LineStyleAlphaModifier")
             .label("Alpha Modifiers")
             .description("List of alpha transparency modifiers");
  rna_def_freestyle_alpha_modifiers(brna, prop);

  prop = srna.add_collection("thickness_modifiers")
             .sdna("thickness_modifiers")
             .struct_type("LineStyleThicknessModifier")
             .label("Thickness Modifiers")
             .description("List of line thickness modifiers");
  rna_def_freestyle_thickness_modifiers(brna, prop);

  prop = srna.add_collection("geometry_modifiers")
             .sdna("geometry_modifiers")
             .struct_type("LineStyleGeometryModifier")
             .label("Geometry Modifiers")
             .description("List of stroke geometry modifiers");
  rna_def_freestyle_geometry_modifiers(brna, prop);

  srna.add_bool("use_chaining")
      .sdna_negative("flag", LS_NO_CHAINING)
      .label("Chaining")
      .description("Enable chaining of feature edges")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_enum("chaining")
      .sdna("chaining")
      .items(chaining_items)
      .label("Chaining Method")
      .description("Select the way how feature edges are jointed to form chains")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("rounds", PROP_UNSIGNED)
      .sdna("rounds")
      .range(1, 1000)
      .label("Rounds")
      .description("Number of rounds in a sketchy multiple touch")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("use_same_object")
      .sdna("flag", LS_SAME_OBJECT)
      .label("Same Object")
      .description("If true, only feature edges of the same object are joined")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("use_split_length")
      .sdna("flag", LS_SPLIT_LENGTH)
      .label("Use Split Length")
      .description("Enable chain splitting by curvilinear 2D length")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("split_length")
      .sdna("split_length")
      .range(0.0f, 10000.0f)
      .label("Split Length")
      .description("Curvilinear 2D length for chain splitting")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("use_angle_min")
      .sdna("flag", LS_MIN_2D_ANGLE)
      .label("Use Min 2D Angle")
      .description("Split chains at points with angles smaller than the minimum 2D angle")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("angle_min", PROP_ANGLE)
      .sdna("min_angle")
      .range(0.0f, DEG2RADF(180.0f))
      .label("Min 2D Angle")
      .description("Minimum 2D angle for splitting chains")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("use_angle_max")
      .sdna("flag", LS_MAX_2D_ANGLE)
      .label("Use Max 2D Angle")
      .description("Split chains at points with angles larger than the maximum 2D angle")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("angle_max", PROP_ANGLE)
      .sdna("max_angle")
      .range(0.0f, DEG2RADF(180.0f))
      .label("Max 2D Angle")
      .description("Maximum 2D angle for splitting chains")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("use_length_min")
      .sdna("flag", LS_MIN_2D_LENGTH)
      .label("Use Min 2D Length")
      .description("Enable the selection of chains by a minimum 2D length")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("length_min")
      .sdna("min_length")
      .range(0.0f, 10000.0f)
      .label("Min 2D Length")
      .description("Minimum curvilinear 2D length for the selection of chains")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("use_length_max")
      .sdna("flag", LS_MAX_2D_LENGTH)
      .label("Use Max 2D Length")
      .description("Enable the selection of chains by a maximum 2D length")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("length_max")
      .sdna("max_length")
      .range(0.0f, 10000.0f)
      .label("Max 2D Length")
      .description("Maximum curvilinear 2D length for the selection of chains")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("use_chain_count")
      .sdna("flag", LS_CHAIN_COUNT)
      .label("Use Chain Count")
      .description("Enable the selection of first N chains")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("chain_count", PROP_UNSIGNED)
      .sdna("chain_count")
      .label("Chain Count")
      .description("Chain count for the selection of first N chains")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("use_split_pattern")
      .sdna("flag", LS_SPLIT_PATTERN)
      .label("Use Split Pattern")
      .description("Enable chain splitting by dashed line patterns")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("split_dash1", PROP_UNSIGNED)
      .sdna("split_dash1")
      .range(0, USHRT_MAX)
      .label("Split Dash 1")
      .description("Length of the 1st dash for splitting")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("split_gap1", PROP_UNSIGNED)
      .sdna("split_gap1")
      .range(0, USHRT_MAX)
      .label("Split Gap 1")
      .description("Length of the 1st gap for splitting")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("split_dash2", PROP_UNSIGNED)
      .sdna("split_dash2")
      .range(0, USHRT_MAX)
      .label("Split Dash 2")
      .description("Length of the 2nd dash for splitting")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("split_gap2", PROP_UNSIGNED)
      .sdna("split_gap2")
      .range(0, USHRT_MAX)
      .label("Split Gap 2")
      .description("Length of the 2nd gap for splitting")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("split_dash3", PROP_UNSIGNED)
      .sdna("split_dash3")
      .range(0, USHRT_MAX)
      .label("Split Dash 3")
      .description("Length of the 3rd dash for splitting")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("split_gap3", PROP_UNSIGNED)
      .sdna("split_gap3")
      .range(0, USHRT_MAX)
      .label("Split Gap 3")
      .description("Length of the 3rd gap for splitting")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("material_boundary")
      .sdna("flag", LS_MATERIAL_BOUNDARY)
      .label("Material Boundary")
      .description("If true, chains of feature edges are split at material boundaries")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("use_sorting")
      .sdna_negative("flag", LS_NO_SORTING)
      .label("Sorting")
      .description("Arrange the stacking order of strokes")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_enum("sort_key")
      .sdna("sort_key")
      .items(sort_key_items)
      .label("Sort Key")
      .description("Select the sort key to determine the stacking order of chains")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_enum("sort_order")
      .sdna_bitflag("flag")
      .items(sort_order_items)
      .label("Sort Order")
      .description("Select the sort order")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_enum("integration_type")
      .sdna("integration_type")
      .items(integration_type_items)
      .label("Integration Type")
      .description("Select the way how the sort key is computed for each chain")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("use_dashed_line")
      .sdna("flag", LS_DASHED_LINE)
      .label("Dashed Line")
      .description("Enable or disable dashed line")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_enum("caps")
      .sdna_bitflag("caps")
      .items(cap_items)
      .label("Caps")
      .description("Select the shape of both ends of strokes")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("dash1", PROP_UNSIGNED)
      .sdna("dash1")
      .range(0, USHRT_MAX)
      .label("Dash 1")
      .description("Length of the 1st dash for dashed lines")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("gap1", PROP_UNSIGNED)
      .sdna("gap1")
      .range(0, USHRT_MAX)
      .label("Gap 1")
      .description("Length of the 1st gap for dashed lines")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("dash2", PROP_UNSIGNED)
      .sdna("dash2")
      .range(0, USHRT_MAX)
      .label("Dash 2")
      .description("Length of the 2nd dash for dashed lines")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("gap2", PROP_UNSIGNED)
      .sdna("gap2")
      .range(0, USHRT_MAX)
      .label("Gap 2")
      .description("Length of the 2nd gap for dashed lines")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("dash3", PROP_UNSIGNED)
      .sdna("dash3")
      .range(0, USHRT_MAX)
      .label("Dash 3")
      .description("Length of the 3rd dash for dashed lines")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_int("gap3", PROP_UNSIGNED)
      .sdna("gap3")
      .range(0, USHRT_MAX)
      .label("Gap 3")
      .description("Length of the 3rd gap for dashed lines")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_bool("use_texture")
      .sdna("flag", LS_TEXTURE)
      .label("Use Textures")
      .description("Enable or disable textured strokes")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  srna.add_float("texture_spacing", PROP_FACTOR)
      .sdna("texstep")
      .range(0.01f, 100.0f)
      .label("Texture Spacing")
      .description("Spacing for textures along stroke length")
      .update(NC_LINESTYLE, "rna_LineStyle_update");

  /* anim */
  rna_def_animdata_common(srna);

  /* nodes */
  srna.add_pointer("node_tree")
      .sdna("nodetree")
      .no_ownership(false)
      .overridable_library()
      .label("Node Tree")
      .description("Node tree for node-based shaders");

  srna.add_bool("use_nodes")
      .sdna("use_nodes", 1)
      .animatable(false)
      .context_update()
      .label("Use Nodes")
      .description("Use shader nodes for the line style")
      .update(NC_LINESTYLE, "rna_LineStyle_use_nodes_update");
}

void RNA_def_linestyle(BlenderRNA *brna)
{
  rna_def_linestyle_modifiers(brna);
  rna_def_linestyle(brna);
  rna_def_linestyle_mtex(brna);
}

}  // namespace blender

#endif
