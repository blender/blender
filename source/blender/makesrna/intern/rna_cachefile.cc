/* SPDX-FileCopyrightText: 2016 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "DNA_cachefile_types.h"
#include "DNA_scene_types.h"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

namespace blender {

static const EnumPropertyItem rna_enum_velocity_unit_items_data[] = {
    {CACHEFILE_VELOCITY_UNIT_SECOND, "SECOND", 0, "Second", ""},
    {CACHEFILE_VELOCITY_UNIT_FRAME, "FRAME", 0, "Frame", ""},
};

const Span<EnumPropertyItem> rna_enum_velocity_unit_items = rna_enum_velocity_unit_items_data;

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "BLI_listbase.hh"
#  include "BLI_math_base_c.hh"

#  include "BKE_cachefile.hh"
#  include "BKE_context.hh"
#  include "BKE_report.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "WM_api.hh"
#  include "WM_types.hh"

#  ifdef WITH_ALEMBIC
#    include "ABC_alembic.h"
#  endif

namespace blender {

static void rna_CacheFile_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  CacheFile *cache_file = static_cast<CacheFile *>(ptr->data);

  DEG_id_tag_update(&cache_file->id, ID_RECALC_SYNC_TO_EVAL);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, nullptr);
}

static void rna_CacheFileLayer_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  CacheFile *cache_file = id_cast<CacheFile *>(ptr->owner_id);

  DEG_id_tag_update(&cache_file->id, ID_RECALC_SYNC_TO_EVAL);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, nullptr);
}

static void rna_CacheFile_object_paths_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  CacheFile *cache_file = static_cast<CacheFile *>(ptr->data);
  rna_iterator_listbase_begin(iter, ptr, &cache_file->object_paths, nullptr);
}

static PointerRNA rna_CacheFile_active_layer_get(PointerRNA *ptr)
{
  CacheFile *cache_file = id_cast<CacheFile *>(ptr->owner_id);
  return RNA_pointer_create_with_parent(
      *ptr, RNA_CacheFileLayer, BKE_cachefile_get_active_layer(cache_file));
}

static void rna_CacheFile_active_layer_set(PointerRNA *ptr, PointerRNA value, ReportList *reports)
{
  CacheFile *cache_file = id_cast<CacheFile *>(ptr->owner_id);
  int index = BLI_findindex(&cache_file->layers, value.data);
  if (index == -1) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Layer '%s' not found in object '%s'",
                (static_cast<CacheFileLayer *>(value.data))->filepath,
                cache_file->id.name + 2);
    return;
  }

  cache_file->active_layer = index + 1;
}

static int rna_CacheFile_active_layer_index_get(PointerRNA *ptr)
{
  CacheFile *cache_file = id_cast<CacheFile *>(ptr->owner_id);
  return cache_file->active_layer - 1;
}

static void rna_CacheFile_active_layer_index_set(PointerRNA *ptr, int value)
{
  CacheFile *cache_file = id_cast<CacheFile *>(ptr->owner_id);
  cache_file->active_layer = value + 1;
}

static void rna_CacheFile_active_layer_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  CacheFile *cache_file = id_cast<CacheFile *>(ptr->owner_id);

  *min = 0;
  *max = max_ii(0, cache_file->layers.count() - 1);
}

static void rna_CacheFileLayer_hidden_flag_set(PointerRNA *ptr, const bool value)
{
  CacheFileLayer *layer = static_cast<CacheFileLayer *>(ptr->data);

  if (value) {
    layer->flag |= CACHEFILE_LAYER_HIDDEN;
  }
  else {
    layer->flag &= ~CACHEFILE_LAYER_HIDDEN;
  }
}

static CacheFileLayer *rna_CacheFile_layer_new(CacheFile *cache_file,
                                               bContext *C,
                                               ReportList *reports,
                                               const char *filepath)
{
  CacheFileLayer *layer = BKE_cachefile_add_layer(cache_file, filepath);
  if (layer == nullptr) {
    BKE_reportf(
        reports, RPT_ERROR, "Cannot add a layer to CacheFile '%s'", cache_file->id.name + 2);
    return nullptr;
  }

  Depsgraph *depsgraph = CTX_data_ensure_evaluated_depsgraph(C);
  BKE_cachefile_reload(depsgraph, cache_file);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, nullptr);
  return layer;
}

static void rna_CacheFile_layer_remove(CacheFile *cache_file, bContext *C, PointerRNA *layer_ptr)
{
  CacheFileLayer *layer = static_cast<CacheFileLayer *>(layer_ptr->data);
  BKE_cachefile_remove_layer(cache_file, layer);
  Depsgraph *depsgraph = CTX_data_ensure_evaluated_depsgraph(C);
  BKE_cachefile_reload(depsgraph, cache_file);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, nullptr);
}

}  // namespace blender

#else

namespace blender {

/* cachefile.object_paths */
static void rna_def_alembic_object_path(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CacheObjectPath");
  srna.sdna("CacheObjectPath")
      .label("Object Path")
      .description("Path of an object inside of an Alembic archive")
      .icon(ICON_NONE);

  RNA_define_lib_overridable(true);

  srna.add_string("path")
      .label("Path")
      .description("Object path")
      .translation_context(BLT_I18NCONTEXT_EDITOR_FILEBROWSER)
      .name_property();

  RNA_define_lib_overridable(false);
}

/* cachefile.object_paths */
static void rna_def_cachefile_object_paths(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CacheObjectPaths");
  srna.sdna("CacheFile").label("Object Paths").description("Collection of object paths");
}

static void rna_def_cachefile_layer(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CacheFileLayer");
  srna.sdna("CacheFileLayer")
      .label("Cache Layer")
      .description(
          "Layer of the cache, used to load or override data from the first the first layer");

  srna.add_string("filepath", PROP_FILEPATH)
      .label("File Path")
      .description("Path to the archive")
      .path_supports_blend_relative()
      .update("rna_CacheFileLayer_update");

  srna.add_bool("hide_layer")
      .sdna("flag", CACHEFILE_LAYER_HIDDEN)
      .funcs(nullptr, "rna_CacheFileLayer_hidden_flag_set")
      .icon(ICON_HIDE_OFF, -1)
      .label("Hide Layer")
      .description("Do not load data from this layer")
      .update("rna_CacheFileLayer_update");
}

static void rna_def_cachefile_layers(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("CacheFileLayers");
  rna::StructBuilder srna = rna::add_struct(brna, "CacheFileLayers");
  srna.sdna("CacheFile").label("Cache Layers").description("Collection of cache layers");

  srna.add_pointer("active")
      .struct_type("CacheFileLayer")
      .funcs("rna_CacheFile_active_layer_get", "rna_CacheFile_active_layer_set")
      .editable()
      .label("Active Layer")
      .description("Active layer of the CacheFile");

  /* Add a layer. */
  rna::FunctionBuilder func = srna.add_function("new", "rna_CacheFile_layer_new");
  func.use_reports().use_context().description("Add a new layer");
  func.add_string("filepath")
      .label("")
      .description("File path to the archive used as a layer")
      .default_value("File Path")
      .required();
  /* Return type. */
  func.add_pointer("layer")
      .struct_type("CacheFileLayer")
      .label("")
      .description("Newly created layer")
      .never_null()
      .function_return();

  /* Remove a layer. */
  func = srna.add_function("remove", "rna_CacheFile_layer_remove");
  func.use_context().description("Remove an existing layer from the cache file");
  func.add_pointer("layer")
      .struct_type("CacheFileLayer")
      .label("")
      .description("Layer to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_cachefile(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CacheFile", "ID");
  srna.sdna("CacheFile").label("CacheFile").icon(ICON_FILE);

  RNA_define_lib_overridable(true);

  PropertyRNA *prop = srna.add_string("filepath", PROP_FILEPATH)
                          .label("File Path")
                          .description("Path to external displacements file")
                          .path_supports_blend_relative()
                          .update("rna_CacheFile_update");

  srna.add_bool("is_sequence")
      .label("Sequence")
      .description("Whether the cache is separated in a series of files")
      .update("rna_CacheFile_update");

  /* ----------------- For Scene time ------------------- */

  srna.add_bool("override_frame")
      .label("Override Frame")
      .description(
          "Whether to use a custom frame for looking up data in the cache file,"
          " instead of using the current scene frame")
      .update("rna_CacheFile_update");

  srna.add_float("frame")
      .sdna("frame")
      .range(-MAXFRAME, MAXFRAME)
      .label("Frame")
      .description(
          "The time to use for looking up the data in the cache file,"
          " or to determine which file to use in a file sequence")
      .update("rna_CacheFile_update");

  srna.add_float("frame_offset")
      .sdna("frame_offset")
      .range(-MAXFRAME, MAXFRAME)
      .label("Frame Offset")
      .description(
          "Subtracted from the current frame to use for "
          "looking up the data in the cache file, or to "
          "determine which file to use in a file sequence")
      .update("rna_CacheFile_update");

  /* ----------------- Axis Conversion ----------------- */

  srna.add_enum("forward_axis")
      .sdna("forward_axis")
      .items(rna_enum_object_axis_items)
      .label("Forward")
      .update("rna_CacheFile_update");

  srna.add_enum("up_axis")
      .sdna("up_axis")
      .items(rna_enum_object_axis_items)
      .label("Up")
      .update("rna_CacheFile_update");

  srna.add_float("scale")
      .sdna("scale")
      .range(0.0001f, 1000.0f)
      .label("Scale")
      .description(
          "Value by which to enlarge or shrink the object with respect to the world's origin"
          " (only applicable through a Transform Cache constraint)")
      .update("rna_CacheFile_update");

  /* object paths */
  srna.add_collection("object_paths")
      .sdna("object_paths")
      .funcs("rna_CacheFile_object_paths_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_iterator_listbase_get")
      .struct_type("CacheObjectPath")
      .srna("CacheObjectPaths")
      .label("Object Paths")
      .description("Paths of the objects inside the Alembic archive");

  /* ----------------- Alembic Velocity Attribute ----------------- */

  srna.add_string("velocity_name")
      .label("Velocity Attribute")
      .description("Name of the Alembic attribute used for generating motion blur data")
      .update("rna_CacheFile_update")
      .animatable(false);

  srna.add_enum("velocity_unit")
      .sdna("velocity_unit")
      .items(rna_enum_velocity_unit_items)
      .label("Velocity Unit")
      .description(
          "Define how the velocity vectors are interpreted with regard to time, 'frame' means "
          "the delta time is 1 frame, 'second' means the delta time is 1 / FPS")
      .translation_context(BLT_I18NCONTEXT_UNIT)
      .update("rna_CacheFile_update")
      .animatable(false);

  /* ----------------- Alembic Layers ----------------- */

  prop = srna.add_collection("layers")
             .sdna("layers")
             .struct_type("CacheFileLayer")
             .overridable_library(false)
             .label("Cache Layers")
             .description("Layers of the cache");
  rna_def_cachefile_layers(brna, prop);

  srna.add_int("active_index", PROP_UNSIGNED)
      .animatable(false)
      .sdna("active_layer")
      .funcs("rna_CacheFile_active_layer_index_get",
             "rna_CacheFile_active_layer_index_set",
             "rna_CacheFile_active_layer_index_range");

  RNA_define_lib_overridable(false);

  rna_def_cachefile_object_paths(brna);

  rna_def_animdata_common(srna);
}

void RNA_def_cachefile(BlenderRNA *brna)
{
  rna_def_cachefile(brna);
  rna_def_alembic_object_path(brna);
  rna_def_cachefile_layer(brna);
}

}  // namespace blender

#endif
