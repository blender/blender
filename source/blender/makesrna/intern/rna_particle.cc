/* SPDX-FileCopyrightText: 2011 AutoCRC (adaptive time step).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <climits>
#include <cstdlib>

#include "DNA_material_types.h"
#include "DNA_particle_types.h"
#include "DNA_scene_types.h"
#include "DNA_texture_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "BLT_translation.hh"

#include "rna_internal.hh"

#include "WM_api.hh"
#include "WM_types.hh"

namespace blender {

#ifdef RNA_RUNTIME
static const EnumPropertyItem part_from_items[] = {
    {PART_FROM_VERT, "VERT", 0, "Vertices", ""},
    {PART_FROM_FACE, "FACE", 0, "Faces", ""},
    {PART_FROM_VOLUME, "VOLUME", 0, "Volume", ""},
    {0, nullptr, 0, nullptr, nullptr},
};
#endif

#ifndef RNA_RUNTIME
static const EnumPropertyItem part_reactor_from_items[] = {
    {PART_FROM_VERT, "VERT", 0, "Vertices", ""},
    {PART_FROM_FACE, "FACE", 0, "Faces", ""},
    {PART_FROM_VOLUME, "VOLUME", 0, "Volume", ""},
    {0, nullptr, 0, nullptr, nullptr},
};
#endif

static const EnumPropertyItem part_dist_items[] = {
    {PART_DISTR_JIT, "JIT", 0, "Jittered", ""},
    {PART_DISTR_RAND, "RAND", 0, "Random", ""},
    {PART_DISTR_GRID, "GRID", 0, "Grid", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

#ifdef RNA_RUNTIME
static const EnumPropertyItem part_hair_dist_items[] = {
    {PART_DISTR_JIT, "JIT", 0, "Jittered", ""},
    {PART_DISTR_RAND, "RAND", 0, "Random", ""},
    {0, nullptr, 0, nullptr, nullptr},
};
#endif

static const EnumPropertyItem part_draw_as_items[] = {
    {PART_DRAW_NOT, "NONE", 0, "None", ""},
    {PART_DRAW_REND, "RENDER", 0, "Rendered", ""},
    {PART_DRAW_DOT, "DOT", 0, "Point", ""},
    {PART_DRAW_CIRC, "CIRC", 0, "Circle", ""},
    {PART_DRAW_CROSS, "CROSS", 0, "Cross", ""},
    {PART_DRAW_AXIS, "AXIS", 0, "Axis", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

#ifdef RNA_RUNTIME
static const EnumPropertyItem part_hair_draw_as_items[] = {
    {PART_DRAW_NOT, "NONE", 0, "None", ""},
    {PART_DRAW_REND, "RENDER", 0, "Rendered", ""},
    {PART_DRAW_PATH, "PATH", 0, "Path", ""},
    {0, nullptr, 0, nullptr, nullptr},
};
#endif

static const EnumPropertyItem part_ren_as_items[] = {
    {PART_DRAW_NOT, "NONE", 0, "None", ""},
    {PART_DRAW_HALO, "HALO", 0, "Halo", ""},
    {PART_DRAW_LINE, "LINE", 0, "Line", ""},
    {PART_DRAW_PATH, "PATH", 0, "Path", ""},
    {PART_DRAW_OB, "OBJECT", 0, "Object", ""},
    {PART_DRAW_GR, "COLLECTION", 0, "Collection", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

#ifdef RNA_RUNTIME
static const EnumPropertyItem part_hair_ren_as_items[] = {
    {PART_DRAW_NOT, "NONE", 0, "None", ""},
    {PART_DRAW_PATH, "PATH", 0, "Path", ""},
    {PART_DRAW_OB, "OBJECT", 0, "Object", ""},
    {PART_DRAW_GR, "COLLECTION", 0, "Collection", ""},
    {0, nullptr, 0, nullptr, nullptr},
};
#endif

static const EnumPropertyItem part_type_items[] = {
    {PART_EMITTER, "EMITTER", 0, "Emitter", ""},
    // {PART_REACTOR, "REACTOR", 0, "Reactor", ""},
    {PART_HAIR, "HAIR", 0, "Hair", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

#ifdef RNA_RUNTIME
static const EnumPropertyItem part_fluid_type_items[] = {
    {PART_FLUID, "FLUID", 0, "Fluid", ""},
    {PART_FLUID_FLIP, "FLIP", 0, "Liquid", ""},
    {PART_FLUID_SPRAY, "SPRAY", 0, "Spray", ""},
    {PART_FLUID_BUBBLE, "BUBBLE", 0, "Bubble", ""},
    {PART_FLUID_FOAM, "FOAM", 0, "Foam", ""},
    {PART_FLUID_TRACER, "TRACER", 0, "Tracer", ""},
    {PART_FLUID_SPRAYFOAM, "SPRAYFOAM", 0, "Spray-Foam", ""},
    {PART_FLUID_SPRAYBUBBLE, "SPRAYBUBBLE", 0, "Spray-Bubble", ""},
    {PART_FLUID_FOAMBUBBLE, "FOAMBUBBLE", 0, "Foam-Bubble", ""},
    {PART_FLUID_SPRAYFOAMBUBBLE, "SPRAYFOAMBUBBLE", 0, "Spray-Foam-Bubble", ""},
    {0, nullptr, 0, nullptr, nullptr},
};
#endif

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "DNA_cloth_types.h"
#  include "DNA_mesh_types.h"
#  include "DNA_meshdata_types.h"

#  include "BLI_listbase.hh"
#  include "BLI_math_matrix_c.hh"
#  include "BLI_math_vector_c.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"
#  include "BLI_string_utils.hh"

#  include "BKE_boids.h"
#  include "BKE_cloth.hh"
#  include "BKE_context.hh"
#  include "BKE_customdata.hh"
#  include "BKE_deform.hh"
#  include "BKE_effect.h"
#  include "BKE_lib_id.hh"
#  include "BKE_main.hh"
#  include "BKE_material.hh"
#  include "BKE_mesh.hh"
#  include "BKE_mesh_legacy_convert.hh"
#  include "BKE_modifier.hh"
#  include "BKE_particle.h"
#  include "BKE_pointcache.h"
#  include "BKE_texture.h"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

namespace blender {

/* use for object space hair get/set */
static void rna_ParticleHairKey_location_object_info(PointerRNA *ptr,
                                                     ParticleSystemModifierData **psmd_pt,
                                                     ParticleData **pa_pt)
{
  HairKey *hkey = static_cast<HairKey *>(ptr->data);
  Object *ob = id_cast<Object *>(ptr->owner_id);
  ModifierData *md;
  ParticleSystemModifierData *psmd = nullptr;
  ParticleSystem *psys;
  ParticleData *pa;
  int i;

  *psmd_pt = nullptr;
  *pa_pt = nullptr;

  /* given the pointer HairKey *hkey, we iterate over all particles in all
   * particle systems in the object "ob" in order to find
   * - the ParticleSystemData to which the HairKey (and hence the particle)
   *   belongs (will be stored in psmd_pt)
   * - the ParticleData to which the HairKey belongs (will be stored in pa_pt)
   *
   * not a very efficient way of getting hair key location data,
   * but it's the best we've got at the present
   *
   * IDEAS: include additional information in PointerRNA beforehand,
   * for example a pointer to the ParticleSystemModifierData to which the
   * hair-key belongs.
   */

  for (md = ob->modifiers.first(); md; md = md->next) {
    if (md->type == eModifierType_ParticleSystem) {
      psmd = reinterpret_cast<ParticleSystemModifierData *>(md);
      if (psmd && psmd->mesh_final && psmd->psys) {
        psys = psmd->psys;
        for (i = 0, pa = psys->particles; i < psys->totpart; i++, pa++) {
          /* Hair-keys are stored sequentially in memory, so we can
           * find if it's the same particle by comparing pointers,
           * without having to iterate over them all. */
          if ((hkey >= pa->hair) && (hkey < pa->hair + pa->totkey)) {
            *psmd_pt = psmd;
            *pa_pt = pa;
            return;
          }
        }
      }
    }
  }
}

static void rna_ParticleHairKey_location_object_get(PointerRNA *ptr, float *values)
{
  HairKey *hkey = static_cast<HairKey *>(ptr->data);
  Object *ob = id_cast<Object *>(ptr->owner_id);
  ParticleSystemModifierData *psmd;
  ParticleData *pa;

  rna_ParticleHairKey_location_object_info(ptr, &psmd, &pa);

  if (pa) {
    Mesh *hair_mesh = (psmd->psys->flag & PSYS_HAIR_DYNAMICS) ? psmd->psys->hair_out_mesh :
                                                                nullptr;
    if (hair_mesh) {
      const Span<float3> positions = hair_mesh->vert_positions();
      copy_v3_v3(values, positions[pa->hair_index + (hkey - pa->hair)]);
    }
    else {
      float hairmat[4][4];
      psys_mat_hair_to_object(ob, psmd->mesh_final, psmd->psys->part->from, pa, hairmat);
      copy_v3_v3(values, hkey->co);
      mul_m4_v3(hairmat, values);
    }
  }
  else {
    zero_v3(values);
  }
}

/* Helper function which returns index of the given hair_key in particle which owns it.
 * Works with cases when hair_key is coming from the particle which was passed here, and from the
 * original particle of the given one.
 *
 * Such trickery is needed to allow modification of hair keys in the original object using
 * evaluated particle and object to access proper hair matrix. */
static int hair_key_index_get(const Object *object,
                              /*const*/ HairKey *hair_key,
                              /*const*/ ParticleSystemModifierData *modifier,
                              /*const*/ ParticleData *particle)
{
  if (ARRAY_HAS_ITEM(hair_key, particle->hair, particle->totkey)) {
    return hair_key - particle->hair;
  }

  const ParticleSystem *particle_system = modifier->psys;
  const int particle_index = particle - particle_system->particles;

  const ParticleSystemModifierData *original_modifier =
      reinterpret_cast<ParticleSystemModifierData *>(
          BKE_modifier_get_original(object, &modifier->modifier));
  const ParticleSystem *original_particle_system = original_modifier->psys;
  const ParticleData *original_particle = &original_particle_system->particles[particle_index];

  if (ARRAY_HAS_ITEM(hair_key, original_particle->hair, original_particle->totkey)) {
    return hair_key - original_particle->hair;
  }

  return -1;
}

/* Set hair_key->co to the given coordinate in object space (the given coordinate will be
 * converted to the proper space).
 *
 * The hair_key can be coming from both original and evaluated object. Object, modifier and
 * particle are to be from evaluated object, so that all the data needed for hair matrix is
 * present. */
static void hair_key_location_object_set(HairKey *hair_key,
                                         Object *object,
                                         ParticleSystemModifierData *modifier,
                                         ParticleData *particle,
                                         const float src_co[3])
{
  Mesh *hair_mesh = (modifier->psys->flag & PSYS_HAIR_DYNAMICS) ? modifier->psys->hair_out_mesh :
                                                                  nullptr;

  if (hair_mesh != nullptr) {
    const int hair_key_index = hair_key_index_get(object, hair_key, modifier, particle);
    if (hair_key_index == -1) {
      return;
    }
    MutableSpan<float3> positions = hair_mesh->vert_positions_for_write();
    copy_v3_v3(positions[particle->hair_index + (hair_key_index)], src_co);
    return;
  }

  float hairmat[4][4];
  psys_mat_hair_to_object(
      object, modifier->mesh_final, modifier->psys->part->from, particle, hairmat);

  float imat[4][4];
  invert_m4_m4(imat, hairmat);

  copy_v3_v3(hair_key->co, src_co);
  mul_m4_v3(imat, hair_key->co);
}

static void rna_ParticleHairKey_location_object_set(PointerRNA *ptr, const float *values)
{
  HairKey *hkey = static_cast<HairKey *>(ptr->data);
  Object *ob = id_cast<Object *>(ptr->owner_id);

  ParticleSystemModifierData *psmd;
  ParticleData *pa;
  rna_ParticleHairKey_location_object_info(ptr, &psmd, &pa);

  if (pa == nullptr) {
    zero_v3(hkey->co);
    return;
  }

  hair_key_location_object_set(hkey, ob, psmd, pa, values);
}

static void rna_ParticleHairKey_co_object(HairKey *hairkey,
                                          Object *object,
                                          ParticleSystemModifierData *modifier,
                                          ParticleData *particle,
                                          float n_co[3])
{

  Mesh *hair_mesh = (modifier->psys->flag & PSYS_HAIR_DYNAMICS) ? modifier->psys->hair_out_mesh :
                                                                  nullptr;
  if (particle) {
    if (hair_mesh) {
      const Span<float3> positions = hair_mesh->vert_positions();
      copy_v3_v3(n_co, positions[particle->hair_index + (hairkey - particle->hair)]);
    }
    else {
      float hairmat[4][4];
      psys_mat_hair_to_object(
          object, modifier->mesh_final, modifier->psys->part->from, particle, hairmat);
      copy_v3_v3(n_co, hairkey->co);
      mul_m4_v3(hairmat, n_co);
    }
  }
  else {
    zero_v3(n_co);
  }
}

static void rna_ParticleHairKey_co_object_set(ID *id,
                                              HairKey *hair_key,
                                              Object *object,
                                              ParticleSystemModifierData *modifier,
                                              ParticleData *particle,
                                              const float co[3])
{

  if (particle == nullptr) {
    return;
  }

  /* Mark particle system as edited, so then particle_system_update() does not reset the hair
   * keys from path. This behavior is similar to how particle edit mode sets flags. */
  ParticleSystemModifierData *orig_modifier = reinterpret_cast<ParticleSystemModifierData *>(
      BKE_modifier_get_original(object, &modifier->modifier));
  orig_modifier->psys->flag |= PSYS_EDITED;

  hair_key_location_object_set(hair_key, object, modifier, particle, co);

  /* Tag similar to brushes in particle edit mode, so the modifier stack is properly evaluated
   * with the same particle system recalc flags as during combing. */
  DEG_id_tag_update(id, ID_RECALC_GEOMETRY | ID_RECALC_PSYS_REDO);
}

static void rna_Particle_uv_on_emitter(ParticleData *particle,
                                       ReportList *reports,
                                       ParticleSystemModifierData *modifier,
                                       float r_uv[2])
{
#  if 0
  psys_particle_on_emitter(
      psmd, part->from, pa->num, pa->num_dmcache, pa->fuv, pa->foffset, co, nor, 0, 0, sd.orco, 0);
#  endif

  if (modifier->mesh_final == nullptr) {
    BKE_report(reports, RPT_ERROR, "uv_on_emitter() requires a modifier from an evaluated object");
    return;
  }

  /* Get UV-coordinate & color. */
  int num = particle->num_dmcache;
  int from = modifier->psys->part->from;

  if (modifier->mesh_final->uv_map_names().is_empty()) {
    BKE_report(reports, RPT_ERROR, "Mesh has no UV data");
    return;
  }
  BKE_mesh_tessface_ensure(modifier->mesh_final); /* BMESH - UNTIL MODIFIER IS UPDATED FOR POLYS */
#  include "BKE_mesh_legacy_convert.hh"

  if (ELEM(num, DMCACHE_NOTFOUND, DMCACHE_ISCHILD)) {
    if (particle->num < modifier->mesh_final->totface_legacy) {
      num = particle->num;
    }
  }

  /* Get UV-coordinate. */
  if (r_uv && ELEM(from, PART_FROM_FACE, PART_FROM_VOLUME) &&
      !ELEM(num, DMCACHE_NOTFOUND, DMCACHE_ISCHILD))
  {

    const MFace *mface = static_cast<const MFace *>(
        CustomData_get_layer(&modifier->mesh_final->fdata_legacy, CD_MFACE));
    const MTFace *mtface = static_cast<const MTFace *>(
        CustomData_get_layer(&modifier->mesh_final->fdata_legacy, CD_MTFACE));

    if (mface && mtface) {
      mtface += num;
      psys_interpolate_uvs(mtface, mface->v4, particle->fuv, r_uv);
      return;
    }
  }

  r_uv[0] = 0.0f;
  r_uv[1] = 0.0f;
}

static const EnumPropertyItem *rna_Particle_Material_itemf(bContext *C,
                                                           PointerRNA *ptr,
                                                           PropertyRNA * /*prop*/,
                                                           bool *r_free)
{

  ParticleSettings *part = reinterpret_cast<ParticleSettings *>(ptr->owner_id);

  /* The context object might not be what we want when doing this from python. */
  Object *ob_found = nullptr;

  if (C) {
    if (Object *ob_context = static_cast<Object *>(CTX_data_pointer_get(C, "object").data)) {
      for (ParticleSystem &psys : ob_context->particlesystem) {
        if (psys.part == part) {
          ob_found = ob_context;
          break;
        }
      }
    }

    if (ob_found == nullptr) {
      /* Iterating over all object is slow, but no better solution exists at the moment. */
      for (Object *ob = CTX_data_main(C)->objects.first(); ob && (ob_found == nullptr);
           ob = static_cast<Object *>(ob->id.next))
      {
        for (ParticleSystem &psys : ob->particlesystem) {
          if (psys.part == part) {
            ob_found = ob;
            break;
          }
        }
      }
    }
  }

  Material *ma;
  EnumPropertyItem *item = nullptr;
  EnumPropertyItem tmp = {0, "", 0, "", ""};
  int totitem = 0;
  int i;

  if (ob_found && ob_found->totcol > 0) {
    for (i = 1; i <= ob_found->totcol; i++) {
      ma = BKE_object_material_get(ob_found, i);
      tmp.value = i;
      tmp.icon = ICON_MATERIAL_DATA;
      if (ma) {
        tmp.name = ma->id.name + 2;
        tmp.identifier = tmp.name;
      }
      else {
        tmp.name = "Default Material";
        tmp.identifier = tmp.name;
      }
      RNA_enum_item_add(&item, &totitem, &tmp);
    }
  }
  else {
    tmp.value = 1;
    tmp.icon = ICON_MATERIAL_DATA;
    tmp.name = "Default Material";
    tmp.identifier = tmp.name;
    RNA_enum_item_add(&item, &totitem, &tmp);
  }

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

static void particle_recalc(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr, short flag)
{
  if (ptr->type == RNA_ParticleSystem) {
    Object *ob = id_cast<Object *>(ptr->owner_id);
    ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);

    psys->recalc = flag;

    DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  }
  else {
    DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY | flag);
  }

  WM_main_add_notifier(NC_OBJECT | ND_PARTICLE | NA_EDITED, nullptr);
}
static void rna_Particle_redo(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  particle_recalc(bmain, scene, ptr, ID_RECALC_PSYS_REDO);
}

static void rna_Particle_redo_dependency(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  DEG_relations_tag_update(bmain);
  rna_Particle_redo(bmain, scene, ptr);
}

static void rna_Particle_redo_count(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  ParticleSettings *part = static_cast<ParticleSettings *>(ptr->data);
  DEG_relations_tag_update(bmain);
  psys_check_group_weights(part);
  particle_recalc(bmain, scene, ptr, ID_RECALC_PSYS_REDO);
}

static void rna_Particle_reset(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  particle_recalc(bmain, scene, ptr, ID_RECALC_PSYS_RESET);
}

static void rna_Particle_reset_dependency(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  DEG_relations_tag_update(bmain);
  rna_Particle_reset(bmain, scene, ptr);
}

static void rna_Particle_change_type(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);

  /* Iterating over all object is slow, but no better solution exists at the moment. */
  for (Object *ob = bmain->objects.first(); ob; ob = static_cast<Object *>(ob->id.next)) {
    for (ParticleSystem &psys : ob->particlesystem) {
      if (psys.part == part) {
        psys_changed_type(ob, &psys);
        psys.recalc |= ID_RECALC_PSYS_RESET;
        DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
      }
    }
  }

  WM_main_add_notifier(NC_OBJECT | ND_PARTICLE | NA_EDITED, nullptr);
  DEG_relations_tag_update(bmain);
}

static void rna_Particle_change_physics_type(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  particle_recalc(bmain, scene, ptr, ID_RECALC_PSYS_RESET | ID_RECALC_PSYS_PHYS);

  ParticleSettings *part = static_cast<ParticleSettings *>(ptr->data);

  if (part->phystype == PART_PHYS_BOIDS && part->boids == nullptr) {
    BoidState *state;

    part->boids = MEM_new<BoidSettings>("Boid Settings");
    boid_default_settings(part->boids);

    state = boid_new_state(part->boids);
    BLI_addtail(&state->rules, boid_new_rule(eBoidRuleType_Separate));
    BLI_addtail(&state->rules, boid_new_rule(eBoidRuleType_Flock));

    (state->rules.first())->flag |= BOIDRULE_CURRENT;

    state->flag |= BOIDSTATE_CURRENT;
    BLI_addtail(&part->boids->states, state);
  }
  else if (part->phystype == PART_PHYS_FLUID && part->fluid == nullptr) {
    part->fluid = MEM_new<SPHFluidSettings>("SPH Fluid Settings");
    BKE_particlesettings_fluid_default_settings(part);
  }

  DEG_relations_tag_update(bmain);
}

static void rna_Particle_redo_child(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  particle_recalc(bmain, scene, ptr, ID_RECALC_PSYS_CHILD);
}

static void rna_Particle_cloth_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_MODIFIER, ob);
}

static ParticleSystem *rna_particle_system_for_target(Object *ob, ParticleTarget *target)
{
  ParticleSystem *psys;
  ParticleTarget *pt;

  for (psys = ob->particlesystem.first(); psys; psys = psys->next) {
    for (pt = psys->targets.first(); pt; pt = pt->next) {
      if (pt == target) {
        return psys;
      }
    }
  }

  return nullptr;
}

static void rna_Particle_target_reset(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  if (ptr->type == RNA_ParticleTarget) {
    Object *ob = id_cast<Object *>(ptr->owner_id);
    ParticleTarget *pt = static_cast<ParticleTarget *>(ptr->data);
    ParticleSystem *kpsys = nullptr, *psys = rna_particle_system_for_target(ob, pt);

    if (ELEM(pt->ob, ob, nullptr)) {
      kpsys = static_cast<ParticleSystem *>(BLI_findlink(&ob->particlesystem, pt->psys - 1));

      if (kpsys) {
        pt->flag |= PTARGET_VALID;
      }
      else {
        pt->flag &= ~PTARGET_VALID;
      }
    }
    else {
      if (pt->ob) {
        kpsys = static_cast<ParticleSystem *>(BLI_findlink(&pt->ob->particlesystem, pt->psys - 1));
      }

      if (kpsys) {
        pt->flag |= PTARGET_VALID;
      }
      else {
        pt->flag &= ~PTARGET_VALID;
      }
    }

    psys->recalc = ID_RECALC_PSYS_RESET;

    DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
    DEG_relations_tag_update(bmain);
  }

  WM_main_add_notifier(NC_OBJECT | ND_PARTICLE | NA_EDITED, nullptr);
}

static void rna_Particle_target_redo(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  if (ptr->type == RNA_ParticleTarget) {
    Object *ob = id_cast<Object *>(ptr->owner_id);
    ParticleTarget *pt = static_cast<ParticleTarget *>(ptr->data);
    ParticleSystem *psys = rna_particle_system_for_target(ob, pt);

    psys->recalc = ID_RECALC_PSYS_REDO;

    DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
    WM_main_add_notifier(NC_OBJECT | ND_PARTICLE | NA_EDITED, nullptr);
  }
}

static void rna_Particle_hair_dynamics_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);

  if (psys && !psys->clmd) {
    psys->clmd = reinterpret_cast<ClothModifierData *>(BKE_modifier_new(eModifierType_Cloth));
    psys->clmd->sim_parms->goalspring = 0.0f;
    psys->clmd->sim_parms->flags |= CLOTH_SIMSETTINGS_FLAG_RESIST_SPRING_COMPRESS;
    psys->clmd->coll_parms->flags &= ~CLOTH_COLLSETTINGS_FLAG_SELF;
    rna_Particle_redo(bmain, scene, ptr);
  }
  else {
    WM_main_add_notifier(NC_OBJECT | ND_PARTICLE | NA_EDITED, nullptr);
  }

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  DEG_relations_tag_update(bmain);
}

static PointerRNA rna_particle_settings_get(PointerRNA *ptr)
{
  ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);
  ParticleSettings *part = psys->part;

  return RNA_id_pointer_create(reinterpret_cast<ID *>(part));
}

static void rna_particle_settings_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);
  int old_type = 0;

  if (psys->part) {
    old_type = psys->part->type;
    id_us_min(&psys->part->id);
  }

  psys->part = static_cast<ParticleSettings *>(value.data);

  if (psys->part) {
    id_us_plus(&psys->part->id);
    psys_check_boid_data(psys);
    if (old_type != psys->part->type) {
      psys_changed_type(ob, psys);
    }
  }
}
static void rna_Particle_abspathtime_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  ParticleSettings *settings = static_cast<ParticleSettings *>(ptr->data);
  float delta = settings->end + settings->lifetime - settings->sta;
  if (settings->draw & PART_ABS_PATH_TIME) {
    settings->path_start = settings->sta + settings->path_start * delta;
    settings->path_end = settings->sta + settings->path_end * delta;
  }
  else {
    settings->path_start = (settings->path_start - settings->sta) / delta;
    settings->path_end = (settings->path_end - settings->sta) / delta;
  }
  rna_Particle_redo(bmain, scene, ptr);
}
static void rna_PartSettings_start_set(PointerRNA *ptr, float value)
{
  ParticleSettings *settings = static_cast<ParticleSettings *>(ptr->data);

  /* check for clipping */
  if (value > settings->end) {
    settings->end = value;
  }

#  if 0
  if (settings->type == PART_REACTOR && value < 1.0) {
    value = 1.0;
  }
  else
#  endif
  if (value < MINAFRAMEF) {
    value = MINAFRAMEF;
  }

  settings->sta = value;
}

static void rna_PartSettings_end_set(PointerRNA *ptr, float value)
{
  ParticleSettings *settings = static_cast<ParticleSettings *>(ptr->data);

  /* check for clipping */
  if (value < settings->sta) {
    settings->sta = value;
  }

  settings->end = value;
}

static void rna_PartSettings_timestep_set(PointerRNA *ptr, float value)
{
  ParticleSettings *settings = static_cast<ParticleSettings *>(ptr->data);

  settings->timetweak = value / 0.04f;
}

static float rna_PartSettings_timestep_get(PointerRNA *ptr)
{
  ParticleSettings *settings = static_cast<ParticleSettings *>(ptr->data);

  return settings->timetweak * 0.04f;
}

static void rna_PartSetting_hairlength_set(PointerRNA *ptr, float value)
{
  ParticleSettings *settings = static_cast<ParticleSettings *>(ptr->data);
  settings->normfac = value / 4.0f;
}

static float rna_PartSetting_hairlength_get(PointerRNA *ptr)
{
  ParticleSettings *settings = static_cast<ParticleSettings *>(ptr->data);
  return settings->normfac * 4.0f;
}

static void rna_PartSetting_linelentail_set(PointerRNA *ptr, float value)
{
  ParticleSettings *settings = static_cast<ParticleSettings *>(ptr->data);
  settings->draw_line[0] = value;
}

static float rna_PartSetting_linelentail_get(PointerRNA *ptr)
{
  ParticleSettings *settings = static_cast<ParticleSettings *>(ptr->data);
  return settings->draw_line[0];
}
static void rna_PartSetting_pathstartend_range(
    PointerRNA *ptr, float *min, float *max, float * /*softmin*/, float * /*softmax*/)
{
  ParticleSettings *settings = static_cast<ParticleSettings *>(ptr->data);

  if (settings->type == PART_HAIR) {
    *min = 0.0f;
    *max = (settings->draw & PART_ABS_PATH_TIME) ? 100.0f : 1.0f;
  }
  else {
    *min = (settings->draw & PART_ABS_PATH_TIME) ? settings->sta : 0.0f;
    *max = (settings->draw & PART_ABS_PATH_TIME) ? MAXFRAMEF : 1.0f;
  }
}
static void rna_PartSetting_linelenhead_set(PointerRNA *ptr, float value)
{
  ParticleSettings *settings = static_cast<ParticleSettings *>(ptr->data);
  settings->draw_line[1] = value;
}

static float rna_PartSetting_linelenhead_get(PointerRNA *ptr)
{
  ParticleSettings *settings = static_cast<ParticleSettings *>(ptr->data);
  return settings->draw_line[1];
}

static bool rna_PartSettings_is_fluid_get(PointerRNA *ptr)
{
  ParticleSettings *part = static_cast<ParticleSettings *>(ptr->data);
  return ELEM(part->type,
              PART_FLUID,
              PART_FLUID_FLIP,
              PART_FLUID_FOAM,
              PART_FLUID_SPRAY,
              PART_FLUID_BUBBLE,
              PART_FLUID_TRACER,
              PART_FLUID_SPRAYFOAM,
              PART_FLUID_SPRAYBUBBLE,
              PART_FLUID_FOAMBUBBLE,
              PART_FLUID_SPRAYFOAMBUBBLE);
}

static void rna_ParticleSettings_use_clump_curve_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  ParticleSettings *part = static_cast<ParticleSettings *>(ptr->data);

  if (part->child_flag & PART_CHILD_USE_CLUMP_CURVE) {
    if (!part->clumpcurve) {
      BKE_particlesettings_clump_curve_init(part);
    }
  }

  rna_Particle_redo_child(bmain, scene, ptr);
}

static void rna_ParticleSettings_use_roughness_curve_update(Main *bmain,
                                                            Scene *scene,
                                                            PointerRNA *ptr)
{
  ParticleSettings *part = static_cast<ParticleSettings *>(ptr->data);

  if (part->child_flag & PART_CHILD_USE_ROUGH_CURVE) {
    if (!part->roughcurve) {
      BKE_particlesettings_rough_curve_init(part);
    }
  }

  rna_Particle_redo_child(bmain, scene, ptr);
}

static void rna_ParticleSettings_use_twist_curve_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  ParticleSettings *part = static_cast<ParticleSettings *>(ptr->data);

  if (part->child_flag & PART_CHILD_USE_TWIST_CURVE) {
    if (!part->twistcurve) {
      BKE_particlesettings_twist_curve_init(part);
    }
  }

  rna_Particle_redo_child(bmain, scene, ptr);
}

static void rna_ParticleSystem_name_set(PointerRNA *ptr, const char *value)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  ParticleSystem *part = static_cast<ParticleSystem *>(ptr->data);

  /* copy the new name into the name slot */
  STRNCPY_UTF8(part->name, value);

  BLI_uniquename(&ob->particlesystem,
                 part,
                 DATA_("ParticleSystem"),
                 '.',
                 offsetof(ParticleSystem, name),
                 sizeof(part->name));
}

static PointerRNA rna_ParticleSystem_active_particle_target_get(PointerRNA *ptr)
{
  ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);
  ParticleTarget *pt = psys->targets.first();

  for (; pt; pt = pt->next) {
    if (pt->flag & PTARGET_CURRENT) {
      return RNA_pointer_create_with_parent(*ptr, RNA_ParticleTarget, pt);
    }
  }
  return {};
}
static void rna_ParticleSystem_active_particle_target_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);
  *min = 0;
  *max = max_ii(0, psys->targets.count() - 1);
}

static int rna_ParticleSystem_active_particle_target_index_get(PointerRNA *ptr)
{
  ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);
  ParticleTarget *pt = psys->targets.first();
  int i = 0;

  for (; pt; pt = pt->next, i++) {
    if (pt->flag & PTARGET_CURRENT) {
      return i;
    }
  }

  return 0;
}

static void rna_ParticleSystem_active_particle_target_index_set(PointerRNA *ptr, int value)
{
  ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);
  ParticleTarget *pt = psys->targets.first();
  int i = 0;

  for (; pt; pt = pt->next, i++) {
    if (i == value) {
      pt->flag |= PTARGET_CURRENT;
    }
    else {
      pt->flag &= ~PTARGET_CURRENT;
    }
  }
}

static size_t rna_ParticleTarget_name_get_impl(PointerRNA *ptr, MutableCStr value)
{
  ParticleTarget *pt = static_cast<ParticleTarget *>(ptr->data);

  if (pt->flag & PTARGET_VALID) {
    ParticleSystem *psys = nullptr;

    if (pt->ob) {
      psys = static_cast<ParticleSystem *>(BLI_findlink(&pt->ob->particlesystem, pt->psys - 1));
    }
    else {
      Object *ob = id_cast<Object *>(ptr->owner_id);
      psys = static_cast<ParticleSystem *>(BLI_findlink(&ob->particlesystem, pt->psys - 1));
    }

    if (psys) {
      int value_len;
      if (pt->ob) {
        value_len = SNPRINTF_RLEN(value, "%s: %s", pt->ob->id.name + 2, psys->name);
      }
      else {
        value_len = STRNCPY_RLEN(value, psys->name);
      }
      return value_len;
    }
  }

  return STRNCPY_RLEN(value, RPT_("Invalid target!"));
}

static void rna_ParticleTarget_name_get(PointerRNA *ptr, char *value)
{
  char value_buf[MAX_ID_NAME + MAX_ID_NAME + 64];
  const size_t value_buf_len = rna_ParticleTarget_name_get_impl(ptr, value_buf);
  memcpy(value, value_buf, value_buf_len + 1);
}

static int rna_ParticleTarget_name_length(PointerRNA *ptr)
{
  char value_buf[MAX_ID_NAME + MAX_ID_NAME + 64];
  return rna_ParticleTarget_name_get_impl(ptr, value_buf);
}

static int particle_id_check(const PointerRNA *ptr)
{
  const ID *id = ptr->owner_id;

  return (GS(id->name) == ID_PA);
}

static std::optional<std::string> rna_SPHFluidSettings_path(const PointerRNA *ptr)
{
  const SPHFluidSettings *fluid = static_cast<SPHFluidSettings *>(ptr->data);

  if (particle_id_check(ptr)) {
    const ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);

    if (part->fluid == fluid) {
      return "fluid";
    }
  }
  return std::nullopt;
}

static bool rna_ParticleSystem_multiple_caches_get(PointerRNA *ptr)
{
  ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);

  return (psys->ptcaches.first() != psys->ptcaches.last());
}
static bool rna_ParticleSystem_editable_get(PointerRNA *ptr)
{
  ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);

  return psys_check_edited(psys);
}
static bool rna_ParticleSystem_edited_get(PointerRNA *ptr)
{
  ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);

  if (psys->part && psys->part->type == PART_HAIR) {
    return (psys->flag & PSYS_EDITED || (psys->edit && psys->edit->edited));
  }
  else {
    return (psys->pointcache->edit && psys->pointcache->edit->edited);
  }
}
static PointerRNA rna_ParticleDupliWeight_active_get(PointerRNA *ptr)
{
  ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);
  ParticleDupliWeight *dw = part->instance_weights.first();

  for (; dw; dw = dw->next) {
    if (dw->flag & PART_DUPLIW_CURRENT) {
      return RNA_pointer_create_with_parent(*ptr, RNA_ParticleDupliWeight, dw);
    }
  }
  return {};
}
static void rna_ParticleDupliWeight_active_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);
  *min = 0;
  *max = max_ii(0, part->instance_weights.count() - 1);
}

static int rna_ParticleDupliWeight_active_index_get(PointerRNA *ptr)
{
  ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);
  ParticleDupliWeight *dw = part->instance_weights.first();
  int i = 0;

  for (; dw; dw = dw->next, i++) {
    if (dw->flag & PART_DUPLIW_CURRENT) {
      return i;
    }
  }

  return 0;
}

static void rna_ParticleDupliWeight_active_index_set(PointerRNA *ptr, int value)
{
  ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);
  ParticleDupliWeight *dw = part->instance_weights.first();
  int i = 0;

  for (; dw; dw = dw->next, i++) {
    if (i == value) {
      dw->flag |= PART_DUPLIW_CURRENT;
    }
    else {
      dw->flag &= ~PART_DUPLIW_CURRENT;
    }
  }
}

static size_t rna_ParticleDupliWeight_name_get_impl(PointerRNA *ptr, MutableCStr value)
{
  ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);
  psys_find_group_weights(part);

  ParticleDupliWeight *dw = static_cast<ParticleDupliWeight *>(ptr->data);

  if (dw->ob) {
    return SNPRINTF_UTF8_RLEN(value, "%s: %i", dw->ob->id.name + 2, dw->count);
  }

  return STRNCPY_UTF8_RLEN(value, "No object");
}

static void rna_ParticleDupliWeight_name_get(PointerRNA *ptr, char *value)
{
  char value_buf[MAX_ID_NAME + 64];
  const size_t value_buf_len = rna_ParticleDupliWeight_name_get_impl(ptr, value_buf);
  memcpy(value, value_buf, value_buf_len + 1);
}

static int rna_ParticleDupliWeight_name_length(PointerRNA *ptr)
{
  char value_buf[MAX_ID_NAME + 64];
  return rna_ParticleDupliWeight_name_get_impl(ptr, value_buf);
}

static const EnumPropertyItem *rna_Particle_type_itemf(bContext * /*C*/,
                                                       PointerRNA *ptr,
                                                       PropertyRNA * /*prop*/,
                                                       bool * /*r_free*/)
{
  ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);

  if (ELEM(part->type, PART_HAIR, PART_EMITTER)) {
    return part_type_items;
  }
  else {
    return part_fluid_type_items;
  }
}

static const EnumPropertyItem *rna_Particle_from_itemf(bContext * /*C*/,
                                                       PointerRNA * /*ptr*/,
                                                       PropertyRNA * /*prop*/,
                                                       bool * /*r_free*/)
{
#  if 0
  if (part->type == PART_REACTOR) {
    return part_reactor_from_items;
  }
#  endif
  return part_from_items;
}

static const EnumPropertyItem *rna_Particle_dist_itemf(bContext * /*C*/,
                                                       PointerRNA *ptr,
                                                       PropertyRNA * /*prop*/,
                                                       bool * /*r_free*/)
{
  ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);

  if (part->type == PART_HAIR) {
    return part_hair_dist_items;
  }
  else {
    return part_dist_items;
  }
}

static const EnumPropertyItem *rna_Particle_draw_as_itemf(bContext * /*C*/,
                                                          PointerRNA *ptr,
                                                          PropertyRNA * /*prop*/,
                                                          bool * /*r_free*/)
{
  ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);

  if (part->type == PART_HAIR) {
    return part_hair_draw_as_items;
  }
  else {
    return part_draw_as_items;
  }
}

static const EnumPropertyItem *rna_Particle_ren_as_itemf(bContext * /*C*/,
                                                         PointerRNA *ptr,
                                                         PropertyRNA * /*prop*/,
                                                         bool * /*r_free*/)
{
  ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);

  if (part->type == PART_HAIR) {
    return part_hair_ren_as_items;
  }
  else {
    return part_ren_as_items;
  }
}

static PointerRNA rna_Particle_field1_get(PointerRNA *ptr)
{
  ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);
  return RNA_pointer_create_with_parent(*ptr, RNA_FieldSettings, part->pd);
}

static PointerRNA rna_Particle_field2_get(PointerRNA *ptr)
{
  ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);
  return RNA_pointer_create_with_parent(*ptr, RNA_FieldSettings, part->pd2);
}

static void psys_vg_name_get__internal(PointerRNA *ptr, char *value, int index)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);
  const ListBaseT<bDeformGroup> *defbase = BKE_object_defgroup_list(ob);

  if (psys->vgroup[index] > 0) {
    bDeformGroup *defGroup = static_cast<bDeformGroup *>(
        BLI_findlink(defbase, psys->vgroup[index] - 1));

    if (defGroup) {
      strcpy(value, defGroup->name);
      return;
    }
  }

  value[0] = '\0';
}
static int psys_vg_name_len__internal(PointerRNA *ptr, int index)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);

  if (psys->vgroup[index] > 0) {
    const ListBaseT<bDeformGroup> *defbase = BKE_object_defgroup_list(ob);
    bDeformGroup *defGroup = static_cast<bDeformGroup *>(
        BLI_findlink(defbase, psys->vgroup[index] - 1));

    if (defGroup) {
      return strlen(defGroup->name);
    }
  }
  return 0;
}
static void psys_vg_name_set__internal(PointerRNA *ptr, const char *value, int index)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);

  if (value[0] == '\0') {
    psys->vgroup[index] = 0;
  }
  else {
    int defgrp_index = BKE_object_defgroup_name_index(ob, value);

    if (defgrp_index == -1) {
      return;
    }

    psys->vgroup[index] = defgrp_index + 1;
  }
}

static std::optional<std::string> rna_ParticleSystem_path(const PointerRNA *ptr)
{
  const ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);
  char name_esc[sizeof(psys->name) * 2];

  BLI_str_escape(name_esc, psys->name);
  return fmt::format("particle_systems[\"{}\"]", name_esc);
}

static void rna_ParticleSettings_mtex_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  ParticleSettings *part = static_cast<ParticleSettings *>(ptr->data);
  rna_iterator_array_begin(
      iter, ptr, static_cast<void *>(part->mtex), sizeof(MTex *), MAX_MTEX, 0, nullptr);
}

static PointerRNA rna_ParticleSettings_active_texture_get(PointerRNA *ptr)
{
  ParticleSettings *part = static_cast<ParticleSettings *>(ptr->data);
  Tex *tex;

  tex = give_current_particle_texture(part);
  return RNA_id_pointer_create(reinterpret_cast<ID *>(tex));
}

static void rna_ParticleSettings_active_texture_set(PointerRNA *ptr,
                                                    PointerRNA value,
                                                    ReportList * /*reports*/)
{
  ParticleSettings *part = static_cast<ParticleSettings *>(ptr->data);

  set_current_particle_texture(part, static_cast<Tex *>(value.data));
}

/* irritating string functions for each index :/ */
static void rna_ParticleVGroup_name_get_0(PointerRNA *ptr, char *value)
{
  psys_vg_name_get__internal(ptr, value, 0);
}
static void rna_ParticleVGroup_name_get_1(PointerRNA *ptr, char *value)
{
  psys_vg_name_get__internal(ptr, value, 1);
}
static void rna_ParticleVGroup_name_get_2(PointerRNA *ptr, char *value)
{
  psys_vg_name_get__internal(ptr, value, 2);
}
static void rna_ParticleVGroup_name_get_3(PointerRNA *ptr, char *value)
{
  psys_vg_name_get__internal(ptr, value, 3);
}
static void rna_ParticleVGroup_name_get_4(PointerRNA *ptr, char *value)
{
  psys_vg_name_get__internal(ptr, value, 4);
}
static void rna_ParticleVGroup_name_get_5(PointerRNA *ptr, char *value)
{
  psys_vg_name_get__internal(ptr, value, 5);
}
static void rna_ParticleVGroup_name_get_6(PointerRNA *ptr, char *value)
{
  psys_vg_name_get__internal(ptr, value, 6);
}
static void rna_ParticleVGroup_name_get_7(PointerRNA *ptr, char *value)
{
  psys_vg_name_get__internal(ptr, value, 7);
}
static void rna_ParticleVGroup_name_get_8(PointerRNA *ptr, char *value)
{
  psys_vg_name_get__internal(ptr, value, 8);
}
static void rna_ParticleVGroup_name_get_9(PointerRNA *ptr, char *value)
{
  psys_vg_name_get__internal(ptr, value, 9);
}
static void rna_ParticleVGroup_name_get_10(PointerRNA *ptr, char *value)
{
  psys_vg_name_get__internal(ptr, value, 10);
}
static void rna_ParticleVGroup_name_get_11(PointerRNA *ptr, char *value)
{
  psys_vg_name_get__internal(ptr, value, 11);
}
static void rna_ParticleVGroup_name_get_12(PointerRNA *ptr, char *value)
{
  psys_vg_name_get__internal(ptr, value, 12);
}

static int rna_ParticleVGroup_name_len_0(PointerRNA *ptr)
{
  return psys_vg_name_len__internal(ptr, 0);
}
static int rna_ParticleVGroup_name_len_1(PointerRNA *ptr)
{
  return psys_vg_name_len__internal(ptr, 1);
}
static int rna_ParticleVGroup_name_len_2(PointerRNA *ptr)
{
  return psys_vg_name_len__internal(ptr, 2);
}
static int rna_ParticleVGroup_name_len_3(PointerRNA *ptr)
{
  return psys_vg_name_len__internal(ptr, 3);
}
static int rna_ParticleVGroup_name_len_4(PointerRNA *ptr)
{
  return psys_vg_name_len__internal(ptr, 4);
}
static int rna_ParticleVGroup_name_len_5(PointerRNA *ptr)
{
  return psys_vg_name_len__internal(ptr, 5);
}
static int rna_ParticleVGroup_name_len_6(PointerRNA *ptr)
{
  return psys_vg_name_len__internal(ptr, 6);
}
static int rna_ParticleVGroup_name_len_7(PointerRNA *ptr)
{
  return psys_vg_name_len__internal(ptr, 7);
}
static int rna_ParticleVGroup_name_len_8(PointerRNA *ptr)
{
  return psys_vg_name_len__internal(ptr, 8);
}
static int rna_ParticleVGroup_name_len_9(PointerRNA *ptr)
{
  return psys_vg_name_len__internal(ptr, 9);
}
static int rna_ParticleVGroup_name_len_10(PointerRNA *ptr)
{
  return psys_vg_name_len__internal(ptr, 10);
}
static int rna_ParticleVGroup_name_len_11(PointerRNA *ptr)
{
  return psys_vg_name_len__internal(ptr, 11);
}
static int rna_ParticleVGroup_name_len_12(PointerRNA *ptr)
{
  return psys_vg_name_len__internal(ptr, 12);
}

static void rna_ParticleVGroup_name_set_0(PointerRNA *ptr, const char *value)
{
  psys_vg_name_set__internal(ptr, value, 0);
}
static void rna_ParticleVGroup_name_set_1(PointerRNA *ptr, const char *value)
{
  psys_vg_name_set__internal(ptr, value, 1);
}
static void rna_ParticleVGroup_name_set_2(PointerRNA *ptr, const char *value)
{
  psys_vg_name_set__internal(ptr, value, 2);
}
static void rna_ParticleVGroup_name_set_3(PointerRNA *ptr, const char *value)
{
  psys_vg_name_set__internal(ptr, value, 3);
}
static void rna_ParticleVGroup_name_set_4(PointerRNA *ptr, const char *value)
{
  psys_vg_name_set__internal(ptr, value, 4);
}
static void rna_ParticleVGroup_name_set_5(PointerRNA *ptr, const char *value)
{
  psys_vg_name_set__internal(ptr, value, 5);
}
static void rna_ParticleVGroup_name_set_6(PointerRNA *ptr, const char *value)
{
  psys_vg_name_set__internal(ptr, value, 6);
}
static void rna_ParticleVGroup_name_set_7(PointerRNA *ptr, const char *value)
{
  psys_vg_name_set__internal(ptr, value, 7);
}
static void rna_ParticleVGroup_name_set_8(PointerRNA *ptr, const char *value)
{
  psys_vg_name_set__internal(ptr, value, 8);
}
static void rna_ParticleVGroup_name_set_9(PointerRNA *ptr, const char *value)
{
  psys_vg_name_set__internal(ptr, value, 9);
}
static void rna_ParticleVGroup_name_set_10(PointerRNA *ptr, const char *value)
{
  psys_vg_name_set__internal(ptr, value, 10);
}
static void rna_ParticleVGroup_name_set_11(PointerRNA *ptr, const char *value)
{
  psys_vg_name_set__internal(ptr, value, 11);
}
static void rna_ParticleVGroup_name_set_12(PointerRNA *ptr, const char *value)
{
  psys_vg_name_set__internal(ptr, value, 12);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_particle_hair_key(BlenderRNA *brna)
{

  rna::StructBuilder srna = rna::add_struct(brna, "ParticleHairKey");
  srna.sdna("HairKey")
      .label("Particle Hair Key")
      .description("Particle key for hair particle system");

  srna.add_float("time", PROP_UNSIGNED)
      .label("Time")
      .description("Relative time of key over hair length");

  srna.add_float("weight", PROP_UNSIGNED)
      .range(0.0, 1.0)
      .label("Weight")
      .description("Weight for cloth simulation");

  srna.add_float_array("co", 3, PROP_TRANSLATION)
      .label("Location (Object Space)")
      .description("Location of the hair key in object space")
      .funcs("rna_ParticleHairKey_location_object_get", "rna_ParticleHairKey_location_object_set");

  srna.add_float_array("co_local", 3, PROP_TRANSLATION)
      .sdna("co")
      .label("Location")
      .description(
          "Location of the hair key in its local coordinate system, "
          "relative to the emitting face");

  /* Aided co func */
  rna::FunctionBuilder func = srna.add_function("co_object", "rna_ParticleHairKey_co_object");
  func.description("Obtain hairkey location with particle and modifier data");
  func.add_pointer("object")
      .struct_type("Object")
      .label("")
      .description("Object")
      .never_null()
      .required();
  func.add_pointer("modifier")
      .struct_type("ParticleSystemModifier")
      .label("")
      .description("Particle modifier")
      .never_null()
      .required();
  func.add_pointer("particle")
      .struct_type("Particle")
      .label("")
      .description("hair particle")
      .never_null()
      .required();
  func.add_float_array("co", 3, PROP_XYZ)
      .label("Co")
      .description("Exported hairkey location")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .function_output();

  func = srna.add_function("co_object_set", "rna_ParticleHairKey_co_object_set");
  func.use_self_id().description("Set hairkey location with particle and modifier data");
  func.add_pointer("object")
      .struct_type("Object")
      .label("")
      .description("Object")
      .never_null()
      .required();
  func.add_pointer("modifier")
      .struct_type("ParticleSystemModifier")
      .label("")
      .description("Particle modifier")
      .never_null()
      .required();
  func.add_pointer("particle")
      .struct_type("Particle")
      .label("")
      .description("hair particle")
      .never_null()
      .required();
  func.add_float_array("co", 3, PROP_XYZ)
      .label("Co")
      .description("Specified hairkey location")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .required();
}

static void rna_def_particle_key(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ParticleKey");
  srna.label("Particle Key").description("Key location for a particle over time");

  srna.add_float_array("location", 3, PROP_TRANSLATION)
      .sdna("co")
      .label("Location")
      .description("Key location");

  srna.add_float_array("velocity", 3, PROP_VELOCITY)
      .sdna("vel")
      .label("Velocity")
      .description("Key velocity");

  srna.add_float_array("rotation", 4, PROP_QUATERNION)
      .sdna("rot")
      .label("Rotation")
      .description("Key rotation quaternion");

  srna.add_float_array("angular_velocity", 3, PROP_VELOCITY)
      .sdna("ave")
      .label("Angular Velocity")
      .description("Key angular velocity");

  srna.add_float("time", PROP_UNSIGNED)
      .label("Time")
      .description("Time of key over the simulation");
}

static void rna_def_child_particle(BlenderRNA *brna)
{
  // PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "ChildParticle");
  srna.label("Child Particle")
      .description("Child particle interpolated from simulated or edited particles");

  // int num, parent;    /* num is face index on the final derived mesh */
  //
  // int pa[4];                /* nearest particles to the child, used for the interpolation */
  // float w[4];               /* interpolation weights for the above particles */
  // float fuv[4], foffset;    /* face vertex weights and offset */
  // float rand[3];
}

static void rna_def_particle(BlenderRNA *brna)
{

  static const EnumPropertyItem alive_items[] = {
      // {PARS_KILLED, "KILLED", 0, "Killed", ""},
      {PARS_DEAD, "DEAD", 0, "Dead", ""},
      {PARS_UNBORN, "UNBORN", 0, "Unborn", ""},
      {PARS_ALIVE, "ALIVE", 0, "Alive", ""},
      {PARS_DYING, "DYING", 0, "Dying", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Particle");
  srna.sdna("ParticleData").label("Particle").description("Particle in a particle system");

  /* Particle State & Previous State */
  srna.add_float_array("location", 3, PROP_TRANSLATION)
      .sdna("state.co")
      .label("Particle Location");

  srna.add_float_array("velocity", 3, PROP_VELOCITY).sdna("state.vel").label("Particle Velocity");

  srna.add_float_array("angular_velocity", 3, PROP_VELOCITY)
      .sdna("state.ave")
      .label("Angular Velocity");

  srna.add_float_array("rotation", 4, PROP_QUATERNION).sdna("state.rot").label("Rotation");

  srna.add_float_array("prev_location", 3, PROP_TRANSLATION)
      .sdna("prev_state.co")
      .label("Previous Particle Location");

  srna.add_float_array("prev_velocity", 3, PROP_VELOCITY)
      .sdna("prev_state.vel")
      .label("Previous Particle Velocity");

  srna.add_float_array("prev_angular_velocity", 3, PROP_VELOCITY)
      .sdna("prev_state.ave")
      .label("Previous Angular Velocity");

  srna.add_float_array("prev_rotation", 4, PROP_QUATERNION)
      .sdna("prev_state.rot")
      .label("Previous Rotation");

  /* Hair & Keyed Keys */

  srna.add_collection("hair_keys")
      .sdna("hair", "totkey")
      .struct_type("ParticleHairKey")
      .label("Hair");

  srna.add_collection("particle_keys")
      .sdna("keys", "totkey")
      .struct_type("ParticleKey")
      .label("Keyed States");

  // float fuv[4], foffset; /* Coordinates on face/edge number "num" and depth along. */
  //                        /* Face normal for volume emission. */

  srna.add_float("birth_time", PROP_TIME)
      .sdna("time")
      // .range(lowerLimitf, upperLimitf)
      .label("Birth Time");

  srna.add_float("lifetime", PROP_TIME)
      // .range(lowerLimitf, upperLimitf)
      .label("Lifetime");

  srna.add_float("die_time", PROP_TIME)
      .sdna("dietime")
      // .range(lowerLimitf, upperLimitf)
      .label("Die Time");

  srna.add_float("size")
      // .range(lowerLimitf, upperLimitf)
      .label("Size");

  // int num; /* index to vert/edge/face */
  // int num_dmcache; /* index to derived mesh data (face) to avoid slow lookups */
  // int pad;
  // int totkey;

  /* flag */
  srna.add_bool("is_exist").sdna_negative("flag", PARS_UNEXIST).editable(false).label("Exists");

  srna.add_bool("is_visible").sdna_negative("flag", PARS_NO_DISP).editable(false).label("Visible");

  srna.add_enum("alive_state").sdna("alive").items(alive_items).label("Alive State");

  // short rt2;

  /* UVs */
  rna::FunctionBuilder func = srna.add_function("uv_on_emitter", "rna_Particle_uv_on_emitter");
  func.description("Obtain UV coordinates for a particle on an evaluated mesh.").use_reports();
  func.add_pointer("modifier")
      .struct_type("ParticleSystemModifier")
      .label("")
      .description("Particle modifier from an evaluated object")
      .never_null()
      .required();
  func.add_float_array("uv", 2, PROP_COORDS).function_output();
}

static void rna_def_particle_dupliweight(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ParticleDupliWeight");
  srna.label("Particle Instance Object Weight")
      .description("Weight of a particle instance object in a collection")
      .sdna("ParticleDupliWeight");

  srna.add_string("name")
      .funcs("rna_ParticleDupliWeight_name_get", "rna_ParticleDupliWeight_name_length")
      .label("Name")
      .description("Particle instance object name")
      .editable(false)
      .name_property();

  srna.add_int("count", PROP_UNSIGNED)
      .range(0, SHRT_MAX)
      .label("Count")
      .description("The number of times this object is repeated with respect to other objects")
      .update("rna_Particle_redo");
}

static void rna_def_fluid_settings(BlenderRNA *brna)
{
  static const EnumPropertyItem sph_solver_items[] = {
      {SPH_SOLVER_DDR,
       "DDR",
       0,
       "Double-Density",
       "An artistic solver with strong surface tension effects (original)"},
      {SPH_SOLVER_CLASSICAL, "CLASSICAL", 0, "Classical", "A more physically-accurate solver"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SPHFluidSettings");
  srna.path_func("rna_SPHFluidSettings_path")
      .label("SPH Fluid Settings")
      .description("Settings for particle fluids physics");

  /* Fluid settings */
  srna.add_enum("solver")
      .sdna("solver")
      .animatable(false)
      .items(sph_solver_items)
      .label("SPH Solver")
      .description("The code used to calculate internal forces on particles")
      .update("rna_Particle_reset");

  srna.add_float("spring_force")
      .sdna("spring_k")
      .range(0.0f, 100.0f)
      .soft_range(0.0f, 10.0f)
      .step(1)
      .label("Spring Force")
      .description("Spring force")
      .update("rna_Particle_reset");

  srna.add_float("fluid_radius")
      .sdna("radius")
      .range(0.0f, 20.0f)
      .soft_range(0.0f, 2.0f)
      .step(1)
      .label("Interaction Radius")
      .description("Fluid interaction radius")
      .update("rna_Particle_reset");

  srna.add_float("rest_length")
      .range(0.0f, 2.0f)
      .label("Rest Length")
      .description("Spring rest length (factor of particle radius)")
      .update("rna_Particle_reset");

  srna.add_bool("use_viscoelastic_springs")
      .sdna("flag", SPH_VISCOELASTIC_SPRINGS)
      .label("Viscoelastic Springs")
      .description("Use viscoelastic springs instead of Hooke's springs")
      .update("rna_Particle_reset");

  srna.add_bool("use_initial_rest_length")
      .sdna("flag", SPH_CURRENT_REST_LENGTH)
      .label("Initial Rest Length")
      .description("Use the initial length as spring rest length instead of 2 * particle size")
      .update("rna_Particle_reset");

  srna.add_float("plasticity")
      .sdna("plasticity_constant")
      .range(0.0f, 100.0f)
      .label("Plasticity")
      .description("How much the spring rest length can change after the elastic limit is crossed")
      .update("rna_Particle_reset");

  srna.add_float("yield_ratio", PROP_FACTOR)
      .sdna("yield_ratio")
      .range(0.0f, 1.0f)
      .label("Elastic Limit")
      .description(
          "How much the spring has to be stretched/compressed in order to change its rest length")
      .update("rna_Particle_reset");

  srna.add_int("spring_frames")
      .range(0.0f, 100.0f)
      .label("Spring Frames")
      .description("Create springs for this number of frames since particles birth (0 is always)")
      .update("rna_Particle_reset");

  /* Viscosity */
  srna.add_float("linear_viscosity")
      .sdna("viscosity_omega")
      .range(0.0f, 100.0f)
      .soft_range(0.0f, 10.0f)
      .step(1)
      .label("Viscosity")
      .description("Linear viscosity")
      .update("rna_Particle_reset");

  srna.add_float("stiff_viscosity")
      .sdna("viscosity_beta")
      .range(0.0f, 100.0f)
      .soft_range(0.0f, 2.0f)
      .step(1)
      .label("Stiff Viscosity")
      .description("Creates viscosity for expanding fluid")
      .update("rna_Particle_reset");

  /* Double density relaxation */
  srna.add_float("stiffness")
      .sdna("stiffness_k")
      .range(0.0f, 1000.0f)
      .soft_range(0.0f, 10.0f)
      .step(1)
      .label("Stiffness")
      .description("How incompressible the fluid is (speed of sound)")
      .update("rna_Particle_reset");

  srna.add_float("repulsion")
      .sdna("stiffness_knear")
      .range(0.0f, 100.0f)
      .soft_range(0.0f, 2.0f)
      .step(1)
      .label("Repulsion Factor")
      .description("How strongly the fluid tries to keep from clustering (factor of stiffness)")
      .update("rna_Particle_reset");

  srna.add_float("rest_density")
      .sdna("rest_density")
      .range(0.0f, 10000.0f)
      .soft_range(0.0f, 2.0f)
      .step(1)
      .label("Rest Density")
      .description("Fluid rest density")
      .update("rna_Particle_reset");

  /* Buoyancy */
  srna.add_float("buoyancy")
      .sdna("buoyancy")
      .range(0.0f, 10.0f)
      .soft_range(0.0f, 1.0f)
      .step(1)
      .label("Buoyancy")
      .description(
          "Artificial buoyancy force in negative gravity direction based on pressure "
          "differences inside the fluid")
      .update("rna_Particle_reset");

  /* Factor flags */

  srna.add_bool("use_factor_repulsion")
      .sdna("flag", SPH_FAC_REPULSION)
      .label("Factor Repulsion")
      .description("Repulsion is a factor of stiffness")
      .update("rna_Particle_reset");

  srna.add_bool("use_factor_density")
      .sdna("flag", SPH_FAC_DENSITY)
      .label("Factor Density")
      .description(
          "Density is calculated as a factor of default density (depends on particle size)")
      .update("rna_Particle_reset");

  srna.add_bool("use_factor_radius")
      .sdna("flag", SPH_FAC_RADIUS)
      .label("Factor Radius")
      .description("Interaction radius is a factor of 4 * particle size")
      .update("rna_Particle_reset");

  srna.add_bool("use_factor_stiff_viscosity")
      .sdna("flag", SPH_FAC_VISCOSITY)
      .label("Factor Stiff Viscosity")
      .description("Stiff viscosity is a factor of normal viscosity")
      .update("rna_Particle_reset");

  srna.add_bool("use_factor_rest_length")
      .sdna("flag", SPH_FAC_REST_LENGTH)
      .label("Factor Rest Length")
      .description("Spring rest length is a factor of 2 * particle size")
      .update("rna_Particle_reset");
}

static void rna_def_particle_settings_mtex(BlenderRNA *brna)
{
  static const EnumPropertyItem texco_items[] = {
      {TEXCO_GLOB, "GLOBAL", 0, "Global", "Use global coordinates for the texture coordinates"},
      {TEXCO_OBJECT,
       "OBJECT",
       0,
       "Object",
       "Use linked object's coordinates for texture coordinates"},
      {TEXCO_UV, "UV", 0, "UV", "Use UV coordinates for texture coordinates"},
      {TEXCO_ORCO,
       "ORCO",
       0,
       "Generated",
       "Use the original undeformed coordinates of the object"},
      {TEXCO_STRAND,
       "STRAND",
       0,
       "Strand / Particle",
       "Use normalized strand texture coordinate (1D) or particle age (X) and trail position (Y)"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_mapping_items[] = {
      {MTEX_FLAT, "FLAT", 0, "Flat", "Map X and Y coordinates directly"},
      {MTEX_CUBE, "CUBE", 0, "Cube", "Map using the normal vector"},
      {MTEX_TUBE, "TUBE", 0, "Tube", "Map with Z as central axis"},
      {MTEX_SPHERE, "SPHERE", 0, "Sphere", "Map with Z as central axis"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_x_mapping_items[] = {
      {0, "NONE", 0, "None", ""},
      {1, "X", 0, "X", ""},
      {2, "Y", 0, "Y", ""},
      {3, "Z", 0, "Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_y_mapping_items[] = {
      {0, "NONE", 0, "None", ""},
      {1, "X", 0, "X", ""},
      {2, "Y", 0, "Y", ""},
      {3, "Z", 0, "Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_z_mapping_items[] = {
      {0, "NONE", 0, "None", ""},
      {1, "X", 0, "X", ""},
      {2, "Y", 0, "Y", ""},
      {3, "Z", 0, "Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ParticleSettingsTextureSlot", "TextureSlot");
  srna.sdna("MTex")
      .label("Particle Settings Texture Slot")
      .description("Texture slot for textures in a Particle Settings data-block");

  srna.add_enum("texture_coords")
      .sdna("texco")
      .items(texco_items)
      .translation_context(BLT_I18NCONTEXT_ID_TEXTURE)
      .label("Texture Coordinates")
      .description("Texture coordinates used to map the texture onto the background")
      .update("rna_Particle_reset_dependency");

  srna.add_pointer("object")
      .sdna("object")
      .struct_type("Object")
      .editable()
      .overridable_library()
      .label("Object")
      .description("Object to use for mapping with Object texture coordinates")
      .update("rna_Particle_reset_dependency");

  srna.add_string("uv_layer")
      .sdna("uvname")
      .label("UV Map")
      .description("UV map to use for mapping with UV texture coordinates")
      .update("rna_Particle_reset");

  srna.add_enum("mapping_x")
      .sdna("projx")
      .items(prop_x_mapping_items)
      .label("X Mapping")
      .update("rna_Particle_reset");

  srna.add_enum("mapping_y")
      .sdna("projy")
      .items(prop_y_mapping_items)
      .label("Y Mapping")
      .update("rna_Particle_reset");

  srna.add_enum("mapping_z")
      .sdna("projz")
      .items(prop_z_mapping_items)
      .label("Z Mapping")
      .update("rna_Particle_reset");

  srna.add_enum("mapping")
      .items(prop_mapping_items)
      .label("Mapping")
      .translation_context(BLT_I18NCONTEXT_ID_IMAGE)
      .update("rna_Particle_reset");

  /* map to */
  srna.add_bool("use_map_time")
      .sdna("mapto", PAMAP_TIME)
      .label("Emission Time")
      .description("Affect the emission time of the particles")
      .update("rna_Particle_reset");

  srna.add_bool("use_map_life")
      .sdna("mapto", PAMAP_LIFE)
      .label("Life Time")
      .description("Affect the life time of the particles")
      .update("rna_Particle_reset");

  srna.add_bool("use_map_density")
      .sdna("mapto", PAMAP_DENS)
      .label("Density")
      .description("Affect the density of the particles")
      .update("rna_Particle_reset");

  srna.add_bool("use_map_size")
      .sdna("mapto", PAMAP_SIZE)
      .label("Size")
      .description("Affect the particle size")
      .update("rna_Particle_reset");

  srna.add_bool("use_map_velocity")
      .sdna("mapto", PAMAP_IVEL)
      .label("Initial Velocity")
      .description("Affect the particle initial velocity")
      .update("rna_Particle_reset");

  srna.add_bool("use_map_field")
      .sdna("mapto", PAMAP_FIELD)
      .label("Force Field")
      .description("Affect the particle force fields")
      .update("rna_Particle_reset");

  srna.add_bool("use_map_gravity")
      .sdna("mapto", PAMAP_GRAVITY)
      .label("Gravity")
      .description("Affect the particle gravity")
      .update("rna_Particle_reset");

  srna.add_bool("use_map_damp")
      .sdna("mapto", PAMAP_DAMP)
      .label("Damp")
      .description("Affect the particle velocity damping")
      .update("rna_Particle_redo_child");

  srna.add_bool("use_map_clump")
      .sdna("mapto", PAMAP_CLUMP)
      .label("Clump")
      .description("Affect the child clumping")
      .update("rna_Particle_reset");

  srna.add_bool("use_map_kink_amp")
      .sdna("mapto", PAMAP_KINK_AMP)
      .label("Kink Amplitude")
      .description("Affect the child kink amplitude")
      .update("rna_Particle_redo_child");

  srna.add_bool("use_map_kink_freq")
      .sdna("mapto", PAMAP_KINK_FREQ)
      .label("Kink Frequency")
      .description("Affect the child kink frequency")
      .update("rna_Particle_redo_child");

  srna.add_bool("use_map_rough")
      .sdna("mapto", PAMAP_ROUGH)
      .label("Rough")
      .description("Affect the child rough")
      .update("rna_Particle_redo_child");

  srna.add_bool("use_map_length")
      .sdna("mapto", PAMAP_LENGTH)
      .label("Length")
      .description("Affect the child hair length")
      .update("rna_Particle_redo_child");

  srna.add_bool("use_map_twist")
      .sdna("mapto", PAMAP_TWIST)
      .label("Twist")
      .description("Affect the child twist")
      .update("rna_Particle_redo_child");

  /* influence factors */
  srna.add_float("time_factor")
      .sdna("timefac")
      .soft_range(0, 1)
      .label("Emission Time Factor")
      .description("Amount texture affects particle emission time")
      .update("rna_Particle_reset");

  srna.add_float("life_factor")
      .sdna("lifefac")
      .soft_range(0, 1)
      .label("Life Time Factor")
      .description("Amount texture affects particle life time")
      .update("rna_Particle_reset");

  srna.add_float("density_factor")
      .sdna("padensfac")
      .soft_range(0, 1)
      .label("Density Factor")
      .description("Amount texture affects particle density")
      .update("rna_Particle_reset");

  srna.add_float("size_factor")
      .sdna("sizefac")
      .soft_range(0, 1)
      .label("Size Factor")
      .description("Amount texture affects physical particle size")
      .update("rna_Particle_reset");

  srna.add_float("velocity_factor")
      .sdna("ivelfac")
      .soft_range(0, 1)
      .label("Velocity Factor")
      .description("Amount texture affects particle initial velocity")
      .update("rna_Particle_reset");

  srna.add_float("field_factor")
      .sdna("fieldfac")
      .soft_range(0, 1)
      .label("Field Factor")
      .description("Amount texture affects particle force fields")
      .update("rna_Particle_reset");

  srna.add_float("gravity_factor")
      .sdna("gravityfac")
      .soft_range(0, 1)
      .label("Gravity Factor")
      .description("Amount texture affects particle gravity")
      .update("rna_Particle_reset");

  srna.add_float("damp_factor")
      .sdna("dampfac")
      .soft_range(0, 1)
      .label("Damp Factor")
      .description("Amount texture affects particle damping")
      .update("rna_Particle_reset");

  srna.add_float("length_factor")
      .sdna("lengthfac")
      .soft_range(0, 1)
      .label("Length Factor")
      .description("Amount texture affects child hair length")
      .update("rna_Particle_redo_child");

  srna.add_float("clump_factor")
      .sdna("clumpfac")
      .soft_range(0, 1)
      .label("Clump Factor")
      .description("Amount texture affects child clump")
      .update("rna_Particle_redo_child");

  srna.add_float("kink_amp_factor")
      .sdna("kinkampfac")
      .soft_range(0, 1)
      .label("Kink Amplitude Factor")
      .description("Amount texture affects child kink amplitude")
      .update("rna_Particle_redo_child");

  srna.add_float("kink_freq_factor")
      .sdna("kinkfac")
      .soft_range(0, 1)
      .label("Kink Frequency Factor")
      .description("Amount texture affects child kink frequency")
      .update("rna_Particle_redo_child");

  srna.add_float("rough_factor")
      .sdna("roughfac")
      .soft_range(0, 1)
      .label("Rough Factor")
      .description("Amount texture affects child roughness")
      .update("rna_Particle_redo_child");

  srna.add_float("twist_factor")
      .sdna("twistfac")
      .soft_range(0, 1)
      .label("Twist Factor")
      .description("Amount texture affects child twist")
      .update("rna_Particle_redo_child");
}

static void rna_def_particle_settings(BlenderRNA *brna)
{
  static const EnumPropertyItem phys_type_items[] = {
      {PART_PHYS_NO, "NO", 0, "None", ""},
      {PART_PHYS_NEWTON, "NEWTON", 0, "Newtonian", ""},
      {PART_PHYS_KEYED, "KEYED", 0, "Keyed", ""},
      {PART_PHYS_BOIDS, "BOIDS", 0, "Boids", ""},
      {PART_PHYS_FLUID, "FLUID", 0, "Fluid", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem rot_mode_items[] = {
      {0, "NONE", 0, "None", ""},
      {PART_ROT_NOR, "NOR", 0, "Normal", ""},
      {PART_ROT_NOR_TAN, "NOR_TAN", 0, "Normal-Tangent", ""},
      {PART_ROT_VEL, "VEL", 0, "Velocity / Hair", ""},
      {PART_ROT_GLOB_X, "GLOB_X", 0, "Global X", ""},
      {PART_ROT_GLOB_Y, "GLOB_Y", 0, "Global Y", ""},
      {PART_ROT_GLOB_Z, "GLOB_Z", 0, "Global Z", ""},
      {PART_ROT_OB_X, "OB_X", 0, "Object X", ""},
      {PART_ROT_OB_Y, "OB_Y", 0, "Object Y", ""},
      {PART_ROT_OB_Z, "OB_Z", 0, "Object Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem ave_mode_items[] = {
      {0, "NONE", 0, "None", ""},
      {PART_AVE_VELOCITY, "VELOCITY", 0, "Velocity", ""},
      {PART_AVE_HORIZONTAL, "HORIZONTAL", 0, "Horizontal", ""},
      {PART_AVE_VERTICAL, "VERTICAL", 0, "Vertical", ""},
      {PART_AVE_GLOBAL_X, "GLOBAL_X", 0, "Global X", ""},
      {PART_AVE_GLOBAL_Y, "GLOBAL_Y", 0, "Global Y", ""},
      {PART_AVE_GLOBAL_Z, "GLOBAL_Z", 0, "Global Z", ""},
      {PART_AVE_RAND, "RAND", 0, "Random", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem react_event_items[] = {
      {PART_EVENT_DEATH, "DEATH", 0, "Death", ""},
      {PART_EVENT_COLLIDE, "COLLIDE", 0, "Collision", ""},
      {PART_EVENT_NEAR, "NEAR", 0, "Proximity", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem child_type_items[] = {
      {0, "NONE", 0, "None", ""},
      {PART_CHILD_PARTICLES, "SIMPLE", 0, "Simple", ""},
      {PART_CHILD_FACES, "INTERPOLATED", 0, "Interpolated", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* TODO: names, tool-tips. */
  static const EnumPropertyItem integrator_type_items[] = {
      {PART_INT_EULER, "EULER", 0, "Euler", ""},
      {PART_INT_VERLET, "VERLET", 0, "Verlet", ""},
      {PART_INT_MIDPOINT, "MIDPOINT", 0, "Midpoint", ""},
      {PART_INT_RK4, "RK4", 0, "RK4", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem kink_type_items[] = {
      {PART_KINK_NO, "NO", 0, "Nothing", ""},
      {PART_KINK_CURL, "CURL", 0, "Curl", ""},
      {PART_KINK_RADIAL, "RADIAL", 0, "Radial", ""},
      {PART_KINK_WAVE, "WAVE", 0, "Wave", ""},
      {PART_KINK_BRAID, "BRAID", 0, "Braid", ""},
      {PART_KINK_SPIRAL, "SPIRAL", 0, "Spiral", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem draw_col_items[] = {
      {PART_DRAW_COL_NONE, "NONE", 0, "None", ""},
      {PART_DRAW_COL_MAT, "MATERIAL", 0, "Material", ""},
      {PART_DRAW_COL_VEL, "VELOCITY", 0, "Velocity", ""},
      {PART_DRAW_COL_ACC, "ACCELERATION", 0, "Acceleration", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ParticleSettings", "ID");
  srna.label("Particle Settings")
      .description("Particle settings, reusable by multiple particle systems")
      .icon(ICON_PARTICLE_DATA);

  rna_def_mtex_common(brna,
                      srna,
                      "rna_ParticleSettings_mtex_begin",
                      "rna_ParticleSettings_active_texture_get",
                      "rna_ParticleSettings_active_texture_set",
                      nullptr,
                      "ParticleSettingsTextureSlot",
                      "ParticleSettingsTextureSlots",
                      "rna_Particle_reset_dependency",
                      nullptr);

  /* Fluid particle type can't be checked from the type value in RNA
   * as it's not shown in the menu. */
  srna.add_bool("is_fluid")
      .editable(false)
      .funcs("rna_PartSettings_is_fluid_get")
      .label("Fluid")
      .description("Particles were created by a fluid simulation");

  /* flag */
  srna.add_bool("use_react_start_end")
      .sdna("flag", PART_REACT_STA_END)
      .animatable(false)
      .label("Start/End")
      .description("Give birth to unreacted particles eventually")
      .update("rna_Particle_reset");

  srna.add_bool("use_react_multiple")
      .sdna("flag", PART_REACT_MULTIPLE)
      .animatable(false)
      .label("Multi React")
      .description("React multiple times")
      .update("rna_Particle_reset");

  srna.add_bool("use_regrow_hair")
      .sdna("flag", PART_HAIR_REGROW)
      .label("Regrow")
      .description("Regrow hair for each frame")
      .update("rna_Particle_redo");

  srna.add_bool("show_unborn")
      .sdna("flag", PART_UNBORN)
      .label("Unborn")
      .description("Show particles before they are emitted")
      .update("rna_Particle_redo");

  srna.add_bool("use_dead")
      .sdna("flag", PART_DIED)
      .label("Died")
      .description("Show particles after they have died")
      .update("rna_Particle_redo");

  srna.add_bool("use_emit_random")
      .sdna("flag", PART_TRAND)
      .animatable(false)
      .label("Random")
      .description("Emit in random order of elements")
      .update("rna_Particle_reset");

  srna.add_bool("use_even_distribution")
      .sdna("flag", PART_EDISTR)
      .animatable(false)
      .label("Even Distribution")
      .description("Use even distribution from faces based on face areas or edge lengths")
      .update("rna_Particle_reset");

  srna.add_bool("use_die_on_collision")
      .sdna("flag", PART_DIE_ON_COL)
      .animatable(false)
      .label("Die on Hit")
      .description("Particles die when they collide with a deflector object")
      .update("rna_Particle_reset");

  srna.add_bool("use_size_deflect")
      .sdna("flag", PART_SIZE_DEFL)
      .animatable(false)
      .label("Size Deflect")
      .description("Use particle's size in deflection")
      .update("rna_Particle_reset");

  srna.add_bool("use_rotations")
      .sdna("flag", PART_ROTATIONS)
      .animatable(false)
      .label("Rotations")
      .description("Calculate particle rotations")
      .update("rna_Particle_reset");

  srna.add_bool("use_dynamic_rotation")
      .sdna("flag", PART_ROT_DYN)
      .animatable(false)
      .label("Dynamic")
      .description("Particle rotations are affected by collisions and effectors")
      .update("rna_Particle_reset");

  srna.add_bool("use_multiply_size_mass")
      .sdna("flag", PART_SIZEMASS)
      .animatable(false)
      .label("Mass from Size")
      .description("Multiply mass by particle size")
      .update("rna_Particle_reset");

  srna.add_bool("use_advanced_hair")
      .sdna_negative("flag", PART_HIDE_ADVANCED_HAIR)
      .animatable(false)
      .label("Advanced")
      .description("Use full physics calculations for growing hair")
      .update("rna_Particle_reset");

  srna.add_bool("lock_boids_to_surface")
      .sdna("flag", PART_BOIDS_2D)
      .label("Boids 2D")
      .description("Constrain boids to a surface")
      .update("rna_Particle_reset");

  srna.add_bool("use_hair_bspline")
      .sdna("flag", PART_HAIR_BSPLINE)
      .label("B-Spline")
      .description("Interpolate hair using B-Splines")
      .update("rna_Particle_redo");

  srna.add_bool("invert_grid")
      .sdna("flag", PART_GRID_INVERT)
      .label("Invert Grid")
      .description("Invert what is considered object and what is not")
      .update("rna_Particle_reset");

  srna.add_bool("hexagonal_grid")
      .sdna("flag", PART_GRID_HEXAGONAL)
      .label("Hexagonal Grid")
      .description("Create the grid in a hexagonal pattern")
      .update("rna_Particle_reset");

  srna.add_bool("apply_effector_to_children")
      .sdna("flag", PART_CHILD_EFFECT)
      .label("Affect Children")
      .description("Apply effectors to children")
      .update("rna_Particle_redo");

  srna.add_bool("create_long_hair_children")
      .sdna("flag", PART_CHILD_LONG_HAIR)
      .label("Long Hair")
      .description("Calculate children that suit long hair well")
      .update("rna_Particle_redo_child");

  srna.add_bool("apply_guide_to_children")
      .sdna("flag", PART_CHILD_GUIDE)
      .label("apply_guide_to_children")
      .update("rna_Particle_redo");

  srna.add_bool("use_self_effect")
      .sdna("flag", PART_SELF_EFFECT)
      .label("Self Effect")
      .description("Particle effectors affect themselves")
      .update("rna_Particle_reset");

  srna.add_enum("type")
      .items(part_type_items)
      .animatable(false)
      .funcs(nullptr, nullptr, "rna_Particle_type_itemf")
      .label("Type")
      .description("Particle type")
      .update("rna_Particle_change_type");

  srna.add_enum("emit_from")
      .sdna("from")
      .items(part_reactor_from_items)
      .animatable(false)
      .funcs(nullptr, nullptr, "rna_Particle_from_itemf")
      .label("Emit From")
      .description("Where to emit particles from")
      .update("rna_Particle_reset");

  srna.add_enum("distribution")
      .sdna("distr")
      .animatable(false)
      .items(part_dist_items)
      .funcs(nullptr, nullptr, "rna_Particle_dist_itemf")
      .label("Distribution")
      .description("How to distribute particles on selected element")
      .update("rna_Particle_reset");

  /* physics modes */
  srna.add_enum("physics_type")
      .sdna("phystype")
      .animatable(false)
      .items(phys_type_items)
      .label("Physics Type")
      .description("Particle physics type")
      .update("rna_Particle_change_physics_type");

  srna.add_enum("rotation_mode")
      .sdna("rotmode")
      .animatable(false)
      .items(rot_mode_items)
      .label("Orientation Axis")
      .description("Particle orientation axis (does not affect Explode modifier's results)")
      .update("rna_Particle_reset");

  srna.add_enum("angular_velocity_mode")
      .sdna("avemode")
      .animatable(false)
      .items(ave_mode_items)
      .label("Angular Velocity Axis")
      .description("What axis is used to change particle rotation with time")
      .update("rna_Particle_reset");

  srna.add_enum("react_event")
      .sdna("reactevent")
      .animatable(false)
      .items(react_event_items)
      .label("React On")
      .description("The event of target particles to react on")
      .update("rna_Particle_reset");

  /* Draw flag. */
  srna.add_bool("show_guide_hairs")
      .sdna("draw", PART_DRAW_GUIDE_HAIRS)
      .label("Guide Hairs")
      .description("Show guide hairs")
      .update("rna_Particle_redo");

  srna.add_bool("show_hair_grid")
      .sdna("draw", PART_DRAW_HAIR_GRID)
      .label("Guide Hairs")
      .description("Show hair simulation grid")
      .update("rna_Particle_redo");

  srna.add_bool("show_velocity")
      .sdna("draw", PART_DRAW_VEL)
      .label("Velocity")
      .description("Show particle velocity")
      .update("rna_Particle_redo");

  srna.add_bool("show_size")
      .sdna("draw", PART_DRAW_SIZE)
      .label("Size")
      .description("Show particle size")
      .update("rna_Particle_redo");

  srna.add_bool("show_health")
      .sdna("draw", PART_DRAW_HEALTH)
      .label("Health")
      .description("Display boid health")
      .update("rna_Particle_redo");

  srna.add_bool("use_absolute_path_time")
      .sdna("draw", PART_ABS_PATH_TIME)
      .label("Absolute Path Time")
      .description("Path timing is in absolute frames")
      .update("rna_Particle_abspathtime_update");

  srna.add_bool("use_parent_particles")
      .sdna("draw", PART_DRAW_PARENT)
      .label("Parents")
      .description("Render parent particles")
      .translation_context(BLT_I18NCONTEXT_ID_PARTICLESETTINGS)
      .update("rna_Particle_redo");

  srna.add_bool("show_number")
      .sdna("draw", PART_DRAW_NUM)
      .label("Number")
      .description("Show particle number")
      .update("rna_Particle_redo");

  srna.add_bool("use_collection_pick_random")
      .sdna("draw", PART_DRAW_RAND_GR)
      .label("Pick Random")
      .description("Pick objects from collection randomly")
      .update("rna_Particle_redo");

  srna.add_bool("use_collection_count")
      .sdna("draw", PART_DRAW_COUNT_GR)
      .label("Use Count")
      .description("Use object multiple times in the same collection")
      .update("rna_Particle_redo_count");

  srna.add_bool("use_global_instance")
      .sdna("draw", PART_DRAW_GLOBAL_OB)
      .label("Global")
      .description("Use object's global coordinates for duplication")
      .update("rna_Particle_redo");

  srna.add_bool("use_rotation_instance")
      .sdna("draw", PART_DRAW_ROTATE_OB)
      .label("Rotation")
      .description(
          "Use object's rotation for duplication (global x-axis is aligned "
          "particle rotation axis)")
      .update("rna_Particle_redo");

  srna.add_bool("use_scale_instance")
      .sdna_negative("draw", PART_DRAW_NO_SCALE_OB)
      .label("Scale")
      .description("Use object's scale for duplication")
      .update("rna_Particle_redo");

  srna.add_bool("use_render_adaptive")
      .sdna("draw", PART_DRAW_REN_ADAPT)
      .label("Adaptive Render")
      .description("Display steps of the particle path")
      .update("rna_Particle_redo");

  srna.add_bool("use_velocity_length")
      .sdna("draw", PART_DRAW_VEL_LENGTH)
      .label("Speed")
      .description("Multiply line length by particle speed")
      .update("rna_Particle_redo");

  srna.add_bool("use_whole_collection")
      .sdna("draw", PART_DRAW_WHOLE_GR)
      .label("Whole Collection")
      .description("Use whole collection at once")
      .update("rna_Particle_redo");

  srna.add_bool("use_strand_primitive")
      .sdna("draw", PART_DRAW_REN_STRAND)
      .label("Strand Render")
      .description("Use the strand primitive for rendering")
      .update("rna_Particle_redo");

  srna.add_enum("display_method")
      .sdna("draw_as")
      .items(part_draw_as_items)
      .funcs(nullptr, nullptr, "rna_Particle_draw_as_itemf")
      .label("Particle Display")
      .description("How particles are displayed in viewport")
      .translation_context(BLT_I18NCONTEXT_ID_PARTICLESETTINGS)
      .update("rna_Particle_redo");

  srna.add_enum("render_type")
      .sdna("ren_as")
      .items(part_ren_as_items)
      .funcs(nullptr, nullptr, "rna_Particle_ren_as_itemf")
      .label("Particle Rendering")
      .description("How particles are rendered")
      .update("rna_Particle_redo");

  srna.add_enum("display_color")
      .sdna("draw_col")
      .items(draw_col_items)
      .label("Display Color")
      .description("Display additional particle data as a color")
      .update("rna_Particle_redo");

  srna.add_float("display_size", PROP_DISTANCE)
      .sdna("draw_size")
      .range(0, 1000)
      .soft_range(0, 100)
      .step(1)
      .precision(-1)
      .label("Display Size")
      .description("Size of particles on viewport")
      .update("rna_Particle_redo");

  srna.add_enum("child_type")
      .sdna("childtype")
      .items(child_type_items)
      .label("Children From")
      .description("Create child particles")
      .update("rna_Particle_redo_child");

  srna.add_int("display_step")
      .sdna("draw_step")
      .range(0, 10)
      .soft_range(0, 7)
      .label("Steps")
      .description("How many steps paths are displayed with (power of 2)")
      .update("rna_Particle_redo");

  srna.add_int("render_step")
      .sdna("ren_step")
      .range(0, 20)
      .soft_range(0, 9)
      .label("Render")
      .description("How many steps paths are rendered with (power of 2)");

  srna.add_int("hair_step")
      .range(2, SHRT_MAX)
      .soft_range(2, 50)
      .animatable(false)
      .label("Segments")
      .description("Number of hair segments")
      .update("rna_Particle_reset");

  srna.add_float("bending_random", PROP_FACTOR)
      .sdna("bending_random")
      .range(0.0f, 1.0f)
      .label("Random Bending Stiffness")
      .description("Random stiffness of hairs")
      .update("rna_Particle_cloth_update");

  /* TODO: not found in UI, read-only? */
  srna.add_int("keys_step")
      .range(0, SHRT_MAX) /* TODO: min,max. */
      .label("Keys Step");

  /* adaptive path rendering */
  srna.add_int("adaptive_angle")
      .sdna("adapt_angle")
      .range(0, 45)
      .label("Degrees")
      .description("How many degrees path has to curve to make another render segment");

  srna.add_int("adaptive_pixel")
      .sdna("adapt_pix")
      .range(0, 50)
      .label("Pixel")
      .description("How many pixels path has to cover to make another render segment");

  srna.add_int("display_percentage", PROP_PERCENTAGE)
      .sdna("disp")
      .range(0, 100)
      .label("Display")
      .description("Percentage of particles to display in 3D view")
      .update("rna_Particle_reset");

  srna.add_int("material")
      .sdna("omat")
      .range(1, 32767)
      .label("Material Index")
      .description("Index of material slot used for rendering particles")
      .update("rna_Particle_redo");

  srna.add_enum("material_slot")
      .sdna("omat")
      .items(rna_enum_dummy_DEFAULT_items)
      .funcs(nullptr, nullptr, "rna_Particle_Material_itemf")
      .label("Material Slot")
      .description("Material slot used for rendering particles")
      .update("rna_Particle_redo");

  srna.add_enum("integrator")
      .items(integrator_type_items)
      .label("Integration")
      .description(
          "Algorithm used to calculate physics, from the fastest to the "
          "most stable and accurate: Midpoint, Euler, Verlet, RK4")
      .update("rna_Particle_reset");

  srna.add_enum("kink")
      .items(kink_type_items)
      .label("Kink")
      .description("Type of periodic offset on the path")
      .translation_context(BLT_I18NCONTEXT_ID_PARTICLESETTINGS)
      .update("rna_Particle_redo_child");

  srna.add_enum("kink_axis")
      .items(rna_enum_axis_xyz_items)
      .label("Axis")
      .description("Which axis to use for offset")
      .update("rna_Particle_redo_child");

  srna.add_float("color_maximum")
      .sdna("color_vec_max")
      .range(0.01f, 100.0f)
      .label("Color Maximum")
      .description("Maximum length of the particle color vector")
      .update("rna_Particle_redo");

  /* general values */
  srna.add_float("frame_start", PROP_TIME)
      .sdna("sta") /* Optional if prop names are the same. */
      .range(MINAFRAMEF, MAXFRAMEF)
      .animatable(false)
      .funcs(nullptr, "rna_PartSettings_start_set")
      .label("Start")
      .description("Frame number to start emitting particles")
      .update("rna_Particle_reset");

  srna.add_float("frame_end", PROP_TIME)
      .sdna("end")
      .range(MINAFRAMEF, MAXFRAMEF)
      .animatable(false)
      .funcs(nullptr, "rna_PartSettings_end_set")
      .label("End")
      .description("Frame number to stop emitting particles")
      .update("rna_Particle_reset");

  srna.add_float("lifetime", PROP_TIME)
      .range(1.0f, MAXFRAMEF)
      .label("Lifetime")
      .description("Life span of the particles")
      .update("rna_Particle_reset");

  srna.add_float("lifetime_random", PROP_FACTOR)
      .sdna("randlife")
      .range(0.0f, 1.0f)
      .label("Random")
      .description("Give the particle life a random variation")
      .update("rna_Particle_reset");

  srna.add_float("time_tweak")
      .sdna("timetweak")
      .range(0.0f, 100.0f)
      .soft_range(0, 10)
      .step(1)
      .label("Tweak")
      .description("A multiplier for physics timestep (1.0 means one frame = 1/25 seconds)")
      .update("rna_Particle_reset");

  srna.add_float("timestep")
      .funcs("rna_PartSettings_timestep_get", "rna_PartSettings_timestep_set")
      .range(0.0001, 100.0)
      .soft_range(0.01, 10)
      .step(1)
      .label("Timestep")
      .description("The simulation timestep per frame (seconds per frame)")
      .update("rna_Particle_reset");

  srna.add_bool("use_adaptive_subframes")
      .sdna("time_flag", PART_TIME_AUTOSF)
      .label("Automatic Subframes")
      .description("Automatically set the number of subframes")
      .update("rna_Particle_reset");

  srna.add_int("subframes")
      .range(0, 1000)
      .label("Subframes")
      .description(
          "Subframes to simulate for improved stability and finer granularity simulations "
          "(dt = timestep / (subframes + 1))")
      .update("rna_Particle_reset");

  srna.add_float("courant_target")
      .range(0.0001, 10)
      .label("Adaptive Subframe Threshold")
      .description(
          "The relative distance a particle can move before requiring more subframes "
          "(target Courant number); 0.01 to 0.3 is the recommended range")
      .update("rna_Particle_reset");

  srna.add_float("jitter_factor")
      .animatable(false)
      .sdna("jitfac")
      .range(0.0f, 2.0f)
      .label("Amount")
      .description("Amount of jitter applied to the sampling")
      .update("rna_Particle_reset");

  srna.add_float("effect_hair", PROP_FACTOR)
      .sdna("eff_hair")
      .range(0.0f, 1.0f)
      .label("Stiffness")
      .description("Hair stiffness for effectors")
      .update("rna_Particle_redo");

  srna.add_int("count", PROP_UNSIGNED)
      .sdna("totpart")
      .animatable(false)
      .soft_range(0, 1000000)
      .label("Number")
      .description("Total number of particles")
      .translation_context(BLT_I18NCONTEXT_AMOUNT)
      .update("rna_Particle_reset");

  srna.add_int("userjit", PROP_UNSIGNED) /* TODO: can we get a better name for userjit? */
      .sdna("userjit")
      .animatable(false)
      .range(0, 1000)
      .label("Particles/Face")
      .description("Emission locations per face (0 = automatic)")
      .update("rna_Particle_reset");

  srna.add_int("grid_resolution", PROP_UNSIGNED)
      .sdna("grid_res")
      .animatable(false)
      .range(1, 250) /* ~15M particles in a cube (ouch!), but could be very usable in a plane */
      .soft_range(1, 50) /* ~100k particles in a cube */
      .label("Resolution")
      .description("The resolution of the particle grid")
      .update("rna_Particle_reset");

  srna.add_float("grid_random", PROP_FACTOR)
      .sdna("grid_rand")
      .range(0.0f, 1.0f)
      .label("Grid Randomness")
      .description("Add random offset to the grid locations")
      .update("rna_Particle_reset");

  srna.add_int("effector_amount", PROP_UNSIGNED)
      /* In theory PROP_ANIMATABLE perhaps should be cleared,
       * but animating this can give some interesting results! */
      .range(0, 10000) /* 10000 effectors will be SLOW, but who knows */
      .soft_range(0, 100)
      .label("Effector Number")
      .description("How many particles are effectors (0 is all particles)")
      .update("rna_Particle_reset");

  /* initial velocity factors */
  srna.add_float("normal_factor", PROP_VELOCITY)
      .sdna("normfac") /* Optional if prop names are the same. */
      .range(-1000.0f, 1000.0f)
      .soft_range(0, 100)
      .step(1)
      .label("Normal")
      .description("Let the surface normal give the particle a starting velocity")
      .update("rna_Particle_reset");

  srna.add_float("object_factor")
      .sdna("obfac")
      .range(-200.0f, 200.0f)
      .soft_range(-1.0f, 1.0f)
      .step(0.1)
      .label("Object Velocity")
      .description("Let the object give the particle a starting velocity")
      .update("rna_Particle_reset");

  srna.add_float("factor_random")
      .sdna("randfac") /* Optional if prop names are the same. */
      .range(0.0f, 200.0f)
      .soft_range(0, 100)
      .step(1)
      .label("Random")
      .description("Give the starting velocity a random variation")
      .update("rna_Particle_reset");

  srna.add_float("particle_factor")
      .sdna("partfac")
      .range(-200.0f, 200.0f)
      .soft_range(-1.0f, 1.0f)
      .step(0.1)
      .label("Particle")
      .description("Let the target particle give the particle a starting velocity")
      .update("rna_Particle_reset");

  srna.add_float("tangent_factor", PROP_VELOCITY)
      .sdna("tanfac")
      .range(-1000.0f, 1000.0f)
      .soft_range(-100, 100)
      .step(1)
      .precision(2)
      .label("Tangent")
      .description("Let the surface tangent give the particle a starting velocity")
      .update("rna_Particle_reset");

  srna.add_float("tangent_phase")
      .sdna("tanphase")
      .range(-1.0f, 1.0f)
      .label("Rotation")
      .description("Rotate the surface tangent")
      .update("rna_Particle_reset");

  srna.add_float("reactor_factor")
      .sdna("reactfac")
      .range(-10.0f, 10.0f)
      .label("Reactor")
      .description(
          "Let the vector away from the target particle's location give the particle "
          "a starting velocity")
      .update("rna_Particle_reset");

  srna.add_float_array("object_align_factor", 3, PROP_VELOCITY)
      .sdna("ob_vel")
      .range(-200.0f, 200.0f)
      .soft_range(-100, 100)
      .step(1)
      .label("Object Aligned")
      .description("Let the emitter object orientation give the particle a starting velocity")
      .update("rna_Particle_reset");

  srna.add_float("angular_velocity_factor")
      .sdna("avefac")
      .range(-200.0f, 200.0f)
      .soft_range(-100, 100)
      .label("Angular Velocity")
      .description("Angular velocity amount (in radians per second)")
      .update("rna_Particle_reset");

  srna.add_float("phase_factor")
      .sdna("phasefac")
      .range(-1.0f, 1.0f)
      .label("Phase")
      .description("Rotation around the chosen orientation axis")
      .update("rna_Particle_reset");

  srna.add_float("rotation_factor_random", PROP_FACTOR)
      .sdna("randrotfac")
      .range(0.0f, 1.0f)
      .label("Random Orientation")
      .description("Randomize particle orientation")
      .update("rna_Particle_reset");

  srna.add_float("phase_factor_random", PROP_FACTOR)
      .sdna("randphasefac")
      .range(0.0f, 2.0f)
      .label("Random Phase")
      .description("Randomize rotation around the chosen orientation axis")
      .update("rna_Particle_reset");

  srna.add_float("hair_length", PROP_DISTANCE)
      .funcs("rna_PartSetting_hairlength_get", "rna_PartSetting_hairlength_set")
      .range(0.0f, 1000.0f)
      .soft_range(0.0f, 10.0f)
      .step(1)
      .label("Hair Length")
      .description("Length of the hair")
      .update("rna_Particle_reset");

  /* physical properties */
  srna.add_float("mass", PROP_MASS)
      .range(0.00000001f, 100000.0f)
      .soft_range(0.01, 100)
      .step(1)
      .precision(4)
      .label("Mass")
      .description("Mass of the particles")
      .update("rna_Particle_reset");

  srna.add_float("particle_size")
      .sdna("size")
      .range(0.001f, 100000.0f)
      .soft_range(0.01, 100)
      .step(1)
      .label("Size")
      .description("The size of the particles")
      .update("rna_Particle_reset");

  srna.add_float("size_random", PROP_FACTOR)
      .sdna("randsize")
      .range(0.0f, 1.0f)
      .label("Random Size")
      .description("Give the particle size a random variation")
      .update("rna_Particle_reset");

  srna.add_pointer("collision_collection")
      .struct_type("Collection")
      .sdna("collision_group")
      .editable()
      .overridable_library()
      .label("Collision Collection")
      .description("Limit colliders to this collection")
      .update("rna_Particle_reset_dependency");

  /* global physical properties */
  srna.add_float("drag_factor", PROP_FACTOR)
      .sdna("dragfac")
      .range(0.0f, 1.0f)
      .label("Drag")
      .description("Amount of air drag")
      .update("rna_Particle_reset");

  srna.add_float("brownian_factor")
      .sdna("brownfac")
      .range(0.0f, 200.0f)
      .soft_range(0, 20)
      .step(1)
      .label("Brownian")
      .description("Amount of random, erratic particle movement")
      .update("rna_Particle_reset");

  srna.add_float("damping", PROP_FACTOR)
      .sdna("dampfac")
      .range(0.0f, 1.0f)
      .label("Damp")
      .description("Amount of damping")
      .update("rna_Particle_reset");

  /* random length */
  srna.add_float("length_random", PROP_FACTOR)
      .sdna("randlength")
      .range(0.0f, 1.0f)
      .label("Random Length")
      .description("Give path length a random variation")
      .update("rna_Particle_redo");

  /* children */

  srna.add_int("child_percent")
      .sdna("child_percent") /* Optional if prop names are the same. */
      .range(0, 100000)
      .soft_range(0, 1000)
      .label("Children Per Parent")
      .description("Number of children per parent")
      .update("rna_Particle_redo_child");

  srna.add_int("rendered_child_count")
      .sdna("child_render_percent")
      .range(0, 100000)
      .soft_range(0, 10000)
      .label("Rendered Children")
      .description("Number of children per parent for rendering");

  srna.add_float("virtual_parents", PROP_FACTOR)
      .sdna("parents")
      .range(0.0f, 1.0f)
      .label("Virtual Parents")
      .description("Relative amount of virtual parents")
      .update("rna_Particle_redo_child");

  srna.add_float("child_size")
      .sdna("childsize")
      .range(0.001f, 100000.0f)
      .soft_range(0.01f, 100.0f)
      .step(0.1)
      .label("Child Size")
      .description("A multiplier for the child particle size")
      .update("rna_Particle_redo_child");

  srna.add_float("child_size_random", PROP_FACTOR)
      .sdna("childrandsize")
      .range(0.0f, 1.0f)
      .label("Random Child Size")
      .description("Random variation to the size of the child particles")
      .update("rna_Particle_redo_child");

  srna.add_float("child_radius", PROP_DISTANCE)
      .sdna("childrad")
      .range(0.0f, 100000.0f)
      .soft_range(0.0f, 10.0f)
      .step(0.1)
      .label("Child Radius")
      .description("Radius of children around parent")
      .update("rna_Particle_redo_child");

  srna.add_float("child_roundness", PROP_FACTOR)
      .sdna("childflat")
      .range(0.0f, 1.0f)
      .label("Child Roundness")
      .description("Roundness of children around parent")
      .update("rna_Particle_redo_child");

  /* clumping */
  srna.add_float("clump_factor")
      .sdna("clumpfac")
      .range(-1.0f, 1.0f)
      .label("Clump")
      .description("Amount of clumping")
      .update("rna_Particle_redo_child");

  srna.add_float("clump_shape")
      .sdna("clumppow")
      .range(-0.999f, 0.999f)
      .label("Shape")
      .description("Shape of clumping")
      .update("rna_Particle_redo_child");

  srna.add_bool("use_clump_curve")
      .sdna("child_flag", PART_CHILD_USE_CLUMP_CURVE)
      .label("Use Clump Curve")
      .description("Use a curve to define clump tapering")
      .update("rna_ParticleSettings_use_clump_curve_update");

  srna.add_pointer("clump_curve")
      .sdna("clumpcurve")
      .struct_type("CurveMapping")
      .editable(false)
      .label("Clump Curve")
      .description("Curve defining clump tapering")
      .update("rna_Particle_redo_child");

  srna.add_bool("use_clump_noise")
      .sdna("child_flag", PART_CHILD_USE_CLUMP_NOISE)
      .label("Use Clump Noise")
      .description("Create random clumps around the parent")
      .update("rna_Particle_redo_child");

  srna.add_float("clump_noise_size")
      .sdna("clump_noise_size")
      .range(0.00001f, 100000.0f)
      .soft_range(0.01f, 10.0f)
      .step(0.1f)
      .label("Clump Noise Size")
      .description("Size of clump noise")
      .update("rna_Particle_redo_child");

  /* kink */
  srna.add_float("kink_amplitude", PROP_DISTANCE)
      .sdna("kink_amp")
      .range(-100000.0f, 100000.0f)
      .soft_range(-10.0f, 10.0f)
      .step(0.1)
      .label("Amplitude")
      .description("The amplitude of the offset")
      .update("rna_Particle_redo_child");

  srna.add_float("kink_amplitude_clump", PROP_FACTOR)
      .sdna("kink_amp_clump")
      .range(0.0f, 1.0f)
      .label("Amplitude Clump")
      .description("How much clump affects kink amplitude")
      .update("rna_Particle_redo_child");

  srna.add_float("kink_amplitude_random", PROP_FACTOR)
      .sdna("kink_amp_random")
      .range(0.0f, 1.0f)
      .label("Amplitude Random")
      .description("Random variation of the amplitude")
      .update("rna_Particle_redo_child");

  srna.add_float("kink_frequency")
      .sdna("kink_freq")
      .range(-100000.0f, 100000.0f)
      .soft_range(-10.0f, 10.0f)
      .step(0.1)
      .label("Frequency")
      .description("The frequency of the offset (1/total length)")
      .update("rna_Particle_redo_child");

  srna.add_float("kink_shape")
      .range(-0.999f, 0.999f)
      .label("Shape")
      .description("Adjust the offset to the beginning/end")
      .update("rna_Particle_redo_child");

  srna.add_float("kink_flat", PROP_FACTOR)
      .range(0.0f, 1.0f)
      .label("Flatness")
      .description("How flat the hairs are")
      .update("rna_Particle_redo_child");

  srna.add_int("kink_extra_steps")
      .range(1, INT_MAX)
      .soft_range(1, 100)
      .label("Extra Steps")
      .description("Extra steps for resolution of special kink features")
      .update("rna_Particle_redo_child");

  srna.add_float("kink_axis_random", PROP_FACTOR)
      .range(0.0f, 1.0f)
      .label("Axis Random")
      .description("Random variation of the orientation")
      .update("rna_Particle_redo_child");

  /* rough */
  srna.add_float("roughness_1")
      .sdna("rough1")
      .range(0.0f, 100000.0f)
      .soft_range(0.0f, 10.0f)
      .step(0.1)
      .label("Roughness 1")
      .description("Amount of location dependent roughness")
      .update("rna_Particle_redo_child");

  srna.add_float("roughness_1_size")
      .sdna("rough1_size")
      .range(0.01f, 100000.0f)
      .soft_range(0.01f, 10.0f)
      .step(0.1)
      .label("Size 1")
      .description("Size of location dependent roughness")
      .update("rna_Particle_redo_child");

  srna.add_float("roughness_2")
      .sdna("rough2")
      .range(0.0f, 100000.0f)
      .soft_range(0.0f, 10.0f)
      .step(0.1)
      .label("Roughness 2")
      .description("Amount of random roughness")
      .update("rna_Particle_redo_child");

  srna.add_float("roughness_2_size")
      .sdna("rough2_size")
      .range(0.01f, 100000.0f)
      .soft_range(0.01f, 10.0f)
      .step(0.1)
      .label("Size 2")
      .description("Size of random roughness")
      .update("rna_Particle_redo_child");

  srna.add_float("roughness_2_threshold", PROP_FACTOR)
      .sdna("rough2_thres")
      .range(0.0f, 1.0f)
      .label("Threshold")
      .description("Amount of particles left untouched by random roughness")
      .update("rna_Particle_redo_child");

  srna.add_float("roughness_endpoint")
      .sdna("rough_end")
      .range(0.0f, 100000.0f)
      .soft_range(0.0f, 10.0f)
      .step(0.1)
      .label("Roughness Endpoint")
      .description("Amount of endpoint roughness")
      .update("rna_Particle_redo_child");

  srna.add_float("roughness_end_shape")
      .sdna("rough_end_shape")
      .range(0.0f, 10.0f)
      .label("Shape")
      .description("Shape of endpoint roughness")
      .update("rna_Particle_redo_child");

  srna.add_bool("use_roughness_curve")
      .sdna("child_flag", PART_CHILD_USE_ROUGH_CURVE)
      .label("Use Roughness Curve")
      .description("Use a curve to define roughness")
      .update("rna_ParticleSettings_use_roughness_curve_update");

  srna.add_pointer("roughness_curve")
      .sdna("roughcurve")
      .struct_type("CurveMapping")
      .editable(false)
      .label("Roughness Curve")
      .description("Curve defining roughness")
      .update("rna_Particle_redo_child");

  srna.add_float("child_length", PROP_FACTOR)
      .sdna("clength")
      .range(0.0f, 1.0f)
      .label("Length")
      .description("Length of child paths")
      .update("rna_Particle_redo_child");

  srna.add_float("child_length_threshold", PROP_FACTOR)
      .sdna("clength_thres")
      .range(0.0f, 1.0f)
      .label("Threshold")
      .description("Amount of particles left untouched by child path length")
      .update("rna_Particle_redo_child");

  /* parting */
  srna.add_float("child_parting_factor", PROP_FACTOR)
      .sdna("parting_fac")
      .range(0.0f, 1.0f)
      .label("Parting Factor")
      .description("Create parting in the children based on parent strands")
      .update("rna_Particle_redo_child");

  srna.add_float("child_parting_min")
      .sdna("parting_min")
      .range(0.0f, 180.0f)
      .label("Parting Minimum")
      .description("Minimum root to tip angle (tip distance/root distance for long hair)")
      .update("rna_Particle_redo_child");

  srna.add_float("child_parting_max")
      .sdna("parting_max")
      .range(0.0f, 180.0f)
      .label("Parting Maximum")
      .description("Maximum root to tip angle (tip distance/root distance for long hair)")
      .update("rna_Particle_redo_child");

  /* branching */
  srna.add_float("branch_threshold", PROP_FACTOR)
      .sdna("branch_thres")
      .range(0.0f, 1.0f)
      .label("Threshold")
      .description("Threshold of branching")
      .update("rna_Particle_redo_child");

  /* drawing stuff */
  srna.add_float("line_length_tail")
      .funcs("rna_PartSetting_linelentail_get", "rna_PartSetting_linelentail_set")
      .range(0.0f, 100000.0f)
      .soft_range(0.0f, 10.0f)
      .step(0.1)
      .label("Tail")
      .description("Length of the line's tail")
      .update("rna_Particle_redo");

  srna.add_float("line_length_head")
      .funcs("rna_PartSetting_linelenhead_get", "rna_PartSetting_linelenhead_set")
      .range(0.0f, 100000.0f)
      .soft_range(0.0f, 10.0f)
      .step(0.1)
      .label("Head")
      .description("Length of the line's head")
      .update("rna_Particle_redo");

  srna.add_float("path_start")
      .sdna("path_start")
      .funcs(nullptr, nullptr, "rna_PartSetting_pathstartend_range")
      .label("Path Start")
      .description("Starting time of path")
      .update("rna_Particle_redo");

  srna.add_float("path_end")
      .sdna("path_end")
      .funcs(nullptr, nullptr, "rna_PartSetting_pathstartend_range")
      .label("Path End")
      .description("End time of path")
      .update("rna_Particle_redo");

  srna.add_int("trail_count")
      .sdna("trail_count")
      .range(1, 100000)
      .soft_range(1, 100)
      .label("Trail Count")
      .description("Number of trail particles")
      .update("rna_Particle_redo");

  /* keyed particles */
  srna.add_int("keyed_loops")
      .sdna("keyed_loops")
      .range(1.0f, 10000.0f)
      .soft_range(1.0f, 100.0f)
      .label("Loop Count")
      .description("Number of times the keys are looped")
      .update("rna_Particle_redo");

  /* Evaluated mesh support. */
  srna.add_bool("use_modifier_stack")
      .sdna("use_modifier_stack")
      .label("Use Modifier Stack")
      .description(
          "Emit particles from mesh with modifiers applied "
          "(must use same subdivision surface level for viewport and render for correct results)")
      .update("rna_Particle_change_type");

  /* draw objects & collections */
  srna.add_pointer("instance_collection")
      .sdna("instance_collection")
      .struct_type("Collection")
      .editable()
      .id_refcount()
      .overridable_library()
      .label("Instance Collection")
      .description("Show objects in this collection in place of particles")
      .update("rna_Particle_redo_count");

  srna.add_collection("instance_weights")
      .sdna("instance_weights")
      .struct_type("ParticleDupliWeight")
      .label("Instance Collection Weights")
      .description("Weights for all of the objects in the instance collection");

  srna.add_pointer("active_instanceweight")
      .struct_type("ParticleDupliWeight")
      .funcs("rna_ParticleDupliWeight_active_get")
      .label("Active Instance Object");

  srna.add_int("active_instanceweight_index", PROP_UNSIGNED)
      .funcs("rna_ParticleDupliWeight_active_index_get",
             "rna_ParticleDupliWeight_active_index_set",
             "rna_ParticleDupliWeight_active_index_range")
      .label("Active Instance Object Index");

  srna.add_pointer("instance_object")
      .struct_type("Object")
      .editable()
      .overridable_library()
      .label("Instance Object")
      .description("Show this object in place of particles")
      .update("rna_Particle_redo_dependency");

  /* boids */
  srna.add_pointer("boids").struct_type("BoidSettings").editable(false).label("Boid Settings");

  /* Fluid particles */
  srna.add_pointer("fluid")
      .struct_type("SPHFluidSettings")
      .editable(false)
      .label("SPH Fluid Settings");

  /* Effector weights */
  srna.add_pointer("effector_weights")
      .struct_type("EffectorWeights")
      .editable(false)
      .overridable_library()
      .label("Effector Weights");

  /* animation here? */
  rna_def_animdata_common(srna);

  srna.add_pointer("force_field_1")
      .sdna("pd")
      .struct_type("FieldSettings")
      .funcs("rna_Particle_field1_get")
      .overridable_library()
      .label("Force Field 1");

  srna.add_pointer("force_field_2")
      .sdna("pd2")
      .struct_type("FieldSettings")
      .funcs("rna_Particle_field2_get")
      .overridable_library()
      .label("Force Field 2");

  /* twist */
  srna.add_float("twist")
      .range(-100000.0f, 100000.0f)
      .soft_range(-10.0f, 10.0f)
      .step(0.1)
      .label("Twist")
      .description("Number of turns around parent along the strand")
      .update("rna_Particle_redo_child");

  srna.add_bool("use_twist_curve")
      .sdna("child_flag", PART_CHILD_USE_TWIST_CURVE)
      .label("Use Twist Curve")
      .description("Use a curve to define twist")
      .update("rna_ParticleSettings_use_twist_curve_update");

  srna.add_pointer("twist_curve")
      .sdna("twistcurve")
      .struct_type("CurveMapping")
      .editable(false)
      .label("Twist Curve")
      .description("Curve defining twist")
      .update("rna_Particle_redo_child");

  /* hair shape */
  srna.add_bool("use_close_tip")
      .sdna("shape_flag", PART_SHAPE_CLOSE_TIP)
      .label("Close Tip")
      .description("Set tip radius to zero")
      .update("rna_Particle_redo"); /* TODO: Only need to tell the render engine to update. */

  srna.add_float("shape", PROP_FACTOR)
      .range(-1.0f, 1.0f)
      .label("Shape")
      .description("Strand shape parameter")
      .update("rna_Particle_redo"); /* TODO: Only need to tell the render engine to update. */

  srna.add_float("root_radius", PROP_DISTANCE)
      .sdna("rad_root")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 10.0f)
      .step(0.1)
      .precision(2)
      .label("Root Diameter")
      .description("Strand diameter width at the root")
      .update("rna_Particle_redo"); /* TODO: Only need to tell the render engine to update. */

  srna.add_float("tip_radius", PROP_DISTANCE)
      .sdna("rad_tip")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 10.0f)
      .step(0.1)
      .precision(2)
      .label("Tip Diameter")
      .description("Strand diameter width at the tip")
      .update("rna_Particle_redo"); /* TODO: Only need to tell the render engine to update. */

  srna.add_float("radius_scale")
      .sdna("rad_scale")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 10.0f)
      .step(0.1)
      .precision(2)
      .label("Diameter Scale")
      .description("Multiplier of diameter properties")
      .update("rna_Particle_redo"); /* TODO: Only need to tell the render engine to update. */
}

static void rna_def_particle_target(BlenderRNA *brna)
{
  static const EnumPropertyItem mode_items[] = {
      {PTARGET_MODE_FRIEND, "FRIEND", 0, "Friend", ""},
      {PTARGET_MODE_NEUTRAL, "NEUTRAL", 0, "Neutral", ""},
      {PTARGET_MODE_ENEMY, "ENEMY", 0, "Enemy", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ParticleTarget");
  srna.label("Particle Target").description("Target particle system");

  srna.add_string("name")
      .funcs("rna_ParticleTarget_name_get", "rna_ParticleTarget_name_length")
      .label("Name")
      .description("Particle target name")
      .editable(false)
      .name_property();

  srna.add_pointer("object")
      .sdna("ob")
      .editable()
      .overridable_library()
      .label("Target Object")
      .description("The object that has the target particle system (empty if same object)")
      .update("rna_Particle_target_reset");

  srna.add_int("system", PROP_UNSIGNED)
      .sdna("psys")
      .range(1, INT_MAX)
      .label("Target Particle System")
      .description("The index of particle system on the target object")
      .update("rna_Particle_target_reset");

  srna.add_float("time", PROP_TIME)
      .sdna("time")
      .range(0.0, MAXFRAMEF)
      .label("Time")
      .update("rna_Particle_target_redo");

  srna.add_float("duration")
      .sdna("duration")
      .range(0.0, MAXFRAMEF)
      .label("Duration")
      .update("rna_Particle_target_redo");

  srna.add_bool("is_valid")
      .sdna("flag", PTARGET_VALID)
      .animatable(false)
      .label("Valid")
      .description("Keyed particles target is valid");

  srna.add_enum("alliance")
      .sdna("mode")
      .items(mode_items)
      .animatable(false)
      .label("Mode")
      .update("rna_Particle_target_reset");
}
static void rna_def_particle_system(BlenderRNA *brna)
{
  rna::FunctionBuilder func;

  rna::StructBuilder srna = rna::add_struct(brna, "ParticleSystem");
  srna.label("Particle System")
      .description("Particle system in an object")
      .icon(ICON_PARTICLE_DATA);

  srna.add_string("name")
      .label("Name")
      .description("Particle system name")
      .update(NC_OBJECT | ND_MODIFIER | NA_RENAME)
      .funcs(nullptr, nullptr, "rna_ParticleSystem_name_set")
      .name_property();

  RNA_define_lib_overridable(true);

  /* access to particle settings is redirected through functions */
  /* to allow proper id-buttons functionality */
  srna.add_pointer("settings")
      // .sdna("part")
      .struct_type("ParticleSettings")
      .editable()
      .never_null()
      .id_refcount()
      .funcs("rna_particle_settings_get", "rna_particle_settings_set")
      .label("Settings")
      .description("Particle system settings")
      .update("rna_Particle_reset_dependency");

  srna.add_collection("particles")
      .sdna("particles", "totpart")
      .struct_type("Particle")
      .override_no_comparison()
      .label("Particles")
      .description("Particles generated by the particle system");

  srna.add_collection("child_particles")
      .sdna("child", "totchild")
      .struct_type("ChildParticle")
      .override_no_comparison()
      .label("Child Particles")
      .description("Child particles generated by the particle system");

  srna.add_int("seed", PROP_UNSIGNED)
      .label("Seed")
      .description("Offset in the random number table, to get a different randomized result")
      .update("rna_Particle_reset");

  srna.add_int("child_seed", PROP_UNSIGNED)
      .label("Child Seed")
      .description(
          "Offset in the random number table for child particles, to get a different "
          "randomized result")
      .update("rna_Particle_redo_child");

  /* hair */
  srna.add_bool("is_global_hair")
      .sdna("flag", PSYS_GLOBAL_HAIR)
      .editable(false)
      .label("Global Hair")
      .description("Hair keys are in global coordinate space");

  srna.add_bool("use_hair_dynamics")
      .sdna("flag", PSYS_HAIR_DYNAMICS)
      .label("Hair Dynamics")
      .description("Enable hair dynamics using cloth simulation")
      .update("rna_Particle_hair_dynamics_update");

  srna.add_pointer("cloth")
      .sdna("clmd")
      .struct_type("ClothModifier")
      .never_null()
      .editable(false)
      .label("Cloth")
      .description("Cloth dynamics for hair");

  /* reactor */
  srna.add_pointer("reactor_target_object")
      .sdna("target_ob")
      .editable()
      .label("Reactor Target Object")
      .description(
          "For reactor systems, the object that has the target particle system "
          "(empty if same object)")
      .update("rna_Particle_reset");

  srna.add_int("reactor_target_particle_system", PROP_UNSIGNED)
      .sdna("target_psys")
      .range(1, SHRT_MAX)
      .label("Reactor Target Particle System")
      .description("For reactor systems, index of particle system on the target object")
      .update("rna_Particle_reset");

  /* keyed */
  srna.add_bool("use_keyed_timing")
      .sdna("flag", PSYS_KEYED_TIMING)
      .animatable(false)
      .label("Keyed Timing")
      .description("Use key times")
      .update("rna_Particle_redo");

  srna.add_collection("targets")
      .struct_type("ParticleTarget")
      .label("Targets")
      .description("Target particle systems");

  srna.add_pointer("active_particle_target")
      .struct_type("ParticleTarget")
      .funcs("rna_ParticleSystem_active_particle_target_get")
      .label("Active Particle Target");

  srna.add_int("active_particle_target_index", PROP_UNSIGNED)
      .funcs("rna_ParticleSystem_active_particle_target_index_get",
             "rna_ParticleSystem_active_particle_target_index_set",
             "rna_ParticleSystem_active_particle_target_index_range")
      .label("Active Particle Target Index");

  /* vertex groups */

  /* NOTE: internally store as ints, access as strings. */
#  if 0 /* int access. works ok but isn't useful for the UI */
  srna.add_int("vertex_group_density")
      .sdna("vgroup[0]")
      .label("Vertex Group Density")
      .description("Vertex group to control density")
      .update("rna_Particle_reset");
#  endif

  srna.add_string("vertex_group_density")
      .funcs("rna_ParticleVGroup_name_get_0",
             "rna_ParticleVGroup_name_len_0",
             "rna_ParticleVGroup_name_set_0")
      .label("Vertex Group Density")
      .description("Vertex group to control density")
      .update("rna_Particle_reset");

  srna.add_bool("invert_vertex_group_density")
      .sdna("vg_neg", (1 << PSYS_VG_DENSITY))
      .label("Vertex Group Density Negate")
      .description("Negate the effect of the density vertex group")
      .update("rna_Particle_reset");

  srna.add_string("vertex_group_velocity")
      .funcs("rna_ParticleVGroup_name_get_1",
             "rna_ParticleVGroup_name_len_1",
             "rna_ParticleVGroup_name_set_1")
      .label("Vertex Group Velocity")
      .description("Vertex group to control velocity")
      .update("rna_Particle_reset");

  srna.add_bool("invert_vertex_group_velocity")
      .sdna("vg_neg", (1 << PSYS_VG_VEL))
      .label("Vertex Group Velocity Negate")
      .description("Negate the effect of the velocity vertex group")
      .update("rna_Particle_reset");

  srna.add_string("vertex_group_length")
      .funcs("rna_ParticleVGroup_name_get_2",
             "rna_ParticleVGroup_name_len_2",
             "rna_ParticleVGroup_name_set_2")
      .label("Vertex Group Length")
      .description("Vertex group to control length")
      .update("rna_Particle_redo");

  srna.add_bool("invert_vertex_group_length")
      .sdna("vg_neg", (1 << PSYS_VG_LENGTH))
      .label("Vertex Group Length Negate")
      .description("Negate the effect of the length vertex group")
      .update("rna_Particle_redo");

  srna.add_string("vertex_group_clump")
      .funcs("rna_ParticleVGroup_name_get_3",
             "rna_ParticleVGroup_name_len_3",
             "rna_ParticleVGroup_name_set_3")
      .label("Vertex Group Clump")
      .description("Vertex group to control clump")
      .update("rna_Particle_redo_child");

  srna.add_bool("invert_vertex_group_clump")
      .sdna("vg_neg", (1 << PSYS_VG_CLUMP))
      .label("Vertex Group Clump Negate")
      .description("Negate the effect of the clump vertex group")
      .update("rna_Particle_redo_child");

  srna.add_string("vertex_group_kink")
      .funcs("rna_ParticleVGroup_name_get_4",
             "rna_ParticleVGroup_name_len_4",
             "rna_ParticleVGroup_name_set_4")
      .label("Vertex Group Kink")
      .description("Vertex group to control kink")
      .update("rna_Particle_redo_child");

  srna.add_bool("invert_vertex_group_kink")
      .sdna("vg_neg", (1 << PSYS_VG_KINK))
      .label("Vertex Group Kink Negate")
      .description("Negate the effect of the kink vertex group")
      .update("rna_Particle_redo_child");

  srna.add_string("vertex_group_roughness_1")
      .funcs("rna_ParticleVGroup_name_get_5",
             "rna_ParticleVGroup_name_len_5",
             "rna_ParticleVGroup_name_set_5")
      .label("Vertex Group Roughness 1")
      .description("Vertex group to control roughness 1")
      .update("rna_Particle_redo_child");

  srna.add_bool("invert_vertex_group_roughness_1")
      .sdna("vg_neg", (1 << PSYS_VG_ROUGH1))
      .label("Vertex Group Roughness 1 Negate")
      .description("Negate the effect of the roughness 1 vertex group")
      .update("rna_Particle_redo_child");

  srna.add_string("vertex_group_roughness_2")
      .funcs("rna_ParticleVGroup_name_get_6",
             "rna_ParticleVGroup_name_len_6",
             "rna_ParticleVGroup_name_set_6")
      .label("Vertex Group Roughness 2")
      .description("Vertex group to control roughness 2")
      .update("rna_Particle_redo_child");

  srna.add_bool("invert_vertex_group_roughness_2")
      .sdna("vg_neg", (1 << PSYS_VG_ROUGH2))
      .label("Vertex Group Roughness 2 Negate")
      .description("Negate the effect of the roughness 2 vertex group")
      .update("rna_Particle_redo_child");

  srna.add_string("vertex_group_roughness_end")
      .funcs("rna_ParticleVGroup_name_get_7",
             "rna_ParticleVGroup_name_len_7",
             "rna_ParticleVGroup_name_set_7")
      .label("Vertex Group Roughness End")
      .description("Vertex group to control roughness end")
      .update("rna_Particle_redo_child");

  srna.add_bool("invert_vertex_group_roughness_end")
      .sdna("vg_neg", (1 << PSYS_VG_ROUGHE))
      .label("Vertex Group Roughness End Negate")
      .description("Negate the effect of the roughness end vertex group")
      .update("rna_Particle_redo_child");

  srna.add_string("vertex_group_size")
      .funcs("rna_ParticleVGroup_name_get_8",
             "rna_ParticleVGroup_name_len_8",
             "rna_ParticleVGroup_name_set_8")
      .label("Vertex Group Size")
      .description("Vertex group to control size")
      .update("rna_Particle_reset");

  srna.add_bool("invert_vertex_group_size")
      .sdna("vg_neg", (1 << PSYS_VG_SIZE))
      .label("Vertex Group Size Negate")
      .description("Negate the effect of the size vertex group")
      .update("rna_Particle_reset");

  srna.add_string("vertex_group_tangent")
      .funcs("rna_ParticleVGroup_name_get_9",
             "rna_ParticleVGroup_name_len_9",
             "rna_ParticleVGroup_name_set_9")
      .label("Vertex Group Tangent")
      .description("Vertex group to control tangent")
      .update("rna_Particle_reset");

  srna.add_bool("invert_vertex_group_tangent")
      .sdna("vg_neg", (1 << PSYS_VG_TAN))
      .label("Vertex Group Tangent Negate")
      .description("Negate the effect of the tangent vertex group")
      .update("rna_Particle_reset");

  srna.add_string("vertex_group_rotation")
      .funcs("rna_ParticleVGroup_name_get_10",
             "rna_ParticleVGroup_name_len_10",
             "rna_ParticleVGroup_name_set_10")
      .label("Vertex Group Rotation")
      .description("Vertex group to control rotation")
      .update("rna_Particle_reset");

  srna.add_bool("invert_vertex_group_rotation")
      .sdna("vg_neg", (1 << PSYS_VG_ROT))
      .label("Vertex Group Rotation Negate")
      .description("Negate the effect of the rotation vertex group")
      .update("rna_Particle_reset");

  srna.add_string("vertex_group_field")
      .funcs("rna_ParticleVGroup_name_get_11",
             "rna_ParticleVGroup_name_len_11",
             "rna_ParticleVGroup_name_set_11")
      .label("Vertex Group Field")
      .description("Vertex group to control field")
      .update("rna_Particle_reset");

  srna.add_bool("invert_vertex_group_field")
      .sdna("vg_neg", (1 << PSYS_VG_EFFECTOR))
      .label("Vertex Group Field Negate")
      .description("Negate the effect of the field vertex group")
      .update("rna_Particle_reset");

  srna.add_string("vertex_group_twist")
      .funcs("rna_ParticleVGroup_name_get_12",
             "rna_ParticleVGroup_name_len_12",
             "rna_ParticleVGroup_name_set_12")
      .label("Vertex Group Twist")
      .description("Vertex group to control twist")
      .update("rna_Particle_redo_child");

  srna.add_bool("invert_vertex_group_twist")
      .sdna("vg_neg", (1 << PSYS_VG_TWIST))
      .label("Vertex Group Twist Negate")
      .description("Negate the effect of the twist vertex group")
      .update("rna_Particle_redo_child");

  /* pointcache */
  srna.add_pointer("point_cache")
      .never_null()
      .sdna("pointcache")
      .struct_type("PointCache")
      .label("Point Cache");

  srna.add_bool("has_multiple_caches")
      .funcs("rna_ParticleSystem_multiple_caches_get")
      .editable(false)
      .label("Multiple Caches")
      .description("Particle system has multiple point caches");

  /* offset ob */
  srna.add_pointer("parent")
      .sdna("parent")
      .editable()
      .overridable_library()
      .label("Parent")
      .description("Use this object's coordinate system instead of global coordinate system")
      .update("rna_Particle_redo");

  /* hair or cache editing */
  srna.add_bool("is_editable")
      .funcs("rna_ParticleSystem_editable_get")
      .editable(false)
      .label("Editable")
      .description("Particle system can be edited in particle mode");

  srna.add_bool("is_edited")
      .funcs("rna_ParticleSystem_edited_get")
      .editable(false)
      .label("Edited")
      .description("Particle system has been edited in particle mode");

  /* Read-only: this is calculated internally. Changing it would only affect
   * the next time-step. The user should change ParticlSettings.subframes or
   * ParticleSettings.courant_target instead. */
  srna.add_float("dt_frac")
      .range(1.0f / 101.0f, 1.0f)
      .label("Timestep")
      .description("The current simulation time step size, as a fraction of a frame")
      .editable(false);

  RNA_define_lib_overridable(false);

  srna.path_func("rna_ParticleSystem_path");

  /* extract cached hair location data */
  func = srna.add_function("co_hair", "BKE_particle_co_hair");
  func.description("Obtain cache hair data");
  func.add_pointer("object")
      .struct_type("Object")
      .label("")
      .description("Object")
      .never_null()
      .required();
  func.add_int("particle_no").label("Particle no").range(INT_MIN, INT_MAX);
  func.add_int("step").label("step no").range(INT_MIN, INT_MAX);
  func.add_float_array("co", 3, PROP_XYZ)
      .label("Co")
      .description("Exported hairkey location")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1e4, 1e4)
      .step(1)
      .function_output();

  /* extract hair UVs */
  func = srna.add_function("uv_on_emitter", "BKE_particle_uv_on_emitter");
  func.description("Obtain uv for all particles").use_reports();
  func.add_pointer("modifier")
      .struct_type("ParticleSystemModifier")
      .label("")
      .description("Particle modifier")
      .never_null()
      .required();
  func.add_pointer("particle")
      .struct_type("Particle")
      .label("")
      .description("Particle")
      .never_null()
      .required();
  func.add_int("particle_no").label("Particle no").range(INT_MIN, INT_MAX);
  func.add_int("uv_no").label("UV no").range(INT_MIN, INT_MAX);
  func.add_float_array("uv", 2, PROP_COORDS).function_output();

  /* Extract hair vertex-colors. */
  func = srna.add_function("mcol_on_emitter", "BKE_particle_mcol_on_emitter");
  func.use_reports().description("Obtain mcol for all particles");
  func.add_pointer("modifier")
      .struct_type("ParticleSystemModifier")
      .label("")
      .description("Particle modifier")
      .never_null()
      .required();
  func.add_pointer("particle")
      .struct_type("Particle")
      .label("")
      .description("Particle")
      .never_null()
      .required();
  func.add_int("particle_no").label("Particle no").range(INT_MIN, INT_MAX);
  func.add_int("vcol_no").label("vcol no").range(INT_MIN, INT_MAX);
  func.add_float_array("mcol", 3, PROP_COLOR).function_output();
}

void RNA_def_particle(BlenderRNA *brna)
{
  rna_def_particle_target(brna);
  rna_def_fluid_settings(brna);
  rna_def_particle_hair_key(brna);
  rna_def_particle_key(brna);

  rna_def_child_particle(brna);
  rna_def_particle(brna);
  rna_def_particle_dupliweight(brna);
  rna_def_particle_system(brna);
  rna_def_particle_settings_mtex(brna);
  rna_def_particle_settings(brna);
}

}  // namespace blender

#endif
