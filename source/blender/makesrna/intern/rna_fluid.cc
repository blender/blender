/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <climits>
#include <cstdlib>

#include "BLI_path_utils.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "BKE_modifier.hh"

#include "BLT_translation.hh"

#include "DNA_fluid_types.h"
#include "DNA_scene_types.h"

#include "WM_api.hh"
#include "WM_types.hh"

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "BLI_math_vector_c.hh"
#  include "BLI_string.hh"
#  include "BLI_threads.hh"

#  include "BKE_colorband.hh"
#  include "BKE_context.hh"
#  include "BKE_fluid.h"
#  include "BKE_particle.h"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "manta_fluid_API.h"

namespace blender {

static void rna_Fluid_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);

  /* Needed for liquid domain objects */
  Object *ob = id_cast<Object *>(ptr->owner_id);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, ob);
}

static void rna_Fluid_dependency_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_Fluid_update(bmain, scene, ptr);
  DEG_relations_tag_update(bmain);
}

static void rna_Fluid_datacache_reset(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
#  ifdef WITH_FLUID
  FluidDomainSettings *settings = (FluidDomainSettings *)ptr->data;
  if (settings->fmd && settings->fmd->domain) {
    Object *ob = (Object *)ptr->owner_id;
    int cache_map = (FLUID_DOMAIN_OUTDATED_DATA | FLUID_DOMAIN_OUTDATED_NOISE |
                     FLUID_DOMAIN_OUTDATED_MESH | FLUID_DOMAIN_OUTDATED_PARTICLES);

    /* In replay mode, always invalidate guiding cache too. */
    if (settings->cache_type == FLUID_DOMAIN_CACHE_REPLAY) {
      cache_map |= FLUID_DOMAIN_OUTDATED_GUIDE;
    }
    BKE_fluid_cache_free(settings, ob, cache_map);
  }
#  endif
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
}
static void rna_Fluid_noisecache_reset(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
#  ifdef WITH_FLUID
  FluidDomainSettings *settings = (FluidDomainSettings *)ptr->data;
  if (settings->fmd && settings->fmd->domain) {
    Object *ob = (Object *)ptr->owner_id;
    int cache_map = FLUID_DOMAIN_OUTDATED_NOISE;
    BKE_fluid_cache_free(settings, ob, cache_map);
  }
#  endif
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
}
static void rna_Fluid_meshcache_reset(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
#  ifdef WITH_FLUID
  FluidDomainSettings *settings = (FluidDomainSettings *)ptr->data;
  if (settings->fmd && settings->fmd->domain) {
    Object *ob = (Object *)ptr->owner_id;
    int cache_map = FLUID_DOMAIN_OUTDATED_MESH;
    BKE_fluid_cache_free(settings, ob, cache_map);
  }
#  endif
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
}
static void rna_Fluid_particlescache_reset(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
#  ifdef WITH_FLUID
  FluidDomainSettings *settings = (FluidDomainSettings *)ptr->data;
  if (settings->fmd && settings->fmd->domain) {
    Object *ob = (Object *)ptr->owner_id;
    int cache_map = FLUID_DOMAIN_OUTDATED_PARTICLES;
    BKE_fluid_cache_free(settings, ob, cache_map);
  }
#  endif
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
}
static void rna_Fluid_guidingcache_reset(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
#  ifdef WITH_FLUID
  FluidDomainSettings *settings = (FluidDomainSettings *)ptr->data;
  if (settings->fmd && settings->fmd->domain) {
    Object *ob = (Object *)ptr->owner_id;
    int cache_map = (FLUID_DOMAIN_OUTDATED_DATA | FLUID_DOMAIN_OUTDATED_NOISE |
                     FLUID_DOMAIN_OUTDATED_MESH | FLUID_DOMAIN_OUTDATED_PARTICLES |
                     FLUID_DOMAIN_OUTDATED_GUIDE);
    BKE_fluid_cache_free(settings, ob, cache_map);
  }
#  endif
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
}

static void rna_Fluid_effector_reset(Main *bmain, Scene *scene, PointerRNA *ptr)
{
#  ifdef WITH_FLUID
  FluidEffectorSettings *settings = (FluidEffectorSettings *)ptr->data;
  settings->flags |= FLUID_EFFECTOR_NEEDS_UPDATE;
#  endif

  rna_Fluid_update(bmain, scene, ptr);
}

static void rna_Fluid_flow_reset(Main *bmain, Scene *scene, PointerRNA *ptr)
{
#  ifdef WITH_FLUID
  FluidFlowSettings *settings = (FluidFlowSettings *)ptr->data;
  settings->flags |= FLUID_FLOW_NEEDS_UPDATE;
#  endif

  rna_Fluid_update(bmain, scene, ptr);
}

static void rna_Fluid_domain_data_reset(Main *bmain, Scene *scene, PointerRNA *ptr)
{
#  ifdef WITH_FLUID
  FluidDomainSettings *settings = (FluidDomainSettings *)ptr->data;
  BKE_fluid_modifier_reset(settings->fmd);
#  endif

  rna_Fluid_datacache_reset(bmain, scene, ptr);
  rna_Fluid_update(bmain, scene, ptr);
}

static void rna_Fluid_domain_noise_reset(Main *bmain, Scene *scene, PointerRNA *ptr)
{
#  ifdef WITH_FLUID
  FluidDomainSettings *settings = (FluidDomainSettings *)ptr->data;
  BKE_fluid_modifier_reset(settings->fmd);
#  endif

  rna_Fluid_noisecache_reset(bmain, scene, ptr);
  rna_Fluid_update(bmain, scene, ptr);
}

static void rna_Fluid_domain_mesh_reset(Main *bmain, Scene *scene, PointerRNA *ptr)
{
#  ifdef WITH_FLUID
  FluidDomainSettings *settings = (FluidDomainSettings *)ptr->data;
  BKE_fluid_modifier_reset(settings->fmd);
#  endif

  rna_Fluid_meshcache_reset(bmain, scene, ptr);
  rna_Fluid_update(bmain, scene, ptr);
}

static void rna_Fluid_domain_particles_reset(Main *bmain, Scene *scene, PointerRNA *ptr)
{
#  ifdef WITH_FLUID
  FluidDomainSettings *settings = (FluidDomainSettings *)ptr->data;
  BKE_fluid_modifier_reset(settings->fmd);
#  endif

  rna_Fluid_particlescache_reset(bmain, scene, ptr);
  rna_Fluid_update(bmain, scene, ptr);
}

static void rna_Fluid_reset_dependency(Main *bmain, Scene *scene, PointerRNA *ptr)
{
#  ifdef WITH_FLUID
  FluidDomainSettings *settings = (FluidDomainSettings *)ptr->data;
  BKE_fluid_modifier_reset(settings->fmd);
#  endif

  rna_Fluid_dependency_update(bmain, scene, ptr);
}

static void rna_Fluid_parts_create(Main *bmain,
                                   PointerRNA *ptr,
                                   const char *pset_name,
                                   const char *parts_name,
                                   const char *psys_name,
                                   int psys_type)
{
#  ifndef WITH_FLUID
  UNUSED_VARS(bmain, ptr, pset_name, parts_name, psys_name, psys_type);
#  else
  Object *ob = (Object *)ptr->owner_id;
  BKE_fluid_particle_system_create(
      bmain, ob, pset_name, parts_name, psys_name, eParticleType(psys_type));

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  DEG_relations_tag_update(bmain);
#  endif
}

static void rna_Fluid_parts_delete(Main *bmain, PointerRNA *ptr, int ptype)
{
#  ifndef WITH_FLUID
  UNUSED_VARS(bmain, ptr, ptype);
#  else
  Object *ob = (Object *)ptr->owner_id;
  BKE_fluid_particle_system_destroy(ob, ptype);

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  DEG_relations_tag_update(bmain);
#  endif
}

static bool rna_Fluid_parts_exists(PointerRNA *ptr, int ptype)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  ParticleSystem *psys;

  for (psys = ob->particlesystem.first(); psys; psys = psys->next) {
    if (psys->part->type == ptype) {
      return true;
    }
  }
  return false;
}

static void rna_Fluid_flip_parts_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  FluidModifierData *fmd;
  fmd = reinterpret_cast<FluidModifierData *>(BKE_modifiers_findby_type(ob, eModifierType_Fluid));
  bool exists = rna_Fluid_parts_exists(ptr, PART_FLUID_FLIP);

  /* Only create a particle system in liquid domain mode.
   * Remove any remaining data from a liquid sim when switching to gas. */
  if (fmd->domain->type != FLUID_DOMAIN_TYPE_LIQUID) {
    rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_FLIP);
    fmd->domain->particle_type &= ~FLUID_DOMAIN_PARTICLE_FLIP;
    rna_Fluid_domain_data_reset(bmain, scene, ptr);
    return;
  }

  if (ob->type == OB_MESH && !exists) {
    rna_Fluid_parts_create(
        bmain, ptr, "LiquidParticleSettings", "Liquid", "Liquid Particle System", PART_FLUID_FLIP);
    fmd->domain->particle_type |= FLUID_DOMAIN_PARTICLE_FLIP;
  }
  else {
    rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_FLIP);
    fmd->domain->particle_type &= ~FLUID_DOMAIN_PARTICLE_FLIP;
  }
  rna_Fluid_update(bmain, scene, ptr);
}

static void rna_Fluid_spray_parts_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  FluidModifierData *fmd;
  fmd = reinterpret_cast<FluidModifierData *>(BKE_modifiers_findby_type(ob, eModifierType_Fluid));
  bool exists = rna_Fluid_parts_exists(ptr, PART_FLUID_SPRAY);

  if (ob->type == OB_MESH && !exists) {
    rna_Fluid_parts_create(
        bmain, ptr, "SprayParticleSettings", "Spray", "Spray Particle System", PART_FLUID_SPRAY);
    fmd->domain->particle_type |= FLUID_DOMAIN_PARTICLE_SPRAY;
  }
  else {
    rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAY);
    fmd->domain->particle_type &= ~FLUID_DOMAIN_PARTICLE_SPRAY;
  }
}

static void rna_Fluid_bubble_parts_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  FluidModifierData *fmd;
  fmd = reinterpret_cast<FluidModifierData *>(BKE_modifiers_findby_type(ob, eModifierType_Fluid));
  bool exists = rna_Fluid_parts_exists(ptr, PART_FLUID_BUBBLE);

  if (ob->type == OB_MESH && !exists) {
    rna_Fluid_parts_create(bmain,
                           ptr,
                           "BubbleParticleSettings",
                           "Bubbles",
                           "Bubble Particle System",
                           PART_FLUID_BUBBLE);
    fmd->domain->particle_type |= FLUID_DOMAIN_PARTICLE_BUBBLE;
  }
  else {
    rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_BUBBLE);
    fmd->domain->particle_type &= ~FLUID_DOMAIN_PARTICLE_BUBBLE;
  }
}

static void rna_Fluid_foam_parts_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  FluidModifierData *fmd;
  fmd = reinterpret_cast<FluidModifierData *>(BKE_modifiers_findby_type(ob, eModifierType_Fluid));
  bool exists = rna_Fluid_parts_exists(ptr, PART_FLUID_FOAM);

  if (ob->type == OB_MESH && !exists) {
    rna_Fluid_parts_create(
        bmain, ptr, "FoamParticleSettings", "Foam", "Foam Particle System", PART_FLUID_FOAM);
    fmd->domain->particle_type |= FLUID_DOMAIN_PARTICLE_FOAM;
  }
  else {
    rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_FOAM);
    fmd->domain->particle_type &= ~FLUID_DOMAIN_PARTICLE_FOAM;
  }
}

static void rna_Fluid_tracer_parts_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  FluidModifierData *fmd;
  fmd = reinterpret_cast<FluidModifierData *>(BKE_modifiers_findby_type(ob, eModifierType_Fluid));
  bool exists = rna_Fluid_parts_exists(ptr, PART_FLUID_TRACER);

  if (ob->type == OB_MESH && !exists) {
    rna_Fluid_parts_create(bmain,
                           ptr,
                           "TracerParticleSettings",
                           "Tracers",
                           "Tracer Particle System",
                           PART_FLUID_TRACER);
    fmd->domain->particle_type |= FLUID_DOMAIN_PARTICLE_TRACER;
  }
  else {
    rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_TRACER);
    fmd->domain->particle_type &= ~FLUID_DOMAIN_PARTICLE_TRACER;
  }
}

static void rna_Fluid_combined_export_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  FluidModifierData *fmd;
  fmd = reinterpret_cast<FluidModifierData *>(BKE_modifiers_findby_type(ob, eModifierType_Fluid));

  if (fmd->domain->sndparticle_combined_export == SNDPARTICLE_COMBINED_EXPORT_OFF) {
    rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAYFOAM);
    rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAYBUBBLE);
    rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_FOAMBUBBLE);
    rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAYFOAMBUBBLE);

    bool exists_spray = rna_Fluid_parts_exists(ptr, PART_FLUID_SPRAY);
    bool exists_foam = rna_Fluid_parts_exists(ptr, PART_FLUID_FOAM);
    bool exists_bubble = rna_Fluid_parts_exists(ptr, PART_FLUID_BUBBLE);

    /* Re-add each particle type if enabled and no particle system exists for them anymore. */
    if ((fmd->domain->particle_type & FLUID_DOMAIN_PARTICLE_SPRAY) && !exists_spray) {
      rna_Fluid_spray_parts_update(bmain, scene, ptr);
    }
    if ((fmd->domain->particle_type & FLUID_DOMAIN_PARTICLE_FOAM) && !exists_foam) {
      rna_Fluid_foam_parts_update(bmain, scene, ptr);
    }
    if ((fmd->domain->particle_type & FLUID_DOMAIN_PARTICLE_BUBBLE) && !exists_bubble) {
      rna_Fluid_bubble_parts_update(bmain, scene, ptr);
    }
  }
  else if (fmd->domain->sndparticle_combined_export == SNDPARTICLE_COMBINED_EXPORT_SPRAY_FOAM) {
    if (ob->type == OB_MESH && !rna_Fluid_parts_exists(ptr, PART_FLUID_SPRAYFOAM)) {

      rna_Fluid_parts_create(bmain,
                             ptr,
                             "SprayFoamParticleSettings",
                             "Spray + Foam",
                             "Spray + Foam Particle System",
                             PART_FLUID_SPRAYFOAM);

      fmd->domain->particle_type |= FLUID_DOMAIN_PARTICLE_SPRAY;
      fmd->domain->particle_type |= FLUID_DOMAIN_PARTICLE_FOAM;

      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAY);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_FOAM);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAYBUBBLE);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_FOAMBUBBLE);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAYFOAMBUBBLE);

      /* Re-add spray if enabled and no particle system exists for it anymore. */
      bool exists_bubble = rna_Fluid_parts_exists(ptr, PART_FLUID_BUBBLE);
      if ((fmd->domain->particle_type & FLUID_DOMAIN_PARTICLE_BUBBLE) && !exists_bubble) {
        rna_Fluid_bubble_parts_update(bmain, scene, ptr);
      }
    }
  }
  else if (fmd->domain->sndparticle_combined_export == SNDPARTICLE_COMBINED_EXPORT_SPRAY_BUBBLE) {
    if (ob->type == OB_MESH && !rna_Fluid_parts_exists(ptr, PART_FLUID_SPRAYBUBBLE)) {

      rna_Fluid_parts_create(bmain,
                             ptr,
                             "SprayBubbleParticleSettings",
                             "Spray + Bubbles",
                             "Spray + Bubble Particle System",
                             PART_FLUID_SPRAYBUBBLE);

      fmd->domain->particle_type |= FLUID_DOMAIN_PARTICLE_SPRAY;
      fmd->domain->particle_type |= FLUID_DOMAIN_PARTICLE_BUBBLE;

      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAY);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_BUBBLE);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAYFOAM);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_FOAMBUBBLE);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAYFOAMBUBBLE);

      /* Re-add foam if enabled and no particle system exists for it anymore. */
      bool exists_foam = rna_Fluid_parts_exists(ptr, PART_FLUID_FOAM);
      if ((fmd->domain->particle_type & FLUID_DOMAIN_PARTICLE_FOAM) && !exists_foam) {
        rna_Fluid_foam_parts_update(bmain, scene, ptr);
      }
    }
  }
  else if (fmd->domain->sndparticle_combined_export == SNDPARTICLE_COMBINED_EXPORT_FOAM_BUBBLE) {
    if (ob->type == OB_MESH && !rna_Fluid_parts_exists(ptr, PART_FLUID_FOAMBUBBLE)) {

      rna_Fluid_parts_create(bmain,
                             ptr,
                             "FoamBubbleParticleSettings",
                             "Foam + Bubble Particles",
                             "Foam + Bubble Particle System",
                             PART_FLUID_FOAMBUBBLE);

      fmd->domain->particle_type |= FLUID_DOMAIN_PARTICLE_FOAM;
      fmd->domain->particle_type |= FLUID_DOMAIN_PARTICLE_BUBBLE;

      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_FOAM);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_BUBBLE);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAYFOAM);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAYBUBBLE);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAYFOAMBUBBLE);

      /* Re-add foam if enabled and no particle system exists for it anymore. */
      bool exists_spray = rna_Fluid_parts_exists(ptr, PART_FLUID_SPRAY);
      if ((fmd->domain->particle_type & FLUID_DOMAIN_PARTICLE_SPRAY) && !exists_spray) {
        rna_Fluid_spray_parts_update(bmain, scene, ptr);
      }
    }
  }
  else if (fmd->domain->sndparticle_combined_export ==
           SNDPARTICLE_COMBINED_EXPORT_SPRAY_FOAM_BUBBLE)
  {
    if (ob->type == OB_MESH && !rna_Fluid_parts_exists(ptr, PART_FLUID_SPRAYFOAMBUBBLE)) {

      rna_Fluid_parts_create(bmain,
                             ptr,
                             "SprayFoamBubbleParticleSettings",
                             "Spray + Foam + Bubbles",
                             "Spray + Foam + Bubble Particle System",
                             PART_FLUID_SPRAYFOAMBUBBLE);

      fmd->domain->particle_type |= FLUID_DOMAIN_PARTICLE_SPRAY;
      fmd->domain->particle_type |= FLUID_DOMAIN_PARTICLE_FOAM;
      fmd->domain->particle_type |= FLUID_DOMAIN_PARTICLE_BUBBLE;

      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAY);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_FOAM);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_BUBBLE);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAYFOAM);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_SPRAYBUBBLE);
      rna_Fluid_parts_delete(bmain, ptr, PART_FLUID_FOAMBUBBLE);
    }
  }
  else {
    /* sanity check, should not occur */
    printf("ERROR: Unexpected combined export setting encountered!");
  }
}

static void rna_Fluid_cache_startframe_set(PointerRNA *ptr, int value)
{
  FluidDomainSettings *settings = static_cast<FluidDomainSettings *>(ptr->data);
  BKE_fluid_cache_startframe_set(settings, value);
}

static void rna_Fluid_cache_endframe_set(PointerRNA *ptr, int value)
{
  FluidDomainSettings *settings = static_cast<FluidDomainSettings *>(ptr->data);
  BKE_fluid_cache_endframe_set(settings, value);
}

static void rna_Fluid_cachetype_mesh_set(PointerRNA *ptr, int value)
{
  FluidDomainSettings *settings = static_cast<FluidDomainSettings *>(ptr->data);
  BKE_fluid_cachetype_mesh_set(settings, eFluidDomain_FileFormat(value));
}

static void rna_Fluid_cachetype_data_set(PointerRNA *ptr, int value)
{
  FluidDomainSettings *settings = static_cast<FluidDomainSettings *>(ptr->data);
  BKE_fluid_cachetype_data_set(settings, eFluidDomain_FileFormat(value));
}

static void rna_Fluid_cachetype_particle_set(PointerRNA *ptr, int value)
{
  FluidDomainSettings *settings = static_cast<FluidDomainSettings *>(ptr->data);
  BKE_fluid_cachetype_particle_set(settings, eFluidDomain_FileFormat(value));
}

static void rna_Fluid_cachetype_noise_set(PointerRNA *ptr, int value)
{
  FluidDomainSettings *settings = static_cast<FluidDomainSettings *>(ptr->data);
  BKE_fluid_cachetype_noise_set(settings, eFluidDomain_FileFormat(value));
}

static void rna_Fluid_cachetype_set(PointerRNA *ptr, int value)
{
  FluidDomainSettings *settings = static_cast<FluidDomainSettings *>(ptr->data);

  if (value != settings->cache_type) {
    settings->cache_type = eFluidDomain_CacheType(value);
    settings->cache_flag = {};
  }
}

static void rna_Fluid_guide_parent_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  FluidDomainSettings *fds = static_cast<FluidDomainSettings *>(ptr->data);
  Object *par = static_cast<Object *>(value.data);

  FluidModifierData *fmd_par = nullptr;

  if (par != nullptr) {
    fmd_par = reinterpret_cast<FluidModifierData *>(
        BKE_modifiers_findby_type(par, eModifierType_Fluid));
    if (fmd_par && fmd_par->domain) {
      fds->guide_parent = static_cast<Object *>(value.data);
      copy_v3_v3_int(fds->guide_res, fmd_par->domain->res);
    }
  }
  else {
    fds->guide_parent = nullptr;
  }
}

static const EnumPropertyItem *rna_Fluid_cachetype_mesh_itemf(bContext * /*C*/,
                                                              PointerRNA * /*ptr*/,
                                                              PropertyRNA * /*prop*/,
                                                              bool *r_free)
{
  EnumPropertyItem *item = nullptr;
  EnumPropertyItem tmp = {0, "", 0, "", ""};
  int totitem = 0;

  tmp.value = FLUID_DOMAIN_FILE_BIN_OBJECT;
  tmp.identifier = "BOBJECT";
  tmp.name = N_("Binary Object");
  tmp.description = N_("Binary object file format (.bobj.gz)");
  RNA_enum_item_add(&item, &totitem, &tmp);

  tmp.value = FLUID_DOMAIN_FILE_OBJECT;
  tmp.identifier = "OBJECT";
  tmp.name = N_("Object");
  tmp.description = N_("Object file format (.obj)");
  RNA_enum_item_add(&item, &totitem, &tmp);

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

static const EnumPropertyItem *rna_Fluid_cachetype_volume_itemf(bContext * /*C*/,
                                                                PointerRNA *ptr,
                                                                PropertyRNA * /*prop*/,
                                                                bool *r_free)
{
  EnumPropertyItem *item = nullptr;
  EnumPropertyItem tmp = {0, "", 0, "", ""};
  int totitem = 0;

  tmp.value = FLUID_DOMAIN_FILE_UNI;
  tmp.identifier = "UNI";
  tmp.name = N_("Uni Cache");
  tmp.description = N_("Uni file format (.uni)");
  RNA_enum_item_add(&item, &totitem, &tmp);

#  ifdef WITH_OPENVDB
  tmp.value = FLUID_DOMAIN_FILE_OPENVDB;
  tmp.identifier = "OPENVDB";
  tmp.name = N_("OpenVDB");
  tmp.description = N_("OpenVDB file format (.vdb)");
  RNA_enum_item_add(&item, &totitem, &tmp);
#  endif

  /* Support for deprecated `.raw` format. */
  FluidDomainSettings *fds = static_cast<FluidDomainSettings *>(ptr->data);
  if (fds->cache_data_format == FLUID_DOMAIN_FILE_RAW ||
      fds->cache_noise_format == FLUID_DOMAIN_FILE_RAW)
  {
    tmp.value = FLUID_DOMAIN_FILE_RAW;
    tmp.identifier = "RAW";
    tmp.name = N_("Raw Cache");
    tmp.description = N_("Raw file format (.raw)");
    RNA_enum_item_add(&item, &totitem, &tmp);
  }

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

static const EnumPropertyItem *rna_Fluid_cachetype_particle_itemf(bContext * /*C*/,
                                                                  PointerRNA * /*ptr*/,
                                                                  PropertyRNA * /*prop*/,
                                                                  bool *r_free)
{
  EnumPropertyItem *item = nullptr;
  EnumPropertyItem tmp = {0, "", 0, "", ""};
  int totitem = 0;

  tmp.value = FLUID_DOMAIN_FILE_UNI;
  tmp.identifier = "UNI";
  tmp.name = N_("Uni Cache");
  tmp.description = N_("Uni file format");
  RNA_enum_item_add(&item, &totitem, &tmp);

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

static void rna_Fluid_cache_directory_set(PointerRNA *ptr, const char *value)
{
  FluidDomainSettings *settings = static_cast<FluidDomainSettings *>(ptr->data);

  if (STREQ(settings->cache_directory, value)) {
    return;
  }

  STRNCPY(settings->cache_directory, value);

  /* TODO(sebbas): Read cache state in order to set cache bake flags and cache pause frames
   * correctly. */
  // settings->cache_flag = 0;
}

static const EnumPropertyItem *rna_Fluid_cobafield_itemf(bContext * /*C*/,
                                                         PointerRNA *ptr,
                                                         PropertyRNA * /*prop*/,
                                                         bool *r_free)
{
  FluidDomainSettings *settings = static_cast<FluidDomainSettings *>(ptr->data);

  EnumPropertyItem *item = nullptr;
  EnumPropertyItem tmp = {0, "", 0, "", ""};
  int totitem = 0;

  tmp.value = FLUID_DOMAIN_FIELD_FLAGS;
  tmp.identifier = "FLAGS";
  tmp.icon = 0;
  tmp.name = N_("Flags");
  tmp.description = N_("Flag grid of the fluid domain");
  RNA_enum_item_add(&item, &totitem, &tmp);

  tmp.value = FLUID_DOMAIN_FIELD_PRESSURE;
  tmp.identifier = "PRESSURE";
  tmp.icon = 0;
  tmp.name = N_("Pressure");
  tmp.description = N_("Pressure field of the fluid domain");
  RNA_enum_item_add(&item, &totitem, &tmp);

  tmp.value = FLUID_DOMAIN_FIELD_VELOCITY_X;
  tmp.identifier = "VELOCITY_X";
  tmp.icon = 0;
  tmp.name = N_("X Velocity");
  tmp.description = N_("X component of the velocity field");
  RNA_enum_item_add(&item, &totitem, &tmp);

  tmp.value = FLUID_DOMAIN_FIELD_VELOCITY_Y;
  tmp.identifier = "VELOCITY_Y";
  tmp.icon = 0;
  tmp.name = N_("Y Velocity");
  tmp.description = N_("Y component of the velocity field");
  RNA_enum_item_add(&item, &totitem, &tmp);

  tmp.value = FLUID_DOMAIN_FIELD_VELOCITY_Z;
  tmp.identifier = "VELOCITY_Z";
  tmp.icon = 0;
  tmp.name = N_("Z Velocity");
  tmp.description = N_("Z component of the velocity field");
  RNA_enum_item_add(&item, &totitem, &tmp);

  tmp.value = FLUID_DOMAIN_FIELD_FORCE_X;
  tmp.identifier = "FORCE_X";
  tmp.icon = 0;
  tmp.name = N_("X Force");
  tmp.description = N_("X component of the force field");
  RNA_enum_item_add(&item, &totitem, &tmp);

  tmp.value = FLUID_DOMAIN_FIELD_FORCE_Y;
  tmp.identifier = "FORCE_Y";
  tmp.icon = 0;
  tmp.name = N_("Y Force");
  tmp.description = N_("Y component of the force field");
  RNA_enum_item_add(&item, &totitem, &tmp);

  tmp.value = FLUID_DOMAIN_FIELD_FORCE_Z;
  tmp.identifier = "FORCE_Z";
  tmp.icon = 0;
  tmp.name = N_("Z Force");
  tmp.description = N_("Z component of the force field");
  RNA_enum_item_add(&item, &totitem, &tmp);

  if (settings->type == FLUID_DOMAIN_TYPE_GAS) {
    tmp.value = FLUID_DOMAIN_FIELD_COLOR_R;
    tmp.identifier = "COLOR_R";
    tmp.icon = 0;
    tmp.name = N_("Red");
    tmp.description = N_("Red component of the color field");
    RNA_enum_item_add(&item, &totitem, &tmp);

    tmp.value = FLUID_DOMAIN_FIELD_COLOR_G;
    tmp.identifier = "COLOR_G";
    tmp.icon = 0;
    tmp.name = N_("Green");
    tmp.description = N_("Green component of the color field");
    RNA_enum_item_add(&item, &totitem, &tmp);

    tmp.value = FLUID_DOMAIN_FIELD_COLOR_B;
    tmp.identifier = "COLOR_B";
    tmp.icon = 0;
    tmp.name = N_("Blue");
    tmp.description = N_("Blue component of the color field");
    RNA_enum_item_add(&item, &totitem, &tmp);

    tmp.value = FLUID_DOMAIN_FIELD_DENSITY;
    tmp.identifier = "DENSITY";
    tmp.icon = 0;
    tmp.name = N_("Density");
    tmp.description = N_("Quantity of soot in the fluid");
    RNA_enum_item_add(&item, &totitem, &tmp);

    tmp.value = FLUID_DOMAIN_FIELD_FLAME;
    tmp.identifier = "FLAME";
    tmp.icon = 0;
    tmp.name = N_("Flame");
    tmp.description = N_("Flame field");
    RNA_enum_item_add(&item, &totitem, &tmp);

    tmp.value = FLUID_DOMAIN_FIELD_FUEL;
    tmp.identifier = "FUEL";
    tmp.icon = 0;
    tmp.name = N_("Fuel");
    tmp.description = N_("Fuel field");
    RNA_enum_item_add(&item, &totitem, &tmp);

    tmp.value = FLUID_DOMAIN_FIELD_HEAT;
    tmp.identifier = "HEAT";
    tmp.icon = 0;
    tmp.name = N_("Heat");
    tmp.description = N_("Temperature of the fluid");
    RNA_enum_item_add(&item, &totitem, &tmp);
  }
  else if (settings->type == FLUID_DOMAIN_TYPE_LIQUID) {
    tmp.value = FLUID_DOMAIN_FIELD_PHI;
    tmp.identifier = "PHI";
    tmp.icon = 0;
    tmp.name = N_("Fluid Level Set");
    tmp.description = N_("Level set representation of the fluid");
    RNA_enum_item_add(&item, &totitem, &tmp);

    tmp.value = FLUID_DOMAIN_FIELD_PHI_IN;
    tmp.identifier = "PHI_IN";
    tmp.icon = 0;
    tmp.name = N_("Inflow Level Set");
    tmp.description = N_("Level set representation of the inflow");
    RNA_enum_item_add(&item, &totitem, &tmp);

    tmp.value = FLUID_DOMAIN_FIELD_PHI_OUT;
    tmp.identifier = "PHI_OUT";
    tmp.icon = 0;
    tmp.name = N_("Outflow Level Set");
    tmp.description = N_("Level set representation of the outflow");
    RNA_enum_item_add(&item, &totitem, &tmp);

    tmp.value = FLUID_DOMAIN_FIELD_PHI_OBSTACLE;
    tmp.identifier = "PHI_OBSTACLE";
    tmp.icon = 0;
    tmp.name = N_("Obstacle Level Set");
    tmp.description = N_("Level set representation of the obstacles");
    RNA_enum_item_add(&item, &totitem, &tmp);
  }

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

static const EnumPropertyItem *rna_Fluid_data_depth_itemf(bContext * /*C*/,
                                                          PointerRNA *ptr,
                                                          PropertyRNA * /*prop*/,
                                                          bool *r_free)
{
  FluidDomainSettings *settings = static_cast<FluidDomainSettings *>(ptr->data);

  EnumPropertyItem *item = nullptr;
  EnumPropertyItem tmp = {0, "", 0, "", ""};
  int totitem = 0;

  tmp.value = VDB_PRECISION_FULL_FLOAT;
  tmp.identifier = "32";
  tmp.icon = 0;
  tmp.name = N_("Full");
  tmp.description = N_("Use 32-bit floating-point numbers for all data");
  RNA_enum_item_add(&item, &totitem, &tmp);

  tmp.value = VDB_PRECISION_HALF_FLOAT;
  tmp.identifier = "16";
  tmp.icon = 0;
  tmp.name = N_("Half");
  tmp.description = N_("Use 16-bit floating-point numbers for all data");
  RNA_enum_item_add(&item, &totitem, &tmp);

  if (settings->type == FLUID_DOMAIN_TYPE_LIQUID) {
    tmp.value = VDB_PRECISION_MINI_FLOAT;
    tmp.identifier = "8";
    tmp.icon = 0;
    tmp.name = N_("Mini");
    tmp.description = N_("Use 8-bit floating-point numbers where possible, otherwise use 16-bit");
    RNA_enum_item_add(&item, &totitem, &tmp);
  }

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

static void rna_Fluid_domaintype_set(PointerRNA *ptr, int value)
{
  FluidDomainSettings *settings = static_cast<FluidDomainSettings *>(ptr->data);
  Object *ob = id_cast<Object *>(ptr->owner_id);
  BKE_fluid_domain_type_set(ob, settings, eFluidDomain_Type(value));
  BKE_fluid_fields_sanitize(settings);
}

static std::optional<std::string> rna_FluidDomainSettings_path(const PointerRNA *ptr)
{
  const FluidDomainSettings *settings = static_cast<FluidDomainSettings *>(ptr->data);
  const ModifierData *md = reinterpret_cast<ModifierData *>(settings->fmd);
  char name_esc[sizeof(md->name) * 2];

  BLI_str_escape(name_esc, md->name);
  return fmt::format("modifiers[\"{}\"].domain_settings", name_esc);
}

static std::optional<std::string> rna_FluidFlowSettings_path(const PointerRNA *ptr)
{
  const FluidFlowSettings *settings = static_cast<FluidFlowSettings *>(ptr->data);
  const ModifierData *md = reinterpret_cast<ModifierData *>(settings->fmd);
  char name_esc[sizeof(md->name) * 2];

  BLI_str_escape(name_esc, md->name);
  return fmt::format("modifiers[\"{}\"].flow_settings", name_esc);
}

static std::optional<std::string> rna_FluidEffectorSettings_path(const PointerRNA *ptr)
{
  const FluidEffectorSettings *settings = static_cast<FluidEffectorSettings *>(ptr->data);
  const ModifierData *md = reinterpret_cast<ModifierData *>(settings->fmd);
  char name_esc[sizeof(md->name) * 2];

  BLI_str_escape(name_esc, md->name);
  return fmt::format("modifiers[\"{}\"].effector_settings", name_esc);
}

/* -------------------------------------------------------------------- */
/** \name Grid Accessors
 * \{ */

#  ifdef WITH_FLUID

static int rna_FluidModifier_grid_get_length(const PointerRNA *ptr,
                                             int length[RNA_MAX_ARRAY_DIMENSION])
{
  const FluidDomainSettings *fds = (FluidDomainSettings *)ptr->data;
  float *density = nullptr;
  int size = 0;

  if (fds->flags & FLUID_DOMAIN_USE_NOISE && fds->fluid) {
    /* high resolution smoke */
    int res[3];

    manta_noise_get_res(fds->fluid, res);
    size = res[0] * res[1] * res[2];

    density = manta_noise_get_density(fds->fluid);
  }
  else if (fds->fluid) {
    /* regular resolution */
    size = fds->res[0] * fds->res[1] * fds->res[2];
    density = manta_smoke_get_density(fds->fluid);
  }

  length[0] = (density) ? size : 0;
  return length[0];
}

static int rna_FluidModifier_color_grid_get_length(const PointerRNA *ptr,
                                                   int length[RNA_MAX_ARRAY_DIMENSION])
{
  rna_FluidModifier_grid_get_length(ptr, length);

  length[0] *= 4;
  return length[0];
}

static int rna_FluidModifier_velocity_grid_get_length(const PointerRNA *ptr,
                                                      int length[RNA_MAX_ARRAY_DIMENSION])
{
  const FluidDomainSettings *fds = (FluidDomainSettings *)ptr->data;
  float *vx = nullptr;
  float *vy = nullptr;
  float *vz = nullptr;
  int size = 0;

  /* Velocity data is always low-resolution. */
  if (fds->fluid) {
    size = 3 * fds->res[0] * fds->res[1] * fds->res[2];
    vx = manta_get_velocity_x(fds->fluid);
    vy = manta_get_velocity_y(fds->fluid);
    vz = manta_get_velocity_z(fds->fluid);
  }

  length[0] = (vx && vy && vz) ? size : 0;
  return length[0];
}

static int rna_FluidModifier_heat_grid_get_length(const PointerRNA *ptr,
                                                  int length[RNA_MAX_ARRAY_DIMENSION])
{
  const FluidDomainSettings *fds = (FluidDomainSettings *)ptr->data;
  float *heat = nullptr;
  int size = 0;

  /* Heat data is always low-resolution. */
  if (fds->fluid) {
    size = fds->res[0] * fds->res[1] * fds->res[2];
    heat = manta_smoke_get_heat(fds->fluid);
  }

  length[0] = (heat) ? size : 0;
  return length[0];
}

static void rna_FluidModifier_density_grid_get(PointerRNA *ptr, float *values)
{
  FluidDomainSettings *fds = (FluidDomainSettings *)ptr->data;
  int length[RNA_MAX_ARRAY_DIMENSION];
  int size = rna_FluidModifier_grid_get_length(ptr, length);
  float *density;

  if (size == 0) {
    return;
  }

  BLI_rw_mutex_lock(static_cast<ThreadRWMutex *>(fds->fluid_mutex), THREAD_LOCK_READ);

  if (fds->flags & FLUID_DOMAIN_USE_NOISE && fds->fluid) {
    density = manta_noise_get_density(fds->fluid);
  }
  else {
    density = manta_smoke_get_density(fds->fluid);
  }

  memcpy(values, density, size * sizeof(float));

  BLI_rw_mutex_unlock(static_cast<ThreadRWMutex *>(fds->fluid_mutex));
}

static void rna_FluidModifier_velocity_grid_get(PointerRNA *ptr, float *values)
{
  FluidDomainSettings *fds = (FluidDomainSettings *)ptr->data;
  int length[RNA_MAX_ARRAY_DIMENSION];
  int size = rna_FluidModifier_velocity_grid_get_length(ptr, length);
  float *vx, *vy, *vz;
  int i;

  if (size == 0) {
    return;
  }

  BLI_rw_mutex_lock(static_cast<ThreadRWMutex *>(fds->fluid_mutex), THREAD_LOCK_READ);

  vx = manta_get_velocity_x(fds->fluid);
  vy = manta_get_velocity_y(fds->fluid);
  vz = manta_get_velocity_z(fds->fluid);

  for (i = 0; i < size; i += 3) {
    *(values++) = *(vx++);
    *(values++) = *(vy++);
    *(values++) = *(vz++);
  }

  BLI_rw_mutex_unlock(static_cast<ThreadRWMutex *>(fds->fluid_mutex));
}

static void rna_FluidModifier_color_grid_get(PointerRNA *ptr, float *values)
{
  FluidDomainSettings *fds = (FluidDomainSettings *)ptr->data;
  int length[RNA_MAX_ARRAY_DIMENSION];
  int size = rna_FluidModifier_grid_get_length(ptr, length);

  if (size == 0) {
    return;
  }

  BLI_rw_mutex_lock(static_cast<ThreadRWMutex *>(fds->fluid_mutex), THREAD_LOCK_READ);

  if (!fds->fluid) {
    memset(values, 0, size * sizeof(float));
  }
  else {
    if (fds->flags & FLUID_DOMAIN_USE_NOISE) {
      if (manta_noise_has_colors(fds->fluid)) {
        manta_noise_get_rgba(fds->fluid, values, 0);
      }
      else {
        manta_noise_get_rgba_fixed_color(fds->fluid, fds->active_color, values, 0);
      }
    }
    else {
      if (manta_smoke_has_colors(fds->fluid)) {
        manta_smoke_get_rgba(fds->fluid, values, 0);
      }
      else {
        manta_smoke_get_rgba_fixed_color(fds->fluid, fds->active_color, values, 0);
      }
    }
  }

  BLI_rw_mutex_unlock(static_cast<ThreadRWMutex *>(fds->fluid_mutex));
}

static void rna_FluidModifier_flame_grid_get(PointerRNA *ptr, float *values)
{
  FluidDomainSettings *fds = (FluidDomainSettings *)ptr->data;
  int length[RNA_MAX_ARRAY_DIMENSION];
  int size = rna_FluidModifier_grid_get_length(ptr, length);
  float *flame;

  if (size == 0) {
    return;
  }

  BLI_rw_mutex_lock(static_cast<ThreadRWMutex *>(fds->fluid_mutex), THREAD_LOCK_READ);

  if (fds->flags & FLUID_DOMAIN_USE_NOISE && fds->fluid) {
    flame = manta_noise_get_flame(fds->fluid);
  }
  else {
    flame = manta_smoke_get_flame(fds->fluid);
  }

  if (flame) {
    memcpy(values, flame, size * sizeof(float));
  }
  else {
    memset(values, 0, size * sizeof(float));
  }

  BLI_rw_mutex_unlock(static_cast<ThreadRWMutex *>(fds->fluid_mutex));
}

static void rna_FluidModifier_heat_grid_get(PointerRNA *ptr, float *values)
{
  FluidDomainSettings *fds = (FluidDomainSettings *)ptr->data;
  int length[RNA_MAX_ARRAY_DIMENSION];
  int size = rna_FluidModifier_heat_grid_get_length(ptr, length);
  float *heat;

  if (size == 0) {
    return;
  }

  BLI_rw_mutex_lock(static_cast<ThreadRWMutex *>(fds->fluid_mutex), THREAD_LOCK_READ);

  heat = manta_smoke_get_heat(fds->fluid);

  if (heat != nullptr) {
    /* scale heat values from -2.0-2.0 to -1.0-1.0. */
    for (int i = 0; i < size; i++) {
      values[i] = heat[i] * 0.5f;
    }
  }
  else {
    memset(values, 0, size * sizeof(float));
  }

  BLI_rw_mutex_unlock(static_cast<ThreadRWMutex *>(fds->fluid_mutex));
}

static void rna_FluidModifier_temperature_grid_get(PointerRNA *ptr, float *values)
{
  FluidDomainSettings *fds = (FluidDomainSettings *)ptr->data;
  int length[RNA_MAX_ARRAY_DIMENSION];
  int size = rna_FluidModifier_grid_get_length(ptr, length);
  float *flame;

  if (size == 0) {
    return;
  }

  BLI_rw_mutex_lock(static_cast<ThreadRWMutex *>(fds->fluid_mutex), THREAD_LOCK_READ);

  if (fds->flags & FLUID_DOMAIN_USE_NOISE && fds->fluid) {
    flame = manta_noise_get_flame(fds->fluid);
  }
  else {
    flame = manta_smoke_get_flame(fds->fluid);
  }

  if (flame) {
    /* Output is such that 0..1 maps to 0..1000K */
    float offset = fds->flame_ignition;
    float scale = fds->flame_max_temp - fds->flame_ignition;

    for (int i = 0; i < size; i++) {
      values[i] = (flame[i] > 0.01f) ? offset + flame[i] * scale : 0.0f;
    }
  }
  else {
    memset(values, 0, size * sizeof(float));
  }

  BLI_rw_mutex_unlock(static_cast<ThreadRWMutex *>(fds->fluid_mutex));
}
#  endif /* WITH_FLUID */

/** \} */

static void rna_FluidFlow_density_vgroup_get(PointerRNA *ptr, char *value)
{
  FluidFlowSettings *flow = static_cast<FluidFlowSettings *>(ptr->data);
  rna_object_vgroup_name_index_get(ptr, value, flow->vgroup_density);
}

static int rna_FluidFlow_density_vgroup_length(PointerRNA *ptr)
{
  FluidFlowSettings *flow = static_cast<FluidFlowSettings *>(ptr->data);
  return rna_object_vgroup_name_index_length(ptr, flow->vgroup_density);
}

static void rna_FluidFlow_density_vgroup_set(PointerRNA *ptr, const char *value)
{
  FluidFlowSettings *flow = static_cast<FluidFlowSettings *>(ptr->data);
  rna_object_vgroup_name_index_set(ptr, value, &flow->vgroup_density);
}

static void rna_FluidFlow_uvlayer_set(PointerRNA *ptr, const char *value)
{
  FluidFlowSettings *flow = static_cast<FluidFlowSettings *>(ptr->data);
  rna_object_uvlayer_name_set(ptr, value, flow->uvlayer_name);
}

static void rna_Fluid_use_color_ramp_set(PointerRNA *ptr, bool value)
{
  FluidDomainSettings *fds = static_cast<FluidDomainSettings *>(ptr->data);

  fds->use_coba = value;

  if (value && fds->coba == nullptr) {
    fds->coba = BKE_colorband_add(false);
  }
}

static void rna_Fluid_flowsource_set(PointerRNA *ptr, int value)
{
  FluidFlowSettings *settings = static_cast<FluidFlowSettings *>(ptr->data);

  if (value != settings->source) {
    settings->source = eFluidFlow_Source(value);
  }
}

static const EnumPropertyItem *rna_Fluid_flowsource_itemf(bContext * /*C*/,
                                                          PointerRNA *ptr,
                                                          PropertyRNA * /*prop*/,
                                                          bool *r_free)
{
  FluidFlowSettings *settings = static_cast<FluidFlowSettings *>(ptr->data);

  EnumPropertyItem *item = nullptr;
  EnumPropertyItem tmp = {0, "", 0, "", ""};
  int totitem = 0;

  tmp.value = FLUID_FLOW_SOURCE_MESH;
  tmp.identifier = "MESH";
  tmp.icon = ICON_META_CUBE;
  tmp.name = N_("Mesh");
  tmp.description = N_("Emit fluid from mesh surface or volume");
  RNA_enum_item_add(&item, &totitem, &tmp);

  if (settings->type != FLUID_FLOW_TYPE_LIQUID) {
    tmp.value = FLUID_FLOW_SOURCE_PARTICLES;
    tmp.identifier = "PARTICLES";
    tmp.icon = ICON_PARTICLES;
    tmp.name = N_("Particle System");
    tmp.description = N_("Emit smoke from particles");
    RNA_enum_item_add(&item, &totitem, &tmp);
  }

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

static void rna_Fluid_flowtype_set(PointerRNA *ptr, int value)
{
  FluidFlowSettings *settings = static_cast<FluidFlowSettings *>(ptr->data);

  if (value != settings->type) {
    eFluidFlow_Type prev_value = settings->type;
    settings->type = eFluidFlow_Type(value);

    /* Force flow source to mesh for liquids.
     * Also use different surface emission. Liquids should by default not emit around surface. */
    if (value == FLUID_FLOW_TYPE_LIQUID) {
      rna_Fluid_flowsource_set(ptr, FLUID_FLOW_SOURCE_MESH);
      settings->surface_distance = 0.0f;
    }
    /* Use some surface emission when switching to a gas emitter. Gases should by default emit a
     * bit around surface. */
    if (prev_value == FLUID_FLOW_TYPE_LIQUID) {
      settings->surface_distance = 1.0f;
    }
  }
}

}  // namespace blender

#else

namespace blender {

static void rna_def_fluid_domain_settings(BlenderRNA *brna)
{
  rna::StructBuilder srna;

  static const EnumPropertyItem domain_types[] = {
      {FLUID_DOMAIN_TYPE_GAS, "GAS", 0, "Gas", "Create domain for gases"},
      {FLUID_DOMAIN_TYPE_LIQUID, "LIQUID", 0, "Liquid", "Create domain for liquids"},
      {0, nullptr, 0, nullptr, nullptr}};

  static const EnumPropertyItem prop_compression_items[] = {
      {VDB_COMPRESSION_ZIP, "ZIP", 0, "Zip", "Effective but slow compression"},
#  ifdef WITH_OPENVDB_BLOSC
      {VDB_COMPRESSION_BLOSC,
       "BLOSC",
       0,
       "Blosc",
       "Multithreaded compression, similar in size and quality as 'Zip'"},
#  endif
      {VDB_COMPRESSION_NONE, "NONE", 0, "None", "Do not use any compression"},
      {0, nullptr, 0, nullptr, nullptr}};

  static const EnumPropertyItem smoke_highres_sampling_items[] = {
      {SM_HRES_FULLSAMPLE, "FULLSAMPLE", 0, "Full Sample", ""},
      {SM_HRES_LINEAR, "LINEAR", 0, "Linear", ""},
      {SM_HRES_NEAREST, "NEAREST", 0, "Nearest", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem cache_types[] = {
      {FLUID_DOMAIN_CACHE_REPLAY, "REPLAY", 0, "Replay", "Use the timeline to bake the scene"},
      {FLUID_DOMAIN_CACHE_MODULAR,
       "MODULAR",
       0,
       "Modular",
       "Bake every stage of the simulation separately"},
      {FLUID_DOMAIN_CACHE_ALL, "ALL", 0, "All", "Bake all simulation settings at once"},
      {0, nullptr, 0, nullptr, nullptr}};

  /* OpenVDB data depth - generated dynamically based on domain type. */
  static const EnumPropertyItem fluid_data_depth_items[] = {
      {0, "NONE", 0, "", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem fluid_mesh_quality_items[] = {
      {FLUID_DOMAIN_MESH_IMPROVED,
       "IMPROVED",
       0,
       "Final",
       "Use improved particle level set (slower but more precise and with mesh smoothening "
       "options)"},
      {FLUID_DOMAIN_MESH_UNION,
       "UNION",
       0,
       "Preview",
       "Use union particle level set (faster but lower quality)"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem fluid_guide_source_items[] = {
      {FLUID_DOMAIN_GUIDE_SRC_DOMAIN,
       "DOMAIN",
       0,
       "Domain",
       "Use a fluid domain for guiding (domain needs to be baked already so that velocities can "
       "be extracted). Guiding domain can be of any type (i.e. gas or liquid)."},
      {FLUID_DOMAIN_GUIDE_SRC_EFFECTOR,
       "EFFECTOR",
       0,
       "Effector",
       "Use guiding (effector) objects to create fluid guiding (guiding objects should be "
       "animated and baked once set up completely)"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* Cache type - generated dynamically based on domain type. */
  static const EnumPropertyItem cache_file_type_items[] = {
      {FLUID_DOMAIN_FILE_UNI, "UNI", 0, "Uni Cache", "Uni file format (.uni)"},
      {FLUID_DOMAIN_FILE_OPENVDB, "OPENVDB", 0, "OpenVDB", "OpenVDB file format (.vdb)"},
      {FLUID_DOMAIN_FILE_RAW, "RAW", 0, "Raw Cache", "Raw file format (.raw)"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem interp_method_item[] = {
      {FLUID_DISPLAY_INTERP_LINEAR, "LINEAR", 0, "Linear", "Good smoothness and speed"},
      {FLUID_DISPLAY_INTERP_CUBIC,
       "CUBIC",
       0,
       "Cubic",
       "Smoothed high quality interpolation, but slower"},
      {FLUID_DISPLAY_INTERP_CLOSEST, "CLOSEST", 0, "Closest", "No interpolation"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem axis_slice_position_items[] = {
      {SLICE_AXIS_AUTO,
       "AUTO",
       0,
       "Auto",
       "Adjust slice direction according to the view direction"},
      {SLICE_AXIS_X, "X", 0, "X", "Slice along the X axis"},
      {SLICE_AXIS_Y, "Y", 0, "Y", "Slice along the Y axis"},
      {SLICE_AXIS_Z, "Z", 0, "Z", "Slice along the Z axis"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem vector_draw_items[] = {
      {VECTOR_DRAW_NEEDLE, "NEEDLE", 0, "Needle", "Display vectors as needles"},
      {VECTOR_DRAW_STREAMLINE, "STREAMLINE", 0, "Streamlines", "Display vectors as streamlines"},
      {VECTOR_DRAW_MAC, "MAC", 0, "MAC Grid", "Display vector field as MAC grid"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem vector_field_items[] = {
      {FLUID_DOMAIN_VECTOR_FIELD_VELOCITY,
       "FLUID_VELOCITY",
       0,
       "Fluid Velocity",
       "Velocity field of the fluid domain"},
      {FLUID_DOMAIN_VECTOR_FIELD_GUIDE_VELOCITY,
       "GUIDE_VELOCITY",
       0,
       "Guide Velocity",
       "Guide velocity field of the fluid domain"},
      {FLUID_DOMAIN_VECTOR_FIELD_FORCE, "FORCE", 0, "Force", "Force field of the fluid domain"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem gridlines_color_field_items[] = {
      {FLUID_GRIDLINE_COLOR_TYPE_NONE, "NONE", 0, "None", "None"},
      {FLUID_GRIDLINE_COLOR_TYPE_FLAGS, "FLAGS", 0, "Flags", "Flag grid of the fluid domain"},
      {FLUID_GRIDLINE_COLOR_TYPE_RANGE,
       "RANGE",
       0,
       "Highlight Range",
       "Highlight the voxels with values of the color mapped field within the range"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem gridlines_cell_filter_items[] = {
      {FLUID_CELL_TYPE_NONE, "NONE", 0, "None", "Highlight the cells regardless of their type"},
      {FLUID_CELL_TYPE_FLUID, "FLUID", 0, "Fluid", "Highlight only the cells of type Fluid"},
      {FLUID_CELL_TYPE_OBSTACLE,
       "OBSTACLE",
       0,
       "Obstacle",
       "Highlight only the cells of type Obstacle"},
      {FLUID_CELL_TYPE_EMPTY, "EMPTY", 0, "Empty", "Highlight only the cells of type Empty"},
      {FLUID_CELL_TYPE_INFLOW, "INFLOW", 0, "Inflow", "Highlight only the cells of type Inflow"},
      {FLUID_CELL_TYPE_OUTFLOW,
       "OUTFLOW",
       0,
       "Outflow",
       "Highlight only the cells of type Outflow"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem sndparticle_boundary_items[] = {
      {SNDPARTICLE_BOUNDARY_DELETE,
       "DELETE",
       0,
       "Delete",
       "Delete secondary particles that are inside obstacles or left the domain"},
      {SNDPARTICLE_BOUNDARY_PUSHOUT,
       "PUSHOUT",
       0,
       "Push Out",
       "Push secondary particles that left the domain back into the domain"},
      {0, nullptr, 0, nullptr, nullptr}};

  static const EnumPropertyItem sndparticle_combined_export_items[] = {
      {SNDPARTICLE_COMBINED_EXPORT_OFF,
       "OFF",
       0,
       "Off",
       "Create a separate particle system for every secondary particle type"},
      {SNDPARTICLE_COMBINED_EXPORT_SPRAY_FOAM,
       "SPRAY_FOAM",
       0,
       "Spray + Foam",
       "Spray and foam particles are saved in the same particle system"},
      {SNDPARTICLE_COMBINED_EXPORT_SPRAY_BUBBLE,
       "SPRAY_BUBBLES",
       0,
       "Spray + Bubbles",
       "Spray and bubble particles are saved in the same particle system"},
      {SNDPARTICLE_COMBINED_EXPORT_FOAM_BUBBLE,
       "FOAM_BUBBLES",
       0,
       "Foam + Bubbles",
       "Foam and bubbles particles are saved in the same particle system"},
      {SNDPARTICLE_COMBINED_EXPORT_SPRAY_FOAM_BUBBLE,
       "SPRAY_FOAM_BUBBLES",
       0,
       "Spray + Foam + Bubbles",
       "Create one particle system that contains all three secondary particle types"},
      {0, nullptr, 0, nullptr, nullptr}};

  static const EnumPropertyItem simulation_methods[] = {
      {FLUID_DOMAIN_METHOD_FLIP,
       "FLIP",
       0,
       "FLIP",
       "Use FLIP as the simulation method (more splashy behavior)"},
      {FLUID_DOMAIN_METHOD_APIC,
       "APIC",
       0,
       "APIC",
       "Use APIC as the simulation method (more energetic and stable behavior)"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna = rna::add_struct(brna, "FluidDomainSettings");
  srna.label("Domain Settings")
      .description("Fluid domain settings")
      .sdna("FluidDomainSettings")
      .path_func("rna_FluidDomainSettings_path");

  srna.add_pointer("effector_weights")
      .struct_type("EffectorWeights")
      .editable(false)
      .overridable_library()
      .label("Effector Weights");

  /* object collections */

  srna.add_pointer("effector_group")
      .sdna("effector_group")
      .struct_type("Collection")
      .editable()
      .label("Effector Collection")
      .description("Limit effectors to this collection")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_reset_dependency");

  srna.add_pointer("fluid_group")
      .sdna("fluid_group")
      .struct_type("Collection")
      .editable()
      .label("Fluid Collection")
      .description("Limit fluid objects to this collection")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_reset_dependency");

  srna.add_pointer("force_collection")
      .sdna("force_group")
      .struct_type("Collection")
      .editable()
      .label("Force Collection")
      .description("Limit forces to this collection")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_reset_dependency");

  /* grid access */

#  ifdef WITH_FLUID
  srna.add_float_array("density_grid", 32)
      .editable(false)
      .dynamic("rna_FluidModifier_grid_get_length")
      .funcs("rna_FluidModifier_density_grid_get")
      .label("Density Grid")
      .description("Smoke density grid");

  srna.add_float_array("velocity_grid", 32)
      .editable(false)
      .dynamic("rna_FluidModifier_velocity_grid_get_length")
      .funcs("rna_FluidModifier_velocity_grid_get")
      .label("Velocity Grid")
      .description("Smoke velocity grid");

  srna.add_float_array("flame_grid", 32)
      .editable(false)
      .dynamic("rna_FluidModifier_grid_get_length")
      .funcs("rna_FluidModifier_flame_grid_get")
      .label("Flame Grid")
      .description("Smoke flame grid");

  srna.add_float_array("color_grid", 32)
      .editable(false)
      .dynamic("rna_FluidModifier_color_grid_get_length")
      .funcs("rna_FluidModifier_color_grid_get")
      .label("Color Grid")
      .description("Smoke color grid");

  srna.add_float_array("heat_grid", 32)
      .editable(false)
      .dynamic("rna_FluidModifier_heat_grid_get_length")
      .funcs("rna_FluidModifier_heat_grid_get")
      .label("Heat Grid")
      .description("Smoke heat grid");

  srna.add_float_array("temperature_grid", 32)
      .editable(false)
      .dynamic("rna_FluidModifier_grid_get_length")
      .funcs("rna_FluidModifier_temperature_grid_get")
      .label("Temperature Grid")
      .description("Smoke temperature grid, range 0 to 1 represents 0 to 1000K");
#  endif /* WITH_FLUID */

  /* domain object data */

  /* Can change each frame when using adaptive domain. */
  srna.add_float_array("start_point", 3, PROP_XYZ)
      .sdna("p0")
      .editable(false)
      .label("p0")
      .description("Start point");

  /* Can change each frame when using adaptive domain. */
  srna.add_float_array("cell_size", 3, PROP_XYZ)
      .editable(false)
      .label("cell_size")
      .description("Cell Size");

  /* Can change each frame when using adaptive domain. */
  srna.add_int_array("domain_resolution", 3, PROP_XYZ)
      .sdna("res")
      .editable(false)
      .label("res")
      .description("Smoke Grid Resolution");

  /* adaptive domain options */

  srna.add_int("additional_res")
      .sdna("adapt_res")
      .range(0, 512)
      .label("Additional")
      .description("Maximum number of additional cells")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_int("adapt_margin")
      .sdna("adapt_margin")
      .range(2, 24)
      .label("Margin")
      .description("Margin added around fluid to minimize boundary interference")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("adapt_threshold")
      .range(0.0, 1.0)
      .step(0.002)
      .precision(6)
      .label("Threshold")
      .description(
          "Minimum amount of fluid grid values (smoke density, fuel and heat) a "
          "cell can contain, before it is considered empty")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_bool("use_adaptive_domain")
      .sdna("flags", FLUID_DOMAIN_USE_ADAPTIVE_DOMAIN)
      .label("Adaptive Domain")
      .description("Adapt simulation resolution and size to fluid")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_domain_data_reset");

  /* fluid domain options */

  srna.add_int("resolution_max")
      .sdna("maxres")
      .range(6, 10000)
      .soft_range(24, 10000)
      .step(2)
      .label("Maximum Resolution")
      .description(
          "Resolution used for the fluid domain. Value corresponds to the longest domain side "
          "(resolution for other domain sides is calculated automatically).")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_domain_data_reset");

  srna.add_bool("use_collision_border_front")
      .sdna("border_collisions", FLUID_DOMAIN_BORDER_FRONT)
      .label("Front")
      .description("Enable collisions with front domain border")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_bool("use_collision_border_back")
      .sdna("border_collisions", FLUID_DOMAIN_BORDER_BACK)
      .label("Back")
      .description("Enable collisions with back domain border")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_bool("use_collision_border_right")
      .sdna("border_collisions", FLUID_DOMAIN_BORDER_RIGHT)
      .label("Right")
      .description("Enable collisions with right domain border")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_bool("use_collision_border_left")
      .sdna("border_collisions", FLUID_DOMAIN_BORDER_LEFT)
      .label("Left")
      .description("Enable collisions with left domain border")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_bool("use_collision_border_top")
      .sdna("border_collisions", FLUID_DOMAIN_BORDER_TOP)
      .label("Top")
      .description("Enable collisions with top domain border")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_bool("use_collision_border_bottom")
      .sdna("border_collisions", FLUID_DOMAIN_BORDER_BOTTOM)
      .label("Bottom")
      .description("Enable collisions with bottom domain border")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float_array("gravity", 3, PROP_ACCELERATION)
      .sdna("gravity")
      .range(-1000.1, 1000.1)
      .label("Gravity")
      .description("Gravity in X, Y and Z direction")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_enum("domain_type")
      .sdna("type")
      .items(domain_types)
      .funcs(nullptr, "rna_Fluid_domaintype_set")
      .label("Domain Type")
      .description("Change domain type of the simulation")
      .animatable(false)
      .update(NC_OBJECT | ND_DRAW, "rna_Fluid_flip_parts_update");

  srna.add_bool("delete_in_obstacle")
      .sdna("flags", FLUID_DOMAIN_DELETE_IN_OBSTACLE)
      .label("Clear In Obstacle")
      .description("Delete fluid inside obstacles")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  /* smoke domain options */

  srna.add_float("alpha")
      .sdna("alpha")
      .range(-5.0, 5.0)
      .step(0.02)
      .precision(5)
      .label("Buoyancy Density")
      .description(
          "Buoyant force based on smoke density (higher value results in faster rising smoke)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("beta")
      .sdna("beta")
      .range(-5.0, 5.0)
      .step(0.02)
      .precision(5)
      .label("Buoyancy Heat")
      .description(
          "Buoyant force based on smoke heat (higher value results in faster rising smoke)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_int("dissolve_speed")
      .sdna("diss_speed")
      .range(1.0, 10000.0)
      .label("Dissolve Speed")
      .description(
          "Determine how quickly the smoke dissolves (lower value makes smoke disappear faster)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("vorticity")
      .sdna("vorticity")
      .range(0.0, 4.0)
      .label("Vorticity")
      .description("Amount of turbulence and rotation in smoke")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_enum("highres_sampling")
      .items(smoke_highres_sampling_items)
      .label("Emitter")
      .description("Method for sampling the high resolution flow")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_bool("use_dissolve_smoke")
      .sdna("flags", FLUID_DOMAIN_USE_DISSOLVE)
      .label("Dissolve Smoke")
      .description("Let smoke disappear over time")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_bool("use_dissolve_smoke_log")
      .sdna("flags", FLUID_DOMAIN_USE_DISSOLVE_LOG)
      .label("Logarithmic Dissolve")
      .description(
          "Dissolve smoke in a logarithmic fashion. Dissolves quickly at first, but lingers "
          "longer.")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  /* flame options */

  srna.add_float("burning_rate")
      .range(0.01, 4.0)
      .soft_range(0.01, 2.0)
      .step(1.0)
      .precision(5)
      .label("Speed")
      .description("Speed of the burning reaction (higher value results in smaller flames)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("flame_smoke")
      .range(0.0, 8.0)
      .soft_range(0.0, 4.0)
      .step(1.0)
      .precision(5)
      .label("Smoke")
      .description("Amount of smoke created by burning fuel")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("flame_vorticity")
      .range(0.0, 2.0)
      .soft_range(0.0, 1.0)
      .step(1.0)
      .precision(5)
      .label("Vorticity")
      .description("Additional vorticity for the flames")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("flame_ignition")
      .range(0.5, 5.0)
      .soft_range(0.5, 2.5)
      .step(1.0)
      .precision(5)
      .label("Minimum")
      .description(
          "Minimum temperature of the flames (higher value results in faster rising flames)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("flame_max_temp")
      .range(1.0, 10.0)
      .soft_range(1.0, 5.0)
      .step(1.0)
      .precision(5)
      .label("Maximum")
      .description(
          "Maximum temperature of the flames (higher value results in faster rising flames)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float_array("flame_smoke_color", 3, PROP_COLOR_GAMMA)
      .label("Smoke Color")
      .description("Color of smoke emitted from burning fuel")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  /* noise options */

  srna.add_float("noise_strength")
      .sdna("noise_strength")
      .range(0.0, 10.0)
      .step(1)
      .precision(2)
      .label("Strength")
      .description("Strength of noise")
      .translation_context(BLT_I18NCONTEXT_AMOUNT)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_noisecache_reset");

  srna.add_float("noise_pos_scale")
      .sdna("noise_pos_scale")
      .range(0.0001, 10.0)
      .label("Scale")
      .description("Scale of noise (higher value results in larger vortices)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_noisecache_reset");

  srna.add_float("noise_time_anim")
      .sdna("noise_time_anim")
      .range(0.0001, 10.0)
      .label("Time")
      .description("Animation time of noise")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_noisecache_reset");

  srna.add_int("noise_scale")
      .sdna("noise_scale")
      .range(1, 100)
      .soft_range(1, 10)
      .label("Noise Scale")
      .description(
          "The noise simulation is scaled up by this factor (compared to the "
          "base resolution of the domain)")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_domain_noise_reset");

  srna.add_bool("use_noise")
      .sdna("flags", FLUID_DOMAIN_USE_NOISE)
      .label("Use Noise")
      .description("Enable fluid noise (using amplification)")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_update");

  /* liquid domain options */

  srna.add_enum("simulation_method")
      .sdna("simulation_method")
      .items(simulation_methods)
      .label("Simulation Method")
      .description("Change the underlying simulation method")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_domain_data_reset");

  srna.add_float("flip_ratio")
      .range(0.0, 1.0)
      .label("FLIP Ratio")
      .description(
          "PIC/FLIP Ratio. A value of 1.0 will result in a completely FLIP based simulation. Use "
          "a "
          "lower value for simulations which should produce smaller splashes.")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("particle_randomness")
      .range(0.0, 10.0)
      .label("Randomness")
      .description("Randomness factor for particle sampling")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_int("particle_number")
      .range(1, 5)
      .label("Number")
      .description("Particle number factor (higher value results in more particles)")
      .translation_context(BLT_I18NCONTEXT_AMOUNT)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_int("particle_min")
      .sdna("particle_minimum")
      .range(0, 1000)
      .label("Minimum")
      .description(
          "Minimum number of particles per cell (ensures that each cell has at "
          "least this amount of particles)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_int("particle_max")
      .sdna("particle_maximum")
      .range(0, 1000)
      .label("Maximum")
      .description(
          "Maximum number of particles per cell (ensures that each cell has at "
          "most this amount of particles)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("particle_radius")
      .range(0.0, 10.0)
      .label("Radius")
      .description(
          "Particle radius factor. Increase this value if the simulation appears "
          "to leak volume, decrease it if the simulation seems to gain volume.")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("particle_band_width")
      .range(0.0, 1000.0)
      .label("Width")
      .description(
          "Particle (narrow) band width (higher value results in thicker band and more particles)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_bool("use_flip_particles")
      .sdna("particle_type", FLUID_DOMAIN_PARTICLE_FLIP)
      .label("FLIP")
      .description("Create liquid particle system")
      .animatable(false)
      .update(NC_OBJECT | ND_DRAW, "rna_Fluid_flip_parts_update");

  srna.add_bool("use_fractions")
      .sdna("flags", FLUID_DOMAIN_USE_FRACTIONS)
      .label("Fractional Obstacles")
      .description("Fractional obstacles improve and smoothen the fluid-obstacle boundary")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("fractions_threshold")
      .range(0.001, 1.0)
      .soft_range(0.01, 1.0)
      .step(0.05)
      .precision(-1)
      .label("Obstacle Threshold")
      .description(
          "Determines how much fluid is allowed in an obstacle cell "
          "(higher values will tag a boundary cell as an obstacle easier "
          "and reduce the boundary smoothening effect)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("fractions_distance")
      .range(-5.0, 5.0)
      .soft_range(0.01, 5.0)
      .step(0.1)
      .precision(-1)
      .label("Obstacle Distance")
      .description(
          "Determines how far apart fluid and obstacle are (higher values will "
          "result in fluid being further away from obstacles, smaller values "
          "will let fluid move towards the inside of obstacles)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_int("sys_particle_maximum")
      .sdna("sys_particle_maximum")
      .range(0, INT_MAX)
      .label("System Maximum")
      .description("Maximum number of fluid particles that are allowed in this simulation")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  /* Viscosity options. */

  srna.add_bool("use_viscosity")
      .sdna("flags", FLUID_DOMAIN_USE_VISCOSITY)
      .label("Use Viscosity")
      .description("Simulate fluids with high viscosity using a special solver")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("viscosity_value")
      .range(0.0, 10.0)
      .soft_range(0.0, 5.0)
      .step(1.0)
      .label("Strength")
      .description(
          "Viscosity of liquid (higher values result in more viscous fluids, a "
          "value of 0 will still apply some viscosity)")
      .translation_context(BLT_I18NCONTEXT_AMOUNT)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  /* Diffusion options. */

  srna.add_bool("use_diffusion")
      .sdna("flags", FLUID_DOMAIN_USE_DIFFUSION)
      .label("Use Diffusion")
      .description("Enable fluid diffusion settings (e.g. viscosity, surface tension)")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("surface_tension")
      .range(0.0, 100.0)
      .label("Tension")
      .description(
          "Surface tension of liquid (higher value results in greater hydrophobic behavior)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("viscosity_base")
      .sdna("viscosity_base")
      .range(0, 10)
      .label("Viscosity Base")
      .description(
          "Viscosity setting: value that is multiplied by 10 to the power of (exponent*-1)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_int("viscosity_exponent")
      .sdna("viscosity_exponent")
      .range(0, 10)
      .label("Viscosity Exponent")
      .description(
          "Negative exponent for the viscosity value (to simplify entering small values "
          "e.g. 5*10^-6)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  /* Mesh options. */

  srna.add_float("mesh_concave_upper")
      .range(0.0, 10.0)
      .label("Upper Concavity")
      .description(
          "Upper mesh concavity bound (high values tend to smoothen and fill out concave regions)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_meshcache_reset");

  srna.add_float("mesh_concave_lower")
      .range(0.0, 10.0)
      .label("Lower Concavity")
      .description(
          "Lower mesh concavity bound (high values tend to smoothen and fill out concave regions)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_meshcache_reset");

  srna.add_int("mesh_smoothen_pos")
      .range(0, 100)
      .label("Smoothen Pos")
      .description("Positive mesh smoothening")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_meshcache_reset");

  srna.add_int("mesh_smoothen_neg")
      .range(0, 100)
      .label("Smoothen Neg")
      .description("Negative mesh smoothening")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_meshcache_reset");

  srna.add_int("mesh_scale")
      .sdna("mesh_scale")
      .range(1, 100)
      .soft_range(1, 10)
      .label("Mesh scale")
      .description(
          "The mesh simulation is scaled up by this factor (compared to the base "
          "resolution of the domain). For best meshing, it is recommended to "
          "adjust the mesh particle radius alongside this value.")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_domain_mesh_reset");

  srna.add_enum("mesh_generator")
      .sdna("mesh_generator")
      .items(fluid_mesh_quality_items)
      .label("Mesh generator")
      .description("Which particle level set generator to use")
      .update(NC_OBJECT | ND_DRAW, "rna_Fluid_update");

  srna.add_bool("use_mesh")
      .sdna("flags", FLUID_DOMAIN_USE_MESH)
      .label("Use Mesh")
      .description("Enable fluid mesh (using amplification)")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_update");

  srna.add_bool("use_speed_vectors")
      .sdna("flags", FLUID_DOMAIN_USE_SPEED_VECTORS)
      .label("Speed Vectors")
      .description(
          "Caches velocities of mesh vertices. These will be used "
          "(automatically) when rendering with motion blur enabled.")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_meshcache_reset");

  srna.add_float("mesh_particle_radius")
      .range(0.0, 10.0)
      .label("Radius")
      .description(
          "Particle radius factor (higher value results in larger (meshed) "
          "particles). Needs to be adjusted after changing the mesh scale.")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_meshcache_reset");

  /* Secondary particles options. */

  srna.add_float("sndparticle_potential_min_wavecrest")
      .sdna("sndparticle_tau_min_wc")
      .range(0.0, 1000.0)
      .step(100.0)
      .label("Minimum Wave Crest Potential")
      .description(
          "Lower clamping threshold for marking fluid cells as wave crests "
          "(lower value results in more marked cells)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_float("sndparticle_potential_max_wavecrest")
      .sdna("sndparticle_tau_max_wc")
      .range(0.0, 1000.0)
      .step(100.0)
      .label("Maximum Wave Crest Potential")
      .description(
          "Upper clamping threshold for marking fluid cells as wave crests "
          "(higher value results in less marked cells)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_float("sndparticle_potential_min_trappedair")
      .sdna("sndparticle_tau_min_ta")
      .range(0.0, 1000.0)
      .soft_range(0.0, 10000.0)
      .step(100.0)
      .label("Minimum Trapped Air Potential")
      .description(
          "Lower clamping threshold for marking fluid cells where air is trapped "
          "(lower value results in more marked cells)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_float("sndparticle_potential_max_trappedair")
      .sdna("sndparticle_tau_max_ta")
      .range(0.0, 1000.0)
      .step(100.0)
      .label("Maximum Trapped Air Potential")
      .description(
          "Upper clamping threshold for marking fluid cells where air is trapped "
          "(higher value results in less marked cells)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_float("sndparticle_potential_min_energy")
      .sdna("sndparticle_tau_min_k")
      .range(0.0, 1000.0)
      .step(100.0)
      .label("Minimum Kinetic Energy Potential")
      .description(
          "Lower clamping threshold that indicates the fluid speed where cells start to emit "
          "particles (lower values result in generally more particles)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_float("sndparticle_potential_max_energy")
      .sdna("sndparticle_tau_max_k")
      .range(0.0, 1000.0)
      .step(100.0)
      .label("Maximum Kinetic Energy Potential")
      .description(
          "Upper clamping threshold that indicates the fluid speed where cells no longer emit "
          "more "
          "particles (higher value results in generally less particles)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_int("sndparticle_sampling_wavecrest")
      .sdna("sndparticle_k_wc")
      .range(0, 10000)
      .label("Wave Crest Sampling")
      .description("Maximum number of particles generated per wave crest cell per frame")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_int("sndparticle_sampling_trappedair")
      .sdna("sndparticle_k_ta")
      .range(0, 10000)
      .label("Trapped Air Sampling")
      .description("Maximum number of particles generated per trapped air cell per frame")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_float("sndparticle_bubble_buoyancy")
      .sdna("sndparticle_k_b")
      .range(0.0, 100.0)
      .precision(2)
      .label("Bubble Buoyancy")
      .description(
          "Amount of buoyancy force that rises bubbles (high value results in "
          "bubble movement mainly upwards)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_float("sndparticle_bubble_drag")
      .sdna("sndparticle_k_d")
      .range(0.0, 100.0)
      .precision(2)
      .label("Bubble Drag")
      .description(
          "Amount of drag force that moves bubbles along with the fluid (high "
          "value results in bubble movement mainly along with the fluid)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_float("sndparticle_life_min")
      .sdna("sndparticle_l_min")
      .range(0.0, 10000.0)
      .step(100.0)
      .precision(1)
      .label("Minimum Lifetime")
      .description("Lowest possible particle lifetime")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_float("sndparticle_life_max")
      .sdna("sndparticle_l_max")
      .range(0.0, 10000.0)
      .step(100.0)
      .precision(1)
      .label("Maximum Lifetime")
      .description("Highest possible particle lifetime")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_enum("sndparticle_boundary")
      .sdna("sndparticle_boundary")
      .items(sndparticle_boundary_items)
      .label("Particles in Boundary")
      .description("How particles that left the domain are treated")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_enum("sndparticle_combined_export")
      .sdna("sndparticle_combined_export")
      .items(sndparticle_combined_export_items)
      .label("Combined Export")
      .description("Determines which particle systems are created from secondary particles")
      .update("rna_Fluid_combined_export_update");

  srna.add_int("sndparticle_potential_radius")
      .sdna("sndparticle_potential_radius")
      .range(1, 4)
      .label("Potential Radius")
      .description(
          "Radius to compute potential for each cell (higher values are slower "
          "but create smoother potential grids)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_int("sndparticle_update_radius")
      .sdna("sndparticle_update_radius")
      .range(1, 4)
      .label("Update Radius")
      .description(
          "Radius to compute position update for each particle (higher values "
          "are slower but particles move less chaotic)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_int("particle_scale")
      .sdna("particle_scale")
      .range(1, 100)
      .soft_range(1, 10)
      .label("Particle scale")
      .description(
          "The particle simulation is scaled up by this factor (compared to the "
          "base resolution of the domain)")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_domain_particles_reset");

  srna.add_bool("use_spray_particles")
      .sdna("particle_type", FLUID_DOMAIN_PARTICLE_SPRAY)
      .label("Spray")
      .description("Create spray particle system")
      .animatable(false)
      .update(NC_OBJECT | ND_DRAW, "rna_Fluid_spray_parts_update");

  srna.add_bool("use_bubble_particles")
      .sdna("particle_type", FLUID_DOMAIN_PARTICLE_BUBBLE)
      .label("Bubble")
      .description("Create bubble particle system")
      .animatable(false)
      .update(NC_OBJECT | ND_DRAW, "rna_Fluid_bubble_parts_update");

  srna.add_bool("use_foam_particles")
      .sdna("particle_type", FLUID_DOMAIN_PARTICLE_FOAM)
      .label("Foam")
      .description("Create foam particle system")
      .animatable(false)
      .update(NC_OBJECT | ND_DRAW, "rna_Fluid_foam_parts_update");

  srna.add_bool("use_tracer_particles")
      .sdna("particle_type", FLUID_DOMAIN_PARTICLE_TRACER)
      .label("Tracer")
      .description("Create tracer particle system")
      .animatable(false)
      .update(NC_OBJECT | ND_DRAW, "rna_Fluid_tracer_parts_update");

  /* fluid guiding options */

  srna.add_float("guide_alpha")
      .sdna("guide_alpha")
      .range(1.0, 100.0)
      .label("Weight")
      .description("Guiding weight (higher value results in greater lag)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_int("guide_beta")
      .sdna("guide_beta")
      .range(1, 50)
      .label("Size")
      .description("Guiding size (higher value results in larger vortices)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("guide_vel_factor")
      .sdna("guide_vel_factor")
      .range(0.0, 100.0)
      .label("Velocity Factor")
      .description("Guiding velocity factor (higher value results in greater guiding velocities)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_enum("guide_source")
      .sdna("guide_source")
      .items(fluid_guide_source_items)
      .label("Guiding source")
      .description("Choose where to get guiding velocities from")
      .update(NC_OBJECT | ND_DRAW, "rna_Fluid_update");

  srna.add_pointer("guide_parent")
      .sdna("guide_parent")
      .struct_type("Object")
      .funcs(nullptr, "rna_Fluid_guide_parent_set")
      .editable()
      .label("")
      .description(
          "Use velocities from this object for the guiding effect (object needs "
          "to have fluid modifier and be of type domain))")
      .update(NC_OBJECT | ND_DRAW, "rna_Fluid_guidingcache_reset");

  srna.add_bool("use_guide")
      .sdna("flags", FLUID_DOMAIN_USE_GUIDE)
      .label("Use Guiding")
      .description("Enable fluid guiding")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_update");

  /* cache options */

  srna.add_int("cache_frame_start", PROP_TIME)
      .sdna("cache_frame_start")
      .range(-MAXFRAME, MAXFRAME)
      .funcs(nullptr, "rna_Fluid_cache_startframe_set")
      .label("Start")
      .description("Frame on which the simulation starts (first frame baked)")
      .animatable(false);

  srna.add_int("cache_frame_end", PROP_TIME)
      .sdna("cache_frame_end")
      .range(-MAXFRAME, MAXFRAME)
      .funcs(nullptr, "rna_Fluid_cache_endframe_set")
      .label("End")
      .description("Frame on which the simulation stops (last frame baked)")
      .animatable(false);

  srna.add_int("cache_frame_offset", PROP_TIME)
      .sdna("cache_frame_offset")
      .range(-MAXFRAME, MAXFRAME)
      .label("Offset")
      .description(
          "Frame offset that is used when loading the simulation from the cache. It is not "
          "considered "
          "when baking the simulation, only when loading it.")
      .animatable(false);

  srna.add_int("cache_frame_pause_data", PROP_TIME).sdna("cache_frame_pause_data");

  srna.add_int("cache_frame_pause_noise", PROP_TIME).sdna("cache_frame_pause_noise");

  srna.add_int("cache_frame_pause_mesh", PROP_TIME).sdna("cache_frame_pause_mesh");

  srna.add_int("cache_frame_pause_particles", PROP_TIME).sdna("cache_frame_pause_particles");

  srna.add_int("cache_frame_pause_guide", PROP_TIME).sdna("cache_frame_pause_guide");

  srna.add_enum("cache_mesh_format")
      .sdna("cache_mesh_format")
      .items(cache_file_type_items)
      .funcs(nullptr, "rna_Fluid_cachetype_mesh_set", "rna_Fluid_cachetype_mesh_itemf")
      .label("File Format")
      .description("Select the file format to be used for caching surface data")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_meshcache_reset");

  srna.add_enum("cache_data_format")
      .sdna("cache_data_format")
      .items(cache_file_type_items)
      .funcs(nullptr, "rna_Fluid_cachetype_data_set", "rna_Fluid_cachetype_volume_itemf")
      .label("File Format")
      .description("Select the file format to be used for caching volumetric data")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_enum("cache_particle_format")
      .sdna("cache_particle_format")
      .items(cache_file_type_items)
      .funcs(nullptr, "rna_Fluid_cachetype_particle_set", "rna_Fluid_cachetype_particle_itemf")
      .label("File Format")
      .description("Select the file format to be used for caching particle data")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_particlescache_reset");

  srna.add_enum("cache_noise_format")
      .sdna("cache_noise_format")
      .items(cache_file_type_items)
      .funcs(nullptr, "rna_Fluid_cachetype_noise_set", "rna_Fluid_cachetype_volume_itemf")
      .label("File Format")
      .description("Select the file format to be used for caching noise data")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_noisecache_reset");

  srna.add_enum("cache_type")
      .sdna("cache_type")
      .items(cache_types)
      .funcs(nullptr, "rna_Fluid_cachetype_set")
      .label("Type")
      .description("Change the cache type of the simulation")
      .animatable(false)
      .update(NC_OBJECT | ND_DRAW, "rna_Fluid_domain_data_reset");

  srna.add_bool("cache_resumable")
      .sdna("flags", FLUID_DOMAIN_USE_RESUMABLE_CACHE)
      .label("Resumable")
      .description(
          "Additional data will be saved so that the bake jobs can be resumed after pausing. "
          "Because "
          "more data will be written to disk it is recommended to avoid enabling this option when "
          "baking at high resolutions.")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_string("cache_directory", PROP_DIRPATH)
      .maxlength(FILE_MAX)
      .funcs(nullptr, nullptr, "rna_Fluid_cache_directory_set")
      .sdna("cache_directory")
      .path_supports_blend_relative()
      .label("Cache directory")
      .description("Directory that contains fluid cache files")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_update");

  srna.add_bool("is_cache_baking_data")
      .sdna("cache_flag", FLUID_DOMAIN_BAKING_DATA)
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_bool("has_cache_baked_data")
      .sdna("cache_flag", FLUID_DOMAIN_BAKED_DATA)
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_bool("is_cache_baking_noise")
      .sdna("cache_flag", FLUID_DOMAIN_BAKING_NOISE)
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_bool("has_cache_baked_noise")
      .sdna("cache_flag", FLUID_DOMAIN_BAKED_NOISE)
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_bool("is_cache_baking_mesh")
      .sdna("cache_flag", FLUID_DOMAIN_BAKING_MESH)
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_bool("has_cache_baked_mesh")
      .sdna("cache_flag", FLUID_DOMAIN_BAKED_MESH)
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_bool("is_cache_baking_particles")
      .sdna("cache_flag", FLUID_DOMAIN_BAKING_PARTICLES)
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_bool("has_cache_baked_particles")
      .sdna("cache_flag", FLUID_DOMAIN_BAKED_PARTICLES)
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_bool("is_cache_baking_guide")
      .sdna("cache_flag", FLUID_DOMAIN_BAKING_GUIDE)
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_bool("has_cache_baked_guide")
      .sdna("cache_flag", FLUID_DOMAIN_BAKED_GUIDE)
      .update(NC_OBJECT | ND_MODIFIER);

  /* Read only checks, avoids individually accessing flags above. */
  srna.add_bool("is_cache_baking_any").sdna("cache_flag", FLUID_DOMAIN_BAKING_ALL).editable();

  srna.add_bool("has_cache_baked_any").sdna("cache_flag", FLUID_DOMAIN_BAKED_ALL).editable();

  srna.add_bool("export_manta_script")
      .sdna("flags", FLUID_DOMAIN_EXPORT_MANTA_SCRIPT)
      .label("Export Mantaflow Script")
      .description(
          "Generate and export Mantaflow script from current domain settings during bake. This is "
          "only needed if you plan to analyze the cache (e.g. view grids, velocity vectors, "
          "particles) in Mantaflow directly (outside of Blender) after baking the simulation.")
      .animatable(false)
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_domain_data_reset");

  srna.add_enum("openvdb_cache_compress_type")
      .sdna("openvdb_compression")
      .items(prop_compression_items)
      .label("Compression")
      .description("Compression method to be used")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_domain_data_reset");

  srna.add_enum("openvdb_data_depth")
      .sdna("openvdb_data_depth")
      .items(fluid_data_depth_items)
      .funcs(nullptr, nullptr, "rna_Fluid_data_depth_itemf")
      .label("Data Depth")
      .description("Bit depth for fluid particles and grids (lower bit values reduce file size)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_domain_data_reset");

  /* time options */

  srna.add_float("time_scale")
      .sdna("time_scale")
      .range(0.0001, 10.0)
      .label("Time Scale")
      .description("Adjust simulation speed")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_bool("use_adaptive_timesteps")
      .sdna("flags", FLUID_DOMAIN_USE_ADAPTIVE_TIME)
      .label("Adaptive Time Steps")
      .description("Automatically decide when to perform multiple simulation steps per frame")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_float("cfl_condition")
      .sdna("cfl_condition")
      .range(0.0, 10.0)
      .label("CFL")
      .description(
          "Maximal velocity per cell (greater CFL numbers will minimize the "
          "number of simulation steps and the computation time.)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_int("timesteps_min")
      .sdna("timesteps_minimum")
      .range(1, 100)
      .soft_range(0, 100)
      .label("Minimum")
      .description("Minimum number of simulation steps to perform for one frame")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  srna.add_int("timesteps_max")
      .sdna("timesteps_maximum")
      .range(1, 100)
      .soft_range(0, 100)
      .label("Maximum")
      .description("Maximum number of simulation steps to perform for one frame")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_datacache_reset");

  /* display settings */

  srna.add_bool("use_slice")
      .sdna("axis_slice_method", AXIS_SLICE_SINGLE)
      .label("Slice")
      .description("Perform a single slice of the domain object")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_enum("slice_axis")
      .sdna("slice_axis")
      .items(axis_slice_position_items)
      .label("Axis")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("slice_per_voxel")
      .sdna("slice_per_voxel")
      .range(0.0, 100.0)
      .soft_range(0.0, 5.0)
      .step(0.1)
      .precision(1)
      .label("Slice Per Voxel")
      .description("How many slices per voxel should be generated")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("slice_depth", PROP_FACTOR)
      .sdna("slice_depth")
      .range(0.0, 1.0)
      .step(0.1)
      .label("Position")
      .description("Position of the slice")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("display_thickness")
      .sdna("display_thickness")
      .range(0.001, 1000.0)
      .soft_range(0.1, 100.0)
      .step(0.1)
      .label("Thickness")
      .description("Thickness of smoke display in the viewport")
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_enum("display_interpolation")
      .sdna("interp_method")
      .items(interp_method_item)
      .label("Interpolation")
      .description("Interpolation method to use for smoke/fire volumes in solid mode")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("show_gridlines")
      .sdna("show_gridlines")
      .label("Gridlines")
      .description("Show gridlines")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("show_velocity")
      .sdna("draw_velocity")
      .label("Vector Display")
      .description("Visualize vector fields")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_enum("vector_display_type")
      .sdna("vector_draw_type")
      .items(vector_draw_items)
      .label("Display Type")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_enum("vector_field")
      .sdna("vector_field")
      .items(vector_field_items)
      .label("Field")
      .description("Vector field to be represented by the display vectors")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("vector_scale_with_magnitude")
      .sdna("vector_scale_with_magnitude")
      .label("Magnitude")
      .description("Scale vectors with their magnitudes")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("vector_show_mac_x")
      .sdna("vector_draw_mac_components", VECTOR_DRAW_MAC_X)
      .label("X")
      .description("Show X-component of MAC Grid")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("vector_show_mac_y")
      .sdna("vector_draw_mac_components", VECTOR_DRAW_MAC_Y)
      .label("Y")
      .description("Show Y-component of MAC Grid")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_bool("vector_show_mac_z")
      .sdna("vector_draw_mac_components", VECTOR_DRAW_MAC_Z)
      .label("Z")
      .description("Show Z-component of MAC Grid")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("vector_scale")
      .sdna("vector_scale")
      .range(0.0, 1000.0)
      .soft_range(0.0, 100.0)
      .step(0.1)
      .label("Scale")
      .description("Multiplier for scaling the vectors")
      .update(NC_OBJECT | ND_DRAW);

  /* --------- Color mapping. --------- */

  srna.add_bool("use_color_ramp")
      .sdna("use_coba")
      .funcs(nullptr, "rna_Fluid_use_color_ramp_set")
      .label("Grid Display")
      .description(
          "Render a simulation field while mapping its voxels values to the "
          "colors of a ramp or using a predefined color code")
      .update(NC_OBJECT | ND_DRAW);

  /* Color ramp field items are generated dynamically based on domain type. */
  static const EnumPropertyItem coba_field_items[] = {
      {0, "NONE", 0, "", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("color_ramp_field")
      .sdna("coba_field")
      .items(coba_field_items)
      .funcs(nullptr, nullptr, "rna_Fluid_cobafield_itemf")
      .label("Field")
      .description("Simulation field to color map")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("color_ramp_field_scale")
      .sdna("grid_scale")
      .range(0.001, 100000.0)
      .soft_range(0.001, 1000.0)
      .step(0.1)
      .label("Scale")
      .description("Multiplier for scaling the selected field to color map")
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_pointer("color_ramp")
      .sdna("coba")
      .struct_type("ColorRamp")
      .label("Color Ramp")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("clipping")
      .sdna("clipping")
      .range(0.0, 1.0)
      .step(0.1)
      .precision(6)
      .label("Clipping")
      .description("Value under which voxels are considered empty space to optimize rendering")
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_enum("gridlines_color_field")
      .sdna("gridlines_color_field")
      .items(gridlines_color_field_items)
      .label("Color Gridlines")
      .description("Simulation field to color map onto gridlines")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("gridlines_lower_bound")
      .sdna("gridlines_lower_bound")
      .range(-FLT_MAX, FLT_MAX)
      .step(0.1)
      .precision(6)
      .label("Lower Bound")
      .description("Lower bound of the highlighting range")
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_float("gridlines_upper_bound")
      .sdna("gridlines_upper_bound")
      .range(-FLT_MAX, FLT_MAX)
      .step(0.1)
      .precision(6)
      .label("Upper Bound")
      .description("Upper bound of the highlighting range")
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_float_array("gridlines_range_color", 4, PROP_COLOR_GAMMA)
      .sdna("gridlines_range_color")
      .label("Color")
      .description("Color used to highlight the range")
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_enum("gridlines_cell_filter")
      .sdna("gridlines_cell_filter")
      .items(gridlines_cell_filter_items)
      .label("Cell Type")
      .description("Cell type to be highlighted")
      .update(NC_OBJECT | ND_DRAW);

  srna.add_float("velocity_scale")
      .sdna("velocity_scale")
      .range(0.0f, FLT_MAX)
      .label("Velocity Scale")
      .description("Factor to control the amount of motion blur")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_update");
}

static void rna_def_fluid_flow_settings(BlenderRNA *brna)
{
  static const EnumPropertyItem flow_type_items[] = {
      {FLUID_FLOW_TYPE_SMOKE, "SMOKE", 0, "Smoke", "Add smoke"},
      {FLUID_FLOW_TYPE_SMOKEFIRE, "BOTH", 0, "Fire + Smoke", "Add fire and smoke"},
      {FLUID_FLOW_TYPE_FIRE, "FIRE", 0, "Fire", "Add fire"},
      {FLUID_FLOW_TYPE_LIQUID, "LIQUID", 0, "Liquid", "Add liquid"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem flow_behavior_items[] = {
      {FLUID_FLOW_BEHAVIOR_INFLOW, "INFLOW", 0, "Inflow", "Add fluid to simulation"},
      {FLUID_FLOW_BEHAVIOR_OUTFLOW, "OUTFLOW", 0, "Outflow", "Delete fluid from simulation"},
      {FLUID_FLOW_BEHAVIOR_GEOMETRY,
       "GEOMETRY",
       0,
       "Geometry",
       "Only use given geometry for fluid"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* Flow source - generated dynamically based on flow type. */
  static const EnumPropertyItem flow_sources[] = {
      {0, "NONE", 0, "", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem flow_texture_types[] = {
      {FLUID_FLOW_TEXTURE_MAP_AUTO,
       "AUTO",
       0,
       "Generated",
       "Generated coordinates centered to flow object"},
      {FLUID_FLOW_TEXTURE_MAP_UV, "UV", 0, "UV", "Use UV layer for texture coordinates"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "FluidFlowSettings");
  srna.label("Flow Settings")
      .description("Fluid flow settings")
      .sdna("FluidFlowSettings")
      .path_func("rna_FluidFlowSettings_path");

  srna.add_float("density", PROP_FACTOR)
      .sdna("density")
      .range(0.0, 10)
      .soft_range(0.0, 1.0)
      .step(1.0)
      .precision(4)
      .label("Density")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_float_array("smoke_color", 3, PROP_COLOR_GAMMA)
      .sdna("color")
      .label("Smoke Color")
      .description("Color of smoke")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_float("fuel_amount")
      .range(0.0, 10)
      .soft_range(0.0, 5.0)
      .step(1.0)
      .precision(4)
      .label("Flame Rate")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_float("temperature")
      .sdna("temperature")
      .range(-10, 10)
      .step(1)
      .precision(1)
      .label("Temperature Difference")
      .description("Temperature difference to ambient temperature")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_pointer("particle_system")
      .sdna("psys")
      .struct_type("ParticleSystem")
      .editable()
      .label("Particle Systems")
      .description("Particle systems emitted from the object")
      .update("rna_Fluid_reset_dependency");

  srna.add_enum("flow_type")
      .sdna("type")
      .items(flow_type_items)
      .funcs(nullptr, "rna_Fluid_flowtype_set")
      .label("Flow Type")
      .description("Change type of fluid in the simulation")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_enum("flow_behavior")
      .sdna("behavior")
      .items(flow_behavior_items)
      .label("Flow Behavior")
      .description("Change flow behavior in the simulation")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_enum("flow_source")
      .sdna("source")
      .items(flow_sources)
      .funcs(nullptr, "rna_Fluid_flowsource_set", "rna_Fluid_flowsource_itemf")
      .label("Source")
      .description("Change how fluid is emitted")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_bool("use_absolute")
      .sdna("flags", FLUID_FLOW_ABSOLUTE)
      .label("Absolute Density")
      .description("Only allow given density value in emitter area and will not add up")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_bool("use_initial_velocity")
      .sdna("flags", FLUID_FLOW_INITVELOCITY)
      .label("Initial Velocity")
      .description("Fluid has some initial velocity when it is emitted")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_float("velocity_factor")
      .sdna("vel_multi")
      .range(-100.0, 100.0)
      .soft_range(-2.0, 2.0)
      .step(0.05)
      .precision(5)
      .label("Source")
      .description(
          "Multiplier of source velocity passed to fluid (source velocity is "
          "non-zero only if object is moving)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_float("velocity_normal")
      .sdna("vel_normal")
      .range(-100.0, 100.0)
      .soft_range(-2.0, 2.0)
      .step(0.05)
      .precision(5)
      .label("Normal")
      .description("Amount of normal directional velocity")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_float("velocity_random")
      .sdna("vel_random")
      .range(0.0, 10.0)
      .soft_range(0.0, 2.0)
      .step(0.05)
      .precision(5)
      .label("Random")
      .description("Amount of random velocity")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_float_array("velocity_coord", 3, PROP_VELOCITY)
      .sdna("vel_coord")
      .range(-1000.1, 1000.1)
      .label("Initial")
      .description(
          "Additional initial velocity in X, Y and Z direction (added to source velocity)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_float("volume_density")
      .range(0.0, 1.0)
      .step(0.05)
      .precision(5)
      .label("Volume Emission")
      .description(
          "Controls fluid emission from within the mesh (higher value results in "
          "greater emissions from inside the mesh)")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_float("surface_distance")
      .range(0.0, 10.0)
      .step(0.05)
      .precision(5)
      .label("Surface Emission")
      .description(
          "Height (in domain grid units) of fluid emission above the mesh surface. Higher values "
          "result in emission further away from the mesh surface. If this value and the emitter "
          "size "
          "are smaller than the domain grid unit, fluid will not be created")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_bool("use_plane_init")
      .sdna("flags", FLUID_FLOW_USE_PLANE_INIT)
      .label("Is Planar")
      .description(
          "Treat this object as a planar and unclosed mesh. Fluid will only be emitted from the "
          "mesh "
          "surface and based on the surface emission value.")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_float("particle_size")
      .range(0.1, FLT_MAX)
      .soft_range(0.5, 5.0)
      .step(0.05)
      .precision(5)
      .label("Size")
      .description("Particle size in simulation cells")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_bool("use_particle_size")
      .sdna("flags", FLUID_FLOW_USE_PART_SIZE)
      .label("Set Size")
      .description("Set particle size in simulation cells or use nearest cell")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_bool("use_inflow")
      .sdna("flags", FLUID_FLOW_USE_INFLOW)
      .label("Use Flow")
      .description("Control when to apply fluid flow")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_int("subframes")
      .range(0, 200)
      .soft_range(0, 10)
      .label("Subframes")
      .description(
          "Number of additional samples to take between frames to improve "
          "quality of fast moving flows")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_string("density_vertex_group")
      .funcs("rna_FluidFlow_density_vgroup_get",
             "rna_FluidFlow_density_vgroup_length",
             "rna_FluidFlow_density_vgroup_set")
      .label("Vertex Group")
      .description("Name of vertex group which determines surface emission rate")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_bool("use_texture")
      .sdna("flags", FLUID_FLOW_TEXTUREEMIT)
      .label("Use Texture")
      .description("Use a texture to control emission strength")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_enum("texture_map_type")
      .sdna("texture_type")
      .items(flow_texture_types)
      .translation_context(BLT_I18NCONTEXT_ID_TEXTURE)
      .label("Mapping")
      .description("Texture mapping type")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_string("uv_layer")
      .sdna("uvlayer_name")
      .label("UV Map")
      .description("UV map name")
      .funcs(nullptr, nullptr, "rna_FluidFlow_uvlayer_set")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_pointer("noise_texture")
      .editable()
      .label("Texture")
      .description("Texture that controls emission strength")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_float("texture_size")
      .range(0.01, 10.0)
      .soft_range(0.1, 5.0)
      .step(0.05)
      .precision(5)
      .label("Size")
      .description("Size of texture mapping")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");

  srna.add_float("texture_offset")
      .range(0.0, 200.0)
      .soft_range(0.0, 100.0)
      .step(0.05)
      .precision(5)
      .label("Offset")
      .description("Z-offset of texture mapping")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_flow_reset");
}

static void rna_def_fluid_effector_settings(BlenderRNA *brna)
{
  static const EnumPropertyItem effector_type_items[] = {
      {FLUID_EFFECTOR_TYPE_COLLISION, "COLLISION", 0, "Collision", "Create collision object"},
      {FLUID_EFFECTOR_TYPE_GUIDE, "GUIDE", 0, "Guide", "Create guide object"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem fluid_guide_mode_items[] = {
      {FLUID_EFFECTOR_GUIDE_MAX,
       "MAXIMUM",
       0,
       "Maximize",
       "Compare velocities from previous frame with new velocities from current frame and keep "
       "the maximum"},
      {FLUID_EFFECTOR_GUIDE_MIN,
       "MINIMUM",
       0,
       "Minimize",
       "Compare velocities from previous frame with new velocities from current frame and keep "
       "the minimum"},
      {FLUID_EFFECTOR_GUIDE_OVERRIDE,
       "OVERRIDE",
       0,
       "Override",
       "Always write new guide velocities for every frame (each frame only contains current "
       "velocities from guiding objects)"},
      {FLUID_EFFECTOR_GUIDE_AVERAGED,
       "AVERAGED",
       0,
       "Averaged",
       "Take average of velocities from previous frame and new velocities from current frame"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "FluidEffectorSettings");
  srna.label("Effector Settings")
      .description("Smoke collision settings")
      .sdna("FluidEffectorSettings")
      .path_func("rna_FluidEffectorSettings_path");

  srna.add_enum("effector_type")
      .sdna("type")
      .items(effector_type_items)
      .label("Effector Type")
      .description("Change type of effector in the simulation")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_effector_reset");

  srna.add_float("surface_distance")
      .range(0.0, 10.0)
      .step(0.05)
      .precision(5)
      .label("Surface")
      .description("Additional distance around mesh surface to consider as effector")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_effector_reset");

  srna.add_bool("use_plane_init")
      .sdna("flags", FLUID_EFFECTOR_USE_PLANE_INIT)
      .label("Is Planar")
      .description("Treat this object as a planar, unclosed mesh")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_domain_data_reset");

  srna.add_float("velocity_factor")
      .sdna("vel_multi")
      .range(-100.0, 100.0)
      .label("Source")
      .description("Multiplier of obstacle velocity")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_effector_reset");

  srna.add_enum("guide_mode")
      .sdna("guide_mode")
      .items(fluid_guide_mode_items)
      .label("Guiding mode")
      .description("How to create guiding velocities")
      .update(NC_OBJECT | ND_DRAW, "rna_Fluid_effector_reset");

  srna.add_bool("use_effector")
      .sdna("flags", FLUID_EFFECTOR_USE_EFFEC)
      .label("Enabled")
      .description("Control when to apply the effector")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_effector_reset");

  srna.add_int("subframes")
      .range(0, 200)
      .soft_range(0, 10)
      .label("Subframes")
      .description(
          "Number of additional samples to take between frames to improve "
          "quality of fast moving effector objects")
      .update(NC_OBJECT | ND_MODIFIER, "rna_Fluid_effector_reset");
}

void RNA_def_fluid(BlenderRNA *brna)
{
  rna_def_fluid_domain_settings(brna);
  rna_def_fluid_flow_settings(brna);
  rna_def_fluid_effector_settings(brna);
}

}  // namespace blender

#endif
