/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "DNA_pointcloud_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "BKE_attribute.h"

namespace blender {

static const EnumPropertyItem rna_enum_pointcloud_type_items_data[] = {
    {int(PointCloudType::Points),
     "POINTS",
     0,
     "Points",
     "Simple point cloud represented by points with position and radius"},
    {int(PointCloudType::GSplat),
     "GAUSSIAN_SPLAT",
     0,
     "3D Gaussian Splat",
     "A point cloud that represents the original 3D Gaussian Splats technique"},
};

const Span<EnumPropertyItem> rna_enum_pointcloud_type_items = rna_enum_pointcloud_type_items_data;

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "BLI_math_vector_c.hh"
#  include "BLI_virtual_array.hh"

#  include "BKE_customdata.hh"
#  include "BKE_pointcloud.hh"

#  include "DEG_depsgraph.hh"

#  include "WM_api.hh"
#  include "WM_types.hh"

namespace blender {

static PointCloud *rna_pointcloud(const PointerRNA *ptr)
{
  return id_cast<PointCloud *>(ptr->owner_id);
}

static float3 *get_pointcloud_positions(PointCloud *pointcloud)
{
  return pointcloud->positions_for_write().data();
}

static const float3 *get_pointcloud_positions_const(const PointCloud *pointcloud)
{
  return pointcloud->positions().data();
}

static int rna_Point_index_get_const(const PointerRNA *ptr)
{
  const PointCloud *pointcloud = rna_pointcloud(ptr);
  const float3 *co = static_cast<const float3 *>(ptr->data);
  const float3 *positions = get_pointcloud_positions_const(pointcloud);
  return int(co - positions);
}

static int rna_Point_index_get(PointerRNA *ptr)
{
  return rna_Point_index_get_const(ptr);
}

static int rna_PointCloud_points_length(PointerRNA *ptr)
{
  const PointCloud *pointcloud = rna_pointcloud(ptr);
  return pointcloud->totpoint;
}

static void rna_PointCloud_points_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  PointCloud *pointcloud = rna_pointcloud(ptr);
  rna_iterator_array_begin(iter,
                           ptr,
                           get_pointcloud_positions(pointcloud),
                           sizeof(float3),
                           pointcloud->totpoint,
                           false,
                           nullptr);
}

bool rna_PointCloud_points_lookup_int(PointerRNA *ptr, int index, PointerRNA *r_ptr)
{
  PointCloud *pointcloud = rna_pointcloud(ptr);
  if (index < 0 || index >= pointcloud->totpoint) {
    return false;
  }
  rna_pointer_create_with_ancestors(
      *ptr, RNA_Point, &get_pointcloud_positions(pointcloud)[index], *r_ptr);
  return true;
}

static void rna_Point_location_get(PointerRNA *ptr, float value[3])
{
  copy_v3_v3(value, *static_cast<const float3 *>(ptr->data));
}

static void rna_Point_location_set(PointerRNA *ptr, const float value[3])
{
  *static_cast<float3 *>(ptr->data) = float3(value);
}

static float rna_Point_radius_get(PointerRNA *ptr)
{
  const PointCloud *pointcloud = rna_pointcloud(ptr);
  return pointcloud->radius().get(rna_Point_index_get_const(ptr));
}

static void rna_Point_radius_set(PointerRNA *ptr, float value)
{
  PointCloud *pointcloud = rna_pointcloud(ptr);
  pointcloud->radius_for_write()[rna_Point_index_get_const(ptr)] = value;
}

static std::optional<std::string> rna_Point_path(const PointerRNA *ptr)
{
  return fmt::format("points[{}]", rna_Point_index_get_const(ptr));
}

static void rna_PointCloud_update_data(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  /* cheating way for importers to avoid slow updates */
  if (id->us > 0) {
    DEG_id_tag_update(id, 0);
    WM_main_add_notifier(NC_GEOM | ND_DATA, id);
  }
}

static void rna_PointCloud_resize(PointCloud *pointcloud, const int size)
{
  pointcloud_resize(*pointcloud, size);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_point(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "Point");
  srna.label("Point").description("Point in a point cloud").path_func("rna_Point_path");

  srna.add_float_array("co", 3, PROP_TRANSLATION)
      .funcs("rna_Point_location_get", "rna_Point_location_set")
      .label("Location")
      .update("rna_PointCloud_update_data");

  srna.add_float("radius", PROP_DISTANCE)
      .funcs("rna_Point_radius_get", "rna_Point_radius_set")
      .label("Radius")
      .update("rna_PointCloud_update_data");

  srna.add_int("index", PROP_UNSIGNED)
      .editable(false)
      .funcs("rna_Point_index_get")
      .label("Index")
      .description("Index of this point");
}

static void rna_def_pointcloud(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "PointCloud", "ID");
  srna.label("Point Cloud").description("Point cloud data-block").icon(ICON_POINTCLOUD_DATA);

  /* geometry */
  srna.add_collection("points")
      .struct_type("Point")
      .override_ignore()
      .funcs("rna_PointCloud_points_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_PointCloud_points_length",
             "rna_PointCloud_points_lookup_int")
      .label("Points");
  rna::FunctionBuilder func = srna.add_function("resize", "rna_PointCloud_resize");
  func.add_int("size")
      .label("Size")
      .description("New number of points")
      .range(0, INT_MAX)
      .required();

  /* materials */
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

  rna_def_attributes_common(srna, AttributeOwnerType::PointCloud);

  /* Type. */
  srna.add_enum("type")
      .items(rna_enum_pointcloud_type_items)
      .label("Type")
      .description("Representation type of the pointcloud")
      .update("rna_PointCloud_update_data");

  /* common */
  rna_def_animdata_common(srna);
}

void RNA_def_pointcloud(BlenderRNA *brna)
{
  rna_def_point(brna);
  rna_def_pointcloud(brna);
}

}  // namespace blender

#endif
