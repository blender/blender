/* SPDX-FileCopyrightText: 2009 by Janne Karhu. All rights reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cfloat>
#include <cstdlib>

#include "DNA_boid_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "WM_api.hh"
#include "WM_types.hh"

namespace blender {

static const EnumPropertyItem rna_enum_boidrule_type_items_data[] = {
    {eBoidRuleType_Goal,
     "GOAL",
     0,
     "Goal",
     "Go to assigned object or loudest assigned signal source"},
    {eBoidRuleType_Avoid,
     "AVOID",
     0,
     "Avoid",
     "Get away from assigned object or loudest assigned signal source"},
    {eBoidRuleType_AvoidCollision,
     "AVOID_COLLISION",
     0,
     "Avoid Collision",
     "Maneuver to avoid collisions with other boids and deflector objects in "
     "near future"},
    {eBoidRuleType_Separate, "SEPARATE", 0, "Separate", "Keep from going through other boids"},
    {eBoidRuleType_Flock,
     "FLOCK",
     0,
     "Flock",
     "Move to center of neighbors and match their velocity"},
    {eBoidRuleType_FollowLeader,
     "FOLLOW_LEADER",
     0,
     "Follow Leader",
     "Follow a boid or assigned object"},
    {eBoidRuleType_AverageSpeed,
     "AVERAGE_SPEED",
     0,
     "Average Speed",
     "Maintain speed, flight level or wander"},
    {eBoidRuleType_Fight, "FIGHT", 0, "Fight", "Go to closest enemy and attack when in range"},
#if 0
    {eBoidRuleType_Protect,
     "PROTECT",
     0,
     "Protect",
     "Go to enemy closest to target and attack when in range"},
    {eBoidRuleType_Hide,
     "HIDE",
     0,
     "Hide",
     "Find a deflector move to its other side from closest enemy"},
    {eBoidRuleType_FollowPath,
     "FOLLOW_PATH",
     0,
     "Follow Path",
     "Move along a assigned curve or closest curve in a group"},
    {eBoidRuleType_FollowWall,
     "FOLLOW_WALL",
     0,
     "Follow Wall",
     "Move next to a deflector object's in direction of its tangent"},
#endif
};

const Span<EnumPropertyItem> rna_enum_boidrule_type_items = rna_enum_boidrule_type_items_data;

#ifndef RNA_RUNTIME
static const EnumPropertyItem boidruleset_type_items[] = {
    {eBoidRulesetType_Fuzzy,
     "FUZZY",
     0,
     "Fuzzy",
     "Rules are gone through top to bottom (only the first rule which effect is above "
     "fuzziness threshold is evaluated)"},
    {eBoidRulesetType_Random, "RANDOM", 0, "Random", "A random rule is selected for each boid"},
    {eBoidRulesetType_Average, "AVERAGE", 0, "Average", "All rules are averaged"},
};
#endif

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "BLI_listbase.hh"
#  include "BLI_math_base_c.hh"
#  include "BLI_string.hh"

#  include "BKE_context.hh"
#  include "BKE_particle.h"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

namespace blender {

static void rna_Boids_reset(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  if (ptr->type == RNA_ParticleSystem) {
    ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);

    psys->recalc = ID_RECALC_PSYS_RESET;

    DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
  }
  else {
    DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY | ID_RECALC_PSYS_RESET);
  }

  WM_main_add_notifier(NC_OBJECT | ND_PARTICLE | NA_EDITED, nullptr);
}
static void rna_Boids_reset_deps(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  if (ptr->type == RNA_ParticleSystem) {
    ParticleSystem *psys = static_cast<ParticleSystem *>(ptr->data);

    psys->recalc = ID_RECALC_PSYS_RESET;

    DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
  }
  else {
    DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY | ID_RECALC_PSYS_RESET);
  }

  DEG_relations_tag_update(bmain);

  WM_main_add_notifier(NC_OBJECT | ND_PARTICLE | NA_EDITED, nullptr);
}

static StructRNA *rna_BoidRule_refine(PointerRNA *ptr)
{
  BoidRule *rule = static_cast<BoidRule *>(ptr->data);

  switch (rule->type) {
    case eBoidRuleType_Goal:
      return RNA_BoidRuleGoal;
    case eBoidRuleType_Avoid:
      return RNA_BoidRuleAvoid;
    case eBoidRuleType_AvoidCollision:
      return RNA_BoidRuleAvoidCollision;
    case eBoidRuleType_FollowLeader:
      return RNA_BoidRuleFollowLeader;
    case eBoidRuleType_AverageSpeed:
      return RNA_BoidRuleAverageSpeed;
    case eBoidRuleType_Fight:
      return RNA_BoidRuleFight;
    default:
      return RNA_BoidRule;
  }
}

static std::optional<std::string> rna_BoidRule_path(const PointerRNA *ptr)
{
  const BoidRule *rule = static_cast<BoidRule *>(ptr->data);
  char name_esc[sizeof(rule->name) * 2];
  BLI_str_escape(name_esc, rule->name);
  return fmt::format("rules[\"{}\"]", name_esc); /* XXX not unique */
}

static PointerRNA rna_BoidState_active_boid_rule_get(PointerRNA *ptr)
{
  BoidState *state = static_cast<BoidState *>(ptr->data);
  BoidRule *rule = state->rules.first();

  for (; rule; rule = rule->next) {
    if (rule->flag & BOIDRULE_CURRENT) {
      return RNA_pointer_create_with_parent(*ptr, RNA_BoidRule, rule);
    }
  }
  return RNA_pointer_create_with_parent(*ptr, RNA_BoidRule, nullptr);
}
static void rna_BoidState_active_boid_rule_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  BoidState *state = static_cast<BoidState *>(ptr->data);
  *min = 0;
  *max = max_ii(0, state->rules.count() - 1);
}

static int rna_BoidState_active_boid_rule_index_get(PointerRNA *ptr)
{
  BoidState *state = static_cast<BoidState *>(ptr->data);
  BoidRule *rule = state->rules.first();
  int i = 0;

  for (; rule; rule = rule->next, i++) {
    if (rule->flag & BOIDRULE_CURRENT) {
      return i;
    }
  }
  return 0;
}

static void rna_BoidState_active_boid_rule_index_set(PointerRNA *ptr, int value)
{
  BoidState *state = static_cast<BoidState *>(ptr->data);
  BoidRule *rule = state->rules.first();
  int i = 0;

  for (; rule; rule = rule->next, i++) {
    if (i == value) {
      rule->flag |= BOIDRULE_CURRENT;
    }
    else {
      rule->flag &= ~BOIDRULE_CURRENT;
    }
  }
}

static int particle_id_check(const PointerRNA *ptr)
{
  const ID *id = ptr->owner_id;

  return (GS(id->name) == ID_PA);
}

static std::optional<std::string> rna_BoidSettings_path(const PointerRNA *ptr)
{
  const BoidSettings *boids = static_cast<BoidSettings *>(ptr->data);

  if (particle_id_check(ptr)) {
    ParticleSettings *part = id_cast<ParticleSettings *>(ptr->owner_id);

    if (part->boids == boids) {
      return "boids";
    }
  }
  return std::nullopt;
}

static PointerRNA rna_BoidSettings_active_boid_state_get(PointerRNA *ptr)
{
  BoidSettings *boids = static_cast<BoidSettings *>(ptr->data);
  BoidState *state = boids->states.first();

  for (; state; state = state->next) {
    if (state->flag & BOIDSTATE_CURRENT) {
      return RNA_pointer_create_with_parent(*ptr, RNA_BoidState, state);
    }
  }
  return RNA_pointer_create_with_parent(*ptr, RNA_BoidState, nullptr);
}
static void rna_BoidSettings_active_boid_state_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  BoidSettings *boids = static_cast<BoidSettings *>(ptr->data);
  *min = 0;
  *max = max_ii(0, boids->states.count() - 1);
}

static int rna_BoidSettings_active_boid_state_index_get(PointerRNA *ptr)
{
  BoidSettings *boids = static_cast<BoidSettings *>(ptr->data);
  BoidState *state = boids->states.first();
  int i = 0;

  for (; state; state = state->next, i++) {
    if (state->flag & BOIDSTATE_CURRENT) {
      return i;
    }
  }
  return 0;
}

static void rna_BoidSettings_active_boid_state_index_set(PointerRNA *ptr, int value)
{
  BoidSettings *boids = static_cast<BoidSettings *>(ptr->data);
  BoidState *state = boids->states.first();
  int i = 0;

  for (; state; state = state->next, i++) {
    if (i == value) {
      state->flag |= BOIDSTATE_CURRENT;
    }
    else {
      state->flag &= ~BOIDSTATE_CURRENT;
    }
  }
}

}  // namespace blender

#else

namespace blender {

static void rna_def_boidrule_goal(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BoidRuleGoal", "BoidRule");
  srna.label("Goal").sdna("BoidRuleGoalAvoid");

  srna.add_pointer("object")
      .sdna("ob")
      .editable()
      .label("Object")
      .description("Goal object")
      .update("rna_Boids_reset_deps");

  srna.add_bool("use_predict")
      .sdna("options", BRULE_GOAL_AVOID_PREDICT)
      .label("Predict")
      .description("Predict target movement")
      .update("rna_Boids_reset");
}

static void rna_def_boidrule_avoid(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BoidRuleAvoid", "BoidRule");
  srna.label("Avoid").sdna("BoidRuleGoalAvoid");

  srna.add_pointer("object")
      .sdna("ob")
      .editable()
      .label("Object")
      .description("Object to avoid")
      .update("rna_Boids_reset_deps");

  srna.add_bool("use_predict")
      .sdna("options", BRULE_GOAL_AVOID_PREDICT)
      .label("Predict")
      .description("Predict target movement")
      .update("rna_Boids_reset");

  srna.add_float("fear_factor")
      .range(0.0f, 100.0f)
      .label("Fear Factor")
      .description("Avoid object if danger from it is above this threshold")
      .update("rna_Boids_reset");
}

static void rna_def_boidrule_avoid_collision(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BoidRuleAvoidCollision", "BoidRule");
  srna.label("Avoid Collision");

  srna.add_bool("use_avoid")
      .sdna("options", BRULE_ACOLL_WITH_BOIDS)
      .label("Boids")
      .description("Avoid collision with other boids")
      .update("rna_Boids_reset");

  srna.add_bool("use_avoid_collision")
      .sdna("options", BRULE_ACOLL_WITH_DEFLECTORS)
      .label("Deflectors")
      .description("Avoid collision with deflector objects")
      .update("rna_Boids_reset");

  srna.add_float("look_ahead")
      .range(0.0f, 100.0f)
      .label("Look Ahead")
      .description("Time to look ahead in seconds")
      .update("rna_Boids_reset");
}

static void rna_def_boidrule_follow_leader(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BoidRuleFollowLeader", "BoidRule");
  srna.label("Follow Leader");

  srna.add_pointer("object")
      .sdna("ob")
      .editable()
      .label("Object")
      .description("Follow this object instead of a boid")
      .update("rna_Boids_reset_deps");

  srna.add_float("distance")
      .range(0.0f, 100.0f)
      .label("Distance")
      .description("Distance behind leader to follow")
      .update("rna_Boids_reset");

  srna.add_int("queue_count")
      .sdna("queue_size")
      .range(0.0f, 100.0f)
      .label("Queue Size")
      .description("How many boids in a line")
      .update("rna_Boids_reset");

  srna.add_bool("use_line")
      .sdna("options", BRULE_LEADER_IN_LINE)
      .label("Line")
      .description("Follow leader in a line")
      .update("rna_Boids_reset");
}

static void rna_def_boidrule_average_speed(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BoidRuleAverageSpeed", "BoidRule");
  srna.label("Average Speed");

  srna.add_float("wander")
      .range(0.0f, 1.0f)
      .label("Wander")
      .description("How fast velocity's direction is randomized")
      .update("rna_Boids_reset");

  srna.add_float("level")
      .range(0.0f, 1.0f)
      .label("Level")
      .description("How much velocity's z-component is kept constant")
      .update("rna_Boids_reset");

  srna.add_float("speed", PROP_FACTOR)
      .range(0.0f, 1.0f)
      .label("Speed")
      .description("Percentage of maximum speed")
      .update("rna_Boids_reset");
}

static void rna_def_boidrule_fight(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BoidRuleFight", "BoidRule");
  srna.label("Fight");

  srna.add_float("distance")
      .range(0.0f, 100.0f)
      .label("Fight Distance")
      .description("Attack boids at max this distance")
      .update("rna_Boids_reset");

  srna.add_float("flee_distance")
      .range(0.0f, 100.0f)
      .label("Flee Distance")
      .description("Flee to this distance")
      .update("rna_Boids_reset");
}

static void rna_def_boidrule(BlenderRNA *brna)
{
  /* data */
  rna::StructBuilder srna = rna::add_struct(brna, "BoidRule");
  srna.label("Boid Rule").refine_func("rna_BoidRule_refine").path_func("rna_BoidRule_path");

  /* strings */
  srna.add_string("name").label("Name").description("Boid rule name").name_property();

  /* enums */
  srna.add_enum("type")
      .editable(false)
      .sdna("type")
      .items(rna_enum_boidrule_type_items)
      .label("Type");

  /* flags */
  srna.add_bool("use_in_air")
      .sdna("flag", BOIDRULE_IN_AIR)
      .label("In Air")
      .description("Use rule when boid is flying")
      .update("rna_Boids_reset");

  srna.add_bool("use_on_land")
      .sdna("flag", BOIDRULE_ON_LAND)
      .label("On Land")
      .description("Use rule when boid is on land")
      .update("rna_Boids_reset");

#  if 0
  srna.add_bool("show_expanded")
      .no_deg_update()
      .sdna("mode", eModifierMode_Expanded)
      .label("Expanded")
      .description("Set modifier expanded in the user interface");
#  endif

  /* types */
  rna_def_boidrule_goal(brna);
  rna_def_boidrule_avoid(brna);
  rna_def_boidrule_avoid_collision(brna);
  rna_def_boidrule_follow_leader(brna);
  rna_def_boidrule_average_speed(brna);
  rna_def_boidrule_fight(brna);
}

static void rna_def_boidstate(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BoidState");
  srna.label("Boid State").description("Boid state for boid physics");

  srna.add_string("name").label("Name").description("Boid state name").name_property();

  srna.add_enum("ruleset_type")
      .items(boidruleset_type_items)
      .label("Rule Evaluation")
      .description("How the rules in the list are evaluated");

  srna.add_collection("rules").struct_type("BoidRule").label("Boid Rules");

  srna.add_pointer("active_boid_rule")
      .struct_type("BoidRule")
      .funcs("rna_BoidState_active_boid_rule_get")
      .label("Active Boid Rule");

  srna.add_int("active_boid_rule_index", PROP_UNSIGNED)
      .funcs("rna_BoidState_active_boid_rule_index_get",
             "rna_BoidState_active_boid_rule_index_set",
             "rna_BoidState_active_boid_rule_index_range")
      .label("Active Boid Rule Index");

  srna.add_float("rule_fuzzy")
      .sdna("rule_fuzziness")
      .range(0.0, 1.0)
      .label("Rule Fuzziness")
      .update("rna_Boids_reset");

  srna.add_float("volume").range(0.0, 100.0).label("Volume").update("rna_Boids_reset");

  srna.add_float("falloff").range(0.0, 10.0).label("Falloff").update("rna_Boids_reset");
}
static void rna_def_boid_settings(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BoidSettings");
  srna.path_func("rna_BoidSettings_path")
      .label("Boid Settings")
      .description("Settings for boid physics");

  srna.add_float("land_smooth")
      .sdna("landing_smoothness")
      .range(0.0, 10.0)
      .label("Landing Smoothness")
      .description("How smoothly the boids land")
      .update("rna_Boids_reset");

  srna.add_float("bank")
      .sdna("banking")
      .range(0.0, 2.0)
      .label("Banking")
      .description("Amount of rotation around velocity vector on turns")
      .update("rna_Boids_reset");

  srna.add_float("pitch")
      .sdna("pitch")
      .range(0.0, 2.0)
      .label("Pitch")
      .description("Amount of rotation around side vector")
      .update("rna_Boids_reset");

  srna.add_float("height")
      .range(0.0, 2.0)
      .label("Height")
      .description("Boid height relative to particle size")
      .update("rna_Boids_reset");

  /* states */
  srna.add_collection("states").struct_type("BoidState").label("Boid States");

  srna.add_pointer("active_boid_state")
      .struct_type("BoidRule")
      .funcs("rna_BoidSettings_active_boid_state_get")
      .label("Active Boid Rule");

  srna.add_int("active_boid_state_index", PROP_UNSIGNED)
      .funcs("rna_BoidSettings_active_boid_state_index_get",
             "rna_BoidSettings_active_boid_state_index_set",
             "rna_BoidSettings_active_boid_state_index_range")
      .label("Active Boid State Index");

  /* character properties */
  srna.add_float("health")
      .range(0.0, 100.0)
      .label("Health")
      .description("Initial boid health when born")
      .update("rna_Boids_reset");

  srna.add_float("strength")
      .range(0.0, 100.0)
      .label("Strength")
      .description("Maximum caused damage on attack per second")
      .update("rna_Boids_reset");

  srna.add_float("aggression")
      .range(0.0, 100.0)
      .label("Aggression")
      .description("Boid will fight this times stronger enemy")
      .update("rna_Boids_reset");

  srna.add_float("accuracy")
      .range(0.0, 1.0)
      .label("Accuracy")
      .description("Accuracy of attack")
      .update("rna_Boids_reset");

  srna.add_float("range")
      .range(0.0, 100.0)
      .label("Range")
      .description("Maximum distance from which a boid can attack")
      .update("rna_Boids_reset");

  /* physical properties */
  srna.add_float("air_speed_min")
      .sdna("air_min_speed")
      .range(0.0, 1.0)
      .label("Min Air Speed")
      .description("Minimum speed in air (relative to maximum speed)")
      .update("rna_Boids_reset");

  srna.add_float("air_speed_max")
      .sdna("air_max_speed")
      .range(0.0, 100.0)
      .label("Max Air Speed")
      .description("Maximum speed in air")
      .update("rna_Boids_reset");

  srna.add_float("air_acc_max")
      .sdna("air_max_acc")
      .range(0.0, 1.0)
      .label("Max Air Acceleration")
      .description("Maximum acceleration in air (relative to maximum speed)")
      .update("rna_Boids_reset");

  srna.add_float("air_ave_max")
      .sdna("air_max_ave")
      .range(0.0, 1.0)
      .label("Max Air Angular Velocity")
      .description("Maximum angular velocity in air (relative to 180 degrees)")
      .update("rna_Boids_reset");

  srna.add_float("air_personal_space")
      .range(0.0, 10.0)
      .label("Air Personal Space")
      .description("Radius of boids personal space in air (% of particle size)")
      .update("rna_Boids_reset");

  srna.add_float("land_jump_speed")
      .range(0.0, 100.0)
      .label("Jump Speed")
      .description("Maximum speed for jumping")
      .update("rna_Boids_reset");

  srna.add_float("land_speed_max")
      .sdna("land_max_speed")
      .range(0.0, 100.0)
      .label("Max Land Speed")
      .description("Maximum speed on land")
      .update("rna_Boids_reset");

  srna.add_float("land_acc_max")
      .sdna("land_max_acc")
      .range(0.0, 1.0)
      .label("Max Land Acceleration")
      .description("Maximum acceleration on land (relative to maximum speed)")
      .update("rna_Boids_reset");

  srna.add_float("land_ave_max")
      .sdna("land_max_ave")
      .range(0.0, 1.0)
      .label("Max Land Angular Velocity")
      .description("Maximum angular velocity on land (relative to 180 degrees)")
      .update("rna_Boids_reset");

  srna.add_float("land_personal_space")
      .range(0.0, 10.0)
      .label("Land Personal Space")
      .description("Radius of boids personal space on land (% of particle size)")
      .update("rna_Boids_reset");

  srna.add_float("land_stick_force")
      .range(0.0, 1000.0)
      .label("Land Stick Force")
      .description("How strong a force must be to start effecting a boid on land")
      .update("rna_Boids_reset");

  /* options */
  srna.add_bool("use_flight")
      .sdna("options", BOID_ALLOW_FLIGHT)
      .label("Allow Flight")
      .description("Allow boids to move in air")
      .update("rna_Boids_reset");

  srna.add_bool("use_land")
      .sdna("options", BOID_ALLOW_LAND)
      .label("Allow Land")
      .description("Allow boids to move on land")
      .update("rna_Boids_reset");

  srna.add_bool("use_climb")
      .sdna("options", BOID_ALLOW_CLIMB)
      .label("Allow Climbing")
      .description("Allow boids to climb goal objects")
      .update("rna_Boids_reset");
}

void RNA_def_boid(BlenderRNA *brna)
{
  rna_def_boidrule(brna);
  rna_def_boidstate(brna);
  rna_def_boid_settings(brna);
}

}  // namespace blender

#endif
