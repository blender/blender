/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "BLT_translation.hh"

#include "DNA_object_force_types.h"
#include "DNA_pointcache_types.h"
#include "DNA_scene_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "WM_api.hh"
#include "WM_types.hh"

namespace blender {

static const EnumPropertyItem effector_shape_items[] = {
    {PFIELD_SHAPE_POINT, "POINT", 0, "Point", "Field originates from the object center"},
    {PFIELD_SHAPE_LINE, "LINE", 0, "Line", "Field originates from the local Z axis of the object"},
    {PFIELD_SHAPE_PLANE,
     "PLANE",
     0,
     "Plane",
     "Field originates from the local XY plane of the object"},
    {PFIELD_SHAPE_SURFACE,
     "SURFACE",
     0,
     "Surface",
     "Field originates from the surface of the object"},
    {PFIELD_SHAPE_POINTS,
     "POINTS",
     0,
     "Every Point",
     "Field originates from all of the vertices of the object"},
    {0, nullptr, 0, nullptr, nullptr},
};

}

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "BLI_listbase.hh"
#  include "BLI_math_base_c.hh"
#  include "BLI_path_utils.hh"
#  include "BLI_string.hh"

#  include "BKE_lib_id.hh"

#  include "RNA_access.hh"

namespace blender {

/* type specific return values only used from functions */
static const EnumPropertyItem curve_shape_items[] = {
    {PFIELD_SHAPE_POINT, "POINT", 0, "Point", "Field originates from the object center"},
    {PFIELD_SHAPE_LINE, "LINE", 0, "Line", "Field originates from the local Z axis of the object"},
    {PFIELD_SHAPE_PLANE,
     "PLANE",
     0,
     "Plane",
     "Field originates from the local XY plane of the object"},
    {PFIELD_SHAPE_SURFACE, "SURFACE", 0, "Curve", "Field originates from the curve itself"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem empty_shape_items[] = {
    {PFIELD_SHAPE_POINT, "POINT", 0, "Point", "Field originates from the object center"},
    {PFIELD_SHAPE_LINE, "LINE", 0, "Line", "Field originates from the local Z axis of the object"},
    {PFIELD_SHAPE_PLANE,
     "PLANE",
     0,
     "Plane",
     "Field originates from the local XY plane of the object"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem vortex_shape_items[] = {
    {PFIELD_SHAPE_POINT, "POINT", 0, "Point", ""},
    {PFIELD_SHAPE_PLANE, "PLANE", 0, "Plane", ""},
    {PFIELD_SHAPE_SURFACE, "SURFACE", 0, "Surface", ""},
    {PFIELD_SHAPE_POINTS, "POINTS", 0, "Every Point", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem curve_vortex_shape_items[] = {
    {PFIELD_SHAPE_POINT, "POINT", 0, "Point", ""},
    {PFIELD_SHAPE_PLANE, "PLANE", 0, "Plane", ""},
    {PFIELD_SHAPE_SURFACE, "SURFACE", 0, "Curve", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem empty_vortex_shape_items[] = {
    {PFIELD_SHAPE_POINT, "POINT", 0, "Point", ""},
    {PFIELD_SHAPE_PLANE, "PLANE", 0, "Plane", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#  include <fmt/format.h>

#  include "MEM_guardedalloc.h"

#  include "DNA_cloth_types.h"
#  include "DNA_dynamicpaint_types.h"
#  include "DNA_fluid_types.h"
#  include "DNA_modifier_types.h"
#  include "DNA_particle_types.h"
#  include "DNA_rigidbody_types.h"
#  include "DNA_texture_types.h"

#  include "BKE_collection.hh"
#  include "BKE_context.hh"
#  include "BKE_modifier.hh"
#  include "BKE_pointcache.h"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "ED_object.hh"

namespace blender {

static bool rna_Cache_get_valid_owner_ID(const PointerRNA *ptr, Object **ob, Scene **scene)
{
  switch (GS(ptr->owner_id->name)) {
    case ID_OB:
      *ob = id_cast<Object *>(ptr->owner_id);
      break;
    case ID_SCE:
      *scene = id_cast<Scene *>(ptr->owner_id);
      break;
    default:
      BLI_assert_msg(0,
                     "Trying to get PTCacheID from an invalid ID type "
                     "(Only scenes and objects are supported).");
      break;
  }

  return (*ob != nullptr || *scene != nullptr);
}

static std::optional<std::string> rna_PointCache_path(const PointerRNA *ptr)
{
  PointCache *cache = static_cast<PointCache *>(ptr->data);

  Object *ob = nullptr;
  Scene *scene = nullptr;

  if (!rna_Cache_get_valid_owner_ID(ptr, &ob, &scene)) {
    return std::nullopt;
  }

  /* Scene rigid body. */
  if (scene != nullptr && scene->rigidbody_world->shared != nullptr) {
    if (scene->rigidbody_world->shared->pointcache == cache) {
      return "rigidbody_world.point_cache";
    }
  }

  if (!ob) {
    return std::nullopt;
  }

  ModifierData *md;
  for (md = ob->modifiers.first(); md; md = md->next) {
    const ModifierTypeInfo *mti = BKE_modifier_get_info(md->type);

    if (!(mti->flags & eModifierTypeFlag_UsesPointCache)) {
      continue;
    }

    char name_esc[sizeof(md->name) * 2];
    BLI_str_escape(name_esc, md->name);

    switch (md->type) {
      case eModifierType_ParticleSystem: {
        ParticleSystemModifierData *psmd = reinterpret_cast<ParticleSystemModifierData *>(md);
        if (psmd->psys->pointcache == cache) {
          return fmt::format("modifiers[\"{}\"].particle_system.point_cache", name_esc);
        }
        break;
      }
      case eModifierType_DynamicPaint: {
        DynamicPaintModifierData *pmd = reinterpret_cast<DynamicPaintModifierData *>(md);
        if (pmd->canvas) {
          DynamicPaintSurface *surface = static_cast<DynamicPaintSurface *>(
              pmd->canvas->surfaces.first());
          for (; surface; surface = surface->next) {
            if (surface->pointcache == cache) {
              char name_surface_esc[sizeof(surface->name) * 2];
              BLI_str_escape(name_surface_esc, surface->name);
              return fmt::format(
                  "modifiers[\"{}\"].canvas_settings.canvas_surfaces[\"{}\"].point_cache",
                  name_esc,
                  name_surface_esc);
            }
          }
        }
        break;
      }
      case eModifierType_Cloth: {
        ClothModifierData *clmd = reinterpret_cast<ClothModifierData *>(md);
        if (clmd->point_cache == cache) {
          return fmt::format("modifiers[\"{}\"].point_cache", name_esc);
        }
        break;
      }
      case eModifierType_Softbody: {
        SoftBody *sb = ob->soft;
        if (sb && sb->shared->pointcache == cache) {
          return fmt::format("modifiers[\"{}\"].point_cache", name_esc);
        }
        break;
      }
      default: {
        return fmt::format("modifiers[\"{}\"].point_cache", name_esc);
      }
    }
  }

  return std::nullopt;
}

static void rna_Cache_change(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = nullptr;
  Scene *scene = nullptr;

  if (!rna_Cache_get_valid_owner_ID(ptr, &ob, &scene)) {
    return;
  }

  PointCache *cache = static_cast<PointCache *>(ptr->data);

  cache->flag |= PTCACHE_OUTDATED;

  PTCacheID pid = BKE_ptcache_id_find(ob, scene, cache);

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);

  if (pid.cache) {
    /* Just make sure this wasn't changed. */
    if (pid.type == PTCACHE_TYPE_SMOKE_DOMAIN) {
      cache->step = 1;
    }
    cache->flag |= PTCACHE_FLAG_INFO_DIRTY;
  }
}

static int rna_Cache_use_disk_cache_editable(const PointerRNA *ptr, const char **r_info)
{
  Object *ob = nullptr;
  Scene *scene = nullptr;

  if (!ptr->data || !rna_Cache_get_valid_owner_ID(ptr, &ob, &scene)) {
    return PROP_EDITABLE;
  }

  PointCache *cache = static_cast<PointCache *>(ptr->data);
  PTCacheID pid = BKE_ptcache_id_find(ob, scene, cache);

  if (!pid.cache) {
    return PROP_EDITABLE;
  }

  if (pid.type == PTCACHE_TYPE_RIGIDBODY && !(cache->flag & PTCACHE_DISK_CACHE)) {
    if (r_info) {
      *r_info = N_("Rigid body worlds only support memory cache");
    }
    return 0;
  }

  if (pid.type == PTCACHE_TYPE_SMOKE_DOMAIN && (cache->flag & PTCACHE_DISK_CACHE)) {
    if (r_info) {
      *r_info = N_("Smoke domains only support disk cache");
    }
    return 0;
  }

  return PROP_EDITABLE;
}

static void rna_Cache_toggle_disk_cache(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = nullptr;
  Scene *scene = nullptr;

  if (!rna_Cache_get_valid_owner_ID(ptr, &ob, &scene)) {
    return;
  }

  PointCache *cache = static_cast<PointCache *>(ptr->data);

  PTCacheID pid = BKE_ptcache_id_find(ob, scene, cache);

  if (!pid.cache) {
    cache->flag ^= PTCACHE_DISK_CACHE;
    return;
  }

  if (pid.type == PTCACHE_TYPE_RIGIDBODY) {
    /* Rigid body worlds only support memory cache. */
    cache->flag &= ~PTCACHE_DISK_CACHE;
    return;
  }

  if (pid.type == PTCACHE_TYPE_SMOKE_DOMAIN) {
    /* Smoke domains only support disk cache. */
    cache->flag |= PTCACHE_DISK_CACHE;
    return;
  }

  BKE_ptcache_toggle_disk_cache(&pid);
}

bool rna_Cache_use_disk_cache_override_apply(Main * /*bmain*/,
                                             RNAPropertyOverrideApplyContext &rnaapply_ctx)
{
  PointerRNA *ptr_dst = &rnaapply_ctx.ptr_dst;
  PointerRNA *ptr_src = &rnaapply_ctx.ptr_src;
  PropertyRNA *prop_dst = rnaapply_ctx.prop_dst;
  PropertyRNA *prop_src = rnaapply_ctx.prop_src;
  IDOverrideLibraryPropertyOperation *opop = rnaapply_ctx.liboverride_operation;

  BLI_assert(RNA_property_type(prop_dst) == PROP_BOOLEAN);
  BLI_assert(opop->operation == LIBOVERRIDE_OP_REPLACE);
  UNUSED_VARS_NDEBUG(opop);

  RNA_property_boolean_set(ptr_dst, prop_dst, RNA_property_boolean_get(ptr_src, prop_src));

  /* DO NOT call `RNA_property_update_main(bmain, nullptr, ptr_dst, prop_dst);`, that would trigger
   * the whole 'update from mem point cache' process, ending up in the complete deletion of an
   * existing disk-cache if any. */
  return true;
}

static void rna_Cache_idname_change(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = nullptr;
  Scene *scene = nullptr;

  if (!rna_Cache_get_valid_owner_ID(ptr, &ob, &scene)) {
    return;
  }

  PointCache *cache = static_cast<PointCache *>(ptr->data);
  bool use_new_name = true;

  /* TODO: check for proper characters */

  if (cache->flag & PTCACHE_EXTERNAL) {
    PTCacheID pid = BKE_ptcache_id_find(ob, scene, cache);

    if (pid.cache) {
      BKE_ptcache_load_external(&pid);
    }

    DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
    WM_main_add_notifier(NC_OBJECT | ND_POINTCACHE, ob);
  }
  else {
    PTCacheID *pid = nullptr, *pid2 = nullptr;
    ListBaseT<PTCacheID> pidlist;

    BKE_ptcache_ids_from_object(&pidlist, ob, scene, 0);

    for (pid = pidlist.first(); pid; pid = pid->next) {
      if (pid->cache == cache) {
        pid2 = pid;
      }
      else if (cache->name[0] != '\0' && STREQ(cache->name, pid->cache->name)) {
        /* TODO: report "name exists" to user. */
        STRNCPY(cache->name, cache->prev_name);
        use_new_name = false;
      }
    }

    if (use_new_name) {
      BLI_path_make_safe_filename(cache->name);

      if (pid2 && cache->flag & PTCACHE_DISK_CACHE) {
        char old_name[80];
        char new_name[80];

        STRNCPY(old_name, cache->prev_name);
        STRNCPY(new_name, cache->name);

        BKE_ptcache_disk_cache_rename(pid2, old_name, new_name);
      }

      STRNCPY(cache->prev_name, cache->name);
    }

    pidlist.free_no_destruct();
  }
}

static void rna_Cache_list_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  PointCache *cache = static_cast<PointCache *>(ptr->data);
  ListBaseT<PointCache> lb;

  while (cache->prev) {
    cache = cache->prev;
  }

  lb.first_ = cache;
  lb.last_ = nullptr; /* not used by listbase_begin */

  rna_iterator_listbase_begin(iter, ptr, &lb, nullptr);
}
static void rna_Cache_active_point_cache_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  *min = 0;
  *max = 0;

  Object *ob = nullptr;
  Scene *scene = nullptr;

  if (!rna_Cache_get_valid_owner_ID(ptr, &ob, &scene)) {
    return;
  }

  PointCache *cache = static_cast<PointCache *>(ptr->data);
  PTCacheID pid = BKE_ptcache_id_find(ob, scene, cache);

  if (pid.cache) {
    *max = max_ii(0, pid.ptcaches->count() - 1);
  }
}

static int rna_Cache_active_point_cache_index_get(PointerRNA *ptr)
{
  int num = 0;

  Object *ob = nullptr;
  Scene *scene = nullptr;

  if (!rna_Cache_get_valid_owner_ID(ptr, &ob, &scene)) {
    return num;
  }

  PointCache *cache = static_cast<PointCache *>(ptr->data);
  PTCacheID pid = BKE_ptcache_id_find(ob, scene, cache);

  if (pid.cache) {
    num = BLI_findindex(pid.ptcaches, cache);
  }

  return num;
}

static void rna_Cache_active_point_cache_index_set(PointerRNA *ptr, int value)
{
  Object *ob = nullptr;
  Scene *scene = nullptr;

  if (!rna_Cache_get_valid_owner_ID(ptr, &ob, &scene)) {
    return;
  }

  PointCache *cache = static_cast<PointCache *>(ptr->data);
  PTCacheID pid = BKE_ptcache_id_find(ob, scene, cache);

  if (pid.cache) {
    *(pid.cache_ptr) = static_cast<PointCache *>(BLI_findlink(pid.ptcaches, value));
  }
}

static void rna_PointCache_frame_step_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  *min = 1;
  *max = 20;

  Object *ob = nullptr;
  Scene *scene = nullptr;

  if (!rna_Cache_get_valid_owner_ID(ptr, &ob, &scene)) {
    return;
  }

  PointCache *cache = static_cast<PointCache *>(ptr->data);
  PTCacheID pid = BKE_ptcache_id_find(ob, scene, cache);

  if (pid.cache) {
    *max = pid.max_step;
  }
}

int rna_Cache_info_length(PointerRNA *ptr)
{
  Object *ob = nullptr;
  Scene *scene = nullptr;

  if (!rna_Cache_get_valid_owner_ID(ptr, &ob, &scene)) {
    return 0;
  }

  PointCache *cache = static_cast<PointCache *>(ptr->data);

  PTCacheID pid = BKE_ptcache_id_find(ob, scene, cache);

  if (pid.cache != nullptr && pid.cache->flag & PTCACHE_FLAG_INFO_DIRTY) {
    BKE_ptcache_update_info(&pid);
  }

  return int(strlen(cache->info));
}

static std::optional<std::string> rna_CollisionSettings_path(const PointerRNA * /*ptr*/)
{
  /* both methods work ok, but return the shorter path */
#  if 0
  Object *ob = (Object *)ptr->owner_id;
  ModifierData *md = (ModifierData *)BKE_modifiers_findby_type(ob, eModifierType_Collision);

  if (md) {
    char name_esc[sizeof(md->name) * 2];

    BLI_str_escape(name_esc, md->name);
    return fmt::format("modifiers[\"{}\"].settings", name_esc);
  }
  else {
    return "";
  }
#  else
  /* more reliable */
  return "collision";
#  endif
}

static bool rna_SoftBodySettings_use_edges_get(PointerRNA *ptr)
{
  Object *data = id_cast<Object *>(ptr->owner_id);
  return (((data->softflag) & OB_SB_EDGES) != 0);
}

static void rna_SoftBodySettings_use_edges_set(PointerRNA *ptr, bool value)
{
  Object *data = id_cast<Object *>(ptr->owner_id);
  if (value) {
    data->softflag |= OB_SB_EDGES;
  }
  else {
    data->softflag &= ~OB_SB_EDGES;
  }
}

static bool rna_SoftBodySettings_use_goal_get(PointerRNA *ptr)
{
  Object *data = id_cast<Object *>(ptr->owner_id);
  return (((data->softflag) & OB_SB_GOAL) != 0);
}

static void rna_SoftBodySettings_use_goal_set(PointerRNA *ptr, bool value)
{
  Object *data = id_cast<Object *>(ptr->owner_id);
  if (value) {
    data->softflag |= OB_SB_GOAL;
  }
  else {
    data->softflag &= ~OB_SB_GOAL;
  }
}

static bool rna_SoftBodySettings_stiff_quads_get(PointerRNA *ptr)
{
  Object *data = id_cast<Object *>(ptr->owner_id);
  return (((data->softflag) & OB_SB_QUADS) != 0);
}

static void rna_SoftBodySettings_stiff_quads_set(PointerRNA *ptr, bool value)
{
  Object *data = id_cast<Object *>(ptr->owner_id);
  if (value) {
    data->softflag |= OB_SB_QUADS;
  }
  else {
    data->softflag &= ~OB_SB_QUADS;
  }
}

static bool rna_SoftBodySettings_self_collision_get(PointerRNA *ptr)
{
  Object *data = id_cast<Object *>(ptr->owner_id);
  return (((data->softflag) & OB_SB_SELF) != 0);
}

static void rna_SoftBodySettings_self_collision_set(PointerRNA *ptr, bool value)
{
  Object *data = id_cast<Object *>(ptr->owner_id);
  if (value) {
    data->softflag |= OB_SB_SELF;
  }
  else {
    data->softflag &= ~OB_SB_SELF;
  }
}

static int rna_SoftBodySettings_new_aero_get(PointerRNA *ptr)
{
  Object *data = id_cast<Object *>(ptr->owner_id);
  if (data->softflag & OB_SB_AERO_ANGLE) {
    return 1;
  }
  else {
    return 0;
  }
}

static void rna_SoftBodySettings_new_aero_set(PointerRNA *ptr, int value)
{
  Object *data = id_cast<Object *>(ptr->owner_id);
  if (value == 1) {
    data->softflag |= OB_SB_AERO_ANGLE;
  }
  else { /* value == 0 */
    data->softflag &= ~OB_SB_AERO_ANGLE;
  }
}

static bool rna_SoftBodySettings_face_collision_get(PointerRNA *ptr)
{
  Object *data = id_cast<Object *>(ptr->owner_id);
  return (((data->softflag) & OB_SB_FACECOLL) != 0);
}

static void rna_SoftBodySettings_face_collision_set(PointerRNA *ptr, bool value)
{
  Object *data = id_cast<Object *>(ptr->owner_id);
  if (value) {
    data->softflag |= OB_SB_FACECOLL;
  }
  else {
    data->softflag &= ~OB_SB_FACECOLL;
  }
}

static bool rna_SoftBodySettings_edge_collision_get(PointerRNA *ptr)
{
  Object *data = id_cast<Object *>(ptr->owner_id);
  return (((data->softflag) & OB_SB_EDGECOLL) != 0);
}

static void rna_SoftBodySettings_edge_collision_set(PointerRNA *ptr, bool value)
{
  Object *data = id_cast<Object *>(ptr->owner_id);
  if (value) {
    data->softflag |= OB_SB_EDGECOLL;
  }
  else {
    data->softflag &= ~OB_SB_EDGECOLL;
  }
}

static void rna_SoftBodySettings_goal_vgroup_get(PointerRNA *ptr, char *value)
{
  SoftBody *sb = static_cast<SoftBody *>(ptr->data);
  rna_object_vgroup_name_index_get(ptr, value, sb->vertgroup);
}

static int rna_SoftBodySettings_goal_vgroup_length(PointerRNA *ptr)
{
  SoftBody *sb = static_cast<SoftBody *>(ptr->data);
  return rna_object_vgroup_name_index_length(ptr, sb->vertgroup);
}

static void rna_SoftBodySettings_goal_vgroup_set(PointerRNA *ptr, const char *value)
{
  SoftBody *sb = static_cast<SoftBody *>(ptr->data);
  rna_object_vgroup_name_index_set(ptr, value, &sb->vertgroup);
}

static void rna_SoftBodySettings_mass_vgroup_set(PointerRNA *ptr, const char *value)
{
  SoftBody *sb = static_cast<SoftBody *>(ptr->data);
  rna_object_vgroup_name_set(ptr, value, sb->namedVG_Mass);
}

static void rna_SoftBodySettings_spring_vgroup_set(PointerRNA *ptr, const char *value)
{
  SoftBody *sb = static_cast<SoftBody *>(ptr->data);
  rna_object_vgroup_name_set(ptr, value, sb->namedVG_Spring_K);
}

static std::optional<std::string> rna_SoftBodySettings_path(const PointerRNA *ptr)
{
  const Object *ob = id_cast<Object *>(ptr->owner_id);
  const ModifierData *md = BKE_modifiers_findby_type(ob, eModifierType_Softbody);
  char name_esc[sizeof(md->name) * 2];

  BLI_str_escape(name_esc, md->name);
  return fmt::format("modifiers[\"{}\"].settings", name_esc);
}

static int particle_id_check(const PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  return (GS(id->name) == ID_PA);
}

static void rna_FieldSettings_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  if (particle_id_check(ptr)) {
    ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);

    if (part->pd->forcefield != PFIELD_TEXTURE && part->pd->tex) {
      id_us_min(&part->pd->tex->id);
      part->pd->tex = nullptr;
    }

    if (part->pd2 && part->pd2->forcefield != PFIELD_TEXTURE && part->pd2->tex) {
      id_us_min(&part->pd2->tex->id);
      part->pd2->tex = nullptr;
    }

    DEG_id_tag_update(&part->id,
                      ID_RECALC_TRANSFORM | ID_RECALC_GEOMETRY | ID_RECALC_ANIMATION |
                          ID_RECALC_PSYS_RESET);
    WM_main_add_notifier(NC_OBJECT | ND_DRAW, nullptr);
  }
  else {
    Object *ob = id_cast<Object *>(ptr->owner_id);

    if (ob->pd->forcefield != PFIELD_TEXTURE && ob->pd->tex) {
      id_us_min(&ob->pd->tex->id);
      ob->pd->tex = nullptr;
    }

    /* In the case of specific force-fields that are using the #EffectorData's normal, we need to
     * rebuild mesh and BVH-tree for #SurfaceModifier to work correctly. */
    if (ELEM(ob->pd->shape, PFIELD_SHAPE_SURFACE, PFIELD_SHAPE_POINTS) ||
        ob->pd->forcefield == PFIELD_GUIDE)
    {
      DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
    }

    DEG_id_tag_update(&ob->id, ID_RECALC_TRANSFORM);
    WM_main_add_notifier(NC_OBJECT | ND_DRAW, ob);
  }
}

static void rna_FieldSettings_shape_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  if (!particle_id_check(ptr)) {
    Object *ob = id_cast<Object *>(ptr->owner_id);
    ed::object::check_force_modifiers(bmain, scene, ob);

    DEG_id_tag_update(&ob->id, ID_RECALC_TRANSFORM);
    WM_main_add_notifier(NC_OBJECT | ND_DRAW, ob);
    WM_main_add_notifier(NC_OBJECT | ND_MODIFIER, ob);
  }
}

static void rna_FieldSettings_type_set(PointerRNA *ptr, int value)
{
  PartDeflect *part_deflect = static_cast<PartDeflect *>(ptr->data);

  part_deflect->forcefield = ePFieldType(value);

  if (!particle_id_check(ptr)) {
    Object *ob = id_cast<Object *>(ptr->owner_id);
    ob->pd->forcefield = ePFieldType(value);
    if (ELEM(value, PFIELD_WIND, PFIELD_VORTEX)) {
      ob->empty_drawtype = OB_SINGLE_ARROW;
    }
    else {
      ob->empty_drawtype = OB_PLAINAXES;
    }
  }
}

static void rna_FieldSettings_dependency_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  DEG_relations_tag_update(bmain);

  if (particle_id_check(ptr)) {
    DEG_id_tag_update(ptr->owner_id,
                      ID_RECALC_TRANSFORM | ID_RECALC_GEOMETRY | ID_RECALC_ANIMATION |
                          ID_RECALC_PSYS_RESET);
  }
  else {
    Object *ob = id_cast<Object *>(ptr->owner_id);

    rna_FieldSettings_shape_update(bmain, scene, ptr);

    if (ob->type == OB_CURVES_LEGACY && ob->pd->forcefield == PFIELD_GUIDE) {
      DEG_id_tag_update(&ob->id, ID_RECALC_TRANSFORM | ID_RECALC_GEOMETRY | ID_RECALC_ANIMATION);
    }
    else {
      DEG_id_tag_update(&ob->id, ID_RECALC_TRANSFORM);
    }

    WM_main_add_notifier(NC_OBJECT | ND_DRAW, ob);
  }
}

static std::optional<std::string> rna_FieldSettings_path(const PointerRNA *ptr)
{
  PartDeflect *pd = static_cast<PartDeflect *>(ptr->data);

  /* Check through all possible places the settings can be to find the right one */

  if (particle_id_check(ptr)) {
    /* particle system force field */
    ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);

    if (part->pd == pd) {
      return "force_field_1";
    }
    else if (part->pd2 == pd) {
      return "force_field_2";
    }
  }
  else {
    /* object force field */
    Object *ob = id_cast<Object *>(ptr->owner_id);

    if (ob->pd == pd) {
      return "field";
    }
  }
  return std::nullopt;
}

static void rna_EffectorWeight_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  if (id && GS(id->name) == ID_SCE) {
    Scene *scene = id_cast<Scene *>(id);
    FOREACH_SCENE_OBJECT_BEGIN (scene, ob) {
      BKE_ptcache_object_reset(scene, ob, PTCACHE_RESET_DEPSGRAPH);
    }
    FOREACH_SCENE_OBJECT_END;
  }
  else {
    DEG_id_tag_update(id, ID_RECALC_GEOMETRY | ID_RECALC_PSYS_RESET);
    WM_main_add_notifier(NC_OBJECT | ND_DRAW, nullptr);
  }
}

static void rna_EffectorWeight_dependency_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_relations_tag_update(bmain);

  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY | ID_RECALC_PSYS_RESET);

  WM_main_add_notifier(NC_OBJECT | ND_DRAW, nullptr);
}

static std::optional<std::string> rna_EffectorWeight_path(const PointerRNA *ptr)
{
  EffectorWeights *ew = static_cast<EffectorWeights *>(ptr->data);
  /* Check through all possible places the settings can be to find the right one */

  if (particle_id_check(ptr)) {
    /* particle effector weights */
    ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);

    if (part->effector_weights == ew) {
      return "effector_weights";
    }
  }
  else {
    ID *id = ptr->owner_id;

    if (id && GS(id->name) == ID_SCE) {
      const Scene *scene = id_cast<Scene *>(id);
      const RigidBodyWorld *rbw = scene->rigidbody_world;

      if (rbw->effector_weights == ew) {
        return "rigidbody_world.effector_weights";
      }
    }

    Object *ob = id_cast<Object *>(id);
    ModifierData *md;

    /* check softbody modifier */
    md = static_cast<ModifierData *>(BKE_modifiers_findby_type(ob, eModifierType_Softbody));
    if (md) {
      /* no pointer from modifier data to actual softbody storage, would be good to add */
      if (ob->soft->effector_weights == ew) {
        char name_esc[sizeof(md->name) * 2];
        BLI_str_escape(name_esc, md->name);
        return fmt::format("modifiers[\"{}\"].settings.effector_weights", name_esc);
      }
    }

    /* check cloth modifier */
    md = static_cast<ModifierData *>(BKE_modifiers_findby_type(ob, eModifierType_Cloth));
    if (md) {
      ClothModifierData *cmd = reinterpret_cast<ClothModifierData *>(md);
      if (cmd->sim_parms->effector_weights == ew) {
        char name_esc[sizeof(md->name) * 2];
        BLI_str_escape(name_esc, md->name);
        return fmt::format("modifiers[\"{}\"].settings.effector_weights", name_esc);
      }
    }

    /* check fluid modifier */
    md = static_cast<ModifierData *>(BKE_modifiers_findby_type(ob, eModifierType_Fluid));
    if (md) {
      FluidModifierData *fmd = reinterpret_cast<FluidModifierData *>(md);
      if (fmd->type == MOD_FLUID_TYPE_DOMAIN && fmd->domain && fmd->domain->effector_weights == ew)
      {
        char name_esc[sizeof(md->name) * 2];
        BLI_str_escape(name_esc, md->name);
        return fmt::format("modifiers[\"{}\"].domain_settings.effector_weights", name_esc);
      }
    }

    /* check dynamic paint modifier */
    md = static_cast<ModifierData *>(BKE_modifiers_findby_type(ob, eModifierType_DynamicPaint));
    if (md) {
      DynamicPaintModifierData *pmd = reinterpret_cast<DynamicPaintModifierData *>(md);

      if (pmd->canvas) {
        DynamicPaintSurface *surface = static_cast<DynamicPaintSurface *>(
            pmd->canvas->surfaces.first());

        for (; surface; surface = surface->next) {
          if (surface->effector_weights == ew) {
            char name_esc[sizeof(md->name) * 2];
            char name_esc_surface[sizeof(surface->name) * 2];

            BLI_str_escape(name_esc, md->name);
            BLI_str_escape(name_esc_surface, surface->name);
            return fmt::format(
                "modifiers[\"{}\"].canvas_settings.canvas_surfaces[\"{}\"]"
                ".effector_weights",
                name_esc,
                name_esc_surface);
          }
        }
      }
    }
  }
  return std::nullopt;
}

static void rna_CollisionSettings_dependency_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  ModifierData *md = BKE_modifiers_findby_type(ob, eModifierType_Collision);

  /* add the modifier if needed */
  if (ob->pd->deflect && !md) {
    ed::object::modifier_add(nullptr, bmain, scene, ob, nullptr, eModifierType_Collision);
  }

  DEG_id_tag_update(&ob->id, ID_RECALC_TRANSFORM | ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, ob);
}

static void rna_CollisionSettings_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);

  DEG_id_tag_update(&ob->id, ID_RECALC_TRANSFORM | ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, ob);
}

static void rna_softbody_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_MODIFIER, ob);
}

static void rna_softbody_dependency_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  DEG_relations_tag_update(bmain);
  rna_softbody_update(bmain, scene, ptr);
}

static const EnumPropertyItem *rna_Effector_shape_itemf(bContext * /*C*/,
                                                        PointerRNA *ptr,
                                                        PropertyRNA * /*prop*/,
                                                        bool * /*r_free*/)
{
  Object *ob = nullptr;

  if (particle_id_check(ptr)) {
    return empty_shape_items;
  }

  ob = id_cast<Object *>(ptr->owner_id);

  if (ob->type == OB_CURVES_LEGACY) {
    if (ob->pd->forcefield == PFIELD_VORTEX) {
      return curve_vortex_shape_items;
    }

    return curve_shape_items;
  }
  else if (ELEM(ob->type, OB_MESH, OB_SURF, OB_FONT)) {
    if (ob->pd->forcefield == PFIELD_VORTEX) {
      return vortex_shape_items;
    }

    return effector_shape_items;
  }
  else {
    if (ob->pd->forcefield == PFIELD_VORTEX) {
      return empty_vortex_shape_items;
    }

    return empty_shape_items;
  }
}

}  // namespace blender

#else

namespace blender {

static void rna_def_pointcache_common(rna::StructBuilder srna)
{
  srna.path_func("rna_PointCache_path");

  RNA_define_lib_overridable(true);

  srna.add_int("frame_start", PROP_TIME)
      .sdna("startframe")
      .range(-MAXFRAME, MAXFRAME)
      .soft_range(0, MAXFRAME)
      .label("Start")
      .description("Frame on which the simulation starts");

  srna.add_int("frame_end", PROP_TIME)
      .sdna("endframe")
      .range(1, MAXFRAME)
      .label("End")
      .description("Frame on which the simulation stops");

  srna.add_int("frame_step")
      .sdna("step")
      .range(1, 20)
      .funcs(nullptr, nullptr, "rna_PointCache_frame_step_range")
      .label("Cache Step")
      .description("Number of frames between cached frames")
      .update(NC_OBJECT, "rna_Cache_change");

  srna.add_int("index")
      .sdna("index")
      .range(-1, 100)
      .label("Cache Index")
      .description("Index number of cache files")
      .update(NC_OBJECT, "rna_Cache_idname_change");

  /* flags */
  srna.add_bool("is_baked")
      .sdna("flag", PTCACHE_BAKED)
      .editable(false)
      .label("")
      .description("The cache is baked");

  srna.add_bool("is_baking")
      .sdna("flag", PTCACHE_BAKING)
      .editable(false)
      .label("")
      .description("The cache is being baked");

  srna.add_bool("use_disk_cache")
      .sdna("flag", PTCACHE_DISK_CACHE)
      .editable_func("rna_Cache_use_disk_cache_editable")
      .label("Disk Cache")
      .description("Save cache files to disk (.blend file must be saved first)")
      .update(NC_OBJECT, "rna_Cache_toggle_disk_cache")
      .override_funcs(nullptr, nullptr, "rna_Cache_use_disk_cache_override_apply");

  srna.add_bool("is_outdated")
      .sdna("flag", PTCACHE_OUTDATED)
      .editable(false)
      .label("Cache Is Outdated");

  srna.add_bool("is_frame_skip")
      .sdna("flag", PTCACHE_FRAMES_SKIPPED)
      .editable(false)
      .label("")
      .description("Some frames were skipped while baking/saving that cache");

  srna.add_string("name")
      .sdna("name")
      .label("Name")
      .description("Cache name")
      .update(NC_OBJECT, "rna_Cache_idname_change")
      .name_property();

  srna.add_string("filepath", PROP_DIRPATH)
      .sdna("path")
      .path_supports_blend_relative()
      .label("File Path")
      .description("Cache file path")
      .update(NC_OBJECT, "rna_Cache_idname_change");

  /* removed, see PTCACHE_QUICK_CACHE */
#  if 0
  srna.add_bool("use_quick_cache")
      .sdna("flag", PTCACHE_QUICK_CACHE)
      .label("Quick Cache")
      .description("Update simulation with cache steps")
      .update(NC_OBJECT, "rna_Cache_change");
#  endif

  srna.add_string("info")
      .sdna("info")
      .editable(false)
      .override_no_comparison()
      /* Note that we do not actually need a getter here, `rna_Cache_info_length` will update the
       * info string just as well. */
      .funcs(nullptr, "rna_Cache_info_length")
      .maxlength(sizeof(PointCache::info) / sizeof(*PointCache::info))
      .label("Cache Info")
      .description("Info on current cache status");

  srna.add_bool("use_external")
      .sdna("flag", PTCACHE_EXTERNAL)
      .label("External")
      .description("Read cache from an external location")
      .update(NC_OBJECT, "rna_Cache_idname_change");

  srna.add_bool("use_library_path")
      .sdna_negative("flag", PTCACHE_IGNORE_LIBPATH)
      .label("Library Path")
      .description(
          "Use this file's path for the disk cache when library linked into another file "
          "(for local bakes per scene file, disable this option)")
      .update(NC_OBJECT, "rna_Cache_idname_change");

  RNA_define_lib_overridable(false);
}

static void rna_def_ptcache_point_caches(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  // FunctionRNA *func;
  // PropertyRNA *parm;

  cprop.srna("PointCaches");
  rna::StructBuilder srna = rna::add_struct(brna, "PointCaches");
  srna.sdna("PointCache").label("Point Caches").description("Collection of point caches");

  srna.add_int("active_index", PROP_UNSIGNED)
      .funcs("rna_Cache_active_point_cache_index_get",
             "rna_Cache_active_point_cache_index_set",
             "rna_Cache_active_point_cache_index_range")
      .label("Active Point Cache Index")
      .update(NC_OBJECT, "rna_Cache_change");

  /* And define another RNA type for those collection items. */
  srna = rna::add_struct(brna, "PointCacheItem");
  srna.sdna("PointCache")
      .label("Point Cache")
      .description("Point cache for physics simulations")
      .icon(ICON_PHYSICS);

  rna_def_pointcache_common(srna);
}

static void rna_def_pointcache_active(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "PointCache");
  srna.label("Active Point Cache")
      .description("Active point cache for physics simulations")
      .icon(ICON_PHYSICS);

  rna_def_pointcache_common(srna);

  /* This first-level RNA pointer also has list of all caches from owning ID.
   * Those caches items have exact same content as 'active' one, except for that collection,
   * to prevent ugly recursive layout pattern.
   *
   * NOTE: This shall probably be redone from scratch in a proper way at some point,
   *       but for now that will do, and shall not break anything in the API. */
  prop = srna.add_collection("point_caches")
             .funcs("rna_Cache_list_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_iterator_listbase_get")
             .struct_type("PointCacheItem")
             .label("Point Cache List")
             .overridable_library();
  rna_def_ptcache_point_caches(brna, prop);
}

static void rna_def_collision(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CollisionSettings");
  srna.sdna("PartDeflect")
      .path_func("rna_CollisionSettings_path")
      .label("Collision Settings")
      .description("Collision settings for object in physics simulation");

  RNA_define_lib_overridable(true);

  srna.add_bool("use")
      .sdna("deflect", 1)
      .label("Enabled")
      .description("Enable this object as a collider for physics systems")
      .update("rna_CollisionSettings_dependency_update");

  /* Particle Interaction */

  srna.add_float("damping_factor", PROP_FACTOR)
      .sdna("pdef_damp")
      .range(0.0f, 1.0f)
      .label("Damping Factor")
      .description("Amount of damping during particle collision")
      .update("rna_CollisionSettings_update");

  srna.add_float("damping_random", PROP_FACTOR)
      .sdna("pdef_rdamp")
      .range(0.0f, 1.0f)
      .label("Random Damping")
      .description("Random variation of damping")
      .update("rna_CollisionSettings_update");

  srna.add_float("friction_factor", PROP_FACTOR)
      .sdna("pdef_frict")
      .range(0.0f, 1.0f)
      .label("Friction Factor")
      .description("Amount of friction during particle collision")
      .update("rna_CollisionSettings_update");

  srna.add_float("friction_random", PROP_FACTOR)
      .sdna("pdef_rfrict")
      .range(0.0f, 1.0f)
      .label("Random Friction")
      .description("Random variation of friction")
      .update("rna_CollisionSettings_update");

  srna.add_float("permeability", PROP_FACTOR)
      .sdna("pdef_perm")
      .range(0.0f, 1.0f)
      .label("Permeability")
      .description("Chance that the particle will pass through the mesh")
      .update("rna_CollisionSettings_update");

  srna.add_bool("use_particle_kill")
      .sdna("flag", PDEFLE_KILL_PART)
      .label("Kill Particles")
      .description("Kill collided particles")
      .update("rna_CollisionSettings_update");

  srna.add_float("stickiness")
      .sdna("pdef_stickness")
      .range(0.0f, 10.0f)
      .label("Stickiness")
      .description("Amount of stickiness to surface collision")
      .update("rna_CollisionSettings_update");

  /* Soft Body and Cloth Interaction */

  srna.add_float("thickness_inner")
      .sdna("pdef_sbift")
      .range(0.001f, 1.0f)
      .label("Inner Thickness")
      .description("Inner face thickness (only used by softbodies)")
      .update("rna_CollisionSettings_update");

  srna.add_float("thickness_outer")
      .sdna("pdef_sboft")
      .range(0.001f, 1.0f)
      .label("Outer Thickness")
      .description("Outer face thickness")
      .update("rna_CollisionSettings_update");

  srna.add_float("damping", PROP_FACTOR)
      .sdna("pdef_sbdamp")
      .range(0.0f, 1.0f)
      .label("Damping")
      .description("Amount of damping during collision")
      .update("rna_CollisionSettings_update");

  srna.add_float("absorption", PROP_FACTOR)
      .range(0.0f, 1.0f)
      .step(1)
      .precision(2)
      .label("Absorption")
      .description(
          "How much of effector force gets lost during collision with this object (in percent)")
      .update("rna_CollisionSettings_update");

  srna.add_float("cloth_friction")
      .sdna("pdef_cfrict")
      .range(0.0f, 80.0f)
      .label("Friction")
      .description("Friction for cloth collisions")
      .update("rna_CollisionSettings_update");

  srna.add_bool("use_culling")
      .sdna("flag", PFIELD_CLOTH_USE_CULLING)
      .label("Single Sided")
      .description(
          "Cloth collision acts with respect to the collider normals (improves penetration "
          "recovery)")
      .update("rna_CollisionSettings_update");

  srna.add_bool("use_normal")
      .sdna("flag", PFIELD_CLOTH_USE_NORMAL)
      .label("Override Normals")
      .description(
          "Cloth collision impulses act in the direction of the collider normals "
          "(more reliable in some cases)")
      .update("rna_CollisionSettings_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_effector_weight(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "EffectorWeights");
  srna.sdna("EffectorWeights")
      .path_func("rna_EffectorWeight_path")
      .label("Effector Weights")
      .description("Effector weights for physics simulation")
      .icon(ICON_PHYSICS);

  RNA_define_lib_overridable(true);

  /* Flags */
  srna.add_bool("apply_to_hair_growing")
      .sdna("flag", EFF_WEIGHT_DO_HAIR)
      .label("Use For Growing Hair")
      .description("Use force fields when growing hair")
      .update("rna_EffectorWeight_update");

  /* General */
  srna.add_pointer("collection")
      .struct_type("Collection")
      .sdna("group")
      .editable()
      .id_refcount()
      .label("Effector Collection")
      .description("Limit effectors to this collection")
      .update("rna_EffectorWeight_dependency_update");

  srna.add_float("gravity")
      .sdna("global_gravity")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Gravity")
      .description("Global gravity weight")
      .update("rna_EffectorWeight_update");

  /* Effector weights */
  srna.add_float("all")
      .sdna("weight[0]")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("All")
      .description("All effector's weight")
      .update("rna_EffectorWeight_update");

  srna.add_float("force")
      .sdna("weight[1]")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Force")
      .description("Force effector weight")
      .update("rna_EffectorWeight_update");

  srna.add_float("vortex")
      .sdna("weight[2]")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Vortex")
      .description("Vortex effector weight")
      .update("rna_EffectorWeight_update");

  srna.add_float("magnetic")
      .sdna("weight[3]")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Magnetic")
      .description("Magnetic effector weight")
      .update("rna_EffectorWeight_update");

  srna.add_float("wind")
      .sdna("weight[4]")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Wind")
      .description("Wind effector weight")
      .update("rna_EffectorWeight_update");

  srna.add_float("curve_guide")
      .sdna("weight[5]")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Curve Guide")
      .description("Curve guide effector weight")
      .update("rna_EffectorWeight_update");

  srna.add_float("texture")
      .sdna("weight[6]")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Texture")
      .description("Texture effector weight")
      .update("rna_EffectorWeight_update");

  srna.add_float("harmonic")
      .sdna("weight[7]")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Harmonic")
      .description("Harmonic effector weight")
      .update("rna_EffectorWeight_update");

  srna.add_float("charge")
      .sdna("weight[8]")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Charge")
      .description("Charge effector weight")
      .update("rna_EffectorWeight_update");

  srna.add_float("lennardjones")
      .sdna("weight[9]")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Lennard-Jones")
      .description("Lennard-Jones effector weight")
      .update("rna_EffectorWeight_update");

  srna.add_float("boid")
      .sdna("weight[10]")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Boid")
      .description("Boid effector weight")
      .update("rna_EffectorWeight_update");

  srna.add_float("turbulence")
      .sdna("weight[11]")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Turbulence")
      .description("Turbulence effector weight")
      .update("rna_EffectorWeight_update");

  srna.add_float("drag")
      .sdna("weight[12]")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Drag")
      .description("Drag effector weight")
      .update("rna_EffectorWeight_update");

  srna.add_float("smokeflow")
      .sdna("weight[13]")
      .range(-200.0f, 200.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Fluid Flow")
      .description("Fluid Flow effector weight")
      .update("rna_EffectorWeight_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_field(BlenderRNA *brna)
{
  static const EnumPropertyItem field_type_items[] = {
      {0, "NONE", ICON_BLANK1, "None", ""},
      {PFIELD_BOID,
       "BOID",
       ICON_FORCE_BOID,
       "Boid",
       "Create a force that acts as a boid's predators or target"},
      {PFIELD_CHARGE,
       "CHARGE",
       ICON_FORCE_CHARGE,
       "Charge",
       "Spherical forcefield based on the charge of particles, "
       "only influences other charge force fields"},
      {PFIELD_GUIDE,
       "GUIDE",
       ICON_FORCE_CURVE,
       "Curve Guide",
       "Create a force along a curve object"},
      {PFIELD_DRAG, "DRAG", ICON_FORCE_DRAG, "Drag", "Create a force that dampens motion"},
      {PFIELD_FLUIDFLOW,
       "FLUID_FLOW",
       ICON_FORCE_FLUIDFLOW,
       "Fluid Flow",
       "Create a force based on fluid simulation velocities"},
      {PFIELD_FORCE,
       "FORCE",
       ICON_FORCE_FORCE,
       "Force",
       "Radial field toward the center of object"},
      {PFIELD_HARMONIC,
       "HARMONIC",
       ICON_FORCE_HARMONIC,
       "Harmonic",
       "The source of this force field is the zero point of a harmonic oscillator"},
      {PFIELD_LENNARDJ,
       "LENNARDJ",
       ICON_FORCE_LENNARDJONES,
       "Lennard-Jones",
       "Forcefield based on the Lennard-Jones potential"},
      {PFIELD_MAGNET,
       "MAGNET",
       ICON_FORCE_MAGNETIC,
       "Magnetic",
       "Forcefield depends on the speed of the particles"},
      {PFIELD_TEXTURE, "TEXTURE", ICON_FORCE_TEXTURE, "Texture", "Force field based on a texture"},
      {PFIELD_TURBULENCE,
       "TURBULENCE",
       ICON_FORCE_TURBULENCE,
       "Turbulence",
       "Create turbulence with a noise field"},
      {PFIELD_VORTEX,
       "VORTEX",
       ICON_FORCE_VORTEX,
       "Vortex",
       "Spiraling force that twists the force object's local Z axis"},
      {PFIELD_WIND,
       "WIND",
       ICON_FORCE_WIND,
       "Wind",
       "Constant force along the force object's local Z axis"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem falloff_items[] = {
      {PFIELD_FALL_CONE, "CONE", 0, "Cone", ""},
      {PFIELD_FALL_SPHERE, "SPHERE", 0, "Sphere", ""},
      {PFIELD_FALL_TUBE, "TUBE", 0, "Tube", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem texture_items[] = {
      {PFIELD_TEX_CURL, "CURL", 0, "Curl", ""},
      {PFIELD_TEX_GRAD, "GRADIENT", 0, "Gradient", ""},
      {PFIELD_TEX_RGB, "RGB", 0, "RGB", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem zdirection_items[] = {
      {PFIELD_Z_POS, "POSITIVE", 0, "+Z", ""},
      {PFIELD_Z_NEG, "NEGATIVE", 0, "-Z", ""},
      {PFIELD_Z_BOTH, "BOTH", 0, "Both Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem guide_kink_items[] = {
      {0, "NONE", 0, "None", ""},
      {4, "BRAID", 0, "Braid", ""},
      {1, "CURL", 0, "Curl", ""},
      {2, "RADIAL", 0, "Radial", ""},
      {6, "ROLL", 0, "Roll", ""},
      {5, "ROTATION", 0, "Rotation", ""},
      {3, "WAVE", 0, "Wave", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "FieldSettings");
  srna.sdna("PartDeflect")
      .path_func("rna_FieldSettings_path")
      .label("Field Settings")
      .description("Field settings for an object in physics simulation")
      .icon(ICON_PHYSICS);

  RNA_define_lib_overridable(true);

  /* Enums */

  srna.add_enum("type")
      .sdna("forcefield")
      .items(field_type_items)
      .funcs(nullptr, "rna_FieldSettings_type_set")
      .label("Type")
      .description("Type of field")
      .update("rna_FieldSettings_dependency_update");

  srna.add_enum("shape")
      .items(effector_shape_items)
      .funcs(nullptr, nullptr, "rna_Effector_shape_itemf")
      .label("Shape")
      .description("Which direction is used to calculate the effector force")
      .update("rna_FieldSettings_shape_update");

  srna.add_enum("falloff_type")
      .sdna("falloff")
      .items(falloff_items)
      .label("Falloff")
      .update("rna_FieldSettings_update");

  srna.add_enum("texture_mode")
      .sdna("tex_mode")
      .items(texture_items)
      .label("Texture Mode")
      .description(
          "How the texture effect is calculated (RGB and Curl need a RGB texture, "
          "else Gradient will be used instead)")
      .update("rna_FieldSettings_update");

  srna.add_enum("z_direction")
      .sdna("zdir")
      .items(zdirection_items)
      .label("Z Direction")
      .description("Effect in full or only positive/negative Z direction")
      .update("rna_FieldSettings_update");

  /* Float */

  srna.add_float("strength")
      .sdna("f_strength")
      .soft_range(-FLT_MAX, FLT_MAX)
      .label("Strength")
      .description("Strength of force field")
      .update("rna_FieldSettings_update");

  /* different ui range to above */
  srna.add_float("linear_drag")
      .sdna("f_strength")
      .soft_range(-2.0f, 2.0f)
      .label("Linear Drag")
      .description("Drag component proportional to velocity")
      .update("rna_FieldSettings_update");

  srna.add_float("harmonic_damping")
      .sdna("f_damp")
      .soft_range(0.0f, 10.0f)
      .label("Harmonic Damping")
      .description("Damping of the harmonic force")
      .update("rna_FieldSettings_update");

  /* different ui range to above */
  srna.add_float("quadratic_drag")
      .sdna("f_damp")
      .soft_range(-2.0f, 2.0f)
      .label("Quadratic Drag")
      .description("Drag component proportional to the square of velocity")
      .update("rna_FieldSettings_update");

  srna.add_float("flow")
      .sdna("f_flow")
      .soft_range(0.0f, 10.0f)
      .label("Flow")
      .description("Convert effector force into air flow velocity")
      .update("rna_FieldSettings_update");

  srna.add_float("wind_factor", PROP_FACTOR)
      .sdna("f_wind_factor")
      .range(0.0f, 1.0f)
      .label("Wind Factor")
      .description("How much the force is reduced when acting parallel to a surface, e.g. cloth")
      .update("rna_FieldSettings_update");

  /* different ui range to above */
  srna.add_float("inflow")
      .sdna("f_flow")
      .soft_range(-10.0f, 10.0f)
      .label("Inflow")
      .description("Inwards component of the vortex force")
      .update("rna_FieldSettings_update");

  srna.add_float("size")
      .sdna("f_size")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 10.0f)
      .step(1.0f)
      .label("Size")
      .description("Size of the turbulence")
      .update("rna_FieldSettings_update");

  srna.add_float("rest_length")
      .sdna("f_size")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1000.0f)
      .label("Rest Length")
      .description("Rest length of the harmonic force")
      .update("rna_FieldSettings_update");

  srna.add_float("falloff_power")
      .sdna("f_power")
      .range(0.0f, 10.0f)
      .label("Falloff Power")
      .description("How quickly strength falls off with distance from the force field")
      .update("rna_FieldSettings_update");

  srna.add_float("distance_min", PROP_DISTANCE)
      .sdna("mindist")
      .range(0.0f, 1000.0f)
      .label("Minimum Distance")
      .description("Minimum distance for the field's falloff")
      .update("rna_FieldSettings_update");

  srna.add_float("distance_max", PROP_DISTANCE)
      .sdna("maxdist")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1000.0f)
      .step(1.0f)
      .label("Maximum Distance")
      .description("Maximum distance for the field to work")
      .update("rna_FieldSettings_update");

  srna.add_float("radial_min")
      .sdna("minrad")
      .range(0.0f, 1000.0f)
      .label("Minimum Radial Distance")
      .description("Minimum radial distance for the field's falloff")
      .update("rna_FieldSettings_update");

  srna.add_float("radial_max")
      .sdna("maxrad")
      .range(0.0f, 1000.0f)
      .label("Maximum Radial Distance")
      .description("Maximum radial distance for the field to work")
      .update("rna_FieldSettings_update");

  srna.add_float("radial_falloff")
      .sdna("f_power_r")
      .range(0.0f, 10.0f)
      .label("Radial Falloff Power")
      .description("Radial falloff power (real gravitational falloff = 2)")
      .update("rna_FieldSettings_update");

  srna.add_float("texture_nabla")
      .sdna("tex_nabla")
      .range(0.0001f, 1.0f)
      .label("Nabla")
      .description("Defines size of derivative offset used for calculating gradient and curl")
      .update("rna_FieldSettings_update");

  srna.add_float("noise")
      .sdna("f_noise")
      .range(0.0f, 10.0f)
      .label("Noise")
      .description("Amount of noise for the force strength")
      .update("rna_FieldSettings_update");

  srna.add_int("seed", PROP_UNSIGNED)
      .range(1, 128)
      .label("Seed")
      .description("Seed of the noise")
      .update("rna_FieldSettings_update");

  /* Boolean */

  srna.add_bool("use_min_distance")
      .sdna("flag", PFIELD_USEMIN)
      .label("Use Min")
      .description("Use a minimum distance for the field's falloff")
      .update("rna_FieldSettings_update");

  srna.add_bool("use_max_distance")
      .sdna("flag", PFIELD_USEMAX)
      .label("Use Max")
      .description("Use a maximum distance for the field to work")
      .update("rna_FieldSettings_update");

  srna.add_bool("use_radial_min")
      .sdna("flag", PFIELD_USEMINR)
      .label("Use Min")
      .description("Use a minimum radial distance for the field's falloff")
      /* "Use a minimum angle for the field's falloff" */
      .update("rna_FieldSettings_update");

  srna.add_bool("use_radial_max")
      .sdna("flag", PFIELD_USEMAXR)
      .label("Use Max")
      .description("Use a maximum radial distance for the field to work")
      /* "Use a maximum angle for the field to work" */
      .update("rna_FieldSettings_update");

  srna.add_bool("use_object_coords")
      .sdna("flag", PFIELD_TEX_OBJECT)
      .label("Use Coordinates")
      .description("Use object/global coordinates for texture")
      .update("rna_FieldSettings_update");

  srna.add_bool("use_global_coords")
      .sdna("flag", PFIELD_GLOBAL_CO)
      .label("Use Global Coordinates")
      .description("Use effector/global coordinates for turbulence")
      .update("rna_FieldSettings_update");

  srna.add_bool("use_2d_force")
      .sdna("flag", PFIELD_TEX_2D)
      .label("2D")
      .description("Apply force only in 2D")
      .update("rna_FieldSettings_update");

  srna.add_bool("use_root_coords")
      .sdna("flag", PFIELD_TEX_ROOTCO)
      .label("Root Texture Coordinates")
      .description("Texture coordinates from root particle locations")
      .update("rna_FieldSettings_update");

  srna.add_bool("apply_to_location")
      .sdna("flag", PFIELD_DO_LOCATION)
      .label("Location")
      .description("Affect particle's location")
      .update("rna_FieldSettings_update");

  srna.add_bool("apply_to_rotation")
      .sdna("flag", PFIELD_DO_ROTATION)
      .label("Rotation")
      .description("Affect particle's dynamic rotation")
      .update("rna_FieldSettings_update");

  srna.add_bool("use_absorption")
      .sdna("flag", PFIELD_VISIBILITY)
      .label("Absorption")
      .description("Force gets absorbed by collision objects")
      .update("rna_FieldSettings_dependency_update");

  srna.add_bool("use_multiple_springs")
      .sdna("flag", PFIELD_MULTIPLE_SPRINGS)
      .label("Multiple Springs")
      .description("Every point is affected by multiple springs")
      .update("rna_FieldSettings_update");

  srna.add_bool("use_smoke_density")
      .sdna("flag", PFIELD_SMOKE_DENSITY)
      .label("Apply Density")
      .description("Adjust force strength based on smoke density")
      .update("rna_FieldSettings_update");
  srna.add_bool("use_gravity_falloff")
      .sdna("flag", PFIELD_GRAVITATION)
      .label("Gravity Falloff")
      .description("Multiply force by 1/distance²")
      .update("rna_FieldSettings_update");

  /* Pointer */

  srna.add_pointer("texture")
      .sdna("tex")
      .editable()
      .label("Texture")
      .description("Texture to use as force")
      .update("rna_FieldSettings_update");

  srna.add_pointer("source_object")
      .sdna("f_source")
      .label("Domain Object")
      .description("Select domain object of the smoke simulation")
      .editable()
      .update("rna_FieldSettings_update");

  /********** Curve Guide Field Settings **********/

  srna.add_float("guide_minimum")
      .sdna("f_strength")
      .soft_range(0.0f, 1000.0f)
      .label("Minimum Distance")
      .description("The distance from which particles are affected fully")
      .update("rna_FieldSettings_update");

  srna.add_float("guide_free")
      .sdna("free_end")
      .range(0.0f, 0.99f)
      .label("Free")
      .description("Guide-free time from particle life's end")
      .update("rna_FieldSettings_update");

  srna.add_bool("use_guide_path_add")
      .sdna("flag", PFIELD_GUIDE_PATH_ADD)
      .label("Additive")
      .description("Based on distance/falloff it adds a portion of the entire path")
      .update("rna_FieldSettings_update");

  srna.add_bool("use_guide_path_weight")
      .sdna("flag", PFIELD_GUIDE_PATH_WEIGHT)
      .label("Weights")
      .description("Use curve weights to influence the particle influence along the curve")
      .update("rna_FieldSettings_update");

  /* Clump Settings */

  srna.add_float("guide_clump_amount")
      .sdna("clump_fac")
      .range(-1.0f, 1.0f)
      .label("Amount")
      .description("Amount of clumping")
      .update("rna_FieldSettings_update");

  srna.add_float("guide_clump_shape")
      .sdna("clump_pow")
      .range(-0.999f, 0.999f)
      .label("Shape")
      .description("Shape of clumping")
      .update("rna_FieldSettings_update");

  /* Kink Settings */

  srna.add_enum("guide_kink_type")
      .sdna("kink")
      .items(guide_kink_items)
      .label("Kink")
      .description("Type of periodic offset on the curve")
      .translation_context(BLT_I18NCONTEXT_ID_PARTICLESETTINGS)
      .update("rna_FieldSettings_update");

  srna.add_enum("guide_kink_axis")
      .sdna("kink_axis")
      .items(rna_enum_axis_xyz_items)
      .label("Axis")
      .description("Which axis to use for offset")
      .update("rna_FieldSettings_update");

  srna.add_float("guide_kink_frequency")
      .sdna("kink_freq")
      .range(0.0f, 10.0f)
      .label("Frequency")
      .description("The frequency of the offset (1/total length)")
      .update("rna_FieldSettings_update");

  srna.add_float("guide_kink_shape")
      .sdna("kink_shape")
      .range(-0.999f, 0.999f)
      .label("Shape")
      .description("Adjust the offset to the beginning/end")
      .update("rna_FieldSettings_update");

  srna.add_float("guide_kink_amplitude")
      .sdna("kink_amp")
      .range(0.0f, 10.0f)
      .label("Amplitude")
      .description("The amplitude of the offset")
      .update("rna_FieldSettings_update");

  /* Variables used for Curve Guide, already wrapped, used for other fields too */
  /* falloff_power, use_max_distance, maximum_distance */

  RNA_define_lib_overridable(false);
}

static void rna_def_softbody(BlenderRNA *brna)
{
  static const EnumPropertyItem collision_type_items[] = {
      {SBC_MODE_MANUAL, "MANUAL", 0, "Manual", "Manual adjust"},
      {SBC_MODE_AVG, "AVERAGE", 0, "Average", "Average Spring length * Ball Size"},
      {SBC_MODE_MIN, "MINIMAL", 0, "Minimal", "Minimal Spring length * Ball Size"},
      {SBC_MODE_MAX, "MAXIMAL", 0, "Maximal", "Maximal Spring length * Ball Size"},
      {SBC_MODE_AVGMINMAX, "MINMAX", 0, "AvMinMax", "(Min+Max)/2 * Ball Size"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem aerodynamics_type[] = {
      {0, "SIMPLE", 0, "Simple", "Edges receive a drag force from surrounding media"},
      {1,
       "LIFT_FORCE",
       0,
       "Lift Force",
       "Edges receive a lift force when passing through surrounding media"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SoftBodySettings");
  srna.sdna("SoftBody")
      .path_func("rna_SoftBodySettings_path")
      .label("Soft Body Settings")
      .description("Soft body simulation settings for an object");

  /* General Settings */

  srna.add_float("friction")
      .sdna("mediafrict")
      .range(0.0f, 50.0f)
      .label("Friction")
      .description("General media friction for point movements")
      .update("rna_softbody_update");

  srna.add_float("mass", PROP_MASS)
      .sdna("nodemass")
      .range(0.0f, 50000.0f)
      .label("Mass")
      .description("General Mass value")
      .update("rna_softbody_update");

  srna.add_string("vertex_group_mass")
      .sdna("namedVG_Mass")
      .label("Mass Vertex Group")
      .description("Control point mass values")
      .funcs(nullptr, nullptr, "rna_SoftBodySettings_mass_vgroup_set")
      .update("rna_softbody_update");

  /* no longer used */
  srna.add_float("gravity", PROP_ACCELERATION)
      .sdna("grav")
      .range(-10.0f, 10.0f)
      .label("Gravitation")
      .description("Apply gravitation to point movement")
      .update("rna_softbody_update");

  srna.add_float("speed")
      .sdna("physics_speed")
      .range(0.01f, 100.0f)
      .label("Speed")
      .description("Tweak timing for physics to control frequency and speed")
      .update("rna_softbody_update");

  /* Goal */

  srna.add_string("vertex_group_goal")
      .sdna("vertgroup")
      .animatable(false) /* not impossible .. but not supported yet */
      .funcs("rna_SoftBodySettings_goal_vgroup_get",
             "rna_SoftBodySettings_goal_vgroup_length",
             "rna_SoftBodySettings_goal_vgroup_set")
      .label("Goal Vertex Group")
      .description("Control point weight values");

  srna.add_float("goal_min", PROP_FACTOR)
      .sdna("mingoal")
      .range(0.0f, 1.0f)
      .label("Goal Minimum")
      .description("Goal minimum, vertex weights are scaled to match this range")
      .update("rna_softbody_update");

  srna.add_float("goal_max", PROP_FACTOR)
      .sdna("maxgoal")
      .range(0.0f, 1.0f)
      .label("Goal Maximum")
      .description("Goal maximum, vertex weights are scaled to match this range")
      .update("rna_softbody_update");

  srna.add_float("goal_default", PROP_FACTOR)
      .sdna("defgoal")
      .animatable(false)
      .range(0.0f, 1.0f)
      .label("Goal Default")
      .description("Default Goal (vertex target position) value")
      .update("rna_softbody_update");

  srna.add_float("goal_spring")
      .sdna("goalspring")
      .range(0.0f, 0.999f)
      .label("Goal Stiffness")
      .description("Goal (vertex target position) spring stiffness")
      .update("rna_softbody_update");

  srna.add_float("goal_friction")
      .sdna("goalfrict")
      .range(0.0f, 50.0f)
      .label("Goal Damping")
      .description("Goal (vertex target position) friction")
      .update("rna_softbody_update");

  /* Edge Spring Settings */

  srna.add_float("pull")
      .sdna("inspring")
      .range(0.0f, 0.999f)
      .label("Pull")
      .description("Edge spring stiffness when longer than rest length")
      .update("rna_softbody_update");

  srna.add_float("push")
      .sdna("inpush")
      .range(0.0f, 0.999f)
      .label("Push")
      .description("Edge spring stiffness when shorter than rest length")
      .update("rna_softbody_update");

  srna.add_float("damping")
      .sdna("infrict")
      .range(0.0f, 50.0f)
      .label("Damp")
      .description("Edge spring friction")
      .update("rna_softbody_update");

  srna.add_int("spring_length")
      .sdna("springpreload")
      .range(0.0f, 200.0f)
      .label("Spring Length")
      .description("Alter spring length to shrink/blow up (unit %) 0 to disable")
      .update("rna_softbody_update");

  srna.add_int("aero")
      .sdna("aeroedge")
      .range(0.0f, 30000.0f)
      .label("Aero")
      .description("Make edges 'sail'")
      .update("rna_softbody_update");

  srna.add_int("plastic")
      .sdna("plastic")
      .range(0.0f, 100.0f)
      .label("Plasticity")
      .description("Permanent deform")
      .update("rna_softbody_update");

  srna.add_float("bend")
      .sdna("secondspring")
      .range(0.0f, 10.0f)
      .label("Bending")
      .description("Bending Stiffness")
      .update("rna_softbody_update");

  srna.add_float("shear", PROP_FACTOR)
      .sdna("shearstiff")
      .range(0.0f, 1.0f)
      .label("Shear")
      .description("Shear Stiffness");

  srna.add_string("vertex_group_spring")
      .sdna("namedVG_Spring_K")
      .label("Spring Vertex Group")
      .description("Control point spring strength values")
      .funcs(nullptr, nullptr, "rna_SoftBodySettings_spring_vgroup_set")
      .update("rna_softbody_update");

  /* Collision */

  srna.add_enum("collision_type")
      .sdna("sbc_mode")
      .items(collision_type_items)
      .animatable(false)
      .label("Collision Type")
      .description("Choose Collision Type")
      .update("rna_softbody_update");

  srna.add_float("ball_size", PROP_DISTANCE)
      .sdna("colball")
      .animatable(false) /* code is not ready for that yet */
      .range(-10.0f, 10.0f)
      .label("Ball Size")
      .description("Absolute ball size or factor if not manually adjusted")
      .update("rna_softbody_update");

  srna.add_float("ball_stiff")
      .sdna("ballstiff")
      .range(0.001f, 100.0f)
      .label("Stiffness")
      .description("Ball inflating pressure")
      .update("rna_softbody_update");

  srna.add_float("ball_damp")
      .sdna("balldamp")
      .range(0.001f, 1.0f)
      .label("Dampening")
      .description("Blending to inelastic collision")
      .update("rna_softbody_update");

  /* Solver */

  srna.add_float("error_threshold")
      .sdna("rklimit")
      .range(0.001f, 10.0f)
      .label("Error Limit")
      .description(
          "The Runge-Kutta ODE solver error limit, low value gives more precision, "
          "high values speed")
      .update("rna_softbody_update");

  srna.add_int("step_min")
      .sdna("minloops")
      .range(0, 30000)
      .label("Min Step")
      .description("Minimal # solver steps/frame")
      .update("rna_softbody_update");

  srna.add_int("step_max")
      .sdna("maxloops")
      .range(0, 30000)
      .label("Max Step")
      .description("Maximal # solver steps/frame")
      .update("rna_softbody_update");

  srna.add_int("choke")
      .sdna("choke")
      .range(0, 100)
      .label("Choke")
      .description("'Viscosity' inside collision target")
      .update("rna_softbody_update");

  srna.add_int("fuzzy")
      .sdna("fuzzyness")
      .range(1, 100)
      .label("Fuzzy")
      .description(
          "Fuzziness while on collision, high values make collision handling faster "
          "but less stable")
      .update("rna_softbody_update");

  srna.add_bool("use_auto_step")
      .sdna("solverflags", SBSO_OLDERR)
      .label("V")
      .description("Use velocities for automagic step sizes")
      .update("rna_softbody_update");

  srna.add_bool("use_diagnose")
      .sdna("solverflags", SBSO_MONITOR)
      .label("Print Performance to Console")
      .description("Turn on SB diagnose console prints");

  srna.add_bool("use_estimate_matrix")
      .sdna("solverflags", SBSO_ESTIMATEIPO)
      .label("Estimate Transforms")
      .description("Store the estimated transforms in the soft body settings");

  /***********************************************************************************/
  /* These are not exactly settings, but reading calculated results
   * but i did not want to start a new property struct
   * so rather rename this from SoftBodySettings to SoftBody
   * translation. */
  srna.add_float_array("location_mass_center", 3, PROP_TRANSLATION)
      .sdna("lcom")
      .label("Center of Mass")
      .description("Location of center of mass")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT);

  /* matrix */
  srna.add_float_array("rotation_estimate", {3, 3}, PROP_MATRIX)
      .sdna("lrot")
      .label("Rotation Matrix")
      .description("Estimated rotation matrix");

  srna.add_float_array("scale_estimate", {3, 3}, PROP_MATRIX)
      .sdna("lscale")
      .label("Scale Matrix")
      .description("Estimated scale matrix");
  /***********************************************************************************/

  /* Flags */

  srna.add_bool("use_goal")
      .funcs("rna_SoftBodySettings_use_goal_get", "rna_SoftBodySettings_use_goal_set")
      .animatable(false)
      .label("Use Goal")
      .description("Define forces for vertices to stick to animated position")
      .update("rna_softbody_update");

  srna.add_bool("use_edges")
      .funcs("rna_SoftBodySettings_use_edges_get", "rna_SoftBodySettings_use_edges_set")
      .animatable(false)
      .label("Use Edges")
      .description("Use Edges as springs")
      .update("rna_softbody_update");

  srna.add_bool("use_stiff_quads")
      .funcs("rna_SoftBodySettings_stiff_quads_get", "rna_SoftBodySettings_stiff_quads_set")
      .animatable(false)
      .label("Stiff Quads")
      .description("Add diagonal springs on 4-gons")
      .update("rna_softbody_update");

  srna.add_bool("use_edge_collision")
      .funcs("rna_SoftBodySettings_edge_collision_get", "rna_SoftBodySettings_edge_collision_set")
      .label("Edge Collision")
      .description("Edges collide too")
      .update("rna_softbody_update");

  srna.add_bool("use_face_collision")
      .funcs("rna_SoftBodySettings_face_collision_get", "rna_SoftBodySettings_face_collision_set")
      .label("Face Collision")
      .description("Faces collide too, can be very slow")
      .update("rna_softbody_update");

  srna.add_enum("aerodynamics_type")
      .items(aerodynamics_type)
      .funcs("rna_SoftBodySettings_new_aero_get", "rna_SoftBodySettings_new_aero_set")
      .label("Aerodynamics Type")
      .description("Method of calculating aerodynamic interaction")
      .update("rna_softbody_update");

  srna.add_bool("use_self_collision")
      .funcs("rna_SoftBodySettings_self_collision_get", "rna_SoftBodySettings_self_collision_set")
      .animatable(false)
      .label("Self Collision")
      .description("Enable naive vertex ball self collision")
      .update("rna_softbody_update");

  srna.add_pointer("collision_collection")
      .struct_type("Collection")
      .sdna("collision_group")
      .editable()
      .label("Collision Collection")
      .description("Limit colliders to this collection")
      .update("rna_softbody_dependency_update");

  srna.add_pointer("effector_weights")
      .sdna("effector_weights")
      .struct_type("EffectorWeights")
      .editable(false)
      .overridable_library()
      .label("Effector Weights");
}

void RNA_def_object_force(BlenderRNA *brna)
{
  rna_def_pointcache_active(brna);
  rna_def_collision(brna);
  rna_def_effector_weight(brna);
  rna_def_field(brna);
  rna_def_softbody(brna);
}

}  // namespace blender

#endif
