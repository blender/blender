/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "BKE_modifier.hh"

#include "BLI_string_utf8_symbols.hh"

#include "BLT_translation.hh"

#include "DNA_dynamicpaint_types.h"
#include "DNA_modifier_types.h"
#include "DNA_scene_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "WM_types.hh"

namespace blender {

const EnumPropertyItem rna_enum_prop_dynamicpaint_type_items[] = {
    {MOD_DYNAMICPAINT_TYPE_CANVAS, "CANVAS", 0, "Canvas", ""},
    {MOD_DYNAMICPAINT_TYPE_BRUSH, "BRUSH", 0, "Brush", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

}

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "BLI_listbase.hh"
#  include "BLI_string.hh"

#  include "BKE_context.hh"
#  include "BKE_dynamicpaint.h"
#  include "BKE_particle.h"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

namespace blender {

static std::optional<std::string> rna_DynamicPaintCanvasSettings_path(const PointerRNA *ptr)
{
  const DynamicPaintCanvasSettings *settings = static_cast<DynamicPaintCanvasSettings *>(
      ptr->data);
  const ModifierData *md = reinterpret_cast<ModifierData *>(settings->pmd);
  char name_esc[sizeof(md->name) * 2];

  BLI_str_escape(name_esc, md->name);
  return fmt::format("modifiers[\"{}\"].canvas_settings", name_esc);
}

static std::optional<std::string> rna_DynamicPaintBrushSettings_path(const PointerRNA *ptr)
{
  const DynamicPaintBrushSettings *settings = static_cast<DynamicPaintBrushSettings *>(ptr->data);
  const ModifierData *md = reinterpret_cast<ModifierData *>(settings->pmd);
  char name_esc[sizeof(md->name) * 2];

  BLI_str_escape(name_esc, md->name);
  return fmt::format("modifiers[\"{}\"].brush_settings", name_esc);
}

static std::optional<std::string> rna_DynamicPaintSurface_path(const PointerRNA *ptr)
{
  const DynamicPaintSurface *surface = static_cast<DynamicPaintSurface *>(ptr->data);
  const ModifierData *md = reinterpret_cast<ModifierData *>(surface->canvas->pmd);
  char name_esc[sizeof(md->name) * 2];
  char name_esc_surface[sizeof(surface->name) * 2];

  BLI_str_escape(name_esc, md->name);
  BLI_str_escape(name_esc_surface, surface->name);
  return fmt::format(
      "modifiers[\"{}\"].canvas_settings.canvas_surfaces[\"{}\"]", name_esc, name_esc_surface);
}

/*
 * Surfaces
 */

static void rna_DynamicPaint_redoModifier(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
}

static void rna_DynamicPaintSurfaces_updateFrames(Main * /*bmain*/,
                                                  Scene * /*scene*/,
                                                  PointerRNA *ptr)
{
  dynamicPaint_cacheUpdateFrames(static_cast<DynamicPaintSurface *>(ptr->data));
}

static void rna_DynamicPaintSurface_reset(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  dynamicPaint_resetSurface(scene, static_cast<DynamicPaintSurface *>(ptr->data));
  rna_DynamicPaint_redoModifier(bmain, scene, ptr);
}

static void rna_DynamicPaintSurface_initialcolortype(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  DynamicPaintSurface *surface = static_cast<DynamicPaintSurface *>(ptr->data);

  surface->init_layername[0] = '\0';
  dynamicPaint_clearSurface(scene, surface);
  rna_DynamicPaint_redoModifier(bmain, scene, ptr);
}

static void rna_DynamicPaintSurface_uniqueName(Main * /*bmain*/,
                                               Scene * /*scene*/,
                                               PointerRNA *ptr)
{
  dynamicPaintSurface_setUniqueName(static_cast<DynamicPaintSurface *>(ptr->data),
                                    (static_cast<DynamicPaintSurface *>(ptr->data))->name);
}

static void rna_DynamicPaintSurface_changeType(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  dynamicPaintSurface_updateType(static_cast<DynamicPaintSurface *>(ptr->data));
  dynamicPaint_resetSurface(scene, static_cast<DynamicPaintSurface *>(ptr->data));
  rna_DynamicPaintSurface_reset(bmain, scene, ptr);
}

static void rna_DynamicPaintSurfaces_changeFormat(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  DynamicPaintSurface *surface = static_cast<DynamicPaintSurface *>(ptr->data);

  /* Only #MOD_DPAINT_SURFACE_F_VERTEX supports #MOD_DPAINT_SURFACE_T_WEIGHT. */
  if (surface->format == MOD_DPAINT_SURFACE_F_IMAGESEQ &&
      surface->type == MOD_DPAINT_SURFACE_T_WEIGHT)
  {
    surface->type = MOD_DPAINT_SURFACE_T_PAINT;
  }

  dynamicPaintSurface_updateType(static_cast<DynamicPaintSurface *>(ptr->data));
  rna_DynamicPaintSurface_reset(bmain, scene, ptr);
}

static void rna_DynamicPaint_reset_dependency(Main *bmain, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  DEG_relations_tag_update(bmain);
}

static void rna_DynamicPaintSurface_reset_dependency(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_DynamicPaintSurface_reset(bmain, scene, ptr);
  rna_DynamicPaint_reset_dependency(bmain, scene, ptr);
}

static PointerRNA rna_PaintSurface_active_get(PointerRNA *ptr)
{
  DynamicPaintCanvasSettings *canvas = static_cast<DynamicPaintCanvasSettings *>(ptr->data);
  DynamicPaintSurface *surface = canvas->surfaces.first();
  int id = 0;

  for (; surface; surface = surface->next) {
    if (id == canvas->active_sur) {
      return RNA_pointer_create_with_parent(*ptr, RNA_DynamicPaintSurface, surface);
    }
    id++;
  }
  return {};
}

static void rna_DynamicPaint_surfaces_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  DynamicPaintCanvasSettings *canvas = static_cast<DynamicPaintCanvasSettings *>(ptr->data);
#  if 0
  rna_iterator_array_begin(
      iter, ptr,(void *)canvas->surfaces, sizeof(PaintSurface), canvas->totsur, 0, 0);
#  endif
  rna_iterator_listbase_begin(iter, ptr, &canvas->surfaces, nullptr);
}

static int rna_Surface_active_point_index_get(PointerRNA *ptr)
{
  DynamicPaintCanvasSettings *canvas = static_cast<DynamicPaintCanvasSettings *>(ptr->data);
  return canvas->active_sur;
}

static void rna_Surface_active_point_index_set(PointerRNA *ptr, int value)
{
  DynamicPaintCanvasSettings *canvas = static_cast<DynamicPaintCanvasSettings *>(ptr->data);
  canvas->active_sur = value;
}

static void rna_Surface_active_point_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  DynamicPaintCanvasSettings *canvas = static_cast<DynamicPaintCanvasSettings *>(ptr->data);

  *min = 0;
  *max = canvas->surfaces.count() - 1;
}

/* uvlayer */
static void rna_DynamicPaint_uvlayer_set(PointerRNA *ptr, const char *value)
{
  DynamicPaintCanvasSettings *canvas = (static_cast<DynamicPaintSurface *>(ptr->data))->canvas;
  DynamicPaintSurface *surface = canvas->surfaces.first();
  int id = 0;

  for (; surface; surface = surface->next) {
    if (id == canvas->active_sur) {
      rna_object_uvlayer_name_set(ptr, value, surface->uvlayer_name);
      return;
    }
    id++;
  }
}

/* is point cache used */
static bool rna_DynamicPaint_is_cache_user_get(PointerRNA *ptr)
{
  DynamicPaintSurface *surface = static_cast<DynamicPaintSurface *>(ptr->data);

  return (surface->format != MOD_DPAINT_SURFACE_F_IMAGESEQ) ? true : false;
}

/* Does output layer exist. */
static bool rna_DynamicPaint_is_output_exists(DynamicPaintSurface *surface, Object *ob, int index)
{
  return dynamicPaint_outputLayerExists(surface, ob, index);
}

static const EnumPropertyItem *rna_DynamicPaint_surface_type_itemf(bContext * /*C*/,
                                                                   PointerRNA *ptr,
                                                                   PropertyRNA * /*prop*/,
                                                                   bool *r_free)
{
  DynamicPaintSurface *surface = static_cast<DynamicPaintSurface *>(ptr->data);

  EnumPropertyItem *item = nullptr;
  EnumPropertyItem tmp = {0, "", 0, "", ""};
  int totitem = 0;

  /* Paint type - available for all formats */
  tmp.value = MOD_DPAINT_SURFACE_T_PAINT;
  tmp.identifier = "PAINT";
  tmp.name = "Paint";
  tmp.icon = ICON_TPAINT_HLT;
  RNA_enum_item_add(&item, &totitem, &tmp);

  /* Displace */
  if (ELEM(surface->format, MOD_DPAINT_SURFACE_F_VERTEX, MOD_DPAINT_SURFACE_F_IMAGESEQ)) {
    tmp.value = MOD_DPAINT_SURFACE_T_DISPLACE;
    tmp.identifier = "DISPLACE";
    tmp.name = "Displace";
    tmp.icon = ICON_MOD_DISPLACE;
    RNA_enum_item_add(&item, &totitem, &tmp);
  }

  /* Weight */
  if (surface->format == MOD_DPAINT_SURFACE_F_VERTEX) {
    tmp.value = MOD_DPAINT_SURFACE_T_WEIGHT;
    tmp.identifier = "WEIGHT";
    tmp.name = "Weight";
    tmp.icon = ICON_MOD_VERTEX_WEIGHT;
    RNA_enum_item_add(&item, &totitem, &tmp);
  }

  /* Height waves */
  {
    tmp.value = MOD_DPAINT_SURFACE_T_WAVE;
    tmp.identifier = "WAVE";
    tmp.name = "Waves";
    tmp.icon = ICON_MOD_WAVE;
    RNA_enum_item_add(&item, &totitem, &tmp);
  }

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

}  // namespace blender

#else

namespace blender {

/* canvas.canvas_surfaces */
static void rna_def_canvas_surfaces(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("DynamicPaintSurfaces");
  rna::StructBuilder srna = rna::add_struct(brna, "DynamicPaintSurfaces");
  srna.sdna("DynamicPaintCanvasSettings")
      .label("Canvas Surfaces")
      .description("Collection of Dynamic Paint Canvas surfaces");

  srna.add_int("active_index", PROP_UNSIGNED)
      .animatable(false)
      .funcs("rna_Surface_active_point_index_get",
             "rna_Surface_active_point_index_set",
             "rna_Surface_active_point_range")
      .label("Active Point Cache Index");

  srna.add_pointer("active")
      .struct_type("DynamicPaintSurface")
      .funcs("rna_PaintSurface_active_get")
      .label("Active Surface")
      .description("Active Dynamic Paint surface being displayed")
      .update(NC_OBJECT | ND_DRAW);
}

static void rna_def_canvas_surface(BlenderRNA *brna)
{
  /* Surface format */
  static const EnumPropertyItem prop_dynamicpaint_surface_format[] = {
      // {MOD_DPAINT_SURFACE_F_PTEX, "PTEX", ICON_TEXTURE_SHADED, "Ptex", ""},
      {MOD_DPAINT_SURFACE_F_VERTEX, "VERTEX", ICON_OUTLINER_DATA_MESH, "Vertex", ""},
      {MOD_DPAINT_SURFACE_F_IMAGESEQ, "IMAGE", ICON_FILE_IMAGE, "Image Sequence", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* Surface type - generated dynamically based on surface format */
  static const EnumPropertyItem prop_dynamicpaint_surface_type[] = {
      {MOD_DPAINT_SURFACE_T_PAINT, "PAINT", 0, "Paint", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* Initial color setting */
  static const EnumPropertyItem prop_dynamicpaint_init_color_type[] = {
      {MOD_DPAINT_INITIAL_NONE, "NONE", 0, "None", ""},
      {MOD_DPAINT_INITIAL_COLOR, "COLOR", ICON_COLOR, "Color", ""},
      {MOD_DPAINT_INITIAL_TEXTURE, "TEXTURE", ICON_TEXTURE, "UV Texture", ""},
      {MOD_DPAINT_INITIAL_VERTEXCOLOR, "VERTEX_COLOR", ICON_GROUP_VCOL, "Vertex Color", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* Effect type
   * Only used by UI to view per effect settings. */
  static const EnumPropertyItem prop_dynamicpaint_effecttype[] = {
      {1, "SPREAD", 0, "Spread", ""},
      {2, "DRIP", 0, "Drip", ""},
      {3, "SHRINK", 0, "Shrink", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* Displace-map file format. */
  static const EnumPropertyItem prop_dynamicpaint_image_fileformat[] = {
      {MOD_DPAINT_IMGFORMAT_PNG, "PNG", 0, "PNG", ""},
      {MOD_DPAINT_IMGFORMAT_OPENEXR, "OPENEXR", 0, "OpenEXR", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* Displace-map type. */
  static const EnumPropertyItem prop_dynamicpaint_displace_type[] = {
      {MOD_DPAINT_DISP_DISPLACE, "DISPLACE", 0, "Displacement", ""},
      {MOD_DPAINT_DISP_DEPTH, "DEPTH", 0, "Depth", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* Surface */
  rna::StructBuilder srna = rna::add_struct(brna, "DynamicPaintSurface");
  srna.sdna("DynamicPaintSurface")
      .label("Paint Surface")
      .description("A canvas surface layer")
      .path_func("rna_DynamicPaintSurface_path");

  srna.add_enum("surface_format")
      .animatable(false)
      .sdna("format")
      .items(prop_dynamicpaint_surface_format)
      .label("Format")
      .description("Surface Format")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaintSurfaces_changeFormat");

  srna.add_enum("surface_type")
      .animatable(false)
      .sdna("type")
      .items(prop_dynamicpaint_surface_type)
      .funcs(nullptr, nullptr, "rna_DynamicPaint_surface_type_itemf")
      .label("Surface Type")
      .description("Surface Type")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaintSurface_changeType");

  srna.add_bool("is_active")
      .sdna("flags", MOD_DPAINT_ACTIVE)
      .label("Is Active")
      .description("Toggle whether surface is processed or ignored")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_string("name")
      .label("Name")
      .description("Surface name")
      .update(NC_OBJECT, "rna_DynamicPaintSurface_uniqueName")
      .name_property();

  srna.add_pointer("brush_collection")
      .struct_type("Collection")
      .sdna("brush_group")
      .editable()
      .label("Brush Collection")
      .description("Only use brush objects from this collection")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaintSurface_reset_dependency");

  /*
   *   Paint, wet and displace
   */

  srna.add_bool("use_dissolve")
      .sdna("flags", MOD_DPAINT_DISSOLVE)
      .label("Dissolve")
      .description("Enable to make surface changes disappear over time")
      .translation_context(BLT_I18NCONTEXT_ID_SIMULATION);

  srna.add_int("dissolve_speed", PROP_TIME)
      .sdna("diss_speed")
      .range(1.0, 10000.0)
      .step(5)
      .label("Dissolve Time")
      .description("Approximately in how many frames should dissolve happen");

  srna.add_bool("use_drying")
      .sdna("flags", MOD_DPAINT_USE_DRYING)
      .label("Dry")
      .description("Enable to make surface wetness dry over time");

  srna.add_int("dry_speed", PROP_TIME)
      .range(1.0, 10000.0)
      .step(5)
      .label("Dry Time")
      .description("Approximately in how many frames should drying happen");

  /*
   *   Simulation settings
   */
  srna.add_int("image_resolution")
      .animatable(false)
      .range(16.0, 4096.0)
      .label("Resolution")
      .description("Output image resolution");

  srna.add_string("uv_layer")
      .sdna("uvlayer_name")
      .label("UV Map")
      .description("UV map name")
      .funcs(nullptr, nullptr, "rna_DynamicPaint_uvlayer_set");

  srna.add_int("frame_start")
      .sdna("start_frame")
      .animatable(false)
      .range(1.0, MAXFRAMEF)
      .soft_range(1.0, 9999)
      .label("Start Frame")
      .description("Simulation start frame")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaintSurfaces_updateFrames");

  srna.add_int("frame_end")
      .sdna("end_frame")
      .animatable(false)
      .range(1.0, MAXFRAMEF)
      .soft_range(1.0, 9999.0)
      .label("End Frame")
      .description("Simulation end frame")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaintSurfaces_updateFrames");

  srna.add_int("frame_substeps")
      .sdna("substeps")
      .range(0.0, 20.0)
      .soft_range(0.0, 10)
      .label("Sub-Steps")
      .description("Do extra frames between scene frames to ensure smooth motion");

  srna.add_bool("use_antialiasing")
      .animatable(false)
      .sdna("flags", MOD_DPAINT_ANTIALIAS)
      .label("Anti-Aliasing")
      .description("Use 5" BLI_STR_UTF8_MULTIPLICATION_SIGN " multisampling to smooth paint edges")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaintSurface_reset");

  srna.add_float("brush_influence_scale", PROP_FACTOR)
      .sdna("influence_scale")
      .range(0.0, 1.0)
      .step(1)
      .precision(2)
      .label("Influence Scale")
      .description("Adjust influence brush objects have on this surface")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_float("brush_radius_scale", PROP_FACTOR)
      .sdna("radius_scale")
      .range(0.0, 10.0)
      .soft_range(0.0, 1.0)
      .step(1)
      .precision(2)
      .label("Radius Scale")
      .description("Adjust radius of proximity brushes or particles for this surface")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  /*
   * Initial Color
   */

  srna.add_enum("init_color_type")
      .animatable(false)
      .items(prop_dynamicpaint_init_color_type)
      .label("Initial Color")
      .update(NC_MATERIAL | ND_SHADING_DRAW | ND_MODIFIER,
              "rna_DynamicPaintSurface_initialcolortype");

  srna.add_float_array("init_color", 4, PROP_COLOR_GAMMA)
      .animatable(false)
      .label("Color")
      .description("Initial color of the surface")
      .update(NC_MATERIAL | ND_SHADING_DRAW | ND_MODIFIER, "rna_DynamicPaintSurface_reset");

  srna.add_pointer("init_texture")
      .editable()
      .label("Texture")
      .update(NC_MATERIAL | ND_SHADING_DRAW | ND_MODIFIER, "rna_DynamicPaintSurface_reset");

  srna.add_string("init_layername")
      .label("Data Layer")
      .update(NC_MATERIAL | ND_SHADING_DRAW | ND_MODIFIER, "rna_DynamicPaintSurface_reset");

  /*
   * Effect Settings
   */
  srna.add_enum("effect_ui")
      .animatable(false)
      .items(prop_dynamicpaint_effecttype)
      .label("Effect Type");

  srna.add_bool("use_dry_log")
      .sdna("flags", MOD_DPAINT_DRY_LOG)
      .label("Slow")
      .description("Use logarithmic drying (makes high values to dry faster than low values)");

  srna.add_bool("use_dissolve_log")
      .sdna("flags", MOD_DPAINT_DISSOLVE_LOG)
      .label("Slow")
      .description("Use logarithmic dissolve (makes high values to fade faster than low values)");

  srna.add_bool("use_spread")
      .animatable(false)
      .sdna("effect", MOD_DPAINT_EFFECT_DO_SPREAD)
      .label("Use Spread")
      .description("Process spread effect (spread wet paint around surface)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaintSurface_reset");

  srna.add_float("spread_speed")
      .sdna("spread_speed")
      .range(0.001, 10.0)
      .soft_range(0.01, 5.0)
      .step(1)
      .precision(2)
      .label("Spread Speed")
      .description("How fast spread effect moves on the canvas surface");

  srna.add_float("color_dry_threshold", PROP_FACTOR)
      .sdna("color_dry_threshold")
      .range(0.0, 1.0)
      .step(1)
      .precision(2)
      .label("Color Dry")
      .description("The wetness level when colors start to shift to the background");

  srna.add_float("color_spread_speed")
      .sdna("color_spread_speed")
      .range(0.0, 2.0)
      .step(1)
      .precision(2)
      .label("Color Spread")
      .description("How fast colors get mixed within wet paint");

  srna.add_bool("use_drip")
      .animatable(false)
      .sdna("effect", MOD_DPAINT_EFFECT_DO_DRIP)
      .label("Use Drip")
      .description("Process drip effect (drip wet paint to gravity direction)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaintSurface_reset");

  srna.add_bool("use_shrink")
      .animatable(false)
      .sdna("effect", MOD_DPAINT_EFFECT_DO_SHRINK)
      .label("Use Shrink")
      .description("Process shrink effect (shrink paint areas)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaintSurface_reset");

  srna.add_float("shrink_speed")
      .sdna("shrink_speed")
      .range(0.001, 10.0)
      .soft_range(0.01, 5.0)
      .step(1)
      .precision(2)
      .label("Shrink Speed")
      .description("How fast shrink effect moves on the canvas surface");

  srna.add_pointer("effector_weights")
      .struct_type("EffectorWeights")
      .editable(false)
      .overridable_library()
      .label("Effector Weights");

  srna.add_float("drip_velocity")
      .sdna("drip_vel")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Velocity")
      .description("How much surface velocity affects dripping");

  srna.add_float("drip_acceleration")
      .sdna("drip_acc")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Acceleration")
      .description("How much surface acceleration affects dripping");

  /*
   *   Output settings
   */
  srna.add_bool("use_premultiply")
      .animatable(false)
      .sdna("flags", MOD_DPAINT_MULALPHA)
      .label("Premultiply Alpha")
      .description("Multiply color by alpha (recommended for Blender input)");

  srna.add_string("image_output_path", PROP_DIRPATH)
      .sdna("image_output_path")
      .path_supports_blend_relative()
      .label("Output Path")
      .description("Directory to save the textures");

  /* output for primary surface data */
  srna.add_string("output_name_a")
      .sdna("output_name")
      .label("Output Name")
      .description("Name used to save output from this surface");

  srna.add_bool("use_output_a")
      .sdna("flags", MOD_DPAINT_OUT1)
      .label("Use Output")
      .description("Save this output layer");

  /* Output for secondary surface data. */
  srna.add_string("output_name_b")
      .sdna("output_name2")
      .label("Output Name")
      .description("Name used to save output from this surface");

  srna.add_bool("use_output_b")
      .sdna("flags", MOD_DPAINT_OUT2)
      .label("Use Output")
      .description("Save this output layer");

  /* to check if output name exists */
  rna::FunctionBuilder func = srna.add_function("output_exists",
                                                "rna_DynamicPaint_is_output_exists");
  func.description("Checks if surface output layer of given name exists");
  func.add_pointer("object").struct_type("Object").label("").never_null().required();
  func.add_int("index").label("Index").range(0, 1).required();
  /* return type */
  func.add_bool("exists").label("").function_return();

  srna.add_float("depth_clamp")
      .animatable(false)
      .range(0.00, 50.0)
      .soft_range(0.00, 5.0)
      .step(1)
      .precision(2)
      .label("Max Displace")
      .description("Maximum level of depth intersection in object space (use 0.0 to disable)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_float("displace_factor")
      .sdna("disp_factor")
      .animatable(false)
      .range(-50.0, 50.0)
      .soft_range(-5.0, 5.0)
      .step(1)
      .precision(2)
      .label("Displace Factor")
      .description("Strength of displace when applied to the mesh")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_enum("image_fileformat")
      .animatable(false)
      .items(prop_dynamicpaint_image_fileformat)
      .label("File Format");

  srna.add_enum("displace_type")
      .sdna("disp_type")
      .animatable(false)
      .items(prop_dynamicpaint_displace_type)
      .label("Data Type");

  srna.add_bool("use_incremental_displace")
      .animatable(false)
      .sdna("flags", MOD_DPAINT_DISP_INCREMENTAL)
      .label("Incremental")
      .description("New displace is added cumulatively on top of existing")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaintSurface_reset");

  /* wave simulator settings */
  srna.add_float("wave_damping")
      .range(0.0, 1.0)
      .soft_range(0.01, 1.0)
      .step(1)
      .precision(2)
      .label("Damping")
      .description("Wave damping factor");

  srna.add_float("wave_speed")
      .range(0.01, 5.0)
      .soft_range(0.20, 4.0)
      .step(1)
      .precision(2)
      .label("Speed")
      .description("Wave propagation speed");

  srna.add_float("wave_timescale")
      .range(0.01, 3.0)
      .soft_range(0.01, 1.5)
      .step(1)
      .precision(2)
      .label("Timescale")
      .description("Wave time scaling factor");

  srna.add_float("wave_spring")
      .range(0.0, 1.0)
      .soft_range(0.01, 1.0)
      .step(1)
      .precision(2)
      .label("Spring")
      .description("Spring force that pulls water level back to zero");

  srna.add_float("wave_smoothness")
      .range(0.0, 10.0)
      .soft_range(0.1, 5.0)
      .step(1)
      .precision(2)
      .label("Smoothness")
      .description(
          "Limit maximum steepness of wave slope between simulation points "
          "(use higher values for smoother waves at expense of reduced detail)");

  srna.add_bool("use_wave_open_border")
      .sdna("flags", MOD_DPAINT_WAVE_OPEN_BORDERS)
      .label("Open Borders")
      .description("Pass waves through mesh edges");

  /* cache */
  srna.add_pointer("point_cache")
      .never_null()
      .sdna("pointcache")
      .struct_type("PointCache")
      .label("Point Cache");

  /* is cache used */
  srna.add_bool("is_cache_user")
      .funcs("rna_DynamicPaint_is_cache_user_get")
      .label("Use Cache")
      .animatable(false)
      .editable(false);
}

static void rna_def_dynamic_paint_canvas_settings(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "DynamicPaintCanvasSettings");
  srna.label("Canvas Settings")
      .description("Dynamic Paint canvas settings")
      .sdna("DynamicPaintCanvasSettings")
      .path_func("rna_DynamicPaintCanvasSettings_path");

  /*
   * Surface Slots
   */
  prop = srna.add_collection("canvas_surfaces")
             .funcs("rna_DynamicPaint_surfaces_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_iterator_listbase_get")
             .struct_type("DynamicPaintSurface")
             .label("Paint Surface List")
             .description("Paint surface list");
  rna_def_canvas_surfaces(brna, prop);
}

static void rna_def_dynamic_paint_brush_settings(BlenderRNA *brna)
{
  /* paint collision type */
  static const EnumPropertyItem prop_dynamicpaint_collisiontype[] = {
      {MOD_DPAINT_COL_PSYS, "PARTICLE_SYSTEM", ICON_PARTICLES, "Particle System", ""},
      {MOD_DPAINT_COL_POINT, "POINT", ICON_EMPTY_AXIS, "Object Center", ""},
      {MOD_DPAINT_COL_DIST, "DISTANCE", ICON_DRIVER_DISTANCE, "Proximity", ""},
      {MOD_DPAINT_COL_VOLDIST, "VOLUME_DISTANCE", ICON_META_CUBE, "Mesh Volume + Proximity", ""},
      {MOD_DPAINT_COL_VOLUME, "VOLUME", ICON_MESH_CUBE, "Mesh Volume", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_dynamicpaint_prox_falloff[] = {
      {MOD_DPAINT_PRFALL_SMOOTH, "SMOOTH", ICON_SPHERECURVE, "Smooth", ""},
      {MOD_DPAINT_PRFALL_CONSTANT, "CONSTANT", ICON_NOCURVE, "Constant", ""},
      {MOD_DPAINT_PRFALL_RAMP, "RAMP", ICON_COLOR, "Color Ramp", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_dynamicpaint_brush_wave_type[] = {
      {MOD_DPAINT_WAVEB_CHANGE, "CHANGE", 0, "Depth Change", ""},
      {MOD_DPAINT_WAVEB_DEPTH, "DEPTH", 0, "Obstacle", ""},
      {MOD_DPAINT_WAVEB_FORCE, "FORCE", 0, "Force", ""},
      {MOD_DPAINT_WAVEB_REFLECT, "REFLECT", 0, "Reflect Only", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_dynamicpaint_brush_ray_dir[] = {
      {MOD_DPAINT_RAY_CANVAS, "CANVAS", 0, "Canvas Normal", ""},
      {MOD_DPAINT_RAY_BRUSH_AVG, "BRUSH", 0, "Brush Normal", ""},
      {MOD_DPAINT_RAY_ZPLUS, "Z_AXIS", 0, "Z-Axis", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "DynamicPaintBrushSettings");
  srna.label("Brush Settings")
      .description("Brush settings")
      .sdna("DynamicPaintBrushSettings")
      .path_func("rna_DynamicPaintBrushSettings_path");

  /*
   *   Paint
   */
  srna.add_float_array("paint_color", 3, PROP_COLOR_GAMMA)
      .sdna("r")
      .label("Paint Color")
      .description("Color of the paint")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_float("paint_alpha")
      .sdna("alpha")
      .range(0.0, 1.0)
      .step(5)
      .precision(2)
      .label("Paint Alpha")
      .description("Paint alpha")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_bool("use_absolute_alpha")
      .sdna("flags", MOD_DPAINT_ABS_ALPHA)
      .label("Absolute Alpha")
      .description("Only increase alpha value if paint alpha is higher than existing");

  srna.add_float("paint_wetness")
      .sdna("wetness")
      .range(0.0, 1.0)
      .step(5)
      .precision(2)
      .label("Paint Wetness")
      .description("Paint wetness, visible in wetmap (some effects only affect wet paint)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_bool("use_paint_erase")
      .sdna("flags", MOD_DPAINT_ERASE)
      .label("Erase Paint")
      .description("Erase / remove paint instead of adding it")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_enum("wave_type")
      .animatable(false)
      .items(prop_dynamicpaint_brush_wave_type)
      .label("Wave Type")
      .translation_context(BLT_I18NCONTEXT_ID_SIMULATION);

  srna.add_float("wave_factor")
      .range(-2.0, 2.0)
      .soft_range(-1.0, 1.0)
      .step(5)
      .precision(2)
      .label("Factor")
      .description("Multiplier for wave influence of this brush");

  srna.add_float("wave_clamp")
      .range(0.00, 50.0)
      .soft_range(0.00, 5.0)
      .step(1)
      .precision(2)
      .label("Clamp Waves")
      .description(
          "Maximum level of surface intersection used to influence waves (use 0.0 to disable)");

  srna.add_bool("use_smudge")
      .sdna("flags", MOD_DPAINT_DO_SMUDGE)
      .label("Do Smudge")
      .description("Make this brush to smudge existing paint as it moves");

  srna.add_float("smudge_strength")
      .range(0.0, 1.0)
      .step(5)
      .precision(2)
      .label("Smudge Strength")
      .description("Smudge effect strength");

  srna.add_float("velocity_max")
      .sdna("max_velocity")
      .range(0.0001, 10.0)
      .soft_range(0.1, 2.0)
      .step(5)
      .precision(2)
      .label("Max Velocity")
      .description("Velocity considered as maximum influence (Blender units per frame)");

  srna.add_bool("use_velocity_alpha")
      .sdna("flags", MOD_DPAINT_VELOCITY_ALPHA)
      .label("Multiply Alpha")
      .description("Multiply brush influence by velocity color ramp alpha")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_bool("use_velocity_depth")
      .sdna("flags", MOD_DPAINT_VELOCITY_DEPTH)
      .label("Multiply Depth")
      .description("Multiply brush intersection depth (displace, waves) by velocity ramp alpha")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_bool("use_velocity_color")
      .sdna("flags", MOD_DPAINT_VELOCITY_COLOR)
      .label("Replace Color")
      .description("Replace brush color by velocity color ramp")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  /*
   *   Paint Area / Collision
   */
  srna.add_enum("paint_source")
      .animatable(false)
      .sdna("collision")
      .items(prop_dynamicpaint_collisiontype)
      .label("Paint Source")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_float("paint_distance")
      .sdna("paint_distance")
      .range(0.0, 500.0)
      .label("Proximity Distance")
      .description("Maximum distance from brush to mesh surface to affect paint")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_bool("use_proximity_ramp_alpha")
      .sdna("flags", MOD_DPAINT_RAMP_ALPHA)
      .label("Only Use Alpha")
      .description("Only read color ramp alpha")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_enum("proximity_falloff")
      .animatable(false)
      .sdna("proximity_falloff")
      .items(prop_dynamicpaint_prox_falloff)
      .label("Falloff")
      .description("Proximity falloff type")
      .translation_context(BLT_I18NCONTEXT_ID_BRUSH)
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_bool("use_proximity_project")
      .sdna("flags", MOD_DPAINT_PROX_PROJECT)
      .label("Project")
      .description("Brush is projected to canvas from defined direction within brush proximity")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_enum("ray_direction")
      .sdna("ray_dir")
      .items(prop_dynamicpaint_brush_ray_dir)
      .label("Ray Direction")
      .description(
          "Ray direction to use for projection (if brush object is located in that direction "
          "it's painted)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_bool("invert_proximity")
      .sdna("flags", MOD_DPAINT_INVERSE_PROX)
      .label("Inner Proximity")
      .description("Proximity falloff is applied inside the volume")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_bool("use_negative_volume")
      .sdna("flags", MOD_DPAINT_NEGATE_VOLUME)
      .label("Negate Volume")
      .description("Negate influence inside the volume")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  /*
   *   Particle
   */
  srna.add_pointer("particle_system")
      .sdna("psys")
      .struct_type("ParticleSystem")
      .editable()
      .label("Particle Systems")
      .description("The particle system to paint with")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_reset_dependency");

  srna.add_bool("use_particle_radius")
      .sdna("flags", MOD_DPAINT_PART_RAD)
      .label("Use Particle Radius")
      .description("Use radius from particle settings")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_float("solid_radius")
      .sdna("particle_radius")
      .range(0.01, 10.0)
      .soft_range(0.01, 2.0)
      .step(5)
      .label("Solid Radius")
      .description("Radius that will be painted solid")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_float("smooth_radius")
      .sdna("particle_smooth")
      .range(0.0, 10.0)
      .soft_range(0.0, 1.0)
      .step(5)
      .precision(-1)
      .label("Smooth Radius")
      .description("Smooth falloff added after solid radius")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  /*
   * Color ramps
   */
  srna.add_pointer("paint_ramp")
      .sdna("paint_ramp")
      .struct_type("ColorRamp")
      .label("Paint Color Ramp")
      .description("Color ramp used to define proximity falloff")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");

  srna.add_pointer("velocity_ramp")
      .sdna("vel_ramp")
      .struct_type("ColorRamp")
      .label("Velocity Color Ramp")
      .description("Color ramp used to define brush velocity effect")
      .update(NC_OBJECT | ND_MODIFIER, "rna_DynamicPaint_redoModifier");
}

void RNA_def_dynamic_paint(BlenderRNA *brna)
{
  rna_def_dynamic_paint_canvas_settings(brna);
  rna_def_dynamic_paint_brush_settings(brna);
  rna_def_canvas_surface(brna);
}

}  // namespace blender

#endif
