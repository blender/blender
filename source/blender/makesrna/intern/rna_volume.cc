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

#include "DNA_scene_types.h"
#include "DNA_volume_types.h"

#include "BKE_volume_enums.hh"

#include "BLI_string_utf8_symbols.hh"

#include "BLT_translation.hh"
struct DummyVolumeGridData;
namespace blender {

const EnumPropertyItem rna_enum_volume_grid_data_type_items[] = {
    {VOLUME_GRID_BOOLEAN, "BOOLEAN", 0, "Boolean", "Boolean"},
    {VOLUME_GRID_FLOAT, "FLOAT", 0, "Float", "Single precision float"},
    {VOLUME_GRID_DOUBLE, "DOUBLE", 0, "Double", "Double precision"},
    {VOLUME_GRID_INT, "INT", 0, "Integer", "32-bit integer"},
    {VOLUME_GRID_INT64, "INT64", 0, "Integer 64-bit", "64-bit integer"},
    {VOLUME_GRID_MASK, "MASK", 0, "Mask", "No data, boolean mask of active voxels"},
    {VOLUME_GRID_VECTOR_FLOAT, "VECTOR_FLOAT", 0, "Vector", "3D float vector"},
    {VOLUME_GRID_VECTOR_DOUBLE, "VECTOR_DOUBLE", 0, "Double Vector", "3D double vector"},
    {VOLUME_GRID_VECTOR_INT, "VECTOR_INT", 0, "Integer Vector", "3D integer vector"},
    {VOLUME_GRID_POINTS,
     "POINTS",
     0,
     "Points (Unsupported)",
     "Points grid, currently unsupported by volume objects"},
    {VOLUME_GRID_UNKNOWN, "UNKNOWN", 0, "Unknown", "Unsupported data type"},
    {0, nullptr, 0, nullptr, nullptr},
};

}

/**
 * Dummy type used as a stand-in for the actual #VolumeGridData class. Generated RNA callbacks need
 * a C struct as the main "self" argument. The struct does not have to be an actual DNA struct.
 * This dummy struct is used as a placeholder for the callbacks and reinterpreted as the actual
 * VolumeGrid type.
 */
#ifdef RNA_RUNTIME

#  include "BLI_math_base_c.hh"

#  include "BKE_volume.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "WM_api.hh"
#  include "WM_types.hh"

namespace blender {

static std::optional<std::string> rna_VolumeRender_path(const PointerRNA * /*ptr*/)
{
  return "render";
}

static std::optional<std::string> rna_VolumeDisplay_path(const PointerRNA * /*ptr*/)
{
  return "display";
}

/* Updates */

static void rna_Volume_update_display(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Volume *volume = id_cast<Volume *>(ptr->owner_id);
  WM_main_add_notifier(NC_GEOM | ND_DATA, volume);
}

static void rna_Volume_update_filepath(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Volume *volume = id_cast<Volume *>(ptr->owner_id);
  BKE_volume_unload(volume);
  DEG_id_tag_update(&volume->id, ID_RECALC_SYNC_TO_EVAL);
  WM_main_add_notifier(NC_GEOM | ND_DATA, volume);
}

static void rna_Volume_update_is_sequence(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_Volume_update_filepath(bmain, scene, ptr);
  DEG_relations_tag_update(bmain);
}

static void rna_Volume_velocity_grid_set(PointerRNA *ptr, const char *value)
{
  Volume *volume = static_cast<Volume *>(ptr->data);
  if (!BKE_volume_set_velocity_grid_by_name(volume, value)) {
    WM_global_reportf(RPT_ERROR, "Could not find grid with name %s", value);
  }
  WM_main_add_notifier(NC_GEOM | ND_DATA, volume);
}

/* Grid */

static void rna_VolumeGrid_name_get(PointerRNA *ptr, char *value)
{
  auto *grid = static_cast<const bke::VolumeGridData *>(ptr->data);
  strcpy(value, bke::volume_grid::get_name(*grid).c_str());
}

static int rna_VolumeGrid_name_length(PointerRNA *ptr)
{
  auto *grid = static_cast<const bke::VolumeGridData *>(ptr->data);
  return bke::volume_grid::get_name(*grid).size();
}

static int rna_VolumeGrid_data_type_get(PointerRNA *ptr)
{
  const auto *grid = static_cast<const bke::VolumeGridData *>(ptr->data);
  return bke::volume_grid::get_type(*grid);
}

static int rna_VolumeGrid_channels_get(PointerRNA *ptr)
{
  const auto *grid = static_cast<const bke::VolumeGridData *>(ptr->data);
  return bke::volume_grid::get_channels_num(bke::volume_grid::get_type(*grid));
}

static void rna_VolumeGrid_matrix_object_get(PointerRNA *ptr, float *value)
{
  auto *grid = static_cast<const bke::VolumeGridData *>(ptr->data);
  *reinterpret_cast<float4x4 *>(value) = bke::volume_grid::get_transform_matrix(*grid);
}

static bool rna_VolumeGrid_is_loaded_get(PointerRNA *ptr)
{
  auto *grid = static_cast<const bke::VolumeGridData *>(ptr->data);
  return bke::volume_grid::is_loaded(*grid);
}

static bool rna_VolumeGrid_load(ID * /*id*/, DummyVolumeGridData *dummy_grid)
{
  auto *grid = reinterpret_cast<const bke::VolumeGridData *>(dummy_grid);
  bke::volume_grid::load(*grid);
  return bke::volume_grid::error_message_from_load(*grid).empty();
}

static void rna_VolumeGrid_unload(ID * /*id*/, DummyVolumeGridData * /*dummy_grid*/)
{
  /* This is handled transparently. The grid is unloaded automatically if it's not used and the
   * memory cache is full. */
}

/* Grids Iterator */

static void rna_Volume_grids_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Volume *volume = static_cast<Volume *>(ptr->data);
  int num_grids = BKE_volume_num_grids(volume);
  iter->internal.count.ptr = volume;
  iter->internal.count.item = 0;
  iter->valid = (iter->internal.count.item < num_grids);
}

static void rna_Volume_grids_next(CollectionPropertyIterator *iter)
{
  Volume *volume = static_cast<Volume *>(iter->internal.count.ptr);
  int num_grids = BKE_volume_num_grids(volume);
  iter->internal.count.item++;
  iter->valid = (iter->internal.count.item < num_grids);
}

static void rna_Volume_grids_end(CollectionPropertyIterator * /*iter*/) {}

static PointerRNA rna_Volume_grids_get(CollectionPropertyIterator *iter)
{
  Volume *volume = static_cast<Volume *>(iter->internal.count.ptr);
  const bke::VolumeGridData *grid = BKE_volume_grid_get(volume, iter->internal.count.item);
  return RNA_pointer_create_with_parent(iter->parent, RNA_VolumeGrid, (void *)grid);
}

static int rna_Volume_grids_length(PointerRNA *ptr)
{
  Volume *volume = static_cast<Volume *>(ptr->data);
  return BKE_volume_num_grids(volume);
}

/* Active Grid */

static void rna_VolumeGrids_active_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  Volume *volume = static_cast<Volume *>(ptr->data);
  int num_grids = BKE_volume_num_grids(volume);

  *min = 0;
  *max = max_ii(0, num_grids - 1);
}

static int rna_VolumeGrids_active_index_get(PointerRNA *ptr)
{
  Volume *volume = static_cast<Volume *>(ptr->data);
  int num_grids = BKE_volume_num_grids(volume);
  return clamp_i(volume->active_grid, 0, max_ii(num_grids - 1, 0));
}

static void rna_VolumeGrids_active_index_set(PointerRNA *ptr, int value)
{
  Volume *volume = static_cast<Volume *>(ptr->data);
  volume->active_grid = value;
}

/* Loading */

static bool rna_VolumeGrids_is_loaded_get(PointerRNA *ptr)
{
  Volume *volume = static_cast<Volume *>(ptr->data);
  return BKE_volume_is_loaded(volume);
}

/* Error Message */

static void rna_VolumeGrids_error_message_get(PointerRNA *ptr, char *value)
{
  Volume *volume = static_cast<Volume *>(ptr->data);
  strcpy(value, BKE_volume_grids_error_msg(volume));
}

static int rna_VolumeGrids_error_message_length(PointerRNA *ptr)
{
  Volume *volume = static_cast<Volume *>(ptr->data);
  return strlen(BKE_volume_grids_error_msg(volume));
}

/* Frame Filepath */
static void rna_VolumeGrids_frame_filepath_get(PointerRNA *ptr, char *value)
{
  Volume *volume = static_cast<Volume *>(ptr->data);
  strcpy(value, BKE_volume_grids_frame_filepath(volume));
}

static int rna_VolumeGrids_frame_filepath_length(PointerRNA *ptr)
{
  Volume *volume = static_cast<Volume *>(ptr->data);
  return strlen(BKE_volume_grids_frame_filepath(volume));
}

static bool rna_Volume_load(Volume *volume, Main *bmain)
{
  return BKE_volume_load(volume, bmain);
}

static bool rna_Volume_save(Volume *volume, Main *bmain, ReportList *reports, const char *filepath)
{
  return BKE_volume_save(volume, bmain, reports, filepath);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_volume_grid(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "VolumeGrid");
  srna.sdna("DummyVolumeGridData")
      .label("Volume Grid")
      .description("3D volume grid")
      .icon(ICON_VOLUME_DATA);

  srna.add_string("name")
      .editable(false)
      .funcs("rna_VolumeGrid_name_get", "rna_VolumeGrid_name_length")
      .label("Name")
      .description("Volume grid name")
      .name_property();

  srna.add_enum("data_type")
      .editable(false)
      .funcs("rna_VolumeGrid_data_type_get")
      .items(rna_enum_volume_grid_data_type_items)
      .label("Data Type")
      .description("Data type of voxel values")
      .translation_context(BLT_I18NCONTEXT_ID_VOLUME);

  srna.add_int("channels", PROP_UNSIGNED)
      .editable(false)
      .funcs("rna_VolumeGrid_channels_get")
      .label("Channels")
      .description("Number of dimensions of the grid data type");

  srna.add_float_array("matrix_object", {4, 4}, PROP_MATRIX)
      .editable(false)
      .funcs("rna_VolumeGrid_matrix_object_get")
      .label("Matrix Object")
      .description("Transformation matrix from voxel index to object space");

  srna.add_bool("is_loaded")
      .editable(false)
      .funcs("rna_VolumeGrid_is_loaded_get")
      .label("Is Loaded")
      .description("Grid tree is loaded in memory");
  /* API */

  rna::FunctionBuilder func = srna.add_function("load", "rna_VolumeGrid_load");
  func.description("Load grid tree from file").use_self_id();
  func.add_bool("success")
      .label("")
      .description("True if grid tree was successfully loaded")
      .function_return();

  func = srna.add_function("unload", "rna_VolumeGrid_unload");
  func.use_self_id().description(
      "Unload grid tree and voxel data from memory, leaving only metadata");
}

static void rna_def_volume_grids(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("VolumeGrids");
  rna::StructBuilder srna = rna::add_struct(brna, "VolumeGrids");
  srna.sdna("Volume").label("Volume Grids").description("3D volume grids");

  srna.add_int("active_index", PROP_UNSIGNED)
      .funcs("rna_VolumeGrids_active_index_get",
             "rna_VolumeGrids_active_index_set",
             "rna_VolumeGrids_active_index_range")
      .label("Active Grid Index")
      .description("Index of active volume grid")
      .update("rna_Volume_update_display");

  srna.add_string("error_message")
      .editable(false)
      .funcs("rna_VolumeGrids_error_message_get", "rna_VolumeGrids_error_message_length")
      .label("Error Message")
      .description("If loading grids failed, error message with details");

  srna.add_bool("is_loaded")
      .editable(false)
      .funcs("rna_VolumeGrids_is_loaded_get")
      .label("Is Loaded")
      .description("List of grids and metadata are loaded in memory");

  srna.add_int("frame")
      .sdna("runtime->frame")
      .editable(false)
      .label("Frame")
      .description(
          "Frame number that volume grids will be loaded at, based on scene time "
          "and volume parameters");

  srna.add_string("frame_filepath", PROP_FILEPATH)
      .path_supports_blend_relative()
      .editable(false)
      .funcs("rna_VolumeGrids_frame_filepath_get", "rna_VolumeGrids_frame_filepath_length")
      .label("Frame File Path")
      .description(
          "Volume file used for loading the volume at the current frame. Empty "
          "if the volume has not be loaded or the frame only exists in memory.");

  /* API */

  rna::FunctionBuilder func = srna.add_function("load", "rna_Volume_load");
  func.description("Load list of grids and metadata from file").use_main();
  func.add_bool("success")
      .label("")
      .description("True if grid list was successfully loaded")
      .function_return();

  func = srna.add_function("unload", "BKE_volume_unload");
  func.description("Unload all grid and voxel data from memory");

  func = srna.add_function("save", "rna_Volume_save");
  func.description("Save grids and metadata to file").use_main().use_reports();
  func.add_string("filepath", PROP_FILEPATH)
      .label("")
      .description("File path to save to")
      .required();
  func.add_bool("success")
      .label("")
      .description("True if grid list was successfully loaded")
      .function_return();
}

static void rna_def_volume_display(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "VolumeDisplay");
  srna.label("Volume Display")
      .description("Volume object display settings for 3D viewport")
      .sdna("VolumeDisplay")
      .path_func("rna_VolumeDisplay_path");

  srna.add_float("density")
      .animatable(false)
      .range(0.00001, FLT_MAX)
      .soft_range(0.1, 100.0)
      .step(1)
      .label("Density")
      .description("Thickness of volume display in the viewport")
      .update("rna_Volume_update_display");

  static const EnumPropertyItem wireframe_type_items[] = {
      {VOLUME_WIREFRAME_NONE, "NONE", 0, "None", "Don't display volume in wireframe mode"},
      {VOLUME_WIREFRAME_BOUNDS,
       "BOUNDS",
       0,
       "Bounds",
       "Display single bounding box for the entire grid"},
      {VOLUME_WIREFRAME_BOXES,
       "BOXES",
       0,
       "Boxes",
       "Display bounding boxes for nodes in the volume tree"},
      {VOLUME_WIREFRAME_POINTS,
       "POINTS",
       0,
       "Points",
       "Display points for nodes in the volume tree"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem wireframe_detail_items[] = {
      {VOLUME_WIREFRAME_COARSE,
       "COARSE",
       0,
       "Coarse",
       "Display one box or point for each intermediate tree node"},
      {VOLUME_WIREFRAME_FINE,
       "FINE",
       0,
       "Fine",
       "Display box for each leaf node containing 8" BLI_STR_UTF8_MULTIPLICATION_SIGN "8 voxels"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem interpolation_method_items[] = {
      {VOLUME_DISPLAY_INTERP_LINEAR, "LINEAR", 0, "Linear", "Good smoothness and speed"},
      {VOLUME_DISPLAY_INTERP_CUBIC,
       "CUBIC",
       0,
       "Cubic",
       "Smoothed high quality interpolation, but slower"},
      {VOLUME_DISPLAY_INTERP_CLOSEST, "CLOSEST", 0, "Closest", "No interpolation"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem axis_slice_position_items[] = {
      {VOLUME_SLICE_AXIS_AUTO,
       "AUTO",
       0,
       "Auto",
       "Adjust slice direction according to the view direction"},
      {VOLUME_SLICE_AXIS_X, "X", 0, "X", "Slice along the X axis"},
      {VOLUME_SLICE_AXIS_Y, "Y", 0, "Y", "Slice along the Y axis"},
      {VOLUME_SLICE_AXIS_Z, "Z", 0, "Z", "Slice along the Z axis"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("wireframe_type")
      .items(wireframe_type_items)
      .label("Wireframe")
      .description("Type of wireframe display")
      .update("rna_Volume_update_display");

  srna.add_enum("wireframe_detail")
      .items(wireframe_detail_items)
      .label("Wireframe Detail")
      .description("Amount of detail for wireframe display")
      .update("rna_Volume_update_display");

  srna.add_enum("interpolation_method")
      .items(interpolation_method_items)
      .label("Interpolation")
      .description("Interpolation method to use for volumes in solid mode")
      .update("rna_Volume_update_display");

  srna.add_bool("use_slice")
      .sdna("axis_slice_method", VOLUME_AXIS_SLICE_SINGLE)
      .label("Slice")
      .description("Perform a single slice of the domain object")
      .update("rna_Volume_update_display");

  srna.add_enum("slice_axis")
      .items(axis_slice_position_items)
      .label("Axis")
      .update("rna_Volume_update_display");

  srna.add_float("slice_depth", PROP_FACTOR)
      .range(0.0, 1.0)
      .step(0.1)
      .label("Position")
      .description("Position of the slice")
      .update("rna_Volume_update_display");
}

static void rna_def_volume_render(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "VolumeRender");
  srna.label("Volume Render")
      .description("Volume object render settings")
      .sdna("VolumeRender")
      .path_func("rna_VolumeRender_path");

  static const EnumPropertyItem precision_items[] = {
      {VOLUME_PRECISION_FULL, "FULL", 0, "Full", "Use 32-bit floating-point numbers for all data"},
      {VOLUME_PRECISION_HALF, "HALF", 0, "Half", "Use 16-bit floating-point numbers for all data"},
      {VOLUME_PRECISION_VARIABLE, "VARIABLE", 0, "Variable", "Use variable bit quantization"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("precision")
      .items(precision_items)
      .label("Precision")
      .description(
          "Specify volume data precision. Lower values reduce memory consumption "
          "at the cost of detail.")
      .update("rna_Volume_update_display");

  static const EnumPropertyItem space_items[] = {
      {VOLUME_SPACE_OBJECT,
       "OBJECT",
       0,
       "Object",
       "Keep volume opacity and detail the same regardless of object scale"},
      {VOLUME_SPACE_WORLD,
       "WORLD",
       0,
       "World",
       "Specify volume step size and density in world space"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("space")
      .items(space_items)
      .label("Space")
      .description("Specify volume density and step size in object or world space")
      .update("rna_Volume_update_display");

  srna.add_float("step_size", PROP_DISTANCE)
      .animatable(false)
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 100.0)
      .step(1)
      .label("Step Size")
      .description(
          "Distance between volume samples. Lower values render more detail at "
          "the cost of performance. If set to zero, the step size is "
          "automatically determined based on voxel size.")
      .update("rna_Volume_update_display");

  srna.add_float("clipping")
      .sdna("clipping")
      .range(0.0, 1.0)
      .step(0.1)
      .label("Clipping")
      .description("Value under which voxels are considered empty space to optimize rendering")
      .update("rna_Volume_update_display");
}

static void rna_def_volume(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "Volume", "ID");
  srna.label("Volume").description("Volume data-block for 3D volume grids").icon(ICON_VOLUME_DATA);

  /* File */
  srna.add_string("filepath", PROP_FILEPATH)
      .path_supports_blend_relative()
      .animatable(false)
      .label("File Path")
      .description("Volume file used by this Volume data-block")
      .update("rna_Volume_update_filepath");

  srna.add_pointer("packed_file").sdna("packedfile").label("Packed File");

  /* Sequence */
  srna.add_bool("is_sequence")
      .animatable(false)
      .label("Sequence")
      .description("Whether the cache is separated in a series of files")
      .update("rna_Volume_update_is_sequence");

  srna.add_int("frame_start", PROP_TIME)
      .animatable(false)
      .range(MINAFRAMEF, MAXFRAMEF)
      .label("Start Frame")
      .description("Global starting frame of the sequence, assuming first has a #1")
      .update("rna_Volume_update_filepath");

  srna.add_int("frame_duration")
      .animatable(false)
      .range(0, MAXFRAMEF)
      .label("Frames")
      .description("Number of frames of the sequence to use")
      .update("rna_Volume_update_filepath");

  srna.add_int("frame_offset")
      .label("Offset")
      .description("Offset the number of the frame to use in the animation")
      .update("rna_Volume_update_filepath");

  static const EnumPropertyItem sequence_mode_items[] = {
      {VOLUME_SEQUENCE_CLIP, "CLIP", 0, "Clip", "Hide frames outside the specified frame range"},
      {VOLUME_SEQUENCE_EXTEND,
       "EXTEND",
       0,
       "Extend",
       "Repeat the start frame before, and the end frame after the frame range"},
      {VOLUME_SEQUENCE_REPEAT, "REPEAT", 0, "Repeat", "Cycle the frames in the sequence"},
      {VOLUME_SEQUENCE_PING_PONG,
       "PING_PONG",
       0,
       "Ping-Pong",
       "Repeat the frames, reversing the playback direction every other cycle"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("sequence_mode")
      .animatable(false)
      .items(sequence_mode_items)
      .label("Sequence Mode")
      .description("Sequence playback mode")
      .translation_context(BLT_I18NCONTEXT_ID_VOLUME)
      .update("rna_Volume_update_filepath");

  /* Grids */
  prop = srna.add_collection("grids")
             .struct_type("VolumeGrid")
             .label("Grids")
             .description("3D volume grids")
             .funcs("rna_Volume_grids_begin",
                    "rna_Volume_grids_next",
                    "rna_Volume_grids_end",
                    "rna_Volume_grids_get",
                    "rna_Volume_grids_length");
  rna_def_volume_grids(brna, prop);

  /* Materials */
  srna.add_collection("materials")
      .sdna("mat", "totcol")
      .struct_type("Material")
      .label("Materials")
      .srna("IDMaterials") /* see rna_ID.cc */
      .funcs(nullptr,
             nullptr,
             nullptr,
             nullptr,
             nullptr,
             nullptr,
             nullptr,
             "rna_IDMaterials_assign_int");

  /* Display */
  srna.add_pointer("display")
      .never_null()
      .sdna("display")
      .struct_type("VolumeDisplay")
      .label("Display")
      .description("Volume display settings for 3D viewport");

  /* Render */
  srna.add_pointer("render")
      .never_null()
      .sdna("render")
      .struct_type("VolumeRender")
      .label("Render")
      .description("Volume render settings for 3D viewport");

  /* Velocity. */
  srna.add_string("velocity_grid")
      .sdna("velocity_grid")
      .funcs(nullptr, nullptr, "rna_Volume_velocity_grid_set")
      .label("Velocity Grid")
      .description(
          "Name of the velocity field, or the base name if the velocity is split into multiple "
          "grids");

  srna.add_enum("velocity_unit")
      .sdna("velocity_unit")
      .items(rna_enum_velocity_unit_items)
      .label("Velocity Unit")
      .description(
          "Define how the velocity vectors are interpreted with regard to time, 'frame' means "
          "the delta time is 1 frame, 'second' means the delta time is 1 / FPS")
      .translation_context(BLT_I18NCONTEXT_UNIT)
      .animatable(false);

  srna.add_float("velocity_scale")
      .sdna("velocity_scale")
      .range(0.0f, FLT_MAX)
      .label("Velocity Scale")
      .description("Factor to control the amount of motion blur");

  /* Scalar grids for velocity. */
  srna.add_string("velocity_x_grid")
      .sdna("runtime->velocity_x_grid")
      .editable(false)
      .label("Velocity X Grid")
      .description(
          "Name of the grid for the X axis component of the velocity field if it "
          "was split into multiple grids");

  srna.add_string("velocity_y_grid")
      .sdna("runtime->velocity_y_grid")
      .editable(false)
      .label("Velocity Y Grid")
      .description(
          "Name of the grid for the Y axis component of the velocity field if it "
          "was split into multiple grids");

  srna.add_string("velocity_z_grid")
      .sdna("runtime->velocity_z_grid")
      .editable(false)
      .label("Velocity Z Grid")
      .description(
          "Name of the grid for the Z axis component of the velocity field if it "
          "was split into multiple grids");

  /* Common */
  rna_def_animdata_common(srna);
}

void RNA_def_volume(BlenderRNA *brna)
{
  rna_def_volume_grid(brna);
  rna_def_volume_display(brna);
  rna_def_volume_render(brna);
  rna_def_volume(brna);
}

}  // namespace blender

#endif
