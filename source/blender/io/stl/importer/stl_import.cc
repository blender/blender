/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup stl
 */

#include <cstring>
#include <fcntl.h>
#include <optional>
#ifndef WIN32
#  include <unistd.h>
#else
#  include <io.h>
#endif

#include "BKE_context.hh"
#include "BKE_layer.hh"
#include "BKE_lib_id.hh"
#include "BKE_library.hh"
#include "BKE_mesh.hh"
#include "BKE_object.hh"
#include "BKE_report.hh"

#include "DNA_collection_types.h"
#include "DNA_layer_types.h"
#include "DNA_scene_types.h"

#include "BLI_fileops.hh"
#include "BLI_math_matrix_c.hh"
#include "BLI_math_rotation_c.hh"
#include "BLI_memory_utils.hh"
#include "BLI_mmap.hh"
#include "BLI_span.hh"
#include "BLI_string.hh"
#include "BLI_vector.hh"

#include "DNA_object_types.h"

#include "DEG_depsgraph.hh"
#include "DEG_depsgraph_build.hh"

#include "stl_data.hh"
#include "stl_import.hh"
#include "stl_import_ascii_reader.hh"
#include "stl_import_mesh.hh"

#include "CLG_log.h"

namespace blender {

static CLG_LogRef LOG = {"io.stl"};

namespace io::stl {

/** A file's contents, memory mapped when possible to avoid copying them. */
class FileContents {
  BLI_mmap_file *mmap_file_ = nullptr;
  Vector<char> buffer_;
  Span<char> data_;

 public:
  FileContents(const int file, const char *filepath)
  {
    mmap_file_ = BLI_mmap_open(file);
    if (mmap_file_) {
      data_ = {static_cast<const char *>(BLI_mmap_get_pointer(mmap_file_)),
               int64_t(BLI_mmap_get_length(mmap_file_))};
    }
    /* Memory mapping can fail, for example for empty files or some network file systems. */
    else if (std::optional<Vector<char>> buffer = BLI_file_read_binary_as_mem(filepath)) {
      buffer_ = std::move(*buffer);
      data_ = buffer_;
    }
  }

  FileContents(const FileContents &other) = delete;
  FileContents &operator=(const FileContents &other) = delete;

  ~FileContents()
  {
    if (mmap_file_) {
      BLI_mmap_free(mmap_file_);
    }
  }

  Span<char> data() const
  {
    return data_;
  }

  /** Failed reads from a memory mapping return zeros, so check this after using the data. */
  bool any_io_error() const
  {
    return mmap_file_ && BLI_mmap_any_io_error(mmap_file_);
  }
};

/**
 * Detect STL file type by comparing file size with expected file size,
 * could check if file starts with "solid", but some files do not adhere,
 * this is the same as the old Python importer.
 */
static Mesh *read_stl_data(const Span<char> data, const bool use_custom_normals)
{
  uint32_t tris_num = 0;
  if (data.size() < BINARY_HEADER_SIZE + sizeof(tris_num)) {
    CLOG_ERROR(&LOG, "STL Importer: File is too small");
    return nullptr;
  }
  memcpy(&tris_num, data.data() + BINARY_HEADER_SIZE, sizeof(tris_num));
  const Span<char> tris_data = data.drop_front(BINARY_HEADER_SIZE + sizeof(tris_num));
  if (tris_data.size() != int64_t(tris_num) * int64_t(BINARY_STRIDE)) {
    return read_stl_ascii(data, use_custom_normals);
  }
  const Span<PackedTriangle> tris(reinterpret_cast<const PackedTriangle *>(tris_data.data()),
                                  tris_num);
  return stl_mesh_from_triangles(tris, use_custom_normals);
}

Mesh *read_stl_file(const STLImportParams &import_params)
{
  const char *filepath = import_params.filepath;
  const int file = BLI_open(filepath, O_BINARY | O_RDONLY, 0);
  if (file == -1) {
    CLOG_ERROR(&LOG, "Failed to open STL file: '%s'.", filepath);
    BKE_reportf(import_params.reports, RPT_ERROR, "STL Import: Cannot open file '%s'", filepath);
    return nullptr;
  }
  BLI_SCOPED_DEFER([&]() { close(file); });

  const FileContents contents(file, filepath);
  Mesh *mesh = read_stl_data(contents.data(), import_params.use_facet_normal);
  if (mesh == nullptr) {
    CLOG_ERROR(&LOG, "STL Importer: Failed to import mesh '%s'", filepath);
    BKE_reportf(import_params.reports,
                RPT_ERROR,
                "STL Import: Failed to import mesh from file '%s'",
                filepath);
    return nullptr;
  }

  if (contents.any_io_error()) {
    CLOG_ERROR(&LOG, "STL Importer: Failed to read file");
    BKE_id_free(nullptr, mesh);
    mesh = nullptr;
  }

  return mesh;
}

void importer_main(const bContext *C, const STLImportParams &import_params)
{
  Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  importer_main(bmain, scene, view_layer, import_params);
}

void importer_main(Main *bmain,
                   Scene *scene,
                   ViewLayer *view_layer,
                   const STLImportParams &import_params)
{
  /* Name used for both mesh and object. */
  char ob_name[FILE_MAX];
  STRNCPY(ob_name, BLI_path_basename(import_params.filepath));
  BLI_path_extension_strip(ob_name);

  Mesh *mesh = read_stl_file(import_params);
  if (!mesh) {
    return;
  }

  Mesh *mesh_in_main = BKE_mesh_add(bmain, ob_name);
  BKE_mesh_nomain_to_mesh(mesh, mesh_in_main, nullptr);
  BKE_view_layer_base_deselect_all(*bmain, scene, view_layer);
  LayerCollection *lc = BKE_layer_collection_get_active_editable(view_layer);
  if (!ID_IS_EDITABLE(lc->collection)) {
    BKE_report(import_params.reports,
               RPT_WARNING,
               "Could not find an editable collection in current scene, imported data will not be "
               "instantiated");
  }
  Object *obj = BKE_object_add_only_object(bmain, OB_MESH, ob_name);
  obj->data = id_cast<ID *>(mesh_in_main);
  BKE_collection_object_add(bmain, lc->collection, obj);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  if (Base *base = BKE_view_layer_base_find(view_layer, obj)) {
    /* `base` will be nullptr if the Object could not be instantiated in the current viewlayer. */
    BKE_view_layer_base_select_and_set_active(view_layer, base);
  }

  float global_scale = import_params.global_scale;
  if ((scene->unit.system != USER_UNIT_NONE) && import_params.use_scene_unit) {
    global_scale /= scene->unit.scale_length;
  }
  float scale_vec[3] = {global_scale, global_scale, global_scale};
  float obmat3x3[3][3];
  unit_m3(obmat3x3);
  float obmat4x4[4][4];
  unit_m4(obmat4x4);
  /* +Y-forward and +Z-up are the Blender's default axis settings. */
  mat3_from_axis_conversion(
      IO_AXIS_Y, IO_AXIS_Z, import_params.forward_axis, import_params.up_axis, obmat3x3);
  copy_m4_m3(obmat4x4, obmat3x3);
  rescale_m4(obmat4x4, scale_vec);
  BKE_object_apply_mat4(obj, obmat4x4, true, false);

  DEG_id_tag_update(&lc->collection->id, ID_RECALC_SYNC_TO_EVAL);
  int flags = ID_RECALC_TRANSFORM | ID_RECALC_GEOMETRY | ID_RECALC_ANIMATION |
              ID_RECALC_BASE_FLAGS;
  DEG_id_tag_update_ex(bmain, &obj->id, flags);
  DEG_id_tag_update(&scene->id, ID_RECALC_BASE_FLAGS);
  DEG_relations_tag_update(bmain);
}
}  // namespace io::stl
}  // namespace blender
