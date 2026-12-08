/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#include <optional>

#include "BLI_function_ref.hh"
#include "MEM_guardedalloc.h"

#include "DNA_material_types.h"
#include "DNA_object_types.h"
#include "DNA_pointcloud_types.h"

#include "BLI_bounds.hh"
#include "BLI_index_range.hh"
#include "BLI_math_vector.hh"
#include "BLI_resource_scope.hh"
#include "BLI_span.hh"
#include "BLI_utildefines.hh"
#include "BLI_vector.hh"

#include "BKE_anim_data.hh"
#include "BKE_attribute_legacy_convert.hh"
#include "BKE_attribute_storage.hh"
#include "BKE_attribute_storage_blend_write.hh"
#include "BKE_bake_data_block_id.hh"
#include "BKE_customdata.hh"
#include "BKE_geometry_set.hh"
#include "BKE_idtype.hh"
#include "BKE_lib_id.hh"
#include "BKE_lib_query.hh"
#include "BKE_material.hh"
#include "BKE_modifier.hh"
#include "BKE_object.hh"
#include "BKE_object_types.hh"
#include "BKE_pointcloud.hh"

#include "BLT_translation.hh"

#include "DEG_depsgraph_query.hh"

#include "BLO_read_write.hh"

#include "attribute_storage_access.hh"

namespace blender {

constexpr StringRef ATTR_POSITION = "position";

static void pointcloud_init_data(ID *id)
{
  PointCloud *pointcloud = id_cast<PointCloud *>(id);
  INIT_DEFAULT_STRUCT_AFTER(pointcloud, id);

  new (&pointcloud->attribute_storage.wrap()) bke::AttributeStorage();
  pointcloud->runtime = new bke::PointCloudRuntime();
}

static void pointcloud_copy_data(Main * /*bmain*/,
                                 std::optional<Library *> /*owner_library*/,
                                 ID *id_dst,
                                 const ID *id_src,
                                 const int /*flag*/)
{
  PointCloud *pointcloud_dst = id_cast<PointCloud *>(id_dst);
  const PointCloud *pointcloud_src = id_cast<const PointCloud *>(id_src);
  pointcloud_dst->mat = MEM_dupalloc(pointcloud_src->mat);

  new (&pointcloud_dst->attribute_storage.wrap())
      bke::AttributeStorage(pointcloud_src->attribute_storage.wrap());

  pointcloud_dst->runtime = new bke::PointCloudRuntime();
  pointcloud_dst->runtime->bounds_cache = pointcloud_src->runtime->bounds_cache;
  pointcloud_dst->runtime->bounds_with_radius_cache =
      pointcloud_src->runtime->bounds_with_radius_cache;
  pointcloud_dst->runtime->bvh_cache = pointcloud_src->runtime->bvh_cache;
  if (pointcloud_src->runtime->bake_materials) {
    pointcloud_dst->runtime->bake_materials = std::make_unique<bke::bake::BakeMaterialsList>(
        *pointcloud_src->runtime->bake_materials);
  }

  pointcloud_dst->pointcloud_batch_cache = nullptr;
  pointcloud_dst->gsplat_batch_cache = nullptr;
}

static void pointcloud_free_data(ID *id)
{
  PointCloud *pointcloud = id_cast<PointCloud *>(id);
  BKE_animdata_free(&pointcloud->id, false);
  BKE_pointcloud_batch_cache_free(pointcloud);
  pointcloud->attribute_storage.wrap().~AttributeStorage();
  MEM_SAFE_DELETE(pointcloud->mat);
  delete pointcloud->runtime;
}

static void pointcloud_foreach_id(ID *id, LibraryForeachIDData *data)
{
  PointCloud *pointcloud = id_cast<PointCloud *>(id);
  for (int i = 0; i < pointcloud->totcol; i++) {
    BKE_LIB_FOREACHID_PROCESS_IDSUPER(data, pointcloud->mat[i], IDWALK_CB_USER);
  }
}

static void pointcloud_foreach_working_space_color(ID *id,
                                                   const IDTypeForeachColorFunctionCallback &fn)
{
  PointCloud *pointcloud = id_cast<PointCloud *>(id);
  pointcloud->attribute_storage.wrap().foreach_working_space_color(fn);
}

static void pointcloud_blend_write(BlendWriter *writer, ID *id, const void *id_address)
{
  using namespace blender::bke;
  PointCloud *pointcloud = id_cast<PointCloud *>(id);

  ResourceScope scope;
  bke::AttributeStorage::BlendWriteData attribute_data{writer, scope};
  attribute_storage_blend_write_prepare(
      pointcloud->attribute_storage.wrap(),
      !writer->is_undo(),
      [&](const AttrDomain /*domain*/) { return pointcloud->totpoint; },
      attribute_data);

  if (attribute_data.attributes.is_empty()) {
    pointcloud->attribute_storage.dna_attributes = nullptr;
    pointcloud->attribute_storage.dna_attributes_num = 0;
  }
  else {
    pointcloud->attribute_storage.dna_attributes = attribute_data.attributes.data();
    pointcloud->attribute_storage.dna_attributes_num = attribute_data.attributes.size();
  }
  writer->generated_pointer_tag(pointcloud->attribute_storage.dna_attributes);

  CustomData_reset(&pointcloud->pdata_legacy);

  /* Write LibData */
  writer->write_id_struct(
      id_address, pointcloud, [](BlendStructWriter<PointCloud> &struct_writer) {
        struct_writer.generated_ptr(offsetof(PointCloud, attribute_storage.dna_attributes));
      });
  BKE_id_blend_write(writer, &pointcloud->id);

  /* Direct data */
  pointcloud->attribute_storage.wrap().blend_write(*writer, attribute_data);

  writer->write_pointer_array(pointcloud->totcol, pointcloud->mat);
}

static void pointcloud_blend_read_data(BlendDataReader *reader, ID *id)
{
  PointCloud *pointcloud = id_cast<PointCloud *>(id);

  /* Geometry */
  CustomData_blend_read(reader, &pointcloud->pdata_legacy, pointcloud->totpoint);
  pointcloud->attribute_storage.wrap().blend_read(
      *reader, [&](const bke::AttrDomain /*domain*/) { return pointcloud->totpoint; });

  /* Materials */
  BLO_read_pointer_array_and_validate_size(reader, &pointcloud->mat, &pointcloud->totcol);

  pointcloud->runtime = new bke::PointCloudRuntime();
}

IDTypeInfo IDType_ID_PT = {
    .id_code = PointCloud::id_type,
    .id_filter = FILTER_ID_PT,
    .dependencies_id_types = FILTER_ID_MA,
    .main_listbase_index = INDEX_ID_PT,
    .struct_size = sizeof(PointCloud),
    .name = "PointCloud",
    .name_plural = N_("pointclouds"),
    .translation_context = BLT_I18NCONTEXT_ID_POINTCLOUD,
    .flags = IDTYPE_FLAGS_APPEND_IS_REUSABLE,
    .asset_type_info = nullptr,

    .init_data = pointcloud_init_data,
    .copy_data = pointcloud_copy_data,
    .free_data = pointcloud_free_data,
    .sanitize_data = nullptr,
    .make_local = nullptr,
    .foreach_id = pointcloud_foreach_id,
    .foreach_cache = nullptr,
    .foreach_path = nullptr,
    .foreach_working_space_color = pointcloud_foreach_working_space_color,
    .foreach_asset_weak_reference = nullptr,
    .owner_pointer_get = nullptr,
    .foreach_embedded_id = nullptr,

    .blend_write = pointcloud_blend_write,
    .blend_read_data = pointcloud_blend_read_data,
    .blend_read_after_liblink = nullptr,

    .blend_read_undo_preserve = nullptr,

    .lib_override_apply_post = nullptr,
};

Span<float3> PointCloud::positions() const
{
  return bke::get_span_attribute<float3>(
             this->attribute_storage.wrap(), bke::AttrDomain::Point, "position", this->totpoint)
      .value_or(Span<float3>());
}
MutableSpan<float3> PointCloud::positions_for_write()
{
  return bke::get_mutable_attribute<float3>(
      this->attribute_storage.wrap(), bke::AttrDomain::Point, "position", this->totpoint);
}

VArray<float> PointCloud::radius() const
{
  return bke::get_varray_attribute<float>(
      this->attribute_storage.wrap(), bke::AttrDomain::Point, "radius", this->totpoint, 0.01f);
}
MutableSpan<float> PointCloud::radius_for_write()
{
  return bke::get_mutable_attribute<float>(
      this->attribute_storage.wrap(), bke::AttrDomain::Point, "radius", this->totpoint, 0.01f);
}

PointCloud *BKE_pointcloud_add(Main *bmain, const char *name)
{
  PointCloud *pointcloud = BKE_id_new<PointCloud>(bmain, name);

  return pointcloud;
}

PointCloud *BKE_pointcloud_new_nomain(const PointCloudType type, const int totpoint)
{
  PointCloud *pointcloud = static_cast<PointCloud *>(BKE_libblock_alloc(
      nullptr, ID_PT, BKE_idtype_idcode_to_name(ID_PT), LIB_ID_CREATE_LOCALIZE));

  BKE_libblock_init_empty(&pointcloud->id);

  pointcloud->type = type;
  pointcloud->totpoint = totpoint;

  pointcloud->attributes_for_write().add<float3>(
      "position", bke::AttrDomain::Point, bke::AttributeInitConstruct());

  return pointcloud;
}

void BKE_pointcloud_nomain_to_pointcloud(PointCloud *pointcloud_src, PointCloud *pointcloud_dst)
{
  BLI_assert(pointcloud_src->id.tag & ID_TAG_NO_MAIN);

  pointcloud_dst->type = pointcloud_src->type;

  pointcloud_dst->totpoint = pointcloud_src->totpoint;
  pointcloud_dst->attribute_storage.wrap() = std::move(pointcloud_src->attribute_storage.wrap());

  pointcloud_dst->runtime->bounds_cache = pointcloud_src->runtime->bounds_cache;
  pointcloud_dst->runtime->bounds_with_radius_cache =
      pointcloud_src->runtime->bounds_with_radius_cache;
  pointcloud_dst->runtime->bvh_cache = pointcloud_src->runtime->bvh_cache;

  BKE_id_free(nullptr, pointcloud_src);
}

std::optional<Bounds<float3>> PointCloud::bounds_min_max(const bool use_radius) const
{
  using namespace blender::bke;
  if (this->totpoint == 0) {
    return std::nullopt;
  }
  if (use_radius) {
    this->runtime->bounds_with_radius_cache.ensure([&](Bounds<float3> &r_bounds) {
      const VArray<float> radius = this->radius();
      if (const std::optional radius_single = radius.get_if_single()) {
        r_bounds = *this->bounds_min_max(false);
        r_bounds.pad(*radius_single);
        return;
      }
      const Span radius_span = radius.get_internal_span();
      r_bounds = *bounds::min_max_with_radii(this->positions(), radius_span);
    });
  }
  else {
    this->runtime->bounds_cache.ensure(
        [&](Bounds<float3> &r_bounds) { r_bounds = *bounds::min_max(this->positions()); });
  }
  return use_radius ? this->runtime->bounds_with_radius_cache.data() :
                      this->runtime->bounds_cache.data();
}

void PointCloud::bounds_set_eager(const Bounds<float3> &bounds)
{
  this->runtime->bounds_cache.ensure([&](Bounds<float3> &r_bounds) { r_bounds = bounds; });
}

std::optional<int> PointCloud::material_index_max() const
{
  if (this->totpoint == 0) {
    return std::nullopt;
  }
  std::optional<int> max_material_index = bounds::max<int>(
      this->attributes()
          .lookup_or_default<int>("material_index", bke::AttrDomain::Point, 0)
          .varray);
  if (max_material_index.has_value()) {
    max_material_index = std::clamp(*max_material_index, 0, MAXMAT);
  }
  return max_material_index;
}

void PointCloud::count_memory(MemoryCounter &memory) const
{
  this->attribute_storage.wrap().count_memory(memory);
}

bke::AttributeAccessor PointCloud::attributes() const
{
  return bke::AttributeAccessor(this, bke::pointcloud_attribute_accessor_functions());
}

bke::MutableAttributeAccessor PointCloud::attributes_for_write()
{
  return bke::MutableAttributeAccessor(this, bke::pointcloud_attribute_accessor_functions());
}

bool BKE_pointcloud_attribute_required(const PointCloud * /*pointcloud*/, const StringRef name)
{
  return name == ATTR_POSITION;
}

void BKE_pointcloud_material_remap(PointCloud *pointcloud, const uint *remap, const int remap_num)
{
  BKE_material_attr_indices_remap(pointcloud->attributes_for_write(), remap, remap_num);
}

void pointcloud_copy_parameters(const PointCloud &src, PointCloud &dst)
{
  dst.type = src.type;
  dst.flag = src.flag;
  MEM_SAFE_DELETE(dst.mat);
  dst.mat = MEM_new_array_uninitialized<Material *>(src.totcol, __func__);
  dst.totcol = src.totcol;
  MutableSpan(dst.mat, dst.totcol).copy_from(Span(src.mat, src.totcol));
}

void pointcloud_resize(PointCloud &pointcloud, const int size)
{
  BLI_assert(size > 0);

  const int old_totpoint = pointcloud.totpoint;

  if (size == old_totpoint) {
    return;
  }

  pointcloud.totpoint = size;

  bke::MutableAttributeAccessor attributes = pointcloud.attributes_for_write();
  if (old_totpoint == 0) {
    /* If there were no points before, ensure the position attribute exists. */
    attributes.add<float3>("position", bke::AttrDomain::Point, bke::AttributeInitConstruct());
  }

  pointcloud.attribute_storage.wrap().resize(bke::AttrDomain::Point, pointcloud.totpoint);

  if (size > old_totpoint) {
    /* Initialize new points. */
    fill_attribute_range_default(
        attributes, bke::AttrDomain::Point, {}, IndexRange::from_begin_end(old_totpoint, size));
  }
}

/* Dependency Graph */

PointCloud *BKE_pointcloud_copy_for_eval(const PointCloud *pointcloud_src)
{
  return reinterpret_cast<PointCloud *>(
      BKE_id_copy_ex(nullptr, &pointcloud_src->id, nullptr, LIB_ID_COPY_LOCALIZE));
}

static void pointcloud_evaluate_modifiers(Depsgraph *depsgraph,
                                          Scene *scene,
                                          Object *object,
                                          bke::GeometrySet &geometry_set)
{
  /* Modifier evaluation modes. */
  const bool use_render = (DEG_get_mode(depsgraph) == DAG_EVAL_RENDER);
  const int required_mode = use_render ? eModifierMode_Render : eModifierMode_Realtime;
  ModifierApplyFlag apply_flag = use_render ? MOD_APPLY_RENDER : MOD_APPLY_USECACHE;
  const ModifierEvalContext mectx = {depsgraph, object, apply_flag};

  BKE_modifiers_clear_errors(object);

  /* Get effective list of modifiers to execute. Some effects like shape keys
   * are added as virtual modifiers before the user created modifiers. */
  VirtualModifierData virtual_modifier_data;
  ModifierData *md = BKE_modifiers_get_virtual_modifierlist(object, &virtual_modifier_data);

  /* Evaluate modifiers. */
  for (; md; md = md->next) {
    const ModifierTypeInfo *mti = BKE_modifier_get_info(md->type);

    if (!BKE_modifier_is_enabled(scene, md, required_mode)) {
      continue;
    }

    bke::ScopedModifierTimer modifier_timer{*md};

    if (mti->modify_geometry_set) {
      mti->modify_geometry_set(md, &mectx, &geometry_set);
    }
  }
}

static PointCloud *take_pointcloud_ownership_from_geometry_set(bke::GeometrySet &geometry_set)
{
  if (!geometry_set.has<bke::PointCloudComponent>()) {
    return nullptr;
  }
  bke::PointCloudComponent &pointcloud_component =
      geometry_set.get_component_for_write<bke::PointCloudComponent>();
  PointCloud *pointcloud = pointcloud_component.release();
  if (pointcloud != nullptr) {
    /* Add back, but as read-only non-owning component. */
    pointcloud_component.replace(pointcloud, bke::GeometryOwnershipType::ReadOnly);
  }
  else {
    /* The component was empty, we can also remove it. */
    geometry_set.remove<bke::PointCloudComponent>();
  }
  return pointcloud;
}

void BKE_pointcloud_data_update(Depsgraph *depsgraph, Scene *scene, Object *object)
{
  /* Free any evaluated data and restore original data. */
  BKE_object_free_derived_caches(object);

  /* Evaluate modifiers. */
  PointCloud *pointcloud = id_cast<PointCloud *>(object->data);
  bke::GeometrySet geometry_set = bke::GeometrySet::from_pointcloud(
      pointcloud, bke::GeometryOwnershipType::ReadOnly);
  pointcloud_evaluate_modifiers(depsgraph, scene, object, geometry_set);

  PointCloud *pointcloud_eval = take_pointcloud_ownership_from_geometry_set(geometry_set);

  /* If the geometry set did not contain a point cloud, we still create an empty one. */
  if (pointcloud_eval == nullptr) {
    pointcloud_eval = BKE_pointcloud_new_nomain(pointcloud->type, 0);
  }

  /* Assign evaluated object. */
  const bool eval_is_owned = pointcloud_eval != pointcloud;
  BKE_object_eval_assign_data(object, &pointcloud_eval->id, eval_is_owned);
  object->runtime->geometry_set_eval = new bke::GeometrySet(std::move(geometry_set));
}

void PointCloud::tag_positions_changed()
{
  this->runtime->bounds_cache.tag_dirty();
  this->runtime->bounds_with_radius_cache.tag_dirty();
  this->runtime->bvh_cache.tag_dirty();
}

void PointCloud::tag_radii_changed()
{
  this->runtime->bounds_with_radius_cache.tag_dirty();
}

/* Draw Cache */

void (*BKE_pointcloud_batch_cache_dirty_tag_cb)(PointCloud *pointcloud, int mode) = nullptr;
void (*BKE_pointcloud_batch_cache_free_cb)(PointCloud *pointcloud) = nullptr;
void (*BKE_gsplat_batch_cache_dirty_tag_cb)(PointCloud *pointcloud, int mode) = nullptr;
void (*BKE_gsplat_batch_cache_free_cb)(PointCloud *pointcloud) = nullptr;

void BKE_pointcloud_batch_cache_dirty_tag(PointCloud *pointcloud, int mode)
{
  if (pointcloud->pointcloud_batch_cache) {
    BKE_pointcloud_batch_cache_dirty_tag_cb(pointcloud, mode);
  }
  if (pointcloud->gsplat_batch_cache) {
    BKE_gsplat_batch_cache_dirty_tag_cb(pointcloud, mode);
  }
}

void BKE_pointcloud_batch_cache_free(PointCloud *pointcloud)
{
  if (pointcloud->pointcloud_batch_cache) {
    BKE_pointcloud_batch_cache_free_cb(pointcloud);
  }
  if (pointcloud->gsplat_batch_cache) {
    BKE_gsplat_batch_cache_free_cb(pointcloud);
  }
}

namespace bke {

PointCloud *pointcloud_new_no_attributes(const PointCloudType type, const int totpoint)
{
  PointCloud *pointcloud = BKE_id_new_nomain<PointCloud>(nullptr);
  pointcloud->type = type;
  pointcloud->totpoint = totpoint;
  return pointcloud;
}

void pointcloud_translate(PointCloud &pointcloud, const float3 &translation)
{
  if (math::is_zero(translation)) {
    return;
  }

  std::optional<Bounds<float3>> bounds;
  if (pointcloud.runtime->bounds_cache.is_cached()) {
    bounds = pointcloud.runtime->bounds_cache.data();
  }

  MutableAttributeAccessor attributes = pointcloud.attributes_for_write();
  SpanAttributeWriter position = attributes.ensure_for_write_span<float3>("position",
                                                                          AttrDomain::Point);
  math::translate_points(position.span, translation);
  position.finish();

  if (bounds) {
    bounds->min += translation;
    bounds->max += translation;
    pointcloud.runtime->bounds_cache.ensure([&](Bounds<float3> &r_data) { r_data = *bounds; });
  }
}

}  // namespace bke
}  // namespace blender
