/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_ID.h"
#include "DNA_material_types.h"

#include "BKE_lib_id.hh"
#include "BKE_library.hh"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "UI_interface_c.hh"

#include "WM_types.hh"

#include "rna_internal.hh"

namespace blender {

/* enum of ID-block types
 * NOTE: need to keep this in line with the other defines for these
 */
const EnumPropertyItem rna_enum_id_type_items[] = {
    {ID_AC, "ACTION", ICON_ACTION, "Action", ""},
    {ID_AR, "ARMATURE", ICON_ARMATURE_DATA, "Armature", ""},
    {ID_BR, "BRUSH", ICON_BRUSH_DATA, "Brush", ""},
    {ID_CF, "CACHEFILE", ICON_FILE, "Cache File", ""},
    {ID_CA, "CAMERA", ICON_CAMERA_DATA, "Camera", ""},
    {ID_GR, "COLLECTION", ICON_OUTLINER_COLLECTION, "Collection", ""},
    {ID_CU_LEGACY, "CURVE", ICON_CURVE_DATA, "Curve", ""},
    {ID_CV, "CURVES", ICON_CURVES_DATA, "Curves", ""},
    {ID_VF, "FONT", ICON_FONT_DATA, "Font", ""},
    {ID_GD_LEGACY, "GREASEPENCIL", ICON_GREASEPENCIL, "Grease Pencil", ""},
    {ID_GP, "GREASEPENCIL_V3", ICON_GREASEPENCIL, "Grease Pencil v3", ""},
    {ID_IM, "IMAGE", ICON_IMAGE_DATA, "Image", ""},
    {ID_KE, "KEY", ICON_SHAPEKEY_DATA, "Key", ""},
    {ID_LT, "LATTICE", ICON_LATTICE_DATA, "Lattice", ""},
    {ID_LI, "LIBRARY", ICON_LIBRARY_DATA_DIRECT, "Library", ""},
    {ID_LA, "LIGHT", ICON_LIGHT_DATA, "Light", ""},
    {ID_LP, "LIGHT_PROBE", ICON_LIGHTPROBE_SPHERE, "Light Probe", ""},
    {ID_LS, "LINESTYLE", ICON_LINE_DATA, "Line Style", ""},
    {ID_MSK, "MASK", ICON_MOD_MASK, "Mask", ""},
    {ID_MA, "MATERIAL", ICON_MATERIAL_DATA, "Material", ""},
    {ID_ME, "MESH", ICON_MESH_DATA, "Mesh", ""},
    {ID_MB, "META", ICON_META_DATA, "Metaball", ""},
    {ID_MC, "MOVIECLIP", ICON_TRACKER, "Movie Clip", ""},
    {ID_NT, "NODETREE", ICON_NODETREE, "Node Tree", ""},
    {ID_OB, "OBJECT", ICON_OBJECT_DATA, "Object", ""},
    {ID_OV, "DYNAMIC_OVERRIDE", ICON_DYNAMIC_OVERRIDE_DATA, "Dynamic Override", ""},
    {ID_PC, "PAINTCURVE", ICON_CURVE_BEZCURVE, "Paint Curve", ""},
    {ID_PAL, "PALETTE", ICON_COLOR, "Palette", ""},
    {ID_PA, "PARTICLE", ICON_PARTICLE_DATA, "Particle", ""},
    {ID_PT, "POINTCLOUD", ICON_POINTCLOUD_DATA, "Point Cloud", ""},
    {ID_SCE, "SCENE", ICON_SCENE_DATA, "Scene", ""},
    {ID_SCR, "SCREEN", ICON_WORKSPACE, "Screen", ""},
    {ID_SO, "SOUND", ICON_SOUND, "Sound", ""},
    {ID_SPK, "SPEAKER", ICON_SPEAKER, "Speaker", ""},
    {ID_TXT, "TEXT", ICON_TEXT, "Text", ""},
    {ID_TE, "TEXTURE", ICON_TEXTURE_DATA, "Texture", ""},
    {ID_VO, "VOLUME", ICON_VOLUME_DATA, "Volume", ""},
    {ID_WM, "WINDOWMANAGER", ICON_WINDOW, "Window Manager", ""},
    {ID_WS, "WORKSPACE", ICON_WORKSPACE, "Workspace", ""},
    {ID_WO, "WORLD", ICON_WORLD_DATA, "World", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_enum_override_library_property_operation_items[] = {
    {LIBOVERRIDE_OP_NOOP,
     "NOOP",
     0,
     "No-Op",
     "Does nothing, prevents adding actual overrides (NOT USED)"},
    {LIBOVERRIDE_OP_REPLACE,
     "REPLACE",
     0,
     "Replace",
     "Replace value of reference by overriding one"},
    {LIBOVERRIDE_OP_ADD,
     "DIFF_ADD",
     0,
     "Differential",
     "Stores and apply difference between reference and local value (NOT USED)"},
    {LIBOVERRIDE_OP_SUBTRACT,
     "DIFF_SUB",
     0,
     "Differential",
     "Stores and apply difference between reference and local value (NOT USED)"},
    {LIBOVERRIDE_OP_MULTIPLY,
     "FACT_MULTIPLY",
     0,
     "Factor",
     "Stores and apply multiplication factor between reference and local value (NOT USED)"},
    {LIBOVERRIDE_OP_INSERT_AFTER,
     "INSERT_AFTER",
     0,
     "Insert After",
     "Insert a new item into collection after the one referenced in "
     "subitem_reference_name/_id or _index"},
    {LIBOVERRIDE_OP_INSERT_BEFORE,
     "INSERT_BEFORE",
     0,
     "Insert Before",
     "Insert a new item into collection before the one referenced in "
     "subitem_reference_name/_id or _index (NOT USED)"},
    {LIBOVERRIDE_OP_CUSTOM,
     "CUSTOM",
     0,
     "Custom",
     "Custom operation, specific to a RNA property, and handled through dedicated callbacks (used "
     "in specific cases, e.g. to handle data not actually exposed in RNA)"},
    {0, nullptr, 0, nullptr, nullptr},
};

/**
 * \note Uses #IDFilterEnumPropertyItem, not EnumPropertyItem, to support 64 bit items.
 */
const IDFilterEnumPropertyItem rna_enum_id_type_filter_items[] = {
    /* Datablocks */
    {FILTER_ID_AC, "filter_action", ICON_ACTION, "Actions", "Show Action data-blocks"},
    {FILTER_ID_AR,
     "filter_armature",
     ICON_ARMATURE_DATA,
     "Armatures",
     "Show Armature data-blocks"},
    {FILTER_ID_BR, "filter_brush", ICON_BRUSH_DATA, "Brushes", "Show Brushes data-blocks"},
    {FILTER_ID_CA, "filter_camera", ICON_CAMERA_DATA, "Cameras", "Show Camera data-blocks"},
    {FILTER_ID_CF, "filter_cachefile", ICON_FILE, "Cache Files", "Show Cache File data-blocks"},
    {FILTER_ID_CU_LEGACY, "filter_curve", ICON_CURVE_DATA, "Curves", "Show Curve data-blocks"},
    {FILTER_ID_GD_LEGACY,
     "filter_annotations",
     ICON_OUTLINER_DATA_GREASEPENCIL,
     "Annotations",
     "Show Annotation data-blocks"},
    {FILTER_ID_GP,
     "filter_grease_pencil",
     ICON_GREASEPENCIL,
     "Grease Pencil",
     "Show Grease Pencil data-blocks"},
    {FILTER_ID_GR, "filter_group", ICON_GROUP, "Collections", "Show Collection data-blocks"},
    {FILTER_ID_OV,
     "filter_dynamic_override",
     ICON_DYNAMIC_OVERRIDE_DATA,
     "Dynamic Overrides",
     "Show Dynamic Override data-blocks"},
    {FILTER_ID_CV,
     "filter_curves",
     ICON_CURVES_DATA,
     "Hair Curves",
     "Show/hide Curves data-blocks"},
    {FILTER_ID_IM, "filter_image", ICON_IMAGE_DATA, "Images", "Show Image data-blocks"},
    {FILTER_ID_LA, "filter_light", ICON_LIGHT_DATA, "Lights", "Show Light data-blocks"},
    {FILTER_ID_LP,
     "filter_light_probe",
     ICON_OUTLINER_DATA_LIGHTPROBE,
     "Light Probes",
     "Show Light Probe data-blocks"},
    {FILTER_ID_LS,
     "filter_linestyle",
     ICON_LINE_DATA,
     "Freestyle Linestyles",
     "Show Freestyle's Line Style data-blocks"},
    {FILTER_ID_LT, "filter_lattice", ICON_LATTICE_DATA, "Lattices", "Show Lattice data-blocks"},
    {FILTER_ID_MA,
     "filter_material",
     ICON_MATERIAL_DATA,
     "Materials",
     "Show Material data-blocks"},
    {FILTER_ID_MB, "filter_metaball", ICON_META_DATA, "Metaballs", "Show Metaball data-blocks"},
    {FILTER_ID_MC,
     "filter_movie_clip",
     ICON_TRACKER,
     "Movie Clips",
     "Show Movie Clip data-blocks"},
    {FILTER_ID_ME, "filter_mesh", ICON_MESH_DATA, "Meshes", "Show Mesh data-blocks"},
    {FILTER_ID_MSK, "filter_mask", ICON_MOD_MASK, "Masks", "Show Mask data-blocks"},
    {FILTER_ID_NT, "filter_node_tree", ICON_NODETREE, "Node Trees", "Show Node Tree data-blocks"},
    {FILTER_ID_OB, "filter_object", ICON_OBJECT_DATA, "Objects", "Show Object data-blocks"},
    {FILTER_ID_PA,
     "filter_particle_settings",
     ICON_PARTICLE_DATA,
     "Particles Settings",
     "Show Particle Settings data-blocks"},
    {FILTER_ID_PAL, "filter_palette", ICON_COLOR, "Palettes", "Show Palette data-blocks"},
    {FILTER_ID_PC,
     "filter_paint_curve",
     ICON_CURVE_BEZCURVE,
     "Paint Curves",
     "Show Paint Curve data-blocks"},
    {FILTER_ID_PT,
     "filter_pointcloud",
     ICON_POINTCLOUD_DATA,
     "Point Clouds",
     "Show/hide Point Cloud data-blocks"},
    {FILTER_ID_SCE, "filter_scene", ICON_SCENE_DATA, "Scenes", "Show Scene data-blocks"},
    {FILTER_ID_SPK, "filter_speaker", ICON_SPEAKER, "Speakers", "Show Speaker data-blocks"},
    {FILTER_ID_SO, "filter_sound", ICON_SOUND, "Sounds", "Show Sound data-blocks"},
    {FILTER_ID_TE, "filter_texture", ICON_TEXTURE_DATA, "Textures", "Show Texture data-blocks"},
    {FILTER_ID_TXT, "filter_text", ICON_TEXT, "Texts", "Show Text data-blocks"},
    {FILTER_ID_VF, "filter_font", ICON_FONT_DATA, "Fonts", "Show Font data-blocks"},
    {FILTER_ID_VO, "filter_volume", ICON_VOLUME_DATA, "Volumes", "Show/hide Volume data-blocks"},
    {FILTER_ID_WO, "filter_world", ICON_WORLD_DATA, "Worlds", "Show World data-blocks"},
    {FILTER_ID_WS,
     "filter_work_space",
     ICON_WORKSPACE,
     "Workspaces",
     "Show workspace data-blocks"},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "DNA_anim_types.h"

#  include "BLI_listbase.hh"
#  include "BLI_math_base_c.hh"
#  include "BLI_string.hh"

#  include "BLT_translation.hh"

#  include "BLO_readfile.hh"

#  include "BKE_anim_data.hh"
#  include "BKE_global.hh" /* XXX, remove me */
#  include "BKE_icons.hh"
#  include "BKE_idprop.hh"
#  include "BKE_idtype.hh"
#  include "BKE_lib_override.hh"
#  include "BKE_lib_query.hh"
#  include "BKE_lib_remap.hh"
#  include "BKE_library.hh"
#  include "BKE_main_invariants.hh"
#  include "BKE_material.hh"
#  include "BKE_preview_image.hh"
#  include "BKE_vfont.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"
#  include "DEG_depsgraph_query.hh"

#  include "ED_asset.hh"

#  include "WM_api.hh"

#  ifdef WITH_PYTHON
#    include "BPY_extern.hh"
#  endif

namespace blender {

void rna_ID_override_library_property_operation_refname_get(PointerRNA *ptr, char *value)
{
  IDOverrideLibraryPropertyOperation *opop = static_cast<IDOverrideLibraryPropertyOperation *>(
      ptr->data);
  strcpy(value, (opop->subitem_reference_name == nullptr) ? "" : opop->subitem_reference_name);
}

int rna_ID_override_library_property_operation_refname_length(PointerRNA *ptr)
{
  IDOverrideLibraryPropertyOperation *opop = static_cast<IDOverrideLibraryPropertyOperation *>(
      ptr->data);
  return (opop->subitem_reference_name == nullptr) ? 0 : strlen(opop->subitem_reference_name);
}

void rna_ID_override_library_property_operation_locname_get(PointerRNA *ptr, char *value)
{
  IDOverrideLibraryPropertyOperation *opop = static_cast<IDOverrideLibraryPropertyOperation *>(
      ptr->data);
  strcpy(value, (opop->subitem_local_name == nullptr) ? "" : opop->subitem_local_name);
}

int rna_ID_override_library_property_operation_locname_length(PointerRNA *ptr)
{
  IDOverrideLibraryPropertyOperation *opop = static_cast<IDOverrideLibraryPropertyOperation *>(
      ptr->data);
  return (opop->subitem_local_name == nullptr) ? 0 : strlen(opop->subitem_local_name);
}

void rna_ID_override_library_property_operation_label_get(PointerRNA *ptr, char *value)
{
  IDOverrideLibraryPropertyOperation *opop = static_cast<IDOverrideLibraryPropertyOperation *>(
      ptr->data);
  strcpy(value, (opop->label == nullptr) ? "" : opop->label);
}

int rna_ID_override_library_property_operation_label_length(PointerRNA *ptr)
{
  IDOverrideLibraryPropertyOperation *opop = static_cast<IDOverrideLibraryPropertyOperation *>(
      ptr->data);
  return (opop->label == nullptr) ? 0 : strlen(opop->label);
}

void rna_ID_override_library_property_operation_tooltip_get(PointerRNA *ptr, char *value)
{
  IDOverrideLibraryPropertyOperation *opop = static_cast<IDOverrideLibraryPropertyOperation *>(
      ptr->data);
  strcpy(value, (opop->tooltip == nullptr) ? "" : opop->tooltip);
}

int rna_ID_override_library_property_operation_tooltip_length(PointerRNA *ptr)
{
  IDOverrideLibraryPropertyOperation *opop = static_cast<IDOverrideLibraryPropertyOperation *>(
      ptr->data);
  return (opop->tooltip == nullptr) ? 0 : strlen(opop->tooltip);
}

/* name functions that ignore the first two ID characters */
void rna_ID_name_get(PointerRNA *ptr, char *value)
{
  ID *id = static_cast<ID *>(ptr->data);
  strcpy(value, id->name + 2);
}

int rna_ID_name_length(PointerRNA *ptr)
{
  ID *id = static_cast<ID *>(ptr->data);
  return strlen(id->name + 2);
}

static int rna_ID_rename(ID *self, Main *bmain, const char *new_name, const int mode)
{
  IDNewNameResult result = BKE_id_rename(*bmain, *self, new_name, IDNewNameMode(mode));
  return int(result.action);
}

void rna_ID_name_set(PointerRNA *ptr, const char *value)
{
  ID *id = static_cast<ID *>(ptr->data);

  rna_ID_rename(id, id->owner_bmain_for_write(), value, int(IDNewNameMode::RenameExistingNever));
}

static const char *rna_ID_not_in_bmain_editable_error = N_(
    "Cannot edit data on non-original data");

static bool rna_ID_editable_if_in_bmain(const ID &id, const char **r_info)
{
  if (!id.owner_bmain()) {
    if (r_info) {
      *r_info = rna_ID_not_in_bmain_editable_error;
    }
    return false;
  }
  return true;
}

int rna_ID_owner_editable_if_in_bmain(const PointerRNA *ptr, const char **r_info)
{
  if (ptr->owner_id && !rna_ID_editable_if_in_bmain(*ptr->owner_id, r_info)) {
    return 0;
  }
  return PROP_EDITABLE;
}

static int rna_ID_name_editable(const PointerRNA *ptr, const char **r_info)
{
  ID *id = static_cast<ID *>(ptr->data);

  /* NOTE: For the time being, allow rename of local liboverrides from the RNA API.
   *       While this is not allowed from the UI, this should work with modern liboverride code,
   *       and could be useful in some cases. */
  if (!ID_IS_EDITABLE(id)) {
    if (r_info) {
      if (ID_IS_PACKED(id)) {
        *r_info = N_("Packed data-blocks cannot be renamed");
      }
      else {
        *r_info = N_("Linked data-blocks cannot be renamed");
      }
    }
    return 0;
  }

  if (GS(id->name) == ID_VF) {
    VFont *vfont = reinterpret_cast<VFont *>(id);
    if (BKE_vfont_is_builtin(vfont)) {
      if (r_info) {
        *r_info = N_("Built-in fonts cannot be renamed");
      }
      return 0;
    }
  }
  if (id->flag & ID_FLAG_EMBEDDED_DATA) {
    if (r_info) {
      *r_info = N_("Embedded data-blocks cannot be renamed");
    }
    return 0;
  }
  if (!rna_ID_editable_if_in_bmain(*id, r_info)) {
    return 0;
  }

  return PROP_EDITABLE;
}

void rna_ID_name_full_get(PointerRNA *ptr, char *value)
{
  ID *id = static_cast<ID *>(ptr->data);
  BKE_id_full_name_get(value, id, 0);
}

int rna_ID_name_full_length(PointerRNA *ptr)
{
  ID *id = static_cast<ID *>(ptr->data);
  char name[MAX_ID_FULL_NAME];
  BKE_id_full_name_get(name, id, 0);
  return strlen(name);
}

static int rna_ID_type_get(PointerRNA *ptr)
{
  ID *id = static_cast<ID *>(ptr->data);
  return GS(id->name);
}

static bool rna_ID_is_evaluated_get(PointerRNA *ptr)
{
  ID *id = static_cast<ID *>(ptr->data);

  return DEG_get_original(id) != id;
}

static PointerRNA rna_ID_original_get(PointerRNA *ptr)
{
  ID *id = static_cast<ID *>(ptr->data);

  return RNA_id_pointer_create(DEG_get_original(id));
}

short RNA_type_to_ID_code(const StructRNA *type)
{
  const StructRNA *base_type = RNA_struct_base_child_of(type, RNA_ID);
  if (base_type == nullptr) [[unlikely]] {
    return 0;
  }
  if (base_type == RNA_Action) {
    return ID_AC;
  }
  if (base_type == RNA_Armature) {
    return ID_AR;
  }
  if (base_type == RNA_Brush) {
    return ID_BR;
  }
  if (base_type == RNA_CacheFile) {
    return ID_CF;
  }
  if (base_type == RNA_Camera) {
    return ID_CA;
  }
  if (base_type == RNA_Curve) {
    return ID_CU_LEGACY;
  }
  if (base_type == RNA_Annotation) {
    return ID_GD_LEGACY;
  }
  if (base_type == RNA_GreasePencil) {
    return ID_GP;
  }
  if (base_type == RNA_Collection) {
    return ID_GR;
  }
  if (base_type == RNA_Image) {
    return ID_IM;
  }
  if (base_type == RNA_Key) {
    return ID_KE;
  }
  if (base_type == RNA_Light) {
    return ID_LA;
  }
  if (base_type == RNA_Library) {
    return ID_LI;
  }
  if (base_type == RNA_FreestyleLineStyle) {
    return ID_LS;
  }
  if (base_type == RNA_Curves) {
    return ID_CV;
  }
  if (base_type == RNA_Lattice) {
    return ID_LT;
  }
  if (base_type == RNA_Material) {
    return ID_MA;
  }
  if (base_type == RNA_MetaBall) {
    return ID_MB;
  }
  if (base_type == RNA_MovieClip) {
    return ID_MC;
  }
  if (base_type == RNA_Mesh) {
    return ID_ME;
  }
  if (base_type == RNA_Mask) {
    return ID_MSK;
  }
  if (base_type == RNA_NodeTree) {
    return ID_NT;
  }
  if (base_type == RNA_Object) {
    return ID_OB;
  }
  if (base_type == RNA_ParticleSettings) {
    return ID_PA;
  }
  if (base_type == RNA_Palette) {
    return ID_PAL;
  }
  if (base_type == RNA_PaintCurve) {
    return ID_PC;
  }
  if (base_type == RNA_PointCloud) {
    return ID_PT;
  }
  if (base_type == RNA_LightProbe) {
    return ID_LP;
  }
  if (base_type == RNA_Scene) {
    return ID_SCE;
  }
  if (base_type == RNA_Screen) {
    return ID_SCR;
  }
  if (base_type == RNA_Sound) {
    return ID_SO;
  }
  if (base_type == RNA_Speaker) {
    return ID_SPK;
  }
  if (base_type == RNA_Texture) {
    return ID_TE;
  }
  if (base_type == RNA_Text) {
    return ID_TXT;
  }
  if (base_type == RNA_VectorFont) {
    return ID_VF;
  }
  if (base_type == RNA_Volume) {
    return ID_VO;
  }
  if (base_type == RNA_WorkSpace) {
    return ID_WS;
  }
  if (base_type == RNA_World) {
    return ID_WO;
  }
  if (base_type == RNA_WindowManager) {
    return ID_WM;
  }
  if (base_type == RNA_DynamicOverride) {
    return ID_OV;
  }

  return 0;
}

StructRNA *ID_code_to_RNA_type(short idcode)
{
  /* NOTE: this switch doesn't use a 'default',
   * so adding new ID's causes a warning. */
  switch (ID_Type(idcode)) {
    case ID_AC:
      return RNA_Action;
    case ID_AR:
      return RNA_Armature;
    case ID_BR:
      return RNA_Brush;
    case ID_CA:
      return RNA_Camera;
    case ID_CF:
      return RNA_CacheFile;
    case ID_CU_LEGACY:
      return RNA_Curve;
    case ID_GD_LEGACY:
      return RNA_Annotation;
    case ID_GP:
      return RNA_GreasePencil;
    case ID_GR:
      return RNA_Collection;
    case ID_CV:
      return RNA_Curves;
    case ID_IM:
      return RNA_Image;
    case ID_KE:
      return RNA_Key;
    case ID_LA:
      return RNA_Light;
    case ID_LI:
      return RNA_Library;
    case ID_LS:
      return RNA_FreestyleLineStyle;
    case ID_LT:
      return RNA_Lattice;
    case ID_MA:
      return RNA_Material;
    case ID_MB:
      return RNA_MetaBall;
    case ID_MC:
      return RNA_MovieClip;
    case ID_ME:
      return RNA_Mesh;
    case ID_MSK:
      return RNA_Mask;
    case ID_NT:
      return RNA_NodeTree;
    case ID_OB:
      return RNA_Object;
    case ID_OV:
      return RNA_DynamicOverride;
    case ID_PA:
      return RNA_ParticleSettings;
    case ID_PAL:
      return RNA_Palette;
    case ID_PC:
      return RNA_PaintCurve;
    case ID_PT:
      return RNA_PointCloud;
    case ID_LP:
      return RNA_LightProbe;
    case ID_SCE:
      return RNA_Scene;
    case ID_SCR:
      return RNA_Screen;
    case ID_SO:
      return RNA_Sound;
    case ID_SPK:
      return RNA_Speaker;
    case ID_TE:
      return RNA_Texture;
    case ID_TXT:
      return RNA_Text;
    case ID_VF:
      return RNA_VectorFont;
    case ID_VO:
      return RNA_Volume;
    case ID_WM:
      return RNA_WindowManager;
    case ID_WO:
      return RNA_World;
    case ID_WS:
      return RNA_WorkSpace;
  }

  return RNA_ID;
}

StructRNA *rna_ID_refine(PointerRNA *ptr)
{
  ID *id = static_cast<ID *>(ptr->data);

  return ID_code_to_RNA_type(GS(id->name));
}

IDProperty **rna_ID_idprops(PointerRNA *ptr)
{
  ID *id = static_cast<ID *>(ptr->data);
  return &id->properties;
}

IDProperty **rna_ID_system_idprops(PointerRNA *ptr)
{
  ID *id = static_cast<ID *>(ptr->data);
  return &id->system_properties;
}

int rna_ID_is_runtime_editable(const PointerRNA *ptr, const char **r_info)
{
  ID *id = static_cast<ID *>(ptr->data);
  /* TODO: This should be abstracted in a BKE function or define, somewhat related to #88555. */
  if (id->tag & (ID_TAG_NO_MAIN | ID_TAG_TEMP_MAIN | ID_TAG_LOCALIZED | ID_TAG_COPIED_ON_EVAL)) {
    *r_info = N_(
        "Cannot edit 'runtime' status of non-blendfile data-blocks, as they are by definition "
        "always runtime");
    return 0;
  }

  return PROP_EDITABLE;
}

bool rna_ID_is_runtime_get(PointerRNA *ptr)
{
  ID *id = static_cast<ID *>(ptr->data);
  /* TODO: This should be abstracted in a BKE function or define, somewhat related to #88555. */
  if (id->tag & (ID_TAG_NO_MAIN | ID_TAG_TEMP_MAIN | ID_TAG_LOCALIZED | ID_TAG_COPIED_ON_EVAL)) {
    return true;
  }

  return (id->tag & ID_TAG_RUNTIME) != 0;
}

bool rna_ID_is_editable_get(PointerRNA *ptr)
{
  ID *id = static_cast<ID *>(ptr->data);
  return ID_IS_EDITABLE(id);
}

void rna_ID_fake_user_set(PointerRNA *ptr, bool value)
{
  ID *id = static_cast<ID *>(ptr->data);

  if (value) {
    id_fake_user_set(id);
  }
  else {
    id_fake_user_clear(id);
  }
}

void rna_ID_extra_user_set(PointerRNA *ptr, bool value)
{
  ID *id = static_cast<ID *>(ptr->data);

  if (value) {
    id_us_ensure_real(id);
  }
  else {
    id_us_clear_real(id);
  }
}

IDProperty **rna_PropertyGroup_idprops(PointerRNA *ptr)
{
  return reinterpret_cast<IDProperty **>(&ptr->data);
}

bool rna_PropertyGroup_unregister(Main *bmain, StructRNA *type)
{
  ui::refresh_for_srna_unregister(bmain, type);
#  ifdef WITH_PYTHON
  /* Ensure that a potential py object representing this RNA type is properly dereferenced. */
  BPY_free_srna_pytype(type);
#  endif

  RNA_struct_free(&RNA_blender_rna_get(), type);
  return true;
}

StructRNA *rna_PropertyGroup_register(Main * /*bmain*/,
                                      ReportList *reports,
                                      void *data,
                                      const char *identifier,
                                      StructValidateFunc validate,
                                      StructCallbackFunc /*call*/,
                                      StructFreeFunc /*free*/)
{
  /* create dummy pointer */
  PointerRNA dummy_ptr = RNA_pointer_create_discrete(nullptr, RNA_PropertyGroup, nullptr);

  /* validate the python class */
  if (validate(&dummy_ptr, data, nullptr) != 0) {
    return nullptr;
  }

  /* NOTE: it looks like there is no length limit on the srna id since its
   * just a char pointer, but take care here, also be careful that python
   * owns the string pointer which it could potentially free while blender
   * is running. */
  if (BLI_strnlen(identifier, MAX_IDPROP_NAME) == MAX_IDPROP_NAME) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Registering id property class: '%s' is too long, maximum length is %d",
                identifier,
                MAX_IDPROP_NAME);
    return nullptr;
  }

  return rna::add_struct(&RNA_blender_rna_get(), identifier, RNA_PropertyGroup); /* XXX */
}

StructRNA *rna_PropertyGroup_refine(PointerRNA *ptr)
{
  return ptr->type;
}

static ID *rna_ID_evaluated_get(ID *id, Depsgraph *depsgraph)
{
  return DEG_get_evaluated(depsgraph, id);
}

static ID *rna_ID_copy(ID *id, Main *bmain, ReportList *reports)
{
  const IDTypeInfo *idtype_info = BKE_idtype_get_info_from_id(id);
  if (idtype_info->flags & IDTYPE_FLAGS_NO_COPY) {
    BKE_reportf(reports, RPT_ERROR, "'%s' data-blocks do not support copying", idtype_info->name);
    return nullptr;
  }

  ID *newid = BKE_id_copy_for_use_in_bmain(bmain, id);

  if (newid != nullptr) {
    id_us_min(newid);
    BKE_main_ensure_invariants(*bmain, *newid);
  }

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return newid;
}

static void rna_ID_asset_mark(ID *id)
{
  if (ed::asset::mark_id(id)) {
    WM_main_add_notifier(NC_ID | NA_EDITED, nullptr);
    WM_main_add_notifier(NC_ASSET | NA_ADDED, nullptr);
  }
}

static void rna_ID_asset_generate_preview(ID *id, bContext *C)
{
  ed::asset::generate_preview(C, id);

  WM_main_add_notifier(NC_ID | NA_EDITED, nullptr);
  WM_main_add_notifier(NC_ASSET | NA_EDITED, nullptr);
}

static void rna_ID_asset_clear(ID *id)
{
  if (ed::asset::clear_id(id)) {
    WM_main_add_notifier(NC_ID | NA_EDITED, nullptr);
    WM_main_add_notifier(NC_ASSET | NA_REMOVED, nullptr);
  }
}

static void rna_ID_asset_data_set(PointerRNA *ptr, PointerRNA value, ReportList *reports)
{
  ID *destination = static_cast<ID *>(ptr->data);

  /* Avoid marking as asset by assigning. This should be done with `.asset_mark()`.
   * This is just for clarity of the API, and to accommodate future changes. */
  if (destination->asset_data == nullptr) {
    BKE_report(reports,
               RPT_ERROR,
               "Asset data can only be assigned to assets. Use asset_mark() to mark as an asset.");
    return;
  }

  const AssetMetaData *asset_data = static_cast<const AssetMetaData *>(value.data);
  if (asset_data == nullptr) {
    /* Avoid clearing the asset data on assets. Un-marking as asset should be done with
     * `.asset_clear()`. This is just for clarity of the API, and to accommodate future changes. */
    BKE_report(reports, RPT_ERROR, "Asset data cannot be None");
    return;
  }

  const bool assigned_ok = ed::asset::copy_to_id(asset_data, destination);
  if (!assigned_ok) {
    BKE_reportf(
        reports, RPT_ERROR, "'%s' is of a type that cannot be an asset", destination->name + 2);
    return;
  }

  WM_main_add_notifier(NC_ASSET | NA_EDITED, nullptr);
  WM_main_add_notifier(NC_ID | NA_EDITED, nullptr);
}

static ID *rna_ID_override_create(ID *id, Main *bmain, bool remap_local_usages)
{
  if (!ID_IS_OVERRIDABLE_LIBRARY(id)) {
    return nullptr;
  }

  if (remap_local_usages) {
    BKE_main_id_tag_all(bmain, ID_TAG_DOIT, true);
  }

  ID *local_id = nullptr;
#  ifdef WITH_PYTHON
  BPy_BEGIN_ALLOW_THREADS;
#  endif

  local_id = BKE_lib_override_library_create_from_id(bmain, id, remap_local_usages);

#  ifdef WITH_PYTHON
  BPy_END_ALLOW_THREADS;
#  endif

  if (remap_local_usages) {
    BKE_main_id_tag_all(bmain, ID_TAG_DOIT, false);
  }

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);
  WM_main_add_notifier(NC_WM | ND_LIB_OVERRIDE_CHANGED, nullptr);

  return local_id;
}

static ID *rna_ID_override_hierarchy_create(ID *id,
                                            Main *bmain,
                                            Scene *scene,
                                            ViewLayer *view_layer,
                                            ID *id_instance_hint,
                                            bool do_fully_editable)
{
  if (!ID_IS_OVERRIDABLE_LIBRARY(id)) {
    return nullptr;
  }

  BKE_main_id_tag_all(bmain, ID_TAG_DOIT, false);

  ID *id_root_override = nullptr;

#  ifdef WITH_PYTHON
  BPy_BEGIN_ALLOW_THREADS;
#  endif

  BKE_lib_override_library_create(bmain,
                                  scene,
                                  view_layer,
                                  nullptr,
                                  id,
                                  id,
                                  id_instance_hint,
                                  &id_root_override,
                                  do_fully_editable);

#  ifdef WITH_PYTHON
  BPy_END_ALLOW_THREADS;
#  endif

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);
  WM_main_add_notifier(NC_WM | ND_LIB_OVERRIDE_CHANGED, nullptr);

  return id_root_override;
}

static void rna_ID_override_library_operations_update(ID *id,
                                                      IDOverrideLibrary * /*override_library*/,
                                                      Main *bmain,
                                                      ReportList *reports)
{
  if (!ID_IS_OVERRIDE_LIBRARY_REAL(id)) {
    BKE_reportf(reports, RPT_ERROR, "ID '%s' isn't an override", id->name);
    return;
  }

  if (ID_IS_LINKED(id)) {
    BKE_reportf(reports, RPT_ERROR, "ID '%s' is linked, cannot edit its overrides", id->name);
    return;
  }

  BKE_lib_override_library_operations_create(bmain, id, nullptr);

  WM_main_add_notifier(NC_WM | ND_LIB_OVERRIDE_CHANGED, nullptr);
}

static void rna_ID_override_library_reset(ID *id,
                                          IDOverrideLibrary * /*override_library*/,
                                          Main *bmain,
                                          ReportList *reports,
                                          bool do_hierarchy,
                                          bool set_system_override)
{
  if (!ID_IS_OVERRIDE_LIBRARY_REAL(id)) {
    BKE_reportf(reports, RPT_ERROR, "ID '%s' isn't an override", id->name);
    return;
  }

  if (do_hierarchy) {
    BKE_lib_override_library_id_hierarchy_reset(bmain, id, set_system_override);
  }
  else {
    BKE_lib_override_library_id_reset(bmain, id, set_system_override);
  }

  WM_main_add_notifier(NC_WM | ND_LIB_OVERRIDE_CHANGED, nullptr);
}

static void rna_ID_override_library_destroy(ID *id,
                                            IDOverrideLibrary * /*override_library*/,
                                            Main *bmain,
                                            ReportList *reports,
                                            bool do_hierarchy)
{
  if (!ID_IS_OVERRIDE_LIBRARY_REAL(id)) {
    BKE_reportf(reports, RPT_ERROR, "ID '%s' isn't an override", id->name);
    return;
  }

  if (do_hierarchy) {
    BKE_lib_override_library_delete(bmain, id);
  }
  else {
    BKE_libblock_remap(bmain, id, id->override_library->reference, ID_REMAP_SKIP_INDIRECT_USAGE);
    BKE_id_delete(bmain, id);
  }

  WM_main_add_notifier(NC_WM | ND_LIB_OVERRIDE_CHANGED, nullptr);
}

static bool rna_ID_override_library_resync(ID *id,
                                           IDOverrideLibrary *override_library,
                                           Main *bmain,
                                           ReportList *reports,
                                           Scene *scene,
                                           ViewLayer *view_layer,
                                           Collection *override_resync_residual_storage,
                                           bool do_hierarchy_enforce,
                                           bool do_whole_hierarchy)
{
  BLI_assert(id->override_library == override_library);

  if (!override_library->hierarchy_root ||
      (override_library->flag & LIBOVERRIDE_FLAG_NO_HIERARCHY) != 0)
  {
    BKE_reportf(
        reports,
        RPT_ERROR_INVALID_INPUT,
        "Data-block '%s' is not a library override, or not part of a library override hierarchy",
        id->name);
    return false;
  }

  ID *id_root = do_whole_hierarchy ? override_library->hierarchy_root : id;
  BlendFileReadReport bf_reports = {};
  bf_reports.reports = reports;

  const bool success = BKE_lib_override_library_resync(bmain,
                                                       scene,
                                                       view_layer,
                                                       id_root,
                                                       override_resync_residual_storage,
                                                       do_hierarchy_enforce,
                                                       &bf_reports);

  WM_main_add_notifier(NC_WM | ND_LIB_OVERRIDE_CHANGED, nullptr);
  return success;
}

static IDOverrideLibraryProperty *rna_ID_override_library_properties_add(
    IDOverrideLibrary *override_library, ReportList *reports, const char rna_path[])
{
  bool created;
  IDOverrideLibraryProperty *result = BKE_lib_override_library_property_get(
      override_library, rna_path, &created);

  if (!created) {
    BKE_report(reports, RPT_DEBUG, "No new override property created, property already exists");
  }

  WM_main_add_notifier(NC_WM | ND_LIB_OVERRIDE_CHANGED, nullptr);
  return result;
}

static void rna_ID_override_library_properties_remove(IDOverrideLibrary *override_library,
                                                      ReportList *reports,
                                                      IDOverrideLibraryProperty *override_property)
{
  if (BLI_findindex(&override_library->properties, override_property) == -1) {
    BKE_report(reports, RPT_ERROR, "Override property cannot be removed");
    return;
  }

  BKE_lib_override_library_property_delete(override_library, override_property);

  WM_main_add_notifier(NC_WM | ND_LIB_OVERRIDE_CHANGED, nullptr);
}

static IDOverrideLibraryPropertyOperation *rna_ID_override_library_property_operations_add(
    IDOverrideLibraryProperty *override_property,
    ReportList *reports,
    int operation,
    const bool use_id,
    const char *subitem_refname,
    const char *subitem_locname,
    ID *subitem_refid,
    ID *subitem_locid,
    int subitem_refindex,
    int subitem_locindex)
{
  bool created;
  bool strict;
  IDOverrideLibraryPropertyOperation *result = BKE_lib_override_library_property_operation_get(
      override_property,
      eID_OverrideLib_Op(operation),
      subitem_refname,
      subitem_locname,
      use_id ? std::optional(subitem_refid) : std::nullopt,
      use_id ? std::optional(subitem_locid) : std::nullopt,
      subitem_refindex,
      subitem_locindex,
      false,
      &strict,
      &created);
  if (!created) {
    BKE_report(reports, RPT_DEBUG, "No new override operation created, operation already exists");
  }

  WM_main_add_notifier(NC_WM | ND_LIB_OVERRIDE_CHANGED, nullptr);
  return result;
}

static void rna_ID_override_library_property_operations_remove(
    IDOverrideLibraryProperty *override_property,
    ReportList *reports,
    IDOverrideLibraryPropertyOperation *override_operation)
{
  if (BLI_findindex(&override_property->operations, override_operation) == -1) {
    BKE_report(reports, RPT_ERROR, "Override operation cannot be removed");
    return;
  }

  BKE_lib_override_library_property_operation_delete(override_property, override_operation);

  WM_main_add_notifier(NC_WM | ND_LIB_OVERRIDE_CHANGED, nullptr);
}

static void rna_ID_deephash_get(PointerRNA *ptr, char *value)
{
  ID *id = ptr->data_as<ID>();
  memcpy(value, id->deep_hash.data, sizeof(id->deep_hash.data));
  value[sizeof(id->deep_hash.data)] = '\0';
}

static int rna_ID_deephash_len(PointerRNA *ptr)
{
  ID *id = ptr->data_as<ID>();
  return sizeof(id->deep_hash.data);
}

static void rna_ID_update_tag(ID *id, Main *bmain, ReportList *reports, int flag)
{
/* XXX, new function for this! */
#  if 0
  if (ob->type == OB_FONT) {
    Curve *cu = ob->data;
    freedisplist(&cu->disp);
    BKE_vfont_to_curve(bmain, sce, ob, FO_EDIT, nullptr);
  }
#  endif

  if (flag == 0) {
    /* pass */
  }
  else {
    int allow_flag = 0;

    /* ensure flag us correct for the type */
    switch (GS(id->name)) {
      case ID_OB:
        /* TODO(sergey): This is kind of difficult to predict since different
         * object types supports different flags. Maybe does not worth checking
         * for this at all. Or maybe let dependency graph to return whether
         * the tag was valid or not. */
        allow_flag = ID_RECALC_ALL;
        break;
/* Could add particle updates later */
#  if 0
      case ID_PA:
        allow_flag = OB_RECALC_ALL | PSYS_RECALC;
        break;
#  endif
      case ID_AC:
        allow_flag = ID_RECALC_ANIMATION;
        break;
      default:
        if (id_can_have_animdata(id)) {
          allow_flag = ID_RECALC_ANIMATION;
        }
    }

    if (flag & ~allow_flag) {
      StructRNA *srna = ID_code_to_RNA_type(GS(id->name));
      BKE_reportf(reports,
                  RPT_ERROR,
                  allow_flag ? N_("%s is not compatible with the specified 'refresh' options") :
                               N_("%s is not compatible with any 'refresh' options"),
                  RNA_struct_identifier(srna));
      return;
    }
  }

  DEG_id_tag_update_ex(bmain, id, flag);
}

static void rna_ID_user_clear(ID *id)
{
  id_fake_user_clear(id);
  id->us = 0; /* don't save */
}

static void rna_ID_user_remap(ID *id, Main *bmain, ID *new_id)
{
  if ((GS(id->name) == GS(new_id->name)) && (id != new_id)) {
    /* For now, do not allow remapping data in linked data from here... */
    BKE_libblock_remap(
        bmain, id, new_id, ID_REMAP_SKIP_INDIRECT_USAGE | ID_REMAP_SKIP_NEVER_NULL_USAGE);

    WM_main_add_notifier(NC_WINDOW, nullptr);
  }
}

static ID *rna_ID_make_local(
    ID *self, Main *bmain, bool /*clear_proxy*/, bool clear_liboverride, bool clear_asset_data)
{
  if (ID_IS_LINKED(self)) {
    int flags = 0;
    if (clear_asset_data) {
      flags |= LIB_ID_MAKELOCAL_ASSET_DATA_CLEAR;
    }

    BKE_lib_id_make_local(bmain, self, flags);
  }
  else if (ID_IS_OVERRIDE_LIBRARY_REAL(self)) {
    BKE_lib_override_library_make_local(bmain, self);
  }

  ID *ret_id = self->newid ? self->newid : self;
  BKE_id_newptr_and_tag_clear(self);

  if (clear_liboverride && ID_IS_OVERRIDE_LIBRARY_REAL(ret_id)) {
    BKE_lib_override_library_make_local(bmain, ret_id);
  }

  return ret_id;
}

static AnimData *rna_ID_animation_data_create(ID *id, Main *bmain)
{
  AnimData *adt = BKE_animdata_ensure_id(id);
  DEG_relations_tag_update(bmain);
  return adt;
}

static void rna_ID_animation_data_free(ID *id, Main *bmain)
{
  BKE_animdata_free(id, true);
  DEG_relations_tag_update(bmain);
}

#  ifdef WITH_PYTHON
void **rna_ID_instance(PointerRNA *ptr)
{
  ID *id = static_cast<ID *>(ptr->data);
  return &id->py_instance;
}
#  endif

static void rna_IDPArray_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  IDProperty *prop = static_cast<IDProperty *>(ptr->data);
  rna_iterator_array_begin(
      iter, ptr, IDP_property_array_get(prop), sizeof(IDProperty), prop->len, 0, nullptr);
}

static int rna_IDPArray_length(PointerRNA *ptr)
{
  IDProperty *prop = static_cast<IDProperty *>(ptr->data);
  return prop->len;
}

bool rna_IDMaterials_assign_int(PointerRNA *ptr, int key, const PointerRNA *assign_ptr)
{
  ID *id = ptr->owner_id;
  Main *bmain = id->owner_bmain_for_write();
  if (!bmain) {
    return false;
  }
  short *totcol = BKE_id_material_len_p(id);
  Material *mat_id = id_cast<Material *>(assign_ptr->owner_id);
  if (totcol && (key >= 0 && key < *totcol)) {
    BKE_id_material_assign(bmain, id, mat_id, key + 1);
    return true;
  }
  else {
    return false;
  }
}

static void rna_IDMaterials_append_id(ID *id, Main *bmain, Material *ma)
{
  BKE_id_material_append(bmain, id, ma);

  WM_main_add_notifier(NC_OBJECT | ND_DRAW, id);
  WM_main_add_notifier(NC_OBJECT | ND_OB_SHADING, id);
}

static Material *rna_IDMaterials_pop_id(ID *id, Main *bmain, ReportList *reports, int index_i)
{
  Material *ma;
  short *totcol = BKE_id_material_len_p(id);
  const short totcol_orig = *totcol;
  if (index_i < 0) {
    index_i += (*totcol);
  }

  if ((index_i < 0) || (index_i >= (*totcol))) {
    BKE_report(reports, RPT_ERROR, "Index out of range");
    return nullptr;
  }

  ma = BKE_id_material_pop(bmain, id, index_i);

  if (*totcol == totcol_orig) {
    BKE_report(reports, RPT_ERROR, "No material to removed");
    return nullptr;
  }

  DEG_id_tag_update(id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, id);
  WM_main_add_notifier(NC_OBJECT | ND_OB_SHADING, id);

  return ma;
}

static void rna_IDMaterials_clear_id(ID *id, Main *bmain)
{
  BKE_id_material_clear(bmain, id);

  DEG_id_tag_update(id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, id);
  WM_main_add_notifier(NC_OBJECT | ND_OB_SHADING, id);
}

static void rna_Library_filepath_set(PointerRNA *ptr, const char *value)
{
  Library *lib = static_cast<Library *>(ptr->data);
  BKE_library_filepath_set(lib->id.owner_bmain_for_write(), lib, value);
}

/* ***** ImagePreview ***** */

static void rna_ImagePreview_is_custom_set(PointerRNA *ptr, int value, enum eIconSizes size)
{
  ID *id = ptr->owner_id;
  PreviewImage *prv_img = static_cast<PreviewImage *>(ptr->data);

  if (id != nullptr) {
    BLI_assert(prv_img == BKE_previewimg_id_ensure(id));
  }

  if ((value && (prv_img->flag[size] & PRV_USER_EDITED)) ||
      (!value && !(prv_img->flag[size] & PRV_USER_EDITED)))
  {
    return;
  }

  if (value) {
    prv_img->flag[size] |= PRV_USER_EDITED;
  }
  else {
    prv_img->flag[size] &= ~PRV_USER_EDITED;
  }

  prv_img->flag[size] |= PRV_CHANGED;

  BKE_previewimg_clear_single(prv_img, size);
}

static void rna_ImagePreview_size_get(PointerRNA *ptr, int *values, enum eIconSizes size)
{
  ID *id = ptr->owner_id;
  PreviewImage *prv_img = static_cast<PreviewImage *>(ptr->data);

  if (id != nullptr) {
    BLI_assert(prv_img == BKE_previewimg_id_ensure(id));
  }

  BKE_previewimg_ensure(prv_img, size);

  values[0] = prv_img->w[size];
  values[1] = prv_img->h[size];
}

static void rna_ImagePreview_size_set(PointerRNA *ptr, const int *values, enum eIconSizes size)
{
  ID *id = ptr->owner_id;
  PreviewImage *prv_img = static_cast<PreviewImage *>(ptr->data);

  if (id != nullptr) {
    BLI_assert(prv_img == BKE_previewimg_id_ensure(id));
  }

  BKE_previewimg_clear_single(prv_img, size);

  if (values[0] && values[1]) {
    prv_img->rect[size] = MEM_new_array_zeroed<uint>(size_t(values[0]) * size_t(values[1]),
                                                     "prv_rect");

    prv_img->w[size] = values[0];
    prv_img->h[size] = values[1];
  }

  prv_img->flag[size] |= (PRV_CHANGED | PRV_USER_EDITED);
}

static int rna_ImagePreview_pixels_get_length(const PointerRNA *ptr,
                                              int length[RNA_MAX_ARRAY_DIMENSION],
                                              enum eIconSizes size)
{
  ID *id = ptr->owner_id;
  PreviewImage *prv_img = static_cast<PreviewImage *>(ptr->data);

  if (id != nullptr) {
    BLI_assert(prv_img == BKE_previewimg_id_ensure(id));
  }

  BKE_previewimg_ensure(prv_img, size);

  length[0] = prv_img->w[size] * prv_img->h[size];

  return length[0];
}

static void rna_ImagePreview_pixels_get(PointerRNA *ptr, int *values, enum eIconSizes size)
{
  ID *id = ptr->owner_id;
  PreviewImage *prv_img = static_cast<PreviewImage *>(ptr->data);

  if (id != nullptr) {
    BLI_assert(prv_img == BKE_previewimg_id_ensure(id));
  }

  BKE_previewimg_ensure(prv_img, size);

  memcpy(values, prv_img->rect[size], prv_img->w[size] * prv_img->h[size] * sizeof(uint));
}

static void rna_ImagePreview_pixels_set(PointerRNA *ptr, const int *values, enum eIconSizes size)
{
  ID *id = ptr->owner_id;
  PreviewImage *prv_img = static_cast<PreviewImage *>(ptr->data);

  if (id != nullptr) {
    BLI_assert(prv_img == BKE_previewimg_id_ensure(id));
  }

  memcpy(prv_img->rect[size], values, prv_img->w[size] * prv_img->h[size] * sizeof(uint));
  prv_img->flag[size] |= PRV_USER_EDITED;
}

static int rna_ImagePreview_pixels_float_get_length(const PointerRNA *ptr,
                                                    int length[RNA_MAX_ARRAY_DIMENSION],
                                                    enum eIconSizes size)
{
  ID *id = ptr->owner_id;
  PreviewImage *prv_img = static_cast<PreviewImage *>(ptr->data);

  BLI_assert(sizeof(uint) == 4);

  if (id != nullptr) {
    BLI_assert(prv_img == BKE_previewimg_id_ensure(id));
  }

  BKE_previewimg_ensure(prv_img, size);

  length[0] = prv_img->w[size] * prv_img->h[size] * 4;

  return length[0];
}

static void rna_ImagePreview_pixels_float_get(PointerRNA *ptr, float *values, enum eIconSizes size)
{
  ID *id = ptr->owner_id;
  PreviewImage *prv_img = static_cast<PreviewImage *>(ptr->data);

  uchar *data = reinterpret_cast<uchar *>(prv_img->rect[size]);
  const size_t len = prv_img->w[size] * prv_img->h[size] * 4;
  size_t i;

  BLI_assert(sizeof(uint) == 4);

  if (id != nullptr) {
    BLI_assert(prv_img == BKE_previewimg_id_ensure(id));
  }

  BKE_previewimg_ensure(prv_img, size);

  for (i = 0; i < len; i++) {
    values[i] = data[i] * (1.0f / 255.0f);
  }
}

static void rna_ImagePreview_pixels_float_set(PointerRNA *ptr,
                                              const float *values,
                                              enum eIconSizes size)
{
  ID *id = ptr->owner_id;
  PreviewImage *prv_img = static_cast<PreviewImage *>(ptr->data);

  uchar *data = reinterpret_cast<uchar *>(prv_img->rect[size]);
  const size_t len = prv_img->w[size] * prv_img->h[size] * 4;
  size_t i;

  BLI_assert(sizeof(uint) == 4);

  if (id != nullptr) {
    BLI_assert(prv_img == BKE_previewimg_id_ensure(id));
  }

  for (i = 0; i < len; i++) {
    data[i] = unit_float_to_uchar_clamp(values[i]);
  }
  prv_img->flag[size] |= PRV_USER_EDITED;
}

static void rna_ImagePreview_is_image_custom_set(PointerRNA *ptr, bool value)
{
  rna_ImagePreview_is_custom_set(ptr, value, ICON_SIZE_PREVIEW);
}

static void rna_ImagePreview_image_size_get(PointerRNA *ptr, int *values)
{
  rna_ImagePreview_size_get(ptr, values, ICON_SIZE_PREVIEW);
}

static void rna_ImagePreview_image_size_set(PointerRNA *ptr, const int *values)
{
  rna_ImagePreview_size_set(ptr, values, ICON_SIZE_PREVIEW);
}

static int rna_ImagePreview_image_pixels_get_length(const PointerRNA *ptr,
                                                    int length[RNA_MAX_ARRAY_DIMENSION])
{
  return rna_ImagePreview_pixels_get_length(ptr, length, ICON_SIZE_PREVIEW);
}

static void rna_ImagePreview_image_pixels_get(PointerRNA *ptr, int *values)
{
  rna_ImagePreview_pixels_get(ptr, values, ICON_SIZE_PREVIEW);
}

static void rna_ImagePreview_image_pixels_set(PointerRNA *ptr, const int *values)
{
  rna_ImagePreview_pixels_set(ptr, values, ICON_SIZE_PREVIEW);
}

static int rna_ImagePreview_image_pixels_float_get_length(const PointerRNA *ptr,
                                                          int length[RNA_MAX_ARRAY_DIMENSION])
{
  return rna_ImagePreview_pixels_float_get_length(ptr, length, ICON_SIZE_PREVIEW);
}

static void rna_ImagePreview_image_pixels_float_get(PointerRNA *ptr, float *values)
{
  rna_ImagePreview_pixels_float_get(ptr, values, ICON_SIZE_PREVIEW);
}

static void rna_ImagePreview_image_pixels_float_set(PointerRNA *ptr, const float *values)
{
  rna_ImagePreview_pixels_float_set(ptr, values, ICON_SIZE_PREVIEW);
}

static void rna_ImagePreview_is_icon_custom_set(PointerRNA *ptr, bool value)
{
  rna_ImagePreview_is_custom_set(ptr, value, ICON_SIZE_ICON);
}

static void rna_ImagePreview_icon_size_get(PointerRNA *ptr, int *values)
{
  rna_ImagePreview_size_get(ptr, values, ICON_SIZE_ICON);
}

static void rna_ImagePreview_icon_size_set(PointerRNA *ptr, const int *values)
{
  rna_ImagePreview_size_set(ptr, values, ICON_SIZE_ICON);
}

static int rna_ImagePreview_icon_pixels_get_length(const PointerRNA *ptr,
                                                   int length[RNA_MAX_ARRAY_DIMENSION])
{
  return rna_ImagePreview_pixels_get_length(ptr, length, ICON_SIZE_ICON);
}

static void rna_ImagePreview_icon_pixels_get(PointerRNA *ptr, int *values)
{
  rna_ImagePreview_pixels_get(ptr, values, ICON_SIZE_ICON);
}

static void rna_ImagePreview_icon_pixels_set(PointerRNA *ptr, const int *values)
{
  rna_ImagePreview_pixels_set(ptr, values, ICON_SIZE_ICON);
}

static int rna_ImagePreview_icon_pixels_float_get_length(const PointerRNA *ptr,
                                                         int length[RNA_MAX_ARRAY_DIMENSION])
{
  return rna_ImagePreview_pixels_float_get_length(ptr, length, ICON_SIZE_ICON);
}

static void rna_ImagePreview_icon_pixels_float_get(PointerRNA *ptr, float *values)
{
  rna_ImagePreview_pixels_float_get(ptr, values, ICON_SIZE_ICON);
}

static void rna_ImagePreview_icon_pixels_float_set(PointerRNA *ptr, const float *values)
{
  rna_ImagePreview_pixels_float_set(ptr, values, ICON_SIZE_ICON);
}

static int rna_ImagePreview_icon_id_get(PointerRNA *ptr)
{
  /* Using a callback here allows us to only generate icon matching
   * that preview when icon_id is requested. */
  return BKE_icon_preview_ensure(ptr->owner_id, static_cast<PreviewImage *>(ptr->data));
}
static void rna_ImagePreview_icon_reload(PreviewImage *prv)
{
  /* will lazy load on next use, but only in case icon is not user-modified! */
  if (!(prv->flag[ICON_SIZE_ICON] & PRV_USER_EDITED) &&
      !(prv->flag[ICON_SIZE_PREVIEW] & PRV_USER_EDITED))
  {
    BKE_previewimg_clear(prv);
  }
}

static PointerRNA rna_IDPreview_get(PointerRNA *ptr)
{
  ID *id = static_cast<ID *>(ptr->data);
  PreviewImage *prv_img = BKE_previewimg_id_get(id);

  return RNA_pointer_create_with_parent(*ptr, RNA_ImagePreview, prv_img);
}

static IDProperty **rna_IDPropertyWrapPtr_idprops(PointerRNA *ptr)
{
  if (ptr == nullptr) {
    return nullptr;
  }
  return reinterpret_cast<IDProperty **>(&ptr->data);
}

static void rna_Library_version_get(PointerRNA *ptr, int *value)
{
  Library *lib = static_cast<Library *>(ptr->data);
  value[0] = lib->runtime->versionfile / 100;
  value[1] = lib->runtime->versionfile % 100;
  value[2] = lib->runtime->subversionfile;
}

static void rna_Library_archive_libraries_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  iter->parent = *ptr;
  Library *lib = static_cast<Library *>(ptr->data);

  Library **archive_libraries_iter = lib->runtime->archived_libraries.begin();
  iter->internal.custom = archive_libraries_iter;

  iter->valid = archive_libraries_iter != lib->runtime->archived_libraries.end();
}

static void rna_Library_archive_libraries_next(CollectionPropertyIterator *iter)
{
  Library *lib = static_cast<Library *>(iter->parent.data);
  Library **archive_libraries_iter = static_cast<Library **>(iter->internal.custom);

  archive_libraries_iter++;
  iter->internal.custom = archive_libraries_iter;

  iter->valid = archive_libraries_iter != lib->runtime->archived_libraries.end();
}

static PointerRNA rna_Library_archive_libraries_get(CollectionPropertyIterator *iter)
{
  Library **archive_libraries_iter = static_cast<Library **>(iter->internal.custom);
  return RNA_pointer_create_with_parent(iter->parent, RNA_Library, *archive_libraries_iter);
}

static int rna_Library_archive_libraries_length(PointerRNA *ptr)
{
  Library *lib = static_cast<Library *>(ptr->data);
  return int(lib->runtime->archived_libraries.size());
}

static bool rna_Library_archive_libraries_lookupint(PointerRNA *ptr, int key, PointerRNA *r_ptr)
{
  Library *lib = static_cast<Library *>(ptr->data);
  if (key < 0 || key >= lib->runtime->archived_libraries.size()) {
    return false;
  }

  Library *archive_library = lib->runtime->archived_libraries[key];
  rna_pointer_create_with_ancestors(*ptr, RNA_Library, archive_library, *r_ptr);
  return true;
}

static PointerRNA rna_Library_parent_get(PointerRNA *ptr)
{
  Library *lib = ptr->data_as<Library>();
  Library *parent = lib->runtime->parent;
  return RNA_id_pointer_create(reinterpret_cast<ID *>(parent));
}

static void rna_Library_reload(Library *lib, bContext *C, ReportList *reports)
{
#  ifdef WITH_PYTHON
  BPy_BEGIN_ALLOW_THREADS;
#  endif

  WM_lib_reload(lib, C, reports);

#  ifdef WITH_PYTHON
  BPy_END_ALLOW_THREADS;
#  endif
}

}  // namespace blender

#else

namespace blender {

static void rna_def_ID_properties(BlenderRNA *brna)
{
  /* this is struct is used for holding the virtual
   * PropertyRNA's for ID properties */
  rna::StructBuilder srna = rna::add_struct(brna, "PropertyGroupItem");
  srna.sdna("IDProperty")
      .label("ID Property")
      .description("Property that stores arbitrary, user defined properties");

  /* IDP_STRING */
  srna.add_string("string").idproperty();

  /* IDP_INT */
  srna.add_int("int").idproperty();

  srna.add_int_array("int_array", 1).idproperty();

  /* IDP_FLOAT */
  srna.add_float("float").idproperty();

  srna.add_float_array("float_array", 1).idproperty();

  /* IDP_DOUBLE */
  srna.add_float("double").idproperty();

  srna.add_float_array("double_array", 1).idproperty();

  /* IDP_BOOLEAN */
  srna.add_bool("bool").idproperty();

  srna.add_bool_array("bool_array", 1).idproperty();

  /* IDP_ENUM */
  srna.add_enum("enum").items(rna_enum_dummy_DEFAULT_items).idproperty();

  /* IDP_GROUP */
  srna.add_pointer("group").idproperty().editable(false).struct_type("PropertyGroup");

  /* IDP_CURVE_MAPPING */
  srna.add_pointer("curve_mapping").idproperty().editable(false).struct_type("CurveMapping");

  /* IDP_COLOR_BAND */
  srna.add_pointer("color_ramp").idproperty().editable(false).struct_type("ColorRamp");

  /* IDP_CURVE_PROFILE */
  srna.add_pointer("curve_profile").idproperty().editable(false).struct_type("CurveProfile");

  srna.add_collection("collection").idproperty().struct_type("PropertyGroup");

  srna.add_collection("idp_array")
      .struct_type("PropertyGroup")
      .funcs("rna_IDPArray_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_IDPArray_length")
      .idproperty();

/* never tested, maybe its useful to have this? */
#  if 0
  srna.add_string("name")
      .idproperty()
      .editable(false)
      .label("Name")
      .description("Unique name used in the code and scripting")
      .name_property();
#  endif

  /* IDP_ID */
  srna.add_pointer("id").editable().idproperty().struct_type("ID");

  /* ID property groups > level 0, since level 0 group is merged
   * with native RNA properties. the builtin_properties will take
   * care of the properties here */
  srna = rna::add_struct(brna, "PropertyGroup");
  srna.sdna("IDPropertyGroup")
      .label("ID Property Group")
      .description("Group of ID properties")
      /* For property groups, both 'user-defined' and system-defined properties are the same.
       * The user-defined access is kept to allow 'dict-type' subscripting in python. */
      .idprops_func("rna_PropertyGroup_idprops")
      .system_idprops_func("rna_PropertyGroup_idprops")
      .register_funcs("rna_PropertyGroup_register", "rna_PropertyGroup_unregister", nullptr)
      .refine_func("rna_PropertyGroup_refine");

  /* Important so that python types can have their name used in list views.
   *
   * Note that python types can override this by defining their own `name` string property, see
   * also #pyrna_register_class.
   */
  srna.add_string("name")
      .idproperty()
      .editable(false)
      .label("Name")
      .description(
          "Unique name used in the code and scripting, can be re-defined in "
          "Python sub-classes if needed")
      .name_property();
}

static void rna_def_ID_materials(BlenderRNA *brna)
{
  /* For mesh/meta-ball/curve materials. */
  rna::StructBuilder srna = rna::add_struct(brna, "IDMaterials");
  srna.sdna("ID").label("ID Materials").description("Collection of materials");

  rna::FunctionBuilder func = srna.add_function("append", "rna_IDMaterials_append_id");
  func.use_main().description("Add a new material to the data-block");
  func.add_pointer("material")
      .struct_type("Material")
      .label("")
      .description("Material to add")
      .required();

  func = srna.add_function("pop", "rna_IDMaterials_pop_id");
  func.use_reports().use_main().description("Remove a material from the data-block");
  func.add_int("index")
      .label("")
      .description("Index of material to remove")
      .default_value(-1)
      .range(-MAXMAT, MAXMAT)
      .soft_range(0, MAXMAT);
  func.add_pointer("material")
      .struct_type("Material")
      .label("")
      .description("Material to remove")
      .function_return();

  func = srna.add_function("clear", "rna_IDMaterials_clear_id");
  func.use_main().description("Remove all materials from the data-block");
}

static void rna_def_image_preview(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ImagePreview");
  srna.sdna("PreviewImage").label("Image Preview").description("Preview image and icon");

  srna.add_bool("is_image_custom")
      .sdna("flag[ICON_SIZE_PREVIEW]", PRV_USER_EDITED)
      .funcs(nullptr, "rna_ImagePreview_is_image_custom_set")
      .label("Custom Image")
      .description(
          "True if this preview image has been modified by py script, "
          "and is no more auto-generated by Blender");

  srna.add_int_array("image_size", 2, PROP_XYZ)
      .label("Image Size")
      .description("Width and height in pixels")
      .soft_range(0, 0)
      .subtype(PROP_PIXEL)
      .funcs("rna_ImagePreview_image_size_get", "rna_ImagePreview_image_size_set");

  srna.add_int_array("image_pixels", 0)
      .label("Image Pixels")
      .description("Image pixels, as bytes (always 32-bit RGBA)")
      .dynamic("rna_ImagePreview_image_pixels_get_length")
      .funcs("rna_ImagePreview_image_pixels_get", "rna_ImagePreview_image_pixels_set");

  srna.add_float_array("image_pixels_float", 0)
      .label("Float Image Pixels")
      .description("Image pixels components, as floats (RGBA concatenated values)")
      .dynamic("rna_ImagePreview_image_pixels_float_get_length")
      .funcs("rna_ImagePreview_image_pixels_float_get", "rna_ImagePreview_image_pixels_float_set");

  srna.add_bool("is_icon_custom")
      .sdna("flag[ICON_SIZE_ICON]", PRV_USER_EDITED)
      .funcs(nullptr, "rna_ImagePreview_is_icon_custom_set")
      .label("Custom Icon")
      .description(
          "True if this preview icon has been modified by py script, "
          "and is no more auto-generated by Blender");

  srna.add_int_array("icon_size", 2, PROP_XYZ)
      .label("Icon Size")
      .description("Width and height in pixels")
      .soft_range(0, 0)
      .subtype(PROP_PIXEL)
      .funcs("rna_ImagePreview_icon_size_get", "rna_ImagePreview_icon_size_set");

  srna.add_int_array("icon_pixels", 0)
      .label("Icon Pixels")
      .description("Icon pixels, as bytes (always 32-bit RGBA)")
      .dynamic("rna_ImagePreview_icon_pixels_get_length")
      .funcs("rna_ImagePreview_icon_pixels_get", "rna_ImagePreview_icon_pixels_set");

  srna.add_float_array("icon_pixels_float", 0)
      .label("Float Icon Pixels")
      .description("Icon pixels components, as floats (RGBA concatenated values)")
      .dynamic("rna_ImagePreview_icon_pixels_float_get_length")
      .funcs("rna_ImagePreview_icon_pixels_float_get", "rna_ImagePreview_icon_pixels_float_set");

  srna.add_int("icon_id")
      .label("Icon ID")
      .description("Unique integer identifying this preview as an icon (zero means invalid)")
      .range(INT_MIN, INT_MAX)
      .editable(false)
      .funcs("rna_ImagePreview_icon_id_get");

  rna::FunctionBuilder func = srna.add_function("reload", "rna_ImagePreview_icon_reload");
  func.description("Reload the preview from its source path");
}

static void rna_def_ID_override_library_property_operation(BlenderRNA *brna)
{
  static const EnumPropertyItem override_library_property_flag_items[] = {
      {LIBOVERRIDE_OP_FLAG_MANDATORY,
       "MANDATORY",
       0,
       "Mandatory",
       "For templates, prevents the user from removing predefined operation (NOT USED)"},
      {LIBOVERRIDE_OP_FLAG_LOCKED,
       "LOCKED",
       0,
       "Locked",
       "Prevents the user from modifying that override operation (NOT USED)"},
      {LIBOVERRIDE_OP_FLAG_IDPOINTER_MATCH_REFERENCE,
       "IDPOINTER_MATCH_REFERENCE",
       0,
       "Match Reference",
       "The ID pointer overridden by this operation is expected to match the reference hierarchy"},
      {LIBOVERRIDE_OP_FLAG_IDPOINTER_ITEM_USE_ID,
       "IDPOINTER_ITEM_USE_ID",
       0,
       "ID Item Use ID Pointer",
       "RNA collections of IDs only, the reference to the item also uses the ID pointer itself, "
       "not only its name"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "IDOverrideLibraryPropertyOperation");
  srna.label("ID Library Override Property Operation")
      .description("Description of an override operation over an overridden property");

  srna.add_enum("operation")
      .label("Operation")
      .description("What override operation is performed")
      .items(rna_enum_override_library_property_operation_items)
      .default_value(LIBOVERRIDE_OP_REPLACE)
      .editable(false); /* For now. */

  srna.add_enum_flag("flag")
      .label("Flags")
      .description("Status flags")
      .items(override_library_property_flag_items)
      .editable(false); /* For now. */

  srna.add_string("subitem_reference_name")
      .label("Subitem Reference Name")
      .description("Used to handle changes into collection")
      .maxlength(INT_MAX)
      .editable(false) /* For now. */
      .funcs("rna_ID_override_library_property_operation_refname_get",
             "rna_ID_override_library_property_operation_refname_length");

  srna.add_string("subitem_local_name")
      .label("Subitem Local Name")
      .description("Used to handle changes into collection")
      .maxlength(INT_MAX)
      .editable(false) /* For now. */
      .funcs("rna_ID_override_library_property_operation_locname_get",
             "rna_ID_override_library_property_operation_locname_length");

  srna.add_pointer("subitem_reference_id")
      .struct_type("ID")
      .label("Subitem Reference ID")
      .description(
          "Collection of IDs only, used to disambiguate between potential IDs with "
          "same name from different libraries")
      .editable(false); /* For now. */

  srna.add_pointer("subitem_local_id")
      .struct_type("ID")
      .label("Subitem Local ID")
      .description(
          "Collection of IDs only, used to disambiguate between potential IDs with "
          "same name from different libraries")
      .editable(false); /* For now. */

  srna.add_int("subitem_reference_index")
      .label("Subitem Reference Index")
      .description("Used to handle changes into collection")
      .default_value(-1)
      .range(-1, INT_MAX)
      .editable(false); /* For now. */

  srna.add_int("subitem_local_index")
      .label("Subitem Local Index")
      .description("Used to handle changes into collection")
      .default_value(-1)
      .range(-1, INT_MAX)
      .editable(false); /* For now. */

  srna.add_string("label")
      .label("UI Label")
      .description(
          "UI label to display in dedicated view of the Outliner, in place of the "
          "actual UI widget to edit the value")
      .editable(false) /* For now. */
      .funcs("rna_ID_override_library_property_operation_label_get",
             "rna_ID_override_library_property_operation_label_length");

  srna.add_string("tooltip")
      .label("UI Tooltip")
      .description(
          "UI tooltip to display in dedicated view of the Outliner, when the label "
          "itself cannot provide all required information")
      .editable(false) /* For now. */
      .funcs("rna_ID_override_library_property_operation_tooltip_get",
             "rna_ID_override_library_property_operation_tooltip_length");
}

static void rna_def_ID_override_library_property_operations(BlenderRNA *brna,
                                                            rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("IDOverrideLibraryPropertyOperations");
  rna::StructBuilder srna = rna::add_struct(brna, "IDOverrideLibraryPropertyOperations");
  srna.sdna("IDOverrideLibraryProperty")
      .label("Override Operations")
      .description("Collection of override operations");

  /* Add Property */
  rna::FunctionBuilder func = srna.add_function("add",
                                                "rna_ID_override_library_property_operations_add");
  func.description("Add a new operation").use_reports();
  func.add_enum("operation")
      .label("Operation")
      .description("What override operation is performed")
      .items(rna_enum_override_library_property_operation_items)
      .default_value(LIBOVERRIDE_OP_REPLACE)
      .required();
  func.add_bool("use_id")
      .label("Use ID Pointer Subitem")
      .description(
          "Whether the found or created liboverride operation should use ID pointers or not");
  func.add_string("subitem_reference_name")
      .label("Subitem Reference Name")
      .description("Used to handle insertions or ID replacements into collection")
      .maxlength(INT_MAX);
  func.add_string("subitem_local_name")
      .label("Subitem Local Name")
      .description("Used to handle insertions or ID replacements into collection")
      .maxlength(INT_MAX);
  func.add_pointer("subitem_reference_id")
      .struct_type("ID")
      .label("Subitem Reference ID")
      .description("Used to handle ID replacements into collection");
  func.add_pointer("subitem_local_id")
      .struct_type("ID")
      .label("Subitem Local ID")
      .description("Used to handle ID replacements into collection");
  func.add_int("subitem_reference_index")
      .label("Subitem Reference Index")
      .description("Used to handle insertions or ID replacements into collection")
      .default_value(-1)
      .range(-1, INT_MAX);
  func.add_int("subitem_local_index")
      .label("Subitem Local Index")
      .description("Used to handle insertions or ID replacements into collection")
      .default_value(-1)
      .range(-1, INT_MAX);
  func.add_pointer("property")
      .struct_type("IDOverrideLibraryPropertyOperation")
      .label("New Operation")
      .description("Created operation")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_ID_override_library_property_operations_remove");
  func.description("Remove and delete an operation").use_reports();
  func.add_pointer("operation")
      .struct_type("IDOverrideLibraryPropertyOperation")
      .label("Operation")
      .description("Override operation to be deleted")
      .required();
}

static void rna_def_ID_override_library_property(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "IDOverrideLibraryProperty");
  srna.label("ID Library Override Property").description("Description of an overridden property");

  /* String pointer, we *should* add get/set/etc.
   * But nullptr rna_path would be a nasty bug anyway. */
  srna.add_string("rna_path")
      .label("RNA Path")
      .description("RNA path leading to that property, from owning ID")
      .maxlength(INT_MAX)
      .editable(false); /* For now. */

  prop = srna.add_collection("operations")
             .struct_type("IDOverrideLibraryPropertyOperation")
             .label("Operations")
             .description("List of overriding operations for a property")
             .update(NC_WM | ND_LIB_OVERRIDE_CHANGED);
  rna_def_ID_override_library_property_operations(brna, prop);

  rna_def_ID_override_library_property_operation(brna);
}

static void rna_def_ID_override_library_properties(BlenderRNA *brna,
                                                   rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("IDOverrideLibraryProperties");
  rna::StructBuilder srna = rna::add_struct(brna, "IDOverrideLibraryProperties");
  srna.sdna("IDOverrideLibrary")
      .label("Override Properties")
      .description("Collection of override properties");

  /* Add Property */
  rna::FunctionBuilder func = srna.add_function("add", "rna_ID_override_library_properties_add");
  func.description("Add a property to the override library when it doesn't exist yet")
      .use_reports();
  func.add_pointer("property")
      .struct_type("IDOverrideLibraryProperty")
      .label("New Property")
      .description("Newly created override property or existing one")
      .never_null()
      .function_return();
  func.add_string("rna_path")
      .label("RNA Path")
      .description("RNA-Path of the property to add")
      .maxlength(256)
      .required();

  func = srna.add_function("remove", "rna_ID_override_library_properties_remove");
  func.description("Remove and delete a property").use_reports();
  func.add_pointer("property")
      .struct_type("IDOverrideLibraryProperty")
      .label("Property")
      .description("Override property to be deleted")
      .required();
}

static void rna_def_ID_override_library(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "IDOverrideLibrary");
  srna.label("ID Library Override")
      .description("Struct gathering all data needed by overridden linked IDs");

  srna.add_pointer("reference")
      .struct_type("ID")
      .label("Reference ID")
      .description("Linked ID used as reference by this override")
      .update(NC_WM | ND_LIB_OVERRIDE_CHANGED);

  srna.add_pointer("hierarchy_root")
      .struct_type("ID")
      .label("Hierarchy Root ID")
      .description(
          "Library override ID used as root of the override hierarchy this ID is a member of");

  srna.add_bool("is_in_hierarchy")
      .label("Is In Hierarchy")
      .description(
          "Whether this library override is defined as part of a library "
          "hierarchy, or as a single, isolated and autonomous override")
      .default_value(true)
      .update(NC_WM | ND_LIB_OVERRIDE_CHANGED)
      .sdna_negative("flag", LIBOVERRIDE_FLAG_NO_HIERARCHY)
      .overridable_library();

  srna.add_bool("is_system_override")
      .label("Is System Override")
      .description(
          "Whether this library override exists only for the override hierarchy, "
          "or if it is actually editable by the user")
      .update(NC_WM | ND_LIB_OVERRIDE_CHANGED)
      .sdna("flag", LIBOVERRIDE_FLAG_SYSTEM_DEFINED)
      .overridable_library();

  prop = srna.add_collection("properties")
             .struct_type("IDOverrideLibraryProperty")
             .label("Properties")
             .description("List of overridden properties")
             .update(NC_WM | ND_LIB_OVERRIDE_CHANGED);
  rna_def_ID_override_library_properties(brna, prop);

  /* Update function. */
  rna::FunctionBuilder func = srna.add_function("operations_update",
                                                "rna_ID_override_library_operations_update");
  func.use_main().use_self_id().use_reports().description(
      "Update the library override operations based on the "
      "differences between this override ID and its reference");

  func = srna.add_function("reset", "rna_ID_override_library_reset");
  func.description("Reset this override to match again its linked reference ID")
      .use_main()
      .use_self_id()
      .use_reports();
  func.add_bool("do_hierarchy")
      .label("")
      .description(
          "Also reset all the dependencies of this override to match their reference linked IDs")
      .default_value(true);
  func.add_bool("set_system_override")
      .label("")
      .description("Reset all user-editable overrides as (non-editable) system overrides");

  func = srna.add_function("destroy", "rna_ID_override_library_destroy");
  func.description(
          "Delete this override ID and remap its usages to its linked reference ID instead")
      .use_main()
      .use_self_id()
      .use_reports();
  func.add_bool("do_hierarchy")
      .label("")
      .description(
          "Also delete all the dependencies of this override and remap their usages to "
          "their reference linked IDs")
      .default_value(true);

  func = srna.add_function("resync", "rna_ID_override_library_resync");
  func.description(
          "Resync the data-block and its sub-hierarchy, or the whole hierarchy if requested")
      .use_main()
      .use_self_id()
      .use_reports();
  func.add_bool("success")
      .label("Success")
      .description("Whether the resync process was successful or not")
      .function_return();
  func.add_pointer("scene")
      .struct_type("Scene")
      .label("")
      .description(
          "The scene to operate in (for contextual things like keeping active object active, "
          "ensuring "
          "all overridden objects remain instantiated, etc.)")
      .never_null()
      .required();
  func.add_pointer("view_layer")
      .struct_type("ViewLayer")
      .label("")
      .description(
          "The view layer to operate in (same usage as the ``scene`` data, in case "
          "it is not provided the scene's collection will be used instead)");
  func.add_pointer("residual_storage")
      .struct_type("Collection")
      .label("")
      .description(
          "Collection where to store objects that are instantiated in any other collection "
          "anymore "
          "(garbage collection, will be created if needed and none is provided)");
  func.add_bool("do_hierarchy_enforce")
      .label("")
      .description(
          "Enforce restoring the dependency hierarchy between data-blocks to match the "
          "one from the reference linked hierarchy (WARNING: if some ID pointers have "
          "been purposely overridden, these will be reset to their default value)");
  func.add_bool("do_whole_hierarchy")
      .label("")
      .description(
          "Resync the whole hierarchy this data-block belongs to, not only its own sub-hierarchy");

  rna_def_ID_override_library_property(brna);
}

static void rna_def_ID(BlenderRNA *brna)
{
  static const EnumPropertyItem update_flag_items[] = {
      {ID_RECALC_TRANSFORM, "OBJECT", 0, "Object", ""},
      {ID_RECALC_GEOMETRY, "DATA", 0, "Data", ""},
      {ID_RECALC_ANIMATION, "TIME", 0, "Time", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem rename_mode_items[] = {
      {int(IDNewNameMode::RenameExistingNever),
       "NEVER",
       0,
       "Never Rename",
       "Never rename an existing ID whose name would conflict, the currently renamed ID will get "
       "a numeric suffix appended to its new name"},
      {int(IDNewNameMode::RenameExistingAlways),
       "ALWAYS",
       0,
       "Always Rename",
       "Always rename an existing ID whose name would conflict, ensuring that the currently "
       "renamed ID will get requested name"},
      {int(IDNewNameMode::RenameExistingSameRoot),
       "SAME_ROOT",
       0,
       "Rename If Same Root",
       "Only rename an existing ID whose name would conflict if its name root (everything besides "
       "the numerical suffix) is the same as the existing name of the currently renamed ID"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem rename_result_items[] = {
      {int(IDNewNameResult::Action::UNCHANGED),
       "UNCHANGED",
       0,
       "Unchanged",
       "The ID was not renamed, e.g. because it is already named as requested"},
      {int(IDNewNameResult::Action::UNCHANGED_COLLISION),
       "UNCHANGED_COLLISION",
       0,
       "Unchanged Due to Collision",
       "The ID was not renamed, because requested name would have collided with another existing "
       "ID's name, and the automatically adjusted name was the same as the current ID's name"},
      {int(IDNewNameResult::Action::RENAMED_NO_COLLISION),
       "RENAMED_NO_COLLISION",
       0,
       "Renamed Without Collision",
       "The ID was renamed as requested, without creating any name collision"},
      {int(IDNewNameResult::Action::RENAMED_COLLISION_ADJUSTED),
       "RENAMED_COLLISION_ADJUSTED",
       0,
       "Renamed With Collision",
       "The ID was renamed with adjustment of the requested name, to avoid a name collision"},
      {int(IDNewNameResult::Action::RENAMED_COLLISION_FORCED),
       "RENAMED_COLLISION_FORCED",
       0,
       "Renamed Enforced With Collision",
       "The ID was renamed as requested, also renaming another ID to avoid a name collision"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ID");
  srna.label("ID")
      .description(
          "Base type for data-blocks, defining a unique name, linking from other libraries "
          "and garbage collection")
      .id()
      .id_refcount()
      .refine_func("rna_ID_refine")
      .idprops_func("rna_ID_idprops")
      .system_idprops_func("rna_ID_system_idprops");

  srna.add_string("name")
      .label("Name")
      .description("Unique data-block ID name (within a same type and library)")
      .funcs("rna_ID_name_get", "rna_ID_name_length", "rna_ID_name_set")
      .maxlength(MAX_ID_NAME - 2)
      .editable_func("rna_ID_name_editable")
      .update(NC_ID | NA_RENAME)
      .override_ignore()
      .name_property();

  srna.add_string("name_full")
      .label("Full Name")
      .description("Unique data-block ID name, including library one if any")
      .funcs("rna_ID_name_full_get", "rna_ID_name_full_length")
      .maxlength(MAX_ID_FULL_NAME)
      .editable(false);

  srna.add_enum("id_type")
      .label("Type")
      .description("Type identifier of this data-block")
      .translation_context(BLT_I18NCONTEXT_ID_ID)
      .items(rna_enum_id_type_items)
      .funcs("rna_ID_type_get")
      .editable(false)
      .override_ignore();

  srna.add_int("session_uid")
      .label("Session UID")
      .description(
          "A session-wide unique identifier for the data block that remains the "
          "same across renames and internal reallocations, unchanged when reloading the file")
      .editable(false);

  srna.add_string("deep_hash", PROP_BYTESTRING)
      .sdna("deep_hash.data")
      .label("Linked Packed Deep Hash")
      .description(
          "Hash representing a unique version of a packed linked data and all of its dependencies")
      .maxlength(int(sizeof(ID::deep_hash.data)) + 1)
      .funcs("rna_ID_deephash_get", "rna_ID_deephash_len")
      .editable(false);

  srna.add_bool("is_evaluated")
      .label("Is Evaluated")
      .description(
          "Whether this ID is runtime-only, evaluated data-block, or actual data from .blend file")
      .funcs("rna_ID_is_evaluated_get")
      .editable(false);

  srna.add_pointer("original")
      .struct_type("ID")
      .label("Original ID")
      .description(
          "Actual data-block from .blend file (Main database) that generated that evaluated one")
      .funcs("rna_ID_original_get")
      .editable(false)
      .no_ownership(false)
      .hidden()
      .override_no_comparison();

  srna.add_int("users", PROP_UNSIGNED)
      .sdna("us")
      .editable(false)
      .label("Users")
      .description("Number of times this data-block is referenced");

  srna.add_bool("use_fake_user")
      .sdna("flag", ID_FLAG_FAKEUSER)
      .label("Fake User")
      .description("Save this data-block even if it has no users")
      .icon(ICON_FAKE_USER_OFF, true)
      .funcs(nullptr, "rna_ID_fake_user_set");

  srna.add_bool("use_extra_user")
      .sdna("tag", ID_TAG_EXTRAUSER)
      .label("Extra User")
      .description(
          "Indicates whether an extra user is set or not (mainly for internal/debug usages)")
      .funcs(nullptr, "rna_ID_extra_user_set");

  srna.add_bool("is_embedded_data")
      .sdna("flag", ID_FLAG_EMBEDDED_DATA)
      .editable(false)
      .label("Embedded Data")
      .description(
          "This data-block is not an independent one, but is actually a sub-data of another ID "
          "(typical example: root node trees or master collections)");

  srna.add_bool("is_linked_packed")
      .sdna("flag", ID_FLAG_LINKED_AND_PACKED)
      .editable(false)
      .label("Linked Packed")
      .description("This data-block is linked and packed into the .blend file");

  srna.add_bool("is_missing")
      .sdna("tag", ID_TAG_MISSING)
      .editable(false)
      .label("Missing Data")
      .description(
          "This data-block is a place-holder for missing linked data (i.e. it is "
          "[an override of] a linked data that could not be found anymore)");

  srna.add_bool("is_runtime_data")
      .sdna("tag", ID_TAG_RUNTIME)
      .editable_func("rna_ID_is_runtime_editable")
      .funcs("rna_ID_is_runtime_get")
      .override_no_comparison()
      .label("Runtime Data")
      .description(
          "This data-block is runtime data, i.e. it won't be saved in .blend "
          "file. Note that e.g. evaluated IDs are always runtime, so this value "
          "is only editable for data-blocks in Main data-base.");

  srna.add_bool("is_editable")
      .funcs("rna_ID_is_editable_get")
      .editable(false)
      .label("Editable")
      .description(
          "This data-block is editable in the user interface. Linked data-blocks "
          "are not editable, except if they were loaded as editable assets.");

  srna.add_bool("tag")
      .sdna("tag", ID_TAG_DOIT)
      .library_editable()
      .label("Tag")
      .description(
          "Tools can use this to tag data for their own purposes "
          "(initial state is undefined)");

  srna.add_bool("is_library_indirect")
      .sdna("tag", ID_TAG_INDIRECT)
      .editable(false)
      .label("Is Indirect")
      .description("Is this ID block linked indirectly");

  srna.add_pointer("library")
      .sdna("lib")
      .editable(false)
      .override_no_comparison()
      .label("Library")
      .description("Library file the data-block is linked from");

  srna.add_pointer("library_weak_reference")
      .struct_type("LibraryWeakReference")
      .label("Library Weak Reference")
      .description(
          "Weak reference to the data-block in a library .blend file this "
          "originated from. For re-use of already appended data and linked editable assets")
      .editable(false)
      .override_no_comparison();

  srna.add_pointer("asset_data")
      .editable()
      .funcs(nullptr, "rna_ID_asset_data_set")
      .override_no_comparison()
      .label("Asset Data")
      .description("Additional data for an asset data-block");

  srna.add_pointer("override_library")
      .struct_type("IDOverrideLibrary")
      .label("Library Override")
      .description("Library override data")
      .editable(false)
      .override_no_comparison()
      .overridable_library();

  srna.add_pointer("preview")
      .struct_type("ImagePreview")
      .label("Preview")
      .description(
          "Preview image and icon of this data-block (always None if not supported "
          "for this type of data)")
      .editable(false)
      .override_no_comparison()
      .funcs("rna_IDPreview_get");

  /* functions */
  rna::FunctionBuilder func = srna.add_function("rename", "rna_ID_rename");
  func.description("More refined handling in case the new name collides with another ID's name")
      .use_main();
  func.add_string("name")
      .label("")
      .description("New name to rename the ID to, if empty will re-use the current ID name")
      .maxlength(MAX_NAME)
      .required();
  func.add_enum("mode")
      .label("")
      .description(
          "How to handle name collision, in case the requested new name is already "
          "used by another ID of the same type")
      .items(rename_mode_items)
      .default_value(int(IDNewNameMode::RenameExistingNever));
  func.add_enum("id_rename_result")
      .label("")
      .description("How did the renaming of the data-block went on")
      .items(rename_result_items)
      .default_value(int(IDNewNameResult::Action::UNCHANGED))
      .function_return();

  func = srna.add_function("evaluated_get", "rna_ID_evaluated_get");
  func.description(
      "Get corresponding evaluated ID from the given dependency graph. Note that this does not "
      "ensure the dependency graph is fully evaluated, it just returns the result of the last "
      "evaluation.");
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("")
      .description("Dependency graph to perform lookup in")
      .never_null()
      .required();
  func.add_pointer("id")
      .struct_type("ID")
      .label("")
      .description("New copy of the ID")
      .never_null()
      .function_return();

  func = srna.add_function("copy", "rna_ID_copy");
  func.description(
          "Create a copy of this data-block (not supported for all data-blocks). "
          "The result is added to the Blend-File Data (Main database), with all references to "
          "other "
          "data-blocks ensured to be from within the same Blend-File Data.")
      .use_main()
      .use_reports();
  func.add_pointer("id")
      .struct_type("ID")
      .label("")
      .description("New copy of the ID")
      .function_return();

  func = srna.add_function("asset_mark", "rna_ID_asset_mark");
  func.description(
      "Enable easier reuse of the data-block through the Asset Browser, with the help of "
      "customizable metadata (like previews, descriptions and tags)");

  func = srna.add_function("asset_clear", "rna_ID_asset_clear");
  func.description(
      "Delete all asset metadata and turn the asset data-block back into a normal data-block");

  func = srna.add_function("asset_generate_preview", "rna_ID_asset_generate_preview");
  func.description("Generate preview image (might be scheduled in a background thread)")
      .use_context();

  func = srna.add_function("override_create", "rna_ID_override_create");
  func.description(
          "Create an overridden local copy of this linked data-block (not "
          "supported for all data-blocks)")
      .use_main();
  func.add_pointer("id")
      .struct_type("ID")
      .label("")
      .description("New overridden local copy of the ID")
      .function_return();
  func.add_bool("remap_local_usages")
      .label("")
      .description(
          "Whether local usages of the linked ID should be remapped to the new "
          "library override of it");

  func = srna.add_function("override_hierarchy_create", "rna_ID_override_hierarchy_create");
  func.description(
          "Create an overridden local copy of this linked data-block, and most of its "
          "dependencies "
          "when it is a Collection or and Object")
      .use_main();
  func.add_pointer("id")
      .struct_type("ID")
      .label("")
      .description("New overridden local copy of the root ID")
      .function_return();
  func.add_pointer("scene")
      .struct_type("Scene")
      .label("")
      .description("In which scene the new overrides should be instantiated")
      .never_null()
      .required();
  func.add_pointer("view_layer")
      .struct_type("ViewLayer")
      .label("")
      .description("In which view layer the new overrides should be instantiated")
      .never_null()
      .required();
  func.add_pointer("reference")
      .struct_type("ID")
      .label("")
      .description(
          "Another ID (usually an Object or Collection) used as a hint to decide where to "
          "instantiate the new overrides");
  func.add_bool("do_fully_editable")
      .label("")
      .description(
          "Make all library overrides generated by this call fully editable by the user "
          "(none will be 'system overrides')");

  func = srna.add_function("user_clear", "rna_ID_user_clear");
  func.description(
      "Clear the user count of a data-block so its not saved, "
      "on reload the data will be removed");

  func = srna.add_function("user_remap", "rna_ID_user_remap");
  func.description("Replace all usage in the .blend file of this ID by new given one").use_main();
  func.add_pointer("new_id")
      .struct_type("ID")
      .label("")
      .description("New ID to use")
      .never_null()
      .required();

  func = srna.add_function("make_local", "rna_ID_make_local");
  func.description(
          "Make this data-block local, return local one "
          "(may be a copy of the original, in case it is also indirectly used)")
      .use_main();
  func.add_bool("clear_proxy")
      .label("")
      .description("Deprecated, has no effect")
      .default_value(true);
  func.add_bool("clear_liboverride")
      .label("")
      .description("Remove potential library override data from the newly made local data");
  func.add_bool("clear_asset_data")
      .label("")
      .description(
          "Remove potential asset metadata so the newly local data-block is not treated as asset "
          "data-block and won't show up in asset libraries")
      .default_value(true);
  func.add_pointer("id")
      .struct_type("ID")
      .label("")
      .description("This ID, or the new ID if it was copied")
      .never_null()
      .function_return();

  func = srna.add_function("user_of_id", "BKE_library_ID_use_ID");
  func.description("Count the number of times that ID uses/references given one");
  func.add_pointer("id")
      .struct_type("ID")
      .label("")
      .description("ID to count usages")
      .never_null()
      .required();
  func.add_int("count")
      .label("")
      .description("Number of usages/references of given id by current data-block")
      .range(0, INT_MAX)
      .function_return();

  func = srna.add_function("animation_data_create", "rna_ID_animation_data_create");
  func.use_main().description(
      "Create animation data to this ID, note that not all ID types support this");
  func.add_pointer("anim_data")
      .struct_type("AnimData")
      .label("")
      .description("New animation data or None")
      .function_return();

  func = srna.add_function("animation_data_clear", "rna_ID_animation_data_free");
  func.use_main().description("Clear animation on this ID");

  func = srna.add_function("update_tag", "rna_ID_update_tag");
  func.use_main().use_reports().description(
      "Tag the ID to update its display data, "
      "e.g. when calling :class:`bpy.types.ViewLayer.update`");
  func.add_enum_flag("refresh")
      .label("")
      .description("Type of updates to perform")
      .items(update_flag_items);

  func = srna.add_function("preview_ensure", "BKE_previewimg_id_ensure");
  func.description("Ensure that this ID has preview data (if ID type supports it)");
  func.add_pointer("preview_image")
      .struct_type("ImagePreview")
      .label("")
      .description("The existing or created preview")
      .function_return();

#  ifdef WITH_PYTHON
  srna.register_funcs(nullptr, nullptr, "rna_ID_instance");
#  endif
}

static void rna_def_library(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "Library", "ID");
  srna.label("Library")
      .description("External .blend file from which data is linked")
      .icon(ICON_LIBRARY_DATA_DIRECT);

  srna.add_string("filepath", PROP_FILEPATH)
      .sdna("filepath")
      .path_supports_blend_relative()
      .label("File Path")
      .description(
          "Path to the library .blend file. WARNING: Typically, this value "
          "should be considered read-only, changing this path without proper "
          "processing afterwards can leave Blender data in an invalid state")
      .funcs(nullptr, nullptr, "rna_Library_filepath_set");

  srna.add_pointer("parent")
      .funcs("rna_Library_parent_get")
      .struct_type("Library")
      .override_no_comparison()
      .label("Parent");

  srna.add_pointer("packed_file").sdna("packedfile").label("Packed File");

  srna.add_int_array("version", 3, PROP_XYZ)
      .label("Version")
      .description("Version of Blender the library .blend was saved with")
      .range(0, INT_MAX)
      .funcs("rna_Library_version_get")
      .editable(false)
      .py_copy();

  srna.add_bool("needs_liboverride_resync")
      .sdna("runtime->tag", LIBRARY_TAG_RESYNC_REQUIRED)
      .label("Library Overrides Need resync")
      .description(
          "True if this library contains library overrides that are linked in "
          "current blend-file, and that had to be recursively resynced on load "
          "(it is recommended to open and re-save that library blend-file then)");

  srna.add_bool("is_editable")
      .sdna("runtime->tag", LIBRARY_ASSET_EDITABLE)
      .editable(false)
      .label("Editable")
      .description(
          "Data-blocks in this library are editable despite being linked. "
          "Used by brush assets and their dependencies.");

  srna.add_bool("is_archive")
      .sdna("flag", LIBRARY_FLAG_IS_ARCHIVE)
      .editable(false)
      .label("Is Archive")
      .description(
          "This library is an 'archive' storage for packed linked IDs "
          "originally linked from its 'archive parent' library.");

  srna.add_pointer("archive_parent_library")
      .sdna("archive_parent_library")
      .struct_type("Library")
      .override_no_comparison()
      .label("Parent Archive Library")
      .description("Source library from which this archive of packed IDs was generated");

  srna.add_collection("archive_libraries")
      .struct_type("Library")
      .funcs("rna_Library_archive_libraries_begin",
             "rna_Library_archive_libraries_next",
             nullptr,
             "rna_Library_archive_libraries_get",
             "rna_Library_archive_libraries_length",
             "rna_Library_archive_libraries_lookupint")
      .override_no_comparison()
      .label("Archive Libraries")
      .description(
          "Archive libraries of packed IDs, generated (and owned) by this source library");

  rna::FunctionBuilder func = srna.add_function("reload", "rna_Library_reload");
  func.use_reports().use_context().description(
      "Reload this library and all its linked data-blocks");
}

static void rna_def_library_weak_reference(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "LibraryWeakReference");
  srna.label("LibraryWeakReference")
      .description("Read-only external reference to a linked data-block and its library file");

  srna.add_string("filepath", PROP_FILEPATH)
      .sdna("library_filepath")
      .path_supports_blend_relative()
      .label("File Path")
      .description("Path to the library .blend file");

  srna.add_string("id_name", PROP_FILEPATH)
      .sdna("library_id_name")
      .label("ID name")
      .description(
          "Full ID name in the library .blend file (including the two leading 'id type' chars)");
}

/**
 * \attention This is separate from the above. It allows for RNA functions to
 * return an IDProperty *. See MovieClip.metadata for a usage example.
 */
static void rna_def_idproperty_wrap_ptr(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "IDPropertyWrapPtr");
  srna
      /* For property groups, both 'user-defined' and system-defined properties are the same.
       * The user-defined access is kept to allow 'dict-type' subscripting in python. */
      .idprops_func("rna_IDPropertyWrapPtr_idprops")
      .system_idprops_func("rna_IDPropertyWrapPtr_idprops")
      .no_datablock_idproperties();
}

void RNA_def_ID(BlenderRNA *brna)
{
  /* built-in unknown type */
  rna::StructBuilder srna = rna::add_struct(brna, "UnknownType");
  srna.label("Unknown Type")
      .description("Stub RNA type used for pointers to unknown or internal data");

  /* built-in any type */
  srna = rna::add_struct(brna, "AnyType");
  srna.label("Any Type").description("RNA type used for pointers to any possible data");

  rna_def_ID(brna);
  rna_def_ID_override_library(brna);
  rna_def_image_preview(brna);
  rna_def_ID_properties(brna);
  rna_def_ID_materials(brna);
  rna_def_library(brna);
  rna_def_library_weak_reference(brna);
  rna_def_idproperty_wrap_ptr(brna);
}

}  // namespace blender

#endif
