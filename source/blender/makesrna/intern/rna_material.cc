/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cfloat>
#include <cstdlib>

#include "DNA_material_types.h"
#include "DNA_mesh_types.h"

#include "BLI_math_rotation_c.hh"

#include "BLT_translation.hh"

#include "BKE_customdata.hh"
#include "BKE_image.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "WM_api.hh"
#include "WM_types.hh"

namespace blender {

static const EnumPropertyItem rna_enum_ramp_blend_items_data[] = {
    {MA_RAMP_BLEND, "MIX", 0, "Mix", ""},
    RNA_ENUM_ITEM_SEPR,
    {MA_RAMP_DARK, "DARKEN", 0, "Darken", ""},
    {MA_RAMP_MULT, "MULTIPLY", 0, "Multiply", ""},
    {MA_RAMP_BURN, "BURN", 0, "Color Burn", ""},
    RNA_ENUM_ITEM_SEPR,
    {MA_RAMP_LIGHT, "LIGHTEN", 0, "Lighten", ""},
    {MA_RAMP_SCREEN, "SCREEN", 0, "Screen", ""},
    {MA_RAMP_DODGE, "DODGE", 0, "Color Dodge", ""},
    {MA_RAMP_ADD, "ADD", 0, "Add", ""},
    RNA_ENUM_ITEM_SEPR,
    {MA_RAMP_OVERLAY, "OVERLAY", 0, "Overlay", ""},
    {MA_RAMP_SOFT, "SOFT_LIGHT", 0, "Soft Light", ""},
    {MA_RAMP_LINEAR, "LINEAR_LIGHT", 0, "Linear Light", ""},
    RNA_ENUM_ITEM_SEPR,
    {MA_RAMP_DIFF, "DIFFERENCE", 0, "Difference", ""},
    {MA_RAMP_EXCLUSION, "EXCLUSION", 0, "Exclusion", ""},
    {MA_RAMP_SUB, "SUBTRACT", 0, "Subtract", ""},
    {MA_RAMP_DIV, "DIVIDE", 0, "Divide", ""},
    RNA_ENUM_ITEM_SEPR,
    {MA_RAMP_HUE, "HUE", 0, "Hue", ""},
    {MA_RAMP_SAT, "SATURATION", 0, "Saturation", ""},
    {MA_RAMP_COLOR, "COLOR", 0, "Color", ""},
    {MA_RAMP_VAL, "VALUE", 0, "Value", ""},
};

const Span<EnumPropertyItem> rna_enum_ramp_blend_items = rna_enum_ramp_blend_items_data;

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "MEM_guardedalloc.h"

#  include "DNA_gpencil_legacy_types.h"
#  include "DNA_meshdata_types.h"
#  include "DNA_node_types.h"
#  include "DNA_object_types.h"
#  include "DNA_screen_types.h"
#  include "DNA_space_types.h"

#  include "BLI_string_utf8.hh"

#  include "BKE_attribute.h"
#  include "BKE_attribute.hh"
#  include "BKE_colorband.hh"
#  include "BKE_context.hh"
#  include "BKE_editmesh.hh"
#  include "BKE_grease_pencil.hh"
#  include "BKE_image.hh"
#  include "BKE_lib_id.hh"
#  include "BKE_main.hh"
#  include "BKE_material.hh"
#  include "BKE_mesh.hh"
#  include "BKE_mesh_types.hh"
#  include "BKE_node.hh"
#  include "BKE_paint.hh"
#  include "BKE_scene.hh"
#  include "BKE_texture.h"
#  include "BKE_workspace.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "ED_gpencil_legacy.hh"
#  include "ED_image.hh"
#  include "ED_node.hh"
#  include "ED_screen.hh"

/* Stroke and Fill - Alpha Visibility Threshold */
#  define GPENCIL_ALPHA_OPACITY_THRESH 0.001f

namespace blender {

static void rna_Material_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Material *ma = id_cast<Material *>(ptr->owner_id);

  DEG_id_tag_update(&ma->id, ID_RECALC_SHADING);
  WM_main_add_notifier(NC_MATERIAL | ND_SHADING, ma);
}

static void rna_Material_update_previews(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Material *ma = id_cast<Material *>(ptr->owner_id);

  WM_main_add_notifier(NC_MATERIAL | ND_SHADING_PREVIEW, ma);
}

static void rna_MaterialGpencil_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Material *ma = id_cast<Material *>(ptr->owner_id);
  rna_Material_update(bmain, scene, ptr);

  /* Need set all caches as dirty. */
  for (Object *ob = bmain->objects.first(); ob; ob = static_cast<Object *>(ob->id.next)) {
    if (ob->type == OB_GREASE_PENCIL) {
      GreasePencil &grease_pencil = *id_cast<GreasePencil *>(ob->data);
      DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
    }
  }

  WM_main_add_notifier(NC_GPENCIL | ND_DATA, ma);
}

static void rna_MaterialGpencil_stroke_image_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  MaterialGPencilStyle *gp_style = static_cast<MaterialGPencilStyle *>(ptr->data);
  if (gp_style->stroke_iuser) {
    BKE_image_signal(bmain, gp_style->sima, gp_style->stroke_iuser, IMA_SIGNAL_USER_NEW_IMAGE);
  }
  rna_MaterialGpencil_update(bmain, scene, ptr);
}

static void rna_MaterialGpencil_fill_image_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  MaterialGPencilStyle *gp_style = static_cast<MaterialGPencilStyle *>(ptr->data);
  if (gp_style->fill_iuser) {
    BKE_image_signal(bmain, gp_style->ima, gp_style->fill_iuser, IMA_SIGNAL_USER_NEW_IMAGE);
  }
  rna_MaterialGpencil_update(bmain, scene, ptr);
}

static void rna_MaterialLineArt_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Material *ma = id_cast<Material *>(ptr->owner_id);
  /* Need to tag geometry for line art modifier updates. */
  DEG_id_tag_update(&ma->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_MATERIAL | ND_SHADING_DRAW, ma);
}

static std::optional<std::string> rna_MaterialLineArt_path(const PointerRNA * /*ptr*/)
{
  return "lineart";
}

static void rna_Material_draw_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Material *ma = id_cast<Material *>(ptr->owner_id);

  DEG_id_tag_update(&ma->id, ID_RECALC_SHADING);
  WM_main_add_notifier(NC_MATERIAL | ND_SHADING_DRAW, ma);
}

static void rna_Material_texpaint_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Material *ma = static_cast<Material *>(ptr->data);
  rna_iterator_array_begin(iter,
                           ptr,
                           static_cast<void *>(ma->texpaintslot),
                           sizeof(TexPaintSlot),
                           ma->tot_slots,
                           0,
                           nullptr);
}

static void rna_Material_active_paint_texture_index_update(bContext *C, PointerRNA *ptr)
{
  Main *bmain = CTX_data_main(C);
  Material *ma = id_cast<Material *>(ptr->owner_id);

  if (ma->nodetree) {
    std::pair<bNodeTree *, bNode *> found = BKE_texpaint_slot_material_find_node(
        ma, ma->paint_active_slot);

    if (found.second) {
      BLI_assert(found.first != nullptr);
      bke::node_set_active(*found.first, *found.second);
      /* Tag nodetree for viewport update (if node is found in a nested group). */
      if (ma->nodetree != found.first) {
        DEG_id_tag_update(&found.first->id, ID_RECALC_SYNC_TO_EVAL);
      }
    }
  }

  if (ma->texpaintslot && (ma->tot_slots > ma->paint_active_slot)) {
    TexPaintSlot *slot = &ma->texpaintslot[ma->paint_active_slot];
    Image *image = slot->ima;
    if (image) {
      ED_space_image_sync(bmain, image, false);
    }

    /* For compatibility reasons with vertex paint we activate the color attribute. */
    if (const char *name = slot->attribute_name) {
      Object *ob = CTX_data_active_object(C);
      if (ob != nullptr && ob->type == OB_MESH) {
        Mesh *mesh = id_cast<Mesh *>(ob->data);
        if (const BMesh *bm = BKE_editmesh_bmesh_get(mesh)) {
          if (const BMDataLayerLookup attr = BM_data_layer_lookup(*bm, name)) {
            BKE_id_attributes_active_color_set(&mesh->id, name);
          }
        }
        else {
          const bke::AttributeAccessor attributes = mesh->attributes();
          if (bke::mesh::is_color_attribute(attributes.lookup_meta_data(name))) {
            BKE_id_attributes_active_color_set(&mesh->id, name);
          }
        }
        DEG_id_tag_update(&ob->id, 0);
        WM_main_add_notifier(NC_GEOM | ND_DATA, &ob->id);
      }
    }
  }

  DEG_id_tag_update(&ma->id, 0);
  WM_main_add_notifier(NC_MATERIAL | ND_SHADING, ma);
}

static int rna_Material_blend_method_get(PointerRNA *ptr)
{
  Material *material = id_cast<Material *>(ptr->owner_id);
  switch (material->surface_render_method) {
    case MA_SURFACE_METHOD_DEFERRED:
      return MA_BM_HASHED;
    case MA_SURFACE_METHOD_FORWARD:
      return MA_BM_BLEND;
  }
  return MA_BM_HASHED;
}

static void rna_Material_blend_method_set(PointerRNA *ptr, int new_blend_method)
{
  Material *material = id_cast<Material *>(ptr->owner_id);
  switch (new_blend_method) {
    case MA_BM_SOLID:
    case MA_BM_CLIP:
    case MA_BM_HASHED:
      material->surface_render_method = MA_SURFACE_METHOD_DEFERRED;
      break;
    case MA_BM_BLEND:
      material->surface_render_method = MA_SURFACE_METHOD_FORWARD;
      break;
  }
}

static void rna_Material_render_method_set(PointerRNA *ptr, int new_render_method)
{
  Material *material = id_cast<Material *>(ptr->owner_id);
  material->surface_render_method = eMaterial_SurfaceRenderMethod(new_render_method);

  /* Still sets the legacy property for forward compatibility. */
  switch (new_render_method) {
    case MA_SURFACE_METHOD_DEFERRED:
      material->blend_method = MA_BM_HASHED;
      break;
    case MA_SURFACE_METHOD_FORWARD:
      material->blend_method = MA_BM_BLEND;
      break;
  }
}
static void rna_Material_transparent_shadow_set(PointerRNA *ptr, bool new_value)
{
  Material *material = id_cast<Material *>(ptr->owner_id);
  SET_FLAG_FROM_TEST(material->blend_flag, new_value, MA_BL_TRANSPARENT_SHADOW);
  /* Still sets the legacy property for forward compatibility. */
  material->blend_shadow = new_value ? MA_BS_HASHED : MA_BS_SOLID;
}

static bool rna_Material_use_nodes_get(PointerRNA * /*ptr*/)
{
  /* #use_nodes is deprecated. All materials now use nodes. */
  return true;
}

static void rna_Material_use_nodes_set(PointerRNA * /*ptr*/, bool /*new_value*/)
{
  /* #use_nodes is deprecated. Setting the property has no effect.
   * Note: Users will get a warning through the RNA deprecation warning, so no need to log a
   * warning here. */
  return;
}

MTex *rna_mtex_texture_slots_add(ID *self_id, bContext *C, ReportList *reports)
{
  MTex *mtex = BKE_texture_mtex_add_id(self_id, -1);
  if (mtex == nullptr) {
    BKE_reportf(reports, RPT_ERROR, "Maximum number of textures added %d", MAX_MTEX);
    return nullptr;
  }

  /* for redraw only */
  WM_event_add_notifier(C, NC_TEXTURE, CTX_data_scene(C));

  return mtex;
}

MTex *rna_mtex_texture_slots_create(ID *self_id, bContext *C, ReportList *reports, int index)
{
  MTex *mtex;

  if (index < 0 || index >= MAX_MTEX) {
    BKE_reportf(reports, RPT_ERROR, "Index %d is invalid", index);
    return nullptr;
  }

  mtex = BKE_texture_mtex_add_id(self_id, index);

  /* for redraw only */
  WM_event_add_notifier(C, NC_TEXTURE, CTX_data_scene(C));

  return mtex;
}

void rna_mtex_texture_slots_clear(ID *self_id, bContext *C, ReportList *reports, int index)
{
  MTex **mtex_ar;
  short act;

  give_active_mtex(self_id, &mtex_ar, &act);

  if (mtex_ar == nullptr) {
    BKE_report(reports, RPT_ERROR, "Mtex not found for this type");
    return;
  }

  if (index < 0 || index >= MAX_MTEX) {
    BKE_reportf(reports, RPT_ERROR, "Index %d is invalid", index);
    return;
  }

  if (mtex_ar[index]) {
    id_us_min(id_cast<ID *>(mtex_ar[index]->tex));
    MEM_delete(mtex_ar[index]);
    mtex_ar[index] = nullptr;
    DEG_id_tag_update(self_id, 0);
  }

  /* for redraw only */
  WM_event_add_notifier(C, NC_TEXTURE, CTX_data_scene(C));
}

static void rna_TexPaintSlot_uv_layer_get(PointerRNA *ptr, char *value)
{
  TexPaintSlot *data = static_cast<TexPaintSlot *>(ptr->data);

  if (data->uvname != nullptr) {
    strcpy(value, data->uvname);
  }
  else {
    value[0] = '\0';
  }
}

static int rna_TexPaintSlot_uv_layer_length(PointerRNA *ptr)
{
  TexPaintSlot *data = static_cast<TexPaintSlot *>(ptr->data);
  return data->uvname == nullptr ? 0 : strlen(data->uvname);
}

static void rna_TexPaintSlot_uv_layer_set(PointerRNA *ptr, const char *value)
{
  TexPaintSlot *data = static_cast<TexPaintSlot *>(ptr->data);

  if (data->uvname != nullptr) {
    BLI_strncpy_utf8(data->uvname, value, MAX_CUSTOMDATA_LAYER_NAME_NO_PREFIX);
  }
}

static void rna_TexPaintSlot_name_get(PointerRNA *ptr, char *value)
{
  TexPaintSlot *data = static_cast<TexPaintSlot *>(ptr->data);

  if (data->ima != nullptr) {
    strcpy(value, data->ima->id.name + 2);
    return;
  }

  if (data->attribute_name != nullptr) {
    strcpy(value, data->attribute_name);
    return;
  }

  value[0] = '\0';
}

static int rna_TexPaintSlot_name_length(PointerRNA *ptr)
{
  TexPaintSlot *data = static_cast<TexPaintSlot *>(ptr->data);
  if (data->ima != nullptr) {
    return strlen(data->ima->id.name) - 2;
  }
  if (data->attribute_name != nullptr) {
    return strlen(data->attribute_name);
  }

  return 0;
}

static int rna_TexPaintSlot_icon_get(PointerRNA *ptr)
{
  TexPaintSlot *data = static_cast<TexPaintSlot *>(ptr->data);
  if (data->ima != nullptr) {
    return ICON_IMAGE;
  }
  if (data->attribute_name != nullptr) {
    return ICON_COLOR;
  }

  return ICON_NONE;
}

static bool rna_is_grease_pencil_get(PointerRNA *ptr)
{
  Material *ma = static_cast<Material *>(ptr->data);
  if (ma->gp_style != nullptr) {
    return true;
  }

  return false;
}

static void rna_grease_pencil_stroke_style_set(PointerRNA *ptr, int value)
{
  MaterialGPencilStyle *pcolor = static_cast<MaterialGPencilStyle *>(ptr->data);
  pcolor->stroke_style = eMaterialGPencilStyle_StrokeStyle(value);

  if ((pcolor->stroke_style == GP_MATERIAL_STROKE_STYLE_TEXTURE) &&
      pcolor->stroke_iuser == nullptr)
  {
    pcolor->stroke_iuser = MEM_new<ImageUser>("stroke image user");
    pcolor->stroke_iuser->flag |= IMA_ANIM_ALWAYS;
    pcolor->stroke_iuser->frames = 100;
    pcolor->stroke_iuser->sfra = 1;
  }
}

static void rna_grease_pencil_fill_style_set(PointerRNA *ptr, int value)
{
  MaterialGPencilStyle *pcolor = static_cast<MaterialGPencilStyle *>(ptr->data);
  pcolor->fill_style = eMaterialGPencilStyle_FillStyle(value);

  if ((pcolor->fill_style == GP_MATERIAL_FILL_STYLE_GRADIENT) && pcolor->gradient == nullptr) {
    pcolor->gradient = BKE_colorband_add(true);
  }

  if ((pcolor->fill_style == GP_MATERIAL_FILL_STYLE_TEXTURE) && pcolor->fill_iuser == nullptr) {
    pcolor->fill_iuser = MEM_new<ImageUser>("fill image user");
    pcolor->fill_iuser->flag |= IMA_ANIM_ALWAYS;
    pcolor->fill_iuser->frames = 100;
    pcolor->fill_iuser->sfra = 1;
  }
}

static PointerRNA rna_grease_pencil_gradient_get(PointerRNA *ptr)
{
  MaterialGPencilStyle *pcolor = static_cast<MaterialGPencilStyle *>(ptr->data);

  if (pcolor->gradient == nullptr) {
    pcolor->gradient = BKE_colorband_add(true);
  }

  return RNA_pointer_create_discrete(ptr->owner_id, RNA_ColorRamp, pcolor->gradient);
}

static std::optional<std::string> rna_GpencilColorData_path(const PointerRNA * /*ptr*/)
{
  return "grease_pencil";
}

static bool rna_GpencilColorData_is_stroke_visible_get(PointerRNA *ptr)
{
  MaterialGPencilStyle *pcolor = static_cast<MaterialGPencilStyle *>(ptr->data);
  return (pcolor->stroke_rgba[3] > GPENCIL_ALPHA_OPACITY_THRESH);
}

static bool rna_GpencilColorData_is_fill_visible_get(PointerRNA *ptr)
{
  MaterialGPencilStyle *pcolor = static_cast<MaterialGPencilStyle *>(ptr->data);
  return ((pcolor->fill_rgba[3] > GPENCIL_ALPHA_OPACITY_THRESH) || (pcolor->fill_style > 0));
}

static void rna_GpencilColorData_stroke_image_set(PointerRNA *ptr,
                                                  PointerRNA value,
                                                  ReportList * /*reports*/)
{
  MaterialGPencilStyle *pcolor = static_cast<MaterialGPencilStyle *>(ptr->data);
  ID *id = static_cast<ID *>(value.data);

  id_us_min(id_cast<ID *>(pcolor->sima));
  id_us_plus(id);
  pcolor->sima = id_cast<Image *>(id);
}

static void rna_GpencilColorData_fill_image_set(PointerRNA *ptr,
                                                PointerRNA value,
                                                ReportList * /*reports*/)
{
  MaterialGPencilStyle *pcolor = static_cast<MaterialGPencilStyle *>(ptr->data);
  ID *id = static_cast<ID *>(value.data);

  id_us_min(id_cast<ID *>(pcolor->ima));
  id_us_plus(id);
  pcolor->ima = id_cast<Image *>(id);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_material_display(rna::StructBuilder srna)
{
  rna::FloatArrayPropertyBuilder prop = srna.add_float_array("diffuse_color", 4, PROP_COLOR)
                                            .sdna("r")
                                            .overridable_library()
                                            .label("Diffuse Color")
                                            .description("Diffuse color of the material");
  /* See #82514 for details, for now re-define defaults here. Keep in sync with
   * #DNA_material_defaults.h */
  static const float diffuse_color_default[4] = {0.8f, 0.8f, 0.8f, 1.0f};
  prop.default_value(diffuse_color_default).update("rna_Material_draw_update");

  srna.add_float_array("specular_color", 3, PROP_COLOR)
      .sdna("specr")
      .overridable_library()
      .label("Specular Color")
      .description("Specular color of the material")
      .update("rna_Material_draw_update");

  srna.add_float("roughness", PROP_FACTOR)
      .sdna("roughness")
      .range(0, 1)
      .overridable_library()
      .label("Roughness")
      .description("Roughness of the material")
      .update("rna_Material_draw_update");

  srna.add_float("specular_intensity", PROP_FACTOR)
      .sdna("spec")
      .range(0, 1)
      .overridable_library()
      .label("Specular")
      .description("How intense (bright) the specular reflection is")
      .update("rna_Material_draw_update");

  srna.add_float("metallic", PROP_FACTOR)
      .sdna("metallic")
      .range(0.0f, 1.0f)
      .overridable_library()
      .label("Metallic")
      .description("Amount of mirror reflection for raytrace")
      .update("rna_Material_update");

  /* Freestyle line color */
  srna.add_float_array("line_color", 4, PROP_COLOR)
      .sdna("line_col")
      .label("Line Color")
      .description("Line color used for Freestyle line rendering")
      .update("rna_Material_update");

  srna.add_int("line_priority")
      .sdna("line_priority")
      .range(0, 32767)
      .label("Line Priority")
      .description("The line color of a higher priority is used at material boundaries")
      .update("rna_Material_update");
}

static void rna_def_material_greasepencil(BlenderRNA *brna)
{
  /* mode type styles */
  static const EnumPropertyItem gpcolordata_mode_types_items[] = {
      {GP_MATERIAL_MODE_LINE, "LINE", 0, "Line", "Draw strokes using a continuous line"},
      {GP_MATERIAL_MODE_DOT, "DOTS", 0, "Dots", "Draw strokes using separated dots"},
      {GP_MATERIAL_MODE_SQUARE, "BOX", 0, "Squares", "Draw strokes using separated squares"},
  };

  /* stroke styles */
  static const EnumPropertyItem stroke_style_items[] = {
      {GP_MATERIAL_STROKE_STYLE_SOLID, "SOLID", 0, "Solid", "Draw strokes with solid color"},
      {GP_MATERIAL_STROKE_STYLE_TEXTURE, "TEXTURE", 0, "Texture", "Draw strokes using texture"},
  };

  /* fill styles */
  static const EnumPropertyItem fill_style_items[] = {
      {GP_MATERIAL_FILL_STYLE_SOLID, "SOLID", 0, "Solid", "Fill area with solid color"},
      {GP_MATERIAL_FILL_STYLE_GRADIENT,
       "GRADIENT",
       0,
       "Gradient",
       "Fill area with gradient color"},
      {GP_MATERIAL_FILL_STYLE_TEXTURE, "TEXTURE", 0, "Texture", "Fill area with image texture"},
  };

  static const EnumPropertyItem fill_gradient_items[] = {
      {GP_MATERIAL_GRADIENT_LINEAR, "LINEAR", 0, "Linear", "Fill area with gradient color"},
      {GP_MATERIAL_GRADIENT_RADIAL, "RADIAL", 0, "Radial", "Fill area with radial gradient"},
  };

  static const EnumPropertyItem alignment_draw_items[] = {
      {GP_MATERIAL_FOLLOW_PATH,
       "PATH",
       0,
       "Path",
       "Follow stroke drawing path and object rotation"},
      {GP_MATERIAL_FOLLOW_OBJ, "OBJECT", 0, "Object", "Follow object rotation only"},
      {GP_MATERIAL_FOLLOW_FIXED,
       "FIXED",
       0,
       "Fixed",
       "Do not follow drawing path or object rotation and keeps aligned with viewport"},
  };

  static const EnumPropertyItem placement_mode_items[] = {
      {GP_MATERIAL_PLACEMENT_COUNT,
       "COUNT",
       0,
       "Count",
       "Place dots evenly along each segment of the stroke"},
      {GP_MATERIAL_PLACEMENT_RADIUS,
       "RADIUS",
       0,
       "Radius",
       "Place dots evenly with respect to radius"},
      {GP_MATERIAL_PLACEMENT_DENSITY,
       "DENSITY",
       0,
       "Density",
       "Place dots evenly along the length of the stroke"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MaterialGPencilStyle");
  srna.sdna("MaterialGPencilStyle")
      .label("Grease Pencil Color")
      .path_func("rna_GpencilColorData_path");

  srna.add_float_array("color", 4, PROP_COLOR)
      .sdna("stroke_rgba")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(0.1f)
      .label("Color")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Fill Drawing Color */
  srna.add_float_array("fill_color", 4, PROP_COLOR)
      .sdna("fill_rgba")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(0.1f)
      .label("Fill Color")
      .description("Color for filling region bounded by each stroke")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Secondary Drawing Color */
  srna.add_float_array("mix_color", 4, PROP_COLOR)
      .sdna("mix_rgba")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(0.1f)
      .label("Mix Color")
      .description("Color for mixing with primary filling color")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update")
      .deprecated("Unused but kept for compatibility with older versions of Blender.", 503, 600);

  /* Gradient */
  srna.add_pointer("gradient")
      .never_null()
      .sdna("gradient")
      .funcs("rna_grease_pencil_gradient_get")
      .struct_type("ColorRamp")
      .label("Gradient")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Mix factor */
  srna.add_float("mix_factor", PROP_FACTOR)
      .sdna("mix_factor")
      .range(0.0f, 1.0f)
      .label("Mix")
      .description("Mix Factor")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Stroke Mix factor */
  srna.add_float("mix_stroke_factor", PROP_FACTOR)
      .sdna("mix_stroke_factor")
      .range(0.0f, 1.0f)
      .label("Mix")
      .description("Mix Stroke Factor")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Texture angle */
  srna.add_float("texture_angle", PROP_ANGLE)
      .sdna("texture_angle")
      .label("Angle")
      .description("Texture Orientation Angle")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Scale factor for texture */
  srna.add_float_array("texture_scale", 2, PROP_COORDS)
      .sdna("texture_scale")
      .label("Scale")
      .description("Scale Factor for Texture")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Shift factor to move texture in 2d space */
  srna.add_float_array("texture_offset", 2, PROP_COORDS)
      .sdna("texture_offset")
      .label("Offset")
      .description("Shift Texture in 2d Space")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* texture pixsize factor (used for UV along the stroke) */
  srna.add_float("pixel_size")
      .sdna("texture_pixsize")
      .range(1, 5000)
      .label("UV Factor")
      .description("Texture Pixel Size factor along the stroke")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Flags */
  srna.add_bool("hide")
      .sdna("flag", GP_MATERIAL_HIDE)
      .icon(ICON_HIDE_OFF, -1)
      .label("Hide")
      .description("Set color Visibility")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  srna.add_bool("lock")
      .sdna("flag", GP_MATERIAL_LOCKED)
      .icon(ICON_UNLOCKED, 1)
      .label("Locked")
      .description("Protect color from further editing and/or frame changes")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  srna.add_bool("ghost")
      .sdna("flag", GP_MATERIAL_HIDE_ONIONSKIN)
      .icon(ICON_GHOST_ENABLED)
      .label("Show in Ghosts")
      .description("Display strokes using this color when showing onion skins")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  srna.add_bool("texture_clamp")
      .sdna("flag", GP_MATERIAL_TEX_CLAMP)
      .label("Clamp")
      .description("Do not repeat texture and clamp to one instance only")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  srna.add_bool("flip")
      .sdna("flag", GP_MATERIAL_FLIP_FILL)
      .label("Flip")
      .description("Flip filling colors")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update")
      .deprecated("Unused but kept for compatibility with older versions of Blender.", 503, 600);

  srna.add_bool("use_overlap_strokes")
      .sdna("flag", GP_MATERIAL_DISABLE_STENCIL)
      .label("Self Overlap")
      .description("Disable stencil and overlap self intersections with alpha materials")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  srna.add_bool("use_stroke_holdout")
      .sdna("flag", GP_MATERIAL_IS_STROKE_HOLDOUT)
      .label("Holdout")
      .description("Remove the color from underneath this stroke by using it as a mask")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  srna.add_bool("use_fill_holdout")
      .sdna("flag", GP_MATERIAL_IS_FILL_HOLDOUT)
      .label("Holdout")
      .description("Remove the color from underneath this stroke by using it as a mask")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  srna.add_bool("show_stroke")
      .sdna("flag", GP_MATERIAL_STROKE_SHOW)
      .label("Show Stroke")
      .description("Show stroke lines of this material")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update")
      .deprecated("Unused but kept for compatibility with older versions of Blender.", 501, 600);

  srna.add_bool("show_fill")
      .sdna("flag", GP_MATERIAL_FILL_SHOW)
      .label("Show Fill")
      .description("Show stroke fills of this material")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update")
      .deprecated("Unused but kept for compatibility with older versions of Blender.", 501, 600);

  /* Mode to align Dots and Boxes to drawing path and object rotation */
  srna.add_enum("alignment_mode")
      .sdna_bitflag("alignment_mode")
      .items(alignment_draw_items)
      .label("Alignment")
      .description("Defines how align Dots and Boxes with drawing path and object rotation")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Rotation of texture for Dots or Strokes. */
  srna.add_float("alignment_rotation", PROP_ANGLE)
      .sdna("alignment_rotation")
      .default_value(0.0f)
      .range(-DEG2RADF(90.0f), DEG2RADF(90.0f))
      .label("Rotation")
      .description("Additional rotation applied to dots and square texture of strokes")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Placement mode for Dots and Squares. */
  srna.add_enum("placement_mode")
      .sdna_bitflag("placement_mode")
      .items(placement_mode_items)
      .default_value(GP_MATERIAL_PLACEMENT_RADIUS)
      .label("Placement")
      .description("Defines how Dots or Squares are placed along strokes")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Placement count. */
  srna.add_int("placement_count")
      .sdna("placement_count")
      .range(1, INT_MAX)
      .label("Count")
      .description("Number of dots placed per segment")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Placement radius factor. */
  srna.add_float("placement_radius_spacing", PROP_PERCENTAGE)
      .sdna("placement_radius_spacing")
      .default_value(100.0f)
      .range(0.0f, FLT_MAX)
      .soft_range(1.0f, 200.0f)
      .precision(0)
      .label("Spacing")
      .description("Spacing between dots as a percentage of the diameter")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Placement density. */
  srna.add_float("placement_density")
      .sdna("placement_density")
      .default_value(10.0f)
      .range(0.0f, FLT_MAX)
      .label("Density")
      .description("Density of dots along the stroke")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Use Randomization. */
  srna.add_bool("use_randomization")
      .sdna("flag", GP_MATERIAL_USE_DOTS_RANDOMIZATION)
      .label("Randomization")
      .description("Use material randomization")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Random Size. */
  srna.add_float("random_size_factor")
      .sdna("random_size_factor")
      .default_value(0.0f)
      .range(0.0f, 1.0f)
      .label("Size")
      .description("Randomize the size")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Random Strength. */
  srna.add_float("random_strength_factor")
      .sdna("random_strength_factor")
      .default_value(0.0f)
      .range(0.0f, 1.0f)
      .label("Strength")
      .description("Randomize strength")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Random Rotation. */
  srna.add_float("random_rotation_factor")
      .sdna("random_rotation_factor")
      .default_value(0.0f)
      .range(0.0f, 1.0f)
      .label("Rotation")
      .description("Randomize texture rotation")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Random Color Hue. */
  srna.add_float("random_hue_factor")
      .sdna("random_hue_factor")
      .default_value(0.0f)
      .range(0.0f, 1.0f)
      .label("Hue")
      .description("Randomize color hue")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Random Color Saturation. */
  srna.add_float("random_saturation_factor")
      .sdna("random_saturation_factor")
      .default_value(0.0f)
      .range(0.0f, 1.0f)
      .label("Saturation")
      .description("Randomize color saturation")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Random Color Value. */
  srna.add_float("random_value_factor")
      .sdna("random_value_factor")
      .default_value(0.0f)
      .range(0.0f, 1.0f)
      .label("Value")
      .description("Randomize color value")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Random Noise Scale. */
  srna.add_float("random_noise_scale")
      .sdna("random_noise_scale")
      .default_value(1.0f)
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 2.0f)
      .step(0.1f)
      .label("Noise Scale")
      .description("Scale the noise frequency")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Random Noise Seed. */
  srna.add_int("random_noise_seed", PROP_UNSIGNED)
      .sdna("random_noise_seed")
      .label("Seed")
      .description("Seed for the random pattern")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* Pass index for modifiers. */
  srna.add_int("pass_index", PROP_UNSIGNED)
      .sdna("index")
      .label("Pass Index")
      .description(
          "Identifier that can be used with some modifiers to restrict their "
          "influence to only certain materials")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* mode type */
  srna.add_enum("mode")
      .sdna_bitflag("mode")
      .items(gpcolordata_mode_types_items)
      .label("Line Type")
      .description("Select line type for strokes")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* stroke style */
  srna.add_enum("stroke_style")
      .sdna_bitflag("stroke_style")
      .items(stroke_style_items)
      .funcs(nullptr, "rna_grease_pencil_stroke_style_set")
      .label("Stroke Style")
      .description("Select style used to draw strokes")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* stroke image texture */
  srna.add_pointer("stroke_image")
      .sdna("sima")
      .funcs(nullptr, "rna_GpencilColorData_stroke_image_set")
      .editable()
      .overridable_library()
      .label("Image")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_stroke_image_update");

  /* fill style */
  srna.add_enum("fill_style")
      .sdna_bitflag("fill_style")
      .items(fill_style_items)
      .funcs(nullptr, "rna_grease_pencil_fill_style_set")
      .label("Fill Style")
      .description("Select style used to fill strokes")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* gradient type */
  srna.add_enum("gradient_type")
      .sdna_bitflag("gradient_type")
      .items(fill_gradient_items)
      .label("Gradient Type")
      .description("Select type of gradient used to fill strokes")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_update");

  /* fill image texture */
  srna.add_pointer("fill_image")
      .sdna("ima")
      .funcs(nullptr, "rna_GpencilColorData_fill_image_set")
      .editable()
      .overridable_library()
      .label("Image")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialGpencil_fill_image_update");

  srna.add_pointer("stroke_image_user")
      .never_unlink()
      .sdna("stroke_iuser")
      .label("Stroke Image User")
      .description(
          "Parameters defining which layer, pass and frame of the stroke image is displayed")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_pointer("fill_image_user")
      .never_unlink()
      .sdna("fill_iuser")
      .label("Fill Image User")
      .description(
          "Parameters defining which layer, pass and frame of the fill image is displayed")
      .update(NC_OBJECT | ND_DRAW);

  /* Read-only state props (for simpler UI code) */
  srna.add_bool("is_stroke_visible")
      .funcs("rna_GpencilColorData_is_stroke_visible_get")
      .editable(false)
      .label("Is Stroke Visible")
      .description("True when opacity of stroke is set high enough to be visible");

  srna.add_bool("is_fill_visible")
      .funcs("rna_GpencilColorData_is_fill_visible_get")
      .editable(false)
      .label("Is Fill Visible")
      .description("True when opacity of fill is set high enough to be visible");
}
static void rna_def_material_lineart(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MaterialLineArt");
  srna.sdna("MaterialLineArt").label("Material Line Art").path_func("rna_MaterialLineArt_path");

  srna.add_bool("use_material_mask")
      .default_value(false)
      .sdna("flags", LRT_MATERIAL_MASK_ENABLED)
      .label("Use Material Mask")
      .description("Use material masks to filter out occluded strokes")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialLineArt_update");

  srna.add_bool_array("use_material_mask_bits", 8)
      .default_value(false)
      .sdna_bitset("material_mask_bits", 1 << 0)
      .label("Mask")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialLineArt_update");

  srna.add_int("mat_occlusion")
      .soft_range(0.0f, 5.0f)
      .label("Effectiveness")
      .description(
          "Faces with this material will behave as if it has set number of layers in occlusion")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialLineArt_update");

  srna.add_int("intersection_priority")
      .range(0, 255)
      .label("Intersection Priority")
      .description(
          "The intersection line will be included into the object with the "
          "higher intersection priority value")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialLineArt_update");

  srna.add_bool("use_intersection_priority_override")
      .default_value(false)
      .sdna("flags", LRT_MATERIAL_CUSTOM_INTERSECTION_PRIORITY)
      .label("Use Intersection Priority")
      .description("Override object and collection intersection priority value")
      .update(NC_GPENCIL | ND_SHADING, "rna_MaterialLineArt_update");
}

void RNA_def_material(BlenderRNA *brna)
{
  rna::StructBuilder srna;
  /* Render Preview Types */
  static const EnumPropertyItem preview_type_items[] = {
      {MA_FLAT, "FLAT", ICON_MATPLANE, "Flat", "Flat XY plane"},
      {MA_SPHERE, "SPHERE", ICON_MATSPHERE, "Sphere", "Sphere"},
      {MA_CUBE, "CUBE", ICON_MATCUBE, "Cube", "Cube"},
      {MA_HAIR, "HAIR", ICON_CURVES, "Hair", "Hair strands"},
      {MA_SHADERBALL, "SHADERBALL", ICON_MATSHADERBALL, "Shader Ball", "Shader ball"},
      {MA_CLOTH, "CLOTH", ICON_MATCLOTH, "Cloth", "Cloth"},
      {MA_FLUID, "FLUID", ICON_MATFLUID, "Fluid", "Fluid"},
  };

  static const EnumPropertyItem prop_eevee_volume_isect_method_items[] = {
      {MA_VOLUME_ISECT_FAST,
       "FAST",
       0,
       "Fast",
       "Each face is considered as a medium interface. Gives correct results for manifold "
       "geometry that contains no inner parts."},
      {MA_VOLUME_ISECT_ACCURATE,
       "ACCURATE",
       0,
       "Accurate",
       "Faces are considered as medium interface only when they have different consecutive "
       "facing. Gives correct results as long as the max ray depth is not exceeded. Have "
       "significant memory overhead compared to the fast method."},
  };

  static const EnumPropertyItem prop_eevee_thickness_method_items[] = {
      {MA_THICKNESS_SPHERE,
       "SPHERE",
       0,
       "Sphere",
       "Approximate the object as a sphere whose diameter is equal to the thickness defined by "
       "the node tree"},
      {MA_THICKNESS_SLAB,
       "SLAB",
       0,
       "Slab",
       "Approximate the object as an infinite slab of thickness defined by the node tree"},
  };

#  if 1 /* Delete this section once we remove old eevee. */
  static const EnumPropertyItem prop_eevee_blend_items[] = {
      {MA_BM_SOLID, "OPAQUE", 0, "Opaque", "Render surface without transparency"},
      {MA_BM_CLIP,
       "CLIP",
       0,
       "Alpha Clip",
       "Use the alpha threshold to clip the visibility (binary visibility)"},
      {MA_BM_HASHED,
       "HASHED",
       0,
       "Alpha Hashed",
       "Use noise to dither the binary visibility (works well with multi-samples)"},
      {MA_BM_BLEND,
       "BLEND",
       0,
       "Alpha Blend",
       "Render polygon transparent, depending on alpha channel of the texture"},
  };
#  endif

  static const EnumPropertyItem prop_eevee_surface_render_method_items[] = {
      {MA_SURFACE_METHOD_DEFERRED,
       "DITHERED",
       0,
       "Dithered",
       "Allows for grayscale hashed transparency, and compatible with render passes and "
       "raytracing. Also known as deferred rendering."},
      {MA_SURFACE_METHOD_FORWARD,
       "BLENDED",
       0,
       "Blended",
       "Allows for colored transparency, but incompatible with render passes and raytracing. Also "
       "known as forward rendering."},
  };

  static const EnumPropertyItem prop_displacement_method_items[] = {
      {MA_DISPLACEMENT_BUMP,
       "BUMP",
       0,
       "Bump Only",
       "Bump mapping to simulate the appearance of displacement"},
      {MA_DISPLACEMENT_DISPLACE,
       "DISPLACEMENT",
       0,
       "Displacement Only",
       "Use true displacement of surface only, requires fine subdivision"},
      {MA_DISPLACEMENT_BOTH,
       "BOTH",
       0,
       "Displacement and Bump",
       "Combination of true displacement and bump mapping for finer detail"},
  };

  srna = rna::add_struct(brna, "Material", "ID");
  srna.label("Material")
      .description(
          "Material data-block to define the appearance of geometric objects for rendering")
      .icon(ICON_MATERIAL_DATA);

  srna.add_enum("surface_render_method")
      .items(prop_eevee_surface_render_method_items)
      .label("Surface Render Method")
      .description("Controls the blending and the compatibility with certain features")
      /* Setter function for forward compatibility. */
      .funcs(nullptr, "rna_Material_render_method_set")
      .update("rna_Material_draw_update");

  srna.add_enum("displacement_method")
      .items(prop_displacement_method_items)
      .label("Displacement Method")
      .description("Method to use for the displacement")
      .update("rna_Material_draw_update");

#  if 1 /* Delete this section once we remove old eevee. */
  /* Blending (only Eevee for now) */
  srna.add_enum("blend_method")
      .items(prop_eevee_blend_items)
      .label("Blend Mode")
      .description("Blend Mode for Transparent Faces (Deprecated: use 'surface_render_method')")
      .funcs("rna_Material_blend_method_get", "rna_Material_blend_method_set")
      .translation_context(BLT_I18NCONTEXT_ID_MATERIAL)
      .update("rna_Material_draw_update");

  srna.add_float("alpha_threshold", PROP_FACTOR)
      .range(0, 1)
      .label("Clip Threshold")
      .description("A pixel is rendered only if its alpha value is above this threshold")
      .update("rna_Material_draw_update");
#  endif

  rna::BoolPropertyBuilder prop_overlap = srna.add_bool("use_transparency_overlap")
                                              .sdna_negative("blend_flag", MA_BL_HIDE_BACKFACE)
                                              .label("Use Transparency Overlap")
                                              .description(
                                                  "Render multiple transparent layers "
                                                  "(may introduce transparency sorting problems)");

#  if 1 /* This should be deleted in Blender 4.5 */
  prop_overlap.update("rna_Material_draw_update");
  srna.add_bool("show_transparent_back")
      .sdna_negative("blend_flag", MA_BL_HIDE_BACKFACE)
      .label("Show Backface")
      .description(
          "Render multiple transparent layers "
          "(may introduce transparency sorting problems) (Deprecated: use "
          "'use_tranparency_overlap')")
      .update("rna_Material_draw_update");
#  endif

  srna.add_bool("use_backface_culling")
      .sdna("blend_flag", MA_BL_CULL_BACKFACE)
      .label("Backface Culling")
      .description("Use back face culling to hide the back side of faces")
      .update("rna_Material_draw_update");

  srna.add_bool("use_backface_culling_shadow")
      .sdna("blend_flag", MA_BL_CULL_BACKFACE_SHADOW)
      .label("Shadow Backface Culling")
      .description("Use back face culling when casting shadows")
      .update("rna_Material_draw_update");

  srna.add_bool("use_backface_culling_lightprobe_volume")
      .sdna_negative("blend_flag", MA_BL_LIGHTPROBE_VOLUME_DOUBLE_SIDED)
      .label("Light Probe Volume Backface Culling")
      .description(
          "Consider material single sided for light probe volume capture. "
          "Additionally helps rejecting probes inside the object to avoid light leaks.")
      .update("rna_Material_draw_update");

  srna.add_bool("use_transparent_shadow")
      .sdna("blend_flag", MA_BL_TRANSPARENT_SHADOW)
      .funcs(nullptr, "rna_Material_transparent_shadow_set")
      .label("Transparent Shadows")
      .description(
          "Use transparent shadows for this material if it contains a Transparent BSDF, "
          "disabling will render faster but not give accurate shadows")
      .update("rna_Material_draw_update");

  srna.add_bool("use_raytrace_refraction")
      .sdna("blend_flag", MA_BL_SS_REFRACTION)
      .label("Raytrace Transmission")
      .description(
          "Use raytracing to determine transmitted color instead of using only light probes. "
          "This prevents the surface from contributing to the lighting of surfaces not using this "
          "setting.")
      .update("rna_Material_draw_update");

#  if 1 /* This should be deleted in Blender 4.5 */
  srna.add_bool("use_screen_refraction")
      .sdna("blend_flag", MA_BL_SS_REFRACTION)
      .label("Raytrace Transmission")
      .description(
          "Use raytracing to determine transmitted color instead of using only light probes. "
          "This prevents the surface from contributing to the lighting of surfaces not using this "
          "setting. Deprecated: use 'use_raytrace_refraction'.")
      .update("rna_Material_draw_update");

  srna.add_bool("use_sss_translucency")
      .sdna("blend_flag", MA_BL_TRANSLUCENCY)
      .label("Subsurface Translucency")
      .description("Add translucency effect to subsurface (Deprecated)")
      .update("rna_Material_draw_update");

  srna.add_float("refraction_depth", PROP_DISTANCE)
      .sdna("refract_depth")
      .range(0.0f, FLT_MAX)
      .label("Refraction Depth")
      .description(
          "Approximate the thickness of the object to compute two refraction "
          "events (0 is disabled) (Deprecated)")
      .update("rna_Material_draw_update");
#  endif

  srna.add_enum("thickness_mode")
      .items(prop_eevee_thickness_method_items)
      .label("Thickness Mode")
      .description("Approximation used to model the light interactions inside the object")
      .update("rna_Material_draw_update");

  srna.add_bool("use_thickness_from_shadow")
      .sdna("blend_flag", MA_BL_THICKNESS_FROM_SHADOW)
      .label("Thickness From Shadow")
      .description(
          "Use the shadow maps from shadow casting lights "
          "to refine the thickness defined by the material node tree")
      .update("rna_Material_draw_update");

  srna.add_enum("volume_intersection_method")
      .items(prop_eevee_volume_isect_method_items)
      .label("Volume Intersection Method")
      .description("Determines which inner part of the mesh will produce volumetric effect")
      .update("rna_Material_draw_update");

  srna.add_float("max_vertex_displacement", PROP_DISTANCE)
      .sdna("inflate_bounds")
      .range(0.0f, FLT_MAX)
      .label("Max Vertex Displacement")
      .description(
          "The max distance a vertex can be displaced. "
          "Displacements over this threshold may cause visibility issues.")
      .update("rna_Material_draw_update");

  /* For Preview Render */
  srna.add_enum("preview_render_type")
      .sdna("pr_type")
      .items(preview_type_items)
      .label("Preview Render Type")
      .description("Type of preview render")
      .translation_context(BLT_I18NCONTEXT_ID_MATERIAL)
      .update("rna_Material_update_previews");

  srna.add_bool("use_preview_world")
      .sdna("pr_flag", MA_PREVIEW_WORLD)
      .label("Preview World")
      .description("Use the current world background to light the preview render")
      .update("rna_Material_update_previews");

  srna.add_int("pass_index", PROP_UNSIGNED)
      .sdna("index")
      .label("Pass Index")
      .description("Index number for the \"Material Index\" render pass")
      .update(NC_OBJECT, "rna_Material_update");

  /* nodetree */
  srna.add_pointer("node_tree")
      .sdna("nodetree")
      .no_ownership(false)
      .overridable_library()
      .label("Node Tree")
      .description("Node tree for node based materials");

  srna.add_bool("use_nodes")
      .sdna("use_nodes", 1)
      .animatable(false)
      .label("Use Nodes")
      .description("Use shader nodes to render the material")
      .funcs("rna_Material_use_nodes_get", "rna_Material_use_nodes_set")
      .deprecated(
          "Unused but kept for compatibility reasons. Setting the property "
          "has no effect, and getting it always returns True.",
          500,
          600);

  /* common */
  rna_def_animdata_common(srna);
  rna_def_texpaint_slots(brna, srna);

  rna_def_material_display(srna);

  /* grease pencil */
  srna.add_pointer("grease_pencil")
      .sdna("gp_style")
      .label("Grease Pencil Settings")
      .description("Grease Pencil color settings for material");

  srna.add_bool("is_grease_pencil")
      .funcs("rna_is_grease_pencil_get")
      .editable(false)
      .label("Is Grease Pencil")
      .description("True if this material has Grease Pencil data");

  /* line art */
  srna.add_pointer("lineart")
      .never_null()
      .sdna("lineart")
      .label("Line Art Settings")
      .description("Line Art settings for material");

  rna_def_material_greasepencil(brna);
  rna_def_material_lineart(brna);

  RNA_api_material(srna);
}

static void rna_def_texture_slots(BlenderRNA *brna,
                                  rna::CollectionPropertyBuilder cprop,
                                  const char *structname,
                                  const char *structname_slots)
{

  cprop.srna(structname_slots);
  rna::StructBuilder srna = rna::add_struct(brna, structname_slots);
  srna.sdna("ID").label("Texture Slots").description("Collection of texture slots");

  /* functions */
  rna::FunctionBuilder func = srna.add_function("add", "rna_mtex_texture_slots_add");
  func.use_self_id().use_context().use_reports().no_self();
  func.add_pointer("mtex")
      .struct_type(structname)
      .label("")
      .description("The newly initialized mtex")
      .never_null()
      .function_return();

  func = srna.add_function("create", "rna_mtex_texture_slots_create");
  func.use_self_id().use_context().use_reports().no_self();
  func.add_int("index")
      .label("Index")
      .description("Slot index to initialize")
      .range(0, INT_MAX)
      .required();
  func.add_pointer("mtex")
      .struct_type(structname)
      .label("")
      .description("The newly initialized mtex")
      .never_null()
      .function_return();

  func = srna.add_function("clear", "rna_mtex_texture_slots_clear");
  func.use_self_id().use_context().use_reports().no_self();
  func.add_int("index")
      .label("Index")
      .description("Slot index to clear")
      .range(0, INT_MAX)
      .required();
}

void rna_def_mtex_common(BlenderRNA *brna,
                         rna::StructBuilder srna,
                         const char *begin,
                         const char *activeget,
                         const char *activeset,
                         const char *activeeditable,
                         const char *structname,
                         const char *structname_slots,
                         const char *update,
                         const char *update_index)
{
  PropertyRNA *prop;

  /* mtex */
  prop = srna.add_collection("texture_slots")
             .struct_type(structname)
             .funcs(begin,
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_iterator_array_dereference_get")
             .label("Textures")
             .description("Texture slots defining the mapping and influence of textures");
  rna_def_texture_slots(brna, prop, structname, structname_slots);

  rna::PointerPropertyBuilder prop_active =
      srna.add_pointer("active_texture").struct_type("Texture").editable().id_refcount();
  if (activeeditable) {
    prop_active.editable_func(activeeditable);
  }
  prop_active.funcs(activeget, activeset)
      .label("Active Texture")
      .description("Active texture slot being displayed")
      .update(NC_MATERIAL | ND_SHADING_LINKS, update);

  srna.add_int("active_texture_index", PROP_UNSIGNED)
      .sdna("texact")
      .range(0, MAX_MTEX - 1)
      .label("Active Texture Index")
      .description("Index of active texture slot")
      .update(NC_MATERIAL | ND_SHADING_LINKS, update_index);
}

static void rna_def_tex_slot(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "TexPaintSlot");
  srna.label("Texture Paint Slot")
      .description("Slot that contains information about texture painting");

  srna.add_string("name")
      .editable(false)
      .funcs("rna_TexPaintSlot_name_get", "rna_TexPaintSlot_name_length")
      .label("Name")
      .description("Name of the slot")
      .name_property();

  srna.add_int("icon_value")
      .editable(false)
      .funcs("rna_TexPaintSlot_icon_get")
      .label("Icon")
      .description("Paint slot icon");

  srna.add_string("uv_layer")
      .maxlength(MAX_CUSTOMDATA_LAYER_NAME_NO_PREFIX) /* Else it uses the pointer size! */
      .sdna("uvname")
      .funcs("rna_TexPaintSlot_uv_layer_get",
             "rna_TexPaintSlot_uv_layer_length",
             "rna_TexPaintSlot_uv_layer_set")
      .label("UV Map")
      .description("Name of UV map")
      .update(NC_GEOM | ND_DATA, "rna_Material_update");

  srna.add_bool("is_valid")
      .sdna("valid", 1)
      .editable(false)
      .label("Valid")
      .description("Slot has a valid image and UV map");
}

void rna_def_texpaint_slots(BlenderRNA *brna, rna::StructBuilder srna)
{
  rna_def_tex_slot(brna);

  /* mtex */
  srna.add_collection("texture_paint_images")
      .sdna("texpaintslot")
      .funcs("rna_Material_texpaint_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_dereference_get")
      .struct_type("Image")
      .label("Texture Slot Images")
      .description("Texture images used for texture painting");

  srna.add_collection("texture_paint_slots")
      .funcs("rna_Material_texpaint_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get")
      .struct_type("TexPaintSlot")
      .label("Texture Slots")
      .description("Texture slots defining the mapping and influence of textures");

  srna.add_int("paint_active_slot", PROP_UNSIGNED)
      .range(0, SHRT_MAX)
      .label("Active Paint Texture Index")
      .description("Index of active texture paint slot")
      .context_update()
      .update(NC_MATERIAL | ND_SHADING_LINKS, "rna_Material_active_paint_texture_index_update");

  srna.add_int("paint_clone_slot", PROP_UNSIGNED)
      .range(0, SHRT_MAX)
      .label("Clone Paint Texture Index")
      .description("Index of clone texture paint slot")
      .update(NC_MATERIAL | ND_SHADING_LINKS);
}

}  // namespace blender

#endif
