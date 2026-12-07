/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "BLI_path_utils.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "BKE_duplilist.hh"

#include "DEG_depsgraph.hh"

#define STATS_MAX_SIZE 16384

#ifdef RNA_RUNTIME

#  ifdef WITH_PYTHON
#    include "BPY_extern.hh"
#  endif

#  include "BLI_iterator.hh"
#  include "BLI_math_matrix_c.hh"
#  include "BLI_math_vector_c.hh"
#  include "BLI_string.hh"

#  include "DNA_scene_types.h"

#  include "RNA_access.hh"

#  include "BKE_object.hh"
#  include "BKE_report.hh"
#  include "BKE_scene.hh"

#  include "DEG_depsgraph_build.hh"
#  include "DEG_depsgraph_debug.hh"
#  include "DEG_depsgraph_query.hh"

#  include "MEM_guardedalloc.h"

namespace blender {

/* **************** Object Instance **************** */

struct RNA_DepsgraphIterator {
  BLI_Iterator iter;
#  ifdef WITH_PYTHON
  /**
   * Store the Python instance so the #BPy_StructRNA can be set as invalid iteration is completed.
   * Otherwise accessing from Python (e.g. console auto-complete) crashes, see: #100286.
   */
  void *py_instance;
#  endif
};

#  ifdef WITH_PYTHON
void **rna_DepsgraphIterator_instance(PointerRNA *ptr)
{
  RNA_DepsgraphIterator *di = static_cast<RNA_DepsgraphIterator *>(ptr->data);
  return &di->py_instance;
}
#  endif

static PointerRNA rna_DepsgraphObjectInstance_object_get(PointerRNA *ptr)
{
  RNA_DepsgraphIterator *di = static_cast<RNA_DepsgraphIterator *>(ptr->data);
  return RNA_id_pointer_create(reinterpret_cast<ID *>(di->iter.current));
}

static bool rna_DepsgraphObjectInstance_is_instance_get(PointerRNA *ptr)
{
  RNA_DepsgraphIterator *di = static_cast<RNA_DepsgraphIterator *>(ptr->data);
  DEGObjectIterData *deg_iter = static_cast<DEGObjectIterData *>(di->iter.data);
  return (deg_iter->dupli_object_current != nullptr);
}

static PointerRNA rna_DepsgraphObjectInstance_instance_object_get(PointerRNA *ptr)
{
  RNA_DepsgraphIterator *di = static_cast<RNA_DepsgraphIterator *>(ptr->data);
  DEGObjectIterData *deg_iter = static_cast<DEGObjectIterData *>(di->iter.data);
  Object *instance_object = nullptr;
  if (deg_iter->dupli_object_current != nullptr) {
    instance_object = deg_iter->dupli_object_current->ob;
  }
  return RNA_id_pointer_create(reinterpret_cast<ID *>(instance_object));
}

static bool rna_DepsgraphObjectInstance_show_self_get(PointerRNA *ptr)
{
  RNA_DepsgraphIterator *di = static_cast<RNA_DepsgraphIterator *>(ptr->data);
  DEGObjectIterData *deg_iter = static_cast<DEGObjectIterData *>(di->iter.data);
  int ob_visibility = BKE_object_visibility(static_cast<const Object *>(di->iter.current),
                                            deg_iter->eval_mode);
  return (ob_visibility & OB_VISIBLE_SELF) != 0;
}

static bool rna_DepsgraphObjectInstance_show_particles_get(PointerRNA *ptr)
{
  RNA_DepsgraphIterator *di = static_cast<RNA_DepsgraphIterator *>(ptr->data);
  DEGObjectIterData *deg_iter = static_cast<DEGObjectIterData *>(di->iter.data);
  int ob_visibility = BKE_object_visibility(static_cast<const Object *>(di->iter.current),
                                            deg_iter->eval_mode);
  return (ob_visibility & OB_VISIBLE_PARTICLES) != 0;
}

static PointerRNA rna_DepsgraphObjectInstance_parent_get(PointerRNA *ptr)
{
  RNA_DepsgraphIterator *di = static_cast<RNA_DepsgraphIterator *>(ptr->data);
  DEGObjectIterData *deg_iter = static_cast<DEGObjectIterData *>(di->iter.data);
  Object *dupli_parent = nullptr;
  if (deg_iter->dupli_object_current != nullptr) {
    dupli_parent = deg_iter->dupli_parent;
  }
  return RNA_id_pointer_create(reinterpret_cast<ID *>(dupli_parent));
}

static PointerRNA rna_DepsgraphObjectInstance_particle_system_get(PointerRNA *ptr)
{
  RNA_DepsgraphIterator *di = static_cast<RNA_DepsgraphIterator *>(ptr->data);
  DEGObjectIterData *deg_iter = static_cast<DEGObjectIterData *>(di->iter.data);
  ParticleSystem *particle_system = nullptr;
  if (deg_iter->dupli_object_current != nullptr) {
    particle_system = deg_iter->dupli_object_current->particle_system;
  }
  return RNA_pointer_create_with_parent(*ptr, RNA_ParticleSystem, particle_system);
}

static void rna_DepsgraphObjectInstance_persistent_id_get(PointerRNA *ptr, int *persistent_id)
{
  RNA_DepsgraphIterator *di = static_cast<RNA_DepsgraphIterator *>(ptr->data);
  DEGObjectIterData *deg_iter = static_cast<DEGObjectIterData *>(di->iter.data);
  if (deg_iter->dupli_object_current != nullptr) {
    memcpy(persistent_id,
           deg_iter->dupli_object_current->persistent_id,
           sizeof(deg_iter->dupli_object_current->persistent_id));
  }
  else {
    memset(persistent_id, 0, sizeof(deg_iter->dupli_object_current->persistent_id));
  }
}

static int rna_DepsgraphObjectInstance_random_id_get(PointerRNA *ptr)
{
  RNA_DepsgraphIterator *di = static_cast<RNA_DepsgraphIterator *>(ptr->data);
  DEGObjectIterData *deg_iter = static_cast<DEGObjectIterData *>(di->iter.data);
  if (deg_iter->dupli_object_current != nullptr) {
    return int(deg_iter->dupli_object_current->random_id);
  }
  return 0;
}

static void rna_DepsgraphObjectInstance_matrix_world_get(PointerRNA *ptr, float *mat)
{
  RNA_DepsgraphIterator *di = static_cast<RNA_DepsgraphIterator *>(ptr->data);
  DEGObjectIterData *deg_iter = static_cast<DEGObjectIterData *>(di->iter.data);
  if (deg_iter->dupli_object_current != nullptr) {
    copy_m4_m4(reinterpret_cast<float (*)[4]>(mat), deg_iter->dupli_object_current->mat);
  }
  else {
    /* We can return actual object's matrix here, no reason to return identity matrix
     * when this is not actually an instance... */
    Object *ob = static_cast<Object *>(di->iter.current);
    copy_m4_m4(reinterpret_cast<float (*)[4]>(mat), ob->object_to_world().ptr());
  }
}

static void rna_DepsgraphObjectInstance_orco_get(PointerRNA *ptr, float *orco)
{
  RNA_DepsgraphIterator *di = static_cast<RNA_DepsgraphIterator *>(ptr->data);
  DEGObjectIterData *deg_iter = static_cast<DEGObjectIterData *>(di->iter.data);
  if (deg_iter->dupli_object_current != nullptr) {
    copy_v3_v3(orco, deg_iter->dupli_object_current->orco);
  }
  else {
    zero_v3(orco);
  }
}

static void rna_DepsgraphObjectInstance_uv_get(PointerRNA *ptr, float *uv)
{
  RNA_DepsgraphIterator *di = static_cast<RNA_DepsgraphIterator *>(ptr->data);
  DEGObjectIterData *deg_iter = static_cast<DEGObjectIterData *>(di->iter.data);
  if (deg_iter->dupli_object_current != nullptr) {
    copy_v2_v2(uv, deg_iter->dupli_object_current->uv);
  }
  else {
    zero_v2(uv);
  }
}

/* ******************** Sorted  ***************** */

static int rna_Depsgraph_mode_get(PointerRNA *ptr)
{
  Depsgraph *depsgraph = static_cast<Depsgraph *>(ptr->data);
  return DEG_get_mode(depsgraph);
}

/* ******************** Updates ***************** */

static PointerRNA rna_DepsgraphUpdate_id_get(PointerRNA *ptr)
{
  return RNA_id_pointer_create(reinterpret_cast<ID *>(ptr->data));
}

static bool rna_DepsgraphUpdate_is_updated_transform_get(PointerRNA *ptr)
{
  ID *id = static_cast<ID *>(ptr->data);
  return ((id->recalc & ID_RECALC_TRANSFORM) != 0);
}

static bool rna_DepsgraphUpdate_is_updated_shading_get(PointerRNA *ptr)
{
  /* Assume any animated parameters can affect shading, we don't have fine
   * grained enough updates to distinguish this. */
  ID *id = static_cast<ID *>(ptr->data);
  return ((id->recalc & (ID_RECALC_SHADING | ID_RECALC_ANIMATION)) != 0);
}

static bool rna_DepsgraphUpdate_is_updated_geometry_get(PointerRNA *ptr)
{
  ID *id = static_cast<ID *>(ptr->data);
  if (id->recalc & ID_RECALC_GEOMETRY) {
    return true;
  }
  if (GS(id->name) != ID_OB) {
    return false;
  }
  Object *object = id_cast<Object *>(id);
  ID *data = object->data;
  if (data == nullptr) {
    return false;
  }
  return ((data->recalc & ID_RECALC_ALL) != 0);
}

/* **************** Depsgraph **************** */

static void rna_Depsgraph_debug_relations_graphviz(Depsgraph *depsgraph,
                                                   const char *filepath,
                                                   const char **r_str,
                                                   int *r_len)
{
  const std::string dot_str = DEG_debug_graph_to_dot(*depsgraph, "Depsgraph");
  *r_len = dot_str.size();
  *r_str = BLI_strdup(dot_str.c_str());

  if (filepath) {
    FILE *f = fopen(filepath, "w");
    if (f == nullptr) {
      return;
    }
    fprintf(f, "%s", dot_str.c_str());
    fclose(f);
  }
}

static void rna_Depsgraph_debug_stats_gnuplot(Depsgraph *depsgraph,
                                              const char *filepath,
                                              const char *output_filepath)
{
  FILE *f = fopen(filepath, "w");
  if (f == nullptr) {
    return;
  }
  DEG_debug_stats_gnuplot(depsgraph, f, "Timing Statistics", output_filepath);
  fclose(f);
}

static void rna_Depsgraph_debug_tag_update(Depsgraph *depsgraph)
{
  DEG_graph_tag_relations_update(depsgraph);
}

static void rna_Depsgraph_debug_stats(Depsgraph *depsgraph, char *result)
{
  size_t outer, ops, rels;
  DEG_stats_simple(depsgraph, &outer, &ops, &rels);
  BLI_snprintf(result,
               STATS_MAX_SIZE,
               "Approx %zu Operations, %zu Relations, %zu Outer Nodes",
               ops,
               rels,
               outer);
}

static void rna_Depsgraph_update(Depsgraph *depsgraph, Main *bmain, ReportList *reports)
{
  if (DEG_is_evaluating(depsgraph)) {
    BKE_report(reports, RPT_ERROR, "Dependency graph update requested during evaluation");
    return;
  }

#  ifdef WITH_PYTHON
  /* Allow drivers to be evaluated */
  BPy_BEGIN_ALLOW_THREADS;
#  endif

  BKE_scene_graph_update_tagged(depsgraph, bmain);

#  ifdef WITH_PYTHON
  BPy_END_ALLOW_THREADS;
#  endif
}

/* Iteration over objects, simple version */

static void rna_Depsgraph_objects_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  iter->internal.custom = MEM_new_zeroed<BLI_Iterator>(__func__);
  DEGObjectIterData *data = MEM_new<DEGObjectIterData>(__func__);
  DEGObjectIterSettings *deg_iter_settings = MEM_new_zeroed<DEGObjectIterSettings>(__func__);
  deg_iter_settings->depsgraph = static_cast<Depsgraph *>(ptr->data);
  deg_iter_settings->flags = DEG_ITER_OBJECT_FLAG_LINKED_DIRECTLY | DEG_ITER_OBJECT_FLAG_VISIBLE |
                             DEG_ITER_OBJECT_FLAG_LINKED_VIA_SET;

  data->settings = deg_iter_settings;
  data->graph = deg_iter_settings->depsgraph;
  data->flag = deg_iter_settings->flags;

  (static_cast<BLI_Iterator *>(iter->internal.custom))->valid = true;
  DEG_iterator_objects_begin(static_cast<BLI_Iterator *>(iter->internal.custom), data);
  iter->valid = (static_cast<BLI_Iterator *>(iter->internal.custom))->valid;
}

static void rna_Depsgraph_objects_next(CollectionPropertyIterator *iter)
{
  DEG_iterator_objects_next(static_cast<BLI_Iterator *>(iter->internal.custom));
  iter->valid = (static_cast<BLI_Iterator *>(iter->internal.custom))->valid;
}

static void rna_Depsgraph_objects_end(CollectionPropertyIterator *iter)
{
  BLI_Iterator *bli_iter = static_cast<BLI_Iterator *>(iter->internal.custom);
  DEGObjectIterData *data = static_cast<DEGObjectIterData *>(bli_iter->data);
  DEG_iterator_objects_end(bli_iter);
  MEM_delete(data->settings);
  MEM_delete(data);
  MEM_delete(bli_iter);
}

static PointerRNA rna_Depsgraph_objects_get(CollectionPropertyIterator *iter)
{
  Object *ob = static_cast<Object *>(
      (static_cast<BLI_Iterator *>(iter->internal.custom))->current);
  return RNA_id_pointer_create(reinterpret_cast<ID *>(ob));
}

/* Iteration over objects, extended version
 *
 * Contains extra information about duplicator and persistent ID.
 */

/* XXX Ugly python seems to query next item of an iterator before using current one (see #57558).
 * This forces us to use that nasty ping-pong game between two sets of iterator data,
 * so that previous one remains valid memory for python to access to. Yuck.
 */
struct RNA_Depsgraph_Instances_Iterator {
  RNA_DepsgraphIterator iterators[2];
  DEGObjectIterData deg_data[2];
  DupliObject dupli_object_current[2];
  int counter;
};

static void rna_Depsgraph_object_instances_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  RNA_Depsgraph_Instances_Iterator *di_it = MEM_new<RNA_Depsgraph_Instances_Iterator>(__func__);
  iter->internal.custom = di_it;
  DEGObjectIterSettings *deg_iter_settings = MEM_new_zeroed<DEGObjectIterSettings>(__func__);
  deg_iter_settings->depsgraph = static_cast<Depsgraph *>(ptr->data);
  deg_iter_settings->flags = DEG_ITER_OBJECT_FLAG_LINKED_DIRECTLY |
                             DEG_ITER_OBJECT_FLAG_LINKED_VIA_SET | DEG_ITER_OBJECT_FLAG_VISIBLE |
                             DEG_ITER_OBJECT_FLAG_DUPLI;

  DEGObjectIterData *data = &di_it->deg_data[0];
  data->settings = deg_iter_settings;
  data->graph = deg_iter_settings->depsgraph;
  data->flag = deg_iter_settings->flags;

  di_it->iterators[0].iter.valid = true;
  DEG_iterator_objects_begin(&di_it->iterators[0].iter, data);
  iter->valid = di_it->iterators[0].iter.valid;
}

static void rna_Depsgraph_object_instances_next(CollectionPropertyIterator *iter)
{
  RNA_Depsgraph_Instances_Iterator *di_it = static_cast<RNA_Depsgraph_Instances_Iterator *>(
      iter->internal.custom);

  /* We need to copy current iterator status to next one being worked on. */
  di_it->iterators[(di_it->counter + 1) % 2].iter = di_it->iterators[di_it->counter % 2].iter;
  di_it->deg_data[(di_it->counter + 1) % 2].transfer_from(di_it->deg_data[di_it->counter % 2]);
  di_it->counter++;

  di_it->iterators[di_it->counter % 2].iter.data = &di_it->deg_data[di_it->counter % 2];
  DEG_iterator_objects_next(&di_it->iterators[di_it->counter % 2].iter);
  /* Dupli_object_current is also temp memory generated during the iterations,
   * it may be freed when last item has been iterated,
   * so we have same issue as with the iterator itself:
   * we need to keep a local copy, which memory remains valid a bit longer,
   * for Python accesses to work. */
  if (di_it->deg_data[di_it->counter % 2].dupli_object_current != nullptr) {
    di_it->dupli_object_current[di_it->counter % 2] =
        *di_it->deg_data[di_it->counter % 2].dupli_object_current;
    di_it->deg_data[di_it->counter % 2].dupli_object_current =
        &di_it->dupli_object_current[di_it->counter % 2];
  }
  iter->valid = di_it->iterators[di_it->counter % 2].iter.valid;
}

static void rna_Depsgraph_object_instances_end(CollectionPropertyIterator *iter)
{
  RNA_Depsgraph_Instances_Iterator *di_it = static_cast<RNA_Depsgraph_Instances_Iterator *>(
      iter->internal.custom);
  for (int i = 0; i < ARRAY_SIZE(di_it->iterators); i++) {
    RNA_DepsgraphIterator *di = &di_it->iterators[i];
    DEGObjectIterData *data = &di_it->deg_data[i];
    if (i == 0) {
      /* Is shared between both iterators. */
      MEM_delete(data->settings);
    }
    DEG_iterator_objects_end(&di->iter);

#  ifdef WITH_PYTHON
    if (di->py_instance) {
      BPY_DECREF_RNA_INVALIDATE(di->py_instance);
    }
#  endif
  }

  MEM_delete(di_it);
}

static PointerRNA rna_Depsgraph_object_instances_get(CollectionPropertyIterator *iter)
{
  RNA_Depsgraph_Instances_Iterator *di_it = static_cast<RNA_Depsgraph_Instances_Iterator *>(
      iter->internal.custom);
  RNA_DepsgraphIterator *di = &di_it->iterators[di_it->counter % 2];
  return RNA_pointer_create_with_parent(iter->parent, RNA_DepsgraphObjectInstance, di);
}

/* Iteration over evaluated IDs */

static void rna_Depsgraph_ids_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  iter->internal.custom = MEM_new_zeroed<BLI_Iterator>(__func__);
  DEGIDIterData *data = MEM_new_zeroed<DEGIDIterData>(__func__);

  data->graph = static_cast<Depsgraph *>(ptr->data);

  (static_cast<BLI_Iterator *>(iter->internal.custom))->valid = true;
  DEG_iterator_ids_begin(static_cast<BLI_Iterator *>(iter->internal.custom), data);
  iter->valid = (static_cast<BLI_Iterator *>(iter->internal.custom))->valid;
}

static void rna_Depsgraph_ids_next(CollectionPropertyIterator *iter)
{
  DEG_iterator_ids_next(static_cast<BLI_Iterator *>(iter->internal.custom));
  iter->valid = (static_cast<BLI_Iterator *>(iter->internal.custom))->valid;
}

static void rna_Depsgraph_ids_end(CollectionPropertyIterator *iter)
{
  BLI_Iterator *bli_iter = static_cast<BLI_Iterator *>(iter->internal.custom);
  DEG_iterator_ids_end(bli_iter);
  MEM_delete(static_cast<DEGIDIterData *>(bli_iter->data));
  MEM_delete(bli_iter);
}

static PointerRNA rna_Depsgraph_ids_get(CollectionPropertyIterator *iter)
{
  ID *id = static_cast<ID *>((static_cast<BLI_Iterator *>(iter->internal.custom))->current);
  return RNA_id_pointer_create(id);
}

static void rna_Depsgraph_updates_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  iter->internal.custom = MEM_new_zeroed<BLI_Iterator>(__func__);
  DEGIDIterData *data = MEM_new_zeroed<DEGIDIterData>(__func__);

  data->graph = static_cast<Depsgraph *>(ptr->data);
  data->only_updated = true;

  (static_cast<BLI_Iterator *>(iter->internal.custom))->valid = true;
  DEG_iterator_ids_begin(static_cast<BLI_Iterator *>(iter->internal.custom), data);
  iter->valid = (static_cast<BLI_Iterator *>(iter->internal.custom))->valid;
}

static PointerRNA rna_Depsgraph_updates_get(CollectionPropertyIterator *iter)
{
  ID *id = static_cast<ID *>((static_cast<BLI_Iterator *>(iter->internal.custom))->current);
  return RNA_pointer_create_with_parent(iter->parent, RNA_DepsgraphUpdate, id);
}

static ID *rna_Depsgraph_id_eval_get(Depsgraph *depsgraph, ID *id_orig)
{
  return DEG_get_evaluated(depsgraph, id_orig);
}

static bool rna_Depsgraph_id_type_updated(Depsgraph *depsgraph, int id_type)
{
  return DEG_id_type_updated(depsgraph, id_type);
}

static PointerRNA rna_Depsgraph_scene_get(PointerRNA *ptr)
{
  Depsgraph *depsgraph = static_cast<Depsgraph *>(ptr->data);
  Scene *scene = DEG_get_input_scene(depsgraph);
  PointerRNA newptr = RNA_id_pointer_create(&scene->id);
  return newptr;
}

static PointerRNA rna_Depsgraph_view_layer_get(PointerRNA *ptr)
{
  Depsgraph *depsgraph = static_cast<Depsgraph *>(ptr->data);
  Scene *scene = DEG_get_input_scene(depsgraph);
  ViewLayer *view_layer = DEG_get_input_view_layer(depsgraph);
  PointerRNA newptr = RNA_pointer_create_id_subdata(scene->id, RNA_ViewLayer, view_layer);
  return newptr;
}

static PointerRNA rna_Depsgraph_scene_eval_get(PointerRNA *ptr)
{
  Depsgraph *depsgraph = static_cast<Depsgraph *>(ptr->data);
  Scene *scene_eval = DEG_get_evaluated_scene(depsgraph);
  PointerRNA newptr = RNA_id_pointer_create(&scene_eval->id);
  return newptr;
}

static PointerRNA rna_Depsgraph_view_layer_eval_get(PointerRNA *ptr)
{
  Depsgraph *depsgraph = static_cast<Depsgraph *>(ptr->data);
  Scene *scene_eval = DEG_get_evaluated_scene(depsgraph);
  ViewLayer *view_layer_eval = DEG_get_evaluated_view_layer(depsgraph);
  PointerRNA newptr = RNA_pointer_create_id_subdata(
      scene_eval->id, RNA_ViewLayer, view_layer_eval);
  return newptr;
}

}  // namespace blender

#else

namespace blender {

static void rna_def_depsgraph_instance(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "DepsgraphObjectInstance");
  srna.label("Dependency Graph Object Instance")
      .description(
          "Extended information about dependency graph object iterator "
          "(Warning: All data here is 'evaluated' one, not original .blend IDs)");

#  ifdef WITH_PYTHON
  srna.register_funcs(nullptr, nullptr, "rna_DepsgraphIterator_instance");
#  endif

  srna.add_pointer("object")
      .struct_type("Object")
      .label("Object")
      .description("Evaluated object the iterator points to")
      .animatable(false)
      .editable(false)
      .funcs("rna_DepsgraphObjectInstance_object_get");

  srna.add_bool("show_self")
      .animatable(false)
      .editable(false)
      .label("Show Self")
      .description("The object geometry itself should be visible in the render")
      .funcs("rna_DepsgraphObjectInstance_show_self_get");

  srna.add_bool("show_particles")
      .animatable(false)
      .editable(false)
      .label("Show Particles")
      .description("Particles part of the object should be visible in the render")
      .funcs("rna_DepsgraphObjectInstance_show_particles_get");

  srna.add_bool("is_instance")
      .animatable(false)
      .editable(false)
      .label("Is Instance")
      .description("Denotes if the object is generated by another object")
      .funcs("rna_DepsgraphObjectInstance_is_instance_get");

  srna.add_pointer("instance_object")
      .struct_type("Object")
      .label("Instance Object")
      .description("Evaluated object which is being instanced by this iterator")
      .animatable(false)
      .editable(false)
      .funcs("rna_DepsgraphObjectInstance_instance_object_get");

  srna.add_pointer("parent")
      .struct_type("Object")
      .label("Parent")
      .description("If the object is an instance, the parent object that generated it")
      .animatable(false)
      .editable(false)
      .funcs("rna_DepsgraphObjectInstance_parent_get");

  srna.add_pointer("particle_system")
      .struct_type("ParticleSystem")
      .animatable(false)
      .editable(false)
      .label("Particle System")
      .description("Evaluated particle system that this object was instanced from")
      .funcs("rna_DepsgraphObjectInstance_particle_system_get");

  srna.add_int_array("persistent_id", MAX_DUPLI_RECUR)
      .label("Persistent ID")
      .description("Persistent identifier for inter-frame matching of objects with motion blur")
      .animatable(false)
      .editable(false)
      .funcs("rna_DepsgraphObjectInstance_persistent_id_get");

  srna.add_int("random_id", PROP_UNSIGNED)
      .animatable(false)
      .editable(false)
      .label("Instance Random ID")
      .description("Random id for this instance, typically for randomized shading")
      .funcs("rna_DepsgraphObjectInstance_random_id_get");

  srna.add_float_array("matrix_world", {4, 4}, PROP_MATRIX)
      .animatable(false)
      .editable(false)
      .label("Generated Matrix")
      .description("Generated transform matrix in world space")
      .funcs("rna_DepsgraphObjectInstance_matrix_world_get");

  srna.add_float_array("orco", 3, PROP_TRANSLATION)
      .animatable(false)
      .editable(false)
      .label("Generated Coordinates")
      .description("Generated coordinates in parent object space")
      .funcs("rna_DepsgraphObjectInstance_orco_get");

  srna.add_float_array("uv", 2)
      .label("UV Coordinates")
      .description("UV coordinates in parent object space")
      .animatable(false)
      .editable(false)
      .funcs("rna_DepsgraphObjectInstance_uv_get");
}

static void rna_def_depsgraph_update(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "DepsgraphUpdate");
  srna.label("Dependency Graph Update").description("Information about ID that was updated");

  srna.add_pointer("id")
      .struct_type("ID")
      .label("ID")
      .description("Updated data-block")
      .animatable(false)
      .editable(false)
      .funcs("rna_DepsgraphUpdate_id_get");

  /* Use term 'is_updated' instead of 'is_dirty' here because this is a signal
   * that users of the depsgraph may want to update their data (render engines for eg). */

  srna.add_bool("is_updated_transform")
      .animatable(false)
      .editable(false)
      .label("Transform")
      .description("Object transformation is updated")
      .funcs("rna_DepsgraphUpdate_is_updated_transform_get");

  srna.add_bool("is_updated_geometry")
      .animatable(false)
      .editable(false)
      .label("Geometry")
      .description("Object geometry is updated")
      .funcs("rna_DepsgraphUpdate_is_updated_geometry_get");

  srna.add_bool("is_updated_shading")
      .animatable(false)
      .editable(false)
      .label("Shading")
      .description("Object shading is updated")
      .funcs("rna_DepsgraphUpdate_is_updated_shading_get");
}

static void rna_def_depsgraph(BlenderRNA *brna)
{
  static const EnumPropertyItem enum_depsgraph_mode_items[] = {
      {DAG_EVAL_VIEWPORT, "VIEWPORT", 0, "Viewport", "Viewport non-rendered mode"},
      {DAG_EVAL_RENDER, "RENDER", 0, "Render", "Render"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Depsgraph");
  srna.label("Dependency Graph");

  srna.add_enum("mode")
      .label("Mode")
      .description("Evaluation mode")
      .items(enum_depsgraph_mode_items)
      .editable(false)
      .funcs("rna_Depsgraph_mode_get");

  /* Debug helpers. */

  rna::FunctionBuilder func = srna.add_function("debug_relations_graphviz",
                                                "rna_Depsgraph_debug_relations_graphviz");
  func.add_string("filepath", PROP_FILEPATH)
      .label("File Name")
      .description("Optional output path for the graphviz debug file")
      .maxlength(FILE_MAX);
  func.add_string("dot_graph")
      .label("Dot Graph")
      .description("Graph in dot format")
      .maxlength(INT32_MAX)
      .allocated()
      .never_null(false)
      .function_output();

  func = srna.add_function("debug_stats_gnuplot", "rna_Depsgraph_debug_stats_gnuplot");
  func.add_string("filepath", PROP_FILEPATH)
      .label("File Name")
      .description("Output path for the gnuplot debug file")
      .maxlength(FILE_MAX)
      .required();
  func.add_string("output_filepath", PROP_FILEPATH)
      .label("Output File Name")
      .description("File name where gnuplot script will save the result")
      .maxlength(FILE_MAX)
      .required();

  func = srna.add_function("debug_tag_update", "rna_Depsgraph_debug_tag_update");

  func = srna.add_function("debug_stats", "rna_Depsgraph_debug_stats");
  func.description("Report the number of elements in the Dependency Graph");
  /* weak!, no way to return dynamic string type */
  func.add_string("result")
      .label("result")
      .buffer(STATS_MAX_SIZE) /* needed for string return value */
      .function_output();

  /* Updates. */

  func = srna.add_function("update", "rna_Depsgraph_update");
  func.description(
          "Re-evaluate any modified data-blocks, for example for animation or modifiers. "
          "This invalidates all references to evaluated data-blocks from this dependency graph.")
      .use_main()
      .use_reports();

  /* Queries for original data-blocks (the ones depsgraph is built for). */

  srna.add_pointer("scene")
      .struct_type("Scene")
      .funcs("rna_Depsgraph_scene_get")
      .editable(false)
      .label("Scene")
      .description("Original scene dependency graph is built for");

  srna.add_pointer("view_layer")
      .struct_type("ViewLayer")
      .funcs("rna_Depsgraph_view_layer_get")
      .editable(false)
      .label("View Layer")
      .description("Original view layer dependency graph is built for");

  /* Queries for evaluated data-blocks (the ones depsgraph is evaluating). */

  func = srna.add_function("id_eval_get", "rna_Depsgraph_id_eval_get");
  func.add_pointer("id")
      .struct_type("ID")
      .label("")
      .description("Original ID to get evaluated complementary part for")
      .required();
  func.add_pointer("id_eval")
      .struct_type("ID")
      .label("")
      .description("Evaluated ID for the given original one")
      .function_return();

  func = srna.add_function("id_type_updated", "rna_Depsgraph_id_type_updated");
  func.add_enum("id_type").label("ID Type").items(rna_enum_id_type_items).required();
  func.add_bool("updated")
      .label("Updated")
      .description("True if any data-block with this type was added, updated or removed")
      .function_return();

  srna.add_pointer("scene_eval")
      .struct_type("Scene")
      .funcs("rna_Depsgraph_scene_eval_get")
      .editable(false)
      .label("Scene")
      .description("Scene at its evaluated state");

  srna.add_pointer("view_layer_eval")
      .struct_type("ViewLayer")
      .funcs("rna_Depsgraph_view_layer_eval_get")
      .editable(false)
      .label("View Layer")
      .description("View layer at its evaluated state");

  /* Iterators. */

  srna.add_collection("ids")
      .struct_type("ID")
      .funcs("rna_Depsgraph_ids_begin",
             "rna_Depsgraph_ids_next",
             "rna_Depsgraph_ids_end",
             "rna_Depsgraph_ids_get")
      .label("IDs")
      .description("All evaluated data-blocks")
      .hide_from_ui_workaround();

  srna.add_collection("objects")
      .struct_type("Object")
      .funcs("rna_Depsgraph_objects_begin",
             "rna_Depsgraph_objects_next",
             "rna_Depsgraph_objects_end",
             "rna_Depsgraph_objects_get")
      .label("Objects")
      .description("Evaluated objects in the dependency graph")
      .hide_from_ui_workaround();

  srna.add_collection("object_instances")
      .struct_type("DepsgraphObjectInstance")
      .funcs("rna_Depsgraph_object_instances_begin",
             "rna_Depsgraph_object_instances_next",
             "rna_Depsgraph_object_instances_end",
             "rna_Depsgraph_object_instances_get")
      .label("Object Instances")
      .description(
          "All object instances to display or render "
          "(Warning: Only use this as an iterator, never as a sequence, "
          "and do not keep any references to its items)")
      .hide_from_ui_workaround();

  srna.add_collection("updates")
      .struct_type("DepsgraphUpdate")
      .funcs("rna_Depsgraph_updates_begin",
             "rna_Depsgraph_ids_next",
             "rna_Depsgraph_ids_end",
             "rna_Depsgraph_updates_get")
      .label("Updates")
      .description("Updates to data-blocks")
      .hide_from_ui_workaround();
}

void RNA_def_depsgraph(BlenderRNA *brna)
{
  rna_def_depsgraph_instance(brna);
  rna_def_depsgraph_update(brna);
  rna_def_depsgraph(brna);
}

}  // namespace blender

#endif
