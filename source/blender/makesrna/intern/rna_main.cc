/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>
#include <cstring>

#include "BLI_path_utils.hh"
#include "BLI_string_ref.hh"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "IMB_colormanagement.hh"

namespace blender {

static const EnumPropertyItem rna_enum_ocio_config_source_items[] = {
    {int(ColorManagedConfigSource::EnvBlenderOCIO),
     "BLENDER_OCIO",
     0,
     "BLENDER_OCIO environment variable",
     "The BLENDER_OCIO environment variable"},
    {int(ColorManagedConfigSource::EnvOCIO),
     "OCIO",
     0,
     "OCIO environment variable",
     "The OCIO environment variable"},
    {int(ColorManagedConfigSource::Project),
     "PROJECT",
     0,
     "Project",
     "The active project's OpenColorIO configuration setting"},
    {int(ColorManagedConfigSource::Blender),
     "BLENDER",
     0,
     "Blender",
     "The OpenColorIO configuration bundled with Blender"},
    {int(ColorManagedConfigSource::Fallback),
     "FALLBACK",
     0,
     "Fallback",
     "The built-in fallback configuration, if loading other configurations failed"},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "DNA_windowmanager_types.h"

#  include "BKE_blender_project.hh"
#  include "BKE_global.hh"
#  include "BKE_main.hh"
#  include "BKE_mesh.hh"

namespace blender {

/* all the list begin functions are added manually here, Main is not in SDNA */

static bool rna_Main_use_autopack_get(PointerRNA * /*ptr*/)
{
  if (G.fileflags & G_FILE_AUTOPACK) {
    return 1;
  }

  return 0;
}

static void rna_Main_use_autopack_set(PointerRNA * /*ptr*/, bool value)
{
  if (value) {
    G.fileflags |= G_FILE_AUTOPACK;
  }
  else {
    G.fileflags &= ~G_FILE_AUTOPACK;
  }
}

static bool rna_Main_is_saved_get(PointerRNA *ptr)
{
  const Main *bmain = static_cast<Main *>(ptr->data);
  return (bmain->filepath[0] != '\0');
}

static bool rna_Main_is_dirty_get(PointerRNA *ptr)
{
  /* XXX, not totally nice to do it this way, should store in main ? */
  Main *bmain = static_cast<Main *>(ptr->data);
  wmWindowManager *wm;
  if ((wm = bmain->wm.first())) {
    return !wm->file_saved;
  }

  return true;
}

static void rna_Main_filepath_get(PointerRNA *ptr, char *value)
{
  Main *bmain = static_cast<Main *>(ptr->data);
  strcpy(value, bmain->filepath);
}

static int rna_Main_filepath_length(PointerRNA *ptr)
{
  Main *bmain = static_cast<Main *>(ptr->data);
  return strlen(bmain->filepath);
}

#  if 0
static void rna_Main_filepath_set(PointerRNA *ptr, const char *value)
{
  Main *bmain = (Main *)ptr->data;
  STRNCPY(bmain->filepath, value);
}
#  endif

static PointerRNA rna_Main_colorspace_get(PointerRNA *ptr)
{
  Main *bmain = static_cast<Main *>(ptr->data);
  return PointerRNA(nullptr, RNA_BlendFileColorspace, &bmain->colorspace);
}

static void rna_MainColorspace_ocio_config_path_get(PointerRNA * /*ptr*/, char *value)
{
  strcpy(value, IMB_colormanagement_config_path_get().c_str());
}

static int rna_MainColorspace_ocio_config_path_length(PointerRNA * /*ptr*/)
{
  return IMB_colormanagement_config_path_get().size();
}

static int rna_MainColorspace_ocio_config_source_get(PointerRNA * /*ptr*/)
{
  return int(IMB_colormanagement_config_source_get());
}

static int rna_MainColorspace_working_space_get(PointerRNA *ptr)
{
  MainColorspace *colorspace = ptr->data_as<MainColorspace>();
  return IMB_colormanagement_working_space_get_named_index(colorspace->scene_linear_name);
}

static const EnumPropertyItem *rna_MainColorspace_working_space_itemf(bContext * /*C*/,
                                                                      PointerRNA * /*ptr*/,
                                                                      PropertyRNA * /*prop*/,
                                                                      bool *r_free)
{
  EnumPropertyItem *items = nullptr;
  int totitem = 0;

  IMB_colormanagement_working_space_items_add(&items, &totitem);
  RNA_enum_item_end(&items, &totitem);

  *r_free = true;

  return items;
}

static void rna_MainColorspace_working_space_interop_id_get(PointerRNA *ptr, char *value)
{
  MainColorspace *main_colorspace = ptr->data_as<MainColorspace>();
  const ColorSpace *colorspace = IMB_colormanagement_space_get_named(
      main_colorspace->scene_linear_name);
  const auto interop_id = (colorspace) ? IMB_colormanagement_space_get_interop_id(colorspace) : "";
  strcpy(value, interop_id.c_str());
}

static int rna_MainColorspace_working_space_interop_id_length(PointerRNA *ptr)
{
  MainColorspace *main_colorspace = ptr->data_as<MainColorspace>();
  const ColorSpace *colorspace = IMB_colormanagement_space_get_named(
      main_colorspace->scene_linear_name);
  const auto interop_id = (colorspace) ? IMB_colormanagement_space_get_interop_id(colorspace) : "";
  return interop_id.size();
}

static bool rna_MainColorspace_is_missing_opencolorio_config_get(PointerRNA *ptr)
{
  MainColorspace *colorspace = ptr->data_as<MainColorspace>();
  return colorspace->is_missing_opencolorio_config;
}

static bool rna_MainColorspace_is_failed_opencolorio_config_get(PointerRNA *ptr)
{
  MainColorspace *colorspace = ptr->data_as<MainColorspace>();
  return colorspace->is_failed_opencolorio_config;
}

static PointerRNA rna_Main_blender_project_get(PointerRNA *ptr)
{
  Main *bmain = reinterpret_cast<Main *>(ptr->data);

  /* Needs to be the `write_callback` variant instead of `read_callback` because
   * `RNA_pointer_create_discrete()` expects a non-const pointer. */
  return BKE_blender_project_write_callback(bmain, [&](bke::BlenderProject *project) {
    return RNA_pointer_create_discrete(nullptr, RNA_BlenderProject, project);
  });
}

#  define RNA_MAIN_LISTBASE_FUNCS_DEF(_listbase_name) \
    static void rna_Main_##_listbase_name##_begin(CollectionPropertyIterator *iter, \
                                                  PointerRNA *ptr) \
    { \
      rna_iterator_listbase_begin(iter, ptr, &((Main *)ptr->data)->_listbase_name, nullptr); \
    }

RNA_MAIN_LISTBASE_FUNCS_DEF(actions)
RNA_MAIN_LISTBASE_FUNCS_DEF(armatures)
RNA_MAIN_LISTBASE_FUNCS_DEF(brushes)
RNA_MAIN_LISTBASE_FUNCS_DEF(cachefiles)
RNA_MAIN_LISTBASE_FUNCS_DEF(cameras)
RNA_MAIN_LISTBASE_FUNCS_DEF(collections)
RNA_MAIN_LISTBASE_FUNCS_DEF(curves)
RNA_MAIN_LISTBASE_FUNCS_DEF(dynamic_overrides)
RNA_MAIN_LISTBASE_FUNCS_DEF(fonts)
RNA_MAIN_LISTBASE_FUNCS_DEF(gpencils)
RNA_MAIN_LISTBASE_FUNCS_DEF(grease_pencils)
RNA_MAIN_LISTBASE_FUNCS_DEF(hair_curves)
RNA_MAIN_LISTBASE_FUNCS_DEF(images)
RNA_MAIN_LISTBASE_FUNCS_DEF(lattices)
RNA_MAIN_LISTBASE_FUNCS_DEF(libraries)
RNA_MAIN_LISTBASE_FUNCS_DEF(lightprobes)
RNA_MAIN_LISTBASE_FUNCS_DEF(lights)
RNA_MAIN_LISTBASE_FUNCS_DEF(linestyles)
RNA_MAIN_LISTBASE_FUNCS_DEF(masks)
RNA_MAIN_LISTBASE_FUNCS_DEF(materials)
RNA_MAIN_LISTBASE_FUNCS_DEF(meshes)
RNA_MAIN_LISTBASE_FUNCS_DEF(metaballs)
RNA_MAIN_LISTBASE_FUNCS_DEF(movieclips)
RNA_MAIN_LISTBASE_FUNCS_DEF(nodetrees)
RNA_MAIN_LISTBASE_FUNCS_DEF(objects)
RNA_MAIN_LISTBASE_FUNCS_DEF(paintcurves)
RNA_MAIN_LISTBASE_FUNCS_DEF(palettes)
RNA_MAIN_LISTBASE_FUNCS_DEF(particles)
RNA_MAIN_LISTBASE_FUNCS_DEF(pointclouds)
RNA_MAIN_LISTBASE_FUNCS_DEF(scenes)
RNA_MAIN_LISTBASE_FUNCS_DEF(screens)
RNA_MAIN_LISTBASE_FUNCS_DEF(shapekeys)
RNA_MAIN_LISTBASE_FUNCS_DEF(sounds)
RNA_MAIN_LISTBASE_FUNCS_DEF(speakers)
RNA_MAIN_LISTBASE_FUNCS_DEF(texts)
RNA_MAIN_LISTBASE_FUNCS_DEF(textures)
RNA_MAIN_LISTBASE_FUNCS_DEF(volumes)
RNA_MAIN_LISTBASE_FUNCS_DEF(wm)
RNA_MAIN_LISTBASE_FUNCS_DEF(workspaces)
RNA_MAIN_LISTBASE_FUNCS_DEF(worlds)

#  undef RNA_MAIN_LISTBASE_FUNCS_DEF

static void rna_Main_version_get(PointerRNA *ptr, int *value)
{
  Main *bmain = static_cast<Main *>(ptr->data);
  value[0] = bmain->versionfile / 100;
  value[1] = bmain->versionfile % 100;
  value[2] = bmain->subversionfile;
}

static int rna_iterator_BlendData_all_ids_length(PointerRNA *ptr)
{
  Main &bmain = *static_cast<Main *>(ptr->data);

  MainAllIDsIterator internal_iter{bmain};
  return int(internal_iter.size());
}

static void rna_iterator_BlendData_all_ids_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Main &bmain = *static_cast<Main *>(ptr->data);

  iter->parent = *ptr;
  MainAllIDsIterator *internal_iter = MEM_new<MainAllIDsIterator>(__func__, bmain);
  iter->internal.custom = internal_iter;
  iter->valid = (*internal_iter != internal_iter->end());
}

static void rna_iterator_BlendData_all_ids_next(CollectionPropertyIterator *iter)
{
  MainAllIDsIterator *internal_iter = static_cast<MainAllIDsIterator *>(iter->internal.custom);
  (*internal_iter)++;
  iter->valid = (*internal_iter != internal_iter->end());
}

static void rna_iterator_BlendData_all_ids_end(CollectionPropertyIterator *iter)
{
  MainAllIDsIterator *internal_iter = static_cast<MainAllIDsIterator *>(iter->internal.custom);
  MEM_delete(internal_iter);
  iter->internal.custom = nullptr;
}

static PointerRNA rna_iterator_BlendData_all_ids_get(CollectionPropertyIterator *iter)
{
  MainAllIDsIterator *internal_iter = static_cast<MainAllIDsIterator *>(iter->internal.custom);
  ID &id = **internal_iter;
  return RNA_id_pointer_create(&id);
}

#  ifdef UNIT_TEST

static PointerRNA rna_Test_test_get(PointerRNA *ptr)
{
  PointerRNA ret = *ptr;
  ret.type = RNA_Test;

  return ret;
}

#  endif

}  // namespace blender

#else

namespace blender {

/* local convenience types */
using CollectionDefFunc = void(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop);

struct MainCollectionDef {
  const char *identifier;
  const char *type;
  const char *iter_begin;
  const char *name;
  const char *description;
  CollectionDefFunc *func;
};

static void rna_def_main_colorspace(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BlendFileColorspace");
  srna.label("Blend-File Color Space")
      .description("Information about the color space used for data-blocks in a blend file");

  srna.add_enum("working_space")
      .enum_no_context()
      .editable(false)
      .items(rna_enum_dummy_NULL_items)
      .label("Working Space")
      .description(
          "Color space used for all scene linear colors in this file, and "
          "for compositing, shader and geometry nodes processing")
      .translation_context(BLT_I18NCONTEXT_COLOR_MANAGEMENT)
      .funcs("rna_MainColorspace_working_space_get",
             nullptr,
             "rna_MainColorspace_working_space_itemf");

  srna.add_string("working_space_interop_id")
      .editable(false)
      .label("Working Space Interop ID")
      .description(
          "Unique identifier for common color spaces, as defined by the Color Interop Forum. May "
          "be "
          "empty if there is no interop ID for the working space. Common values are "
          "lin_rec709_scene, "
          "lin_rec2020_scene and lin_ap1_scene (for ACEScg)")
      .funcs("rna_MainColorspace_working_space_interop_id_get",
             "rna_MainColorspace_working_space_interop_id_length");
  srna.add_bool("is_missing_opencolorio_config")
      .editable(false)
      .funcs("rna_MainColorspace_is_missing_opencolorio_config_get")
      .label("Missing OpenColorIO Configuration")
      .description(
          "A color space, view or display was not found, which likely means the "
          "OpenColorIO config used to create this blend file is missing");

  srna.add_bool("is_failed_opencolorio_config")
      .editable(false)
      .funcs("rna_MainColorspace_is_failed_opencolorio_config_get")
      .label("Failed OpenColorIO Configuration")
      .description("The requested OpenColorIO config failed to load");

  srna.add_string("ocio_config_path", PROP_FILEPATH)
      .maxlength(FILE_MAX)
      .editable(false)
      .funcs("rna_MainColorspace_ocio_config_path_get",
             "rna_MainColorspace_ocio_config_path_length")
      .label("OpenColorIO Configuration")
      .description("File path or URI of the OpenColorIO configuration currently in use");

  srna.add_enum("ocio_config_source")
      .editable(false)
      .items(rna_enum_ocio_config_source_items)
      .funcs("rna_MainColorspace_ocio_config_source_get")
      .label("OpenColorIO Configuration Source")
      .description("Where the OpenColorIO configuration came from")
      .translation_context(BLT_I18NCONTEXT_EDITOR_PREFERENCES);
}

void RNA_def_main(BlenderRNA *brna)
{
  PropertyRNA *prop;

  /* Plural must match ID-types in `readblenentry.cc`. */
  MainCollectionDef lists[] = {
      {"cameras",
       "Camera",
       "rna_Main_cameras_begin",
       "Cameras",
       "Camera data-blocks",
       RNA_def_main_cameras},
      {"scenes",
       "Scene",
       "rna_Main_scenes_begin",
       "Scenes",
       "Scene data-blocks",
       RNA_def_main_scenes},
      {"objects",
       "Object",
       "rna_Main_objects_begin",
       "Objects",
       "Object data-blocks",
       RNA_def_main_objects},
      {"materials",
       "Material",
       "rna_Main_materials_begin",
       "Materials",
       "Material data-blocks",
       RNA_def_main_materials},
      {"node_groups",
       "NodeTree",
       "rna_Main_nodetrees_begin",
       "Node Groups",
       "Node group data-blocks",
       RNA_def_main_node_groups},
      {"meshes",
       "Mesh",
       "rna_Main_meshes_begin",
       "Meshes",
       "Mesh data-blocks",
       RNA_def_main_meshes},
      {"lights",
       "Light",
       "rna_Main_lights_begin",
       "Lights",
       "Light data-blocks",
       RNA_def_main_lights},
      {"libraries",
       "Library",
       "rna_Main_libraries_begin",
       "Libraries",
       "Library data-blocks",
       RNA_def_main_libraries},
      {"screens",
       "Screen",
       "rna_Main_screens_begin",
       "Screens",
       "Screen data-blocks",
       RNA_def_main_screens},
      {"window_managers",
       "WindowManager",
       "rna_Main_wm_begin",
       "Window Managers",
       "Window manager data-blocks",
       RNA_def_main_window_managers},
      {"images",
       "Image",
       "rna_Main_images_begin",
       "Images",
       "Image data-blocks",
       RNA_def_main_images},
      {"lattices",
       "Lattice",
       "rna_Main_lattices_begin",
       "Lattices",
       "Lattice data-blocks",
       RNA_def_main_lattices},
      {"curves",
       "Curve",
       "rna_Main_curves_begin",
       "Curves",
       "Curve data-blocks",
       RNA_def_main_curves},
      {"metaballs",
       "MetaBall",
       "rna_Main_metaballs_begin",
       "Metaballs",
       "Metaball data-blocks",
       RNA_def_main_metaballs},
      {"fonts",
       "VectorFont",
       "rna_Main_fonts_begin",
       "Vector Fonts",
       "Vector font data-blocks",
       RNA_def_main_fonts},
      {"textures",
       "Texture",
       "rna_Main_textures_begin",
       "Textures",
       "Texture data-blocks",
       RNA_def_main_textures},
      {"brushes",
       "Brush",
       "rna_Main_brushes_begin",
       "Brushes",
       "Brush data-blocks",
       RNA_def_main_brushes},
      {"worlds",
       "World",
       "rna_Main_worlds_begin",
       "Worlds",
       "World data-blocks",
       RNA_def_main_worlds},
      {"collections",
       "Collection",
       "rna_Main_collections_begin",
       "Collections",
       "Collection data-blocks",
       RNA_def_main_collections},
      {"shape_keys",
       "Key",
       "rna_Main_shapekeys_begin",
       "Shape Keys",
       "Shape Key data-blocks",
       nullptr},
      {"texts", "Text", "rna_Main_texts_begin", "Texts", "Text data-blocks", RNA_def_main_texts},
      {"speakers",
       "Speaker",
       "rna_Main_speakers_begin",
       "Speakers",
       "Speaker data-blocks",
       RNA_def_main_speakers},
      {"sounds",
       "Sound",
       "rna_Main_sounds_begin",
       "Sounds",
       "Sound data-blocks",
       RNA_def_main_sounds},
      {"armatures",
       "Armature",
       "rna_Main_armatures_begin",
       "Armatures",
       "Armature data-blocks",
       RNA_def_main_armatures},
      {"actions",
       "Action",
       "rna_Main_actions_begin",
       "Actions",
       "Action data-blocks",
       RNA_def_main_actions},
      {"particles",
       "ParticleSettings",
       "rna_Main_particles_begin",
       "Particles",
       "Particle data-blocks",
       RNA_def_main_particles},
      {"palettes",
       "Palette",
       "rna_Main_palettes_begin",
       "Palettes",
       "Palette data-blocks",
       RNA_def_main_palettes},
      {"annotations",
       "Annotation",
       "rna_Main_gpencils_begin",
       "Annotation",
       "Annotation data-blocks (legacy Grease Pencil)",
       RNA_def_main_annotations},
      {"grease_pencils",
       "GreasePencil",
       "rna_Main_grease_pencils_begin",
       "Grease Pencil",
       "Grease Pencil data-blocks",
       RNA_def_main_grease_pencil},
      {"movieclips",
       "MovieClip",
       "rna_Main_movieclips_begin",
       "Movie Clips",
       "Movie Clip data-blocks",
       RNA_def_main_movieclips},
      {"masks", "Mask", "rna_Main_masks_begin", "Masks", "Masks data-blocks", RNA_def_main_masks},
      {"linestyles",
       "FreestyleLineStyle",
       "rna_Main_linestyles_begin",
       "Line Styles",
       "Line Style data-blocks",
       RNA_def_main_linestyles},
      {"cache_files",
       "CacheFile",
       "rna_Main_cachefiles_begin",
       "Cache Files",
       "Cache Files data-blocks",
       RNA_def_main_cachefiles},
      {"paint_curves",
       "PaintCurve",
       "rna_Main_paintcurves_begin",
       "Paint Curves",
       "Paint Curves data-blocks",
       RNA_def_main_paintcurves},
      {"workspaces",
       "WorkSpace",
       "rna_Main_workspaces_begin",
       "Workspaces",
       "Workspace data-blocks",
       RNA_def_main_workspaces},
      {"lightprobes",
       "LightProbe",
       "rna_Main_lightprobes_begin",
       "Light Probes",
       "Light Probe data-blocks",
       RNA_def_main_lightprobes},
      /**
       * \note The name `hair_curves` is chosen to be different than `curves`,
       * but they are generic curve data-blocks, not just for hair.
       */
      {"hair_curves",
       "Curves",
       "rna_Main_hair_curves_begin",
       "Hair Curves",
       "Hair curve data-blocks",
       RNA_def_main_hair_curves},
      {"pointclouds",
       "PointCloud",
       "rna_Main_pointclouds_begin",
       "Point Clouds",
       "Point cloud data-blocks",
       RNA_def_main_pointclouds},
      {"volumes",
       "Volume",
       "rna_Main_volumes_begin",
       "Volumes",
       "Volume data-blocks",
       RNA_def_main_volumes},
      {"dynamic_overrides",
       "DynamicOverride",
       "rna_Main_dynamic_overrides_begin",
       "Dynamic Overrides",
       "Dynamic Overrides data-blocks",
       RNA_def_main_dynamic_overrides},
      {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr},
  };

  int i;

  rna::StructBuilder srna = rna::add_struct(brna, "BlendData");
  srna.label("Blend-File Data")
      .description("Main data structure representing a .blend file and all its data-blocks")
      .icon(ICON_BLENDER);

  srna.add_string("filepath", PROP_FILEPATH)
      .maxlength(FILE_MAX)
      .funcs("rna_Main_filepath_get", "rna_Main_filepath_length")
      .editable(false)
      .label("Filename")
      .description("Path to the .blend file");

  srna.add_bool("is_dirty")
      .editable(false)
      .funcs("rna_Main_is_dirty_get")
      .label("File Has Unsaved Changes")
      .description("Have recent edits been saved to disk");

  srna.add_bool("is_saved")
      .editable(false)
      .funcs("rna_Main_is_saved_get")
      .label("File is Saved")
      .description("Has the current session been saved to disk as a .blend file");

  srna.add_bool("use_autopack")
      .funcs("rna_Main_use_autopack_get", "rna_Main_use_autopack_set")
      .label("Use Auto-Pack")
      .description("Automatically pack all external data into .blend file");

  prop = srna.add_int_array("version", 3, PROP_XYZ)
             .label("Version")
             .description("File format version the .blend file was saved with")
             .range(0, INT_MAX)
             .funcs("rna_Main_version_get")
             .editable(false)
             .py_copy();

  for (i = 0; lists[i].name; i++) {
    prop = srna.add_collection(lists[i].identifier)
               .struct_type(lists[i].type)
               .funcs(lists[i].iter_begin,
                      "rna_iterator_listbase_next",
                      "rna_iterator_listbase_end",
                      "rna_iterator_listbase_get")
               .label(lists[i].name)
               .description(lists[i].description);

    /* collection functions */
    CollectionDefFunc *func = lists[i].func;
    if (func) {
      func(brna, prop);
    }
  }

  rna_def_main_colorspace(brna);

  srna.add_pointer("colorspace")
      .never_null()
      .struct_type("BlendFileColorspace")
      .funcs("rna_Main_colorspace_get")
      .label("Color Space")
      .description("Information about the color space used for data-blocks in a blend file");

  srna.add_collection("all_ids")
      .editable(false)
      .override_no_comparison(false)
      .struct_type("ID")
      .funcs("rna_iterator_BlendData_all_ids_begin",
             "rna_iterator_BlendData_all_ids_next",
             "rna_iterator_BlendData_all_ids_end",
             "rna_iterator_BlendData_all_ids_get",
             "rna_iterator_BlendData_all_ids_length")
      .label("All Data-Blocks")
      .description(
          "Read-only list of all IDs listed in Blender data-base. Warning: Order is not "
          "guaranteed "
          "and should be considered an internal implementation detail");

  srna.add_pointer("project")
      .editable(false)
      .struct_type("BlenderProject")
      .funcs("rna_Main_blender_project_get")
      .label("Project")
      .description("The currently active Blender project, if any")
      .translation_context(BLT_I18NCONTEXT_EDITOR_PREFERENCES);

  RNA_api_main(srna);

#  ifdef UNIT_TEST

  RNA_define_verify_sdna(0);

  srna.add_pointer("test").struct_type("Test").funcs("rna_Test_test_get");

  RNA_define_verify_sdna(1);

#  endif
}

}  // namespace blender

#endif
