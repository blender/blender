/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <algorithm>
#include <climits>
#include <cstdlib>

#include "DNA_cloth_types.h"

#include "BLI_math_base_c.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh"

#include "BKE_modifier.hh"

#include "SIM_mass_spring.h"

#include "WM_api.hh"
#include "WM_types.hh"

#ifdef RNA_RUNTIME

#  include <algorithm>

#  include <fmt/format.h>

#  include "BLI_string.hh"

#  include "BKE_cloth.hh"
#  include "BKE_context.hh"
#  include "BKE_particle.h"

#  include "BLT_translation.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

namespace blender {

static void rna_cloth_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_MODIFIER, ob);
}

static void rna_cloth_dependency_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  DEG_relations_tag_update(bmain);
  rna_cloth_update(bmain, scene, ptr);
}

static void rna_cloth_pinning_changed(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  // ClothSimSettings *settings = (ClothSimSettings *)ptr->data;
  ClothModifierData *clmd = reinterpret_cast<ClothModifierData *>(
      BKE_modifiers_findby_type(ob, eModifierType_Cloth));

  cloth_free_modifier(clmd);

  DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_MODIFIER, ob);
}

static void rna_ClothSettings_bending_set(PointerRNA *ptr, float value)
{
  ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);

  settings->bending = value;

  /* check for max clipping */
  settings->max_bend = std::max(value, settings->max_bend);
}

static void rna_ClothSettings_max_bend_set(PointerRNA *ptr, float value)
{
  ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);

  /* check for clipping */
  value = std::max(value, settings->bending);

  settings->max_bend = value;
}

static void rna_ClothSettings_tension_set(PointerRNA *ptr, float value)
{
  ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);

  settings->tension = value;

  /* check for max clipping */
  settings->max_tension = std::max(value, settings->max_tension);
}

static void rna_ClothSettings_max_tension_set(PointerRNA *ptr, float value)
{
  ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);

  /* check for clipping */
  value = std::max(value, settings->tension);

  settings->max_tension = value;
}

static void rna_ClothSettings_compression_set(PointerRNA *ptr, float value)
{
  ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);

  settings->compression = value;

  /* check for max clipping */
  settings->max_compression = std::max(value, settings->max_compression);
}

static void rna_ClothSettings_max_compression_set(PointerRNA *ptr, float value)
{
  ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);

  /* check for clipping */
  value = std::max(value, settings->compression);

  settings->max_compression = value;
}

static void rna_ClothSettings_shear_set(PointerRNA *ptr, float value)
{
  ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);

  settings->shear = value;

  /* check for max clipping */
  settings->max_shear = std::max(value, settings->max_shear);
}

static void rna_ClothSettings_max_shear_set(PointerRNA *ptr, float value)
{
  ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);

  /* check for clipping */
  value = std::max(value, settings->shear);

  settings->max_shear = value;
}

static void rna_ClothSettings_max_sewing_set(PointerRNA *ptr, float value)
{
  ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);

  /* check for clipping */
  value = std::max(value, 0.0f);

  settings->max_sewing = value;
}

static void rna_ClothSettings_shrink_min_set(PointerRNA *ptr, float value)
{
  ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);

  settings->shrink_min = value;

  /* check for max clipping */
  settings->shrink_max = std::max(value, settings->shrink_max);
}

static void rna_ClothSettings_shrink_max_set(PointerRNA *ptr, float value)
{
  ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);

  /* check for clipping */
  value = std::max(value, settings->shrink_min);

  settings->shrink_max = value;
}

static void rna_ClothSettings_internal_tension_set(PointerRNA *ptr, float value)
{
  ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);

  settings->internal_tension = value;

  /* check for max clipping */
  settings->max_internal_tension = std::max(value, settings->max_internal_tension);
}

static void rna_ClothSettings_max_internal_tension_set(PointerRNA *ptr, float value)
{
  ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);

  /* check for clipping */
  value = std::max(value, settings->internal_tension);

  settings->max_internal_tension = value;
}

static void rna_ClothSettings_internal_compression_set(PointerRNA *ptr, float value)
{
  ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);

  settings->internal_compression = value;

  /* check for max clipping */
  settings->max_internal_compression = std::max(value, settings->max_internal_compression);
}

static void rna_ClothSettings_max_internal_compression_set(PointerRNA *ptr, float value)
{
  ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);

  /* check for clipping */
  value = std::max(value, settings->internal_compression);

  settings->max_internal_compression = value;
}

static void rna_ClothSettings_mass_vgroup_get(PointerRNA *ptr, char *value)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  rna_object_vgroup_name_index_get(ptr, value, sim->vgroup_mass);
}

static int rna_ClothSettings_mass_vgroup_length(PointerRNA *ptr)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  return rna_object_vgroup_name_index_length(ptr, sim->vgroup_mass);
}

static void rna_ClothSettings_mass_vgroup_set(PointerRNA *ptr, const char *value)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  rna_object_vgroup_name_index_set(ptr, value, &sim->vgroup_mass);
}

static void rna_ClothSettings_shrink_vgroup_get(PointerRNA *ptr, char *value)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  rna_object_vgroup_name_index_get(ptr, value, sim->vgroup_shrink);
}

static int rna_ClothSettings_shrink_vgroup_length(PointerRNA *ptr)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  return rna_object_vgroup_name_index_length(ptr, sim->vgroup_shrink);
}

static void rna_ClothSettings_shrink_vgroup_set(PointerRNA *ptr, const char *value)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  rna_object_vgroup_name_index_set(ptr, value, &sim->vgroup_shrink);
}

static void rna_ClothSettings_struct_vgroup_get(PointerRNA *ptr, char *value)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  rna_object_vgroup_name_index_get(ptr, value, sim->vgroup_struct);
}

static int rna_ClothSettings_struct_vgroup_length(PointerRNA *ptr)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  return rna_object_vgroup_name_index_length(ptr, sim->vgroup_struct);
}

static void rna_ClothSettings_struct_vgroup_set(PointerRNA *ptr, const char *value)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  rna_object_vgroup_name_index_set(ptr, value, &sim->vgroup_struct);
}

static void rna_ClothSettings_shear_vgroup_get(PointerRNA *ptr, char *value)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  rna_object_vgroup_name_index_get(ptr, value, sim->vgroup_shear);
}

static int rna_ClothSettings_shear_vgroup_length(PointerRNA *ptr)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  return rna_object_vgroup_name_index_length(ptr, sim->vgroup_shear);
}

static void rna_ClothSettings_shear_vgroup_set(PointerRNA *ptr, const char *value)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  rna_object_vgroup_name_index_set(ptr, value, &sim->vgroup_shear);
}

static void rna_ClothSettings_bend_vgroup_get(PointerRNA *ptr, char *value)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  rna_object_vgroup_name_index_get(ptr, value, sim->vgroup_bend);
}

static int rna_ClothSettings_bend_vgroup_length(PointerRNA *ptr)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  return rna_object_vgroup_name_index_length(ptr, sim->vgroup_bend);
}

static void rna_ClothSettings_bend_vgroup_set(PointerRNA *ptr, const char *value)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  rna_object_vgroup_name_index_set(ptr, value, &sim->vgroup_bend);
}

static void rna_ClothSettings_internal_vgroup_get(PointerRNA *ptr, char *value)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  rna_object_vgroup_name_index_get(ptr, value, sim->vgroup_intern);
}

static int rna_ClothSettings_internal_vgroup_length(PointerRNA *ptr)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  return rna_object_vgroup_name_index_length(ptr, sim->vgroup_intern);
}

static void rna_ClothSettings_internal_vgroup_set(PointerRNA *ptr, const char *value)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  rna_object_vgroup_name_index_set(ptr, value, &sim->vgroup_intern);
}

static void rna_ClothSettings_pressure_vgroup_get(PointerRNA *ptr, char *value)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  rna_object_vgroup_name_index_get(ptr, value, sim->vgroup_pressure);
}

static int rna_ClothSettings_pressure_vgroup_length(PointerRNA *ptr)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  return rna_object_vgroup_name_index_length(ptr, sim->vgroup_pressure);
}

static void rna_ClothSettings_pressure_vgroup_set(PointerRNA *ptr, const char *value)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);
  rna_object_vgroup_name_index_set(ptr, value, &sim->vgroup_pressure);
}

static void rna_CollSettings_selfcol_vgroup_get(PointerRNA *ptr, char *value)
{
  ClothCollSettings *coll = static_cast<ClothCollSettings *>(ptr->data);
  rna_object_vgroup_name_index_get(ptr, value, coll->vgroup_selfcol);
}

static int rna_CollSettings_selfcol_vgroup_length(PointerRNA *ptr)
{
  ClothCollSettings *coll = static_cast<ClothCollSettings *>(ptr->data);
  return rna_object_vgroup_name_index_length(ptr, coll->vgroup_selfcol);
}

static void rna_CollSettings_selfcol_vgroup_set(PointerRNA *ptr, const char *value)
{
  ClothCollSettings *coll = static_cast<ClothCollSettings *>(ptr->data);
  rna_object_vgroup_name_index_set(ptr, value, &coll->vgroup_selfcol);
}

static void rna_CollSettings_objcol_vgroup_get(PointerRNA *ptr, char *value)
{
  ClothCollSettings *coll = static_cast<ClothCollSettings *>(ptr->data);
  rna_object_vgroup_name_index_get(ptr, value, coll->vgroup_objcol);
}

static int rna_CollSettings_objcol_vgroup_length(PointerRNA *ptr)
{
  ClothCollSettings *coll = static_cast<ClothCollSettings *>(ptr->data);
  return rna_object_vgroup_name_index_length(ptr, coll->vgroup_objcol);
}

static void rna_CollSettings_objcol_vgroup_set(PointerRNA *ptr, const char *value)
{
  ClothCollSettings *coll = static_cast<ClothCollSettings *>(ptr->data);
  rna_object_vgroup_name_index_set(ptr, value, &coll->vgroup_objcol);
}

static PointerRNA rna_ClothSettings_rest_shape_key_get(PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);

  return rna_object_shapekey_index_get(ob->data, sim->shapekey_rest);
}

static void rna_ClothSettings_rest_shape_key_set(PointerRNA *ptr,
                                                 PointerRNA value,
                                                 ReportList * /*reports*/)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);

  sim->shapekey_rest = rna_object_shapekey_index_set(ob->data, value, sim->shapekey_rest);
}

static void rna_ClothSettings_gravity_get(PointerRNA *ptr, float *values)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);

  values[0] = sim->gravity[0];
  values[1] = sim->gravity[1];
  values[2] = sim->gravity[2];
}

static void rna_ClothSettings_gravity_set(PointerRNA *ptr, const float *values)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);

  sim->gravity[0] = values[0];
  sim->gravity[1] = values[1];
  sim->gravity[2] = values[2];
}

static std::optional<std::string> rna_ClothSettings_path(const PointerRNA *ptr)
{
  const ClothSimSettings *settings = static_cast<ClothSimSettings *>(ptr->data);
  const Object *ob = id_cast<Object *>(ptr->owner_id);

  /* ClothSettings can be used in the Cloth modifier... */
  const ModifierData *md = BKE_modifiers_findby_type(ob, eModifierType_Cloth);
  if (md) {
    const ClothModifierData *clmd = reinterpret_cast<const ClothModifierData *>(md);
    if (clmd->sim_parms == settings) {
      char name_esc[sizeof(md->name) * 2];
      BLI_str_escape(name_esc, md->name);
      return fmt::format("modifiers[\"{}\"].settings", name_esc);
    }
  }
  /* ... but also in Hair dynamics. */
  for (ParticleSystem &psys : ob->particlesystem) {
    if (!psys.clmd) {
      continue;
    }
    if (psys.clmd->sim_parms == settings) {
      char name_esc[sizeof(psys.name) * 2];
      BLI_str_escape(name_esc, psys.name);
      return fmt::format("particle_systems[\"{}\"].cloth.settings", name_esc);
    }
  }

  return std::nullopt;
}

static std::optional<std::string> rna_ClothCollisionSettings_path(const PointerRNA *ptr)
{
  const ClothCollSettings *settings = static_cast<ClothCollSettings *>(ptr->data);
  const Object *ob = id_cast<Object *>(ptr->owner_id);

  /* ClothCollisionSettings can be used in the Cloth modifier... */
  const ModifierData *md = BKE_modifiers_findby_type(ob, eModifierType_Cloth);
  if (md) {
    const ClothModifierData *clmd = reinterpret_cast<const ClothModifierData *>(md);
    if (clmd->coll_parms == settings) {
      char name_esc[sizeof(md->name) * 2];
      BLI_str_escape(name_esc, md->name);
      return fmt::format("modifiers[\"{}\"].collision_settings", name_esc);
    }
  }
  /* ... but also in Hair dynamics. */
  for (ParticleSystem &psys : ob->particlesystem) {
    if (!psys.clmd) {
      continue;
    }
    if (psys.clmd->coll_parms == settings) {
      char name_esc[sizeof(psys.name) * 2];
      BLI_str_escape(name_esc, psys.name);
      return fmt::format("particle_systems[\"{}\"].cloth.collision_settings", name_esc);
    }
  }

  return std::nullopt;
}

static int rna_ClothSettings_internal_editable(const PointerRNA *ptr, const char **r_info)
{
  ClothSimSettings *sim = static_cast<ClothSimSettings *>(ptr->data);

  if (sim && (sim->bending_model == CLOTH_BENDING_LINEAR)) {
    *r_info = N_("Only available with angular bending springs.");
    return 0;
  }

  return sim ? PROP_EDITABLE : PropertyFlag(0);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_cloth_solver_result(BlenderRNA *brna)
{
  static const EnumPropertyItem status_items[] = {
      {SIM_SOLVER_SUCCESS, "SUCCESS", 0, "Success", "Computation was successful"},
      {SIM_SOLVER_NUMERICAL_ISSUE,
       "NUMERICAL_ISSUE",
       0,
       "Numerical Issue",
       "The provided data did not satisfy the prerequisites"},
      {SIM_SOLVER_NO_CONVERGENCE,
       "NO_CONVERGENCE",
       0,
       "No Convergence",
       "Iterative procedure did not converge"},
      {SIM_SOLVER_INVALID_INPUT,
       "INVALID_INPUT",
       0,
       "Invalid Input",
       "The inputs are invalid, or the algorithm has been improperly called"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ClothSolverResult");
  srna.label("Solver Result").description("Result of cloth solver iteration");

  RNA_define_verify_sdna(false);

  srna.add_enum_flag("status")
      .items(status_items)
      .sdna("status")
      .editable(false)
      .label("Status")
      .description("Status of the solver iteration");

  srna.add_float("max_error")
      .sdna("max_error")
      .editable(false)
      .label("Maximum Error")
      .description("Maximum error during substeps");

  srna.add_float("min_error")
      .sdna("min_error")
      .editable(false)
      .label("Minimum Error")
      .description("Minimum error during substeps");

  srna.add_float("avg_error")
      .sdna("avg_error")
      .editable(false)
      .label("Average Error")
      .description("Average error during substeps");

  srna.add_int("max_iterations")
      .sdna("max_iterations")
      .editable(false)
      .label("Maximum Iterations")
      .description("Maximum iterations during substeps");

  srna.add_int("min_iterations")
      .sdna("min_iterations")
      .editable(false)
      .label("Minimum Iterations")
      .description("Minimum iterations during substeps");

  srna.add_float("avg_iterations")
      .sdna("avg_iterations")
      .editable(false)
      .label("Average Iterations")
      .description("Average iterations during substeps");

  RNA_define_verify_sdna(true);
}

static void rna_def_cloth_sim_settings(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_bending_model_items[] = {
      {CLOTH_BENDING_ANGULAR, "ANGULAR", 0, "Angular", "Cloth model with angular bending springs"},
      {CLOTH_BENDING_LINEAR,
       "LINEAR",
       0,
       "Linear",
       "Cloth model with linear bending springs (legacy)"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ClothSettings");
  srna.label("Cloth Settings")
      .description("Cloth simulation settings for an object")
      .sdna("ClothSimSettings")
      .path_func("rna_ClothSettings_path");

  RNA_define_lib_overridable(true);

  /* goal */

  srna.add_float("goal_min", PROP_FACTOR)
      .sdna("mingoal")
      .range(0.0f, 1.0f)
      .label("Goal Minimum")
      .description("Goal minimum, vertex group weights are scaled to match this range")
      .update("rna_cloth_update");

  srna.add_float("goal_max", PROP_FACTOR)
      .sdna("maxgoal")
      .range(0.0f, 1.0f)
      .label("Goal Maximum")
      .description("Goal maximum, vertex group weights are scaled to match this range")
      .update("rna_cloth_update");

  srna.add_float("goal_default", PROP_FACTOR)
      .sdna("defgoal")
      .range(0.0f, 1.0f)
      .label("Goal Default")
      .description("Default Goal (vertex target position) value, when no Vertex Group used")
      .update("rna_cloth_update");

  srna.add_float("goal_spring")
      .sdna("goalspring")
      .range(0.0f, 0.999f)
      .label("Goal Stiffness")
      .description("Goal (vertex target position) spring stiffness")
      .update("rna_cloth_update");

  srna.add_float("goal_friction")
      .sdna("goalfrict")
      .range(0.0f, 50.0f)
      .label("Goal Damping")
      .description("Goal (vertex target position) friction")
      .update("rna_cloth_update");

  srna.add_float("internal_friction", PROP_FACTOR)
      .sdna("velocity_smooth")
      .range(0.0f, 1.0f)
      .label("Internal Friction")
      .update("rna_cloth_update");

  srna.add_float("collider_friction", PROP_FACTOR)
      .sdna("collider_friction")
      .range(0.0f, 1.0f)
      .label("Collider Friction")
      .update("rna_cloth_update");

  srna.add_float("density_target")
      .sdna("density_target")
      .range(0.0f, 10000.0f)
      .label("Target Density")
      .description("Maximum density of hair")
      .update("rna_cloth_update");

  srna.add_float("density_strength", PROP_FACTOR)
      .sdna("density_strength")
      .range(0.0f, 1.0f)
      .label("Target Density Strength")
      .description("Influence of target density on the simulation")
      .update("rna_cloth_update");

  /* mass */

  srna.add_float("mass", PROP_MASS)
      .range(0.0f, FLT_MAX)
      .label("Vertex Mass")
      .description("The mass of each vertex on the cloth material")
      .update("rna_cloth_update");

  srna.add_string("vertex_group_mass")
      .funcs("rna_ClothSettings_mass_vgroup_get",
             "rna_ClothSettings_mass_vgroup_length",
             "rna_ClothSettings_mass_vgroup_set")
      .overridable_library(false)
      .label("Pin Vertex Group")
      .description("Vertex Group for pinning of vertices")
      .update("rna_cloth_pinning_changed");

  srna.add_float_array("gravity", 3, PROP_ACCELERATION)
      .range(-100.0, 100.0)
      .funcs("rna_ClothSettings_gravity_get", "rna_ClothSettings_gravity_set")
      .label("Gravity")
      .description("Gravity or external force vector")
      .update("rna_cloth_update");

  /* various */

  srna.add_float("air_damping")
      .sdna("Cvi")
      .range(0.0f, 10.0f)
      .label("Air Damping")
      .description("Air has normally some thickness which slows falling things down")
      .update("rna_cloth_update");

  srna.add_float("pin_stiffness")
      .sdna("goalspring")
      .range(0.0f, 50.0)
      .label("Pin Stiffness")
      .description("Pin (vertex target position) spring stiffness")
      .update("rna_cloth_update");

  srna.add_int("quality")
      .sdna("stepsPerFrame")
      .range(1, INT_MAX)
      .soft_range(1, 80)
      .label("Quality")
      .description(
          "Quality of the simulation in steps per frame (higher is better quality but slower)")
      .update("rna_cloth_update");

  srna.add_float("time_scale")
      .sdna("time_scale")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 10.0f)
      .label("Speed")
      .description("Cloth speed is multiplied by this value")
      .update("rna_cloth_update");

  srna.add_string("vertex_group_shrink")
      .funcs("rna_ClothSettings_shrink_vgroup_get",
             "rna_ClothSettings_shrink_vgroup_length",
             "rna_ClothSettings_shrink_vgroup_set")
      .overridable_library(false)
      .label("Shrink Vertex Group")
      .description("Vertex Group for shrinking cloth")
      .update("rna_cloth_update");

  srna.add_float("shrink_min", PROP_FACTOR)
      .sdna("shrink_min")
      .range(-FLT_MAX, 1.0f)
      .soft_range(-1.0f, 1.0f)
      .step(0.05f)
      .funcs(nullptr, "rna_ClothSettings_shrink_min_set")
      .label("Shrink Factor")
      .description("Factor by which to shrink cloth")
      .update("rna_cloth_update");

  srna.add_float("shrink_max", PROP_FACTOR)
      .sdna("shrink_max")
      .range(-FLT_MAX, 1.0f)
      .soft_range(-1.0f, 1.0f)
      .step(0.05f)
      .funcs(nullptr, "rna_ClothSettings_shrink_max_set")
      .label("Shrink Factor Max")
      .description("Max amount to shrink cloth by")
      .update("rna_cloth_update");

  srna.add_float("voxel_cell_size", PROP_UNSIGNED)
      .sdna("voxel_cell_size")
      .range(0.0001f, 10000.0f)
      .label("Voxel Grid Cell Size")
      .description("Size of the voxel grid cells for interaction effects")
      .update("rna_cloth_update");

  /* springs */
  srna.add_float("tension_damping")
      .sdna("tension_damp")
      .range(0.0f, 50.0f)
      .label("Tension Spring Damping")
      .description("Amount of damping in stretching behavior")
      .update("rna_cloth_update");

  srna.add_float("compression_damping")
      .sdna("compression_damp")
      .range(0.0f, 50.0f)
      .label("Compression Spring Damping")
      .description("Amount of damping in compression behavior")
      .update("rna_cloth_update");

  srna.add_float("shear_damping")
      .sdna("shear_damp")
      .range(0.0f, 50.0f)
      .label("Shear Spring Damping")
      .description("Amount of damping in shearing behavior")
      .update("rna_cloth_update");

  srna.add_float("tension_stiffness")
      .sdna("tension")
      .range(0.0f, 10000.0f)
      .funcs(nullptr, "rna_ClothSettings_tension_set")
      .label("Tension Stiffness")
      .description("How much the material resists stretching")
      .update("rna_cloth_update");

  srna.add_float("tension_stiffness_max")
      .sdna("max_tension")
      .range(0.0f, 10000.0f)
      .funcs(nullptr, "rna_ClothSettings_max_tension_set")
      .label("Tension Stiffness Maximum")
      .description("Maximum tension stiffness value")
      .update("rna_cloth_update");

  srna.add_float("compression_stiffness")
      .sdna("compression")
      .range(0.0f, 10000.0f)
      .funcs(nullptr, "rna_ClothSettings_compression_set")
      .label("Compression Stiffness")
      .description("How much the material resists compression")
      .update("rna_cloth_update");

  srna.add_float("compression_stiffness_max")
      .sdna("max_compression")
      .range(0.0f, 10000.0f)
      .funcs(nullptr, "rna_ClothSettings_max_compression_set")
      .label("Compression Stiffness Maximum")
      .description("Maximum compression stiffness value")
      .update("rna_cloth_update");

  srna.add_float("shear_stiffness")
      .sdna("shear")
      .range(0.0f, 10000.0f)
      .funcs(nullptr, "rna_ClothSettings_shear_set")
      .label("Shear Stiffness")
      .description("How much the material resists shearing")
      .update("rna_cloth_update");

  srna.add_float("shear_stiffness_max")
      .sdna("max_shear")
      .range(0.0f, 10000.0f)
      .funcs(nullptr, "rna_ClothSettings_max_shear_set")
      .label("Shear Stiffness Maximum")
      .description("Maximum shear scaling value")
      .update("rna_cloth_update");

  srna.add_float("sewing_force_max")
      .sdna("max_sewing")
      .range(0.0f, 10000.0f)
      .funcs(nullptr, "rna_ClothSettings_max_sewing_set")
      .label("Sewing Force Max")
      .description("Maximum sewing force")
      .update("rna_cloth_update");

  srna.add_string("vertex_group_structural_stiffness")
      .funcs("rna_ClothSettings_struct_vgroup_get",
             "rna_ClothSettings_struct_vgroup_length",
             "rna_ClothSettings_struct_vgroup_set")
      .overridable_library(false)
      .label("Structural Stiffness Vertex Group")
      .description("Vertex group for fine control over structural stiffness")
      .update("rna_cloth_update");

  srna.add_string("vertex_group_shear_stiffness")
      .funcs("rna_ClothSettings_shear_vgroup_get",
             "rna_ClothSettings_shear_vgroup_length",
             "rna_ClothSettings_shear_vgroup_set")
      .overridable_library(false)
      .label("Shear Stiffness Vertex Group")
      .description("Vertex group for fine control over shear stiffness")
      .update("rna_cloth_update");

  srna.add_float("bending_stiffness")
      .sdna("bending")
      .range(0.0f, 10000.0f)
      .funcs(nullptr, "rna_ClothSettings_bending_set")
      .label("Bending Stiffness")
      .description("How much the material resists bending")
      .update("rna_cloth_update");

  srna.add_float("bending_stiffness_max")
      .sdna("max_bend")
      .range(0.0f, 10000.0f)
      .funcs(nullptr, "rna_ClothSettings_max_bend_set")
      .label("Bending Stiffness Maximum")
      .description("Maximum bending stiffness value")
      .update("rna_cloth_update");

  srna.add_float("bending_damping")
      .sdna("bending_damping")
      .range(0.0f, 1000.0f)
      .label("Bending Spring Damping")
      .description("Amount of damping in bending behavior")
      .update("rna_cloth_update");

  srna.add_bool("use_sewing_springs")
      .sdna("flags", CLOTH_SIMSETTINGS_FLAG_SEW)
      .label("Sew Cloth")
      .description("Pulls loose edges together")
      .animatable(false)
      .update("rna_cloth_update");

  srna.add_string("vertex_group_bending")
      .funcs("rna_ClothSettings_bend_vgroup_get",
             "rna_ClothSettings_bend_vgroup_length",
             "rna_ClothSettings_bend_vgroup_set")
      .overridable_library(false)
      .label("Bending Stiffness Vertex Group")
      .description("Vertex group for fine control over bending stiffness")
      .update("rna_cloth_update");

  srna.add_pointer("effector_weights")
      .struct_type("EffectorWeights")
      .editable(false)
      .label("Effector Weights");

  srna.add_pointer("rest_shape_key")
      .editable()
      .struct_type("ShapeKey")
      .funcs("rna_ClothSettings_rest_shape_key_get", "rna_ClothSettings_rest_shape_key_set")
      .overridable_library(false)
      .label("Rest Shape Key")
      .description("Shape key to use the rest spring lengths from")
      .update("rna_cloth_update");

  srna.add_bool("use_dynamic_mesh")
      .sdna("flags", CLOTH_SIMSETTINGS_FLAG_DYNAMIC_BASEMESH)
      .label("Dynamic Base Mesh")
      .description("Make simulation respect deformations in the base mesh")
      .update("rna_cloth_update")
      .animatable(false);

  srna.add_enum("bending_model")
      .sdna("bending_model")
      .items(prop_bending_model_items)
      .label("Bending Model")
      .description("Physical model for simulating bending forces")
      .update("rna_cloth_update")
      .animatable(false);

  srna.add_bool("use_internal_springs")
      .sdna("flags", CLOTH_SIMSETTINGS_FLAG_INTERNAL_SPRINGS)
      .label("Create Internal Springs")
      .description(
          "Simulate an internal volume structure by creating springs connecting "
          "the opposite sides of the mesh")
      .update("rna_cloth_update")
      .animatable(false);

  srna.add_bool("internal_spring_normal_check")
      .sdna("flags", CLOTH_SIMSETTINGS_FLAG_INTERNAL_SPRINGS_NORMAL)
      .label("Check Internal Spring Normals")
      .description(
          "Require the points the internal springs connect to have opposite "
          "normal directions")
      .editable_func("rna_ClothSettings_internal_editable")
      .update("rna_cloth_update")
      .animatable(false);

  srna.add_float("internal_spring_max_length")
      .sdna("internal_spring_max_length")
      .range(0.0f, 1000.0f)
      .label("Internal Spring Max Length")
      .description(
          "The maximum length an internal spring can have during creation. If the distance "
          "between "
          "internal points is greater than this, no internal spring will be created between these "
          "points. "
          "A length of zero means that there is no length limit.")
      .editable_func("rna_ClothSettings_internal_editable")
      .update("rna_cloth_update")
      .animatable(false);

  srna.add_float("internal_spring_max_diversion", PROP_ANGLE)
      .sdna("internal_spring_max_diversion")
      .range(0.0f, M_PI_4)
      .label("Internal Spring Max Diversion")
      .description(
          "How much the rays used to connect the internal points can diverge "
          "from the vertex normal")
      .editable_func("rna_ClothSettings_internal_editable")
      .update("rna_cloth_update")
      .animatable(false);

  srna.add_float("internal_tension_stiffness")
      .sdna("internal_tension")
      .range(0.0f, 10000.0f)
      .funcs(nullptr, "rna_ClothSettings_internal_tension_set")
      .label("Tension Stiffness")
      .description("How much the material resists stretching")
      .editable_func("rna_ClothSettings_internal_editable")
      .update("rna_cloth_update");

  srna.add_float("internal_tension_stiffness_max")
      .sdna("max_internal_tension")
      .range(0.0f, 10000.0f)
      .funcs(nullptr, "rna_ClothSettings_max_internal_tension_set")
      .label("Tension Stiffness Maximum")
      .description("Maximum tension stiffness value")
      .editable_func("rna_ClothSettings_internal_editable")
      .update("rna_cloth_update");

  srna.add_float("internal_compression_stiffness")
      .sdna("internal_compression")
      .range(0.0f, 10000.0f)
      .funcs(nullptr, "rna_ClothSettings_internal_compression_set")
      .label("Compression Stiffness")
      .description("How much the material resists compression")
      .editable_func("rna_ClothSettings_internal_editable")
      .update("rna_cloth_update");

  srna.add_float("internal_compression_stiffness_max")
      .sdna("max_internal_compression")
      .range(0.0f, 10000.0f)
      .funcs(nullptr, "rna_ClothSettings_max_internal_compression_set")
      .label("Compression Stiffness Maximum")
      .description("Maximum compression stiffness value")
      .editable_func("rna_ClothSettings_internal_editable")
      .update("rna_cloth_update");

  srna.add_string("vertex_group_intern")
      .funcs("rna_ClothSettings_internal_vgroup_get",
             "rna_ClothSettings_internal_vgroup_length",
             "rna_ClothSettings_internal_vgroup_set")
      .overridable_library(false)
      .label("Internal Springs Vertex Group")
      .description("Vertex group for fine control over the internal spring stiffness")
      .editable_func("rna_ClothSettings_internal_editable")
      .update("rna_cloth_update");

  /* Pressure */

  srna.add_bool("use_pressure")
      .sdna("flags", CLOTH_SIMSETTINGS_FLAG_PRESSURE)
      .label("Use Pressure")
      .description("Simulate pressure inside a closed cloth mesh")
      .animatable(false)
      .update("rna_cloth_update");

  srna.add_bool("use_pressure_volume")
      .sdna("flags", CLOTH_SIMSETTINGS_FLAG_PRESSURE_VOL)
      .label("Use Custom Volume")
      .description(
          "Use the Target Volume parameter as the initial volume, instead "
          "of calculating it from the mesh itself")
      .animatable(false)
      .update("rna_cloth_update");

  srna.add_float("uniform_pressure_force")
      .sdna("uniform_pressure_force")
      .range(-10000.0f, 10000.0f)
      .default_value(0.0f)
      .label("Pressure")
      .description(
          "The uniform pressure that is constantly applied to the mesh, in units "
          "of Pressure Scale. Can be negative.")
      .update("rna_cloth_update");

  srna.add_float("target_volume")
      .sdna("target_volume")
      .range(0.0f, 10000.0f)
      .default_value(0.0f)
      .label("Target Volume")
      .description(
          "The mesh volume where the inner/outer pressure will be the same. If "
          "set to zero the change in volume will not affect pressure.")
      .update("rna_cloth_update");

  srna.add_float("pressure_factor")
      .sdna("pressure_factor")
      .range(0.0f, 10000.0f)
      .label("Pressure Scale")
      .description(
          "Ambient pressure (kPa) that balances out between the inside and "
          "outside of the object when it has the target volume")
      .update("rna_cloth_update");

  srna.add_float("fluid_density")
      .sdna("fluid_density")
      .soft_range(-2.0f, 2.0f)
      .step(0.05f)
      .precision(4)
      .label("Fluid Density")
      .description(
          "Density (kg/l) of the fluid contained inside the object, used to create "
          "a hydrostatic pressure gradient simulating the weight of the internal fluid, "
          "or buoyancy from the surrounding fluid if negative")
      .update("rna_cloth_update");

  srna.add_string("vertex_group_pressure")
      .funcs("rna_ClothSettings_pressure_vgroup_get",
             "rna_ClothSettings_pressure_vgroup_length",
             "rna_ClothSettings_pressure_vgroup_set")
      .overridable_library(false)
      .label("Pressure Vertex Group")
      .description(
          "Vertex Group for where to apply pressure. Zero weight means no "
          "pressure while a weight of one means full pressure. Faces with a vertex "
          "that has zero weight will be excluded from the volume calculation.")
      .update("rna_cloth_update");

  /* unused */

  /* unused still */
#  if 0
  srna.add_float("effector_force_scale")
      .sdna("eff_force_scale")
      .range(0.0f, 100.0f)
      .label("Effector Force Scale");
#  endif
  /* unused still */
#  if 0
  srna.add_float("effector_wind_scale")
      .sdna("eff_wind_scale")
      .range(0.0f, 100.0f)
      .label("Effector Wind Scale");
#  endif
  /* unused still */
#  if 0
  srna.add_bool("tearing")
      .sdna("flags", CLOTH_SIMSETTINGS_FLAG_TEARING)
      .label("Tearing");
#  endif
  /* unused still */
#  if 0
  srna.add_int("max_spring_extensions")
      .sdna("maxspringlen")
      .range(1.0, 1000.0)
      .label("Maximum Spring Extension")
      .description("Maximum extension before spring gets cut");
#  endif

  RNA_define_lib_overridable(false);
}

static void rna_def_cloth_collision_settings(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ClothCollisionSettings");
  srna.label("Cloth Collision Settings")
      .description("Cloth simulation settings for self collision and collision with other objects")
      .sdna("ClothCollSettings")
      .path_func("rna_ClothCollisionSettings_path");

  RNA_define_lib_overridable(true);

  /* general collision */

  srna.add_bool("use_collision")
      .sdna("flags", CLOTH_COLLSETTINGS_FLAG_ENABLED)
      .label("Enable Collision")
      .description("Enable collisions with other objects")
      .update("rna_cloth_dependency_update");

  srna.add_float("distance_min", PROP_DISTANCE)
      .sdna("epsilon")
      .range(0.001f, 1.0f)
      .label("Minimum Distance")
      .description(
          "Minimum distance between collision objects before collision response takes effect")
      .update("rna_cloth_update");

  srna.add_float("friction")
      .range(0.0f, 80.0f)
      .label("Friction")
      .description("Friction force if a collision happened (higher = less movement)")
      .update("rna_cloth_update");

  srna.add_float("damping", PROP_FACTOR)
      .sdna("damping")
      .range(0.0f, 1.0f)
      .default_value(1.0f)
      .label("Restitution")
      .description("Amount of velocity lost on collision")
      .update("rna_cloth_update");

  srna.add_int("collision_quality")
      .sdna("loop_count")
      .range(1, SHRT_MAX)
      .soft_range(1, 20)
      .label("Collision Quality")
      .description(
          "How many collision iterations should be done (higher is better quality but slower)")
      .update("rna_cloth_update");

  srna.add_float("impulse_clamp")
      .sdna("clamp")
      .range(0.0f, 100.0f)
      .label("Impulse Clamping")
      .description("Clamp collision impulses to avoid instability (0.0 to disable clamping)")
      .update("rna_cloth_update");

  /* self collision */

  srna.add_bool("use_self_collision")
      .sdna("flags", CLOTH_COLLSETTINGS_FLAG_SELF)
      .label("Enable Self Collision")
      .description("Enable self collisions")
      .update("rna_cloth_update");

  srna.add_float("self_distance_min", PROP_DISTANCE)
      .sdna("selfepsilon")
      .range(0.001f, 0.1f)
      .label("Self Minimum Distance")
      .description("Minimum distance between cloth faces before collision response takes effect")
      .update("rna_cloth_update");

  srna.add_float("self_friction")
      .range(0.0f, 80.0f)
      .label("Self Friction")
      .description("Friction with self contact")
      .update("rna_cloth_update");

  srna.add_pointer("collection")
      .sdna("group")
      .editable()
      .label("Collision Collection")
      .description("Limit colliders to this Collection")
      .update("rna_cloth_dependency_update");

  srna.add_string("vertex_group_self_collisions")
      .funcs("rna_CollSettings_selfcol_vgroup_get",
             "rna_CollSettings_selfcol_vgroup_length",
             "rna_CollSettings_selfcol_vgroup_set")
      .overridable_library(false)
      .label("Selfcollision Vertex Group")
      .description("Triangles with all vertices in this group are not used during self collisions")
      .update("rna_cloth_update");

  srna.add_string("vertex_group_object_collisions")
      .funcs("rna_CollSettings_objcol_vgroup_get",
             "rna_CollSettings_objcol_vgroup_length",
             "rna_CollSettings_objcol_vgroup_set")
      .overridable_library(false)
      .label("Collision Vertex Group")
      .description(
          "Triangles with all vertices in this group are not used during object collisions")
      .update("rna_cloth_update");

  srna.add_float("self_impulse_clamp")
      .sdna("self_clamp")
      .range(0.0f, 100.0f)
      .label("Impulse Clamping")
      .description("Clamp collision impulses to avoid instability (0.0 to disable clamping)")
      .update("rna_cloth_update");

  RNA_define_lib_overridable(false);
}

void RNA_def_cloth(BlenderRNA *brna)
{
  rna_def_cloth_solver_result(brna);
  rna_def_cloth_sim_settings(brna);
  rna_def_cloth_collision_settings(brna);
}

}  // namespace blender

#endif
