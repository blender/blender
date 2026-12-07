/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cfloat>
#include <cstdlib>

#include "DNA_texture_types.h"

#include "BKE_paint.hh"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "WM_api.hh"
#include "WM_types.hh"

namespace blender {

const EnumPropertyItem rna_enum_texture_type_items[] = {
    {0, "NONE", 0, "None", ""},
    {TEX_BLEND, "BLEND", ICON_TEXTURE, "Blend", "Procedural - create a ramp texture"},
    {TEX_CLOUDS,
     "CLOUDS",
     ICON_TEXTURE,
     "Clouds",
     "Procedural - create a cloud-like fractal noise texture"},
    {TEX_DISTNOISE,
     "DISTORTED_NOISE",
     ICON_TEXTURE,
     "Distorted Noise",
     "Procedural - noise texture distorted by two noise algorithms"},
    {TEX_IMAGE,
     "IMAGE",
     ICON_IMAGE_DATA,
     "Image or Movie",
     "Allow for images or movies to be used as textures"},
    {TEX_MAGIC,
     "MAGIC",
     ICON_TEXTURE,
     "Magic",
     "Procedural - color texture based on trigonometric functions"},
    {TEX_MARBLE,
     "MARBLE",
     ICON_TEXTURE,
     "Marble",
     "Procedural - marble-like noise texture with wave generated bands"},
    {TEX_MUSGRAVE,
     "MUSGRAVE",
     ICON_TEXTURE,
     "Musgrave",
     "Procedural - highly flexible fractal noise texture"},
    {TEX_NOISE,
     "NOISE",
     ICON_TEXTURE,
     "Noise",
     "Procedural - random noise, gives a different result every time, for every frame, for every "
     "pixel"},
    {TEX_STUCCI, "STUCCI", ICON_TEXTURE, "Stucci", "Procedural - create a fractal noise texture"},
    {TEX_VORONOI,
     "VORONOI",
     ICON_TEXTURE,
     "Voronoi",
     "Procedural - create cell-like patterns based on Worley noise"},
    {TEX_WOOD,
     "WOOD",
     ICON_TEXTURE,
     "Wood",
     "Procedural - wave generated bands or rings, with optional noise"},
    {0, nullptr, 0, nullptr, nullptr},
};

#ifndef RNA_RUNTIME
static const EnumPropertyItem blend_type_items[] = {
    {MTEX_BLEND, "MIX", 0, "Mix", ""},
    RNA_ENUM_ITEM_SEPR,
    {MTEX_DARK, "DARKEN", 0, "Darken", ""},
    {MTEX_MUL, "MULTIPLY", 0, "Multiply", ""},
    RNA_ENUM_ITEM_SEPR,
    {MTEX_LIGHT, "LIGHTEN", 0, "Lighten", ""},
    {MTEX_SCREEN, "SCREEN", 0, "Screen", ""},
    {MTEX_ADD, "ADD", 0, "Add", ""},
    RNA_ENUM_ITEM_SEPR,
    {MTEX_OVERLAY, "OVERLAY", 0, "Overlay", ""},
    {MTEX_SOFT_LIGHT, "SOFT_LIGHT", 0, "Soft Light", ""},
    {MTEX_LIN_LIGHT, "LINEAR_LIGHT", 0, "Linear Light", ""},
    RNA_ENUM_ITEM_SEPR,
    {MTEX_DIFF, "DIFFERENCE", 0, "Difference", ""},
    {MTEX_SUB, "SUBTRACT", 0, "Subtract", ""},
    {MTEX_DIV, "DIVIDE", 0, "Divide", ""},
    RNA_ENUM_ITEM_SEPR,
    {MTEX_BLEND_HUE, "HUE", 0, "Hue", ""},
    {MTEX_BLEND_SAT, "SATURATION", 0, "Saturation", ""},
    {MTEX_BLEND_COLOR, "COLOR", 0, "Color", ""},
    {MTEX_BLEND_VAL, "VALUE", 0, "Value", ""},
    {0, nullptr, 0, nullptr, nullptr},
};
#endif

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "DNA_particle_types.h"

#  include "MEM_guardedalloc.h"

#  include "RNA_access.hh"

#  include "BLI_string.hh"

#  include "BKE_brush.hh"
#  include "BKE_colorband.hh"
#  include "BKE_context.hh"
#  include "BKE_image.hh"
#  include "BKE_main.hh"
#  include "BKE_main_invariants.hh"
#  include "BKE_node_legacy_types.hh"
#  include "BKE_node_runtime.hh"
#  include "BKE_node_tree_update.hh"
#  include "BKE_texture.h"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "ED_node.hh"
#  include "ED_render.hh"

namespace blender {

static StructRNA *rna_Texture_refine(PointerRNA *ptr)
{
  Tex *tex = static_cast<Tex *>(ptr->data);

  switch (tex->type) {
    case TEX_BLEND:
      return RNA_BlendTexture;
    case TEX_CLOUDS:
      return RNA_CloudsTexture;
    case TEX_DISTNOISE:
      return RNA_DistortedNoiseTexture;
    case TEX_IMAGE:
      return RNA_ImageTexture;
    case TEX_MAGIC:
      return RNA_MagicTexture;
    case TEX_MARBLE:
      return RNA_MarbleTexture;
    case TEX_MUSGRAVE:
      return RNA_MusgraveTexture;
    case TEX_NOISE:
      return RNA_NoiseTexture;
    case TEX_STUCCI:
      return RNA_StucciTexture;
    case TEX_VORONOI:
      return RNA_VoronoiTexture;
    case TEX_WOOD:
      return RNA_WoodTexture;
    default:
      return RNA_Texture;
  }
}

static void rna_Texture_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  if (GS(id->name) == ID_TE) {
    Tex *tex = id_cast<Tex *>(ptr->owner_id);

    DEG_id_tag_update(&tex->id, 0);
    DEG_id_tag_update(&tex->id, ID_RECALC_EDITORS);
    WM_main_add_notifier(NC_TEXTURE, tex);
    WM_main_add_notifier(NC_MATERIAL | ND_SHADING_DRAW, nullptr);
  }
  else if (GS(id->name) == ID_NT) {
    bNodeTree *ntree = id_cast<bNodeTree *>(ptr->owner_id);
    BKE_main_ensure_invariants(*bmain, ntree->id);
  }
}

static void rna_Texture_mapping_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;
  TexMapping *texmap = static_cast<TexMapping *>(ptr->data);
  BKE_texture_mapping_init(texmap);

  if (GS(id->name) == ID_NT) {
    bNodeTree *ntree = id_cast<bNodeTree *>(ptr->owner_id);
    /* Try to find and tag the node that this #TexMapping belongs to. */
    for (bNode *node : ntree->all_nodes()) {
      /* This assumes that the #TexMapping is stored at the beginning of the node storage. This is
       * generally true, see #NodeTexBase. If the assumption happens to be false, there might be a
       * missing update. */
      if (node->storage == texmap) {
        BKE_ntree_update_tag_node_property(ntree, node);
      }
    }
  }

  rna_Texture_update(bmain, scene, ptr);
}

static void rna_Color_mapping_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  /* nothing to do */
}

/* Used for Texture Properties, used (also) for/in Nodes */
static void rna_Texture_nodes_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Tex *tex = id_cast<Tex *>(ptr->owner_id);

  DEG_id_tag_update(&tex->id, 0);
  DEG_id_tag_update(&tex->id, ID_RECALC_EDITORS);
  WM_main_add_notifier(NC_TEXTURE | ND_NODES, tex);
}

static void rna_Texture_type_set(PointerRNA *ptr, int value)
{
  Tex *tex = static_cast<Tex *>(ptr->data);

  BKE_texture_type_set(tex, eTex_Type(value));
}

void rna_TextureSlotTexture_update(bContext *C, PointerRNA *ptr)
{
  DEG_relations_tag_update(CTX_data_main(C));
  rna_TextureSlot_update(C, ptr);
}

void rna_TextureSlot_update(bContext *C, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  DEG_id_tag_update(id, 0);

  switch (GS(id->name)) {
    case ID_MA:
      WM_main_add_notifier(NC_MATERIAL | ND_SHADING, id);
      WM_main_add_notifier(NC_MATERIAL | ND_SHADING_DRAW, id);
      break;
    case ID_WO:
      WM_main_add_notifier(NC_WORLD, id);
      break;
    case ID_LA:
      WM_main_add_notifier(NC_LAMP | ND_LIGHTING, id);
      WM_main_add_notifier(NC_LAMP | ND_LIGHTING_DRAW, id);
      break;
    case ID_BR: {
      Scene *scene = CTX_data_scene(C);
      MTex *mtex = static_cast<MTex *>(ptr->data);
      bke::paint::invalidate_overlay_tex(*scene, mtex->tex);
      BKE_brush_tag_unsaved_changes(reinterpret_cast<Brush *>(id));
      WM_main_add_notifier(NC_BRUSH, id);
      break;
    }
    case ID_LS:
      WM_main_add_notifier(NC_LINESTYLE, id);
      break;
    case ID_PA: {
      MTex *mtex = static_cast<MTex *>(ptr->data);
      int recalc = ID_RECALC_GEOMETRY;

      if (mtex->mapto & PAMAP_INIT) {
        recalc |= ID_RECALC_PSYS_RESET;
      }
      if (mtex->mapto & PAMAP_CHILD) {
        recalc |= ID_RECALC_PSYS_CHILD;
      }

      DEG_id_tag_update(id, recalc);
      WM_main_add_notifier(NC_OBJECT | ND_PARTICLE | NA_EDITED, nullptr);
      break;
    }
    default:
      break;
  }
}

std::optional<std::string> rna_TextureSlot_path(const PointerRNA *ptr)
{
  MTex *mtex = static_cast<MTex *>(ptr->data);

  /* if there is ID-data, resolve the path using the index instead of by name,
   * since the name used is the name of the texture assigned, but the texture
   * may be used multiple times in the same stack
   */
  if (ptr->owner_id) {
    if (GS(ptr->owner_id->name) == ID_BR) {
      return "texture_slot";
    }
    else {
      PropertyRNA *prop;

      /* find the 'textures' property of the ID-struct */
      PointerRNA id_ptr = RNA_id_pointer_create(ptr->owner_id);
      prop = RNA_struct_find_property(&id_ptr, "texture_slots");

      /* get an iterator for this property, and try to find the relevant index */
      if (prop) {
        int index = RNA_property_collection_lookup_index(&id_ptr, prop, ptr);

        if (index != -1) {
          return fmt::format("texture_slots[{}]", index);
        }
      }
    }
  }

  /* this is a compromise for the remaining cases... */
  if (mtex->tex) {
    char name_esc[(sizeof(mtex->tex->id.name) - 2) * 2];

    BLI_str_escape(name_esc, mtex->tex->id.name + 2);
    return fmt::format("texture_slots[\"{}\"]", name_esc);
  }

  return "texture_slots[0]";
}

static int rna_TextureSlot_name_length(PointerRNA *ptr)
{
  MTex *mtex = static_cast<MTex *>(ptr->data);

  if (mtex->tex) {
    return strlen(mtex->tex->id.name + 2);
  }

  return 0;
}

static void rna_TextureSlot_name_get(PointerRNA *ptr, char *value)
{
  MTex *mtex = static_cast<MTex *>(ptr->data);

  if (mtex->tex) {
    strcpy(value, mtex->tex->id.name + 2);
  }
  else {
    value[0] = '\0';
  }
}

static int rna_TextureSlot_output_node_get(PointerRNA *ptr)
{
  MTex *mtex = static_cast<MTex *>(ptr->data);
  Tex *tex = mtex->tex;
  int cur = mtex->which_output;

  if (tex) {
    bNodeTree *ntree = tex->nodetree;
    bNode *node;
    if (ntree) {
      for (node = ntree->nodes.first(); node; node = node->next) {
        if (node->type_legacy == TEX_NODE_OUTPUT) {
          if (cur == node->custom1) {
            return cur;
          }
        }
      }
    }
  }

  mtex->which_output = 0;
  return 0;
}

static const EnumPropertyItem *rna_TextureSlot_output_node_itemf(bContext * /*C*/,
                                                                 PointerRNA *ptr,
                                                                 PropertyRNA * /*prop*/,
                                                                 bool *r_free)
{
  MTex *mtex = static_cast<MTex *>(ptr->data);
  Tex *tex = mtex->tex;
  EnumPropertyItem *item = nullptr;
  int totitem = 0;

  if (tex) {
    bNodeTree *ntree = tex->nodetree;
    if (ntree) {
      EnumPropertyItem tmp = {0, "", 0, "", ""};
      bNode *node;

      tmp.value = 0;
      tmp.name = "Not Specified";
      tmp.identifier = "NOT_SPECIFIED";
      RNA_enum_item_add(&item, &totitem, &tmp);

      for (node = ntree->nodes.first(); node; node = node->next) {
        if (node->type_legacy == TEX_NODE_OUTPUT) {
          tmp.value = node->custom1;
          tmp.name = (static_cast<TexNodeOutput *>(node->storage))->name;
          tmp.identifier = tmp.name;
          RNA_enum_item_add(&item, &totitem, &tmp);
        }
      }
    }
  }

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

static void rna_Texture_use_color_ramp_set(PointerRNA *ptr, bool value)
{
  Tex *tex = static_cast<Tex *>(ptr->data);

  if (value) {
    tex->flag |= TEX_COLORBAND;
  }
  else {
    tex->flag &= ~TEX_COLORBAND;
  }

  if ((tex->flag & TEX_COLORBAND) && tex->coba == nullptr) {
    tex->coba = BKE_colorband_add(false);
  }
}

static void rna_Texture_use_nodes_update(bContext *C, PointerRNA *ptr)
{
  Tex *tex = static_cast<Tex *>(ptr->data);

  if (tex->use_nodes) {
    tex->type = eTex_Type{};

    if (tex->nodetree == nullptr) {
      ED_node_texture_default(C, tex);
    }
  }

  rna_Texture_nodes_update(CTX_data_main(C), CTX_data_scene(C), ptr);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_texmapping(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_mapping_items[] = {
      {MTEX_FLAT, "FLAT", 0, "Flat", "Map X and Y coordinates directly"},
      {MTEX_CUBE, "CUBE", 0, "Cube", "Map using the normal vector"},
      {MTEX_TUBE, "TUBE", 0, "Tube", "Map with Z as central axis"},
      {MTEX_SPHERE, "SPHERE", 0, "Sphere", "Map with Z as central axis"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_xyz_mapping_items[] = {
      {0, "NONE", 0, "None", ""},
      {1, "X", 0, "X", ""},
      {2, "Y", 0, "Y", ""},
      {3, "Z", 0, "Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "TexMapping");
  srna.label("Texture Mapping").description("Texture coordinate mapping settings");

  srna.add_enum("vector_type")
      .sdna("type")
      .items(rna_enum_mapping_type_items)
      .label("Type")
      .description("Type of vector that the mapping transforms")
      .update("rna_Texture_mapping_update");

  srna.add_float_array("translation", 3, PROP_TRANSLATION)
      .sdna("loc")
      .label("Location")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Texture_mapping_update");

  /* Not PROP_XYZ, this is now in radians, no more degrees */
  srna.add_float_array("rotation", 3, PROP_EULER)
      .sdna("rot")
      .label("Rotation")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(100)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Texture_mapping_update");

  srna.add_float_array("scale", 3, PROP_XYZ)
      .sdna("size")
      .proportional()
      .label("Scale")
      .update("rna_Texture_mapping_update");

  srna.add_float_array("min", 3, PROP_XYZ)
      .sdna("min")
      .label("Minimum")
      .description("Minimum value for clipping")
      .update("rna_Texture_mapping_update");

  srna.add_float_array("max", 3, PROP_XYZ)
      .sdna("max")
      .label("Maximum")
      .description("Maximum value for clipping")
      .update("rna_Texture_mapping_update");

  srna.add_bool("use_min")
      .sdna("flag", TEXMAP_CLIP_MIN)
      .label("Has Minimum")
      .description("Whether to use minimum clipping value")
      .update("rna_Texture_mapping_update");

  srna.add_bool("use_max")
      .sdna("flag", TEXMAP_CLIP_MAX)
      .label("Has Maximum")
      .description("Whether to use maximum clipping value")
      .update("rna_Texture_mapping_update");

  srna.add_enum("mapping_x")
      .sdna("projx")
      .items(prop_xyz_mapping_items)
      .label("X Mapping")
      .update("rna_Texture_mapping_update");

  srna.add_enum("mapping_y")
      .sdna("projy")
      .items(prop_xyz_mapping_items)
      .label("Y Mapping")
      .update("rna_Texture_mapping_update");

  srna.add_enum("mapping_z")
      .sdna("projz")
      .items(prop_xyz_mapping_items)
      .label("Z Mapping")
      .update("rna_Texture_mapping_update");

  srna.add_enum("mapping")
      .items(prop_mapping_items)
      .label("Mapping")
      .translation_context(BLT_I18NCONTEXT_ID_IMAGE)
      .update("rna_Texture_mapping_update");
}

static void rna_def_colormapping(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ColorMapping");
  srna.label("Color Mapping").description("Color mapping settings");

  srna.add_bool("use_color_ramp")
      .sdna("flag", COLORMAP_USE_RAMP)
      .label("Use Color Ramp")
      .description("Toggle color ramp operations")
      .update("rna_Color_mapping_update");

  srna.add_pointer("color_ramp")
      .never_null()
      .sdna("coba")
      .struct_type("ColorRamp")
      .label("Color Ramp")
      .update("rna_Color_mapping_update");

  srna.add_float("brightness")
      .sdna("bright")
      .range(0, 2)
      .step(1)
      .label("Brightness")
      .description("Adjust the brightness of the texture")
      .update("rna_Color_mapping_update");

  srna.add_float("contrast")
      .range(0.0, 5)
      .step(1)
      .label("Contrast")
      .description("Adjust the contrast of the texture")
      .update("rna_Color_mapping_update");

  srna.add_float("saturation")
      .range(0, 2)
      .step(1)
      .label("Saturation")
      .description("Adjust the saturation of colors in the texture")
      .update("rna_Color_mapping_update");

  srna.add_enum("blend_type")
      .items(blend_type_items)
      .label("Blend Type")
      .description("Mode used to mix with texture output color")
      .translation_context(BLT_I18NCONTEXT_COLOR)
      .update("rna_Color_mapping_update");

  srna.add_float_array("blend_color", 3, PROP_COLOR)
      .label("Color")
      .description("Blend color to mix with texture output color")
      .update("rna_Color_mapping_update");

  srna.add_float("blend_factor").label("Blend Factor").update("rna_Color_mapping_update");
}

static void rna_def_mtex(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "TextureSlot");
  srna.sdna("MTex")
      .label("Texture Slot")
      .description("Texture slot defining the mapping and influence of a texture")
      .path_func("rna_TextureSlot_path")
      .icon(ICON_TEXTURE_DATA);

  srna.add_pointer("texture")
      .sdna("tex")
      .struct_type("Texture")
      .editable()
      .context_update()
      .overridable_library()
      .label("Texture")
      .description("Texture data-block used by this texture slot")
      .update(NC_MATERIAL | ND_SHADING_LINKS, "rna_TextureSlotTexture_update");

  srna.add_string("name")
      .funcs("rna_TextureSlot_name_get", "rna_TextureSlot_name_length")
      .label("Name")
      .description("Texture slot name")
      .editable(false)
      .context_update()
      .name_property()
      .update("rna_TextureSlot_update");

  /* mapping */
  srna.add_float_array("offset", 3, PROP_TRANSLATION)
      .sdna("ofs")
      .soft_range(-10, 10)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .context_update()
      .label("Offset")
      .description("Fine tune of the texture mapping X, Y and Z locations")
      .update("rna_TextureSlot_update");

  srna.add_float_array("scale", 3, PROP_XYZ)
      .sdna("size")
      .proportional()
      .context_update()
      .soft_range(-100, 100)
      .precision(2)
      .label("Size")
      .description("Set scaling for the texture's X, Y and Z sizes")
      .update("rna_TextureSlot_update");

  srna.add_float_array("color", 3, PROP_COLOR)
      .sdna("r")
      .context_update()
      .label("Color")
      .description(
          "Default color for textures that don't return RGB or when RGB to intensity is enabled")
      .update("rna_TextureSlot_update");

  srna.add_enum("blend_type")
      .sdna("blendtype")
      .items(blend_type_items)
      .context_update()
      .label("Blend Type")
      .description("Mode used to apply the texture")
      .translation_context(BLT_I18NCONTEXT_COLOR)
      .update("rna_TextureSlot_update");

  srna.add_float("default_value")
      .sdna("def_var")
      .context_update()
      .soft_range(0, 1)
      .label("Default Value")
      .description("Value to use for Ref, Spec, Amb, Emit, Alpha, RayMir, TransLu and Hard")
      .update("rna_TextureSlot_update");

  srna.add_enum("output_node")
      .sdna("which_output")
      .items(rna_enum_dummy_DEFAULT_items)
      .context_update()
      .funcs("rna_TextureSlot_output_node_get", nullptr, "rna_TextureSlot_output_node_itemf")
      .label("Output Node")
      .description("Which output node to use, for node-based textures")
      .update("rna_TextureSlot_update");
}

static void rna_def_filter_common(rna::StructBuilder srna)
{
  srna.add_float("filter_size")
      .sdna("filtersize")
      .range(0.1, 50.0)
      .step(1)
      .precision(2)
      .label("Filter Size")
      .description("Multiply the filter size used by interpolation")
      .update("rna_Texture_update");
}

static const EnumPropertyItem prop_noise_basis_items[] = {
    {TEX_BLENDER,
     "BLENDER_ORIGINAL",
     0,
     "Blender Original",
     "Noise algorithm - Blender original: Smooth interpolated noise"},
    {TEX_STDPERLIN,
     "ORIGINAL_PERLIN",
     0,
     "Original Perlin",
     "Noise algorithm - Original Perlin: Smooth interpolated noise"},
    {TEX_NEWPERLIN,
     "IMPROVED_PERLIN",
     0,
     "Improved Perlin",
     "Noise algorithm - Improved Perlin: Smooth interpolated noise"},
    {TEX_VORONOI_F1,
     "VORONOI_F1",
     0,
     "Voronoi F1",
     "Noise algorithm - Voronoi F1: Returns distance to the closest feature point"},
    {TEX_VORONOI_F2,
     "VORONOI_F2",
     0,
     "Voronoi F2",
     "Noise algorithm - Voronoi F2: Returns distance to the 2nd closest feature point"},
    {TEX_VORONOI_F3,
     "VORONOI_F3",
     0,
     "Voronoi F3",
     "Noise algorithm - Voronoi F3: Returns distance to the 3rd closest feature point"},
    {TEX_VORONOI_F4,
     "VORONOI_F4",
     0,
     "Voronoi F4",
     "Noise algorithm - Voronoi F4: Returns distance to the 4th closest feature point"},
    {TEX_VORONOI_F2F1, "VORONOI_F2_F1", 0, "Voronoi F2-F1", "Noise algorithm - Voronoi F1-F2"},
    {TEX_VORONOI_CRACKLE,
     "VORONOI_CRACKLE",
     0,
     "Voronoi Crackle",
     "Noise algorithm - Voronoi Crackle: Voronoi tessellation with sharp edges"},
    {TEX_CELLNOISE,
     "CELL_NOISE",
     0,
     "Cell Noise",
     "Noise algorithm - Cell Noise: Square cell tessellation"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem prop_noise_type[] = {
    {TEX_NOISESOFT, "SOFT_NOISE", 0, "Soft", "Generate soft noise (smooth transitions)"},
    {TEX_NOISEPERL, "HARD_NOISE", 0, "Hard", "Generate hard noise (sharp transitions)"},
    {0, nullptr, 0, nullptr, nullptr},
};

static void rna_def_texture_clouds(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_clouds_stype[] = {
      {TEX_DEFAULT, "GRAYSCALE", 0, "Grayscale", ""},
      {TEX_COLOR, "COLOR", 0, "Color", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "CloudsTexture", "Texture");
  srna.label("Clouds Texture").description("Procedural noise texture").sdna("Tex");

  srna.add_float("noise_scale")
      .sdna("noisesize")
      .range(0.0001, FLT_MAX)
      .soft_range(0.0001, 2)
      .step(1)
      .precision(2)
      .label("Noise Size")
      .description("Scaling for noise input")
      .update("rna_Texture_update");

  srna.add_int("noise_depth")
      .sdna("noisedepth")
      .range(0, 30)
      .soft_range(0, 24)
      .label("Noise Depth")
      .description("Depth of the cloud calculation")
      .update("rna_Texture_nodes_update");

  srna.add_enum("noise_basis")
      .sdna("noisebasis")
      .items(prop_noise_basis_items)
      .label("Noise Basis")
      .description("Noise basis used for turbulence")
      .update("rna_Texture_nodes_update");

  srna.add_enum("noise_type")
      .sdna("noisetype")
      .items(prop_noise_type)
      .label("Noise Type")
      .update("rna_Texture_nodes_update");

  srna.add_enum("cloud_type")
      .sdna("stype")
      .items(prop_clouds_stype)
      .label("Color")
      .description("Determine whether Noise returns grayscale or RGB values")
      .update("rna_Texture_nodes_update");

  srna.add_float("nabla")
      .range(0.001, 0.1)
      .step(1)
      .precision(2)
      .label("Nabla")
      .description("Size of derivative offset used for calculating normal")
      .update("rna_Texture_update");
}

static void rna_def_texture_wood(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_wood_stype[] = {
      {TEX_BAND, "BANDS", 0, "Bands", "Use standard wood texture in bands"},
      {TEX_RING, "RINGS", 0, "Rings", "Use wood texture in rings"},
      {TEX_BANDNOISE, "BANDNOISE", 0, "Band Noise", "Add noise to standard wood"},
      {TEX_RINGNOISE, "RINGNOISE", 0, "Ring Noise", "Add noise to rings"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_wood_noisebasis2[] = {
      {TEX_SIN, "SIN", 0, "Sine", "Use a sine wave to produce bands"},
      {TEX_SAW, "SAW", 0, "Saw", "Use a saw wave to produce bands"},
      {TEX_TRI, "TRI", 0, "Tri", "Use a triangle wave to produce bands"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "WoodTexture", "Texture");
  srna.label("Wood Texture").description("Procedural noise texture").sdna("Tex");

  srna.add_float("noise_scale")
      .sdna("noisesize")
      .range(0.0001, FLT_MAX)
      .soft_range(0.0001, 2)
      .step(1)
      .precision(2)
      .label("Noise Size")
      .description("Scaling for noise input")
      .update("rna_Texture_update");

  srna.add_float("turbulence")
      .sdna("turbul")
      .range(0.0001, FLT_MAX)
      .soft_range(0.0001, 200)
      .precision(2)
      .label("Turbulence")
      .description("Turbulence of the bandnoise and ringnoise types")
      .update("rna_Texture_update");

  srna.add_enum("noise_basis")
      .sdna("noisebasis")
      .items(prop_noise_basis_items)
      .label("Noise Basis")
      .description("Noise basis used for turbulence")
      .update("rna_Texture_nodes_update");

  srna.add_enum("noise_type")
      .sdna("noisetype")
      .items(prop_noise_type)
      .label("Noise Type")
      .update("rna_Texture_nodes_update");

  srna.add_enum("wood_type")
      .sdna("stype")
      .items(prop_wood_stype)
      .label("Pattern")
      .translation_context(BLT_I18NCONTEXT_ID_TEXTURE)
      .update("rna_Texture_nodes_update");

  srna.add_enum("noise_basis_2")
      .sdna("noisebasis2")
      .items(prop_wood_noisebasis2)
      .label("Noise Basis 2")
      .update("rna_Texture_nodes_update");

  srna.add_float("nabla")
      .range(0.001, 0.1)
      .step(1)
      .precision(2)
      .label("Nabla")
      .description("Size of derivative offset used for calculating normal")
      .update("rna_Texture_update");
}

static void rna_def_texture_marble(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_marble_stype[] = {
      {TEX_SOFT, "SOFT", 0, "Soft", "Use soft marble"},
      {TEX_SHARP, "SHARP", 0, "Sharp", "Use more clearly defined marble"},
      {TEX_SHARPER, "SHARPER", 0, "Sharper", "Use very clearly defined marble"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_marble_noisebasis2[] = {
      {TEX_SIN, "SIN", 0, "Sin", "Use a sine wave to produce bands"},
      {TEX_SAW, "SAW", 0, "Saw", "Use a saw wave to produce bands"},
      {TEX_TRI, "TRI", 0, "Tri", "Use a triangle wave to produce bands"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MarbleTexture", "Texture");
  srna.label("Marble Texture").description("Procedural noise texture").sdna("Tex");

  srna.add_float("noise_scale")
      .sdna("noisesize")
      .range(0.0001, FLT_MAX)
      .soft_range(0.0001, 2)
      .step(1)
      .precision(2)
      .label("Noise Size")
      .description("Scaling for noise input")
      .update("rna_Texture_update");

  srna.add_float("turbulence")
      .sdna("turbul")
      .range(0.0001, FLT_MAX)
      .soft_range(0.0001, 200)
      .precision(2)
      .label("Turbulence")
      .description("Turbulence of the bandnoise and ringnoise types")
      .update("rna_Texture_update");

  srna.add_int("noise_depth")
      .sdna("noisedepth")
      .range(0, 30)
      .soft_range(0, 24)
      .label("Noise Depth")
      .description("Depth of the cloud calculation")
      .update("rna_Texture_update");

  srna.add_enum("noise_type")
      .sdna("noisetype")
      .items(prop_noise_type)
      .label("Noise Type")
      .update("rna_Texture_nodes_update");

  srna.add_enum("marble_type")
      .sdna("stype")
      .items(prop_marble_stype)
      .label("Pattern")
      .translation_context(BLT_I18NCONTEXT_ID_TEXTURE)
      .update("rna_Texture_nodes_update");

  srna.add_enum("noise_basis")
      .sdna("noisebasis")
      .items(prop_noise_basis_items)
      .label("Noise Basis")
      .description("Noise basis used for turbulence")
      .update("rna_Texture_nodes_update");

  srna.add_enum("noise_basis_2")
      .sdna("noisebasis2")
      .items(prop_marble_noisebasis2)
      .label("Noise Basis 2")
      .update("rna_Texture_nodes_update");

  srna.add_float("nabla")
      .range(0.001, 0.1)
      .step(1)
      .precision(2)
      .label("Nabla")
      .description("Size of derivative offset used for calculating normal")
      .update("rna_Texture_update");
}

static void rna_def_texture_magic(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MagicTexture", "Texture");
  srna.label("Magic Texture").description("Procedural noise texture").sdna("Tex");

  srna.add_float("turbulence")
      .sdna("turbul")
      .range(0.0001, FLT_MAX)
      .soft_range(0.0001, 200)
      .precision(2)
      .label("Turbulence")
      .description("Turbulence of the noise")
      .update("rna_Texture_update");

  srna.add_int("noise_depth")
      .sdna("noisedepth")
      .range(0, 30)
      .soft_range(0, 24)
      .label("Noise Depth")
      .description("Depth of the noise")
      .update("rna_Texture_update");
}

static void rna_def_texture_blend(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_blend_progression[] = {
      {TEX_LIN, "LINEAR", 0, "Linear", "Create a linear progression"},
      {TEX_QUAD, "QUADRATIC", 0, "Quadratic", "Create a quadratic progression"},
      {TEX_EASE, "EASING", 0, "Easing", "Create a progression easing from one step to the next"},
      {TEX_DIAG, "DIAGONAL", 0, "Diagonal", "Create a diagonal progression"},
      {TEX_SPHERE, "SPHERICAL", 0, "Spherical", "Create a spherical progression"},
      {TEX_HALO,
       "QUADRATIC_SPHERE",
       0,
       "Quadratic Sphere",
       "Create a quadratic progression in the shape of a sphere"},
      {TEX_RAD, "RADIAL", 0, "Radial", "Create a radial progression"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_flip_axis_items[] = {
      {0, "HORIZONTAL", 0, "Horizontal", "No flipping"},
      {TEX_FLIPBLEND, "VERTICAL", 0, "Vertical", "Flip the texture's X and Y axis"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "BlendTexture", "Texture");
  srna.label("Blend Texture").description("Procedural color blending texture").sdna("Tex");

  srna.add_enum("progression")
      .sdna("stype")
      .items(prop_blend_progression)
      .label("Progression")
      .description("Style of the color blending")
      .update("rna_Texture_nodes_update");

  srna.add_enum("use_flip_axis")
      .sdna_bitflag("flag")
      .items(prop_flip_axis_items)
      .label("Flip Axis")
      .description("Flip the texture's X and Y axis")
      .update("rna_Texture_nodes_update");
}

static void rna_def_texture_stucci(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_stucci_stype[] = {
      {TEX_PLASTIC, "PLASTIC", 0, "Plastic", "Use standard stucci"},
      {TEX_WALLIN, "WALL_IN", 0, "Wall In", "Create Dimples"},
      {TEX_WALLOUT, "WALL_OUT", 0, "Wall Out", "Create Ridges"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "StucciTexture", "Texture");
  srna.label("Stucci Texture").description("Procedural noise texture").sdna("Tex");

  srna.add_float("turbulence")
      .sdna("turbul")
      .range(0.0001, FLT_MAX)
      .soft_range(0.0001, 200)
      .precision(2)
      .label("Turbulence")
      .description("Turbulence of the noise")
      .update("rna_Texture_update");

  srna.add_enum("noise_basis")
      .sdna("noisebasis")
      .items(prop_noise_basis_items)
      .label("Noise Basis")
      .description("Noise basis used for turbulence")
      .update("rna_Texture_update");

  srna.add_float("noise_scale")
      .sdna("noisesize")
      .range(0.0001, FLT_MAX)
      .soft_range(0.0001, 2)
      .step(1)
      .precision(2)
      .label("Noise Size")
      .description("Scaling for noise input")
      .update("rna_Texture_update");

  srna.add_enum("noise_type")
      .sdna("noisetype")
      .items(prop_noise_type)
      .label("Noise Type")
      .update("rna_Texture_update");

  srna.add_enum("stucci_type")
      .sdna("stype")
      .items(prop_stucci_stype)
      .label("Pattern")
      .translation_context(BLT_I18NCONTEXT_ID_TEXTURE)
      .update("rna_Texture_update");
}

static void rna_def_texture_noise(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NoiseTexture", "Texture");
  srna.label("Noise Texture").description("Procedural noise texture").sdna("Tex");
}

static void rna_def_texture_image(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_image_extension[] = {
      {TEX_EXTEND, "EXTEND", 0, "Extend", "Extend by repeating edge pixels of the image"},
      {TEX_CLIP, "CLIP", 0, "Clip", "Clip to image size and set exterior pixels as transparent"},
      {TEX_CLIPCUBE,
       "CLIP_CUBE",
       0,
       "Clip Cube",
       "Clip to cubic-shaped area around the image and set exterior pixels as transparent"},
      {TEX_REPEAT, "REPEAT", 0, "Repeat", "Cause the image to repeat horizontally and vertically"},
      {TEX_CHECKER, "CHECKER", 0, "Checker", "Cause the image to repeat in checker board pattern"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ImageTexture", "Texture");
  srna.label("Image Texture").sdna("Tex");

  srna.add_bool("use_interpolation")
      .sdna("imaflag", TEX_INTERPOL)
      .label("Interpolation")
      .description("Interpolate pixels using selected filter")
      .update("rna_Texture_update");

  /* XXX: I think flip_axis should be a generic Texture property,
   * enabled for all the texture types. */
  srna.add_bool("use_flip_axis")
      .sdna("imaflag", TEX_IMAROT)
      .label("Flip Axis")
      .description("Flip the texture's X and Y axis")
      .update("rna_Texture_update");

  srna.add_bool("use_alpha")
      .sdna("imaflag", TEX_USEALPHA)
      .label("Use Alpha")
      .description("Use the alpha channel information in the image")
      .update("rna_Texture_update");

  srna.add_bool("use_calculate_alpha")
      .sdna("imaflag", TEX_CALCALPHA)
      .label("Calculate Alpha")
      .description("Calculate an alpha channel based on RGB values in the image")
      .update("rna_Texture_update");

  srna.add_bool("invert_alpha")
      .sdna("flag", TEX_NEGALPHA)
      .label("Invert Alpha")
      .description("Invert all the alpha values in the image")
      .update("rna_Texture_update");

  rna_def_filter_common(srna);

  srna.add_enum("extension")
      .sdna("extend")
      .items(prop_image_extension)
      .label("Extension")
      .description("How the image is extrapolated past its original bounds")
      .translation_context(BLT_I18NCONTEXT_ID_IMAGE)
      .update("rna_Texture_update");

  srna.add_int("repeat_x")
      .sdna("xrepeat")
      .range(1, 512)
      .label("Repeat X")
      .description("Repetition multiplier in the X direction")
      .update("rna_Texture_update");

  srna.add_int("repeat_y")
      .sdna("yrepeat")
      .range(1, 512)
      .label("Repeat Y")
      .description("Repetition multiplier in the Y direction")
      .update("rna_Texture_update");

  srna.add_bool("use_mirror_x")
      .sdna("flag", TEX_REPEAT_XMIR)
      .label("Mirror X")
      .description("Mirror the image repetition on the X direction")
      .update("rna_Texture_update");

  srna.add_bool("use_mirror_y")
      .sdna("flag", TEX_REPEAT_YMIR)
      .label("Mirror Y")
      .description("Mirror the image repetition on the Y direction")
      .update("rna_Texture_update");

  srna.add_bool("use_checker_odd")
      .sdna("flag", TEX_CHECKER_ODD)
      .label("Checker Odd")
      .description("Odd checker tiles")
      .update("rna_Texture_update");

  srna.add_bool("use_checker_even")
      .sdna("flag", TEX_CHECKER_EVEN)
      .label("Checker Even")
      .description("Even checker tiles")
      .update("rna_Texture_update");

  srna.add_float("checker_distance")
      .sdna("checkerdist")
      .range(0.0, 0.99)
      .step(0.1)
      .precision(2)
      .label("Checker Distance")
      .description("Distance between checker tiles")
      .update("rna_Texture_update");

#  if 0

  /* XXX: did this as an array, but needs better descriptions than "1 2 3 4"
   * perhaps a new sub-type could be added?
   * --I actually used single values for this, maybe change later with a RNA_Rect thing? */
  PropertyRNA *prop = srna.add_float_array("crop_rectangle", 4)
      .sdna("cropxmin")
      .range(-10, 10)
      .label("Crop Rectangle")
      .update("rna_Texture_update");

#  endif

  srna.add_float("crop_min_x")
      .sdna("cropxmin")
      .range(-10.0, 10.0)
      .step(1)
      .precision(2)
      .label("Crop Minimum X")
      .description("Minimum X value to crop the image")
      .update("rna_Texture_update");

  srna.add_float("crop_min_y")
      .sdna("cropymin")
      .range(-10.0, 10.0)
      .step(1)
      .precision(2)
      .label("Crop Minimum Y")
      .description("Minimum Y value to crop the image")
      .update("rna_Texture_update");

  srna.add_float("crop_max_x")
      .sdna("cropxmax")
      .range(-10.0, 10.0)
      .step(1)
      .precision(2)
      .label("Crop Maximum X")
      .description("Maximum X value to crop the image")
      .update("rna_Texture_update");

  srna.add_float("crop_max_y")
      .sdna("cropymax")
      .range(-10.0, 10.0)
      .step(1)
      .precision(2)
      .label("Crop Maximum Y")
      .description("Maximum Y value to crop the image")
      .update("rna_Texture_update");

  srna.add_pointer("image")
      .sdna("ima")
      .struct_type("Image")
      .editable()
      .overridable_library()
      .label("Image")
      .update("rna_Texture_update")
      .funcs(nullptr, nullptr, nullptr, "rna_Image_no_renderresult_or_viewer_poll");

  srna.add_pointer("image_user")
      .never_null()
      .sdna("iuser")
      .label("Image User")
      .description("Parameters defining which layer, pass and frame of the image is displayed")
      .update("rna_Texture_update");

  /* Normal Map */
  srna.add_bool("use_normal_map")
      .sdna("imaflag", TEX_NORMALMAP)
      .label("Normal Map")
      .description("Use image RGB values for normal mapping")
      .update("rna_Texture_update");
}

static void rna_def_texture_musgrave(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_musgrave_type[] = {
      {TEX_MFRACTAL, "MULTIFRACTAL", 0, "Multifractal", "Use Perlin noise as a basis"},
      {TEX_RIDGEDMF,
       "RIDGED_MULTIFRACTAL",
       0,
       "Ridged Multifractal",
       "Use Perlin noise with inflection as a basis"},
      {TEX_HYBRIDMF,
       "HYBRID_MULTIFRACTAL",
       0,
       "Hybrid Multifractal",
       "Use Perlin noise as a basis, with extended controls"},
      {TEX_FBM, "FBM", 0, "fBM", "Fractal Brownian Motion, use Brownian noise as a basis"},
      {TEX_HTERRAIN, "HETERO_TERRAIN", 0, "Hetero Terrain", "Similar to multifractal"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MusgraveTexture", "Texture");
  srna.label("Musgrave").description("Procedural musgrave texture").sdna("Tex");

  srna.add_enum("musgrave_type")
      .sdna("stype")
      .items(prop_musgrave_type)
      .label("Type")
      .description("Fractal noise algorithm")
      .update("rna_Texture_update");

  srna.add_float("dimension_max")
      .sdna("mg_H")
      .range(0.0001, 2)
      .step(1)
      .precision(2)
      .label("Highest Dimension")
      .description("Highest fractal dimension")
      .update("rna_Texture_update");

  srna.add_float("lacunarity")
      .sdna("mg_lacunarity")
      .range(0, 6)
      .step(1)
      .precision(2)
      .label("Lacunarity")
      .description("Gap between successive frequencies")
      .update("rna_Texture_update");

  srna.add_float("octaves")
      .sdna("mg_octaves")
      .range(0, 8)
      .step(1)
      .precision(2)
      .label("Octaves")
      .description("Number of frequencies used")
      .update("rna_Texture_update");

  srna.add_float("offset")
      .sdna("mg_offset")
      .range(0, 6)
      .step(1)
      .precision(2)
      .label("Offset")
      .description("The fractal offset")
      .update("rna_Texture_update");

  srna.add_float("gain")
      .sdna("mg_gain")
      .range(0, 6)
      .step(1)
      .precision(2)
      .label("Gain")
      .description("The gain multiplier")
      .update("rna_Texture_update");

  srna.add_float("noise_intensity")
      .sdna("ns_outscale")
      .range(0, 10)
      .step(1)
      .precision(2)
      .label("Noise Intensity")
      .description("Intensity of the noise")
      .update("rna_Texture_update");

  srna.add_float("noise_scale")
      .sdna("noisesize")
      .range(0.0001, FLT_MAX)
      .soft_range(0.0001, 2)
      .step(1)
      .precision(2)
      .label("Noise Size")
      .description("Scaling for noise input")
      .update("rna_Texture_update");

  srna.add_enum("noise_basis")
      .sdna("noisebasis")
      .items(prop_noise_basis_items)
      .label("Noise Basis")
      .description("Noise basis used for turbulence")
      .update("rna_Texture_update");

  srna.add_float("nabla")
      .range(0.001, 0.1)
      .step(1)
      .precision(2)
      .label("Nabla")
      .description("Size of derivative offset used for calculating normal")
      .update("rna_Texture_update");
}

static void rna_def_texture_voronoi(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_distance_metric_items[] = {
      {TEX_DISTANCE, "DISTANCE", 0, "Actual Distance", "sqrt(x*x+y*y+z*z)"},
      {TEX_DISTANCE_SQUARED, "DISTANCE_SQUARED", 0, "Distance Squared", "(x*x+y*y+z*z)"},
      {TEX_MANHATTAN,
       "MANHATTAN",
       0,
       "Manhattan",
       "The length of the distance in axial directions"},
      {TEX_CHEBYCHEV, "CHEBYCHEV", 0, "Chebychev", "The length of the longest Axial journey"},
      {TEX_MINKOVSKY_HALF, "MINKOVSKY_HALF", 0, "Minkowski 1/2", "Set Minkowski variable to 0.5"},
      {TEX_MINKOVSKY_FOUR, "MINKOVSKY_FOUR", 0, "Minkowski 4", "Set Minkowski variable to 4"},
      {TEX_MINKOVSKY,
       "MINKOVSKY",
       0,
       "Minkowski",
       "Use the Minkowski function to calculate distance "
       "(exponent value determines the shape of the boundaries)"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_coloring_items[] = {
      /* XXX: OK names / descriptions? */
      {TEX_INTENSITY, "INTENSITY", 0, "Intensity", "Only calculate intensity"},
      {TEX_COL1, "POSITION", 0, "Position", "Color cells by position"},
      {TEX_COL2,
       "POSITION_OUTLINE",
       0,
       "Position and Outline",
       "Use position plus an outline based on F2-F1"},
      {TEX_COL3,
       "POSITION_OUTLINE_INTENSITY",
       0,
       "Position, Outline, and Intensity",
       "Multiply position and outline by intensity"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "VoronoiTexture", "Texture");
  srna.label("Voronoi").description("Procedural voronoi texture").sdna("Tex");

  srna.add_float("weight_1")
      .sdna("vn_w1")
      .range(-2, 2)
      .label("Weight 1")
      .description("Voronoi feature weight 1")
      .update("rna_Texture_update");

  srna.add_float("weight_2")
      .sdna("vn_w2")
      .range(-2, 2)
      .label("Weight 2")
      .description("Voronoi feature weight 2")
      .update("rna_Texture_update");

  srna.add_float("weight_3")
      .sdna("vn_w3")
      .range(-2, 2)
      .label("Weight 3")
      .description("Voronoi feature weight 3")
      .update("rna_Texture_update");

  srna.add_float("weight_4")
      .sdna("vn_w4")
      .range(-2, 2)
      .label("Weight 4")
      .description("Voronoi feature weight 4")
      .update("rna_Texture_update");

  srna.add_float("minkovsky_exponent")
      .sdna("vn_mexp")
      .range(0.01, 10)
      .label("Minkowski Exponent")
      .description("Minkowski exponent")
      .update("rna_Texture_update");

  srna.add_enum("distance_metric")
      .sdna("vn_distm")
      .items(prop_distance_metric_items)
      .label("Distance Metric")
      .description("Algorithm used to calculate distance of sample points to feature points")
      .update("rna_Texture_update");

  srna.add_enum("color_mode")
      .sdna("vn_coltype")
      .items(prop_coloring_items)
      .label("Coloring")
      .update("rna_Texture_update");

  srna.add_float("noise_intensity")
      .sdna("ns_outscale")
      .range(0.01, 10)
      .label("Noise Intensity")
      .description("Scales the intensity of the noise")
      .update("rna_Texture_update");

  srna.add_float("noise_scale")
      .sdna("noisesize")
      .range(0.0001, FLT_MAX)
      .soft_range(0.0001, 2)
      .step(1)
      .precision(2)
      .label("Noise Size")
      .description("Scaling for noise input")
      .update("rna_Texture_update");

  srna.add_float("nabla")
      .range(0.001, 0.1)
      .step(1)
      .precision(2)
      .label("Nabla")
      .description("Size of derivative offset used for calculating normal")
      .update("rna_Texture_update");
}

static void rna_def_texture_distorted_noise(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "DistortedNoiseTexture", "Texture");
  srna.label("Distorted Noise").description("Procedural distorted noise texture").sdna("Tex");

  srna.add_float("distortion")
      .sdna("dist_amount")
      .range(0, 10)
      .label("Distortion Amount")
      .description("Amount of distortion")
      .update("rna_Texture_update");

  srna.add_float("noise_scale")
      .sdna("noisesize")
      .range(0.0001, FLT_MAX)
      .soft_range(0.0001, 2)
      .step(1)
      .precision(2)
      .label("Noise Size")
      .description("Scaling for noise input")
      .update("rna_Texture_update");

  srna.add_enum("noise_basis")
      .sdna("noisebasis2")
      .items(prop_noise_basis_items)
      .label("Noise Basis")
      .description("Noise basis used for turbulence")
      .update("rna_Texture_nodes_update");

  srna.add_enum("noise_distortion")
      .sdna("noisebasis")
      .items(prop_noise_basis_items)
      .label("Noise Distortion")
      .description("Noise basis for the distortion")
      .update("rna_Texture_nodes_update");

  srna.add_float("nabla")
      .range(0.001, 0.1)
      .step(1)
      .precision(2)
      .label("Nabla")
      .description("Size of derivative offset used for calculating normal")
      .update("rna_Texture_update");
}

static void rna_def_texture(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "Texture", "ID");
  srna.sdna("Tex")
      .label("Texture")
      .description("Texture data-block used by materials, lights, worlds and brushes")
      .icon(ICON_TEXTURE_DATA)
      .refine_func("rna_Texture_refine");

  srna.add_enum("type")
      // .editable(false)
      .sdna("type")
      .items(rna_enum_texture_type_items)
      .funcs(nullptr, "rna_Texture_type_set")
      .label("Type")
      .update("rna_Texture_update");

  srna.add_bool("use_clamp")
      .sdna_negative("flag", TEX_NO_CLAMP)
      .label("Clamp")
      .description(
          "Set negative texture RGB and intensity values to zero, for some uses "
          "like displacement this option can be disabled to get the full range")
      .update("rna_Texture_update");

  srna.add_bool("use_color_ramp")
      .sdna("flag", TEX_COLORBAND)
      .funcs(nullptr, "rna_Texture_use_color_ramp_set")
      .label("Use Color Ramp")
      .description(
          "Map the texture intensity to the color ramp. "
          "Note that the alpha value is used for image textures, "
          "enable \"Calculate Alpha\" for images without an alpha channel.")
      .update("rna_Texture_update");

  srna.add_pointer("color_ramp")
      .sdna("coba")
      .struct_type("ColorRamp")
      .label("Color Ramp")
      .update("rna_Texture_update");

  srna.add_float("intensity")
      .sdna("bright")
      .range(0, 2)
      .step(1)
      .label("Brightness")
      .description("Adjust the brightness of the texture")
      .update("rna_Texture_update");

  srna.add_float("contrast")
      .range(0.0, 5)
      .step(1)
      .label("Contrast")
      .description("Adjust the contrast of the texture")
      .update("rna_Texture_update");

  srna.add_float("saturation")
      .range(0, 2)
      .step(1)
      .label("Saturation")
      .description("Adjust the saturation of colors in the texture")
      .update("rna_Texture_update");

  /* RGB Factor */
  srna.add_float("factor_red")
      .sdna("rfac")
      .range(0, 2)
      .step(1)
      .label("Factor Red")
      .update("rna_Texture_update");

  srna.add_float("factor_green")
      .sdna("gfac")
      .range(0, 2)
      .step(1)
      .label("Factor Green")
      .update("rna_Texture_update");

  srna.add_float("factor_blue")
      .sdna("bfac")
      .range(0, 2)
      .step(1)
      .label("Factor Blue")
      .update("rna_Texture_update");

  /* Alpha for preview render */
  srna.add_bool("use_preview_alpha")
      .sdna("flag", TEX_PRV_ALPHA)
      .label("Show Alpha")
      .description("Show Alpha in Preview Render")
      .update("rna_Texture_update");

  /* nodetree */
  srna.add_bool("use_nodes")
      .sdna("use_nodes", 1)
      .context_update()
      .label("Use Nodes")
      .description("Make this a node-based texture")
      .update("rna_Texture_use_nodes_update");

  srna.add_pointer("node_tree")
      .sdna("nodetree")
      .no_ownership(false)
      .overridable_library()
      .label("Node Tree")
      .description("Node tree for node-based textures")
      .update("rna_Texture_nodes_update");

  rna_def_animdata_common(srna);

  /* specific types */
  rna_def_texture_clouds(brna);
  rna_def_texture_wood(brna);
  rna_def_texture_marble(brna);
  rna_def_texture_magic(brna);
  rna_def_texture_blend(brna);
  rna_def_texture_stucci(brna);
  rna_def_texture_noise(brna);
  rna_def_texture_image(brna);
  rna_def_texture_musgrave(brna);
  rna_def_texture_voronoi(brna);
  rna_def_texture_distorted_noise(brna);
  /* XXX add more types here. */

  RNA_api_texture(srna);
}

void RNA_def_texture(BlenderRNA *brna)
{
  rna_def_texture(brna);
  rna_def_mtex(brna);
  rna_def_texmapping(brna);
  rna_def_colormapping(brna);
}

}  // namespace blender

#endif
