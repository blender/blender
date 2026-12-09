/* SPDX-FileCopyrightText: 2020 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup depsgraph
 */

#include "pipeline.h"

#include "BLI_listbase.hh"
#include "BLI_time.hh"

#include "CLG_log.h"

#include "BKE_global.hh"

#include "DNA_scene_types.h"

#include "deg_builder_cycle.h"
#include "deg_builder_nodes.h"
#include "deg_builder_relations.h"
#include "deg_builder_transitive.h"

namespace blender {

static CLG_LogRef LOG = {"depsgraph"};

namespace deg {

static bool need_sanity_checks()
{
#if !defined(NDEBUG)
  return true;
#endif
  return G.debug & G_DEBUG_DEPSGRAPH_BUILD;
}

static void do_sanity_checks(const Depsgraph *graph,
                             const Set<const ID *> &ids_build_by_node_builder,
                             const Set<const ID *> &ids_build_by_relations_builder)
{
  if (ids_build_by_node_builder != ids_build_by_relations_builder) {
    CLOG_ERROR(&LOG, "Some IDs missed nodes or relations building.");
    for (const ID *id_iter : ids_build_by_node_builder) {
      if (!ids_build_by_relations_builder.contains(id_iter)) {
        CLOG_ERROR(&LOG, "\t- ID '%s' was not built for relations.", id_iter->name);
      }
    }
    for (const ID *id_iter : ids_build_by_relations_builder) {
      if (!ids_build_by_node_builder.contains(id_iter)) {
        CLOG_ERROR(&LOG, "\t- ID '%s' was not built for nodes.", id_iter->name);
      }
    }
  }

  for (const IDNode *id_node : graph->id_nodes) {
    if (!ids_build_by_node_builder.contains(id_node->id_orig)) {
      CLOG_ERROR(&LOG,
                 "\t+ ID '%s' is in depsgraph but was not built for nodes.",
                 id_node->id_orig->name);
    }

    if (!ids_build_by_relations_builder.contains(id_node->id_orig)) {
      CLOG_ERROR(&LOG,
                 "\t+ ID '%s' is in depsgraph but was not built for relations.",
                 id_node->id_orig->name);
    }
  }

  for (const ID *id : ids_build_by_node_builder) {
    if (graph->find_id_node(id) == nullptr) {
      CLOG_ERROR(&LOG, "\t* ID '%s' was built for nodes but is not in Depsgraph.", id->name);
    }
  }

  for (const ID *id : ids_build_by_relations_builder) {
    if (graph->find_id_node(id) == nullptr) {
      CLOG_ERROR(&LOG, "\t* ID '%s' was built for relations but is not in Depsgraph.", id->name);
    }
  }
}

AbstractBuilderPipeline::AbstractBuilderPipeline(blender::Depsgraph *graph)
    : deg_graph_(reinterpret_cast<Depsgraph *>(graph)),
      bmain_(deg_graph_->bmain),
      scene_(deg_graph_->scene),
      view_layer_(deg_graph_->view_layer),
      dynamic_override_ctx_(deg_graph_->dynamic_override_ctx_)
{
}

void AbstractBuilderPipeline::build()
{
  double start_time = 0.0;
  if (G.debug & (G_DEBUG_DEPSGRAPH_BUILD | G_DEBUG_DEPSGRAPH_TIME)) {
    start_time = BLI_time_now_seconds();
  }

  build_step_sanity_check();
  build_step_dynamic_overrides();
  build_step_nodes();
  build_step_relations();
  build_step_finalize();

  if (need_sanity_checks()) {
    do_sanity_checks(deg_graph_, ids_build_by_node_builder_, ids_build_by_relations_builder_);
  }

  if (G.debug & (G_DEBUG_DEPSGRAPH_BUILD | G_DEBUG_DEPSGRAPH_TIME)) {
    printf("Depsgraph built in %f seconds.\n", BLI_time_now_seconds() - start_time);
  }
}

void AbstractBuilderPipeline::build_step_sanity_check()
{
  BLI_assert(BLI_findindex(&scene_->view_layers, view_layer_) != -1);
  BLI_assert(deg_graph_->scene == scene_);
  BLI_assert(deg_graph_->view_layer == view_layer_);
  BLI_assert(deg_graph_->dynamic_override_ctx_ == dynamic_override_ctx_);
}

void AbstractBuilderPipeline::build_step_dynamic_overrides()
{
  /* Find which IDs are affected by the active dynamic overrides. */
  dynamic_override_ctx_->gather_id_targets(true);
}

void AbstractBuilderPipeline::build_step_nodes()
{
  /* Generate all the nodes in the graph first */
  std::unique_ptr<DepsgraphNodeBuilder> node_builder = construct_node_builder();
  node_builder->begin_build();
  build_nodes(*node_builder);
  node_builder->end_build();

  if (need_sanity_checks()) {
    ids_build_by_node_builder_ = node_builder->get_built_ids();
  }
}

void AbstractBuilderPipeline::build_step_relations()
{
  /* Hook up relationships between operations - to determine evaluation order. */
  std::unique_ptr<DepsgraphRelationBuilder> relation_builder = construct_relation_builder();
  relation_builder->begin_build();
  build_relations(*relation_builder);
  relation_builder->build_copy_on_write_relations();
  relation_builder->build_driver_relations();
  relation_builder->build_scene_audio_cache_invalidation_relations();

  if (need_sanity_checks()) {
    ids_build_by_relations_builder_ = relation_builder->get_built_ids();
  }
}

void AbstractBuilderPipeline::build_step_finalize()
{
  /* Detect and solve cycles. */
  deg_graph_detect_cycles(deg_graph_);
  /* Simplify the graph by removing redundant relations (to optimize
   * traversal later). */
  /* TODO: it would be useful to have an option to disable this in cases where
   *       it is causing trouble. */
  if (G.debug_value == 799) {
    deg_graph_transitive_reduction(deg_graph_);
  }
  /* Store pointers to commonly used evaluated datablocks. */
  deg_graph_->scene_cow = reinterpret_cast<Scene *>(
      deg_graph_->get_cow_id(&deg_graph_->scene->id));
  /* Flush visibility layer and re-schedule nodes for update. */
  deg_graph_build_finalize(bmain_, deg_graph_);
  DEG_graph_tag_on_visible_update(reinterpret_cast<blender::Depsgraph *>(deg_graph_), false);
#if 0
  if (!DEG_debug_consistency_check(deg_graph_)) {
    printf("Consistency validation failed, ABORTING!\n");
    abort();
  }
#endif
  /* Relations are up to date. */
  deg_graph_->need_update_relations = false;
}

std::unique_ptr<DepsgraphNodeBuilder> AbstractBuilderPipeline::construct_node_builder()
{
  return std::make_unique<DepsgraphNodeBuilder>(
      bmain_, deg_graph_, &builder_cache_, dynamic_override_ctx_);
}

std::unique_ptr<DepsgraphRelationBuilder> AbstractBuilderPipeline::construct_relation_builder()
{
  return std::make_unique<DepsgraphRelationBuilder>(
      bmain_, deg_graph_, &builder_cache_, dynamic_override_ctx_);
}

}  // namespace deg
}  // namespace blender
