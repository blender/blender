/* SPDX-FileCopyrightText: 2009 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cerrno>
#include <cstdlib>

#include "DNA_ID.h"
#include "DNA_space_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#ifdef RNA_RUNTIME

#  include "BLI_listbase.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

#  include "BKE_action.hh"
#  include "BKE_annotations.h"
#  include "BKE_armature.hh"
#  include "BKE_brush.hh"
#  include "BKE_camera.h"
#  include "BKE_collection.hh"
#  include "BKE_curve.hh"
#  include "BKE_curves.h"
#  include "BKE_dynamic_override.hh"
#  include "BKE_grease_pencil.hh"
#  include "BKE_idtype.hh"
#  include "BKE_image.hh"
#  include "BKE_image_render.hh"
#  include "BKE_lattice.hh"
#  include "BKE_lib_id.hh"
#  include "BKE_lib_remap.hh"
#  include "BKE_library.hh"
#  include "BKE_light.h"
#  include "BKE_lightprobe.h"
#  include "BKE_linestyle.h"
#  include "BKE_main_invariants.hh"
#  include "BKE_mask.hh"
#  include "BKE_material.hh"
#  include "BKE_mball.hh"
#  include "BKE_mesh.hh"
#  include "BKE_movieclip.hh"
#  include "BKE_node.hh"
#  include "BKE_object.hh"
#  include "BKE_paint.hh"
#  include "BKE_particle.h"
#  include "BKE_pointcloud.hh"
#  include "BKE_scene.hh"
#  include "BKE_sound.hh"
#  include "BKE_speaker.hh"
#  include "BKE_text.h"
#  include "BKE_texture.h"
#  include "BKE_vfont.hh"
#  include "BKE_volume.hh"
#  include "BKE_world.h"

#  include "DEG_depsgraph_build.hh"
#  include "DEG_depsgraph_query.hh"

#  include "DNA_anim_types.h"
#  include "DNA_armature_types.h"
#  include "DNA_brush_types.h"
#  include "DNA_camera_types.h"
#  include "DNA_collection_types.h"
#  include "DNA_curve_types.h"
#  include "DNA_curves_types.h"
#  include "DNA_dynamic_override_types.h"
#  include "DNA_gpencil_legacy_types.h"
#  include "DNA_lattice_types.h"
#  include "DNA_light_types.h"
#  include "DNA_lightprobe_types.h"
#  include "DNA_mask_types.h"
#  include "DNA_material_types.h"
#  include "DNA_mesh_types.h"
#  include "DNA_meta_types.h"
#  include "DNA_movieclip_types.h"
#  include "DNA_node_types.h"
#  include "DNA_particle_types.h"
#  include "DNA_pointcloud_types.h"
#  include "DNA_sound_types.h"
#  include "DNA_speaker_types.h"
#  include "DNA_text_types.h"
#  include "DNA_texture_types.h"
#  include "DNA_vfont_types.h"
#  include "DNA_volume_types.h"
#  include "DNA_world_types.h"

#  include "ED_node.hh"
#  include "ED_scene.hh"

#  include "NOD_defaults.hh"

#  include "BLT_translation.hh"

#  ifdef WITH_PYTHON
#    include "BPY_extern.hh"
#  endif

#  include "WM_api.hh"
#  include "WM_types.hh"

namespace blender {

static void rna_idname_validate(const char *name, char *r_name)
{
  const size_t r_name_len = BLI_strncpy_rlen(r_name, name, MAX_ID_NAME - 2);
  BLI_str_utf8_invalid_strip(r_name, r_name_len);
}

static void rna_Main_ID_remove(Main *bmain,
                               ReportList *reports,
                               PointerRNA *id_ptr,
                               bool do_unlink,
                               bool do_id_user,
                               bool do_ui_user)
{
  ID *id = static_cast<ID *>(id_ptr->data);
  if ((id->tag & ID_TAG_NO_MAIN) || (id->flag & ID_FLAG_EMBEDDED_DATA)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "%s '%s' is outside of main database and cannot be removed from it",
                BKE_idtype_idcode_to_name(GS(id->name)),
                id->name + 2);
    return;
  }

  const LightProbe *light_probe = nullptr;
  if (GS(id->name) == ID_OB) {
    const Object *ob = reinterpret_cast<Object *>(id);
    if (ob->type == OB_LIGHTPROBE) {
      light_probe = reinterpret_cast<LightProbe *>(ob->data);
    }
  }
  else if (GS(id->name) == ID_LP) {
    light_probe = reinterpret_cast<LightProbe *>(id);
  }

  /* Volume light probes being baked cannot be removed. */
  if (light_probe && light_probe->type == LIGHTPROBE_TYPE_VOLUME) {
    wmWindowManager *wm = bmain->wm.first();
    if (wm && WM_jobs_has_running(wm, nullptr, WM_JOB_TYPE_LIGHT_BAKE)) {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "Cannot remove volume light probes while light probe baking is running");
      return;
    }
  }

  if (do_unlink) {
    BKE_id_delete(bmain, id);
    id_ptr->invalidate();
    /* Force full redraw, mandatory to avoid crashes when running this from UI... */
    WM_main_add_notifier(NC_WINDOW, nullptr);
    WM_main_add_notifier(NC_SCENE | ND_OB_ACTIVE, nullptr);
    WM_main_add_notifier(NC_SCENE | ND_LAYER_CONTENT, nullptr);
  }
  else if (ID_REAL_USERS(id) <= 0) {
    const int flag = (do_id_user ? 0 : LIB_ID_FREE_NO_USER_REFCOUNT) |
                     (do_ui_user ? 0 : LIB_ID_FREE_NO_UI_USER);
    /* Still using ID flags here, this is in-between commit anyway... */
    BKE_id_free_ex(bmain, id, flag, true);
    id_ptr->invalidate();
  }
  else {
    BKE_reportf(
        reports,
        RPT_ERROR,
        "%s '%s' must have zero users to be removed, found %d (try with do_unlink=True parameter)",
        BKE_idtype_idcode_to_name(GS(id->name)),
        id->name + 2,
        ID_REAL_USERS(id));
  }
}

void rna_Main_ID_DynamicOverride_fix_paths_rename_all(Main *bmain,
                                                      ID *target_id,
                                                      const char *prefix,
                                                      const char *old_name,
                                                      const char *new_name,
                                                      bool verify_path)
{
  bke::dynoverride::fix_rna_paths_rename(*bmain,
                                         *target_id,
                                         prefix,
                                         old_name,
                                         new_name,
                                         0,
                                         0,
                                         /*verify_paths=*/verify_path,
                                         /*infix_is_name=*/true);
}

static ID *rna_Main_pack_linked_ids_hierarchy(struct BlendData *blenddata,
                                              ReportList *reports,
                                              ID *root_id)
{
  if (!ID_IS_LINKED(root_id)) {
    BKE_reportf(reports, RPT_ERROR, "Only linked IDs can be packed");
    return nullptr;
  }
  if (ID_IS_PACKED(root_id)) {
    /* Nothing to do. */
    return root_id;
  }

  Main *bmain = reinterpret_cast<Main *>(blenddata);
  bke::library::pack_linked_id_hierarchy(*bmain, *root_id);

  ID *packed_root_id = root_id->newid;
  BKE_main_id_newptr_and_tag_clear(bmain);

  return packed_root_id;
}

static Camera *rna_Main_cameras_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Camera *camera = BKE_camera_add(bmain, safe_name);
  id_us_min(&camera->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return camera;
}

static Scene *rna_Main_scenes_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Scene *scene = BKE_scene_add(bmain, safe_name);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return scene;
}
static void rna_Main_scenes_remove(
    Main *bmain, bContext *C, ReportList *reports, PointerRNA *scene_ptr, bool do_unlink)
{
  /* don't call BKE_id_free(...) directly */
  Scene *scene = static_cast<Scene *>(scene_ptr->data);

  if (BKE_scene_can_be_removed(bmain, scene)) {
    if (do_unlink) {
      Scene *scene_new = BKE_scene_find_replacement(*bmain, *scene);
      if (scene_new && ED_scene_replace_active_for_deletion(*C, *bmain, *scene, scene_new)) {
        rna_Main_ID_remove(bmain, reports, scene_ptr, do_unlink, true, true);
        return;
      }
    }
    else {
      rna_Main_ID_remove(bmain, reports, scene_ptr, do_unlink, true, true);
      return;
    }
  }

  BKE_reportf(reports,
              RPT_ERROR,
              "Scene '%s' is the last local one, cannot be removed",
              scene->id.name + 2);
}

static Object *rna_Main_objects_new(Main *bmain, ReportList *reports, const char *name, ID *data)
{
  if (data != nullptr && (data->tag & ID_TAG_NO_MAIN)) {
    BKE_report(reports,
               RPT_ERROR,
               "Cannot create object in main database with an evaluated data data-block");
    return nullptr;
  }

  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Object *ob;
  int type = OB_EMPTY;

  if (data) {
    type = BKE_object_obdata_to_type(data);
    if (type == -1) {
      const char *idname;
      if (RNA_enum_id_from_value(rna_enum_id_type_items, GS(data->name), &idname) == 0) {
        idname = "UNKNOWN";
      }

      BKE_reportf(reports, RPT_ERROR, "ID type '%s' is not valid for an object", idname);
      return nullptr;
    }

    id_us_plus(data);
  }

  ob = BKE_object_add_only_object(bmain, ObjectType(type), safe_name);

  ob->data = data;
  BKE_object_materials_sync_length(bmain, ob, ob->data);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return ob;
}

static Material *rna_Main_materials_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Material *material = BKE_material_add(bmain, safe_name);
  id_us_min(&material->id);

  nodes::node_tree_shader_default(nullptr, bmain, &material->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return material;
}

static void rna_Main_materials_gpencil_data(Main * /*bmain*/, PointerRNA *id_ptr)
{
  ID *id = static_cast<ID *>(id_ptr->data);
  Material *ma = id_cast<Material *>(id);
  BKE_gpencil_material_attr_init(ma);
}

static void rna_Main_materials_gpencil_remove(Main * /*bmain*/, PointerRNA *id_ptr)
{
  ID *id = static_cast<ID *>(id_ptr->data);
  Material *ma = id_cast<Material *>(id);
  if (ma->gp_style) {
    MEM_SAFE_DELETE(ma->gp_style);
  }
}

static Span<EnumPropertyItem> rna_Main_nodetree_type_itemf(bContext * /*C*/,
                                                           PointerRNA * /*ptr*/,
                                                           PropertyRNA * /*prop*/,
                                                           Vector<EnumPropertyItem> &r_items)
{
  return rna_node_tree_type_itemf(nullptr, nullptr, r_items);
}
static bNodeTree *rna_Main_nodetree_new(Main *bmain, const char *name, int type)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  bke::bNodeTreeType *typeinfo = rna_node_tree_type_from_enum(type);
  if (typeinfo) {
    bNodeTree *ntree = bke::node_tree_add_tree(bmain, safe_name, typeinfo->idname.ref());
    BKE_main_ensure_invariants(*bmain);

    id_us_min(&ntree->id);
    return ntree;
  }
  else {
    return nullptr;
  }
}

static Mesh *rna_Main_meshes_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Mesh *mesh = BKE_mesh_add(bmain, safe_name);
  id_us_min(&mesh->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return mesh;
}

/* copied from Mesh_getFromObject and adapted to RNA interface */
static Mesh *rna_Main_meshes_new_from_object(Main *bmain,
                                             ReportList *reports,
                                             Object *object,
                                             bool preserve_all_data_layers,
                                             Depsgraph *depsgraph)
{
  switch (object->type) {
    case OB_FONT:
    case OB_CURVES_LEGACY:
    case OB_SURF:
    case OB_MBALL:
    case OB_MESH:
      break;
    default:
      BKE_report(reports, RPT_ERROR, "Object does not have geometry data");
      return nullptr;
  }

  Mesh *mesh = BKE_mesh_new_from_object_to_bmain(
      bmain, depsgraph, object, preserve_all_data_layers);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return mesh;
}

static Light *rna_Main_lights_new(Main *bmain, const char *name, int type)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Light *lamp = BKE_light_add(bmain, safe_name);
  lamp->type = eLightType(type);
  id_us_min(&lamp->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return lamp;
}

static bool rna_Main_images_lookup_string(PointerRNA *ptr, const char *key, PointerRNA *r_ptr)
{
  Main *bmain = static_cast<Main *>(ptr->data);
  ID *id = static_cast<ID *>(BLI_findstring(&bmain->images, key, offsetof(ID, name) + 2));

  /* The render result and viewer images are embedded in the scene and not part of Main. For
   * Python RNA backwards compatibility they can still be found by name even if not in the list. */
  if (id == nullptr) {
    Image *ima = BKE_image_scene_image_get_by_name(bmain, key);
    id = (ima) ? &ima->id : nullptr;
  }

  if (id == nullptr) {
    *r_ptr = {};
    return false;
  }

  *r_ptr = RNA_id_pointer_create(id);
  return true;
}

static Image *rna_Main_images_new(Main *bmain,
                                  const char *name,
                                  int width,
                                  int height,
                                  bool alpha,
                                  bool float_buffer,
                                  bool stereo3d,
                                  bool is_data,
                                  bool tiled)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  float color[4] = {0.0, 0.0, 0.0, 1.0};
  Image *image = BKE_image_add_generated(bmain,
                                         width,
                                         height,
                                         safe_name,
                                         alpha ? 32 : 24,
                                         float_buffer,
                                         0,
                                         color,
                                         stereo3d,
                                         is_data,
                                         tiled);
  id_us_min(&image->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return image;
}
static Image *rna_Main_images_load(Main *bmain,
                                   ReportList *reports,
                                   const char *filepath,
                                   bool check_existing)
{
  Image *ima;

  errno = 0;
  if (check_existing) {
    ima = BKE_image_load_exists(bmain, filepath);
  }
  else {
    ima = BKE_image_load(bmain, filepath);
  }

  if (!ima) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Cannot read '%s': %s",
                filepath,
                errno ? strerror(errno) : RPT_("unsupported image format"));
  }

  id_us_min(id_cast<ID *>(ima));

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return ima;
}

static Lattice *rna_Main_lattices_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Lattice *lt = BKE_lattice_add(bmain, safe_name);
  id_us_min(&lt->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return lt;
}

static Curve *rna_Main_curves_new(Main *bmain, const char *name, int type)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Curve *cu = BKE_curve_add(bmain, safe_name, ObjectType(type));
  id_us_min(&cu->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return cu;
}

static MetaBall *rna_Main_metaballs_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  MetaBall *mb = BKE_mball_add(bmain, safe_name);
  id_us_min(&mb->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return mb;
}

static VFont *rna_Main_fonts_load(Main *bmain,
                                  ReportList *reports,
                                  const char *filepath,
                                  bool check_existing)
{
  VFont *font;
  errno = 0;

  if (check_existing) {
    font = BKE_vfont_load_exists(bmain, filepath);
  }
  else {
    font = BKE_vfont_load(bmain, filepath);
  }

  if (!font) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Cannot read '%s': %s",
                filepath,
                errno ? strerror(errno) : RPT_("unsupported font format"));
  }

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return font;
}

static Tex *rna_Main_textures_new(Main *bmain, const char *name, int type)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Tex *tex = BKE_texture_add(bmain, safe_name);
  BKE_texture_type_set(tex, eTex_Type(type));
  id_us_min(&tex->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return tex;
}

static Brush *rna_Main_brushes_new(Main *bmain, const char *name, int mode)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Brush *brush = BKE_brush_add(bmain, safe_name, eObjectMode(mode));
  id_us_min(&brush->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return brush;
}

static void rna_Main_brush_gpencil_data(Main * /*bmain*/, PointerRNA *id_ptr)
{
  ID *id = static_cast<ID *>(id_ptr->data);
  Brush *brush = reinterpret_cast<Brush *>(id);
  BKE_brush_init_gpencil_settings(brush);
}

static World *rna_Main_worlds_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  World *world = BKE_world_add(bmain, safe_name);
  id_us_min(&world->id);

  nodes::node_tree_shader_default(nullptr, bmain, &world->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return world;
}

static Collection *rna_Main_collections_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Collection *collection = BKE_collection_add(bmain, nullptr, safe_name);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return collection;
}

static Speaker *rna_Main_speakers_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Speaker *speaker = BKE_speaker_add(bmain, safe_name);
  id_us_min(&speaker->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return speaker;
}

static bSound *rna_Main_sounds_load(Main *bmain, const char *name, bool check_existing)
{
  bSound *sound;

  if (check_existing) {
    sound = BKE_sound_new_file_exists(bmain, name);
  }
  else {
    sound = BKE_sound_new_file(bmain, name);
  }

  id_us_min(&sound->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return sound;
}

static Text *rna_Main_texts_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Text *text = BKE_text_add(bmain, safe_name);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return text;
}

static Text *rna_Main_texts_load(Main *bmain,
                                 ReportList *reports,
                                 const char *filepath,
                                 bool is_internal)
{
  Text *txt;

  errno = 0;
  txt = BKE_text_load_ex(bmain, filepath, BKE_main_blendfile_path(bmain), is_internal);

  if (!txt) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Cannot read '%s': %s",
                filepath,
                errno ? strerror(errno) : RPT_("unable to load text"));
  }

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return txt;
}

static bArmature *rna_Main_armatures_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  bArmature *arm = BKE_armature_add(bmain, safe_name);
  id_us_min(&arm->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return arm;
}

static bAction *rna_Main_actions_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  bAction *act = BKE_action_add(bmain, safe_name);
  id_fake_user_clear(&act->id);
  id_us_min(&act->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return act;
}

static ParticleSettings *rna_Main_particles_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  ParticleSettings *part = BKE_particlesettings_add(bmain, safe_name);
  id_us_min(&part->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return part;
}

static Palette *rna_Main_palettes_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Palette *palette = BKE_palette_add(bmain, safe_name);
  id_us_min(&palette->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return static_cast<Palette *>(palette);
}

static MovieClip *rna_Main_movieclip_load(Main *bmain,
                                          ReportList *reports,
                                          const char *filepath,
                                          bool check_existing)
{
  MovieClip *clip;

  errno = 0;

  if (check_existing) {
    clip = BKE_movieclip_file_add_exists(bmain, filepath);
  }
  else {
    clip = BKE_movieclip_file_add(bmain, filepath);
  }

  if (clip != nullptr) {
    DEG_relations_tag_update(bmain);
  }
  else {
    BKE_reportf(reports,
                RPT_ERROR,
                "Cannot read '%s': %s",
                filepath,
                errno ? strerror(errno) : RPT_("unable to load movie clip"));
  }

  id_us_min(id_cast<ID *>(clip));

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return clip;
}

static Mask *rna_Main_mask_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Mask *mask = BKE_mask_new(bmain, safe_name);
  id_us_min(&mask->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return mask;
}

static FreestyleLineStyle *rna_Main_linestyles_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  FreestyleLineStyle *linestyle = BKE_linestyle_new(bmain, safe_name);
  id_us_min(&linestyle->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return linestyle;
}

static LightProbe *rna_Main_lightprobe_new(Main *bmain, const char *name, int type)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  LightProbe *probe = BKE_lightprobe_add(bmain, safe_name);

  BKE_lightprobe_type_set(probe, eLightProbeType(type));

  id_us_min(&probe->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return probe;
}

static bGPdata *rna_Main_annotations_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  bGPdata *gpd = BKE_annotations_data_addnew(bmain, safe_name);
  id_us_min(&gpd->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return gpd;
}

static GreasePencil *rna_Main_grease_pencils_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  GreasePencil *grease_pencil = BKE_grease_pencil_add(bmain, safe_name);
  id_us_min(&grease_pencil->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return grease_pencil;
}

static Curves *rna_Main_hair_curves_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Curves *curves = BKE_curves_add(bmain, safe_name);
  id_us_min(&curves->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return curves;
}

static PointCloud *rna_Main_pointclouds_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  PointCloud *pointcloud = BKE_pointcloud_add(bmain, safe_name);
  id_us_min(&pointcloud->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return pointcloud;
}

static Volume *rna_Main_volumes_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  Volume *volume = BKE_volume_add(bmain, safe_name);
  id_us_min(&volume->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return volume;
}

static DynamicOverride *rna_Main_dynamic_overrides_new(Main *bmain, const char *name)
{
  char safe_name[MAX_ID_NAME - 2];
  rna_idname_validate(name, safe_name);

  DynamicOverride *dynamic_override = BKE_id_new<DynamicOverride>(bmain, safe_name);
  id_us_min(&dynamic_override->id);

  WM_main_add_notifier(NC_ID | NA_ADDED, nullptr);

  return dynamic_override;
}

/* tag functions, all the same */
#  define RNA_MAIN_ID_TAG_FUNCS_DEF(_func_name, _listbase_name, _id_type) \
    static void rna_Main_##_func_name##_tag(Main *bmain, bool value) \
    { \
      BKE_main_id_tag_listbase(&bmain->_listbase_name.cast<ID>(), ID_TAG_DOIT, value); \
    }

RNA_MAIN_ID_TAG_FUNCS_DEF(cameras, cameras, ID_CA)
RNA_MAIN_ID_TAG_FUNCS_DEF(scenes, scenes, ID_SCE)
RNA_MAIN_ID_TAG_FUNCS_DEF(objects, objects, ID_OB)
RNA_MAIN_ID_TAG_FUNCS_DEF(materials, materials, ID_MA)
RNA_MAIN_ID_TAG_FUNCS_DEF(node_groups, nodetrees, ID_NT)
RNA_MAIN_ID_TAG_FUNCS_DEF(meshes, meshes, ID_ME)
RNA_MAIN_ID_TAG_FUNCS_DEF(lights, lights, ID_LA)
RNA_MAIN_ID_TAG_FUNCS_DEF(libraries, libraries, ID_LI)
RNA_MAIN_ID_TAG_FUNCS_DEF(screens, screens, ID_SCR)
RNA_MAIN_ID_TAG_FUNCS_DEF(window_managers, wm, ID_WM)
RNA_MAIN_ID_TAG_FUNCS_DEF(images, images, ID_IM)
RNA_MAIN_ID_TAG_FUNCS_DEF(lattices, lattices, ID_LT)
RNA_MAIN_ID_TAG_FUNCS_DEF(curves, curves, ID_CU_LEGACY)
RNA_MAIN_ID_TAG_FUNCS_DEF(metaballs, metaballs, ID_MB)
RNA_MAIN_ID_TAG_FUNCS_DEF(fonts, fonts, ID_VF)
RNA_MAIN_ID_TAG_FUNCS_DEF(textures, textures, ID_TE)
RNA_MAIN_ID_TAG_FUNCS_DEF(brushes, brushes, ID_BR)
RNA_MAIN_ID_TAG_FUNCS_DEF(worlds, worlds, ID_WO)
RNA_MAIN_ID_TAG_FUNCS_DEF(collections, collections, ID_GR)
// RNA_MAIN_ID_TAG_FUNCS_DEF(shape_keys, key, ID_KE)
RNA_MAIN_ID_TAG_FUNCS_DEF(texts, texts, ID_TXT)
RNA_MAIN_ID_TAG_FUNCS_DEF(speakers, speakers, ID_SPK)
RNA_MAIN_ID_TAG_FUNCS_DEF(sounds, sounds, ID_SO)
RNA_MAIN_ID_TAG_FUNCS_DEF(armatures, armatures, ID_AR)
RNA_MAIN_ID_TAG_FUNCS_DEF(actions, actions, ID_AC)
RNA_MAIN_ID_TAG_FUNCS_DEF(particles, particles, ID_PA)
RNA_MAIN_ID_TAG_FUNCS_DEF(palettes, palettes, ID_PAL)
RNA_MAIN_ID_TAG_FUNCS_DEF(gpencils, gpencils, ID_GD_LEGACY)
RNA_MAIN_ID_TAG_FUNCS_DEF(grease_pencils, grease_pencils, ID_GP)
RNA_MAIN_ID_TAG_FUNCS_DEF(movieclips, movieclips, ID_MC)
RNA_MAIN_ID_TAG_FUNCS_DEF(masks, masks, ID_MSK)
RNA_MAIN_ID_TAG_FUNCS_DEF(linestyle, linestyles, ID_LS)
RNA_MAIN_ID_TAG_FUNCS_DEF(cachefiles, cachefiles, ID_CF)
RNA_MAIN_ID_TAG_FUNCS_DEF(paintcurves, paintcurves, ID_PC)
RNA_MAIN_ID_TAG_FUNCS_DEF(workspaces, workspaces, ID_WS)
RNA_MAIN_ID_TAG_FUNCS_DEF(lightprobes, lightprobes, ID_LP)
RNA_MAIN_ID_TAG_FUNCS_DEF(hair_curves, hair_curves, ID_CV)
RNA_MAIN_ID_TAG_FUNCS_DEF(pointclouds, pointclouds, ID_PT)
RNA_MAIN_ID_TAG_FUNCS_DEF(volumes, volumes, ID_VO)
RNA_MAIN_ID_TAG_FUNCS_DEF(dynamic_overrides, dynamic_overrides, ID_OV)

#  undef RNA_MAIN_ID_TAG_FUNCS_DEF

}  // namespace blender

#else

namespace blender {

void RNA_api_main(rna::StructBuilder srna)
{
  rna::FunctionBuilder func;

#  if 0
  /* maybe we want to add functions in 'bpy.data' still?
   * for now they are all in collections bpy.data.images.new(...) */
  func = srna.add_function("add_image", "rna_Main_add_image");
  func
      .description("Add a new image");
  func.add_string("filepath", PROP_FILEPATH)
      .label("")
      .description("File path to load image from")
      .path_supports_blend_relative()
      .required();
  func.add_pointer("image")
      .struct_type("Image")
      .label("")
      .description("New image")
      .function_return();
#  endif

  func = srna.add_function("pack_linked_ids_hierarchy", "rna_Main_pack_linked_ids_hierarchy");
  func.description("Pack the given linked ID and its dependencies into current blendfile")
      .use_reports();
  func.add_pointer("root_id")
      .struct_type("ID")
      .label("")
      .description("Root linked ID to pack")
      .required();
  func.add_pointer("packed_id")
      .struct_type("ID")
      .label("")
      .description("The packed ID matching the given root ID")
      .function_return();
}

void RNA_def_main_cameras(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataCameras");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataCameras");
  srna.sdna("Main").label("Main Cameras").description("Collection of cameras");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_cameras_new");
  func.description("Add a new camera to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Camera")
      .required();
  /* return type */
  func.add_pointer("camera")
      .struct_type("Camera")
      .label("")
      .description("New camera data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a camera from the current blendfile");
  func.add_pointer("camera")
      .struct_type("Camera")
      .label("")
      .description("Camera to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description(
          "Unlink all usages of this camera before deleting it "
          "(WARNING: will also delete objects instancing that camera data)")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this camera")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this camera")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_cameras_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_scenes(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataScenes");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataScenes");
  srna.sdna("Main").label("Main Scenes").description("Collection of scenes");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_scenes_new");
  func.description("Add a new scene to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Scene")
      .required();
  /* return type */
  func.add_pointer("scene")
      .struct_type("Scene")
      .label("")
      .description("New scene data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_scenes_remove");
  func.use_context().use_reports().description("Remove a scene from the current blendfile");
  func.add_pointer("scene")
      .struct_type("Scene")
      .label("")
      .description("Scene to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this scene before deleting it")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_scenes_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_objects(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataObjects");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataObjects");
  srna.sdna("Main").label("Main Objects").description("Collection of objects");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_objects_new");
  func.use_reports().description("Add a new object to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Object")
      .required();
  func.add_pointer("object_data")
      .struct_type("ID")
      .label("")
      .description("Object data or None for an empty object")
      .required();

  /* return type */
  func.add_pointer("object")
      .struct_type("Object")
      .label("")
      .description("New object data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.description("Remove an object from the current blendfile").use_reports();
  func.add_pointer("object")
      .struct_type("Object")
      .label("")
      .description("Object to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this object before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this object")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this object")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_objects_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_materials(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataMaterials");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataMaterials");
  srna.sdna("Main").label("Main Materials").description("Collection of materials");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_materials_new");
  func.description("Add a new material to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Material")
      .required();
  /* return type */
  func.add_pointer("material")
      .struct_type("Material")
      .label("")
      .description("New material data-block")
      .never_null()
      .function_return();

  func = srna.add_function("create_gpencil_data", "rna_Main_materials_gpencil_data");
  func.description("Add Grease Pencil material settings");
  func.add_pointer("material")
      .struct_type("Material")
      .label("")
      .description("Material")
      .never_null()
      .required()
      .rna_pointer();

  func = srna.add_function("remove_gpencil_data", "rna_Main_materials_gpencil_remove");
  func.description("Remove Grease Pencil material settings");
  func.add_pointer("material")
      .struct_type("Material")
      .label("")
      .description("Material")
      .never_null()
      .required()
      .rna_pointer();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a material from the current blendfile");
  func.add_pointer("material")
      .struct_type("Material")
      .label("")
      .description("Material to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this material before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this material")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this material")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_materials_tag");
  func.add_bool("value").label("Value").required();
}
void RNA_def_main_node_groups(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataNodeTrees");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataNodeTrees");
  srna.sdna("Main").label("Main Node Trees").description("Collection of node trees");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_nodetree_new");
  func.description("Add a new node tree to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("NodeGroup")
      .required();
  func.add_enum("type")
      .label("Type")
      .description("The type of node_group to add")
      .items(rna_enum_dummy_DEFAULT_items)
      .items_func("rna_Main_nodetree_type_itemf")
      .enum_no_context()
      .required();
  /* return type */
  func.add_pointer("tree")
      .struct_type("NodeTree")
      .label("")
      .description("New node tree data-block")
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a node tree from the current blendfile");
  func.add_pointer("tree")
      .struct_type("NodeTree")
      .label("")
      .description("Node tree to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this node tree before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this node tree")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this node tree")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_node_groups_tag");
  func.add_bool("value").label("Value").required();
}
void RNA_def_main_meshes(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataMeshes");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataMeshes");
  srna.sdna("Main").label("Main Meshes").description("Collection of meshes");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_meshes_new");
  func.description("Add a new mesh to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Mesh")
      .required();
  /* return type */
  func.add_pointer("mesh")
      .struct_type("Mesh")
      .label("")
      .description("New mesh data-block")
      .never_null()
      .function_return();

  func = srna.add_function("new_from_object", "rna_Main_meshes_new_from_object");
  func.description(
          "Add a new mesh created from given object (undeformed geometry if object is original, "
          "and "
          "final evaluated geometry, with all modifiers etc., if object is evaluated)")
      .use_reports();
  func.add_pointer("object")
      .struct_type("Object")
      .label("")
      .description("Object to create mesh from")
      .never_null()
      .required();
  func.add_bool("preserve_all_data_layers")
      .label("")
      .description(
          "Preserve all data layers in the mesh, like UV maps and vertex groups. "
          "By default Blender only computes the subset of data layers needed for viewport "
          "display and rendering, for better performance.");
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("Dependency Graph")
      .description(
          "Evaluated dependency graph which is required when preserve_all_data_layers is true");
  func.add_pointer("mesh")
      .struct_type("Mesh")
      .label("")
      .description("Mesh created from object, remove it if it is only used for export")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a mesh from the current blendfile");
  func.add_pointer("mesh")
      .struct_type("Mesh")
      .label("")
      .description("Mesh to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description(
          "Unlink all usages of this mesh before deleting it "
          "(WARNING: will also delete objects instancing that mesh data)")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this mesh data")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this mesh data")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_meshes_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_lights(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataLights");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataLights");
  srna.sdna("Main").label("Main Lights").description("Collection of lights");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_lights_new");
  func.description("Add a new light to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Light")
      .required();
  func.add_enum("type")
      .label("Type")
      .description("The type of light to add")
      .items(rna_enum_light_type_items)
      .required();
  /* return type */
  func.add_pointer("light")
      .struct_type("Light")
      .label("")
      .description("New light data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a light from the current blendfile");
  func.add_pointer("light")
      .struct_type("Light")
      .label("")
      .description("Light to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description(
          "Unlink all usages of this light before deleting it "
          "(WARNING: will also delete objects instancing that light data)")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this light data")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this light data")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_lights_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_libraries(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataLibraries");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataLibraries");
  srna.sdna("Main").label("Main Libraries").description("Collection of libraries");

  rna::FunctionBuilder func = srna.add_function("tag", "rna_Main_libraries_tag");
  func.add_bool("value").label("Value").required();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a library from the current blendfile");
  func.add_pointer("library")
      .struct_type("Library")
      .label("")
      .description("Library to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this library before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this library")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this library")
      .default_value(true);
}

void RNA_def_main_screens(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataScreens");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataScreens");
  srna.sdna("Main").label("Main Screens").description("Collection of screens");

  rna::FunctionBuilder func = srna.add_function("tag", "rna_Main_screens_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_window_managers(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataWindowManagers");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataWindowManagers");
  srna.sdna("Main").label("Main Window Managers").description("Collection of window managers");

  rna::FunctionBuilder func = srna.add_function("tag", "rna_Main_window_managers_tag");
  func.add_bool("value").label("Value").required();
}
void RNA_def_main_images(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.funcs(
      nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, "rna_Main_images_lookup_string");
  cprop.srna("BlendDataImages");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataImages");
  srna.sdna("Main").label("Main Images").description("Collection of images");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_images_new");
  func.description("Add a new image to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Image")
      .required();
  func.add_int("width")
      .label("")
      .description("Width of the image")
      .default_value(1024)
      .range(1, INT_MAX)
      .required();
  func.add_int("height")
      .label("")
      .description("Height of the image")
      .default_value(1024)
      .range(1, INT_MAX)
      .required();
  func.add_bool("alpha").label("Alpha").description("Use alpha channel");
  func.add_bool("float_buffer")
      .label("Float Buffer")
      .description("Create an image with floating-point color");
  func.add_bool("stereo3d").label("Stereo 3D").description("Create left and right views");
  func.add_bool("is_data").label("Is Data").description(
      "Create image with non-color data color space");
  func.add_bool("tiled").label("Tiled").description("Create a tiled image");
  /* return type */
  func.add_pointer("image")
      .struct_type("Image")
      .label("")
      .description("New image data-block")
      .never_null()
      .function_return();

  func = srna.add_function("load", "rna_Main_images_load");
  func.use_reports().description("Load a new image into the main database");
  func.add_string("filepath", PROP_FILEPATH)
      .label("")
      .description("Path of the file to load")
      .default_value("File Path")
      .path_supports_blend_relative()
      .required();
  func.add_bool("check_existing")
      .label("")
      .description("Using existing data-block if this file is already loaded");
  /* return type */
  func.add_pointer("image")
      .struct_type("Image")
      .label("")
      .description("New image data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove an image from the current blendfile");
  func.add_pointer("image")
      .struct_type("Image")
      .label("")
      .description("Image to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this image before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this image")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this image")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_images_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_lattices(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataLattices");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataLattices");
  srna.sdna("Main").label("Main Lattices").description("Collection of lattices");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_lattices_new");
  func.description("Add a new lattice to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Lattice")
      .required();
  /* return type */
  func.add_pointer("lattice")
      .struct_type("Lattice")
      .label("")
      .description("New lattice data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a lattice from the current blendfile");
  func.add_pointer("lattice")
      .struct_type("Lattice")
      .label("")
      .description("Lattice to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description(
          "Unlink all usages of this lattice before deleting it "
          "(WARNING: will also delete objects instancing that lattice data)")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this lattice data")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this lattice data")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_lattices_tag");
  func.add_bool("value").label("Value").required();
}
void RNA_def_main_curves(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataCurves");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataCurves");
  srna.sdna("Main").label("Main Curves").description("Collection of curves");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_curves_new");
  func.description("Add a new curve to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Curve")
      .required();
  func.add_enum("type")
      .label("Type")
      .description("The type of curve to add")
      .items(rna_enum_object_type_curve_items)
      .required();
  /* return type */
  func.add_pointer("curve")
      .struct_type("Curve")
      .label("")
      .description("New curve data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a curve from the current blendfile");
  func.add_pointer("curve")
      .struct_type("Curve")
      .label("")
      .description("Curve to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description(
          "Unlink all usages of this curve before deleting it "
          "(WARNING: will also delete objects instancing that curve data)")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this curve data")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this curve data")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_curves_tag");
  func.add_bool("value").label("Value").required();
}
void RNA_def_main_metaballs(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataMetaBalls");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataMetaBalls");
  srna.sdna("Main").label("Main Metaballs").description("Collection of metaballs");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_metaballs_new");
  func.description("Add a new metaball to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("MetaBall")
      .required();
  /* return type */
  func.add_pointer("metaball")
      .struct_type("MetaBall")
      .label("")
      .description("New metaball data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a metaball from the current blendfile");
  func.add_pointer("metaball")
      .struct_type("MetaBall")
      .label("")
      .description("Metaball to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description(
          "Unlink all usages of this metaball before deleting it "
          "(WARNING: will also delete objects instancing that metaball data)")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this metaball data")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this metaball data")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_metaballs_tag");
  func.add_bool("value").label("Value").required();
}
void RNA_def_main_fonts(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataFonts");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataFonts");
  srna.sdna("Main").label("Main Fonts").description("Collection of fonts");

  rna::FunctionBuilder func = srna.add_function("load", "rna_Main_fonts_load");
  func.use_reports().description("Load a new font into the main database");
  func.add_string("filepath", PROP_FILEPATH)
      .label("")
      .description("path of the font to load")
      .default_value("File Path")
      .path_supports_blend_relative()
      .required();
  func.add_bool("check_existing")
      .label("")
      .description("Using existing data-block if this file is already loaded");
  /* return type */
  func.add_pointer("vfont")
      .struct_type("VectorFont")
      .label("")
      .description("New font data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a font from the current blendfile");
  func.add_pointer("vfont")
      .struct_type("VectorFont")
      .label("")
      .description("Font to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this font before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this font")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this font")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_fonts_tag");
  func.add_bool("value").label("Value").required();
}
void RNA_def_main_textures(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataTextures");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataTextures");
  srna.sdna("Main").label("Main Textures").description("Collection of textures");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_textures_new");
  func.description("Add a new texture to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Texture")
      .required();
  func.add_enum("type")
      .label("Type")
      .description("The type of texture to add")
      .items(rna_enum_texture_type_items)
      .required();
  /* return type */
  func.add_pointer("texture")
      .struct_type("Texture")
      .label("")
      .description("New texture data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a texture from the current blendfile");
  func.add_pointer("texture")
      .struct_type("Texture")
      .label("")
      .description("Texture to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this texture before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this texture")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this texture")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_textures_tag");
  func.add_bool("value").label("Value").required();
}
void RNA_def_main_brushes(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataBrushes");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataBrushes");
  srna.sdna("Main").label("Main Brushes").description("Collection of brushes");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_brushes_new");
  func.description("Add a new brush to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Brush")
      .required();
  func.add_enum("mode")
      .label("")
      .description("Paint Mode for the new brush")
      .items(rna_enum_object_mode_items)
      .default_value(OB_MODE_TEXTURE_PAINT);
  /* return type */
  func.add_pointer("brush")
      .struct_type("Brush")
      .label("")
      .description("New brush data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a brush from the current blendfile");
  func.add_pointer("brush")
      .struct_type("Brush")
      .label("")
      .description("Brush to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this brush before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this brush")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this brush")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_brushes_tag");
  func.add_bool("value").label("Value").required();

  func = srna.add_function("create_gpencil_data", "rna_Main_brush_gpencil_data");
  func.description("Add Grease Pencil brush settings");
  func.add_pointer("brush")
      .struct_type("Brush")
      .label("")
      .description("Brush")
      .never_null()
      .required()
      .rna_pointer();
}

void RNA_def_main_worlds(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataWorlds");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataWorlds");
  srna.sdna("Main").label("Main Worlds").description("Collection of worlds");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_worlds_new");
  func.description("Add a new world to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("World")
      .required();
  /* return type */
  func.add_pointer("world")
      .struct_type("World")
      .label("")
      .description("New world data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a world from the current blendfile");
  func.add_pointer("world")
      .struct_type("World")
      .label("")
      .description("World to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this world before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this world")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this world")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_worlds_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_collections(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataCollections");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataCollections");
  srna.sdna("Main").label("Main Collections").description("Collection of collections");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_collections_new");
  func.description("Add a new collection to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Collection")
      .required();
  /* return type */
  func.add_pointer("collection")
      .struct_type("Collection")
      .label("")
      .description("New collection data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.description("Remove a collection from the current blendfile").use_reports();
  func.add_pointer("collection")
      .struct_type("Collection")
      .label("")
      .description("Collection to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this collection before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this collection")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this collection")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_collections_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_speakers(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataSpeakers");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataSpeakers");
  srna.sdna("Main").label("Main Speakers").description("Collection of speakers");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_speakers_new");
  func.description("Add a new speaker to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Speaker")
      .required();
  /* return type */
  func.add_pointer("speaker")
      .struct_type("Speaker")
      .label("")
      .description("New speaker data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a speaker from the current blendfile");
  func.add_pointer("speaker")
      .struct_type("Speaker")
      .label("")
      .description("Speaker to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description(
          "Unlink all usages of this speaker before deleting it "
          "(WARNING: will also delete objects instancing that speaker data)")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this speaker data")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this speaker data")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_speakers_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_texts(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataTexts");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataTexts");
  srna.sdna("Main").label("Main Texts").description("Collection of texts");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_texts_new");
  func.description("Add a new text to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Text")
      .required();
  /* return type */
  func.add_pointer("text")
      .struct_type("Text")
      .label("")
      .description("New text data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.description("Remove a text from the current blendfile").use_reports();
  func.add_pointer("text")
      .struct_type("Text")
      .label("")
      .description("Text to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this text before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this text")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this text")
      .default_value(true);

  /* load func */
  func = srna.add_function("load", "rna_Main_texts_load");
  func.use_reports().description("Add a new text to the main database from a file");
  func.add_string("filepath", PROP_FILEPATH)
      .label("")
      .description("path for the data-block")
      .maxlength(FILE_MAX)
      .default_value("Path")
      .path_supports_blend_relative()
      .required();
  func.add_bool("internal")
      .label("Make internal")
      .description("Make text file internal after loading");
  /* return type */
  func.add_pointer("text")
      .struct_type("Text")
      .label("")
      .description("New text data-block")
      .never_null()
      .function_return();

  func = srna.add_function("tag", "rna_Main_texts_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_sounds(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataSounds");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataSounds");
  srna.sdna("Main").label("Main Sounds").description("Collection of sounds");

  /* load func */
  rna::FunctionBuilder func = srna.add_function("load", "rna_Main_sounds_load");
  func.description("Add a new sound to the main database from a file");
  func.add_string("filepath", PROP_FILEPATH)
      .label("")
      .description("path for the data-block")
      .maxlength(FILE_MAX)
      .default_value("Path")
      .path_supports_blend_relative()
      .required();
  func.add_bool("check_existing")
      .label("")
      .description("Using existing data-block if this file is already loaded");
  /* return type */
  func.add_pointer("sound")
      .struct_type("Sound")
      .label("")
      .description("New text data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a sound from the current blendfile");
  func.add_pointer("sound")
      .struct_type("Sound")
      .label("")
      .description("Sound to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this sound before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this sound")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this sound")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_sounds_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_armatures(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataArmatures");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataArmatures");
  srna.sdna("Main").label("Main Armatures").description("Collection of armatures");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_armatures_new");
  func.description("Add a new armature to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Armature")
      .required();
  /* return type */
  func.add_pointer("armature")
      .struct_type("Armature")
      .label("")
      .description("New armature data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove an armature from the current blendfile");
  func.add_pointer("armature")
      .struct_type("Armature")
      .label("")
      .description("Armature to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description(
          "Unlink all usages of this armature before deleting it "
          "(WARNING: will also delete objects instancing that armature data)")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this armature data")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this armature data")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_armatures_tag");
  func.add_bool("value").label("Value").required();
}
void RNA_def_main_actions(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataActions");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataActions");
  srna.sdna("Main").label("Main Actions").description("Collection of actions");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_actions_new");
  func.description("Add a new action to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Action")
      .required();
  /* return type */
  func.add_pointer("action")
      .struct_type("Action")
      .label("")
      .description("New action data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove an action from the current blendfile");
  func.add_pointer("action")
      .struct_type("Action")
      .label("")
      .description("Action to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this action before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this action")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this action")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_actions_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_particles(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataParticles");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataParticles");
  srna.sdna("Main").label("Main Particle Settings").description("Collection of particle settings");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_particles_new");
  func.description("Add a new particle settings instance to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("ParticleSettings")
      .required();
  /* return type */
  func.add_pointer("particle")
      .struct_type("ParticleSettings")
      .label("")
      .description("New particle settings data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a particle settings instance from the current blendfile");
  func.add_pointer("particle")
      .struct_type("ParticleSettings")
      .label("")
      .description("Particle Settings to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of those particle settings before deleting them")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this particle settings")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this particle settings")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_particles_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_palettes(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataPalettes");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataPalettes");
  srna.sdna("Main").label("Main Palettes").description("Collection of palettes");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_palettes_new");
  func.description("Add a new palette to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Palette")
      .required();
  /* return type */
  func.add_pointer("palette")
      .struct_type("Palette")
      .label("")
      .description("New palette data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a palette from the current blendfile");
  func.add_pointer("palette")
      .struct_type("Palette")
      .label("")
      .description("Palette to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this palette before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this palette")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this palette")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_palettes_tag");
  func.add_bool("value").label("Value").required();
}
void RNA_def_main_cachefiles(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataCacheFiles");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataCacheFiles");
  srna.sdna("Main").label("Main Cache Files").description("Collection of cache files");

  rna::FunctionBuilder func = srna.add_function("tag", "rna_Main_cachefiles_tag");
  func.add_bool("value").label("Value").required();
}
void RNA_def_main_paintcurves(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataPaintCurves");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataPaintCurves");
  srna.sdna("Main").label("Main Paint Curves").description("Collection of paint curves");

  rna::FunctionBuilder func = srna.add_function("tag", "rna_Main_paintcurves_tag");
  func.add_bool("value").label("Value").required();
}
void RNA_def_main_annotations(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataAnnotations");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataAnnotations");
  srna.sdna("Main").label("Main Annotations").description("Collection of annotations");

  rna::FunctionBuilder func = srna.add_function("tag", "rna_Main_gpencils_tag");
  func.add_bool("value").label("Value").required();

  func = srna.add_function("new", "rna_Main_annotations_new");
  func.description("Add a new annotation data-block to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Annotation")
      .required();
  /* return type */
  func.add_pointer("annotation")
      .struct_type("Annotation")
      .label("")
      .description("New annotation data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove annotation instance from the current blendfile");
  func.add_pointer("annotation")
      .struct_type("Annotation")
      .label("")
      .description("Grease Pencil to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this annotation before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this annotation")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this annotation")
      .default_value(true);
}

void RNA_def_main_grease_pencil(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataGreasePencilsV3");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataGreasePencilsV3");
  srna.sdna("Main").label("Main Grease Pencils").description("Collection of Grease Pencils");

  rna::FunctionBuilder func = srna.add_function("tag", "rna_Main_grease_pencils_tag");
  func.add_bool("value").label("Value").required();

  func = srna.add_function("new", "rna_Main_grease_pencils_new");
  func.description("Add a new Grease Pencil data-block to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("GreasePencil")
      .required();
  /* return type */
  func.add_pointer("grease_pencil")
      .struct_type("GreasePencil")
      .label("")
      .description("New Grease Pencil data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a Grease Pencil instance from the current blendfile");
  func.add_pointer("grease_pencil")
      .struct_type("GreasePencil")
      .label("")
      .description("Grease Pencil to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this Grease Pencil before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this Grease Pencil")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this Grease Pencil")
      .default_value(true);
}

void RNA_def_main_movieclips(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataMovieClips");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataMovieClips");
  srna.sdna("Main").label("Main Movie Clips").description("Collection of movie clips");

  rna::FunctionBuilder func = srna.add_function("tag", "rna_Main_movieclips_tag");
  func.add_bool("value").label("Value").required();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a movie clip from the current blendfile.");
  func.add_pointer("clip")
      .struct_type("MovieClip")
      .label("")
      .description("Movie clip to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this movie clip before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this movie clip")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this movie clip")
      .default_value(true);

  /* load func */
  func = srna.add_function("load", "rna_Main_movieclip_load");
  func.use_reports().description(
      "Add a new movie clip to the main database from a file "
      "(while ``check_existing`` is disabled for consistency with other load functions, "
      "behavior with multiple movie-clips using the same file may incorrectly generate "
      "proxies)");
  func.add_string("filepath", PROP_FILEPATH)
      .label("")
      .description("path for the data-block")
      .maxlength(FILE_MAX)
      .default_value("Path")
      .path_supports_blend_relative()
      .required();
  func.add_bool("check_existing")
      .label("")
      .description("Using existing data-block if this file is already loaded");
  /* return type */
  func.add_pointer("clip")
      .struct_type("MovieClip")
      .label("")
      .description("New movie clip data-block")
      .never_null()
      .function_return();
}

void RNA_def_main_masks(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataMasks");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataMasks");
  srna.sdna("Main").label("Main Masks").description("Collection of masks");

  rna::FunctionBuilder func = srna.add_function("tag", "rna_Main_masks_tag");
  func.add_bool("value").label("Value").required();

  /* new func */
  func = srna.add_function("new", "rna_Main_mask_new");
  func.description("Add a new mask with a given name to the main database");
  func.add_string("name")
      .label("Mask")
      .description("Name of new mask data-block")
      .maxlength(MAX_ID_NAME - 2)
      .required();
  /* return type */
  func.add_pointer("mask")
      .struct_type("Mask")
      .label("")
      .description("New mask data-block")
      .never_null()
      .function_return();

  /* remove func */
  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a mask from the current blendfile");
  func.add_pointer("mask")
      .struct_type("Mask")
      .label("")
      .description("Mask to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this mask before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this mask")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this mask")
      .default_value(true);
}

void RNA_def_main_linestyles(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataLineStyles");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataLineStyles");
  srna.sdna("Main").label("Main Line Styles").description("Collection of line styles");

  rna::FunctionBuilder func = srna.add_function("tag", "rna_Main_linestyle_tag");
  func.add_bool("value").label("Value").required();

  func = srna.add_function("new", "rna_Main_linestyles_new");
  func.description("Add a new line style instance to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("FreestyleLineStyle")
      .required();
  /* return type */
  func.add_pointer("linestyle")
      .struct_type("FreestyleLineStyle")
      .label("")
      .description("New line style data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a line style instance from the current blendfile");
  func.add_pointer("linestyle")
      .struct_type("FreestyleLineStyle")
      .label("")
      .description("Line style to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this line style before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this line style")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this line style")
      .default_value(true);
}

void RNA_def_main_workspaces(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataWorkSpaces");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataWorkSpaces");
  srna.sdna("Main").label("Main Workspaces").description("Collection of workspaces");

  rna::FunctionBuilder func = srna.add_function("tag", "rna_Main_workspaces_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_lightprobes(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataProbes");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataProbes");
  srna.sdna("Main").label("Main Light Probes").description("Collection of light probes");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_lightprobe_new");
  func.description("Add a new light probe to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Probe")
      .required();
  func.add_enum("type")
      .label("Type")
      .description("The type of light probe to add")
      .items(rna_enum_lightprobes_type_items)
      .required();
  /* return type */
  func.add_pointer("lightprobe")
      .struct_type("LightProbe")
      .label("")
      .description("New light probe data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a light probe from the current blendfile");
  func.add_pointer("lightprobe")
      .struct_type("LightProbe")
      .label("")
      .description("Light probe to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description(
          "Unlink all usages of this light probe before deleting it "
          "(WARNING: will also delete objects instancing that light probe data)")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this light probe")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this light probe")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_lightprobes_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_hair_curves(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataHairCurves");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataHairCurves");
  srna.sdna("Main").label("Main Hair Curves").description("Collection of hair curves");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_hair_curves_new");
  func.description("Add a new hair to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Curves")
      .required();
  /* return type */
  func.add_pointer("curves")
      .struct_type("Curves")
      .label("")
      .description("New curves data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a curves data-block from the current blendfile");
  func.add_pointer("curves")
      .struct_type("Curves")
      .label("")
      .description("Curves data-block to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description(
          "Unlink all usages of this curves before deleting it "
          "(WARNING: will also delete objects instancing that curves data)")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this curves data")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this curves data")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_hair_curves_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_pointclouds(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataPointClouds");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataPointClouds");
  srna.sdna("Main").label("Main Point Clouds").description("Collection of point clouds");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_pointclouds_new");
  func.description("Add a new point cloud to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("PointCloud")
      .required();
  /* return type */
  func.add_pointer("pointcloud")
      .struct_type("PointCloud")
      .label("")
      .description("New point cloud data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a point cloud from the current blendfile");
  func.add_pointer("pointcloud")
      .struct_type("PointCloud")
      .label("")
      .description("Point cloud to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description(
          "Unlink all usages of this point cloud before deleting it "
          "(WARNING: will also delete objects instancing that point cloud data)")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this point cloud data")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this point cloud data")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_pointclouds_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_volumes(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataVolumes");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataVolumes");
  srna.sdna("Main").label("Main Volumes").description("Collection of volumes");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_volumes_new");
  func.description("Add a new volume to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Volume")
      .required();
  /* return type */
  func.add_pointer("volume")
      .struct_type("Volume")
      .label("")
      .description("New volume data-block")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a volume from the current blendfile");
  func.add_pointer("volume")
      .struct_type("Volume")
      .label("")
      .description("Volume to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description(
          "Unlink all usages of this volume before deleting it "
          "(WARNING: will also delete objects instancing that volume data)")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this volume data")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this volume data")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_volumes_tag");
  func.add_bool("value").label("Value").required();
}

void RNA_def_main_dynamic_overrides(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("BlendDataDynamicOverrides");
  rna::StructBuilder srna = rna::add_struct(brna, "BlendDataDynamicOverrides");
  srna.sdna("Main").label("Main Dynamic Overrides").description("Collection of dynamic overrides");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Main_dynamic_overrides_new");
  func.description("Add a new dynamic override to the main database");
  func.add_string("name")
      .label("")
      .description("New name for the data-block")
      .default_value("Dynamic Override")
      .required();
  /* return type */
  func.add_pointer("dynamic_override")
      .struct_type("DynamicOverride")
      .label("")
      .description("New dynamic override data-block")
      .function_return();

  func = srna.add_function("remove", "rna_Main_ID_remove");
  func.use_reports().description("Remove a dynamic override from the current blendfile");
  func.add_pointer("dynamic_override")
      .struct_type("DynamicOverride")
      .label("")
      .description("Dynamic override to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
  func.add_bool("do_unlink")
      .label("")
      .description("Unlink all usages of this dynamic override before deleting it")
      .default_value(true);
  func.add_bool("do_id_user")
      .label("")
      .description("Decrement user counter of all data-blocks used by this dynamic override data")
      .default_value(true);
  func.add_bool("do_ui_user")
      .label("")
      .description("Make sure interface does not reference this dynamic override data")
      .default_value(true);

  func = srna.add_function("tag", "rna_Main_dynamic_overrides_tag");
  func.add_bool("value").label("Value").required();

  func = srna.add_function("fix_paths_rename_all",
                           "rna_Main_ID_DynamicOverride_fix_paths_rename_all");
  func.description(
          "Rename the property paths in all dynamic override data. Since properties are "
          "overridden via string paths, it's needed to keep their dynamic overrides valid after "
          "they have been renamed")
      .use_main()
      .no_self();
  func.add_pointer("target_id")
      .struct_type("ID")
      .label("Target ID")
      .description("ID owning the renamed data")
      .never_null()
      .required();
  func.add_string("prefix")
      .label("Prefix")
      .description(
          "RNA path prefix to the collection property or IDProperty containing the "
          "data that got renamed")
      .maxlength(MAX_ID_NAME)
      .required();
  func.add_string("old_name")
      .label("Old Name")
      .description("Old name of the data that got renamed")
      .maxlength(MAX_ID_NAME)
      .required();
  func.add_string("new_name")
      .label("New Name")
      .description("New name of the data that got renamed")
      .maxlength(MAX_ID_NAME)
      .required();
  func.add_bool("verify_path")
      .label("Verify Path")
      .description(
          "Check if the path generated with the given new name is valid, i.e. can "
          "be resolved to a valid RNA property. If the test fails, no rename will happen")
      .default_value(true);
}

}  // namespace blender

#endif
