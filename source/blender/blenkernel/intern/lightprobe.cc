/* SPDX-FileCopyrightText: Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#include <cstring>

#include "MEM_safe_multiply.h"

#include "DNA_collection_types.h"
#include "DNA_lightprobe_types.h"
#include "DNA_object_types.h"

#include "BLI_math_base_c.hh"
#include "BLI_utildefines.hh"

#include "BKE_idtype.hh"
#include "BKE_lib_id.hh"
#include "BKE_lib_query.hh"
#include "BKE_lightprobe.h"

#include "BLT_translation.hh"

#include "BLO_read_write.hh"

namespace blender {

static void lightprobe_init_data(ID *id)
{
  LightProbe *probe = id_cast<LightProbe *>(id);
  INIT_DEFAULT_STRUCT_AFTER(probe, id);
}

static void lightprobe_foreach_id(ID *id, LibraryForeachIDData *data)
{
  LightProbe *probe = id_cast<LightProbe *>(id);

  BKE_LIB_FOREACHID_PROCESS_IDSUPER(data, probe->visibility_grp, IDWALK_CB_NOP);
}

static void lightprobe_blend_write(BlendWriter *writer, ID *id, const void *id_address)
{
  LightProbe *prb = id_cast<LightProbe *>(id);

  /* write LibData */
  writer->write_id_struct(id_address, prb);
  BKE_id_blend_write(writer, &prb->id);
}

IDTypeInfo IDType_ID_LP = {
    .id_code = LightProbe::id_type,
    .id_filter = FILTER_ID_LP,
    .dependencies_id_types = FILTER_ID_IM,
    .main_listbase_index = INDEX_ID_LP,
    .struct_size = sizeof(LightProbe),
    .name = "LightProbe",
    .name_plural = N_("lightprobes"),
    .translation_context = BLT_I18NCONTEXT_ID_LIGHTPROBE,
    .flags = IDTYPE_FLAGS_APPEND_IS_REUSABLE,
    .asset_type_info = nullptr,

    .init_data = lightprobe_init_data,
    .copy_data = nullptr,
    .free_data = nullptr,
    .sanitize_data = nullptr,
    .make_local = nullptr,
    .foreach_id = lightprobe_foreach_id,
    .foreach_cache = nullptr,
    .foreach_path = nullptr,
    .foreach_working_space_color = nullptr,
    .foreach_asset_weak_reference = nullptr,
    .owner_pointer_get = nullptr,
    .foreach_embedded_id = nullptr,

    .blend_write = lightprobe_blend_write,
    .blend_read_data = nullptr,
    .blend_read_after_liblink = nullptr,

    .blend_read_undo_preserve = nullptr,

    .lib_override_apply_post = nullptr,
};

void BKE_lightprobe_type_set(LightProbe *probe, const eLightProbeType lightprobe_type)
{
  probe->type = lightprobe_type;

  switch (probe->type) {
    case LIGHTPROBE_TYPE_VOLUME:
      probe->distinf = 0.3f;
      probe->falloff = 1.0f;
      probe->clipsta = 0.01f;
      break;
    case LIGHTPROBE_TYPE_PLANE:
      probe->distinf = 0.1f;
      probe->falloff = 0.5f;
      probe->clipsta = 0.001f;
      break;
    case LIGHTPROBE_TYPE_SPHERE:
      probe->attenuation_type = LIGHTPROBE_SHAPE_ELLIPSOID;
      break;
    default:
      BLI_assert_msg(0, "LightProbe type not configured.");
      break;
  }
}

LightProbe *BKE_lightprobe_add(Main *bmain, const char *name)
{
  LightProbe *probe;

  probe = BKE_id_new<LightProbe>(bmain, name);

  return probe;
}

static void lightprobe_grid_cache_frame_blend_write(BlendWriter *writer,
                                                    const LightProbeGridCacheFrame *cache)
{
  writer->write_struct_array(cache->block_len, cache->block_infos);

  int64_t sample_count = BKE_lightprobe_grid_cache_frame_sample_count(cache);

  writer->write_float3_array(sample_count, reinterpret_cast<float *>(cache->irradiance.L0));
  writer->write_float3_array(sample_count, reinterpret_cast<float *>(cache->irradiance.L1_a));
  writer->write_float3_array(sample_count, reinterpret_cast<float *>(cache->irradiance.L1_b));
  writer->write_float3_array(sample_count, reinterpret_cast<float *>(cache->irradiance.L1_c));

  writer->write_float_array(sample_count, cache->visibility.L0);
  writer->write_float_array(sample_count, cache->visibility.L1_a);
  writer->write_float_array(sample_count, cache->visibility.L1_b);
  writer->write_float_array(sample_count, cache->visibility.L1_c);

  writer->write_int8_array(sample_count, reinterpret_cast<int8_t *>(cache->connectivity.validity));
}

static void lightprobe_grid_cache_frame_blend_read(BlendDataReader *reader,
                                                   LightProbeGridCacheFrame *cache)
{
  if (!ELEM(
          cache->data_layout, LIGHTPROBE_CACHE_ADAPTIVE_RESOLUTION, LIGHTPROBE_CACHE_UNIFORM_GRID))
  {
    /* Do not try to read data from incompatible layout. Clear all pointers. */
    *cache = LightProbeGridCacheFrame{};
    return;
  }

  BLO_read_array_and_validate_size(reader, &cache->block_infos, &cache->block_len);

  int64_t sample_count = BKE_lightprobe_grid_cache_frame_sample_count(cache);

  /* Baking data is not stored. */
  cache->baking.L0 = nullptr;
  cache->baking.L1_a = nullptr;
  cache->baking.L1_b = nullptr;
  cache->baking.L1_c = nullptr;
  cache->baking.virtual_offset = nullptr;
  cache->baking.validity = nullptr;
  cache->surfels = nullptr;
  cache->surfels_len = 0;

  bool ok = true;
  ok &= BLO_read_array(reader, reinterpret_cast<float **>(&cache->irradiance.L0), sample_count, 3);
  ok &= BLO_read_array(
      reader, reinterpret_cast<float **>(&cache->irradiance.L1_a), sample_count, 3);
  ok &= BLO_read_array(
      reader, reinterpret_cast<float **>(&cache->irradiance.L1_b), sample_count, 3);
  ok &= BLO_read_array(
      reader, reinterpret_cast<float **>(&cache->irradiance.L1_c), sample_count, 3);

  ok &= BLO_read_array(reader, &cache->visibility.L0, sample_count);
  ok &= BLO_read_array(reader, &cache->visibility.L1_a, sample_count);
  ok &= BLO_read_array(reader, &cache->visibility.L1_b, sample_count);
  ok &= BLO_read_array(reader, &cache->visibility.L1_c, sample_count);

  ok &= BLO_read_array(reader, &cache->connectivity.validity, sample_count);

  if (!ok) {
    cache->block_len = 0;
  }
}

void BKE_lightprobe_cache_blend_write(BlendWriter *writer, LightProbeObjectCache *cache)
{
  if (cache->grid_static_cache != nullptr) {
    writer->write_struct(cache->grid_static_cache);
    lightprobe_grid_cache_frame_blend_write(writer, cache->grid_static_cache);
  }
}

void BKE_lightprobe_cache_blend_read(BlendDataReader *reader, LightProbeObjectCache *cache)
{
  if (cache->grid_static_cache != nullptr) {
    BLO_read_struct(reader, LightProbeGridCacheFrame, &cache->grid_static_cache);
    lightprobe_grid_cache_frame_blend_read(reader, cache->grid_static_cache);
  }
}

template<typename T> static void spherical_harmonic_free(T &data)
{
  MEM_SAFE_DELETE(data.L0);
  MEM_SAFE_DELETE(data.L1_a);
  MEM_SAFE_DELETE(data.L1_b);
  MEM_SAFE_DELETE(data.L1_c);
}

template<typename DataT, typename T> static void spherical_harmonic_copy(T &dst, T &src)
{
  dst.L0 = MEM_dupalloc(src.L0);
  dst.L1_a = MEM_dupalloc(src.L1_a);
  dst.L1_b = MEM_dupalloc(src.L1_b);
  dst.L1_c = MEM_dupalloc(src.L1_c);
}

LightProbeGridCacheFrame *BKE_lightprobe_grid_cache_frame_create()
{
  LightProbeGridCacheFrame *cache = MEM_new<LightProbeGridCacheFrame>("LightProbeGridCacheFrame");
  return cache;
}

LightProbeGridCacheFrame *BKE_lightprobe_grid_cache_frame_copy(LightProbeGridCacheFrame *src)
{
  LightProbeGridCacheFrame *dst = MEM_dupalloc(src);
  dst->block_infos = MEM_dupalloc(src->block_infos);
  spherical_harmonic_copy<float[3]>(dst->irradiance, src->irradiance);
  spherical_harmonic_copy<float>(dst->visibility, src->visibility);
  dst->connectivity.validity = MEM_dupalloc(src->connectivity.validity);
  /* NOTE: Don't copy baking since it wouldn't be freed nor updated after completion. */
  dst->baking.L0 = nullptr;
  dst->baking.L1_a = nullptr;
  dst->baking.L1_b = nullptr;
  dst->baking.L1_c = nullptr;
  dst->baking.virtual_offset = nullptr;
  dst->baking.validity = nullptr;
  dst->surfels = nullptr;
  return dst;
}

void BKE_lightprobe_grid_cache_frame_free(LightProbeGridCacheFrame *cache)
{
  MEM_SAFE_DELETE(cache->block_infos);
  spherical_harmonic_free(cache->baking);
  spherical_harmonic_free(cache->irradiance);
  spherical_harmonic_free(cache->visibility);
  MEM_SAFE_DELETE(cache->baking.validity);
  MEM_SAFE_DELETE(cache->connectivity.validity);
  MEM_SAFE_DELETE_VOID(cache->surfels);
  MEM_SAFE_DELETE(cache->baking.virtual_offset);

  MEM_SAFE_DELETE(cache);
}

void BKE_lightprobe_cache_create(Object *object)
{
  BLI_assert(object->lightprobe_cache == nullptr);

  object->lightprobe_cache = MEM_new<LightProbeObjectCache>("LightProbeObjectCache");
}

LightProbeObjectCache *BKE_lightprobe_cache_copy(LightProbeObjectCache *src_cache)
{
  BLI_assert(src_cache != nullptr);

  LightProbeObjectCache *dst_cache = MEM_dupalloc(src_cache);

  if (src_cache->grid_static_cache) {
    dst_cache->grid_static_cache = BKE_lightprobe_grid_cache_frame_copy(
        src_cache->grid_static_cache);
  }
  return dst_cache;
}

void BKE_lightprobe_cache_free(Object *object)
{
  if (object->lightprobe_cache == nullptr) {
    return;
  }

  LightProbeObjectCache *cache = object->lightprobe_cache;

  if (cache->shared == false) {
    if (cache->grid_static_cache != nullptr) {
      BKE_lightprobe_grid_cache_frame_free(cache->grid_static_cache);
    }
  }

  MEM_SAFE_DELETE(object->lightprobe_cache);
}

int64_t BKE_lightprobe_grid_cache_frame_sample_count(const LightProbeGridCacheFrame *cache)
{
  /* Overflow is checked to detect invalid file reads. */
  int64_t result;
  if (cache->data_layout == LIGHTPROBE_CACHE_ADAPTIVE_RESOLUTION) {
    const int block_size = cache->block_size;
    if (!MEM_size_safe_multiply(block_size, block_size, &result) ||
        !MEM_size_safe_multiply(result, block_size, &result) ||
        !MEM_size_safe_multiply(result, cache->block_len, &result))
    {
      return INT64_MAX;
    }
    return result;
  }
  /* LIGHTPROBE_CACHE_UNIFORM_GRID */
  if (!MEM_size_safe_multiply(cache->size[0], cache->size[1], &result) ||
      !MEM_size_safe_multiply(result, cache->size[2], &result))
  {
    return INT64_MAX;
  }
  return result;
}

}  // namespace blender
